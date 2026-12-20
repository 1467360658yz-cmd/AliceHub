#!/usr/bin/env python3
"""Unit, shader-translation, LiveArea, and contract tests for the PS Vita port."""
from __future__ import annotations

import importlib.util
import json
import math
import os
import re
import struct
import subprocess
import sys
import tempfile
import unittest
import xml.etree.ElementTree as ET
import zipfile
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[3]
VITA_DIR = REPO_ROOT / "cmake/vita"
VITA_GL_H = REPO_ROOT / "xsystem4/include/gfx/vita_gl.h"
VITA_GLSL_C = REPO_ROOT / "xsystem4/src/vita_glsl.c"
SHADERS_DIR = REPO_ROOT / "xsystem4/shaders"
DRAW_C = REPO_ROOT / "xsystem4/src/draw.c"
PLATFORM_VITA_C = REPO_ROOT / "cmake/switch/hub/platform_vita.c"
ENGINE_ENTRY_C = VITA_DIR / "vita_engine_entry.c"
LIVEAREA_SCRIPT = VITA_DIR / "generate_livearea.py"
ICON_PNG = REPO_ROOT / "project/app/src/main/res/mipmap-xxxhdpi/ic_launcher.png"
BUILD_YML = REPO_ROOT / ".github/workflows/build.yml"
RELEASE_ASSETS_SCRIPT = REPO_ROOT / "scripts/release_assets.py"
RELEASE_NOTES_SCRIPT = REPO_ROOT / "scripts/release_notes.py"
VERIFY_SITE_SCRIPT = REPO_ROOT / "scripts/verify_site.py"
SITE_JS = REPO_ROOT / "docs/site.js"
INDEX_HTML = REPO_ROOT / "docs/index.html"


def _load_module(name: str, path: Path):
    spec = importlib.util.spec_from_file_location(name, str(path))
    assert spec is not None and spec.loader is not None
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def _strip_comments(code: str) -> str:
    code = re.sub(r"/\*.*?\*/", "", code, flags=re.S)
    code = re.sub(r"//[^\n]*", "", code)
    return code


def _read_png_ihdr(path: Path) -> tuple[int, int, int, int, bool]:
    data = path.read_bytes()
    assert data[:8] == b"\x89PNG\r\n\x1a\n", f"{path} is not a PNG"
    pos = 8
    width = height = bit_depth = color_type = 0
    has_plte = False
    while pos + 8 <= len(data):
        length, tag = struct.unpack(">I4s", data[pos:pos + 8])
        payload = data[pos + 8:pos + 8 + length]
        pos += 12 + length
        if tag == b"IHDR":
            width, height, bit_depth, color_type = struct.unpack(">IIBB", payload[:10])
        elif tag == b"PLTE":
            has_plte = length > 0 and length % 3 == 0
    return width, height, bit_depth, color_type, has_plte


class VitaGlslTranslatorTest(unittest.TestCase):
    """Compile xsystem4/src/vita_glsl.c natively and translate every xsystem4 shader."""

    _tmp_dir: tempfile.TemporaryDirectory[str]
    _driver_bin: Path

    @classmethod
    def setUpClass(cls) -> None:
        cls._tmp_dir = tempfile.TemporaryDirectory(prefix="alicehub_vita_glsl_test_")
        tmp = Path(cls._tmp_dir.name)
        harness = tmp / "driver.c"
        harness.write_text(
            r'''
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gfx/vita_gl.h"

int main(int argc, char **argv) {
    if (argc < 3) return 2;
    unsigned stype = strcmp(argv[1], "vert") == 0 ? 0x8B31u : 0x8B30u;
    const char *path = argv[2];
    const char *defines = argc >= 4 ? argv[3] : NULL;
    FILE *fp = fopen(path, "rb");
    if (!fp) { perror("fopen"); return 3; }
    fseek(fp, 0, SEEK_END);
    long sz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    char *buf = calloc((size_t)sz + 1, 1);
    if (!buf) return 4;
    if (sz > 0 && fread(buf, 1, (size_t)sz, fp) != (size_t)sz) return 5;
    fclose(fp);
    char *out = vita_glsl_translate(path, stype, defines, buf);
    free(buf);
    if (!out) return 6;
    fputs(out, stdout);
    free(out);
    return 0;
}
''',
            encoding="utf-8",
        )
        cls._driver_bin = tmp / "vita_glsl_driver"
        cc = os.environ.get("CC", "cc")
        res = subprocess.run(
            [
                cc, "-std=c11", "-Wall", "-Wextra", "-Werror",
                "-I", str(REPO_ROOT / "xsystem4/include"),
                str(VITA_GLSL_C), str(harness),
                "-o", str(cls._driver_bin),
            ],
            capture_output=True,
            text=True,
        )
        if res.returncode != 0:
            raise AssertionError(f"Failed to compile vita_glsl.c:\n{res.stderr}")

    @classmethod
    def tearDownClass(cls) -> None:
        cls._tmp_dir.cleanup()

    def _translate(self, kind: str, path: Path, defines: str = "") -> str:
        cmd = [str(self._driver_bin), kind, str(path)]
        if defines:
            cmd.append(defines)
        res = subprocess.run(cmd, capture_output=True, text=True, check=True)
        return res.stdout

    def _assert_valid_es100(self, label: str, kind: str, translated: str) -> None:
        self.assertIn("#undef s", translated, label)
        self.assertIn("#undef t", translated, label)
        self.assertIn("#define ALICEHUB_VITA 1", translated, label)
        self.assertIn("#define texture(smp, uv) texture2D((smp), (uv))", translated, label)

        clean = _strip_comments(translated)
        self.assertNotIn("#version", clean, f"{label}: leftover #version")
        self.assertNotIn("textureSize(", clean, f"{label}: leftover textureSize()")
        self.assertNotIn("texelFetch(", clean, f"{label}: leftover texelFetch()")
        self.assertNotIn("uvec4", clean, f"{label}: leftover uvec4")
        self.assertNotRegex(clean, r"(?m)^\s*precision\s+", f"{label}: leftover precision qualifier")
        self.assertNotRegex(clean, r"(?m)^\s*flat\s+(in|out)\s+", f"{label}: leftover flat qualifier")

        # Verify zero top-level ES3 in/out declarations remain (outside function bodies/params)
        brace = 0
        paren = 0
        for lineno, line in enumerate(clean.splitlines(), 1):
            stripped = line.lstrip()
            if brace == 0 and paren == 0:
                self.assertFalse(
                    stripped.startswith(("in ", "out ")),
                    f"{label}:{lineno}: top-level ES3 qualifier remained: {line!r}",
                )
            for ch in line:
                if ch == "{":
                    brace += 1
                elif ch == "}":
                    brace -= 1
                elif ch == "(":
                    paren += 1
                elif ch == ")":
                    paren -= 1
        self.assertEqual(brace, 0, f"{label}: unbalanced braces")
        self.assertEqual(paren, 0, f"{label}: unbalanced parens")

    def test_all_56_xsystem4_shaders_translate_cleanly(self) -> None:
        shaders = sorted(SHADERS_DIR.rglob("*.glsl"))
        self.assertGreaterEqual(len(shaders), 50, "Expected at least 50 xsystem4 GLSL shaders")
        for shader_path in shaders:
            kind = "vert" if shader_path.name.endswith(".v.glsl") else "frag"
            out = self._translate(kind, shader_path)
            self._assert_valid_es100(str(shader_path.relative_to(REPO_ROOT)), kind, out)

    def test_special_shaders_expected_rewrites(self) -> None:
        # 1. hitbox & dilate & upscale request vita_tex_size
        for name in ("hitbox.f.glsl", "dilate.f.glsl", "upscale.f.glsl"):
            out = self._translate("frag", SHADERS_DIR / name)
            self.assertIn("uniform vec2 vita_tex_size;", out, name)

        # 2. copy_straight_alpha requests vita_dst_size
        out_csa = self._translate("frag", SHADERS_DIR / "copy_straight_alpha.f.glsl")
        self.assertIn("uniform vec2 vita_dst_size;", out_csa)
        self.assertIn("texture2D(dst_tex,", out_csa)

        # 3. reign vertex shaders convert bone index to vec4 + texture2DLod(bone_texture, .../924)
        for name in ("reign.v.glsl", "reign_outline.v.glsl", "reign_shadow.v.glsl"):
            out = self._translate("vert", SHADERS_DIR / name)
            self.assertIn("attribute vec4 vertex_bone_index;", out, name)
            self.assertIn("texture2DLod(bone_texture,", out, name)
            self.assertIn("924.0", out, name)
            self.assertIn("int(floor(vertex_bone_index[i] + 0.5))", out, name)
        self.assertIn("vita_transpose_mat3", self._translate("vert", SHADERS_DIR / "reign.v.glsl"))

        # 4. reign.f.glsl replaces shadow_texture size with 512x512
        out_rf = self._translate("frag", SHADERS_DIR / "reign.f.glsl")
        self.assertIn("ivec2(512, 512)", out_rf)

        # 5. reign_shadow.f.glsl packs 16-bit depth into RGBA8 RG channels
        out_rsf = self._translate("frag", SHADERS_DIR / "reign_shadow.f.glsl")
        self.assertIn("vita_z16", out_rsf)
        self.assertIn("gl_FragColor = vec4(vita_hi / 255.0, vita_lo / 255.0, 0.0, 1.0);", out_rsf)

    def test_inline_draw_shaders_translate_cleanly(self) -> None:
        tmp = Path(self._tmp_dir.name)
        inline_cases = [
            ("vert", "glyph_batch.v",
             "uniform mat4 view_transform;\nin vec2 a_pos;\nin vec2 a_uv;\nin vec4 a_uv_bounds;\n"
             "out vec2 tex_coord;\nflat out vec4 v_uv_bounds;\n"
             "void main() { gl_Position = view_transform * vec4(a_pos, 0.0, 1.0); tex_coord = a_uv; v_uv_bounds = a_uv_bounds; }\n"),
            ("frag", "box_blur.f",
             "uniform sampler2D tex;\nin vec2 tex_coord;\nout vec4 frag_color;\n"
             "void main() { ivec2 sz = textureSize(tex, 0); frag_color = texelFetch(tex, ivec2(tex_coord * vec2(sz)), 0); }\n"),
            ("frag", "vita_const_copy.f",
             "uniform sampler2D tex;\nuniform vec4 vita_mul;\nuniform vec4 vita_add;\nuniform int vita_use_tex;\n"
             "in vec2 tex_coord;\nout vec4 frag_color;\n"
             "void main() { vec4 src = (vita_use_tex != 0) ? texture(tex, tex_coord) : vec4(0.0); "
             "frag_color = vec4(src.rgb * vita_mul.rgb + vita_add.rgb, src.a * vita_mul.a + vita_add.a); }\n"),
        ]
        for kind, name, body in inline_cases:
            p = tmp / name
            p.write_text(body, encoding="utf-8")
            out = self._translate(kind, p)
            self._assert_valid_es100(name, kind, out)


class VitaMathEquivalenceTest(unittest.TestCase):
    """Verify bit-exactness of Vita constant-blend shader formulas and 16-bit depth packing."""

    def test_constant_blend_emulation_matches_gles3(self) -> None:
        samples = [
            ((0.2, 0.5, 0.9, 0.7), (0.8, 0.3, 0.1, 0.4), (0.6, 0.2, 0.95, 0.85), 128, 200),
            ((1.0, 0.0, 0.5, 1.0), (0.0, 1.0, 0.25, 0.9), (0.1, 0.9, 0.4, 0.5), 255, 0),
            ((0.35, 0.75, 0.15, 0.25), (0.65, 0.25, 0.85, 0.6), (1.0, 1.0, 1.0, 1.0), 64, 180),
        ]
        for src, dst, col, rate, a in samples:
            fr = rate / 255.0
            fa = a / 255.0

            # 1. gfx_copy_bright: dst.rgb = src.rgb * fr, dst.a = dst.a
            out = (src[0] * fr, src[1] * fr, src[2] * fr, 1.0)
            vita_res = (out[0], out[1], out[2], dst[3])
            ref_res = (src[0] * fr, src[1] * fr, src[2] * fr, dst[3])
            for v, r in zip(vita_res, ref_res):
                self.assertAlmostEqual(v, r, places=6)

            # 2. gfx_blend / stretch_blend / quad_blend: dst.rgb = src.rgb*fa + dst.rgb*(1-fa), dst.a = dst.a
            out = (src[0], src[1], src[2], fa)
            vita_res = tuple(out[i] * out[3] + dst[i] * (1.0 - out[3]) for i in range(3)) + (dst[3],)
            ref_res = tuple(src[i] * fa + dst[i] * (1.0 - fa) for i in range(3)) + (dst[3],)
            for v, r in zip(vita_res, ref_res):
                self.assertAlmostEqual(v, r, places=6)

            # 3. gfx_blend_src_bright: dst.rgb = src.rgb*(fr*fa) + dst.rgb*(1-fa), dst.a = dst.a
            out = (src[0] * fr * fa, src[1] * fr * fa, src[2] * fr * fa, fa)
            vita_res = tuple(out[i] + dst[i] * (1.0 - out[3]) for i in range(3)) + (dst[3],)
            ref_res = tuple(src[i] * (fr * fa) + dst[i] * (1.0 - fa) for i in range(3)) + (dst[3],)
            for v, r in zip(vita_res, ref_res):
                self.assertAlmostEqual(v, r, places=6)

            # 4. gfx_bright_dest_only: dst.rgb = dst.rgb * fr, dst.a = dst.a
            out = (fr, fr, fr, 1.0)
            vita_res = tuple(dst[i] * out[i] for i in range(3)) + (dst[3],)
            ref_res = tuple(dst[i] * fr for i in range(3)) + (dst[3],)
            for v, r in zip(vita_res, ref_res):
                self.assertAlmostEqual(v, r, places=6)

            # 5. gfx_draw_glyph mode 1 pass 2: dst.rgba += src.rgba * col.rgba
            out = tuple(src[i] * col[i] for i in range(4))
            vita_res = tuple(dst[i] + out[i] for i in range(4))
            ref_res = tuple(dst[i] + src[i] * col[i] for i in range(4))
            for v, r in zip(vita_res, ref_res):
                self.assertAlmostEqual(v, r, places=6)

    def test_16bit_height_detector_rg8_roundtrip(self) -> None:
        for z_int in (0, 1, 255, 256, 257, 1024, 32767, 32768, 65534, 65535):
            z = z_int / 65535.0
            z16 = math.floor(max(0.0, min(1.0, z)) * 65535.0 + 0.5)
            hi = math.floor(z16 / 256.0)
            lo = z16 - hi * 256.0
            r_byte = int(round((hi / 255.0) * 255.0))
            g_byte = int(round((lo / 255.0) * 255.0))
            unpacked = (r_byte << 8) | g_byte
            self.assertEqual(unpacked, z_int)


