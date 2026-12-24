#!/usr/bin/env python3
"""Regression tests for multi-platform bugs found during recent-PR audits (#430/#432/#434/#440).

Run: python3 -B xsystem4/test/native/test_multiplatform_audit_regressions.py
"""

import json
import os
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

REPO_ROOT = Path(__file__).resolve().parents[3]
XS4_ROOT = REPO_ROOT / "xsystem4"
LIBSYS4_INC = XS4_ROOT / "subprojects/libsys4/include"
LIBSYS4_SRC = XS4_ROOT / "subprojects/libsys4/src"
HUB_DIR = REPO_ROOT / "cmake/switch/hub"
CC = os.environ.get("CC", "cc")


def pkg_flags(*pkgs):
    try:
        out = subprocess.check_output(["pkg-config", "--cflags", "--libs", *pkgs], text=True)
        return out.split()
    except (FileNotFoundError, subprocess.CalledProcessError):
        return None


def extract_c_function(path: Path, signature_prefix: str) -> str:
    src = path.read_text(encoding="utf-8")
    idx = src.find(signature_prefix)
    if idx < 0:
        raise AssertionError(f"Could not find {signature_prefix!r} in {path}")
    brace_open = src.index("{", idx)
    depth = 0
    pos = brace_open
    in_str = None
    while pos < len(src):
        ch = src[pos]
        if in_str:
            if ch == "\\" and pos + 1 < len(src):
                pos += 2
                continue
            if ch == in_str:
                in_str = None
        else:
            if ch in ('"', "'"):
                in_str = ch
            elif ch == "{":
                depth += 1
            elif ch == "}":
                depth -= 1
                if depth == 0:
                    return src[idx : pos + 1]
        pos += 1
    raise AssertionError(f"Unclosed brace for {signature_prefix!r} in {path}")


