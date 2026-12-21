import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[3]
XSYS4_DIR = REPO_ROOT / "xsystem4"
TOOLS_DIR = XSYS4_DIR / "tools"
sys.path.insert(0, str(TOOLS_DIR))

import gen_wasm_hll_sigs as gen  # noqa: E402


class TestWasmHllSigs(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.c_sigs_table, cls.dispatch_sigs, cls.stats = gen.parse_all_hll(XSYS4_DIR)
        cls.c_sigs_map = dict(cls.c_sigs_table)
        cls.generated_c = gen.render_c_include(cls.c_sigs_table, cls.dispatch_sigs, cls.stats)

    def test_all_libraries_and_exports_resolved(self):
        self.assertGreaterEqual(self.stats["libraries"], 130)
        self.assertGreaterEqual(self.stats["total_exports"], 4500)
        self.assertGreaterEqual(self.stats["fixed_table_entries"], 4400)
        self.assertGreaterEqual(self.stats["distinct_hll_sigs"], 98)
        self.assertGreaterEqual(self.stats["total_dispatch_sigs"], self.stats["distinct_hll_sigs"])

    def test_tables_strictly_sorted_ascii(self):
        keys = [k.encode("ascii") for k, _ in self.c_sigs_table]
        self.assertEqual(keys, sorted(keys))
        self.assertEqual(len(keys), len(set(keys)), "Duplicate keys in wasm_hll_c_sigs[]")

        multi = self.stats["multi_sigs_table"]
        multi_keys = [(k.encode("ascii"), sig) for k, sig in multi]
        self.assertEqual(multi_keys, sorted(multi_keys))

    def test_sig_bit_packing_no_collision_at_25_args(self):
        params_25 = ("I",) + ("F",) * 24
        for ret_kind in (gen.WASM_RET_VOID, gen.WASM_RET_I32, gen.WASM_RET_F32, gen.WASM_RET_I64):
            encoded = gen.encode_sig(ret_kind, params_25)
            dec_ret, dec_params = gen.decode_sig(encoded)
            self.assertEqual(dec_ret, ret_kind)
            self.assertEqual(dec_params, params_25)

    def test_known_tricky_hll_signatures(self):
        expected_fixed = {
            # 25-arg float transform function (arg 0 int, args 1..24 float, returns int/bool)
            "ChipmunkSpriteEngine.SP_SetSpriteTransformPos": "I_IFFFFFFFFFFFFFFFFFFFFFFFF",
            # Macro-aliased SACT2 exports
            "SACT2.SetWP": "I_I",
            "SACT2.Init": "I_II",
            "SACTDX.Init": "I_II",
            "SACT2.Key_IsDown": "I_I",
            # PartsEngine fixed & macro-generated scrollbar APIs
            "PartsEngine.SetPartsCG": "I_IIII",
            "PartsEngine.SetPartsMagX": "V_IF",
            "PartsEngine.GetComponentMagX": "F_I",
            "PartsEngine.SetVScrollbarOverrideUpCGName": "V_II",
            "PartsEngine.GetVScrollbarScrollRate": "F_I",
            # SystemService SERVICE_VARIABLE_EXPORTS macro
            "SystemService.SystemVariable_IsExist": "I_I",
            "SystemService.SystemVariable_Set": "V_II",
            "SystemService.GameVariable_IsExist": "I_I",
            "SystemService.GameVariable_Set": "V_II",
            # KiwiSoundEngine vs KiwiSoundEngine_v12 disambiguation
            "KiwiSoundEngine.Music_IsExist": "I_I",
            "KiwiSoundEngine_v12.Fade": "I_IIFII",
            # Multi-library export macros
            "DrawDungeon.SetDrawFlag": "V_II",
            "DrawDungeon2.SetDrawFlag": "V_II",
            "DrawDungeon14.SetDrawFlag": "V_II",
            "ReignEngine.CreatePlugin": "I_0",
            "SealEngine.CreatePlugin": "I_0",
            "TapirEngine.SetInstanceDrawParam": "I_IIII",
            # Standard math functions
            "Math.Sin": "F_F",
            "Math.Atan2": "F_FF",
        }
        for key, exp in expected_fixed.items():
            self.assertIn(key, self.c_sigs_map, f"Missing fixed sig entry: {key}")
            self.assertEqual(gen.format_sig(self.c_sigs_map[key]), exp, f"Wrong sig for {key}")

        # Overloaded / multi-signature replaced functions must be excluded from fixed table
        # and present in multi_sig_entries with all variant signatures in dispatch_sigs.
        dispatch_set = set(self.dispatch_sigs)
        for key in (
            "ChipmunkSpriteEngine.Init",
            "PartsEngine.SetHGaugeRate",
            "PartsEngine.Parts_SetNumeralFont",
            "PartsEngine.GetButtonCGName",
            "PartsEngine.GetLayoutBoxReturnSize",
            "SystemService.IsResetOnce",
            "MainEXFile.Int",
            "Math.AbsF",
        ):
            self.assertNotIn(key, self.c_sigs_map, f"Multi-sig entry should not be in fixed table: {key}")
            self.assertIn(key, self.stats["multi_sig_entries"], f"Missing multi-sig entry: {key}")
            for variant_sig in self.stats["multi_sig_entries"][key]:
                self.assertIn(variant_sig, dispatch_set)

    def test_generated_c_compiles_and_dispatches_correctly(self):
        cc = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")
        self.assertIsNotNone(cc, "A host C compiler is required to compile-check generated dispatcher")

        with tempfile.TemporaryDirectory(prefix="wasm_hll_test_") as td:
            inc_path = Path(td) / "wasm_hll_dispatch.inc"
            inc_path.write_text(self.generated_c, encoding="utf-8")

            harness_c = Path(td) / "harness.c"
            harness_c.write_text(
                r"""
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "wasm_hll_dispatch.inc"

static int g_void_sum = 0;
static void fn_void_ii(int a, int b) { g_void_sum = a + b; }
static int fn_i_if(int a, float b) { return a * 10 + (int)(b * 2.0f); }
static float fn_f_ff(float a, float b) { return a * 3.0f + b; }
static int fn_25(
    int id,
    float f0, float f1, float f2, float f3, float f4, float f5,
    float f6, float f7, float f8, float f9, float f10, float f11,
    float f12, float f13, float f14, float f15, float f16, float f17,
    float f18, float f19, float f20, float f21, float f22, float f23)
{
    float s = f0 + f1 + f2 + f3 + f4 + f5 + f6 + f7 + f8 + f9 + f10 + f11
            + f12 + f13 + f14 + f15 + f16 + f17 + f18 + f19 + f20 + f21 + f22 + f23;
    return id * 1000 + (int)lroundf(s);
}

static uint32_t f2u(float f) {
    uint32_t u;
    memcpy(&u, &f, sizeof(u));
    return u;
}

int main(void) {
    uint32_t sig = 0;
    assert(wasm_hll_lookup_c_sig("ChipmunkSpriteEngine", "SP_SetSpriteTransformPos", &sig));
    assert(WASM_HLL_SIG_RET(sig) == WASM_RET_I32);
    assert(WASM_HLL_SIG_NARGS(sig) == 25u);
    assert(WASM_HLL_SIG_FMASK(sig) == 0x01FFFFFEu);

    assert(wasm_hll_lookup_c_sig("PartsEngine", "SetPartsCG", &sig));
    assert(sig == WASM_HLL_SIG(WASM_RET_I32, 4, 0));

    assert(!wasm_hll_lookup_c_sig("NoSuchLib", "NoSuchFunc", &sig));
    assert(!wasm_hll_lookup_c_sig("ChipmunkSpriteEngine", "Init", &sig));

    // Multi-sig return-type mismatch resolution: AIN void vs C int
    uint32_t resolved = wasm_hll_resolve_c_sig(
        "ChipmunkSpriteEngine", "Init", WASM_HLL_SIG(WASM_RET_VOID, 1, 0), false);
    assert(resolved == WASM_HLL_SIG(WASM_RET_I32, 1, 0));

    resolved = wasm_hll_resolve_c_sig(
        "PartsEngine", "SetHGaugeRate", WASM_HLL_SIG(WASM_RET_VOID, 4, 0x6u), true);
    assert(resolved == WASM_HLL_SIG(WASM_RET_I32, 4, 0x6u));

    // Dispatch void(int, int)
    uint32_t wargs[32] = {0};
    int64_t rbuf = 0;
    wargs[0] = 17;
    wargs[1] = 25;
    assert(wasm_hll_invoke((void *)fn_void_ii, WASM_HLL_SIG(WASM_RET_VOID, 2, 0), WASM_RET_VOID, wargs, &rbuf));
    assert(g_void_sum == 42);

    // Dispatch int(int, float) with AIN expecting int, then with AIN expecting void
    wargs[0] = 7;
    wargs[1] = f2u(4.5f);
    rbuf = 0;
    assert(wasm_hll_invoke((void *)fn_i_if, WASM_HLL_SIG(WASM_RET_I32, 2, 0x2u), WASM_RET_I32, wargs, &rbuf));
    int32_t ri = 0;
    memcpy(&ri, &rbuf, sizeof(ri));
    assert(ri == 79);

    rbuf = 0x1234;
    assert(wasm_hll_invoke((void *)fn_i_if, WASM_HLL_SIG(WASM_RET_I32, 2, 0x2u), WASM_RET_VOID, wargs, &rbuf));
    assert(rbuf == 0x1234);

    // Dispatch float(float, float)
    wargs[0] = f2u(2.5f);
    wargs[1] = f2u(1.25f);
    rbuf = 0;
    assert(wasm_hll_invoke((void *)fn_f_ff, WASM_HLL_SIG(WASM_RET_F32, 2, 0x3u), WASM_RET_F32, wargs, &rbuf));
    float rf = 0.0f;
    memcpy(&rf, &rbuf, sizeof(rf));
    assert(fabsf(rf - 8.75f) < 1e-6f);

    // Dispatch 25-arg function (1 int + 24 floats, bit 24 set in fmask!)
    wargs[0] = 5;
    for (int i = 0; i < 24; i++)
        wargs[1 + i] = f2u((float)(i + 1)); // sum 1..24 = 300
    rbuf = 0;
    assert(wasm_hll_invoke((void *)fn_25, WASM_HLL_SIG(WASM_RET_I32, 25, 0x01FFFFFEu), WASM_RET_I32, wargs, &rbuf));
    memcpy(&ri, &rbuf, sizeof(ri));
    assert(ri == 5300);

    puts("OK");
    return 0;
}
""",
                encoding="utf-8",
            )

            exe = Path(td) / "harness"
            subprocess.run(
                [cc, "-std=c11", "-Wall", "-Wextra", "-Werror", f"-I{td}", str(harness_c), "-lm", "-o", str(exe)],
                check=True,
            )
            res = subprocess.run([str(exe)], check=True, capture_output=True, text=True)
            self.assertEqual(res.stdout.strip(), "OK")

    def test_cli_idempotent_generation(self):
        with tempfile.TemporaryDirectory(prefix="wasm_hll_cli_") as td:
            out_path = Path(td) / "wasm_hll_dispatch.inc"
            cmd = [sys.executable, str(TOOLS_DIR / "gen_wasm_hll_sigs.py"), "--out", str(out_path)]
            subprocess.run(cmd, check=True)
            mtime1 = out_path.stat().st_mtime_ns
            content1 = out_path.read_text(encoding="utf-8")
            self.assertIn("wasm_hll_c_sigs[]", content1)
            self.assertIn("wasm_hll_invoke(", content1)
            # Re-running should keep identical content without rewriting
            subprocess.run(cmd, check=True)
            self.assertEqual(out_path.stat().st_mtime_ns, mtime1)

    def test_wasm_cjk_font_fallback_and_env_export_wiring(self):
        """All 3 WASM engines must export ENV and support crisp NotoSansCJK-Regular.ttc + HanaMinA fallback."""
        for cmake_rel in (
            "xsystem4/CMakeLists.txt",
            "xsystem35/src/CMakeLists.txt",
            "cmake/system3/CMakeLists.txt",
        ):
            text = (REPO_ROOT / cmake_rel).read_text(encoding="utf-8")
            self.assertIn("-sEXPORTED_RUNTIME_METHODS=FS,IDBFS,ENV,", text, f"Missing ENV export in {cmake_rel}")

        build_sh = (REPO_ROOT / "cmake/wasm/build.sh").read_text(encoding="utf-8")
        self.assertIn("NotoSansCJK-Regular.ttc", build_sh)
        self.assertIn("HanaMinA.ttf", build_sh)

        workflow = (REPO_ROOT / ".github/workflows/build.yml").read_text(encoding="utf-8")
        self.assertIn("fonts-noto-cjk", workflow)
        self.assertIn('"NotoSansCJK-Regular.ttc"', workflow)

        runtime_js = (REPO_ROOT / "web/js/runtime.js").read_text(encoding="utf-8")
        self.assertIn("NotoSansCJK-Regular.ttc", runtime_js)
        self.assertIn("HanaMinA.ttf", runtime_js)
        self.assertIn("XSYSTEM4_FONT_GOTHIC_SC", runtime_js)
        self.assertIn("XSYSTEM35_FONT_FALLBACK", runtime_js)

        font_ft = (REPO_ROOT / "xsystem4/src/font_freetype.c").read_text(encoding="utf-8")
        self.assertIn("defined(__EMSCRIPTEN__)", font_ft)
        self.assertIn("is_jp_face_name", font_ft)

        sys4_text = (REPO_ROOT / "xsystem4/src/text.c").read_text(encoding="utf-8")
        self.assertIn('"/fonts/NotoSansCJK-Regular.ttc"', sys4_text)

        sys35_font = (REPO_ROOT / "xsystem35/src/font.c").read_text(encoding="utf-8")
        self.assertIn('"/fonts/NotoSansCJK-Regular.ttc"', sys35_font)
        self.assertIn('"/fonts/HanaMinA.ttf"', sys35_font)

        sys3_cmake = (REPO_ROOT / "cmake/system3/CMakeLists.txt").read_text(encoding="utf-8")
        self.assertIn("get_emscripten_cjk_fallback_font", sys3_cmake)
        self.assertIn("/fonts/NotoSansCJK-Regular.ttc", sys3_cmake)
        self.assertIn("TTF_OpenFontIndex", sys3_cmake)

    def test_wasm_feature_bridges_and_guards(self):
        """Verify WASM C/C++ bridges export mixer, quicksave, UI scale, upscaler, and modifiers."""
        wasm_bridge = (REPO_ROOT / "xsystem4/src/wasm_bridge.c").read_text(encoding="utf-8")
        for sym in (
            "alicehub_xsystem4_set_audio_mixer",
            "alicehub_xsystem4_get_audio_mixer_json",
            "alicehub_xsystem4_set_ui_scale",
            "alicehub_xsystem4_set_upscaler_json",
            "alicehub_xsystem4_quicksave_list_json",
            "alicehub_xsystem4_quicksave_enqueue",
            "alicehub_xsystem4_quicksave_poll_json",
            "alicehub_xsystem4_quicksave_delete_json",
            "alicehub_xsystem4_modifier_current_game",
            "alicehub_xsystem4_modifier_get_lock_mask",
            "alicehub_xsystem4_modifier_set_lock_mask",
            "alicehub_xsystem4_modifier_apply_action",
            "alicehub_xsystem4_is_movie_playing",
            "alicehub_xsystem4_skip_movie",
            "alicehub_xsystem4_get_logical_width",
            "alicehub_xsystem4_get_logical_height",
            "alicehub_xsystem4_set_display_size",
        ):
            self.assertIn(sym, wasm_bridge, f"Missing WASM export {sym}")

        qs_c = (REPO_ROOT / "xsystem4/src/quicksave.c").read_text(encoding="utf-8")
        self.assertIn("globalThis.alicehubSyncFS", qs_c)
        self.assertIn("SDL_THREADS_DISABLED", qs_c)
        self.assertIn("static inline void qs_lock(void)", qs_c)

        video_c = (REPO_ROOT / "xsystem4/src/video.c").read_text(encoding="utf-8")
        self.assertIn("viewport[2] >= source->w && viewport[3] >= source->h", video_c)
        self.assertIn("apply_pending_display_resize", video_c)
        self.assertIn("upscaler.implicit_default", video_c)
        self.assertIn("gfx_request_display_size", video_c)

        sys3_mod = (REPO_ROOT / "cmake/system3/system3_modifier.cpp").read_text(encoding="utf-8")
        for sym in (
            "system3_request_restart",
            "system3_mod_current_game",
            "system3_mod_get_live_state_json",
            "system3_mod_apply_action",
            "system3_mod_get_locks",
            "system3_mod_set_locks",
        ):
            self.assertIn(sym, sys3_mod, f"Missing System 3 WASM export {sym}")

        sys35_save = (REPO_ROOT / "xsystem35/src/savedata.c").read_text(encoding="utf-8")
        self.assertIn("globalThis.xsystem35?.shell?.syncfs", sys35_save)

        modifier_c = (REPO_ROOT / "xsystem4/src/modifier.c").read_text(encoding="utf-8")
        self.assertIn(
            "#if defined(__ANDROID__) || defined(ALICEHUB_IOS) || defined(__SWITCH__) || defined(ALICEHUB_RUNTIME_MENU) || defined(__EMSCRIPTEN__)",
            modifier_c,
        )
        self.assertIn(
            "#if defined(__ANDROID__) || defined(ALICEHUB_IOS) || ((defined(__SWITCH__) || defined(ALICEHUB_RUNTIME_MENU) || defined(__EMSCRIPTEN__)) && !defined(MODIFIER_OFFLINE_ONLY))",
            modifier_c,
        )

    def test_wasm_cmake_asyncify_and_r2_tooling_guards(self):
        """Verify xsystem35 Asyncify indirect instrumentation, System 3 CD-DA loop polarity, and optimize_r2_web hardening."""
        sys35_cmake = (REPO_ROOT / "xsystem35/src/CMakeLists.txt").read_text(encoding="utf-8")
        sys35_cmake_code = "\n".join(
            line for line in sys35_cmake.splitlines() if not line.lstrip().startswith("#")
        )
        self.assertNotIn(
            "ASYNCIFY_IGNORE_INDIRECT",
            sys35_cmake_code,
            "ASYNCIFY_IGNORE_INDIRECT=1 breaks musl fread -> __stdio_read and cddev->start indirect calls under LAZYFS",
        )
        self.assertIn("ASYNCIFY_STACK_SIZE=131072", sys35_cmake_code)

        sys3_cmake = (REPO_ROOT / "cmake/system3/CMakeLists.txt").read_text(encoding="utf-8")
        sys3_cmake_code = "\n".join(
            line for line in sys3_cmake.splitlines() if not line.lstrip().startswith("#")
        )
        self.assertNotIn(
            "ASYNCIFY_IGNORE_INDIRECT",
            sys3_cmake_code,
            "ASYNCIFY_IGNORE_INDIRECT=1 breaks SDL_ttf/FreeType SDL_RWread and FILEIO::Fread indirect calls under LAZYFS",
        )
        self.assertIn("ASYNCIFY_STACK_SIZE=131072", sys3_cmake_code)
        self.assertIn(
            "globalThis.xsystem35.cdPlayer.play($0, $1); },\n\t\t\t   cd_track[page] + 1, next_loop ? 1 : 0);",
            sys3_cmake,
            "System 3 CD-DA BGM loop flag must pass 1 for looping tracks and 0 for one-shot tracks",
        )

        import importlib.util
        import tempfile
        import zipfile

        spec = importlib.util.spec_from_file_location(
            "optimize_r2_web", REPO_ROOT / "scripts/optimize_r2_web.py"
        )
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)

        # Path traversal & drive letter rejection
        for bad in ("../evil.txt", "a/../../b", "C:\\Windows\\win.ini", "/etc/passwd", "foo\x00bar", ".", ".."):
            self.assertEqual(mod.sanitize_rel_path(bad), "", f"Should reject unsafe path: {bad!r}")
        self.assertEqual(mod.sanitize_rel_path("Data\\Sub/File.afa"), "Data/Sub/File.afa")
        self.assertEqual(mod.sanitize_basename("mod.zip"), "mod.zip")
        for bad_base in ("../mod.zip", "-evil.rar", "a/b.zip", ".."):
            self.assertEqual(mod.sanitize_basename(bad_base), "", f"Should reject unsafe basename: {bad_base!r}")

        # Symlinks inside extracted mod directories must be skipped when repacking STORE ZIPs
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            src = root / "mod"
            src.mkdir()
            (src / "Rance10.ain").write_bytes(b"AIN0")
            secret = root / "secret.txt"
            secret.write_text("TOP_SECRET", encoding="utf-8")
            (src / "leak.txt").symlink_to(secret)
            out_zip = root / "out.zip"
            count = mod.repack_dir_as_store_zip(src, out_zip)
            self.assertEqual(count, 1)
            with zipfile.ZipFile(out_zip) as zf:
                self.assertEqual(zf.namelist(), ["Rance10.ain"])

        # Cloudflare CORS rule must never emit invalid wildcard port syntax (`http://localhost:*`)
        rule = mod.build_cloudflare_rule_doc("alicehub.000.moe")
        origins = rule["recommended_r2_cors"][0]["AllowedOrigins"]
        self.assertTrue(origins)
        for origin in origins:
            self.assertNotIn(":*", origin)

    def test_wasm_audio_poll_cooperative_yield(self):
        """Tight audio status polling loops (e.g. Haruka's `while (SACTDX.Sound_IsPlay(2)) {}`)
        must yield to the browser event loop under __EMSCRIPTEN__ while keeping normal
        60 FPS per-frame queries and idle channel queries zero-overhead.
        """
        cc = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")
        self.assertIsNotNone(cc, "A host C compiler is required to compile-check audio poll yield")

        def extract_block(rel_path: str, start_marker: str, preprocessor_block: bool = False) -> str:
            text = (REPO_ROOT / rel_path).read_text(encoding="utf-8").replace("\r\n", "\n")
            idx = text.index(start_marker)
            if preprocessor_block:
                depth = 0
                out = []
                for line in text[idx:].splitlines():
                    stripped = line.lstrip()
                    if stripped.startswith("#if"):
                        depth += 1
                    elif stripped.startswith("#endif"):
                        depth -= 1
                    out.append(line)
                    if depth == 0:
                        break
                return "\n".join(out)
            brace = text.index("{", idx)
            depth = 1
            pos = brace + 1
            while depth > 0:
                ch = text[pos]
                if ch == "{":
                    depth += 1
                elif ch == "}":
                    depth -= 1
                pos += 1
            return text[idx:pos]

        # 1. Source wiring checks across Emscripten yield points
        video_c = (REPO_ROOT / "xsystem4/src/video.c").read_text(encoding="utf-8")
        self.assertIn('#include <emscripten.h>\n#include "mixer.h"', video_c.replace("\r\n", "\n"))
        self.assertIn("alicehub_wasm_wait_vsync();\n\tmixer_note_main_thread_yield();", video_c.replace("\r\n", "\n"))
        self.assertIn("emscripten_sleep(ms);\n\tmixer_note_main_thread_yield();", video_c.replace("\r\n", "\n"))

        input_c = (REPO_ROOT / "xsystem4/src/input.c").read_text(encoding="utf-8")
        self.assertIn("emscripten_sleep(0);\n\t\tmixer_note_main_thread_yield();", input_c.replace("\r\n", "\n"))

        audio_mixer_c = (REPO_ROOT / "xsystem4/src/audio_mixer.c").read_text(encoding="utf-8")
        self.assertGreaterEqual(audio_mixer_c.count("Module.__alicehubPumpWorklet()"), 2)
        self.assertIn("emscripten_sleep(EMSCRIPTEN_AUDIO_POLL_SLEEP_MS);", audio_mixer_c)
        sleep_pos = audio_mixer_c.index("emscripten_sleep(EMSCRIPTEN_AUDIO_POLL_SLEEP_MS);")
        self.assertIn("Module.__alicehubPumpWorklet()", audio_mixer_c[sleep_pos:])
        self.assertIn("emscripten_audio_yield_in_progress", audio_mixer_c)

        # 2. Extract and compile the actual C implementations from audio_mixer.c, audio.c, KiwiSoundEngine_v12.c
        mixer_block = extract_block(
            "xsystem4/src/audio_mixer.c",
            "#if defined(__EMSCRIPTEN__) || defined(ALICEHUB_TEST_EMSCRIPTEN_AUDIO_YIELD)",
            preprocessor_block=True,
        )
        audio_fns = "\n\n".join([
            extract_block("xsystem4/src/audio.c", "static int audio_is_playing("),
            "bool wav_is_playing(int id) { return audio_is_playing(&wav, id); }",
            "bool bgm_is_playing(int id) { return audio_is_playing(&bgm, id); }",
            extract_block("xsystem4/src/audio.c", "static bool audio_is_fading("),
            "bool wav_is_fading(int id) { return audio_is_fading(&wav, id); }",
            "bool bgm_is_fading(int id) { return audio_is_fading(&bgm, id); }",
            extract_block("xsystem4/src/audio.c", "static int audio_get_pos("),
            "int wav_get_pos(int id) { return audio_get_pos(&wav, id); }",
            "int bgm_get_pos(int id) { return audio_get_pos(&bgm, id); }",
            extract_block("xsystem4/src/audio.c", "static int audio_get_sample_pos("),
            "int wav_get_sample_pos(int id) { return audio_get_sample_pos(&wav, id); }",
            "int bgm_get_sample_pos(int id) { return audio_get_sample_pos(&bgm, id); }",
            extract_block("xsystem4/src/audio.c", "static int audio_get_volume("),
            "int wav_get_volume(int id) { return audio_get_volume(&wav, id); }",
            "int bgm_get_volume(int id) { return audio_get_volume(&bgm, id); }",
        ])
        kiwi_fns = "\n\n".join([
            extract_block("xsystem4/src/hll/KiwiSoundEngine_v12.c", "static bool kiwi_playing("),
            extract_block("xsystem4/src/hll/KiwiSoundEngine_v12.c", "static bool kiwi_fading("),
            extract_block("xsystem4/src/hll/KiwiSoundEngine_v12.c", "static int kiwi_position("),
            extract_block("xsystem4/src/hll/KiwiSoundEngine_v12.c", "static bool kiwi_playing_se("),
        ])

        harness = (
            r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

struct channel {
    int playing;
    int fading;
    int pos_ms;
    int sample_pos;
    int volume;
    int remaining_pumps;
    int remaining_fade_pumps;
};

struct effect_voice {
    struct channel *channel;
    struct effect_voice *next;
};

struct effect {
    struct effect_voice *voices;
};

struct id_pool {
    void *slots[16];
};

static struct id_pool wav, bgm, sounds, effects;

static void *id_pool_get(struct id_pool *pool, int id) {
    if (id < 0 || id >= 16) return NULL;
    return pool->slots[id];
}

static int channel_is_playing(struct channel *ch) { return ch->playing; }
static int channel_is_fading(struct channel *ch) { return ch->fading; }
static int channel_get_pos(struct channel *ch) { return ch->pos_ms; }
static int channel_get_sample_pos(struct channel *ch) { return ch->sample_pos; }
static int channel_get_volume(struct channel *ch) { return ch->volume; }

static uint64_t g_now_ms = 0;
static unsigned g_sleep_calls = 0;
static unsigned g_last_sleep_ms = 0;
static struct channel *g_pumped_channel = NULL;
static bool g_evict_slot_on_pump = false;
static struct id_pool *g_evict_pool = NULL;
static int g_evict_id = -1;
static bool g_reenter_poll_on_pump = false;
static unsigned g_reenter_calls = 0;
bool wav_is_playing(int id);

uint64_t alicehub_test_get_ticks64(void) { return g_now_ms; }

void alicehub_test_pump_and_sleep(unsigned ms) {
    g_sleep_calls++;
    g_last_sleep_ms = ms;
    g_now_ms += ms;
    if (g_reenter_poll_on_pump) {
        g_reenter_poll_on_pump = false;
        g_reenter_calls++;
        // Must not recursively unwind/sleep even when burst/interval thresholds are met.
        assert(wav_is_playing(2) == true);
    }
    if (g_evict_slot_on_pump && g_evict_pool && g_evict_id >= 0) {
        g_evict_pool->slots[g_evict_id] = NULL;
        g_evict_slot_on_pump = false;
    }
    if (g_pumped_channel) {
        if (g_pumped_channel->playing) {
            g_pumped_channel->pos_ms += (int)ms;
            g_pumped_channel->sample_pos += (int)(ms * 44);
            if (g_pumped_channel->remaining_pumps > 0) {
                g_pumped_channel->remaining_pumps--;
                if (g_pumped_channel->remaining_pumps == 0)
                    g_pumped_channel->playing = 0;
            }
        }
        if (g_pumped_channel->fading && g_pumped_channel->remaining_fade_pumps > 0) {
            g_pumped_channel->remaining_fade_pumps--;
            g_pumped_channel->volume = g_pumped_channel->remaining_fade_pumps * 20;
            if (g_pumped_channel->remaining_fade_pumps == 0)
                g_pumped_channel->fading = 0;
        }
    }
}
"""
            + "\n"
            + mixer_block
            + "\n"
            + audio_fns
            + "\n"
            + kiwi_fns
            + r"""
int main(void) {
    struct channel ch2 = { .playing = 1, .remaining_pumps = 4 };
    wav.slots[2] = &ch2;
    g_pumped_channel = &ch2;

    // 1. Haruka title-screen tight loop: `while (SACTDX.Sound_IsPlay(2)) {}`
    //    must yield cooperatively and exit once playback finishes.
    mixer_note_main_thread_yield();
    g_sleep_calls = 0;
    unsigned iters = 0;
    while (wav_is_playing(2)) {
        iters++;
        assert(iters < 1000);
    }
    assert(g_sleep_calls == 4);
    assert(g_last_sleep_ms == EMSCRIPTEN_AUDIO_POLL_SLEEP_MS);
    assert(ch2.playing == 0);

    // 2. Normal 60 FPS gameplay: up to 10 polls per 15ms frame with vsync yield
    //    must NEVER trigger extra audio poll sleeps.
    ch2.playing = 1;
    ch2.remaining_pumps = 999;
    g_sleep_calls = 0;
    for (int frame = 0; frame < 20; frame++) {
        mixer_note_main_thread_yield();
        for (int p = 0; p < 10; p++) {
            assert(wav_is_playing(2) == true);
        }
        g_now_ms += 15;
    }
    assert(g_sleep_calls == 0);

    // 3. Idle / unprepared channels must NEVER trigger sleeps even in tight loops.
    ch2.playing = 0;
    g_sleep_calls = 0;
    for (int i = 0; i < 1000; i++) {
        assert(wav_is_playing(2) == false);
        assert(wav_is_playing(9) == false);
        assert(bgm_is_fading(0) == false);
        assert(kiwi_playing(2) == false);
        assert(kiwi_playing_se(2) == false);
    }
    assert(g_sleep_calls == 0);

    // 4. Slow busy-wait loop (>= 16ms elapsed with < 64 polls) must yield via time interval.
    ch2.playing = 1;
    ch2.remaining_pumps = 1;
    mixer_note_main_thread_yield();
    g_sleep_calls = 0;
    assert(wav_is_playing(2) == true);
    assert(g_sleep_calls == 0);
    g_now_ms += 16;
    assert(wav_is_playing(2) == false);
    assert(g_sleep_calls == 1);

    // 5. BGM fade & volume polling loops (`while (Music_IsFade)` / `while (Sound_GetVolume > 0)`).
    struct channel ch0 = { .playing = 1, .fading = 1, .volume = 60, .remaining_pumps = 100, .remaining_fade_pumps = 3 };
    bgm.slots[0] = &ch0;
    g_pumped_channel = &ch0;
    mixer_note_main_thread_yield();
    g_sleep_calls = 0;
    iters = 0;
    while (bgm_is_fading(0)) {
        iters++;
        assert(iters < 1000);
    }
    assert(g_sleep_calls == 3 && ch0.fading == 0 && ch0.volume == 0);

    ch0.fading = 1;
    ch0.volume = 60;
    ch0.remaining_fade_pumps = 3;
    mixer_note_main_thread_yield();
    g_sleep_calls = 0;
    iters = 0;
    while (bgm_get_volume(0) > 0) {
        iters++;
        assert(iters < 1000);
    }
    assert(g_sleep_calls == 3);

    // 6. Position & sample-position polling loops (`while (Sound_GetPos < target)`).
    ch0.pos_ms = 0;
    ch0.sample_pos = 0;
    ch0.remaining_pumps = 100;
    mixer_note_main_thread_yield();
    g_sleep_calls = 0;
    iters = 0;
    while (bgm_get_pos(0) < 24) {
        iters++;
        assert(iters < 1000);
    }
    assert(g_sleep_calls == 3);

    ch0.sample_pos = 0;
    mixer_note_main_thread_yield();
    g_sleep_calls = 0;
    iters = 0;
    while (bgm_get_sample_pos(0) < 1000) {
        iters++;
        assert(iters < 1000);
    }
    assert(g_sleep_calls == 3);

    // 7. KiwiSoundEngine_v12 polling APIs (IsPlay, IsFade, GetPos, IsPlaySe).
    struct channel kch = { .playing = 1, .fading = 1, .pos_ms = 0, .remaining_pumps = 2, .remaining_fade_pumps = 2 };
    sounds.slots[1] = &kch;
    g_pumped_channel = &kch;
    mixer_note_main_thread_yield();
    g_sleep_calls = 0;
    iters = 0;
    while (kiwi_playing(1)) {
        iters++;
        assert(iters < 1000);
    }
    assert(g_sleep_calls == 2 && kch.playing == 0);

    kch.playing = 1;
    kch.fading = 1;
    kch.remaining_pumps = 100;
    kch.remaining_fade_pumps = 2;
    mixer_note_main_thread_yield();
    g_sleep_calls = 0;
    iters = 0;
    while (kiwi_fading(1)) {
        iters++;
        assert(iters < 1000);
    }
    assert(g_sleep_calls == 2);

    kch.pos_ms = 0;
    mixer_note_main_thread_yield();
    g_sleep_calls = 0;
    iters = 0;
    while (kiwi_position(1) < 16) {
        iters++;
        assert(iters < 1000);
    }
    assert(g_sleep_calls == 2);

    struct channel sech = { .playing = 1, .remaining_pumps = 2 };
    struct effect_voice ev = { .channel = &sech, .next = NULL };
    struct effect eff = { .voices = &ev };
    effects.slots[3] = &eff;
    g_pumped_channel = &sech;
    mixer_note_main_thread_yield();
    g_sleep_calls = 0;
    iters = 0;
    while (kiwi_playing_se(3)) {
        iters++;
        assert(iters < 1000);
    }
    assert(g_sleep_calls == 2 && sech.playing == 0);

    // 8. Re-fetch safety: if a channel slot is removed while yielded, return false cleanly (no UAF).
    kch.playing = 1;
    kch.remaining_pumps = 100;
    sounds.slots[1] = &kch;
    g_pumped_channel = &kch;
    g_evict_slot_on_pump = true;
    g_evict_pool = &sounds;
    g_evict_id = 1;
    mixer_note_main_thread_yield();
    g_now_ms += 16;
    assert(kiwi_playing(1) == false);

    // 9. Re-entrancy guard: polling inside an active yield must never recurse into a nested sleep.
    ch2.playing = 1;
    ch2.remaining_pumps = 1;
    wav.slots[2] = &ch2;
    g_pumped_channel = &ch2;
    g_reenter_poll_on_pump = true;
    g_reenter_calls = 0;
    mixer_note_main_thread_yield();
    g_sleep_calls = 0;
    g_now_ms += 16;
    assert(wav_is_playing(2) == false);
    assert(g_reenter_calls == 1);
    assert(g_sleep_calls == 1);

    puts("OK");
    return 0;
}
"""
        )

        with tempfile.TemporaryDirectory(prefix="wasm_audio_yield_test_") as td:
            c_path = Path(td) / "harness.c"
            exe_path = Path(td) / "harness"
            c_path.write_text(harness, encoding="utf-8")
            subprocess.run(
                [
                    cc,
                    "-std=c11",
                    "-Wall",
                    "-Wextra",
                    "-Werror",
                    "-DALICEHUB_TEST_EMSCRIPTEN_AUDIO_YIELD",
                    str(c_path),
                    "-o",
                    str(exe_path),
                ],
                check=True,
            )
            res = subprocess.run([str(exe_path)], check=True, capture_output=True, text=True)
            self.assertEqual(res.stdout.strip(), "OK")


    def test_vm_method_call_invalid_receiver_recovery(self):
        """method_call() must reject invalid/non-struct/GLOBAL_PAGE receivers while preserving
        exact return-slot widths (including 2-slot AIN_IFACE / ref-primitive and multi-slot
        AIN_OPTION), and must STILL execute valid destructing objects (exiting=true)."""
        cc = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")
        self.assertIsNotNone(cc, "A host C compiler is required")

        vm_c = (REPO_ROOT / "xsystem4/src/vm.c").read_text(encoding="utf-8").replace("\r\n", "\n")
        start = vm_c.index("static void method_call(int fno, int return_address)")
        brace = vm_c.index("{", start)
        depth, pos = 1, brace + 1
        while depth > 0:
            if vm_c[pos] == "{":
                depth += 1
            elif vm_c[pos] == "}":
                depth -= 1
            pos += 1
        method_call_src = vm_c[start:pos]

        harness = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#define unlikely(x) (x)
#define INVALID_VAR_WARN_LIMIT 10
#define WARNING(...) ((void)0)

enum ain_data_type { AIN_VOID = 0, AIN_INT = 10, AIN_STRING = 12, AIN_OPTION = 100, AIN_IFACE = 101, AIN_REF_INT = 102 };
enum page_type { GLOBAL_PAGE = 0, LOCAL_PAGE = 1, STRUCT_PAGE = 2 };
enum vm_heap_type { VM_PAGE = 1 };

struct ain_type { enum ain_data_type data; const struct ain_type *array_type; };
struct ain_function { const char *name; struct ain_type return_type; int nr_args; };
struct ain { int nr_functions; struct ain_function *functions; };
struct page { enum page_type type; struct { int struct_ptr; } local; };
struct heap_slot { enum vm_heap_type type; struct page *page; bool exiting; };
union vm_value { int32_t i; };
struct call_frame { int fno; int page_slot; int return_address; };

static struct ain *ain;
static struct heap_slot heap[8];
static struct page pages[8];
static union vm_value stack[32];
static int stack_ptr = 0;
static struct call_frame call_stack[8];
static int call_stack_ptr = 0;
static int instr_ptr = 0;
static int invalid_var_warn_count = 0;
static int g_unref_calls = 0;
static int g_set_struct_page = -1;
static int EMPTY_STRING = 0;
static bool game_rance01, game_rance02, game_rance03, game_rance8, game_rance9;

static int string_ref(int *s) { (void)s; return 1; }
static int heap_alloc_string(int r) { (void)r; return 777; }
static void stack_push(int32_t v) { stack[stack_ptr++].i = v; }
static union vm_value stack_pop(void) { return stack[--stack_ptr]; }
static bool page_index_valid(int slot) { return slot >= 0 && slot < 8 && heap[slot].page != NULL; }
static void set_struct_page(int slot) { g_set_struct_page = slot; }
static void modifier_before_method(void) {}
static void unref_call_frame(struct call_frame *f) { (void)f; g_unref_calls++; }

static int ain_type_slot_width(const struct ain_type *t) {
    if (!t) return 1;
    if (t->data == AIN_IFACE || t->data == AIN_REF_INT) return 2;
    if (t->data == AIN_OPTION) return (t->array_type ? ain_type_slot_width(t->array_type) : 1) + 1;
    return 1;
}
static int ain_return_type_width(const struct ain_type *t) {
    return (!t || t->data == AIN_VOID) ? 0 : ain_type_slot_width(t);
}
static bool ain_type_is_null_handle(enum ain_data_type dt) {
    return dt == AIN_IFACE || dt == AIN_REF_INT;
}
static void function_call(int fno, int return_address) {
    // Simulate popping args & opening local frame on slot 1
    int nargs = ain->functions[fno].nr_args;
    int recv = stack[stack_ptr - 1].i;
    stack_ptr -= (1 + nargs);
    stack_push(recv);
    call_stack[call_stack_ptr++] = (struct call_frame){ fno, 1, return_address };
}

""" + method_call_src + r"""

int main(void) {
    struct ain_type opt_inner = { AIN_INT, NULL };
    struct ain_function fns[] = {
        { "VoidWithArg", { AIN_VOID, NULL }, 1 },
        { "IntWithArg", { AIN_INT, NULL }, 1 },
        { "StrWithArg", { AIN_STRING, NULL }, 1 },
        { "OptInt", { AIN_OPTION, &opt_inner }, 0 },
        { "IfaceRet", { AIN_IFACE, NULL }, 1 },
        { "RefIntRet", { AIN_REF_INT, NULL }, 0 },
    };
    struct ain program = { 6, fns };
    ain = &program;

    pages[0].type = GLOBAL_PAGE; heap[0] = (struct heap_slot){ VM_PAGE, &pages[0], false };
    pages[1].type = LOCAL_PAGE;  heap[1] = (struct heap_slot){ VM_PAGE, &pages[1], false };
    pages[2].type = STRUCT_PAGE; heap[2] = (struct heap_slot){ VM_PAGE, &pages[2], true }; // destructing!

    // 1. GLOBAL_PAGE (0) with arg + int return -> skipped, frame unreffed, pushes 0
    stack_ptr = 0; call_stack_ptr = 0; g_unref_calls = 0; instr_ptr = 0;
    stack_push(123); stack_push(0);
    method_call(1, 99);
    assert(call_stack_ptr == 0 && g_unref_calls == 1 && instr_ptr == 99);
    assert(stack_ptr == 1 && stack[0].i == 0);

    // 2. Out-of-range receiver with string return -> pushes empty string handle
    stack_ptr = 0; g_unref_calls = 0;
    stack_push(456); stack_push(999);
    method_call(2, 100);
    assert(call_stack_ptr == 0 && g_unref_calls == 1 && stack_ptr == 1 && stack[0].i == 777);

    // 3. Invalid receiver with AIN_OPTION<int> -> pushes 2 slots (-1, 1)
    stack_ptr = 0; g_unref_calls = 0;
    stack_push(0);
    method_call(3, 101);
    assert(call_stack_ptr == 0 && stack_ptr == 2 && stack[0].i == -1 && stack[1].i == 1);

    // 4. Invalid receiver with AIN_IFACE -> pushes 2 null-handle slots (-1, -1)
    stack_ptr = 0; g_unref_calls = 0;
    stack_push(789); stack_push(1); // LOCAL_PAGE is also rejected
    method_call(4, 102);
    assert(call_stack_ptr == 0 && stack_ptr == 2 && stack[0].i == -1 && stack[1].i == -1);

    // 5. Invalid receiver with AIN_REF_INT -> pushes 2 null-handle slots (-1, -1)
    stack_ptr = 0; g_unref_calls = 0;
    stack_push(0);
    method_call(5, 103);
    assert(call_stack_ptr == 0 && stack_ptr == 2 && stack[0].i == -1 && stack[1].i == -1);

    // 6. Valid STRUCT_PAGE with exiting=true (destructor helper call) MUST execute normally!
    stack_ptr = 0; call_stack_ptr = 0; g_unref_calls = 0; g_set_struct_page = -1;
    stack_push(42); stack_push(2);
    method_call(0, 104);
    assert(call_stack_ptr == 1 && g_unref_calls == 0 && g_set_struct_page == 2);
    assert(pages[1].local.struct_ptr == 2);
    return 0;
}
"""
        with tempfile.TemporaryDirectory(prefix="vm_method_guard_test_") as td:
            src_path = Path(td) / "harness.c"
            exe_path = Path(td) / "harness"
            src_path.write_text(harness, encoding="utf-8")
            subprocess.run([cc, "-std=c11", "-Wall", "-Wextra", "-Werror", str(src_path), "-o", str(exe_path)], check=True)
            subprocess.run([str(exe_path)], check=True)


if __name__ == "__main__":
    unittest.main()
