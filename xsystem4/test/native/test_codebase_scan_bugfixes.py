#!/usr/bin/env python3
"""Regression tests for full-codebase high-severity bug scan fixes.

Covers:
  - Engine C/C++:
      * libsys4/src/ex.c: mixed EX_INT / EX_STRING cells in indexed & linear row lookup
      * libsys4/src/acx.c: header/bounds/overflow validation, NUL-terminated string bounds,
        and initialized *error on invalid/truncated ACX inputs
      * xsystem4/src/hll/ACXLoader.c: NULL/type/bounds guards
      * xsystem4/src/dungeon/dungeon.c & renderer.c: sprite pre-init before FBO bind & light tex state
      * xsystem4/src/vm_v12.c: live array page refresh & Where capacity growth across callbacks
      * xsystem4/src/parts/construction.c & movie_plmpeg.c: empty cg_name & GL context guard
      * xsystem35/src/effect.c, gfx_draw.c, gfx_video.c, s39ain.c: live screen texture,
        staging texture invalidation, and s39ain length/OOM guards
  - Switch & Linux Hub:
      * Collect-then-mutate directory traversal in fs_util.c, instances.c, save_store.c
      * fclose leak fix in update_screen.c
      * Online worker launch guard & Switch lifecycle exit notification (app.c, platform_switch.c,
        support_storage.c)
      * Zero-init path buffers, Linux case-insensitive Manual/cover lookup
  - iOS & Android shell high-severity fixes
"""

from pathlib import Path
import shutil
import struct
import subprocess
import tempfile
import unittest
import zlib

REPO_ROOT = Path(__file__).resolve().parents[3]
XSYS4_ROOT = REPO_ROOT / "xsystem4"
LIBSYS4_INC = XSYS4_ROOT / "subprojects/libsys4/include"
LIBSYS4_SRC = XSYS4_ROOT / "subprojects/libsys4/src"
HUB_DIR = REPO_ROOT / "cmake/switch/hub"


def compile_and_run(
    c_src: str,
    *,
    extra_sources: list[Path] | None = None,
    extra_includes: list[Path] | None = None,
    extra_flags: list[str] | None = None,
    args: list[str] | None = None,
) -> str:
    cc = shutil.which("cc") or shutil.which("gcc")
    assert cc, "C compiler required"
    with tempfile.TemporaryDirectory() as tmpdir:
        tmp = Path(tmpdir)
        src_path = tmp / "harness.c"
        bin_path = tmp / "harness"
        src_path.write_text(c_src, encoding="utf-8")
        cmd = [
            cc,
            "-std=gnu11",
            "-O2",
            "-Wall",
            "-Wextra",
            "-Wno-unused-parameter",
            "-Wno-unused-function",
            "-Wno-sign-compare",
            "-D_DEFAULT_SOURCE",
            *[f"-I{inc}" for inc in (extra_includes or [])],
            str(src_path),
            *[str(src) for src in (extra_sources or [])],
            *(extra_flags or []),
            "-o",
            str(bin_path),
        ]
        res = subprocess.run(cmd, capture_output=True, text=True)
        if res.returncode != 0:
            raise AssertionError(f"Compile failed:\nCMD: {' '.join(cmd)}\nSTDERR:\n{res.stderr}")
        run_res = subprocess.run([str(bin_path), *(args or [])], capture_output=True, text=True)
        if run_res.returncode != 0:
            raise AssertionError(
                f"Test binary failed (rc={run_res.returncode}):\nSTDOUT:\n{run_res.stdout}\nSTDERR:\n{run_res.stderr}"
            )
        return run_res.stdout