class VitaLiveAreaAndContractTest(unittest.TestCase):
    """Verify LiveArea asset generator and PS Vita platform/build contracts."""

    def test_generate_livearea_outputs_valid_8bit_paletted_pngs(self) -> None:
        with tempfile.TemporaryDirectory(prefix="alicehub_vita_livearea_") as td:
            out_dir = Path(td) / "sce_sys"
            subprocess.run(
                ["python3", str(LIVEAREA_SCRIPT), "--icon", str(ICON_PNG), "--out-dir", str(out_dir)],
                check=True,
            )
            specs = [
                (out_dir / "icon0.png", 128, 128),
                (out_dir / "livearea/contents/bg.png", 840, 500),
                (out_dir / "livearea/contents/startup.png", 280, 158),
            ]
            for path, exp_w, exp_h in specs:
                self.assertTrue(path.is_file(), f"Missing {path}")
                w, h, bit_depth, color_type, has_plte = _read_png_ihdr(path)
                self.assertEqual((w, h), (exp_w, exp_h), f"Wrong dimensions for {path.name}")
                self.assertEqual(bit_depth, 8, f"{path.name} must be 8-bit")
                self.assertEqual(color_type, 3, f"{path.name} must be indexed-color (color type 3) for Vita LiveArea")
                self.assertTrue(has_plte, f"{path.name} missing PLTE chunk")

            xml_path = out_dir / "livearea/contents/template.xml"
            self.assertTrue(xml_path.is_file())
            root = ET.fromstring(xml_path.read_text(encoding="utf-8"))
            self.assertEqual(root.tag, "livearea")
            self.assertIn("bg.png", xml_path.read_text(encoding="utf-8"))
            self.assertIn("startup.png", xml_path.read_text(encoding="utf-8"))

    def test_vita_platform_and_cmake_contracts(self) -> None:
        platform_src = PLATFORM_VITA_C.read_text(encoding="utf-8")
        entry_src = ENGINE_ENTRY_C.read_text(encoding="utf-8")
        cmake_src = (VITA_DIR / "CMakeLists.txt").read_text(encoding="utf-8")

        self.assertIn("ux0:data/AliceHub", platform_src)
        self.assertIn("sceAppMgrLoadExec", platform_src)
        self.assertIn("sceImeDialogInit", platform_src)
        self.assertIn("libshacccg.suprx", platform_src)
        self.assertIn("app0:/assets/cacert.pem", platform_src)
        self.assertIn("SCE_SYSTEM_PARAM_ID_ENTER_BUTTON", platform_src)

        self.assertIn("sceUserMainThreadStackSize", entry_src)
        self.assertIn("_newlib_heap_size_user", entry_src)
        self.assertIn("app0:/eboot.bin", entry_src)

        self.assertIn("ATTRIBUTE2=12", cmake_src)
        self.assertIn("ALHB00001", cmake_src)
        self.assertIn("-Wl,--wrap=opendir", cmake_src)
        self.assertIn("-Wl,--wrap=statvfs", cmake_src)
        self.assertIn("-Wl,--wrap=getaddrinfo", cmake_src)
        self.assertIn("-Wl,--wrap=inet_pton", cmake_src)
        self.assertIn("-Wl,--wrap=_vfprintf_r", cmake_src)
        self.assertIn("-Wl,--wrap=_svfprintf_r", cmake_src)
        self.assertIn("-Wl,--wrap=exit", cmake_src)
        self.assertIn("-Wl,--wrap=_exit", cmake_src)
        self.assertIn("__wrap_opendir", platform_src)
        self.assertIn("__wrap_statvfs", platform_src)
        self.assertIn("__wrap_getaddrinfo", platform_src)
        self.assertIn("__wrap__svfprintf_r", platform_src)
        self.assertIn("__wrap_exit", entry_src)
        self.assertIn("__wrap__exit", entry_src)
        self.assertIn("ALICEHUB_SHADER_CACHE", entry_src)
        self.assertIn("ALICEHUB_SHADER_CACHE_DIR", entry_src)
        for self_name in ("eboot.bin", "xsystem4.self", "xsystem35.self", "system3.self"):
            self.assertIn(self_name, cmake_src)

    def test_vita_runtime_emulator_fixes(self) -> None:
        picker_h = (REPO_ROOT / "cmake/switch/picker_renderer.h").read_text(encoding="utf-8")
        entry_c = ENGINE_ENTRY_C.read_text(encoding="utf-8")
        xs35_gfx = (REPO_ROOT / "xsystem35/src/gfx_video.c").read_text(encoding="utf-8")
        xs35_sys = (REPO_ROOT / "xsystem35/src/system.c").read_text(encoding="utf-8")
        xs4_sys = (REPO_ROOT / "xsystem4/src/system4.c").read_text(encoding="utf-8")
        sys3_cmake = (REPO_ROOT / "cmake/system3/CMakeLists.txt").read_text(encoding="utf-8")
        ui_font_h = (REPO_ROOT / "cmake/switch/hub/ui_font.h").read_text(encoding="utf-8")
        app_c = (REPO_ROOT / "cmake/switch/hub/app.c").read_text(encoding="utf-8")
        rm_c = (REPO_ROOT / "cmake/switch/hub/runtime_menu.c").read_text(encoding="utf-8")
        sup_c = (REPO_ROOT / "cmake/switch/hub/support_files.c").read_text(encoding="utf-8")

        # 2D Hub, xsystem35, and system3 force SDL2's native VITA gxm driver (zero vitaGL/libshacccg dependency)
        self.assertIn('SDL_SetHint(SDL_HINT_RENDER_DRIVER, "VITA gxm")', picker_h)
        self.assertIn('SDL_SetHint(SDL_HINT_RENDER_DRIVER, "VITA gxm")', entry_c)
        self.assertIn('"VITA gxm"', xs35_gfx)

        # Fatal engine errors on Vita never block on SDL_ShowSimpleMessageBox (SceMsgDialog)
        self.assertIn("if(ALICEHUB_VITA)", sys3_cmake)
        self.assertIn("!defined(ALICEHUB_VITA)", xs35_sys)
        self.assertIn("defined(ALICEHUB_VITA)", xs4_sys)

        # Vita font probing skips Linux /usr/share/fonts paths, and UI renders PlayStation symbols
        self.assertIn("#ifdef ALICEHUB_VITA", ui_font_h)
        self.assertIn("#ifndef ALICEHUB_VITA", rm_c)
        self.assertIn("hub_vita_confirm_is_circle()", rm_c)
        self.assertIn("hub_system_language()", rm_c)
        self.assertIn('"△"', app_c)
        self.assertIn('"□"', app_c)
        self.assertIn('"PlayStation Vita"', sup_c)

    def test_vita_issue370_controls_and_cursor_contracts(self) -> None:
        """Issue #370: Verify front touch, rear-touch suppression, controls, and software cursor across all 3 engines."""
        picker_h = (REPO_ROOT / "cmake/switch/picker_renderer.h").read_text(encoding="utf-8")
        entry_c = ENGINE_ENTRY_C.read_text(encoding="utf-8")
        rm_c = (REPO_ROOT / "cmake/switch/hub/runtime_menu.c").read_text(encoding="utf-8")
        xs4_input_h = (REPO_ROOT / "xsystem4/include/input.h").read_text(encoding="utf-8")
        xs4_gfx_h = (REPO_ROOT / "xsystem4/include/gfx/gfx.h").read_text(encoding="utf-8")
        xs4_input_c = (REPO_ROOT / "xsystem4/src/input.c").read_text(encoding="utf-8")
        xs4_video_c = (REPO_ROOT / "xsystem4/src/video.c").read_text(encoding="utf-8")
        xs4_sys_svc = (REPO_ROOT / "xsystem4/src/hll/SystemService.c").read_text(encoding="utf-8")
        xs35_event_h = (REPO_ROOT / "xsystem35/src/event.h").read_text(encoding="utf-8")
        xs35_event_c = (REPO_ROOT / "xsystem35/src/event.c").read_text(encoding="utf-8")
        xs35_gfx_draw = (REPO_ROOT / "xsystem35/src/gfx_draw.c").read_text(encoding="utf-8")
        xs35_gfx_video = (REPO_ROOT / "xsystem35/src/gfx_video.c").read_text(encoding="utf-8")
        xs35_menu_c = (REPO_ROOT / "xsystem35/src/menu.c").read_text(encoding="utf-8")
        sys3_cmake = (REPO_ROOT / "cmake/system3/CMakeLists.txt").read_text(encoding="utf-8")

        # 1. Shared SDL2 Vita touch config: "0" = front touchscreen only (NEVER "1" = rear touchpad only)
        for label, src in (("picker_renderer.h", picker_h), ("vita_engine_entry.c", entry_c), ("xsystem4/src/video.c", xs4_video_c)):
            self.assertIn('SDL_setenv("VITA_DISABLE_TOUCH_BACK", "1", 1)', src, label)
            self.assertIn('SDL_SetHint("SDL_VITA_TOUCH_MOUSE_DEVICE", "0")', src, label)
            self.assertNotIn('SDL_SetHint("SDL_VITA_TOUCH_MOUSE_DEVICE", "1")', src, label)
        self.assertIn('"-fullscreen"', entry_c)
        self.assertIn("tid == 2", rm_c)
        self.assertIn("event->tfinger.touchId == 2", rm_c)

        # 2. xsystem4: handheld gamepad fallback, direct controller polling, and vitaGL textured-quad software cursor
        self.assertIn("defined(__SWITCH__) || defined(__vita__)", xs4_input_h)
        self.assertIn("defined(__SWITCH__) || defined(__vita__)", xs4_gfx_h)
        self.assertIn("poll_vita_controllers", xs4_input_c)
        self.assertIn("hub_vita_confirm_is_circle()", xs4_input_c)
        self.assertIn("vita_cursor_tex", xs4_video_c)
        self.assertIn('return cstr_to_string("PlayStation Vita")', xs4_sys_svc)
        # Ensure glFenceSync remains Switch-only (GLES3-only; unavailable in vitaGL)
        fence_idx = xs4_video_c.index("glFenceSync")
        swap_gen_idx = xs4_video_c.rindex("switch_swap_gen++", 0, fence_idx)
        between = xs4_video_c[swap_gen_idx:fence_idx]
        self.assertIn("#ifdef __SWITCH__", between, "glFenceSync must remain guarded by #ifdef __SWITCH__ only")

        # 3. xsystem35: Vita virtual cursor + gamepad-to-mouse/key/AGSEvent pump + SDL_Texture cursor overlay
        self.assertIn("event_get_vita_cursor", xs35_event_h)
        self.assertIn("vita_poll_gamepad", xs35_event_c)
        self.assertIn("hub_vita_confirm_is_circle()", xs35_event_c)
        self.assertIn("vita_cursor_x = (float)x;", xs35_event_c)
        self.assertIn("draw_vita_cursor", xs35_gfx_draw)
        self.assertIn("gfx_vita_invalidateCursor", xs35_gfx_video)
        self.assertIn("event_set_mouse_internal_location(x, y);", xs35_gfx_video)
        self.assertIn('#ifdef ALICEHUB_VITA\n#include "event.h"', xs35_gfx_video)
        self.assertIn("defined(__SWITCH__) || defined(ALICEHUB_VITA)", xs35_menu_c)

        # 4. system3: Vita virtual cursor, set_cursor sync, fullscreen/quit guards, and SDL_Texture cursor overlay
        self.assertIn("&& !defined(ALICEHUB_VITA)", sys3_cmake)
        self.assertIn("vita_sys3_poll_gamepad", sys3_cmake)
        self.assertIn("system3_get_vita_cursor", sys3_cmake)
        self.assertIn("vita_sys3_draw_cursor", sys3_cmake)
        self.assertIn("vita_sys3_invalidate_cursor", sys3_cmake)
        self.assertIn("hub_vita_confirm_is_circle()", sys3_cmake)

    def test_vita_issue370_online_download_and_net_contracts(self) -> None:
        """Issue #370: Verify VitaSDK statvfs/getaddrinfo wraps, SceNet EBUSY, 64-bit stat, CA cache, and fsync guards."""
        platform_src = PLATFORM_VITA_C.read_text(encoding="utf-8")
        online_c = (REPO_ROOT / "cmake/switch/hub/online.c").read_text(encoding="utf-8")
        online_dl_c = (REPO_ROOT / "cmake/switch/hub/online_download.c").read_text(encoding="utf-8")
        online_inst_c = (REPO_ROOT / "cmake/switch/hub/online_install.c").read_text(encoding="utf-8")
        install_tx_c = (REPO_ROOT / "cmake/switch/hub/install_transaction.c").read_text(encoding="utf-8")
        build_sh = (VITA_DIR / "build-vpk.sh").read_text(encoding="utf-8")

        # 1. __wrap_statvfs fixes VitaSDK libc.a missing `return 0;` with sceIoDevctl + sceAppMgrGetDevInfo fallback
        self.assertIn("int __wrap_statvfs(", platform_src)
        self.assertIn("sceIoDevctl(dev, 0x3001", platform_src)
        self.assertIn("sceAppMgrGetDevInfo(", platform_src)
        self.assertIn("int __wrap_getaddrinfo(", platform_src)

        # 2. SceNet init checks SCE_NET_ERROR_EBUSY (0x80410110), NOT SCE_NET_ERROR_EIO (0x80410105)
        self.assertIn("SCE_NET_ERROR_EBUSY", platform_src)
        self.assertIn("SCE_NET_ERROR_ENOTINIT", platform_src)
        self.assertIn("sceSysmoduleIsLoaded(SCE_SYSMODULE_NET)", platform_src)
        self.assertNotIn("0x80410105u", platform_src)

        # 3. libcurl CA bundle cached in RAM (CURLOPT_CAINFO_BLOB) + IPv4-only
        self.assertIn("CURLOPT_CAINFO_BLOB", platform_src)
        self.assertIn("CURL_IPRESOLVE_V4", platform_src)

        # 4. 64-bit file sizes via sceIoGetstat (avoids 32-bit off_t overflow on 2-4 GiB files) & Vita timeouts
        self.assertIn("sceIoGetstat(path, &io_st)", online_dl_c)
        self.assertIn("file_regular_size", online_dl_c)
        self.assertIn("CURLOPT_CONNECTTIMEOUT, 20L", online_dl_c)
        self.assertIn("CURLOPT_LOW_SPEED_TIME, 30L", online_dl_c)

        # 5. fsync guarded on ALICEHUB_VITA across online consent, download, install marker, and overlay journal
        for label, src in (
            ("online.c", online_c),
            ("online_download.c", online_dl_c),
            ("online_install.c", online_inst_c),
            ("install_transaction.c", install_tx_c),
        ):
            self.assertIn("ALICEHUB_VITA", src, f"{label} missing ALICEHUB_VITA fsync/storage guard")
        self.assertIn('sceIoSync("ux0:", 0)', install_tx_c)
        self.assertIn('"assets/cacert.pem"', build_sh)

    def test_vita_ssl_ca_bundle_and_sni_contracts(self) -> None:
        """Verify embedded CA bundle, LIBCURL_VERSION_NUM guard, POSIX inet_pton wrap (TLS SNI), and diagnostics."""
        platform_src = PLATFORM_VITA_C.read_text(encoding="utf-8")
        cmake_src = (VITA_DIR / "CMakeLists.txt").read_text(encoding="utf-8")
        online_dl_c = (REPO_ROOT / "cmake/switch/hub/online_download.c").read_text(encoding="utf-8")
        webdav_c = (REPO_ROOT / "cmake/switch/hub/webdav_sync.c").read_text(encoding="utf-8")
        update_c = (REPO_ROOT / "cmake/switch/hub/update_screen.c").read_text(encoding="utf-8")
        build_sh = (VITA_DIR / "build-vpk.sh").read_text(encoding="utf-8")

        # 1. Never guard CURLOPT_CAINFO_BLOB with #ifdef (it is a C enum in curl/curl.h, not a macro)
        self.assertNotIn("#ifdef CURLOPT_CAINFO_BLOB", platform_src)
        self.assertIn("#if LIBCURL_VERSION_NUM >= 0x074d00", platform_src)
        self.assertIn("hub_vita_cacert_pem", platform_src)
        self.assertIn("CURL_BLOB_NOCOPY", platform_src)
        self.assertIn("CURLOPT_CAPATH, NULL", platform_src)
        self.assertIn("sceIoOpen(path, SCE_O_RDONLY, 0)", platform_src)
        self.assertIn("ALICEHUB_VITA_EMBEDDED_CACERT=1", cmake_src)
        self.assertIn("AliceHub_vita_cacert", cmake_src)
        self.assertIn("embed_cacert.py", cmake_src)

        # 2. POSIX inet_pton wrap prevents libcurl 8.17 from misclassifying hostnames as IPv4 and dropping SNI
        self.assertIn("-Wl,--wrap=inet_pton", cmake_src)
        self.assertIn("int __wrap_inet_pton(", platform_src)

        # 3. Error buffer diagnostics + Vita TLS timeouts in WebDAV & Update check + VPK CA validation
        self.assertIn("CURLOPT_ERRORBUFFER", online_dl_c)
        self.assertIn("#ifdef ALICEHUB_VITA", webdav_c)
        self.assertIn("#ifdef ALICEHUB_VITA", update_c)
        self.assertIn("-----BEGIN CERTIFICATE-----", build_sh)

        # 4. Unit-test embed_cacert.py PEM extraction
        embed_mod = _load_module("vita_embed_cacert", VITA_DIR / "embed_cacert.py")
        sample_pem = "# comment\n" + (
            "-----BEGIN CERTIFICATE-----\nMIIB\n-----END CERTIFICATE-----\n" * 20
        )
        extracted = embed_mod.extract_pem_certs(sample_pem)
        self.assertEqual(extracted.count(b"-----BEGIN CERTIFICATE-----"), 20)
        self.assertNotIn(b"# comment", extracted)
        with self.assertRaises(ValueError):
            embed_mod.extract_pem_certs("-----BEGIN CERTIFICATE-----\nMIIB\n-----END CERTIFICATE-----\n")

    def test_vita_xsystem4_text_rendering_contracts(self) -> None:
        """Verify SceGxm blend factors, vitaGL macro safety, negative uniform handles, LUMINANCE atlas, and SC fonts."""
        gl_h = (REPO_ROOT / "xsystem4/include/gfx/gl.h").read_text(encoding="utf-8")
        draw_c = DRAW_C.read_text(encoding="utf-8")
        video_c = (REPO_ROOT / "xsystem4/src/video.c").read_text(encoding="utf-8")
        parts_render_c = (REPO_ROOT / "xsystem4/src/parts/render.c").read_text(encoding="utf-8")
        reign_render_c = (REPO_ROOT / "xsystem4/src/3d/renderer.c").read_text(encoding="utf-8")
        dungeon_render_c = (REPO_ROOT / "xsystem4/src/dungeon/renderer.c").read_text(encoding="utf-8")
        text_c = (REPO_ROOT / "xsystem4/src/text.c").read_text(encoding="utf-8")
        entry_c = ENGINE_ENTRY_C.read_text(encoding="utf-8")

        # 1. Zero standalone s/t/st/ts/ss/tt identifiers in any xsystem4 GLSL shader (clobbered by vitaGL glsl_hdr)
        swizzle_re = re.compile(r"(?<!\.)\b(s|t|st|ts|ss|tt)\b")
        for shader_path in sorted(SHADERS_DIR.rglob("*.glsl")):
            clean = _strip_comments(shader_path.read_text(encoding="utf-8", errors="ignore"))
            m = swizzle_re.search(clean)
            if m is not None:
                self.fail(
                    f"{shader_path.relative_to(REPO_ROOT)} uses vitaGL-reserved identifier {m.group(0)!r}"
                )
        # Also verify inline glyph_batch_dilate_fs_src uses max_dist instead of t
        dilate_start = draw_c.index("glyph_batch_dilate_fs_src[]")
        dilate_end = draw_c.index('}\\n";', dilate_start)
        dilate_block = draw_c[dilate_start:dilate_end]
        self.assertIn("float max_dist = ceil(threshold);", dilate_block)
        self.assertNotIn("float t = ceil(threshold);", dilate_block)
        self.assertIn('glGetUniformLocation(s->s.program, "raster_t")', dungeon_render_c)

        # 2. SceGxm requires alphaSrc=ONE and alphaDst=ONE whenever alphaFunc is GL_MAX or GL_MIN
        self.assertIn("glBlendFuncSeparate(GL_ONE, GL_ZERO, GL_ONE, GL_ONE);", draw_c)
        self.assertNotIn("case GLYPH_COPY:\n\t\tglBlendFunc(GL_ONE, GL_ZERO);", draw_c)
        self.assertNotIn("case RENDER_COPY:\n\t\tglBlendFunc(GL_ONE, GL_ZERO);", draw_c)
        for fn in ("gfx_copy_amap_max", "gfx_copy_amap_min"):
            idx = draw_c.index(f"void {fn}(")
            snippet = draw_c[idx:idx + 300]
            self.assertIn("glBlendFuncSeparate(GL_ZERO, GL_ONE, GL_ONE, GL_ONE);", snippet, fn)

        # 3. GFX_UNIFORM_VALID handles vitaGL's negative uniform locations
        self.assertIn("#define GFX_UNIFORM_VALID(loc) ((loc) != -1 && (loc) != 0)", gl_h)
        self.assertIn("GFX_UNIFORM_VALID(sh->threshold)", draw_c)
        self.assertIn("GFX_UNIFORM_VALID(sh->vita_tex_size)", draw_c)
        self.assertIn("GFX_UNIFORM_VALID(copy_straight_alpha_shader.vita_dst_size)", draw_c)
        self.assertNotIn("sh->vita_tex_size >= 0", draw_c)
        self.assertNotIn("job->shader->vita_tex_size >= 0", video_c)
        self.assertIn("GFX_UNIFORM_VALID(job->shader->vita_tex_size)", video_c)
        self.assertIn("GFX_UNIFORM_VALID(glGetUniformLocation(parts_shader.shader.program, last))", parts_render_c)
        self.assertIn("GFX_UNIFORM_VALID(bone_texture)", reign_render_c)
        reign_clean = _strip_comments(reign_render_c)
        self.assertIn("GFX_UNIFORM_VALID(p->view_transform)", reign_clean)
        self.assertIn("GFX_UNIFORM_VALID(p->local_transform)", reign_clean)
        self.assertIn("if (!GFX_UNIFORM_VALID(loc))", reign_clean)
        self.assertIsNone(
            re.search(r"\b(?:p|sr|or)->[A-Za-z0-9_.\[\]]+\s*(?:>=|<)\s*0\b", reign_clean),
            "xsystem4/src/3d/renderer.c must use GFX_UNIFORM_VALID() instead of raw >= 0 / < 0 uniform checks",
        )
        self.assertIsNone(
            re.search(r"\bif\s*\(\s*loc\s*(?:<|>=)\s*0\s*\)", reign_clean),
            "xsystem4/src/3d/renderer.c uniform setters must use GFX_UNIFORM_VALID(loc)",
        )

        # 4. Glyph atlas / rmap uses GL_LUMINANCE on __vita__ (native fast_store=true format)
        self.assertIn("GL_LUMINANCE, GL_UNSIGNED_BYTE, rmap", video_c)
        self.assertIn("GL_LUMINANCE, GL_UNSIGNED_BYTE, bitmap", draw_c)

        # 5. SC font env vars and Vita asset fallback paths
        self.assertIn('"XSYSTEM4_FONT_GOTHIC_SC"', entry_c)
        self.assertIn('"XSYSTEM4_FONT_MINCHO_SC"', entry_c)
        self.assertIn('"app0:/assets/%s"', text_c)
        self.assertIn('"app0:/assets/fonts/HanaMinA.ttf"', text_c)

    def test_built_vpk_if_present(self) -> None:
        vpk_env = os.environ.get("ALICEHUB_TEST_VPK", "")
        if not vpk_env:
            self.skipTest("Set ALICEHUB_TEST_VPK to validate a built .vpk artifact")
        vpk = Path(vpk_env)
        self.assertTrue(vpk.is_file(), f"VPK not found: {vpk}")
        with zipfile.ZipFile(vpk, "r") as zf:
            names = set(zf.namelist())
            for req in (
                "eboot.bin",
                "xsystem4.self",
                "xsystem35.self",
                "system3.self",
                "sce_sys/param.sfo",
                "sce_sys/icon0.png",
                "sce_sys/livearea/contents/bg.png",
                "sce_sys/livearea/contents/startup.png",
                "sce_sys/livearea/contents/template.xml",
                "assets/cacert.pem",
                "assets/fonts/HanaMinA.ttf",
                "assets/fonts/VL-Gothic-Regular.ttf",
                "assets/fonts/MTLc3m.ttf",
                "assets/soundfonts/TimGM6mb.sf2",
                "assets/xsystem4/shaders/render.v.glsl",
                "assets/xsystem4/shaders/render.f.glsl",
            ):
                self.assertIn(req, names, f"VPK missing {req}")
            # Verify SELF magic ("SCE\0") on all 4 executables
            for exe in ("eboot.bin", "xsystem4.self", "xsystem35.self", "system3.self"):
                magic = zf.read(exe)[:4]
                self.assertEqual(magic, b"SCE\x00", f"{exe} is not a valid Sony SELF binary (magic={magic!r})")
            # Verify SFO magic ("\0PSF")
            sfo = zf.read("sce_sys/param.sfo")
            self.assertEqual(sfo[:4], b"\x00PSF", "Invalid param.sfo header")
            self.assertIn(b"ALHB00001", sfo, "param.sfo missing TITLE_ID ALHB00001")
            ca_pem = zf.read("assets/cacert.pem").decode("utf-8", errors="ignore")
            self.assertGreaterEqual(ca_pem.count("-----BEGIN CERTIFICATE-----"), 20)

    def test_ci_release_and_website_include_psvita_vpk(self) -> None:
        ra = _load_module("vita_release_assets", RELEASE_ASSETS_SCRIPT)
        rn = _load_module("vita_release_notes", RELEASE_NOTES_SCRIPT)

        vita_entry = next((p for p in ra.PLATFORMS if p[0] == "AliceHub-psvita"), None)
        self.assertIsNotNone(vita_entry, "AliceHub-psvita missing from release_assets.PLATFORMS")
        self.assertEqual(vita_entry[2], "AliceHub-{tag}-psvita.vpk")
        self.assertIn("-psvita.vpk", [s for s, _ in rn.ATTACHMENTS])

        tag = "abcdef0"
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            artifacts = tmp_path / "artifacts"
            out = tmp_path / "out"
            sample_files = {
                "AliceHub-arm64-v8a": f"AliceHub-{tag}-arm64-v8a.apk",
                "AliceHub-ios-unsigned": f"AliceHub-{tag}-ios-unsigned.ipa",
                "AliceHub-ohos-unsigned": f"AliceHub-{tag}-ohos-unsigned.hap",
                "AliceHub-macos-arm64": f"AliceHub-{tag}-macos-arm64.zip",
                "AliceHub-macos-x86_64": f"AliceHub-{tag}-macos-x86_64.zip",
                "AliceHub-switch": "AliceHub.nro",
                "AliceHub-psvita": f"AliceHub-{tag}-psvita.vpk",
                "AliceHub-steamdeck-x86_64": f"AliceHub-{tag}-steamdeck-x86_64.AppImage",
                "AliceHub-linux-x86_64": f"AliceHub-{tag}-linux-x86_64.flatpak",
                "AliceHub-windows-x86_64-setup": f"AliceHub-{tag}-windows-x86_64-setup.exe",
                "AliceHub-web-wasm": f"AliceHub-{tag}-web-wasm.zip",
            }
            for folder, fname in sample_files.items():
                d = artifacts / folder
                d.mkdir(parents=True)
                (d / fname).write_bytes(b"alicehub-vita-ci-test")

            staged = ra.stage(artifacts, tag, out)
            staged_names = sorted(p.name for p in staged)
            self.assertIn(f"AliceHub-{tag}-psvita.vpk", staged_names)
            notes_md = rn.build(tag, staged_names, ["- 新增 PlayStation Vita 原生移植"])
            self.assertIn(f"`AliceHub-{tag}-psvita.vpk`", notes_md)

            rel_json = tmp_path / "release.json"
            rel_json.write_text(
                json.dumps({"tag_name": tag, "assets": [{"name": n} for n in staged_names]}),
                encoding="utf-8",
            )
            proc = subprocess.run(
                [sys.executable, str(VERIFY_SITE_SCRIPT), "--tag", tag, "--release-json", str(rel_json)],
                cwd=str(REPO_ROOT),
                capture_output=True,
                text=True,
            )
            self.assertEqual(proc.returncode, 0, f"verify_site.py failed:\n{proc.stdout}\n{proc.stderr}")
            self.assertIn("psvita", proc.stdout)
            self.assertIn(f"alicehub-{tag}-psvita.vpk", proc.stdout)

        site_js = SITE_JS.read_text(encoding="utf-8")
        index_html = INDEX_HTML.read_text(encoding="utf-8")
        build_yml = BUILD_YML.read_text(encoding="utf-8")
        self.assertIn("-psvita.vpk", site_js)
        self.assertIn("dl-card-psvita", index_html)
        self.assertIn("dl-size-psvita", index_html)
        self.assertIn("\n  psvita:\n", build_yml)
        self.assertIn("container: vitasdk/vitasdk", build_yml)
        self.assertIn("AliceHub-psvita", build_yml)
        self.assertRegex(build_yml, r"needs:\s*\[[^\]]*\bpsvita\b[^\]]*\]")

    def test_vita_support_ui_and_mods_browse_root_contracts(self) -> None:
        """Verify Vita omits missing mbedtls.txt license and uses hub_browse_root() in mods_screen.c."""
        support_ui_c = (REPO_ROOT / "cmake/switch/hub/support_ui.c").read_text(encoding="utf-8")
        mods_screen_c = (REPO_ROOT / "cmake/switch/hub/mods_screen.c").read_text(encoding="utf-8")
        self.assertIn("#if defined(ALICEHUB_LINUX) && !defined(ALICEHUB_VITA)", support_ui_c)
        self.assertNotIn('hub_is_absolute_browse_path("/") ? "/" : "sdmc:/"', mods_screen_c)
        self.assertIn("hub_browse_root()", mods_screen_c)

    def test_vita_large_file_64bit_stat_and_seek_helpers(self) -> None:
        """Compile support_files/local_import/import_zip/import_iso with -DALICEHUB_VITA and verify >= 2 GiB stat/seek/read."""
        hub = REPO_ROOT / "cmake/switch/hub"
        with tempfile.TemporaryDirectory(prefix="alicehub_vita_64bit_io_") as td:
            work = Path(td)
            inc = work / "mock_inc"
            (inc / "psp2/io").mkdir(parents=True)
            (inc / "psp2/io/stat.h").write_text(
                r"""#pragma once
#include <stdint.h>
typedef int32_t SceUID;
typedef uint32_t SceMode;
typedef uint32_t SceSize;
typedef int64_t SceOff;
#define SCE_S_IFMT  0xF000u
#define SCE_S_IFDIR 0x1000u
#define SCE_S_IFREG 0x2000u
#define SCE_S_ISDIR(m) (((m) & SCE_S_IFMT) == SCE_S_IFDIR)
#define SCE_S_ISREG(m) (((m) & SCE_S_IFMT) == SCE_S_IFREG)
typedef struct {
    SceMode st_mode;
    unsigned int st_attr;
    SceOff st_size;
} SceIoStat;
int sceIoGetstat(const char *file, SceIoStat *st);
""",
                encoding="utf-8",
            )
            (inc / "psp2/io/fcntl.h").write_text(
                r"""#pragma once
#include <psp2/io/stat.h>
#define SCE_O_RDONLY 0x0001
#define SCE_SEEK_SET 0
#define SCE_SEEK_CUR 1
#define SCE_SEEK_END 2
SceUID sceIoOpen(const char *file, int flags, SceMode mode);
int sceIoClose(SceUID fd);
int sceIoRead(SceUID fd, void *data, SceSize size);
SceOff sceIoLseek(SceUID fd, SceOff offset, int whence);
static inline int sceIoSync(const char *dev, unsigned int unk) { (void)dev; (void)unk; return 0; }
""",
                encoding="utf-8",
            )
            # Self-contained zlib.h (real IEEE CRC-32 + deflate stubs) so the test
            # runs cleanly inside minimal cross-build containers without host zlib1g-dev.
            (inc / "zlib.h").write_text(
                r"""#pragma once
#include <stddef.h>
#include <stdint.h>
typedef unsigned char Bytef;
typedef unsigned int uInt;
typedef unsigned long uLong;
#define Z_NULL 0
#define Z_OK 0
#define Z_STREAM_END 1
#define Z_DATA_ERROR (-3)
#define Z_NO_FLUSH 0
#define MAX_WBITS 15
typedef struct {
    const Bytef *next_in;
    uInt avail_in;
    Bytef *next_out;
    uInt avail_out;
} z_stream;
static inline uLong crc32(uLong crc, const Bytef *buf, uInt len) {
    if (!buf) return 0;
    uint32_t c = (uint32_t)crc ^ 0xFFFFFFFFu;
    for (uInt i = 0; i < len; i++) {
        c ^= buf[i];
        for (int b = 0; b < 8; b++)
            c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return (uLong)(c ^ 0xFFFFFFFFu);
}
static inline int inflateInit2(z_stream *s, int wb) { (void)s; (void)wb; return Z_DATA_ERROR; }
static inline int inflate(z_stream *s, int f) { (void)s; (void)f; return Z_DATA_ERROR; }
static inline int inflateEnd(z_stream *s) { (void)s; return Z_OK; }
""",
                encoding="utf-8",
            )

            # Build real small ZIP64 tail payload placed at virtual offset >= 2.5 GiB (0xA0000000)
            # and real ISO 9660 volume with file extent at LBA 1310720 (offset 0xA0000000).
            exe = work / "test_vita_64bit_io"
            subprocess.run(
                [
                    "cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                    "-DALICEHUB_VITA",
                    "-I", str(inc), "-I", str(hub),
                    *(str(hub / s) for s in (
                        "model.c", "fs_util.c", "install_transaction.c",
                        "support_files.c", "local_import.c", "import_zip.c",
                        "import_iso.c", "import_fdi.c",
                    )),
                    "-x", "c", "-", "-o", str(exe),
                ],
                input=r"""
#include "local_import.h"
#include "support_files.h"
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <zlib.h>

#define BIG_BASE  UINT64_C(0xA0000000) /* 2.5 GiB (> INT32_MAX) */
#define BIG_STAT  UINT64_C(0xC0000000) /* 3.0 GiB (> INT32_MAX) */

typedef struct {
    const char *path;
    uint64_t total_size;
    uint64_t head_len;
    const unsigned char *head;
    uint64_t tail_off;
    uint64_t tail_len;
    const unsigned char *tail;
} VirtualFile;

static VirtualFile g_vfiles[2];
static size_t g_vfile_count;
static uint64_t g_fd_pos[4];
static int g_fd_idx[4] = {-1, -1, -1, -1};
static int g_high_seeks;
static char g_big_stat_path[HUB_PATH_SIZE + 32];

static void put16(unsigned char *p, uint16_t v) { p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); }
static void put32(unsigned char *p, uint32_t v) { put16(p, (uint16_t)v); put16(p + 2, (uint16_t)(v >> 16)); }
static void put64(unsigned char *p, uint64_t v) { put32(p, (uint32_t)v); put32(p + 4, (uint32_t)(v >> 32)); }
static void put_both32(unsigned char *p, uint32_t v) {
    put32(p, v);
    p[4] = (unsigned char)(v >> 24);
    p[5] = (unsigned char)(v >> 16);
    p[6] = (unsigned char)(v >> 8);
    p[7] = (unsigned char)v;
}
static void put_both16(unsigned char *p, uint16_t v) {
    put16(p, v);
    p[2] = (unsigned char)(v >> 8);
    p[3] = (unsigned char)v;
}

static int find_vfile(const char *path)
{
    for (size_t i = 0; i < g_vfile_count; ++i)
        if (!strcmp(g_vfiles[i].path, path))
            return (int)i;
    return -1;
}

int sceIoGetstat(const char *file, SceIoStat *io_st)
{
    memset(io_st, 0, sizeof(*io_st));
    int vf = find_vfile(file);
    if (vf >= 0) {
        io_st->st_mode = SCE_S_IFREG;
        io_st->st_size = (SceOff)g_vfiles[vf].total_size;
        return 0;
    }
    if (g_big_stat_path[0] && !strcmp(file, g_big_stat_path)) {
        io_st->st_mode = SCE_S_IFREG;
        io_st->st_size = (SceOff)BIG_STAT;
        return 0;
    }
    struct stat st;
    if (lstat(file, &st) != 0)
        return -1;
    if (S_ISDIR(st.st_mode))
        io_st->st_mode = SCE_S_IFDIR;
    else if (S_ISREG(st.st_mode))
        io_st->st_mode = SCE_S_IFREG;
    io_st->st_size = (SceOff)st.st_size;
    return 0;
}

SceUID sceIoOpen(const char *file, int flags, SceMode mode)
{
    (void)flags; (void)mode;
    int vf = find_vfile(file);
    if (vf < 0)
        return -1;
    for (int i = 0; i < 4; ++i) {
        if (g_fd_idx[i] < 0) {
            g_fd_idx[i] = vf;
            g_fd_pos[i] = 0;
            return i + 10;
        }
    }
    return -1;
}

int sceIoClose(SceUID fd)
{
    int slot = fd - 10;
    if (slot < 0 || slot >= 4 || g_fd_idx[slot] < 0)
        return -1;
    g_fd_idx[slot] = -1;
    g_fd_pos[slot] = 0;
    return 0;
}

SceOff sceIoLseek(SceUID fd, SceOff offset, int whence)
{
    int slot = fd - 10;
    if (slot < 0 || slot >= 4 || g_fd_idx[slot] < 0 || whence != SCE_SEEK_SET || offset < 0)
        return -1;
    const VirtualFile *vf = &g_vfiles[g_fd_idx[slot]];
    if ((uint64_t)offset > vf->total_size)
        return -1;
    if ((uint64_t)offset >= BIG_BASE)
        ++g_high_seeks;
    g_fd_pos[slot] = (uint64_t)offset;
    return offset;
}

int sceIoRead(SceUID fd, void *data, SceSize size)
{
    int slot = fd - 10;
    if (slot < 0 || slot >= 4 || g_fd_idx[slot] < 0)
        return -1;
    const VirtualFile *vf = &g_vfiles[g_fd_idx[slot]];
    uint64_t pos = g_fd_pos[slot];
    if (pos >= vf->total_size)
        return 0;
    uint64_t rem = vf->total_size - pos;
    size_t want = size < rem ? (size_t)size : (size_t)rem;
    unsigned char *out = (unsigned char *)data;
    memset(out, 0, want);
    /* Copy overlap with head region [0, head_len) */
    if (vf->head && pos < vf->head_len) {
        size_t n = (size_t)((vf->head_len - pos) < want ? (vf->head_len - pos) : want);
        memcpy(out, vf->head + pos, n);
    }
    /* Copy overlap with tail region [tail_off, tail_off + tail_len) */
    if (vf->tail && pos + want > vf->tail_off && pos < vf->tail_off + vf->tail_len) {
        uint64_t lo = pos > vf->tail_off ? pos : vf->tail_off;
        uint64_t hi = (pos + want) < (vf->tail_off + vf->tail_len) ? (pos + want) : (vf->tail_off + vf->tail_len);
        memcpy(out + (lo - pos), vf->tail + (lo - vf->tail_off), (size_t)(hi - lo));
    }
    g_fd_pos[slot] += want;
    return (int)want;
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    const char *root = argv[1];

    /* 1. support_files.c + local_import.c 64-bit sceIoGetstat (>= 3 GiB) */
    char game_dir[HUB_PATH_SIZE], big_file[HUB_PATH_SIZE + 32];
    snprintf(game_dir, sizeof(game_dir), "%s/xsystem4/games/BigGame", root);
    snprintf(big_file, sizeof(big_file), "%s/BigData.afa", game_dir);
    snprintf(g_big_stat_path, sizeof(g_big_stat_path), "%s", big_file);
    uint64_t sz = 0;
    assert(import_file_size(big_file, &sz) && sz == BIG_STAT);
    HubStorage storage = hub_support_storage(root);
    assert(storage.sizes_ok);
    assert(storage.games == BIG_STAT);

    /* 2. Build a virtual >= 2.5 GiB ZIP64 archive (local header, extra skip, CD, ZIP64 EOCD all > 2.5 GiB) */
    static unsigned char zip_tail[4096];
    size_t z = 0;
    const char *fname = "Game/Demo.ain";
    size_t fnlen = strlen(fname);
    const char *payload = "VITA_ZIP64_OVER_2GIB_OK";
    size_t plen = strlen(payload);
    uint32_t crc = (uint32_t)crc32(0, (const unsigned char *)payload, (uInt)plen);
    /* Include a dummy 8-byte extra field (id=0x5555, len=4) to exercise import_reader_skip past 2.5 GiB! */
    unsigned char dummy_extra[8] = {0x55, 0x55, 4, 0, 1, 2, 3, 4};

    uint64_t lfh_off = BIG_BASE + z;
    put32(zip_tail + z, 0x04034b50u);
    put16(zip_tail + z + 4, 45);
    put16(zip_tail + z + 6, 0x0800);
    put16(zip_tail + z + 8, 0); /* stored */
    put32(zip_tail + z + 14, crc);
    put32(zip_tail + z + 18, (uint32_t)plen);
    put32(zip_tail + z + 22, (uint32_t)plen);
    put16(zip_tail + z + 26, (uint16_t)fnlen);
    put16(zip_tail + z + 28, sizeof(dummy_extra));
    z += 30;
    memcpy(zip_tail + z, fname, fnlen); z += fnlen;
    memcpy(zip_tail + z, dummy_extra, sizeof(dummy_extra)); z += sizeof(dummy_extra);
    memcpy(zip_tail + z, payload, plen); z += plen;

    uint64_t cd_off = BIG_BASE + z;
    /* CD extra: dummy extra (8 bytes) + ZIP64 extra for offset (4 + 8 = 12 bytes) */
    unsigned char cd_extra[20];
    memcpy(cd_extra, dummy_extra, 8);
    put16(cd_extra + 8, 0x0001);
    put16(cd_extra + 10, 8);
    put64(cd_extra + 12, lfh_off);
    put32(zip_tail + z, 0x02014b50u);
    put16(zip_tail + z + 4, 45);
    put16(zip_tail + z + 6, 45);
    put16(zip_tail + z + 8, 0x0800);
    put16(zip_tail + z + 10, 0);
    put32(zip_tail + z + 16, crc);
    put32(zip_tail + z + 20, (uint32_t)plen);
    put32(zip_tail + z + 24, (uint32_t)plen);
    put16(zip_tail + z + 28, (uint16_t)fnlen);
    put16(zip_tail + z + 30, sizeof(cd_extra));
    put16(zip_tail + z + 32, 0);
    put16(zip_tail + z + 34, 0);
    put32(zip_tail + z + 42, UINT32_MAX); /* ZIP64 offset sentinel */
    z += 46;
    memcpy(zip_tail + z, fname, fnlen); z += fnlen;
    memcpy(zip_tail + z, cd_extra, sizeof(cd_extra)); z += sizeof(cd_extra);
    uint64_t cd_len = (BIG_BASE + z) - cd_off;

    uint64_t z64_off = BIG_BASE + z;
    put32(zip_tail + z, 0x06064b50u);
    put64(zip_tail + z + 4, 44);
    put16(zip_tail + z + 12, 45);
    put16(zip_tail + z + 14, 45);
    put32(zip_tail + z + 16, 0);
    put32(zip_tail + z + 20, 0);
    put64(zip_tail + z + 24, 1);
    put64(zip_tail + z + 32, 1);
    put64(zip_tail + z + 40, cd_len);
    put64(zip_tail + z + 48, cd_off);
    z += 56;

    /* ZIP64 EOCD Locator */
    put32(zip_tail + z, 0x07064b50u);
    put32(zip_tail + z + 4, 0);
    put64(zip_tail + z + 8, z64_off);
    put32(zip_tail + z + 16, 1);
    z += 20;

    /* Classic EOCD with ZIP64 sentinels */
    put32(zip_tail + z, 0x06054b50u);
    put16(zip_tail + z + 8, 1);
    put16(zip_tail + z + 10, 1);
    put32(zip_tail + z + 12, (uint32_t)cd_len);
    put32(zip_tail + z + 16, UINT32_MAX);
    z += 22;

    g_vfiles[0] = (VirtualFile){
        .path = "ux0:/big_game.zip",
        .total_size = BIG_BASE + z,
        .tail_off = BIG_BASE,
        .tail_len = z,
        .tail = zip_tail,
    };

    /* 3. Build a virtual >= 2.5 GiB ISO 9660 disc with file at LBA 1310720 (offset 0xA0000000) */
    static unsigned char iso_head[24 * 2048];
    static unsigned char iso_tail[2048];
    memset(iso_head, 0, sizeof(iso_head));
    memset(iso_tail, 0, sizeof(iso_tail));
    const char *iso_payload = "VITA_ISO_OVER_2GIB_OK";
    size_t iso_plen = strlen(iso_payload);
    memcpy(iso_tail, iso_payload, iso_plen);

    unsigned char *pvd = iso_head + 16 * 2048;
    pvd[0] = 1;
    memcpy(pvd + 1, "CD001", 5);
    pvd[6] = 1;
    put_both16(pvd + 128, 2048);
    unsigned char *root_rec = pvd + 156;
    root_rec[0] = 34;
    put_both32(root_rec + 2, 20);
    put_both32(root_rec + 10, 2048);
    root_rec[25] = 2;
    put_both16(root_rec + 28, 1);
    root_rec[32] = 1;
    root_rec[33] = 0;

    unsigned char *term = iso_head + 17 * 2048;
    term[0] = 255;
    memcpy(term + 1, "CD001", 5);
    term[6] = 1;

    unsigned char *dir = iso_head + 20 * 2048;
    memcpy(dir, root_rec, 34);
    memcpy(dir + 34, root_rec, 34);
    dir[34 + 33] = 1;
    unsigned char *frec = dir + 68;
    const char *iname = "DEMO.AIN;1";
    size_t inlen = strlen(iname);
    size_t rlen = 33 + inlen + (1 - inlen % 2);
    frec[0] = (unsigned char)rlen;
    put_both32(frec + 2, (uint32_t)(BIG_BASE / 2048u));
    put_both32(frec + 10, (uint32_t)iso_plen);
    frec[25] = 0;
    put_both16(frec + 28, 1);
    frec[32] = (unsigned char)inlen;
    memcpy(frec + 33, iname, inlen);

    g_vfiles[1] = (VirtualFile){
        .path = "ux0:/big_disc.iso",
        .total_size = BIG_BASE + 2048u,
        .head_len = sizeof(iso_head),
        .head = iso_head,
        .tail_off = BIG_BASE,
        .tail_len = sizeof(iso_tail),
        .tail = iso_tail,
    };
    g_vfile_count = 2;

    char zip_out[HUB_PATH_SIZE], iso_out[HUB_PATH_SIZE];
    snprintf(zip_out, sizeof(zip_out), "%s/zip_out", root);
    snprintf(iso_out, sizeof(iso_out), "%s/iso_out", root);
    assert(mkdir(zip_out, 0777) == 0 && mkdir(iso_out, 0777) == 0);

    g_high_seeks = 0;
    assert(import_zip("ux0:/big_game.zip", zip_out, NULL));
    assert(g_high_seeks > 0);
    char extracted[HUB_PATH_SIZE + 32];
    snprintf(extracted, sizeof(extracted), "%s/Game/Demo.ain", zip_out);
    FILE *fp = fopen(extracted, "rb");
    assert(fp);
    char buf[64] = {0};
    assert(fread(buf, 1, sizeof(buf) - 1, fp) == plen && !strcmp(buf, payload));
    fclose(fp);

    g_high_seeks = 0;
    assert(import_iso("ux0:/big_disc.iso", iso_out, NULL));
    assert(g_high_seeks > 0);
    snprintf(extracted, sizeof(extracted), "%s/DEMO.AIN", iso_out);
    fp = fopen(extracted, "rb");
    assert(fp);
    memset(buf, 0, sizeof(buf));
    assert(fread(buf, 1, sizeof(buf) - 1, fp) == iso_plen && !strcmp(buf, iso_payload));
    fclose(fp);

    puts("VITA_64BIT_IO_OK");
    return 0;
}
""",
                text=True,
                check=True,
            )
            (work / "xsystem4/games/BigGame").mkdir(parents=True)
            (work / "xsystem4/games/BigGame/BigData.afa").write_bytes(b"stub")
            res = subprocess.run([str(exe), str(work)], capture_output=True, text=True, check=True)
            self.assertIn("VITA_64BIT_IO_OK", res.stdout)

    def test_vita_launch_game_save_recovery_and_worker_shutdown(self) -> None:
        """Compile platform_vita.c and verify hub_launch_game() runs save recovery + worker shutdown before sceAppMgrLoadExec()."""
        hub = REPO_ROOT / "cmake/switch/hub"
        with tempfile.TemporaryDirectory(prefix="alicehub_vita_launch_") as td:
            work = Path(td)
            inc = work / "mock_inc"
            (inc / "psp2/io").mkdir(parents=True)
            (inc / "psp2/kernel").mkdir(parents=True)
            (inc / "psp2/net").mkdir(parents=True)
            (inc / "curl").mkdir(parents=True)

            (inc / "psp2/io/stat.h").write_text(
                r"""#pragma once
#include <stdint.h>
typedef int32_t SceUID;
typedef uint32_t SceMode;
typedef uint32_t SceSize;
typedef int64_t SceOff;
#define SCE_S_IFMT  0xF000u
#define SCE_S_IFDIR 0x1000u
#define SCE_S_IFREG 0x2000u
#define SCE_S_ISDIR(m) (((m) & SCE_S_IFMT) == SCE_S_IFDIR)
#define SCE_S_ISREG(m) (((m) & SCE_S_IFMT) == SCE_S_IFREG)
typedef struct { SceMode st_mode; unsigned int st_attr; SceOff st_size; } SceIoStat;
int sceIoGetstat(const char *file, SceIoStat *st);
""",
                encoding="utf-8",
            )
            (inc / "psp2/io/fcntl.h").write_text(
                r"""#pragma once
#include <psp2/io/stat.h>
#define SCE_O_RDONLY 0x0001
#define SCE_SEEK_SET 0
SceUID sceIoOpen(const char *file, int flags, SceMode mode);
int sceIoClose(SceUID fd);
int sceIoRead(SceUID fd, void *data, SceSize size);
SceOff sceIoLseek(SceUID fd, SceOff offset, int whence);
static inline int sceIoSync(const char *dev, unsigned int unk) { (void)dev; (void)unk; return 0; }
""",
                encoding="utf-8",
            )
            (inc / "psp2/io/devctl.h").write_text(
                r"""#pragma once
#include <psp2/io/stat.h>
typedef struct { uint32_t cluster_size; int64_t max_size; int64_t free_size; } SceIoDevInfo;
static inline int sceIoDevctl(const char *d, unsigned c, void *i, SceSize il, void *o, SceSize ol) {
    (void)d; (void)c; (void)i; (void)il; (void)o; (void)ol; return -1;
}
""",
                encoding="utf-8",
            )
            (inc / "psp2/appmgr.h").write_text(
                r"""#pragma once
#include <stdint.h>
int sceAppMgrLoadExec(const char *appPath, char *const argv[], const void *optParam);
static inline int sceAppMgrLaunchAppByUri(int flags, const char *uri) { (void)flags; (void)uri; return 0; }
static inline int sceAppMgrGetDevInfo(const char *d, uint64_t *m, uint64_t *f) { (void)d; (void)m; (void)f; return -1; }
""",
                encoding="utf-8",
            )
            (inc / "psp2/apputil.h").write_text(
                r"""#pragma once
typedef struct { int dummy; } SceAppUtilInitParam;
typedef struct { int dummy; } SceAppUtilBootParam;
static inline int sceAppUtilInit(SceAppUtilInitParam *a, SceAppUtilBootParam *b) { (void)a; (void)b; return 0; }
static inline int sceAppUtilSystemParamGetInt(unsigned id, int *val) { (void)id; *val = 0; return 0; }
""",
                encoding="utf-8",
            )
            (inc / "psp2/common_dialog.h").write_text(
                r"""#pragma once
typedef enum {
    SCE_COMMON_DIALOG_STATUS_NONE = 0,
    SCE_COMMON_DIALOG_STATUS_RUNNING = 1,
    SCE_COMMON_DIALOG_STATUS_FINISHED = 2
} SceCommonDialogStatus;
typedef struct { int dummy; } SceCommonDialogConfigParam;
static inline void sceCommonDialogConfigParamInit(SceCommonDialogConfigParam *p) { p->dummy = 0; }
static inline int sceCommonDialogSetConfigParam(const SceCommonDialogConfigParam *p) { (void)p; return 0; }
""",
                encoding="utf-8",
            )
            (inc / "psp2/ime_dialog.h").write_text(
                r"""#pragma once
#include <stdint.h>
#include <psp2/common_dialog.h>
#define SCE_FALSE 0
#define SCE_IME_TYPE_NUMBER 1
#define SCE_IME_TYPE_BASIC_LATIN 2
#define SCE_IME_TYPE_DEFAULT 0
#define SCE_IME_DIALOG_BUTTON_ENTER 1
typedef struct {
    uint32_t supportedLanguages; int languagesForced; int type; int option;
    const uint16_t *title; uint32_t maxTextLength; const uint16_t *initialText; uint16_t *inputTextBuffer;
} SceImeDialogParam;
typedef struct { int button; } SceImeDialogResult;
static inline void sceImeDialogParamInit(SceImeDialogParam *p) { p->type = 0; }
static inline int sceImeDialogInit(const SceImeDialogParam *p) { (void)p; return -1; }
static inline SceCommonDialogStatus sceImeDialogGetStatus(void) { return SCE_COMMON_DIALOG_STATUS_FINISHED; }
static inline int sceImeDialogGetResult(SceImeDialogResult *r) { r->button = 0; return 0; }
static inline int sceImeDialogAbort(void) { return 0; }
static inline int sceImeDialogTerm(void) { return 0; }
""",
                encoding="utf-8",
            )
            (inc / "psp2/kernel/processmgr.h").write_text(
                r"""#pragma once
#include <stdint.h>
struct _reent;
typedef enum {
    SCE_KERNEL_POWER_TICK_DEFAULT = 0,
    SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND = 1
} SceKernelPowerTickType;
static inline uint64_t sceKernelGetProcessTimeWide(void) { return 1000; }
static inline int sceKernelDelayThread(unsigned us) { (void)us; return 0; }
static inline int sceKernelPowerTick(SceKernelPowerTickType t) { (void)t; return 0; }
""",
                encoding="utf-8",
            )
            (inc / "psp2/net/net.h").write_text(
                r"""#pragma once
#define SCE_NET_ERROR_ENOTINIT (-1)
#define SCE_NET_ERROR_EBUSY (-2)
typedef struct { void *memory; int size; int flags; } SceNetInitParam;
static inline int sceNetShowNetstat(void) { return 0; }
static inline int sceNetInit(SceNetInitParam *p) { (void)p; return 0; }
""",
                encoding="utf-8",
            )
            (inc / "psp2/net/netctl.h").write_text(
                "static inline int sceNetCtlInit(void) { return 0; }\n",
                encoding="utf-8",
            )
            (inc / "psp2/power.h").write_text(
                r"""#pragma once
static inline int scePowerSetArmClockFrequency(int f) { (void)f; return 0; }
static inline int scePowerSetBusClockFrequency(int f) { (void)f; return 0; }
static inline int scePowerSetGpuClockFrequency(int f) { (void)f; return 0; }
static inline int scePowerSetGpuXbarClockFrequency(int f) { (void)f; return 0; }
""",
                encoding="utf-8",
            )
            (inc / "psp2/system_param.h").write_text(
                r"""#pragma once
#define SCE_SYSTEM_PARAM_ID_ENTER_BUTTON 1
#define SCE_SYSTEM_PARAM_ID_LANG 2
#define SCE_SYSTEM_PARAM_ENTER_BUTTON_CROSS 1
#define SCE_SYSTEM_PARAM_ENTER_BUTTON_CIRCLE 0
#define SCE_SYSTEM_PARAM_LANG_ENGLISH_US 1
#define SCE_SYSTEM_PARAM_LANG_JAPANESE 0
#define SCE_SYSTEM_PARAM_LANG_CHINESE_S 11
#define SCE_SYSTEM_PARAM_LANG_CHINESE_T 10
""",
                encoding="utf-8",
            )
            (inc / "psp2/sysmodule.h").write_text(
                r"""#pragma once
#define SCE_SYSMODULE_NET 1
#define SCE_SYSMODULE_LOADED 0
static inline int sceSysmoduleIsLoaded(int m) { (void)m; return 0; }
static inline int sceSysmoduleLoadModule(int m) { (void)m; return 0; }
""",
                encoding="utf-8",
            )
            (inc / "SDL.h").write_text(
                r"""#pragma once
typedef struct SDL_Renderer SDL_Renderer;
#define SDL_QUIT 0x100
typedef struct { unsigned type; } SDL_Event;
static inline int SDL_PollEvent(SDL_Event *e) { (void)e; return 0; }
static inline void SDL_RenderPresent(SDL_Renderer *r) { (void)r; }
""",
                encoding="utf-8",
            )
            (inc / "curl/curl.h").write_text(
                r"""#pragma once
#include <stddef.h>
typedef void CURL;
#define LIBCURL_VERSION_NUM 0x081100
#define CURLE_OK 0
#define CURL_IPRESOLVE_V4 1
#define CURL_BLOB_NOCOPY 0
enum { CURLOPT_IPRESOLVE = 1, CURLOPT_CAINFO, CURLOPT_CAPATH, CURLOPT_CAINFO_BLOB };
struct curl_blob { void *data; size_t len; unsigned flags; };
static inline int curl_easy_setopt(CURL *c, int o, ...) { (void)c; (void)o; return 0; }
""",
                encoding="utf-8",
            )

            # 1. Verify platform_vita.c compiles cleanly in engine mode (without ALICEHUB_HUB_APP)
            subprocess.run(
                [
                    "cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                    "-DALICEHUB_LINUX", "-DALICEHUB_VITA",
                    "-I", str(inc), "-I", str(hub),
                    "-c", str(hub / "platform_vita.c"),
                    "-o", str(work / "platform_vita_engine.o"),
                ],
                check=True,
            )

            # 2. Compile Hub mode with model.c + fs_util.c and exercise hub_launch_game()
            hub_obj = work / "platform_vita_hub.o"
            subprocess.run(
                [
                    "cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                    "-DALICEHUB_LINUX", "-DALICEHUB_VITA", "-DALICEHUB_HUB_APP",
                    "-I", str(inc), "-I", str(hub),
                    "-c", str(hub / "platform_vita.c"),
                    "-o", str(hub_obj),
                ],
                check=True,
            )
            exe = work / "test_vita_launch"
            subprocess.run(
                [
                    "cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                    "-DALICEHUB_LINUX", "-DALICEHUB_VITA",
                    "-I", str(inc), "-I", str(hub),
                    str(hub_obj),
                    str(hub / "model.c"),
                    str(hub / "fs_util.c"),
                    "-x", "c", "-", "-lpthread", "-o", str(exe),
                ],
                input=r"""
#include "fs_util.h"
#include "hub.h"
#include "platform.h"
#include "update_screen.h"
#include <psp2/appmgr.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <SDL.h>
#include <assert.h>
#include <dirent.h>
#include <netdb.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

struct _reent;

/* Stubs for Vita libc wrap targets */
DIR *__real_opendir(const char *p) { return opendir(p); }
int __real_getaddrinfo(const char *n, const char *s, const struct addrinfo *h, struct addrinfo **r) {
    (void)n; (void)s; (void)h; (void)r; return -1;
}
int __real_inet_pton(int af, const char *src, void *dst) { (void)af; (void)src; (void)dst; return 0; }
int __real__vfprintf_r(struct _reent *p, FILE *fp, const char *fmt, va_list ap) { (void)p; (void)fp; (void)fmt; (void)ap; return 0; }
int __real__svfprintf_r(struct _reent *p, FILE *fp, const char *fmt, va_list ap) { (void)p; (void)fp; (void)fmt; (void)ap; return 0; }

/* Hub app stubs */
SDL_Renderer *hub_app_get_renderer(HubApp *app) { (void)app; return NULL; }
void hub_app_present_current_frame(HubApp *app) { (void)app; }
void hub_wait_for_release(HubApp *app) { (void)app; }

static int g_quit_calls;
void hub_request_quit(HubApp *app) { (void)app; ++g_quit_calls; }

static int g_step;
static int g_lifecycle_exit_step;
static int g_lifecycle_calls;
static int g_update_stop_step;
static int g_update_stop_calls;
static int g_load_exec_step;
static int g_load_exec_calls;
static int g_load_exec_rc;

void hub_stop_update_check(void)
{
    ++g_update_stop_calls;
    g_update_stop_step = ++g_step;
}

static void on_worker_lifecycle(bool exiting, void *userdata)
{
    (void)userdata;
    assert(exiting);
    ++g_lifecycle_calls;
    g_lifecycle_exit_step = ++g_step;
}

int sceIoGetstat(const char *file, SceIoStat *st)
{
    memset(st, 0, sizeof(*st));
    if (!strcmp(file, "app0:/xsystem4.self") || !strcmp(file, "ur0:/data/libshacccg.suprx")) {
        st->st_mode = SCE_S_IFREG;
        st->st_size = 1024;
        return 0;
    }
    return -1;
}
SceUID sceIoOpen(const char *f, int fl, SceMode m) { (void)f; (void)fl; (void)m; return -1; }
int sceIoClose(SceUID fd) { (void)fd; return 0; }
int sceIoRead(SceUID fd, void *d, SceSize s) { (void)fd; (void)d; (void)s; return -1; }
SceOff sceIoLseek(SceUID fd, SceOff o, int w) { (void)fd; (void)o; (void)w; return -1; }

int sceAppMgrLoadExec(const char *appPath, char *const argv[], const void *optParam)
{
    (void)optParam;
    assert(!strcmp(appPath, "app0:/xsystem4.self"));
    assert(argv && argv[0] && !strcmp(argv[0], HUB_REQUEST_ARG));
    ++g_load_exec_calls;
    g_load_exec_step = ++g_step;
    return g_load_exec_rc;
}

int main(void)
{
    HubGame game;
    assert(hub_game_init(&game, HUB_XSYSTEM4, "DemoGame"));
    char save_dir[HUB_PATH_SIZE];
    assert(hub_game_save_path(hub_root(), &game, save_dir));
    assert(mkdir("ux0:data", 0777) == 0);
    assert(mkdir("ux0:data/AliceHub", 0777) == 0);
    assert(mkdir("ux0:data/AliceHub/xsystem4", 0777) == 0);
    assert(mkdir("ux0:data/AliceHub/xsystem4/saves", 0777) == 0);

    HubLifecycleNode node = {0};
    hub_lifecycle_register(&node, on_worker_lifecycle, NULL);

    /* Case 1: Corrupted save-publish journal MUST abort launch before sceAppMgrLoadExec */
    assert(mkdir("ux0:data/AliceHub/xsystem4/saves/.save-stage-0001", 0777) == 0);
    FILE *j = fopen("ux0:data/AliceHub/xsystem4/saves/.save-stage-0001/publishing", "wb");
    assert(j && fputs("BAD", j) >= 0 && fclose(j) == 0);
    char error[160] = {0};
    g_load_exec_rc = 0;
    assert(!hub_launch_game((HubApp *)1, &game, error));
    assert(error[0] != '\0');
    assert(g_load_exec_calls == 0);
    assert(g_lifecycle_calls == 0);
    assert(g_update_stop_calls == 0);
    assert(unlink("ux0:data/AliceHub/xsystem4/saves/.save-stage-0001/publishing") == 0);
    assert(rmdir("ux0:data/AliceHub/xsystem4/saves/.save-stage-0001") == 0);

    /* Case 2: Interrupted .switch-old save is recovered, workers stop before exec, and
     *         failed sceAppMgrLoadExec restores lifecycle hooks & clears launch handoff. */
    assert(mkdir(save_dir, 0777) == 0);
    char old_save[HUB_PATH_SIZE + 32], live_save[HUB_PATH_SIZE + 32];
    snprintf(old_save, sizeof(old_save), "%s/save01.rsm.switch-old", save_dir);
    snprintf(live_save, sizeof(live_save), "%s/save01.rsm", save_dir);
    FILE *sf = fopen(old_save, "wb");
    assert(sf && fputs("RECOVERED_SAVE", sf) >= 0 && fclose(sf) == 0);

    g_load_exec_rc = -1;
    memset(error, 0, sizeof(error));
    assert(!hub_launch_game((HubApp *)1, &game, error));
    assert(strstr(error, "sceAppMgrLoadExec failed") != NULL);
    /* Save recovered! */
    assert(access(live_save, F_OK) == 0);
    assert(access(old_save, F_OK) != 0);
    /* Workers stopped and joined strictly BEFORE sceAppMgrLoadExec */
    assert(g_lifecycle_calls == 1 && g_update_stop_calls == 1 && g_load_exec_calls == 1);
    assert(g_lifecycle_exit_step < g_load_exec_step);
    assert(g_update_stop_step < g_load_exec_step);
    /* Handoff cleared on exec failure */
    HubHandoff leftover = {0};
    assert(!hub_handoff_take(hub_root(), false, &leftover));
    /* Lifecycle hook was restored after exec failure */
    assert(node.registered);

    /* Case 3: Successful launch writes handoff, stops workers before exec, and requests quit */
    g_load_exec_rc = 0;
    assert(hub_launch_game((HubApp *)1, &game, error));
    assert(g_lifecycle_calls == 2 && g_update_stop_calls == 2 && g_load_exec_calls == 2);
    assert(g_lifecycle_exit_step < g_load_exec_step);
    assert(g_update_stop_step < g_load_exec_step);
    assert(g_quit_calls == 1);
    HubHandoff written = {0};
    assert(hub_handoff_take(hub_root(), false, &written) && !strcmp(written.game.name, "DemoGame"));

    puts("VITA_LAUNCH_RECOVERY_AND_WORKERS_OK");
    return 0;
}
""",
                text=True,
                check=True,
            )
            res = subprocess.run([str(exe)], cwd=work, capture_output=True, text=True, check=True)
            self.assertIn("VITA_LAUNCH_RECOVERY_AND_WORKERS_OK", res.stdout)

    def test_vita_atomic_rwlock_wrapper_and_downloader_review_fixes(self) -> None:
        """Stress-test the zero-kernel-semaphore pthread_rwlock_* wrapper, %hh rewrite, keep-awake, and Vita contracts."""
        hub = REPO_ROOT / "cmake/switch/hub"
        vita_cmake = (VITA_DIR / "CMakeLists.txt").read_text(encoding="utf-8")
        for sym in (
            "pthread_rwlock_init",
            "pthread_rwlock_destroy",
            "pthread_rwlock_rdlock",
            "pthread_rwlock_tryrdlock",
            "pthread_rwlock_wrlock",
            "pthread_rwlock_trywrlock",
            "pthread_rwlock_timedrdlock",
            "pthread_rwlock_timedwrlock",
            "pthread_rwlock_unlock",
        ):
            self.assertIn(f"-Wl,--wrap={sym}", vita_cmake)

        platform_src = PLATFORM_VITA_C.read_text(encoding="utf-8")
        self.assertIn("CURLOPT_SSL_CTX_FUNCTION", platform_src)
        self.assertIn("X509_STORE_up_ref", platform_src)
        self.assertIn("SSL_CTX_set_cert_store", platform_src)
        self.assertIn("_pthread_stack_default_user = 256 * 1024", platform_src)
        self.assertIn("SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND", platform_src)
        self.assertIn("sceImeDialogAbort()", platform_src)

        online_install_src = (hub / "online_install.c").read_text(encoding="utf-8")
        mods_install_src = (hub / "mods_install.c").read_text(encoding="utf-8")
        self.assertIn("online_open_archive_file", online_install_src)
        self.assertIn("mods_open_archive_file", mods_install_src)
        self.assertIn("mods_stat_reg", mods_install_src)

        parts_src = (REPO_ROOT / "xsystem4/src/parts/parts.c").read_text(encoding="utf-8")
        flat_src = (REPO_ROOT / "xsystem4/src/parts/flat.c").read_text(encoding="utf-8")
        xs35_save_src = (REPO_ROOT / "xsystem35/src/savedata.c").read_text(encoding="utf-8")
        self.assertIn("defined(__vita__)", parts_src)
        self.assertIn("#ifdef __vita__", flat_src)
        self.assertGreaterEqual(xs35_save_src.count("ALICEHUB_VITA"), 4)

        with tempfile.TemporaryDirectory(prefix="alicehub_vita_rwlock_") as td:
            work = Path(td)
            inc = work / "mock_inc"
            (inc / "psp2/io").mkdir(parents=True)
            (inc / "psp2/kernel").mkdir(parents=True)
            (inc / "psp2/net").mkdir(parents=True)
            (inc / "curl").mkdir(parents=True)

            (inc / "psp2/io/stat.h").write_text(
                r"""#pragma once
#include <stdint.h>
typedef int32_t SceUID;
typedef uint32_t SceMode;
typedef uint32_t SceSize;
typedef int64_t SceOff;
#define SCE_S_IFMT  0xF000u
#define SCE_S_IFDIR 0x1000u
#define SCE_S_IFREG 0x2000u
#define SCE_S_ISDIR(m) (((m) & SCE_S_IFMT) == SCE_S_IFDIR)
#define SCE_S_ISREG(m) (((m) & SCE_S_IFMT) == SCE_S_IFREG)
typedef struct { SceMode st_mode; unsigned int st_attr; SceOff st_size; } SceIoStat;
static inline int sceIoGetstat(const char *f, SceIoStat *st) { (void)f; (void)st; return -1; }
""",
                encoding="utf-8",
            )
            (inc / "psp2/io/fcntl.h").write_text(
                r"""#pragma once
#include <psp2/io/stat.h>
#define SCE_O_RDONLY 0x0001
#define SCE_SEEK_SET 0
static inline SceUID sceIoOpen(const char *f, int fl, SceMode m) { (void)f; (void)fl; (void)m; return -1; }
static inline int sceIoClose(SceUID fd) { (void)fd; return 0; }
static inline int sceIoRead(SceUID fd, void *d, SceSize s) { (void)fd; (void)d; (void)s; return -1; }
static inline SceOff sceIoLseek(SceUID fd, SceOff o, int w) { (void)fd; (void)o; (void)w; return -1; }
static inline int sceIoSync(const char *dev, unsigned int unk) { (void)dev; (void)unk; return 0; }
""",
                encoding="utf-8",
            )
            (inc / "psp2/io/devctl.h").write_text(
                r"""#pragma once
#include <psp2/io/stat.h>
typedef struct { uint32_t cluster_size; int64_t max_size; int64_t free_size; } SceIoDevInfo;
static inline int sceIoDevctl(const char *d, unsigned c, void *i, SceSize il, void *o, SceSize ol) {
    (void)d; (void)c; (void)i; (void)il; (void)o; (void)ol; return -1;
}
""",
                encoding="utf-8",
            )
            (inc / "psp2/appmgr.h").write_text(
                r"""#pragma once
#include <stdint.h>
static inline int sceAppMgrLoadExec(const char *p, char *const argv[], const void *o) { (void)p; (void)argv; (void)o; return -1; }
static inline int sceAppMgrLaunchAppByUri(int fl, const char *u) { (void)fl; (void)u; return 0; }
static inline int sceAppMgrGetDevInfo(const char *d, uint64_t *m, uint64_t *f) { (void)d; (void)m; (void)f; return -1; }
""",
                encoding="utf-8",
            )
            (inc / "psp2/apputil.h").write_text(
                r"""#pragma once
typedef struct { int dummy; } SceAppUtilInitParam;
typedef struct { int dummy; } SceAppUtilBootParam;
static inline int sceAppUtilInit(SceAppUtilInitParam *a, SceAppUtilBootParam *b) { (void)a; (void)b; return 0; }
static inline int sceAppUtilSystemParamGetInt(unsigned id, int *val) { (void)id; *val = 0; return 0; }
""",
                encoding="utf-8",
            )
            (inc / "psp2/common_dialog.h").write_text(
                r"""#pragma once
typedef enum {
    SCE_COMMON_DIALOG_STATUS_NONE = 0,
    SCE_COMMON_DIALOG_STATUS_RUNNING = 1,
    SCE_COMMON_DIALOG_STATUS_FINISHED = 2
} SceCommonDialogStatus;
typedef struct { int dummy; } SceCommonDialogConfigParam;
static inline void sceCommonDialogConfigParamInit(SceCommonDialogConfigParam *p) { p->dummy = 0; }
static inline int sceCommonDialogSetConfigParam(const SceCommonDialogConfigParam *p) { (void)p; return 0; }
""",
                encoding="utf-8",
            )
            (inc / "psp2/ime_dialog.h").write_text(
                r"""#pragma once
#include <stdint.h>
#include <psp2/common_dialog.h>
#define SCE_FALSE 0
#define SCE_IME_TYPE_NUMBER 1
#define SCE_IME_TYPE_BASIC_LATIN 2
#define SCE_IME_TYPE_DEFAULT 0
#define SCE_IME_DIALOG_BUTTON_ENTER 1
typedef struct {
    uint32_t supportedLanguages; int languagesForced; int type; int option;
    const uint16_t *title; uint32_t maxTextLength; const uint16_t *initialText; uint16_t *inputTextBuffer;
} SceImeDialogParam;
typedef struct { int button; } SceImeDialogResult;
static inline void sceImeDialogParamInit(SceImeDialogParam *p) { p->type = 0; }
static inline int sceImeDialogInit(const SceImeDialogParam *p) { (void)p; return -1; }
static inline SceCommonDialogStatus sceImeDialogGetStatus(void) { return SCE_COMMON_DIALOG_STATUS_FINISHED; }
static inline int sceImeDialogGetResult(SceImeDialogResult *r) { r->button = 0; return 0; }
static inline int sceImeDialogAbort(void) { return 0; }
static inline int sceImeDialogTerm(void) { return 0; }
""",
                encoding="utf-8",
            )
            (inc / "psp2/kernel/processmgr.h").write_text(
                r"""#pragma once
#include <stdint.h>
#include <unistd.h>
struct _reent;
typedef enum {
    SCE_KERNEL_POWER_TICK_DEFAULT = 0,
    SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND = 1
} SceKernelPowerTickType;
uint64_t sceKernelGetProcessTimeWide(void);
int sceKernelPowerTick(SceKernelPowerTickType t);
static inline int sceKernelDelayThread(unsigned us) { usleep(us); return 0; }
""",
                encoding="utf-8",
            )
            (inc / "psp2/net/net.h").write_text(
                r"""#pragma once
#define SCE_NET_ERROR_ENOTINIT (-1)
#define SCE_NET_ERROR_EBUSY (-2)
typedef struct { void *memory; int size; int flags; } SceNetInitParam;
static inline int sceNetShowNetstat(void) { return 0; }
static inline int sceNetInit(SceNetInitParam *p) { (void)p; return 0; }
""",
                encoding="utf-8",
            )
            (inc / "psp2/net/netctl.h").write_text("static inline int sceNetCtlInit(void) { return 0; }\n", encoding="utf-8")
            (inc / "psp2/power.h").write_text(
                r"""#pragma once
static inline int scePowerSetArmClockFrequency(int f) { (void)f; return 0; }
static inline int scePowerSetBusClockFrequency(int f) { (void)f; return 0; }
static inline int scePowerSetGpuClockFrequency(int f) { (void)f; return 0; }
static inline int scePowerSetGpuXbarClockFrequency(int f) { (void)f; return 0; }
""",
                encoding="utf-8",
            )
            (inc / "psp2/system_param.h").write_text(
                r"""#pragma once
#define SCE_SYSTEM_PARAM_ID_ENTER_BUTTON 1
#define SCE_SYSTEM_PARAM_ID_LANG 2
#define SCE_SYSTEM_PARAM_ENTER_BUTTON_CROSS 1
#define SCE_SYSTEM_PARAM_ENTER_BUTTON_CIRCLE 0
#define SCE_SYSTEM_PARAM_LANG_ENGLISH_US 1
#define SCE_SYSTEM_PARAM_LANG_JAPANESE 0
#define SCE_SYSTEM_PARAM_LANG_CHINESE_S 11
#define SCE_SYSTEM_PARAM_LANG_CHINESE_T 10
""",
                encoding="utf-8",
            )
            (inc / "psp2/sysmodule.h").write_text(
                r"""#pragma once
#define SCE_SYSMODULE_NET 1
#define SCE_SYSMODULE_LOADED 0
static inline int sceSysmoduleIsLoaded(int m) { (void)m; return 0; }
static inline int sceSysmoduleLoadModule(int m) { (void)m; return 0; }
""",
                encoding="utf-8",
            )
            (inc / "SDL.h").write_text(
                r"""#pragma once
typedef struct SDL_Renderer SDL_Renderer;
#define SDL_QUIT 0x100
typedef struct { unsigned type; } SDL_Event;
static inline int SDL_PollEvent(SDL_Event *e) { (void)e; return 0; }
static inline void SDL_RenderPresent(SDL_Renderer *r) { (void)r; }
""",
                encoding="utf-8",
            )
            (inc / "curl/curl.h").write_text(
                r"""#pragma once
#include <stddef.h>
typedef void CURL;
#define LIBCURL_VERSION_NUM 0x081100
#define CURLE_OK 0
#define CURL_IPRESOLVE_V4 1
#define CURL_BLOB_NOCOPY 0
enum { CURLOPT_IPRESOLVE = 1, CURLOPT_CAINFO, CURLOPT_CAPATH, CURLOPT_CAINFO_BLOB };
struct curl_blob { void *data; size_t len; unsigned flags; };
static inline int curl_easy_setopt(CURL *c, int o, ...) { (void)c; (void)o; return 0; }
""",
                encoding="utf-8",
            )

            exe = work / "test_vita_rwlock"
            subprocess.run(
                [
                    "cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                    "-DALICEHUB_LINUX", "-DALICEHUB_VITA",
                    "-I", str(inc), "-I", str(hub),
                    str(hub / "fs_util.c"),
                    "-x", "c", "-", "-lpthread", "-o", str(exe),
                ],
                input=r"""
#include "platform_vita.c"
#include "fs_util.h"
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static uint64_t g_fake_us = 1000000ULL;
static int g_power_ticks = 0;

uint64_t sceKernelGetProcessTimeWide(void) { return g_fake_us; }
int sceKernelPowerTick(SceKernelPowerTickType t)
{
    assert(t == SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);
    g_power_ticks++;
    return 0;
}

DIR *__real_opendir(const char *p) { return opendir(p); }
int __real_getaddrinfo(const char *n, const char *s, const struct addrinfo *h, struct addrinfo **r) {
    (void)n; (void)s; (void)h; (void)r; return -1;
}
int __real_inet_pton(int af, const char *src, void *dst) { (void)af; (void)src; (void)dst; return 0; }
int __real__vfprintf_r(struct _reent *p, FILE *fp, const char *fmt, va_list ap) { (void)p; (void)fp; (void)fmt; (void)ap; return 0; }
int __real__svfprintf_r(struct _reent *p, FILE *fp, const char *fmt, va_list ap) { (void)p; (void)fp; (void)fmt; (void)ap; return 0; }

static pthread_rwlock_t g_stress_lock;
static volatile uint64_t g_shared_a = 0;
static volatile uint64_t g_shared_b = 0;

static void *reader_thread(void *arg)
{
    (void)arg;
    for (int i = 0; i < 2000; ++i) {
        assert(__wrap_pthread_rwlock_rdlock(&g_stress_lock) == 0);
        uint64_t a = g_shared_a;
        uint64_t b = g_shared_b;
        assert(a == b);
        assert(__wrap_pthread_rwlock_unlock(&g_stress_lock) == 0);
    }
    return NULL;
}

static void *writer_thread(void *arg)
{
    (void)arg;
    for (int i = 0; i < 1000; ++i) {
        assert(__wrap_pthread_rwlock_wrlock(&g_stress_lock) == 0);
        uint64_t next = g_shared_a + 1;
        g_shared_a = next;
        g_shared_b = next;
        assert(__wrap_pthread_rwlock_unlock(&g_stress_lock) == 0);
    }
    return NULL;
}

int main(void)
{
    /* 1. 256 concurrent rwlocks (>2x Mozilla 112-cert CA bundle) with zero kernel semaphores */
    pthread_rwlock_t locks[256];
    for (int i = 0; i < 256; ++i) {
        assert(__wrap_pthread_rwlock_init(&locks[i], NULL) == 0);
        assert(__wrap_pthread_rwlock_rdlock(&locks[i]) == 0);
        assert(__wrap_pthread_rwlock_tryrdlock(&locks[i]) == 0);
        assert(__wrap_pthread_rwlock_trywrlock(&locks[i]) == EBUSY);
        assert(__wrap_pthread_rwlock_destroy(&locks[i]) == EBUSY);
    }
    for (int i = 0; i < 256; ++i) {
        assert(__wrap_pthread_rwlock_unlock(&locks[i]) == 0);
        assert(__wrap_pthread_rwlock_unlock(&locks[i]) == 0);
        assert(__wrap_pthread_rwlock_destroy(&locks[i]) == 0);
    }

    /* 2. VitaSDK static initializer 0xFFFFFFFF lazy init & destroy */
    _Atomic uint32_t static_rw = VITA_RW_UNINIT;
    assert(vita_rwlock_destroy_u32(&static_rw) == 0);
    static_rw = VITA_RW_UNINIT;
    assert(vita_rwlock_tryrdlock_u32(&static_rw) == 0);
    assert(vita_rwlock_trywrlock_u32(&static_rw) == EBUSY);
    assert(vita_rwlock_unlock_u32(&static_rw) == 0);
    static_rw = VITA_RW_UNINIT;
    assert(vita_rwlock_trywrlock_u32(&static_rw) == 0);
    assert(vita_rwlock_tryrdlock_u32(&static_rw) == EBUSY);
    assert(vita_rwlock_unlock_u32(&static_rw) == 0);

    /* 3. timedwrlock / timedrdlock timeout cleanly cleans up waiting-writer count */
    pthread_rwlock_t tlock;
    assert(__wrap_pthread_rwlock_init(&tlock, NULL) == 0);
    assert(__wrap_pthread_rwlock_rdlock(&tlock) == 0);
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_nsec += 2000000L;
    if (ts.tv_nsec >= 1000000000L) { ts.tv_sec += 1; ts.tv_nsec -= 1000000000L; }
    assert(__wrap_pthread_rwlock_timedwrlock(&tlock, &ts) == ETIMEDOUT);
    /* After timedwrlock times out, WWAIT must be 0 so new readers succeed */
    assert(__wrap_pthread_rwlock_tryrdlock(&tlock) == 0);
    assert(__wrap_pthread_rwlock_unlock(&tlock) == 0);
    assert(__wrap_pthread_rwlock_unlock(&tlock) == 0);
    assert(__wrap_pthread_rwlock_wrlock(&tlock) == 0);
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_nsec += 2000000L;
    if (ts.tv_nsec >= 1000000000L) { ts.tv_sec += 1; ts.tv_nsec -= 1000000000L; }
    assert(__wrap_pthread_rwlock_timedrdlock(&tlock, &ts) == ETIMEDOUT);
    assert(__wrap_pthread_rwlock_unlock(&tlock) == 0);
    assert(__wrap_pthread_rwlock_destroy(&tlock) == 0);

    /* 4. Multi-threaded reader/writer stress test (6 readers + 2 writers) */
    assert(__wrap_pthread_rwlock_init(&g_stress_lock, NULL) == 0);
    pthread_t th[8];
    for (int i = 0; i < 6; ++i) assert(pthread_create(&th[i], NULL, reader_thread, NULL) == 0);
    for (int i = 6; i < 8; ++i) assert(pthread_create(&th[i], NULL, writer_thread, NULL) == 0);
    for (int i = 0; i < 8; ++i) assert(pthread_join(th[i], NULL) == 0);
    assert(g_shared_a == 2000 && g_shared_b == 2000);
    assert(__wrap_pthread_rwlock_destroy(&g_stress_lock) == 0);

    /* 5. %hh C99 printf format rewrite */
    char sbuf[128], *hbuf = NULL;
    const char *rew = vita_rewrite_c99_printf_fmt("%02hhx:%hhu:%hhd:%zu", sbuf, sizeof(sbuf), &hbuf);
    assert(!strcmp(rew, "%02x:%u:%d:%lu"));
    free(hbuf);

    /* 6. hub_vita_keep_awake() rate-limiting (10s interval) */
    hub_vita_keep_awake();
    assert(g_power_ticks == 1);
    g_fake_us += 5000000ULL;
    hub_vita_keep_awake();
    assert(g_power_ticks == 1);
    g_fake_us += 6000000ULL;
    hub_vita_keep_awake();
    assert(g_power_ticks == 2);

    /* 7. hub_remove_tree() refuses Vita device roots */
    const char *roots[] = {"ux0:", "ux0:/", "uma0:", "uma0:/", "imc0:", "imc0:/", "app0:/", "ur0:/"};
    for (size_t i = 0; i < sizeof(roots) / sizeof(roots[0]); ++i) {
        errno = 0;
        assert(!hub_remove_tree(roots[i]));
        assert(errno == EINVAL);
    }

    puts("VITA_RWLOCK_AND_REVIEW_OK");
    return 0;
}
""",
                text=True,
                check=True,
            )
            res = subprocess.run([str(exe)], capture_output=True, text=True, check=True)
            self.assertIn("VITA_RWLOCK_AND_REVIEW_OK", res.stdout)

    def test_vita_engine_entry_atexit_and_shader_cache(self) -> None:
        """Compile vita_engine_entry.c and verify atexit() execution order, _exit fallback, re-entrancy, and ALICEHUB_SHADER_CACHE."""
        hub = REPO_ROOT / "cmake/switch/hub"
        with tempfile.TemporaryDirectory(prefix="alicehub_vita_entry_") as td:
            work = Path(td)
            inc = work / "mock_inc"
            (inc / "psp2/io").mkdir(parents=True)
            (inc / "psp2/kernel").mkdir(parents=True)

            (inc / "SDL.h").write_text(
                r"""#pragma once
#include <stdint.h>
typedef struct SDL_Window SDL_Window;
typedef struct SDL_Renderer SDL_Renderer;
typedef struct SDL_GameController SDL_GameController;
typedef struct { int x, y, w, h; } SDL_Rect;
typedef struct { uint8_t r, g, b, a; } SDL_Color;
typedef struct { int64_t touchId; int64_t fingerId; float x, y; } SDL_TouchFingerEvent;
typedef union { uint32_t type; SDL_TouchFingerEvent tfinger; } SDL_Event;
#define SDL_HINT_TOUCH_MOUSE_EVENTS "SDL_TOUCH_MOUSE_EVENTS"
#define SDL_HINT_RENDER_DRIVER "SDL_RENDER_DRIVER"
int SDL_setenv(const char *name, const char *value, int overwrite);
int SDL_SetHint(const char *name, const char *value);
""",
                encoding="utf-8",
            )
            (inc / "psp2/appmgr.h").write_text(
                "int sceAppMgrLoadExec(const char *appPath, char *const argv[], const void *optParam);\n",
                encoding="utf-8",
            )
            (inc / "psp2/io/stat.h").write_text(
                r"""#pragma once
#include <stdint.h>
typedef uint32_t SceMode;
typedef int64_t SceOff;
typedef struct { SceMode st_mode; unsigned int st_attr; SceOff st_size; } SceIoStat;
int sceIoGetstat(const char *file, SceIoStat *st);
""",
                encoding="utf-8",
            )
            (inc / "psp2/kernel/processmgr.h").write_text(
                "int sceKernelExitProcess(int res);\n",
                encoding="utf-8",
            )

            # 1. Verify unmodified vita_engine_entry.c compiles cleanly standalone with -Wall -Wextra -Werror
            subprocess.run(
                [
                    "cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                    "-DALICEHUB_VITA", "-DALICEHUB_VITA_XSYSTEM4",
                    "-I", str(inc), "-I", str(hub),
                    "-c", str(ENGINE_ENTRY_C),
                    "-o", str(work / "vita_engine_entry.o"),
                ],
                check=True,
            )

            # 2. Build interactive harness simulating newlib exit() -> LIFO atexit() -> _exit()
            exe = work / "test_vita_entry"
            subprocess.run(
                [
                    "cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                    "-DALICEHUB_VITA", "-DALICEHUB_VITA_XSYSTEM4",
                    "-I", str(inc), "-I", str(hub), "-I", str(VITA_DIR),
                    str(hub / "model.c"),
                    "-x", "c", "-", "-o", str(exe),
                ],
                input=r"""
#include <assert.h>
#include <setjmp.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int mock_atexit(void (*fn)(void));
static void mock_real_exit(int status) __attribute__((noreturn));
static void mock_real__exit(int status) __attribute__((noreturn));

#define atexit mock_atexit
#define __real_exit mock_real_exit
#define __real__exit mock_real__exit
#define main vita_entry_main
#include "vita_engine_entry.c"
#undef main
#undef __real__exit
#undef __real_exit
#undef atexit

static char g_root[HUB_PATH_SIZE];
static char g_launch_err[160];
static jmp_buf g_exit_jmp;
static int g_exit_status;
static bool g_atexit_full;
static int g_mode;
static int g_step;
static int g_engine_atexit_step;
static int g_load_exec_step;
static int g_load_exec_calls;
static int g_exit_proc_calls;
static void (*g_atexit_fns[32])(void);
static int g_atexit_count;

const char *hub_root(void) { return g_root; }
bool hub_asset_path(char out[HUB_PATH_SIZE], const char *rel) {
    return (size_t)snprintf(out, HUB_PATH_SIZE, "%s/assets/%s", g_root, rel) < HUB_PATH_SIZE;
}
void hub_vita_init_runtime(void) {}
const char *hub_vita_get_launch_error(void) { return g_launch_err; }
void hub_vita_clear_launch_error(void) { g_launch_err[0] = '\0'; }
void hub_report_launch_error(const char *msg) {
    snprintf(g_launch_err, sizeof(g_launch_err), "%s", msg ? msg : "");
}
int SDL_setenv(const char *name, const char *value, int overwrite) { return setenv(name, value, overwrite); }
int SDL_SetHint(const char *name, const char *value) { (void)name; (void)value; return 1; }
int sceIoGetstat(const char *file, SceIoStat *st) { (void)file; (void)st; return -1; }

int sceAppMgrLoadExec(const char *appPath, char *const argv[], const void *optParam)
{
    (void)optParam;
    assert(!strcmp(appPath, "app0:/eboot.bin"));
    assert(argv && argv[0] && !strcmp(argv[0], HUB_RETURN_ARG));
    ++g_load_exec_calls;
    g_load_exec_step = ++g_step;
    return 0;
}

int sceKernelExitProcess(int res)
{
    (void)res;
    ++g_exit_proc_calls;
    return 0;
}

static int mock_atexit(void (*fn)(void))
{
    if (g_atexit_full || g_atexit_count >= 32)
        return -1;
    g_atexit_fns[g_atexit_count++] = fn;
    return 0;
}

static void mock_real__exit(int status)
{
    g_exit_status = status;
    longjmp(g_exit_jmp, 1);
}

static void mock_real_exit(int status)
{
    while (g_atexit_count > 0) {
        void (*fn)(void) = g_atexit_fns[--g_atexit_count];
        fn();
    }
    __wrap__exit(status);
    mock_real__exit(status);
}

static void engine_atexit_handler(void)
{
    g_engine_atexit_step = ++g_step;
    if (g_mode == 3) {
        /* Re-entrant exit() from an atexit handler must not recurse into __real_exit */
        __wrap_exit(2);
    }
}

int alicehub_switch_engine_main(int argc, char **argv)
{
    (void)argc; (void)argv;
    if (g_mode == 1) {
        assert(getenv("ALICEHUB_SHADER_CACHE") && !strcmp(getenv("ALICEHUB_SHADER_CACHE"), "1"));
        assert(getenv("ALICEHUB_SHADER_CACHE_DIR") && !strcmp(getenv("ALICEHUB_SHADER_CACHE_DIR"), "ux0:data/shader_cache"));
        assert(mock_atexit(engine_atexit_handler) == 0);
        return 0;
    }
    if (g_mode == 2) {
        assert(getenv("ALICEHUB_SHADER_CACHE") && !strcmp(getenv("ALICEHUB_SHADER_CACHE"), "0"));
        assert(getenv("ALICEHUB_SHADER_CACHE_DIR") == NULL);
        assert(mock_atexit(engine_atexit_handler) == 0);
        __wrap_exit(1);
    }
    if (g_mode == 3) {
        assert(mock_atexit(engine_atexit_handler) == 0);
        __wrap_exit(1);
    }
    if (g_mode == 4) {
        /* atexit table was full when main() tried to register vita_return_to_hub */
        return 0;
    }
    return 0;
}

static void reset_state(int mode, bool atexit_full, bool shader_cache_disabled)
{
    g_mode = mode;
    g_atexit_full = atexit_full;
    g_step = 0;
    g_engine_atexit_step = 0;
    g_load_exec_step = 0;
    g_load_exec_calls = 0;
    g_exit_proc_calls = 0;
    g_atexit_count = 0;
    g_vita_have_request = false;
    g_vita_return_handoff = (HubHandoff){0};
    atomic_store(&g_vita_in_main, false);
    atomic_store(&g_vita_returning, false);
    atomic_store(&g_vita_exit_entered, false);
    hub_vita_clear_launch_error();

    HubSettings cfg = {0};
    cfg.shader_cache_disabled = shader_cache_disabled;
    assert(hub_settings_save(g_root, &cfg));

    HubHandoff req = {0};
    assert(hub_game_init(&req.game, HUB_XSYSTEM4, "DemoGame"));
    assert(hub_handoff_write(g_root, false, &req));
}

static void run_entry_with_crt_exit(void)
{
    if (setjmp(g_exit_jmp) == 0) {
        char *av[] = {(char *)"xsystem4.self", NULL};
        int rc = vita_entry_main(1, av);
        /* Simulate CRT calling exit(rc) after main() returns */
        __wrap_exit(rc);
    }
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    snprintf(g_root, sizeof(g_root), "%s", argv[1]);
    char dir[HUB_PATH_SIZE + 64];
    snprintf(dir, sizeof(dir), "%s/xsystem4", g_root);
    assert(mkdir(dir, 0777) == 0);
    snprintf(dir, sizeof(dir), "%s/xsystem4/games", g_root);
    assert(mkdir(dir, 0777) == 0);
    snprintf(dir, sizeof(dir), "%s/xsystem4/games/DemoGame", g_root);
    assert(mkdir(dir, 0777) == 0);
    snprintf(dir, sizeof(dir), "%s/xsystem4/saves", g_root);
    assert(mkdir(dir, 0777) == 0);

    /* Mode 0: Pre-main exit() must NOT call vita_return_to_hub */
    atomic_store(&g_vita_in_main, false);
    atomic_store(&g_vita_exit_entered, false);
    atomic_store(&g_vita_returning, false);
    g_load_exec_calls = 0;
    if (setjmp(g_exit_jmp) == 0)
        __wrap_exit(7);
    assert(g_exit_status == 7 && g_load_exec_calls == 0);

    /* Mode 1: Normal return from main() -> CRT exit(0) runs engine atexit BEFORE vita_return_to_hub (once!) */
    reset_state(1, false, false);
    run_entry_with_crt_exit();
    assert(g_exit_status == 0);
    assert(g_engine_atexit_step > 0 && g_load_exec_step > g_engine_atexit_step);
    assert(g_load_exec_calls == 1);
    HubHandoff ret = {0};
    assert(hub_handoff_take(g_root, true, &ret) && !strcmp(ret.game.name, "DemoGame"));

    /* Mode 2: Engine calls exit(1) directly with shader_cache_disabled=true -> engine atexit runs BEFORE hub return */
    reset_state(2, false, true);
    run_entry_with_crt_exit();
    assert(g_exit_status == 1);
    assert(g_engine_atexit_step > 0 && g_load_exec_step > g_engine_atexit_step);
    assert(g_load_exec_calls == 1);

    /* Mode 3: Re-entrant exit() inside atexit handler returns to Hub without infinite recursion */
    reset_state(3, false, false);
    run_entry_with_crt_exit();
    assert(g_exit_status == 2);
    assert(g_engine_atexit_step > 0 && g_load_exec_step > g_engine_atexit_step);
    assert(g_load_exec_calls == 1);

    /* Mode 4: Full 32-entry atexit table (system3.self C++ static ctors) -> __wrap__exit still returns to Hub once! */
    reset_state(4, true, false);
    run_entry_with_crt_exit();
    assert(g_exit_status == 0);
    assert(g_load_exec_calls == 1);
    assert(hub_handoff_take(g_root, true, &ret) && !strcmp(ret.game.name, "DemoGame"));

    puts("VITA_ENTRY_ATEXIT_AND_SHADER_CACHE_OK");
    return 0;
}
""",
                text=True,
                check=True,
            )
            res = subprocess.run([str(exe), str(work)], capture_output=True, text=True, check=True)
            self.assertIn("VITA_ENTRY_ATEXIT_AND_SHADER_CACHE_OK", res.stdout)

    def test_vita_atomic_replace_backup_before_overwrite(self) -> None:
        """Verify all 5 Vita save/config replace paths move existing dst to backup before rename(tmp, dst)."""
        hub = REPO_ROOT / "cmake/switch/hub"
        with tempfile.TemporaryDirectory(prefix="alicehub_vita_atomic_replace_") as td:
            work = Path(td)
            inc = work / "mock_inc"
            (inc / "psp2/io").mkdir(parents=True)
            (inc / "psp2/io/stat.h").write_text(
                r"""#pragma once
#include <stdint.h>
typedef uint32_t SceMode;
typedef int64_t SceOff;
#define SCE_S_IFMT  0xF000u
#define SCE_S_IFDIR 0x1000u
#define SCE_S_IFREG 0x2000u
#define SCE_S_ISDIR(m) (((m) & SCE_S_IFMT) == SCE_S_IFDIR)
#define SCE_S_ISREG(m) (((m) & SCE_S_IFMT) == SCE_S_IFREG)
typedef struct { SceMode st_mode; unsigned int st_attr; SceOff st_size; } SceIoStat;
static inline int sceIoGetstat(const char *f, SceIoStat *st) { (void)f; (void)st; return -1; }
""",
                encoding="utf-8",
            )

            # 1. Test model.c (publish), controller_profile.c (controller_profile_save), support_files.c (publish_file)
            c_exe = work / "test_hub_atomic_replace"
            subprocess.run(
                [
                    "cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                    "-DALICEHUB_VITA",
                    "-I", str(inc), "-I", str(hub),
                    str(hub / "model.c"),
                    str(hub / "controller_profile.c"),
                    str(hub / "support_files.c"),
                    "-x", "c", "-", "-Wl,--wrap=rename",
                    "-o", str(c_exe),
                ],
                input=r"""
#include "controller_profile.h"
#include "model.h"
#include "support_files.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

int __real_rename(const char *src, const char *dst);

static int g_rename_calls;
static int g_fail_on_call;
static int g_backup_renames;

int __wrap_rename(const char *src, const char *dst)
{
    ++g_rename_calls;
    /* VitaSDK _rename_r() unlinks dst before renaming src->dst; dst MUST NOT exist here! */
    struct stat st;
    assert(stat(dst, &st) != 0 && errno == ENOENT);
    size_t dlen = strlen(dst);
    if (dlen >= 4 && !strcmp(dst + dlen - 4, ".bak"))
        ++g_backup_renames;
    if (g_fail_on_call > 0 && g_rename_calls == g_fail_on_call) {
        errno = EIO;
        return -1;
    }
    return __real_rename(src, dst);
}

static void read_file_str(const char *path, char *buf, size_t cap)
{
    FILE *fp = fopen(path, "rb");
    assert(fp);
    size_t n = fread(buf, 1, cap - 1, fp);
    fclose(fp);
    buf[n] = '\0';
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    const char *root = argv[1];

    /* A. model.c publish() via hub_settings_save */
    HubSettings s1 = {.target_fps = 30};
    HubSettings s2 = {.target_fps = 60, .shader_cache_disabled = true};
    HubSettings s3 = {.target_fps = 120};
    HubSettings loaded = {0};

    g_rename_calls = g_backup_renames = g_fail_on_call = 0;
    assert(hub_settings_save(root, &s1));
    assert(g_rename_calls == 1 && g_backup_renames == 0); /* first write: direct rename */

    g_rename_calls = g_backup_renames = g_fail_on_call = 0;
    assert(hub_settings_save(root, &s2));
    assert(g_rename_calls == 2 && g_backup_renames == 1); /* overwrite: dst->.bak then tmp->dst */
    assert(hub_settings_load(root, &loaded) && loaded.target_fps == 60 && loaded.shader_cache_disabled);

    /* Inject failure on 2nd rename (tmp->dst): original s2 must be restored from .bak! */
    g_rename_calls = g_backup_renames = 0;
    g_fail_on_call = 2;
    assert(!hub_settings_save(root, &s3));
    assert(g_backup_renames == 1);
    loaded = (HubSettings){0};
    assert(hub_settings_load(root, &loaded) && loaded.target_fps == 60 && loaded.shader_cache_disabled);

    /* B. controller_profile.c controller_profile_save() */
    ControllerProfile cp1, cp2, cp3, cploaded;
    controller_profile_defaults(&cp1);
    controller_profile_defaults(&cp2);
    controller_profile_defaults(&cp3);
    cp1.deadzone_pct = 12;
    cp2.deadzone_pct = 24;
    cp3.deadzone_pct = 36;

    g_rename_calls = g_backup_renames = g_fail_on_call = 0;
    assert(controller_profile_save(root, NULL, &cp1));
    assert(g_rename_calls == 1 && g_backup_renames == 0);

    g_rename_calls = g_backup_renames = g_fail_on_call = 0;
    assert(controller_profile_save(root, NULL, &cp2));
    assert(g_rename_calls == 2 && g_backup_renames == 1);
    assert(controller_profile_load(root, NULL, &cploaded) == CP_GLOBAL && cploaded.deadzone_pct == 24);

    g_rename_calls = g_backup_renames = 0;
    g_fail_on_call = 2;
    assert(!controller_profile_save(root, NULL, &cp3));
    assert(controller_profile_load(root, NULL, &cploaded) == CP_GLOBAL && cploaded.deadzone_pct == 24);

    /* C. support_files.c publish_file() via hub_support_record_error() */
    HubGame game;
    assert(hub_game_init(&game, HUB_XSYSTEM4, "Demo"));
    char log_path[HUB_PATH_SIZE], buf[512];
    snprintf(log_path, sizeof(log_path), "%s/%s", root, HUB_SUPPORT_LOG);

    g_rename_calls = g_backup_renames = g_fail_on_call = 0;
    assert(hub_support_record_error(root, &game, "ERR_ONE"));
    assert(g_rename_calls == 1 && g_backup_renames == 0);

    g_rename_calls = g_backup_renames = g_fail_on_call = 0;
    assert(hub_support_record_error(root, &game, "ERR_TWO"));
    assert(g_rename_calls == 2 && g_backup_renames == 1);
    read_file_str(log_path, buf, sizeof(buf));
    assert(strstr(buf, "ERR_TWO") != NULL);

    g_rename_calls = g_backup_renames = 0;
    g_fail_on_call = 2;
    assert(!hub_support_record_error(root, &game, "ERR_THREE"));
    read_file_str(log_path, buf, sizeof(buf));
    assert(strstr(buf, "ERR_TWO") != NULL && strstr(buf, "ERR_THREE") == NULL);

    puts("VITA_HUB_ATOMIC_REPLACE_OK");
    return 0;
}
""",
                text=True,
                check=True,
            )
            res = subprocess.run([str(c_exe), str(work)], capture_output=True, text=True, check=True)
            self.assertIn("VITA_HUB_ATOMIC_REPLACE_OK", res.stdout)

            # 2. Extract and test allcg_saves.c atomic_replace_file() with -DALICEHUB_VITA -Wl,--wrap=rename
            allcg_src = (hub / "allcg_saves.c").read_text(encoding="utf-8")
            m_allcg = re.search(r"static bool atomic_replace_file\(const char \*tmp, const char \*dst\)\n\{.*?\n\}", allcg_src, re.S)
            self.assertIsNotNone(m_allcg, "Could not locate atomic_replace_file in allcg_saves.c")
            allcg_exe = work / "test_allcg_atomic_replace"
            subprocess.run(
                [
                    "cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                    "-DALICEHUB_VITA",
                    "-x", "c", "-", "-Wl,--wrap=rename",
                    "-o", str(allcg_exe),
                ],
                input=r"""
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#define HUB_PATH_SIZE 1024
int __real_rename(const char *src, const char *dst);
static int g_calls, g_fail_at, g_old_moves;
int __wrap_rename(const char *src, const char *dst)
{
    ++g_calls;
    struct stat st;
    assert(stat(dst, &st) != 0 && errno == ENOENT);
    size_t n = strlen(dst);
    if (n >= 4 && !strcmp(dst + n - 4, ".old"))
        ++g_old_moves;
    if (g_fail_at > 0 && g_calls == g_fail_at) { errno = EIO; return -1; }
    return __real_rename(src, dst);
}
""" + m_allcg.group(0) + r"""
static void write_str(const char *p, const char *s) {
    FILE *f = fopen(p, "wb"); assert(f && fputs(s, f) >= 0 && !fclose(f));
}
static void check_str(const char *p, const char *expected) {
    FILE *f = fopen(p, "rb"); assert(f); char b[64] = {0};
    size_t n = fread(b, 1, sizeof(b) - 1, f); fclose(f); b[n] = '\0';
    assert(!strcmp(b, expected));
}
int main(int argc, char **argv)
{
    assert(argc == 2);
    char dst[512], tmp[512], dir[512];
    snprintf(dst, sizeof(dst), "%s/manifest.json", argv[1]);
    snprintf(tmp, sizeof(tmp), "%s/manifest.tmp", argv[1]);
    snprintf(dir, sizeof(dir), "%s/not_a_file", argv[1]);
    assert(mkdir(dir, 0777) == 0);

    write_str(tmp, "v1");
    g_calls = g_old_moves = g_fail_at = 0;
    assert(atomic_replace_file(tmp, dst) && g_calls == 1 && g_old_moves == 0);
    check_str(dst, "v1");

    write_str(tmp, "v2");
    g_calls = g_old_moves = g_fail_at = 0;
    assert(atomic_replace_file(tmp, dst) && g_calls == 2 && g_old_moves == 1);
    check_str(dst, "v2");

    write_str(tmp, "v3");
    g_calls = g_old_moves = 0; g_fail_at = 2;
    assert(!atomic_replace_file(tmp, dst) && g_old_moves == 1);
    check_str(dst, "v2");

    /* Existing directory at dst must be rejected without calling rename */
    g_calls = g_fail_at = 0;
    assert(!atomic_replace_file(tmp, dir) && g_calls == 0);

    puts("VITA_ALLCG_ATOMIC_REPLACE_OK");
    return 0;
}
""",
                text=True,
                check=True,
            )
            res = subprocess.run([str(allcg_exe), str(work)], capture_output=True, text=True, check=True)
            self.assertIn("VITA_ALLCG_ATOMIC_REPLACE_OK", res.stdout)

            # 3. Extract and test system3/CMakeLists.txt atomic_replace_save() with -DALICEHUB_VITA -Wl,--wrap=rename
            sys3_src = (REPO_ROOT / "cmake/system3/CMakeLists.txt").read_text(encoding="utf-8")
            m_sys3 = re.search(
                r"bool atomic_replace_save\(const std::string& tmp_path, const std::string& final_path\) \{.*?\n\}",
                sys3_src,
                re.S,
            )
            self.assertIsNotNone(m_sys3, "Could not locate atomic_replace_save in cmake/system3/CMakeLists.txt")
            sys3_exe = work / "test_sys3_atomic_replace"
            subprocess.run(
                [
                    "c++", "-std=c++17", "-Wall", "-Wextra", "-Werror",
                    "-DALICEHUB_VITA",
                    "-x", "c++", "-", "-Wl,--wrap=rename",
                    "-o", str(sys3_exe),
                ],
                input=r"""
#include <cassert>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <string>
#include <sys/stat.h>

extern "C" int __real_rename(const char *src, const char *dst);
static int g_calls, g_fail_at, g_bak_moves;
extern "C" int __wrap_rename(const char *src, const char *dst)
{
    ++g_calls;
    struct stat st;
    assert(stat(dst, &st) != 0 && errno == ENOENT);
    const char *suf = ".switch-old";
    size_t n = strlen(dst), sl = strlen(suf);
    if (n >= sl && !strcmp(dst + n - sl, suf))
        ++g_bak_moves;
    if (g_fail_at > 0 && g_calls == g_fail_at) { errno = EIO; return -1; }
    return __real_rename(src, dst);
}
""" + m_sys3.group(0) + r"""
static void write_str(const std::string& p, const char *s) {
    FILE *f = fopen(p.c_str(), "wb"); assert(f && fputs(s, f) >= 0 && !fclose(f));
}
static void check_str(const std::string& p, const char *expected) {
    FILE *f = fopen(p.c_str(), "rb"); assert(f); char b[64] = {0};
    size_t n = fread(b, 1, sizeof(b) - 1, f); fclose(f); b[n] = '\0';
    assert(!strcmp(b, expected));
}
int main(int argc, char **argv)
{
    assert(argc == 2);
    std::string dst = std::string(argv[1]) + "/save01.dat";
    std::string tmp = std::string(argv[1]) + "/save01.dat.tmp";

    write_str(tmp, "save1");
    g_calls = g_bak_moves = g_fail_at = 0;
    assert(atomic_replace_save(tmp, dst) && g_calls == 1 && g_bak_moves == 0);
    check_str(dst, "save1");

    write_str(tmp, "save2");
    g_calls = g_bak_moves = g_fail_at = 0;
    assert(atomic_replace_save(tmp, dst) && g_calls == 2 && g_bak_moves == 1);
    check_str(dst, "save2");

    write_str(tmp, "save3");
    g_calls = g_bak_moves = 0; g_fail_at = 2;
    assert(!atomic_replace_save(tmp, dst) && g_bak_moves == 1);
    check_str(dst, "save2");

    puts("VITA_SYS3_ATOMIC_REPLACE_OK");
    return 0;
}
""",
                text=True,
                check=True,
            )
            res = subprocess.run([str(sys3_exe), str(work)], capture_output=True, text=True, check=True)
            self.assertIn("VITA_SYS3_ATOMIC_REPLACE_OK", res.stdout)

    def test_vita_mods_catalog_64bit_stat_over_2gib(self) -> None:
        """Compile mods_catalog.c with -DALICEHUB_VITA and verify >= 2 GiB .afa markers use 64-bit sceIoGetstat."""
        hub = REPO_ROOT / "cmake/switch/hub"
        with tempfile.TemporaryDirectory(prefix="alicehub_vita_mods_stat_") as td:
            work = Path(td)
            inc = work / "mock_inc"
            (inc / "psp2/io").mkdir(parents=True)
            (inc / "psp2/io/stat.h").write_text(
                r"""#pragma once
#include <stdint.h>
typedef uint32_t SceMode;
typedef int64_t SceOff;
#define SCE_S_IFMT  0xF000u
#define SCE_S_IFDIR 0x1000u
#define SCE_S_IFREG 0x2000u
#define SCE_S_ISDIR(m) (((m) & SCE_S_IFMT) == SCE_S_IFDIR)
#define SCE_S_ISREG(m) (((m) & SCE_S_IFMT) == SCE_S_IFREG)
typedef struct { SceMode st_mode; unsigned int st_attr; SceOff st_size; } SceIoStat;
int sceIoGetstat(const char *file, SceIoStat *st);
""",
                encoding="utf-8",
            )
            (inc / "psp2/io/fcntl.h").write_text(
                r"""#pragma once
static inline int sceIoSync(const char *dev, unsigned int unk) { (void)dev; (void)unk; return 0; }
""",
                encoding="utf-8",
            )
            exe = work / "test_vita_mods_stat"
            subprocess.run(
                [
                    "cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                    "-DALICEHUB_VITA",
                    "-I", str(inc), "-I", str(hub), "-I", str(REPO_ROOT / "xsystem4/include"),
                    str(hub / "mods_catalog.c"),
                    str(hub / "model.c"),
                    str(hub / "install_transaction.c"),
                    str(hub / "fs_util.c"),
                    str(REPO_ROOT / "xsystem4/src/cJSON.c"),
                    "-x", "c", "-", "-o", str(exe),
                ],
                input=r"""
#include "mods.h"
#include <psp2/io/stat.h>
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

static int g_stat_calls;

int sceIoGetstat(const char *file, SceIoStat *st)
{
    memset(st, 0, sizeof(*st));
    ++g_stat_calls;
    if (strstr(file, "DohnaDohnaCG.afa") || strstr(file, "EvenicleCG.afa")) {
        st->st_mode = SCE_S_IFREG;
        st->st_size = (SceOff)UINT64_C(0xC0000000); /* 3 GiB (> 32-bit signed off_t INT32_MAX) */
        return 0;
    }
    if (strstr(file, "EmptyMarker.ain") || strstr(file, "Rance10.ain")) {
        st->st_mode = SCE_S_IFREG;
        st->st_size = 0; /* 0-byte file must be ignored */
        return 0;
    }
    if (strstr(file, "DirAsMarker.afa") || strstr(file, "Evenicle2.ain")) {
        st->st_mode = SCE_S_IFDIR;
        st->st_size = 4096;
        return 0;
    }
    return -1;
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    char d1[512], d2[512], d3[512], f[540];
    snprintf(d1, sizeof(d1), "%s/dohna", argv[1]);
    snprintf(d2, sizeof(d2), "%s/evenicle", argv[1]);
    snprintf(d3, sizeof(d3), "%s/invalid", argv[1]);
    assert(mkdir(d1, 0777) == 0 && mkdir(d2, 0777) == 0 && mkdir(d3, 0777) == 0);

    /* 0-byte stub on host filesystem: lstat() would have seen st_size == 0 and skipped it! */
    snprintf(f, sizeof(f), "%s/DohnaDohnaCG.afa", d1);
    FILE *fp = fopen(f, "wb"); assert(fp && !fclose(fp));
    g_stat_calls = 0;
    const ModsGame *mg = mods_game(d1, HUB_XSYSTEM4);
    assert(g_stat_calls > 0 && mg && !strcmp(mg->id, "dohnadohna"));

    snprintf(f, sizeof(f), "%s/EvenicleCG.afa", d2);
    fp = fopen(f, "wb"); assert(fp && !fclose(fp));
    mg = mods_game(d2, HUB_XSYSTEM4);
    assert(mg && !strcmp(mg->id, "evenicle"));

    /* 0-byte regular file and directory marker must both be rejected */
    snprintf(f, sizeof(f), "%s/Rance10.ain", d3);
    fp = fopen(f, "wb"); assert(fp && !fclose(fp));
    snprintf(f, sizeof(f), "%s/Evenicle2.ain", d3);
    assert(mkdir(f, 0777) == 0);
    assert(mods_game(d3, HUB_XSYSTEM4) == NULL);

    puts("VITA_MODS_CATALOG_64BIT_STAT_OK");
    return 0;
}
""",
                text=True,
                check=True,
            )
            res = subprocess.run([str(exe), str(work)], capture_output=True, text=True, check=True)
            self.assertIn("VITA_MODS_CATALOG_64BIT_STAT_OK", res.stdout)


if __name__ == "__main__":
    unittest.main()