class MultiplatformAuditRegressionsTest(unittest.TestCase):
    def test_evenicle_native_activity_restore_clamps_backlog_width(self):
        fn = extract_c_function(
            XS4_ROOT / "src/parts/activity.c",
            "void parts_activities_restore_native(",
        )
        self.assertIn("limit_evenicle_backlog_width(a);", fn)

    def test_movie_ffmpeg_and_mixer_stream_play_audio_clock_guards(self):
        play_fn = extract_c_function(XS4_ROOT / "src/audio_mixer.c", "int mixer_stream_play(")
        self.assertIn("audio_clock_available()", play_fn)

        ff_play = extract_c_function(XS4_ROOT / "src/movie_ffmpeg.c", "void ff_movie_play(")
        self.assertIn("mixer_has_audio_clock()", ff_play)
        self.assertIn("mixer_try_recover_audio_device()", ff_play)

        ff_end = extract_c_function(XS4_ROOT / "src/movie_ffmpeg.c", "bool ff_movie_is_end(")
        self.assertIn("mixer_has_audio_clock()", ff_end)
        self.assertIn("mixer_stream_stop_stream(&mc->sts_stream);", ff_end)
        self.assertIn("mc->audio.finished = true;", ff_end)

    def test_web_wasm_sys35_live_state_export_matches_c_symbol(self):
        runtime_js = (REPO_ROOT / "web/js/runtime.js").read_text(encoding="utf-8")
        self.assertNotIn("_xsystem35_modifier_live_state_json", runtime_js)
        self.assertIn("_xsystem35_modifier_live_state", runtime_js)

        c_src = (REPO_ROOT / "xsystem35/src/escalayer_modifier.c").read_text(encoding="utf-8")
        self.assertRegex(c_src, r"S35_MOD_EXPORT\s+char\s+\*xsystem35_modifier_live_state\s*\(\s*void\s*\)")

    def test_handheld_runtime_menus_gate_ai_inject_on_mode(self):
        s4_fn = extract_c_function(HUB_DIR / "runtime_menu_system4.c", "static void ai_apply_and_persist(")
        self.assertIn("s_ai_enabled && s_ai_inject_mode", s4_fn)
        self.assertIn("inject_enabled ? \"true\" : \"false\", s_ai_enabled ? \"true\" : \"false\"", s4_fn)

        s35_fn = extract_c_function(HUB_DIR / "runtime_menu_system35.c", "static void ai35_apply_and_persist(")
        self.assertIn("s_ai35_enabled && s_ai35_inject_mode", s35_fn)
        self.assertIn("inject_enabled ? \"sys35_ai_enabled=1\" : \"sys35_ai_enabled=0\"", s35_fn)
        self.assertIn("s_ai35_enabled ? \"sys35_text_capture=1\" : \"sys35_text_capture=0\"", s35_fn)

        s3_fn = extract_c_function(HUB_DIR / "runtime_menu_system3.cpp", "void ai3_apply_and_persist(")
        self.assertIn("g_ai3_enabled && g_ai3_inject_mode", s3_fn)
        self.assertIn("inject_enabled ? \"sys3_ai_enabled=1\" : \"sys3_ai_enabled=0\"", s3_fn)
        self.assertIn("g_ai3_enabled ? \"sys3_text_capture=1\" : \"sys3_text_capture=0\"", s3_fn)

    def test_hub_ai_config_save_overwrites_when_rename_refuses_existing_dest(self):
        """Real cmake/switch/hub/ai_translate.c: simulate fsdev/ux0 rename EEXIST and verify backup-swap."""
        harness = r"""
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static int fsdev_rename(const char *oldpath, const char *newpath) {
    struct stat st;
    if (stat(newpath, &st) == 0) {
        errno = EEXIST;
        return -1;
    }
    return rename(oldpath, newpath);
}

#define rename fsdev_rename
#include "ai_translate.c"
#undef rename

int main(int argc, char **argv) {
    assert(argc == 2);
    const char *root = argv[1];
    HubAiTranslateConfig cfg;
    hub_ai_config_defaults(&cfg);
    cfg.enabled = true;
    cfg.mode = HUB_AI_MODE_SUBTITLES;
    snprintf(cfg.api_key, sizeof(cfg.api_key), "sk-first");
    assert(hub_ai_config_save(root, &cfg));

    // Overwriting an existing config under Switch fsdev / Vita ux0: semantics must succeed!
    cfg.mode = HUB_AI_MODE_INJECT;
    snprintf(cfg.api_key, sizeof(cfg.api_key), "sk-second");
    assert(hub_ai_config_save(root, &cfg));

    HubAiTranslateConfig loaded;
    assert(hub_ai_config_load(root, &loaded));
    assert(loaded.enabled == true);
    assert(loaded.mode == HUB_AI_MODE_INJECT);
    assert(strcmp(loaded.api_key, "sk-second") == 0);
    puts("HUB_AI_CONFIG_OVERWRITE_OK");
    return 0;
}
"""
        cjson_c = XS4_ROOT / "src/cJSON.c"
        with tempfile.TemporaryDirectory() as td:
            tdp = Path(td)
            src = tdp / "ai_save_test.c"
            exe = tdp / "ai_save_test"
            src.write_text(harness, encoding="utf-8")
            subprocess.run([
                CC, "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Wno-unused-parameter",
                "-Wno-unused-function",
                f"-I{HUB_DIR}", f"-I{XS4_ROOT / 'include'}", f"-I{XS4_ROOT / 'src'}",
                str(src), str(cjson_c), "-lm", "-o", str(exe),
            ], check=True)
            out = subprocess.check_output([str(exe), str(tdp)], text=True, timeout=15)
            self.assertEqual(out.strip().splitlines()[-1], "HUB_AI_CONFIG_OVERWRITE_OK")

    def test_import_archive_preserves_sparse_offsets_and_trailing_zeros(self):
        """Real cmake/switch/hub/import_archive.c: verify sparse archive holes materialize as zero bytes."""
        la_flags = pkg_flags("libarchive")
        if la_flags is None:
            self.skipTest("libarchive dev libraries not installed")

        harness = r"""
#include <archive.h>
#include <archive_entry.h>
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "import_archive.c"

bool hub_install_relative_path(const char *path) { (void)path; return true; }
bool import_path(char out[HUB_PATH_SIZE], const char *a, const char *b) {
    int n = snprintf(out, HUB_PATH_SIZE, "%s/%s", a, b);
    return n > 0 && (size_t)n < HUB_PATH_SIZE;
}
bool import_mkdir(const char *path) { return mkdir(path, 0755) == 0 || errno == EEXIST; }
bool import_skip(const char *name, bool is_dir) { (void)name; (void)is_dir; return false; }
bool import_leaf(const char *name) { return name && name[0] != '\0'; }
bool import_file_size(const char *path, uint64_t *out) {
    struct stat st;
    if (stat(path, &st) != 0) return false;
    *out = (uint64_t)st.st_size;
    return true;
}
bool import_decode_archive_name(const char *raw, size_t len, bool utf8_flag, char out[HUB_PATH_SIZE]) {
    (void)utf8_flag;
    if (!raw || len >= HUB_PATH_SIZE) return false;
    memcpy(out, raw, len);
    out[len] = '\0';
    return true;
}
static int g_update_calls = 0;
static int g_cancel_after = 0;
bool import_update(const ImportCallbacks *cb, const char *rel, uint64_t done, uint64_t total) {
    (void)cb; (void)rel; (void)done; (void)total;
    g_update_calls++;
    if (g_cancel_after > 0 && g_update_calls >= g_cancel_after)
        return false;
    return true;
}

static void write_sparse_tar(const char *tar_path, la_int64_t hole_end, la_int64_t total_sz) {
    struct archive *a = archive_write_new();
    assert(a);
    assert(archive_write_set_format_pax(a) == ARCHIVE_OK);
    assert(archive_write_open_filename(a, tar_path) == ARCHIVE_OK);

    struct archive_entry *e = archive_entry_new();
    assert(e);
    archive_entry_set_pathname(e, "sparse.bin");
    archive_entry_set_filetype(e, AE_IFREG);
    archive_entry_set_perm(e, 0644);
    archive_entry_set_size(e, total_sz);
    archive_entry_sparse_add_entry(e, 0, 4);
    archive_entry_sparse_add_entry(e, hole_end, 4);
    assert(archive_write_header(a, e) == ARCHIVE_OK);
    unsigned char *logical = calloc(1, (size_t)total_sz);
    assert(logical);
    memcpy(logical + 0, "HEAD", 4);
    memcpy(logical + hole_end, "TAIL", 4);
    assert(archive_write_data(a, logical, (size_t)total_sz) == (la_ssize_t)total_sz);
    free(logical);
    archive_entry_free(e);

    assert(archive_write_close(a) == ARCHIVE_OK);
    archive_write_free(a);
}

int main(int argc, char **argv) {
    assert(argc == 3);
    const char *tar_path = argv[1];
    const char *dest_dir = argv[2];
    write_sparse_tar(tar_path, 8192, 12288);

    assert(import_archive(tar_path, dest_dir, NULL));

    char out_path[1024];
    snprintf(out_path, sizeof(out_path), "%s/sparse.bin", dest_dir);
    FILE *fp = fopen(out_path, "rb");
    assert(fp);
    unsigned char buf[12288];
    size_t got = fread(buf, 1, sizeof(buf), fp);
    assert(got == 12288);
    assert(fgetc(fp) == EOF);
    fclose(fp);

    assert(memcmp(buf + 0, "HEAD", 4) == 0);
    for (int i = 4; i < 8192; i++) assert(buf[i] == 0);
    assert(memcmp(buf + 8192, "TAIL", 4) == 0);
    for (int i = 8196; i < 12288; i++) assert(buf[i] == 0);

    // Large sparse hole (> 256 KiB) must invoke import_update() periodically and abort on cancel.
    write_sparse_tar(tar_path, 512 * 1024, 512 * 1024 + 4096);
    g_update_calls = 0;
    g_cancel_after = 3;
    assert(!import_archive(tar_path, dest_dir, NULL));
    assert(g_update_calls == 3);

    puts("IMPORT_ARCHIVE_SPARSE_OK");
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as td:
            tdp = Path(td)
            src = tdp / "sparse_test.c"
            exe = tdp / "sparse_test"
            tar_path = tdp / "sample.tar"
            dest_dir = tdp / "out"
            dest_dir.mkdir()
            src.write_text(harness, encoding="utf-8")
            subprocess.run([
                CC, "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Wno-unused-parameter",
                "-Wno-unused-function",
                f"-I{HUB_DIR}",
                str(src), *la_flags, "-o", str(exe),
            ], check=True)
            out = subprocess.check_output([str(exe), str(tar_path), str(dest_dir)], text=True, timeout=15)
            self.assertEqual(out.strip().splitlines()[-1], "IMPORT_ARCHIVE_SPARSE_OK")

    def test_macos_translation_server_locks_result_and_checks_wait_timeout(self):
        swift = (REPO_ROOT / "macos/App/MacTranslationServer.swift").read_text(encoding="utf-8")
        self.assertNotIn("_ = sem.wait(timeout:", swift)
        self.assertIn("sem.wait(timeout: .now() + 20) == .success", swift)
        self.assertIn("NSLock()", swift)

    def test_android_manual_migration_persists_pending_result_and_guards_dialog_show(self):
        kt = (
            REPO_ROOT / "project/app/src/main/java/io/github/kichikuou/xsystem4/SharedStorageMigration.kt"
        ).read_text(encoding="utf-8")
        self.assertIn("pendingManualResult", kt)
        self.assertIn("showManualResultDialog", kt)
        self.assertRegex(kt, r"fun showPendingFailureNotice[\s\S]*pendingManualResult\?\.let")
        self.assertRegex(kt, r"private fun showManualResultDialog[\s\S]*try\s*\{[\s\S]*AlertDialog\.Builder\(host\)[\s\S]*catch\s*\(e:\s*Throwable\)")

    def test_modifier_field_keys_and_scope_tracking_across_all_platforms(self):
        # Extract ground-truth accepted keys directly from xsystem4/src/modifier.c
        mod_c = (XS4_ROOT / "src/modifier.c").read_text(encoding="utf-8")
        dd_player_fn = extract_c_function(XS4_ROOT / "src/modifier.c", "static void vm_dd_apply_player_edit(")
        dd_worker_fn = extract_c_function(XS4_ROOT / "src/modifier.c", "static void vm_dd_apply_worker_edit(")
        ev_char_fn = extract_c_function(XS4_ROOT / "src/modifier.c", "static void vm_ev_apply_char_edit(")

        dd_player_keys = set(re.findall(r'cJSON_GetObjectItem\s*\(\s*pe\s*,\s*"([^"]+)"\s*\)', dd_player_fn))
        dd_worker_keys = set(re.findall(r'cJSON_GetObjectItem\s*\(\s*we\s*,\s*"([^"]+)"\s*\)', dd_worker_fn))
        ev_char_keys = set(re.findall(r'cJSON_GetObjectItem\s*\(\s*ce\s*,\s*"([^"]+)"\s*\)', ev_char_fn))
        self.assertIn("level", dd_player_keys)
        self.assertIn("technic", dd_worker_keys)
        self.assertIn("pill", dd_worker_keys)
        self.assertNotIn("mdef", ev_char_keys)

        # 1. Linux KDE modifier-catalog.json
        linux_cat = json.loads((REPO_ROOT / "linux-desktop/data/modifier-catalog.json").read_text(encoding="utf-8"))
        dd_linux = next(g for g in linux_cat["games"] if g["id"] == "dohnadohna")
        for grp in dd_linux["charGroups"]:
            keys = {f["key"] for f in grp["fields"]}
            expected = dd_player_keys if grp["editKey"] == "ddPlayerEdit" else dd_worker_keys
            self.assertTrue(keys.issubset(expected), f"linux {grp['editKey']} invalid keys: {keys - expected}")
        ev_linux = next(g for g in linux_cat["games"] if g["id"] == "evenicle")
        for grp in ev_linux["charGroups"]:
            keys = {f["key"] for f in grp["fields"]}
            self.assertTrue(keys.issubset(ev_char_keys), f"linux evCharEdit invalid keys: {keys - ev_char_keys}")

        # 2. iOS / macOS ModifierGamePanels.swift
        ios_panels = (REPO_ROOT / "ios/App/ModifierGamePanels.swift").read_text(encoding="utf-8")
        m_ddp = re.search(r"static let dohnaPlayers = ModifierCharacters\((.*?)\n    \)", ios_panels, re.S)
        m_ddw = re.search(r"static let dohnaWorkers = ModifierCharacters\((.*?)\n    \)", ios_panels, re.S)
        m_evc = re.search(r"static let evenicleCharacters = ModifierCharacters\((.*?)\n    \)", ios_panels, re.S)
        self.assertIsNotNone(m_ddp)
        self.assertIsNotNone(m_ddw)
        self.assertIsNotNone(m_evc)
        for label, block, expected in (
            ("dohnaPlayers", m_ddp.group(1), dd_player_keys),
            ("dohnaWorkers", m_ddw.group(1), dd_worker_keys),
            ("evenicleCharacters", m_evc.group(1), ev_char_keys),
        ):
            field_keys = set(re.findall(r'\.init\("([^"]+)"', block))
            boost_m = re.search(r"boost:\s*\[([^\]]+)\]", block)
            boost_keys = set(re.findall(r'"([^"]+)"\s*:', boost_m.group(1))) if boost_m else set()
            self.assertTrue(field_keys.issubset(expected), f"iOS {label} invalid fields: {field_keys - expected}")
            self.assertTrue(boost_keys.issubset(expected), f"iOS {label} invalid boost: {boost_keys - expected}")

        # 3. OHOS ModifierCatalog.ets & ModifierPanel.ets
        ohos_cat = (REPO_ROOT / "ohos/entry/src/main/ets/overlay/ModifierCatalog.ets").read_text(encoding="utf-8")
        self.assertIn("'ddWorkers', 'ddWorkerEdit', 'index', 'index'", ohos_cat)
        self.assertIn("scopeProp: string", ohos_cat)
        ohos_panel = (REPO_ROOT / "ohos/entry/src/main/ets/overlay/ModifierPanel.ets").read_text(encoding="utf-8")
        self.assertIn("selectedCharScope", ohos_panel)
        self.assertIn("inner[grp.scopeProp] = this.selectedCharScope", ohos_panel)
        self.assertIn("parsed[grp.scopeProp] = this.selectedCharScope", ohos_panel)

        # 4. Windows & Linux KDE scoped character selection
        win_cs = (REPO_ROOT / "windows/AliceHub.WinUI/RuntimeControlWindow.xaml.cs").read_text(encoding="utf-8")
        self.assertIn("_selectedCharScope", win_cs)
        self.assertIn("_liveCharacters[i].Scope == _selectedCharScope", win_cs)
        qml = (REPO_ROOT / "linux-desktop/qml/pages/RuntimePage.qml").read_text(encoding="utf-8")
        self.assertIn("property int selectedCharScope: -1", qml)
        self.assertIn("cScope === page.selectedCharScope", qml)


if __name__ == "__main__":
    unittest.main()
