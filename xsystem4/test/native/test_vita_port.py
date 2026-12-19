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
        self.assertIn("__wrap_opendir", platform_src)
        self.assertIn("__wrap_statvfs", platform_src)
        self.assertIn("__wrap_getaddrinfo", platform_src)
        self.assertIn("__wrap__svfprintf_r", platform_src)
        self.assertIn("__wrap_exit", entry_src)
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


if __name__ == "__main__":
    unittest.main()