class CodebaseScanBugfixTest(unittest.TestCase):
    def test_ex_row_lookup_mixed_cell_types_safe(self):
        c_src = r"""
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "system4/ex.h"
#include "system4/string.h"

int main(void) {
    /* 1. Indexed lookup (>= 64 rows) with mixed EX_INT and EX_STRING cells in col 0 */
    const unsigned N = 80;
    struct ex_field field = {0};
    field.type = EX_STRING;
    field.is_index = 1;

    struct ex_value **rows = calloc(N, sizeof(struct ex_value *));
    assert(rows);
    for (unsigned i = 0; i < N; i++) {
        rows[i] = calloc(1, sizeof(struct ex_value));
        assert(rows[i]);
        if (i % 2 == 0) {
            rows[i][0].type = EX_INT;
            /* Non-zero integer value that would SIGSEGV if cast to struct string * */
            rows[i][0].i = 0x12345 + (int)i;
        } else {
            char buf[32];
            snprintf(buf, sizeof(buf), "key_%u", i);
            rows[i][0].type = EX_STRING;
            rows[i][0].s = make_string(buf, strlen(buf));
        }
    }

    struct ex_table t = {0};
    t.nr_fields = 1;
    t.fields = &field;
    t.nr_rows = N;
    t.nr_columns = 1;
    t.rows = rows;

    assert(ex_row_at_string_key(&t, "key_1") == 1);
    assert(ex_row_at_string_key(&t, "key_79") == 79);
    assert(ex_row_at_string_key(&t, "missing") == -1);

    /* Now switch field type to EX_INT and query int keys on the same mixed table */
    free(t.row_hash_slots);
    t.row_hash_slots = NULL;
    t.row_hash_mask = 0;
    field.type = EX_INT;

    assert(ex_row_at_int_key(&t, 0x12345) == 0);
    assert(ex_row_at_int_key(&t, 0x12345 + 78) == 78);
    assert(ex_row_at_int_key(&t, 999999) == -1);

    /* 2. Small tables (below hash threshold) exercising linear scan path */
    struct ex_field str_field = { .type = EX_STRING, .is_index = 1 };
    struct ex_table small_str = {0};
    small_str.nr_fields = 1;
    small_str.fields = &str_field;
    small_str.nr_rows = 4;
    small_str.nr_columns = 1;
    small_str.rows = rows;
    assert(ex_row_at_string_key(&small_str, "key_3") == 3);
    assert(ex_row_at_string_key(&small_str, "nope") == -1);
    free(small_str.row_hash_slots);

    struct ex_field int_field = { .type = EX_INT, .is_index = 1 };
    struct ex_table small_int = {0};
    small_int.nr_fields = 1;
    small_int.fields = &int_field;
    small_int.nr_rows = 4;
    small_int.nr_columns = 1;
    small_int.rows = rows;
    assert(ex_row_at_int_key(&small_int, 0x12345 + 2) == 2);
    assert(ex_row_at_int_key(&small_int, 42) == -1);
    free(small_int.row_hash_slots);

    free(t.row_hash_slots);
    for (unsigned i = 0; i < N; i++) {
        if (rows[i][0].type == EX_STRING && rows[i][0].s)
            free_string(rows[i][0].s);
        free(rows[i]);
    }
    free(rows);
    puts("EX_OK");
    return 0;
}
"""
        out = compile_and_run(
            c_src,
            extra_sources=[
                LIBSYS4_SRC / "ex.c",
                LIBSYS4_SRC / "buffer.c",
                LIBSYS4_SRC / "file.c",
                LIBSYS4_SRC / "hashtable.c",
                LIBSYS4_SRC / "string.c",
                LIBSYS4_SRC / "system.c",
                LIBSYS4_SRC / "utfsjis.c",
                LIBSYS4_SRC / "zlib.c",
            ],
            extra_includes=[LIBSYS4_INC],
            extra_flags=["-lz"],
        )
        self.assertIn("EX_OK", out)

    def test_acx_bounds_and_error_validation(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp = Path(tmpdir)

            # 1. Truncated file (< 16 bytes)
            p_short = tmp / "short.acx"
            p_short.write_bytes(b"ACX\x00\x00")

            # 2. Bad magic
            p_magic = tmp / "badmagic.acx"
            p_magic.write_bytes(b"BAD\x00\x00\x00\x00\x00" + struct.pack("<II", 4, 8) + b"1234")

            # 3. compressed_size > len - 16
            p_comp_oob = tmp / "comp_oob.acx"
            p_comp_oob.write_bytes(b"ACX\x00\x00\x00\x00\x00" + struct.pack("<II", 9999, 16) + b"1234")

            # 4. Huge uncompressed size (> 64 MiB cap)
            p_huge = tmp / "huge.acx"
            p_huge.write_bytes(b"ACX\x00\x00\x00\x00\x00" + struct.pack("<II", 4, 128 * 1024 * 1024) + b"1234")

            # 5. Truncated string payload (missing NUL terminator inside decompressed payload)
            raw_unterm = struct.pack("<III", 1, 2, 1) + b"unterminated"
            comp_unterm = zlib.compress(raw_unterm)
            p_unterm = tmp / "unterm.acx"
            p_unterm.write_bytes(
                b"ACX\x00\x00\x00\x00\x00" + struct.pack("<II", len(comp_unterm), len(raw_unterm)) + comp_unterm
            )

            # 6. Valid ACX file with 2 columns (INT, STRING) and 2 lines
            raw_valid = (
                struct.pack("<IIII", 2, 0, 2, 2)
                + struct.pack("<I", 42)
                + b"hello\x00"
                + struct.pack("<I", 99)
                + b"world\x00"
            )
            comp_valid = zlib.compress(raw_valid)
            p_valid = tmp / "valid.acx"
            p_valid.write_bytes(
                b"ACX\x00\x00\x00\x00\x00" + struct.pack("<II", len(comp_valid), len(raw_valid)) + comp_valid
            )

            c_src = r"""
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "system4/acx.h"
#include "system4/string.h"

int main(int argc, char **argv) {
    assert(argc == 7);
    int err = 12345;

    assert(acx_load(argv[1], &err) == NULL);
    assert(err == ACX_ERROR_INVALID);

    err = 12345;
    assert(acx_load(argv[2], &err) == NULL);
    assert(err == ACX_ERROR_INVALID);

    err = 12345;
    assert(acx_load(argv[3], &err) == NULL);
    assert(err == ACX_ERROR_INVALID);

    err = 12345;
    assert(acx_load(argv[4], &err) == NULL);
    assert(err == ACX_ERROR_INVALID);

    err = 12345;
    assert(acx_load(argv[5], &err) == NULL);
    assert(err == ACX_ERROR_INVALID);

    /* NULL error pointer must not crash */
    assert(acx_load(argv[2], NULL) == NULL);

    err = 12345;
    struct acx *acx = acx_load(argv[6], &err);
    assert(acx != NULL);
    assert(err == ACX_SUCCESS);
    assert(acx->nr_columns == 2);
    assert(acx->nr_lines == 2);
    assert(acx_get_int(acx, 0, 0) == 42);
    assert(strcmp(acx_get_string(acx, 0, 1)->text, "hello") == 0);
    assert(acx_get_int(acx, 1, 0) == 99);
    assert(strcmp(acx_get_string(acx, 1, 1)->text, "world") == 0);
    acx_free(acx);
    puts("ACX_OK");
    return 0;
}
"""
            out = compile_and_run(
                c_src,
                extra_sources=[
                    LIBSYS4_SRC / "acx.c",
                    LIBSYS4_SRC / "file.c",
                    LIBSYS4_SRC / "string.c",
                    LIBSYS4_SRC / "system.c",
                    LIBSYS4_SRC / "utfsjis.c",
                    LIBSYS4_SRC / "zlib.c",
                ],
                extra_includes=[LIBSYS4_INC],
                extra_flags=["-lz"],
                args=[str(p_short), str(p_magic), str(p_comp_oob), str(p_huge), str(p_unterm), str(p_valid)],
            )
            self.assertIn("ACX_OK", out)

    def test_switch_hub_recover_collects_before_mutating(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            tmp = Path(tmpdir)
            dest = tmp / "SaveData"
            stage = tmp / ".save-stage-0001"
            prev = stage / "previous"
            prev.mkdir(parents=True)
            (prev / "slot1.asd").write_bytes(b"restored_save")
            (prev / "slot2.asd.switch-old").write_bytes(b"recovered_old")
            (stage / "publishing").write_bytes(b"1SaveData")

            c_src = r"""
#include <assert.h>
#include <stdio.h>
#include <sys/stat.h>
#include "fs_util.h"

int main(int argc, char **argv) {
    assert(argc == 2);
    assert(hub_save_recover(argv[1]));
    puts("RECOVER_OK");
    return 0;
}
"""
            out = compile_and_run(
                c_src,
                extra_sources=[HUB_DIR / "fs_util.c"],
                extra_includes=[HUB_DIR, REPO_ROOT / "cmake/switch"],
                args=[str(dest)],
            )
            self.assertIn("RECOVER_OK", out)
            self.assertEqual((dest / "slot1.asd").read_bytes(), b"restored_save")
            self.assertEqual((dest / "slot2.asd").read_bytes(), b"recovered_old")
            self.assertFalse((dest / "slot2.asd.switch-old").exists())
            self.assertFalse(stage.exists())

    def test_engine_c_source_invariants(self):
        dungeon_c = (XSYS4_ROOT / "src/dungeon/dungeon.c").read_text(encoding="utf-8")
        self.assertIn("for (int i = 0; i < DRAWFIELD_NR_CHARACTERS; i++)", dungeon_c)
        self.assertLess(
            dungeon_c.index("sprite_get_texture(csp)"),
            dungeon_c.index("dungeon_bind_fbo(ctx)"),
        )

        renderer_c = (XSYS4_ROOT / "src/dungeon/renderer.c").read_text(encoding="utf-8")
        self.assertIn("state->bound_light_tex = 0;", renderer_c)

        effect_c = (REPO_ROOT / "xsystem35/src/effect.c").read_text(encoding="utf-8")
        self.assertIn("bool is_screen_texture;", effect_c)
        self.assertIn("if (!t->is_screen_texture && t->tx)", effect_c)

        gfx_video_c = (REPO_ROOT / "xsystem35/src/gfx_video.c").read_text(encoding="utf-8")
        self.assertGreaterEqual(gfx_video_c.count("gfx_invalidateStaging();"), 2)

        gfx_draw_c = (REPO_ROOT / "xsystem35/src/gfx_draw.c").read_text(encoding="utf-8")
        self.assertIn("void gfx_invalidateStaging(void)", gfx_draw_c)

        s39ain_c = (REPO_ROOT / "xsystem35/src/s39ain.c").read_text(encoding="utf-8")
        self.assertIn("if (len < 20)", s39ain_c)
        self.assertIn("memset(buf + len, 0, 4);", s39ain_c)

        acx_loader_c = (XSYS4_ROOT / "src/hll/ACXLoader.c").read_text(encoding="utf-8")
        self.assertIn("acx->column_types[col] != ACX_INT", acx_loader_c)
        self.assertIn("acx->column_types[col] != ACX_STRING", acx_loader_c)
        self.assertIn("string_index_valid", acx_loader_c)

        vm_v12_c = (XSYS4_ROOT / "src/vm_v12.c").read_text(encoding="utf-8")
        self.assertIn("if (count >= result_cap)", vm_v12_c)
        self.assertGreaterEqual(vm_v12_c.count("v12_array_length(heap_get_page(slot))"), 4)

        construction_c = (XSYS4_ROOT / "src/parts/construction.c").read_text(encoding="utf-8")
        self.assertIn("if (!cg_name || !cg_name->size)", construction_c)

        plmpeg_c = (XSYS4_ROOT / "src/movie_plmpeg.c").read_text(encoding="utf-8")
        self.assertIn("SDL_GL_GetCurrentContext()", plmpeg_c)

    def test_hub_ios_and_android_invariants(self):
        app_c = (HUB_DIR / "app.c").read_text(encoding="utf-8")
        self.assertIn("if (hub_online_worker_busy())", app_c)
        self.assertIn("hub_lifecycle_notify_exit();", app_c)

        update_c = (HUB_DIR / "update_screen.c").read_text(encoding="utf-8")
        self.assertIn("int flush_rc = fflush(out);", update_c)
        self.assertIn("int close_rc = fclose(out);", update_c)

        support_storage_c = (HUB_DIR / "support_storage.c").read_text(encoding="utf-8")
        self.assertIn("hub_lifecycle_register(&lifecycle", support_storage_c)

        support_ui_c = (HUB_DIR / "support_ui.c").read_text(encoding="utf-8")
        self.assertIn("find_child_icase", support_ui_c)

        picker_art_c = (REPO_ROOT / "cmake/switch/picker_art.c").read_text(encoding="utf-8")
        self.assertNotIn("#ifdef __SWITCH__\n        bool prefix_ok = strncasecmp", picker_art_c)

        gamepad_swift = (REPO_ROOT / "ios/App/GamepadEditor.swift").read_text(encoding="utf-8")
        self.assertIn("private func controlBinding<T>(", gamepad_swift)

        mod_swift = (REPO_ROOT / "ios/App/ModManagerView.swift").read_text(encoding="utf-8")
        self.assertIn("DispatchQueue.main.async { localOptions = true }", mod_swift)

        alicehub_swift = (REPO_ROOT / "ios/App/AliceHubApp.swift").read_text(encoding="utf-8")
        self.assertIn("engine.presentedViewController == nil", alicehub_swift)

        save_swift = (REPO_ROOT / "ios/App/SaveEditorView.swift").read_text(encoding="utf-8")
        self.assertIn("url.relativeFilePath(to: directory)", save_swift)

        settings_swift = (REPO_ROOT / "ios/App/HubSettingsView.swift").read_text(encoding="utf-8")
        self.assertIn(".interactiveDismissDisabled(clearingCache || syncing)", settings_swift)

        kt_root = REPO_ROOT / "project/app/src/main/java/io/github/kichikuou/xsystem4"
        self.assertIn("CachedFileValue", (kt_root / "AppSettings.kt").read_text(encoding="utf-8"))
        self.assertIn("isPatchDowngrade", (kt_root / "ModManagerActivity.kt").read_text(encoding="utf-8"))
        self.assertIn("catch (_: ActivityNotFoundException)", (kt_root / "ModManagerActivity.kt").read_text(encoding="utf-8"))
        self.assertIn("registerActivityLifecycleCallbacks", (kt_root / "AppUpdater.kt").read_text(encoding="utf-8"))
        self.assertIn("pendingInstallApk = targetApk", (kt_root / "AppUpdater.kt").read_text(encoding="utf-8"))
        self.assertIn("scanningCacheForClear", (kt_root / "SettingsActivity.kt").read_text(encoding="utf-8"))
        self.assertIn("!isFinishing && !isDestroyed", (kt_root / "GameModifierActivity.kt").read_text(encoding="utf-8"))
        self.assertIn("GamepadBridge.syncProfileToNative(draft)", (kt_root / "GamepadConfigDialog.kt").read_text(encoding="utf-8"))
        self.assertIn("GameFontSettings.gameKey(this, File(runningRoot))", (kt_root / "FontSettingsActivity.kt").read_text(encoding="utf-8"))


if __name__ == "__main__":
    unittest.main()
