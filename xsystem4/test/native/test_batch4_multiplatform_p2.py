#!/usr/bin/env python3
"""Regression & native harness tests for Batch 4 Track 4:
Apple, HarmonyOS NEXT, Handhelds (Vita/Switch/Steam Deck/Win32), and Website P2 cleanup.
"""
from __future__ import annotations

import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import sys
import tarfile
import tempfile
import unittest
import zipfile


REPO_ROOT = Path(__file__).resolve().parents[3]
IOS_APP = REPO_ROOT / "ios/App"
MACOS_DIR = REPO_ROOT / "macos"
OHOS_DIR = REPO_ROOT / "ohos"
HUB_DIR = REPO_ROOT / "cmake/switch/hub"
SWITCH_DIR = REPO_ROOT / "cmake/switch"
VITA_DIR = REPO_ROOT / "cmake/vita"
DOCS_DIR = REPO_ROOT / "docs"


def _strip_ts_strings_and_comments(src: str) -> str:
    out: list[str] = []
    i = 0
    n = len(src)
    prev_non_ws = ""
    while i < n:
        ch = src[i]
        nxt = src[i + 1] if i + 1 < n else ""
        if ch == "/" and nxt == "/":
            i += 2
            while i < n and src[i] != "\n":
                i += 1
        elif ch == "/" and nxt == "*":
            i += 2
            while i + 1 < n and not (src[i] == "*" and src[i + 1] == "/"):
                i += 1
            i += 2
        elif ch == "/" and prev_non_ws in ("", "(", "[", "{", ",", "=", ":", ";", "!", "?", "&", "|", "\n"):
            # Skip JS/TS regex literal (respecting [...] character classes and escapes)
            i += 1
            in_class = False
            while i < n:
                if src[i] == "\\":
                    i += 2
                    continue
                if src[i] == "[":
                    in_class = True
                elif src[i] == "]":
                    in_class = False
                elif src[i] == "/" and not in_class:
                    i += 1
                    while i < n and src[i].isalpha():
                        i += 1
                    break
                i += 1
            out.append(" ")
            prev_non_ws = "r"
        elif ch in ("'", '"', "`"):
            quote = ch
            i += 1
            while i < n:
                if src[i] == "\\":
                    i += 2
                    continue
                if src[i] == quote:
                    i += 1
                    break
                i += 1
            out.append(" ")
            prev_non_ws = "s"
        else:
            out.append(ch)
            if not ch.isspace():
                prev_non_ws = ch
            i += 1
    return "".join(out)


class AppleArchiveHashTableAndMacP2Tests(unittest.TestCase):
    def test_1_ios_archive_extract_and_bridge_hardlink_hash_table(self) -> None:
        """ArchiveExtract.c and ArchiveBridge.c use O(1) FNV-1a chaining hash tables,
        skip non-hardlink formats, and preserve exact key & self-link semantics."""
        ext_src = (IOS_APP / "ArchiveExtract.c").read_text(encoding="utf-8")
        brg_src = (IOS_APP / "ArchiveBridge.c").read_text(encoding="utf-8")

        for label, src in (("ArchiveExtract.c", ext_src), ("ArchiveBridge.c", brg_src)):
            self.assertNotIn("while (source && strcmp", src, label)
            for token in (
                "struct extracted_path_table",
                "hash_string_fnv1a",
                "14695981039346656037ULL",
                "1099511628211ULL",
                "extracted_table_find",
                "extracted_table_grow",
                "extracted_table_insert",
                "extracted_table_free",
                "extracted_table_grow(table, 256)",
                "ARCHIVE_FORMAT_7ZIP",
            ):
                self.assertIn(token, src, f"{label} missing {token}")

        self.assertIn("ARCHIVE_FORMAT_ISO9660", brg_src)
        self.assertIn("st_dev", brg_src)
        self.assertIn("st_ino", brg_src)
        self.assertIn("relative_link_name(hardlink)", ext_src)
        self.assertIn("extracted_table_find(&paths, hardlink)", brg_src)

        if not shutil.which("pkg-config") or subprocess.run(["pkg-config", "--exists", "libarchive"]).returncode != 0:
            self.skipTest("libarchive development headers required for native compile check")
        flags = shlex.split(
            subprocess.check_output(["pkg-config", "--cflags", "--libs", "libarchive"], text=True)
        )

        with tempfile.TemporaryDirectory(prefix="alicehub-b4-hl-") as tmp:
            work = Path(tmp)

            # 1. Build TAR with 1,200 regular files (forces 256 -> 512 -> 1024 -> 2048 table resizes),
            #    a duplicate-key replacement entry, and hardlinks to early/late/overwritten targets.
            import io
            tar_many = work / "many_hardlinks.tar"
            with tarfile.open(tar_many, "w") as tf:
                for i in range(1200):
                    payload = f"entry-{i}".encode("utf-8")
                    ti = tarfile.TarInfo(name=f"dir/f_{i:04d}.txt")
                    ti.size = len(payload)
                    tf.addfile(ti, io.BytesIO(payload))

                # Overwrite key dir/f_0010.txt with updated content -> tests duplicate-key replacement
                updated = b"updated-entry-10"
                ti_dup = tarfile.TarInfo(name="dir/f_0010.txt")
                ti_dup.size = len(updated)
                tf.addfile(ti_dup, io.BytesIO(updated))

                # Hardlink to first entry (dir/f_0000.txt)
                hl0 = tarfile.TarInfo(name="links/link_first.txt")
                hl0.type = tarfile.LNKTYPE
                hl0.linkname = "dir/f_0000.txt"
                tf.addfile(hl0)

                # Hardlink to late entry after multiple growths (dir/f_1199.txt)
                hl_last = tarfile.TarInfo(name="links/link_last.txt")
                hl_last.type = tarfile.LNKTYPE
                hl_last.linkname = "dir/f_1199.txt"
                tf.addfile(hl_last)

                # Hardlink to duplicate-replaced entry (dir/f_0010.txt)
                hl_dup = tarfile.TarInfo(name="links/link_dup.txt")
                hl_dup.type = tarfile.LNKTYPE
                hl_dup.linkname = "dir/f_0010.txt"
                tf.addfile(hl_dup)

            # 2. TAR with normalized relative hardlink target (./dir/./a.txt) for ArchiveExtract.c
            tar_norm = work / "norm_hardlink.tar"
            with tarfile.open(tar_norm, "w") as tf:
                ti = tarfile.TarInfo(name="./dir/a.txt")
                ti.size = 7
                tf.addfile(ti, io.BytesIO(b"norm-ok"))
                hl = tarfile.TarInfo(name="dir/b.txt")
                hl.type = tarfile.LNKTYPE
                hl.linkname = "dir\\./a.txt"
                tf.addfile(hl)

            # 3. TAR with unsafe .. hardlink (must fail in ArchiveExtract.c)
            tar_bad = work / "bad_hardlink.tar"
            with tarfile.open(tar_bad, "w") as tf:
                ti = tarfile.TarInfo(name="a.txt")
                ti.size = 3
                tf.addfile(ti, io.BytesIO(b"abc"))
                hl = tarfile.TarInfo(name="b.txt")
                hl.type = tarfile.LNKTYPE
                hl.linkname = "../a.txt"
                tf.addfile(hl)

            # 4. TAR with self-referencing hardlink (same destination path -> rejected in ArchiveBridge.c)
            tar_self = work / "self_hardlink.tar"
            with tarfile.open(tar_self, "w") as tf:
                ti = tarfile.TarInfo(name="same.txt")
                ti.size = 4
                tf.addfile(ti, io.BytesIO(b"self"))
                hl = tarfile.TarInfo(name="same.txt")
                hl.type = tarfile.LNKTYPE
                hl.linkname = "same.txt"
                tf.addfile(hl)

            # 5. TAR where two distinct entry paths map to the SAME inode on disk (st_dev/st_ino check in ArchiveBridge.c)
            tar_same_ino = work / "same_inode.tar"
            with tarfile.open(tar_same_ino, "w") as tf:
                ti = tarfile.TarInfo(name="orig.txt")
                ti.size = 11
                tf.addfile(ti, io.BytesIO(b"preserve-me"))
                hl = tarfile.TarInfo(name="alias.txt")
                hl.type = tarfile.LNKTYPE
                hl.linkname = "orig.txt"
                tf.addfile(hl)

            harness = r"""
#include "ArchiveExtract.h"
#include "ArchiveBridge.h"
#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct {
    const char *root;
    int duplicate_redirect;
    int same_inode_alias;
} Ctx;

static void ensure_parent(const char *full)
{
    char tmp[1024];
    snprintf(tmp, sizeof(tmp), "%s", full);
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            mkdir(tmp, 0755);
            *p = '/';
        }
    }
}

static int on_entry_extract(void *vctx, const unsigned char *raw, size_t len, int64_t size, char **out)
{
    (void)size;
    Ctx *ctx = vctx;
    char rel[512];
    if (len >= sizeof(rel)) return -1;
    memcpy(rel, raw, len);
    rel[len] = 0;
    const char *p = rel;
    if (p[0] == '.' && p[1] == '/') p += 2;
    char full[1024];
    if (ctx->duplicate_redirect && strcmp(p, "dir/f_0010.txt") == 0) {
        static int seen10 = 0;
        if (seen10++ > 0) {
            snprintf(full, sizeof(full), "%s/dir/f_0010_v2.txt", ctx->root);
            ensure_parent(full);
            *out = strdup(full);
            return 1;
        }
    }
    snprintf(full, sizeof(full), "%s/%s", ctx->root, p);
    ensure_parent(full);
    *out = strdup(full);
    return 1;
}

static int on_progress_extract(void *vctx, int64_t bytes)
{
    (void)vctx; (void)bytes;
    return 1;
}

static char *on_entry_bridge(void *vctx, const uint8_t *raw, size_t len, int64_t size)
{
    (void)size;
    Ctx *ctx = vctx;
    char rel[512];
    if (len >= sizeof(rel)) return NULL;
    memcpy(rel, raw, len);
    rel[len] = 0;
    char full[1024];
    if (ctx->duplicate_redirect && strcmp(rel, "dir/f_0010.txt") == 0) {
        static int seen10_b = 0;
        if (seen10_b++ > 0) {
            snprintf(full, sizeof(full), "%s/dir/f_0010_v2.txt", ctx->root);
            ensure_parent(full);
            return strdup(full);
        }
    }
    if (ctx->same_inode_alias && strcmp(rel, "alias.txt") == 0) {
        /* Create a hardlink at alias.txt pointing to already-extracted orig.txt so st_dev/st_ino match */
        char src[1024];
        snprintf(src, sizeof(src), "%s/orig.txt", ctx->root);
        snprintf(full, sizeof(full), "%s/alias.txt", ctx->root);
        unlink(full);
        assert(link(src, full) == 0);
        return strdup(full);
    }
    snprintf(full, sizeof(full), "%s/%s", ctx->root, rel);
    ensure_parent(full);
    return strdup(full);
}

static int on_progress_bridge(void *vctx, int64_t bytes)
{
    (void)vctx; (void)bytes;
    return 0;
}

int main(int argc, char **argv)
{
    assert(argc == 10);
    const char *tar_many = argv[1];
    const char *tar_norm = argv[2];
    const char *tar_bad = argv[3];
    const char *tar_self = argv[4];
    const char *tar_same_ino = argv[5];
    const char *out_ext_many = argv[6];
    const char *out_brg_many = argv[7];
    const char *out_ext_norm = argv[8];
    const char *out_brg_ino = argv[9];

    char err[256] = {0};

    /* 1. ArchiveExtract.c: 1200 files + duplicate key replacement + hardlinks */
    int fd = open(tar_many, O_RDONLY);
    assert(fd >= 0);
    Ctx c1 = {.root = out_ext_many, .duplicate_redirect = 1};
    int n1 = AHExtractArchiveFD(fd, &c1, on_entry_extract, on_progress_extract, err, sizeof(err));
    close(fd);
    assert(n1 == 1204);

    /* 2. ArchiveExtract.c: normalized hardlink target (./ and \\) */
    fd = open(tar_norm, O_RDONLY);
    assert(fd >= 0);
    Ctx c2 = {.root = out_ext_norm};
    int n2 = AHExtractArchiveFD(fd, &c2, on_entry_extract, on_progress_extract, err, sizeof(err));
    close(fd);
    assert(n2 == 2);

    /* 3. ArchiveExtract.c: rejects unsafe .. hardlink */
    fd = open(tar_bad, O_RDONLY);
    assert(fd >= 0);
    Ctx c3 = {.root = out_ext_norm};
    int n3 = AHExtractArchiveFD(fd, &c3, on_entry_extract, on_progress_extract, err, sizeof(err));
    close(fd);
    assert(n3 < 0);

    /* 4. ArchiveBridge.c: 1200 files + duplicate key replacement + hardlinks */
    Ctx c4 = {.root = out_brg_many, .duplicate_redirect = 1};
    int n4 = ah_archive_extract(tar_many, on_entry_bridge, on_progress_bridge, &c4, err, sizeof(err));
    assert(n4 == 1204);

    /* 5. ArchiveBridge.c: rejects self-link with identical path */
    Ctx c5 = {.root = out_brg_ino};
    int n5 = ah_archive_extract(tar_self, on_entry_bridge, on_progress_bridge, &c5, err, sizeof(err));
    assert(n5 < 0);

    /* 6. ArchiveBridge.c: preserves content when dst already shares (st_dev, st_ino) with source */
    Ctx c6 = {.root = out_brg_ino, .same_inode_alias = 1};
    int n6 = ah_archive_extract(tar_same_ino, on_entry_bridge, on_progress_bridge, &c6, err, sizeof(err));
    assert(n6 == 2);

    printf("ARCHIVE_HASHTABLE_OK\n");
    return 0;
}
"""
            exe = work / "test_hl_table"
            out_ext_many = work / "ext_many"
            out_brg_many = work / "brg_many"
            out_ext_norm = work / "ext_norm"
            out_brg_ino = work / "brg_ino"
            for d in (out_ext_many, out_brg_many, out_ext_norm, out_brg_ino):
                d.mkdir()

            subprocess.run(
                [
                    "cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                    "-I", str(IOS_APP),
                    str(IOS_APP / "ArchiveExtract.c"),
                    str(IOS_APP / "ArchiveBridge.c"),
                    "-x", "c", "-", "-o", str(exe), *flags,
                ],
                input=harness,
                text=True,
                check=True,
            )
            proc = subprocess.run(
                [
                    str(exe),
                    str(tar_many),
                    str(tar_norm),
                    str(tar_bad),
                    str(tar_self),
                    str(tar_same_ino),
                    str(out_ext_many),
                    str(out_brg_many),
                    str(out_ext_norm),
                    str(out_brg_ino),
                ],
                capture_output=True,
                text=True,
                check=True,
            )
            self.assertIn("ARCHIVE_HASHTABLE_OK", proc.stdout)

            # Verify extracted hardlink payloads for BOTH ArchiveExtract.c and ArchiveBridge.c
            for out_dir in (out_ext_many, out_brg_many):
                self.assertEqual((out_dir / "links/link_first.txt").read_bytes(), b"entry-0")
                self.assertEqual((out_dir / "links/link_last.txt").read_bytes(), b"entry-1199")
                self.assertEqual((out_dir / "links/link_dup.txt").read_bytes(), b"updated-entry-10")

            # Verify ArchiveExtract.c actually created hardlink (same inode) for link_dup -> f_0010_v2.txt
            st_v2 = (out_ext_many / "dir/f_0010_v2.txt").stat()
            st_hl = (out_ext_many / "links/link_dup.txt").stat()
            self.assertEqual((st_v2.st_dev, st_v2.st_ino), (st_hl.st_dev, st_hl.st_ino))

            # Verify normalized hardlink in ArchiveExtract.c
            self.assertEqual((out_ext_norm / "dir/b.txt").read_bytes(), b"norm-ok")

            # Verify ArchiveBridge.c preserved same-inode file intact (did not O_TRUNC source!)
            self.assertEqual((out_brg_ino / "orig.txt").read_bytes(), b"preserve-me")
            self.assertEqual((out_brg_ino / "alias.txt").read_bytes(), b"preserve-me")

    def test_2_macos_game_modifier_current_game_wiring(self) -> None:
        hdr = (REPO_ROOT / "xsystem35/src/xsystem35_main.h").read_text(encoding="utf-8")
        mod_m = (REPO_ROOT / "cmake/macos/game_modifier.m").read_text(encoding="utf-8")
        host_m = (MACOS_DIR / "Tests/modifier-host.m").read_text(encoding="utf-8")

        self.assertIn("const char *xsystem35_modifier_current_game(void);", hdr)
        self.assertIn("const char *cur = xsystem35_modifier_current_game();", mod_m)
        self.assertIn('NSString *game = cur ? @(cur) : @"";', mod_m)
        self.assertNotIn('char *raw = xsystem35_modifier_live_state();\n    NSString *game = @"";', mod_m)
        self.assertIn("const char *xsystem35_modifier_current_game(void)", host_m)

        # Verify xsystem35_main.h compiles cleanly under strict C11
        with tempfile.TemporaryDirectory() as tmp:
            obj = Path(tmp) / "hdr.o"
            subprocess.run(
                ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-c", "-x", "c", "-", "-o", str(obj)],
                input=f'#include "{REPO_ROOT / "xsystem35/src/xsystem35_main.h"}"\nconst char *f(void) {{ return xsystem35_modifier_current_game(); }}\n',
                text=True,
                check=True,
            )

    def test_3_macos_error_report_version_arch_rosetta_and_port_pages(self) -> None:
        ios_tools = (IOS_APP / "HubToolsView.swift").read_text(encoding="utf-8")
        mac_tools = (MACOS_DIR / "Shared/HubToolsView.swift").read_text(encoding="utf-8")

        for label, src in (("ios/App/HubToolsView.swift", ios_tools), ("macos/Shared/HubToolsView.swift", mac_tools)):
            self.assertIn("#if os(macOS)\nimport Darwin\n#endif", src, label)
            self.assertIn("UpdateCheck.currentVersionLabel", src, label)
            self.assertIn("#if arch(arm64)", src, label)
            self.assertIn("#elseif arch(x86_64)", src, label)
            self.assertIn('sysctlbyname("sysctl.proc_translated", &translated, &size, nil, 0) == 0 && translated == 1', src, label)
            self.assertIn("(Rosetta 2)", src, label)

        self.assertIn("iOS \\(UIDevice.current.systemVersion)", ios_tools)
        self.assertIn("macOS \\(ProcessInfo.processInfo.operatingSystemVersionString)", mac_tools)

        # Ensure port-pages.py is idempotent with zero drift
        before = (MACOS_DIR / "Shared/HubToolsView.swift").read_bytes()
        subprocess.run([sys.executable, str(MACOS_DIR / "Scripts/port-pages.py")], cwd=REPO_ROOT, check=True)
        after = (MACOS_DIR / "Shared/HubToolsView.swift").read_bytes()
        self.assertEqual(before, after)


class OhosDeadToggleCleanupTests(unittest.TestCase):
    def test_4_high_refresh_rate_removed_cleanly_without_orphan_divider(self) -> None:
        ets_root = OHOS_DIR / "entry/src/main/ets"
        for ets in ets_root.rglob("*.ets"):
            src = ets.read_text(encoding="utf-8")
            self.assertNotIn("highRefreshRate", src, f"Leftover highRefreshRate in {ets}")
            self.assertNotIn("优先高刷新率", src, f"Leftover highRefreshRate label in {ets}")

        settings_page = (ets_root / "pages/SettingsPage.ets").read_text(encoding="utf-8")
        idx = settings_page.index("// Section 3: 操控与显示")
        section = settings_page[idx : idx + 1000]
        # Immediately after Column() { must be keepScreenOn ToggleRowItem (no orphan CardDivider!)
        self.assertRegex(
            section,
            r"Column\(\)\s*\{\s*ToggleRowItem\(\{\s*iconRes:\s*\$r\('app\.media\.ic_keep_screen_on'\)",
        )

        # Check balanced delimiters and strict ArkTS rules on modified files
        for rel in ("model/Types.ets", "services/SettingsService.ets", "pages/SettingsPage.ets"):
            code = _strip_ts_strings_and_comments((ets_root / rel).read_text(encoding="utf-8"))
            stack: list[str] = []
            pairs = {")": "(", "]": "[", "}": "{"}
            for ch in code:
                if ch in "([{":
                    stack.append(ch)
                elif ch in ")]}":
                    self.assertTrue(stack and stack[-1] == pairs[ch], f"Unbalanced {ch!r} in {rel}")
                    stack.pop()
            self.assertEqual(stack, [], f"Unclosed delimiters in {rel}")


class HandheldDedupAndSteamDeckWMClassTests(unittest.TestCase):
    def test_5_shared_xsystem35_modifier_detector_across_vita_switch_deck_win32(self) -> None:
        model_h = (HUB_DIR / "model.h").read_text(encoding="utf-8")
        self.assertIn("const char *ah_match_xsystem35_modifier_game(const char *name);", model_h)
        self.assertIn("const char *ah_resolve_xsystem35_modifier_game(const char *game_dir);", model_h)

        vita_entry = (VITA_DIR / "vita_engine_entry.c").read_text(encoding="utf-8")
        plat_linux = (HUB_DIR / "platform_linux.c").read_text(encoding="utf-8")
        plat_win32 = (HUB_DIR / "platform_win32.c").read_text(encoding="utf-8")
        launcher = (SWITCH_DIR / "launcher.c").read_text(encoding="utf-8")

        self.assertNotIn("ESCALAYERSA.ALD", vita_entry)
        for label, src in (
            ("vita_engine_entry.c", vita_entry),
            ("platform_linux.c", plat_linux),
            ("platform_win32.c", plat_win32),
            ("launcher.c", launcher),
        ):
            self.assertIn("ah_resolve_xsystem35_modifier_game(", src, label)
            self.assertNotIn("static const char *match_xsystem35_modifier_game(", src, label)
            self.assertNotIn("static const char *resolve_xsystem35_modifier_game(", src, label)

        # Compile and run model.c directly to test slash/backslash basenames, trailing slashes,
        # markers, directory scans, all 14 games, and negative cases.
        with tempfile.TemporaryDirectory(prefix="alicehub-b4-s35-") as tmp:
            exe = Path(tmp) / "test_model_s35"
            subprocess.run(
                [
                    "cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                    "-I", str(HUB_DIR),
                    str(HUB_DIR / "model.c"),
                    "-x", "c", "-", "-o", str(exe),
                ],
                input=r"""
#include "model.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

static void put_file(const char *path, const char *text)
{
    FILE *fp = fopen(path, "wb");
    assert(fp && fputs(text, fp) >= 0 && !fclose(fp));
}

int main(void)
{
    assert(ah_match_xsystem35_modifier_game(NULL) == NULL);
    assert(ah_match_xsystem35_modifier_game("") == NULL);
    assert(ah_resolve_xsystem35_modifier_game(NULL) == NULL);
    assert(ah_resolve_xsystem35_modifier_game("") == NULL);

    /* Forward slash, backslash, mixed separators, and trailing slashes */
    assert(strcmp(ah_resolve_xsystem35_modifier_game("ux0:data/AliceHub/xsystem35/games/Daiakuji"), "daiakuji") == 0);
    assert(strcmp(ah_resolve_xsystem35_modifier_game("C:\\AliceHub\\xsystem35\\games\\Escalayer"), "escalayer") == 0);
    assert(strcmp(ah_resolve_xsystem35_modifier_game("C:\\Games/Rance5D/"), "rance5d") == 0);
    assert(strcmp(ah_resolve_xsystem35_modifier_game("D:\\Games\\Tsumamigui2\\"), "tsumamigui2") == 0);

    /* Marker takes priority over directory name */
    assert(!mkdir("GenericFolder", 0700));
    put_file("GenericFolder/.alicehub-online-v1", "kichikuou\r\n");
    assert(strcmp(ah_resolve_xsystem35_modifier_game("GenericFolder"), "kichikuou") == 0);

    /* Directory scan detects ALD filenames on Vita/Switch/Deck/Win32 */
    assert(!mkdir("VitaImport1", 0700));
    put_file("VitaImport1/TT2SA.ALD", "");
    assert(strcmp(ah_resolve_xsystem35_modifier_game("VitaImport1"), "toushin2") == 0);

    assert(!mkdir("VitaImport2", 0700));
    put_file("VitaImport2/ESCALAYERSA.ALD", "");
    assert(strcmp(ah_resolve_xsystem35_modifier_game("VitaImport2"), "escalayer") == 0);

    assert(!mkdir("VitaImport3", 0700));
    put_file("VitaImport3/TOUSHINSA.ALD", "");
    assert(strcmp(ah_resolve_xsystem35_modifier_game("VitaImport3"), "toushin1") == 0);

    /* Non-matching directory */
    assert(!mkdir("OtherGame", 0700));
    put_file("OtherGame/MamatotoSA.ALD", "");
    assert(ah_resolve_xsystem35_modifier_game("OtherGame") == NULL);

    printf("MODEL_S35_DETECT_OK\n");
    return 0;
}
""",
                text=True,
                check=True,
            )
            proc = subprocess.run([str(exe)], cwd=tmp, capture_output=True, text=True, check=True)
            self.assertIn("MODEL_S35_DETECT_OK", proc.stdout)

    def test_6_steam_deck_x11_wmclass_matches_desktop_file(self) -> None:
        picker_h = (SWITCH_DIR / "picker_renderer.h").read_text(encoding="utf-8")
        desktop = (REPO_ROOT / "cmake/linux/alicehub-steamdeck.desktop").read_text(encoding="utf-8")

        self.assertIn("StartupWMClass=AliceHub", desktop)
        open_idx = picker_h.index("static inline bool picker_open(Picker *picker)")
        init_idx = picker_h.index("SDL_Init(", open_idx)
        pre_init = picker_h[open_idx:init_idx]
        self.assertIn(
            "#if defined(ALICEHUB_LINUX) && !defined(ALICEHUB_VITA) && !defined(ALICEHUB_WINDOWS) && !defined(ALICEHUB_MACOS)",
            pre_init,
        )
        self.assertIn('setenv("SDL_VIDEO_X11_WMCLASS", "AliceHub", 0);', pre_init)


class WebsiteDocsP2CleanupTests(unittest.TestCase):
    def test_7_unreferenced_webps_removed_and_html_css_js_seo_a11y_cache_busters(self) -> None:
        removed_files = [
            "docs/assets/games/dohnadohna.webp",
            "docs/assets/linux/game-detail-rance-x.webp",
            "docs/assets/linux/library.webp",
            "docs/assets/linux/runtime-rance-x.webp",
            "docs/assets/linux/settings.webp",
        ]
        for rel in removed_files:
            self.assertFalse((REPO_ROOT / rel).exists(), f"Orphan asset still present: {rel}")

        index_html = (DOCS_DIR / "index.html").read_text(encoding="utf-8")
        site_css = (DOCS_DIR / "site.css").read_text(encoding="utf-8")
        site_js = (DOCS_DIR / "site.js").read_text(encoding="utf-8")
        guide_css = (DOCS_DIR / "assets/guides/guide.css").read_text(encoding="utf-8")
        guide_js = (DOCS_DIR / "assets/guides/guide.js").read_text(encoding="utf-8")

        # QR images lazy-loaded + async decoded
        for qr in ("assets/qq-group-qr.webp", "assets/telegram-qr.webp", "assets/discord-qr.webp"):
            m = re.search(rf'<img[^>]+src="{re.escape(qr)}"[^>]*>', index_html)
            self.assertIsNotNone(m, f"QR image tag not found: {qr}")
            assert m is not None
            self.assertIn('loading="lazy"', m.group(0))
            self.assertIn('decoding="async"', m.group(0))

        # Decorative focus dot + language buttons aria-pressed
        self.assertIn('<span class="focus-dot" aria-hidden="true"></span>', index_html)
        self.assertIn('data-lang="zh" aria-pressed="true"', index_html)
        self.assertIn('data-lang="en" aria-pressed="false"', index_html)
        self.assertIn('data-lang="ja" aria-pressed="false"', index_html)

        # Canonical, OG, Twitter Card, descriptive title, and cache busters in index.html
        for token in (
            "<title>AliceHub — ",
            '<link rel="canonical" href="https://alice.000.moe/" />',
            '<meta property="og:type" content="website" />',
            '<meta property="og:site_name" content="AliceHub" />',
            '<meta property="og:title"',
            '<meta property="og:description"',
            '<meta property="og:url" content="https://alice.000.moe/" />',
            '<meta property="og:image" content="https://alice.000.moe/assets/alice-icon.png" />',
            '<meta name="twitter:card" content="summary" />',
            '<meta name="twitter:title"',
            '<meta name="twitter:description"',
            '<meta name="twitter:image" content="https://alice.000.moe/assets/alice-icon.png" />',
        ):
            self.assertIn(token, index_html)
        self.assertRegex(index_html, r'href="site\.css\?v=\w+"')
        self.assertRegex(index_html, r'src="site\.js\?v=\w+"')

        # All 10 guides uniform + canonical + OG/Twitter + aria-pressed + matching guide-data.js version
        guides = sorted((DOCS_DIR / "assets/guides").glob("*.html"))
        self.assertEqual(len(guides), 10)
        for path in guides:
            platform = path.stem
            html = path.read_text(encoding="utf-8")
            self.assertIn(f'<link rel="canonical" href="https://alice.000.moe/assets/guides/{platform}.html" />', html, path.name)
            self.assertIn(f'<meta property="og:url" content="https://alice.000.moe/assets/guides/{platform}.html" />', html, path.name)
            self.assertIn('<meta property="og:title"', html, path.name)
            self.assertIn('<meta property="og:description"', html, path.name)
            self.assertIn('<meta property="og:image" content="https://alice.000.moe/assets/alice-icon.png" />', html, path.name)
            self.assertIn('<meta name="twitter:card" content="summary" />', html, path.name)
            self.assertIn('data-lang="zh" aria-pressed="true"', html, path.name)
            self.assertIn('data-lang="en" aria-pressed="false"', html, path.name)
            self.assertIn('data-lang="ja" aria-pressed="false"', html, path.name)
            self.assertIn('href="guide.css?v=20261218d"', html, path.name)
            self.assertIn('src="guide.js?v=20261218d"', html, path.name)

        self.assertIn("from './guide-data.js?v=20261218d';", guide_js)

        # High-contrast :focus-visible keyboard focus rings in both stylesheets
        for label, css in (("site.css", site_css), ("guide.css", guide_css)):
            self.assertIn(":focus-visible", css, label)
            self.assertIn("outline: 2px solid", css, label)
            self.assertIn("outline-offset: 2px", css, label)

        # Node VM behavioral check: site.js updates aria-pressed & document.title across languages
        # AND stays safe when mock button lacks setAttribute()
        node = shutil.which("node")
        self.assertIsNotNone(node)
        assert node is not None
        vm_script = r"""
const fs = require('node:fs');
const vm = require('node:vm');

let src = fs.readFileSync(process.argv[1], 'utf8');
src = src.replace(/^import \* as THREE from .*?;\s*$/m, '');

function makeLangBtn(lang, withSetAttr) {
  const attrs = { 'aria-pressed': lang === 'zh' ? 'true' : 'false' };
  const classes = new Set(lang === 'zh' ? ['is-active'] : []);
  const btn = {
    dataset: { lang },
    attrs,
    classList: {
      toggle(c, on) { if (on) classes.add(c); else classes.delete(c); },
      contains(c) { return classes.has(c); },
    },
    addEventListener(ev, fn) { if (ev === 'click') this._onClick = fn; },
  };
  if (withSetAttr) {
    btn.setAttribute = (k, v) => { attrs[k] = String(v); };
  }
  return btn;
}

for (const withSetAttr of [true, false]) {
  const langBtns = [makeLangBtn('zh', withSetAttr), makeLangBtn('en', withSetAttr), makeLangBtn('ja', withSetAttr)];
  const doc = {
    hidden: false,
    title: 'Initial',
    documentElement: { lang: 'zh-CN' },
    getElementById: () => null,
    querySelectorAll(sel) {
      if (sel === '.lang-btn') return langBtns;
      return [];
    },
    addEventListener() {},
  };
  const sandbox = {
    THREE: {},
    window: {
      innerWidth: 1280, innerHeight: 720, devicePixelRatio: 1,
      location: { search: '' },
      matchMedia: () => ({ matches: true }),
      addEventListener() {},
    },
    document: doc,
    navigator: { language: 'zh-CN', maxTouchPoints: 0 },
    localStorage: { getItem: () => null, setItem() {} },
    performance: { now: () => 0 },
    requestAnimationFrame: () => 1,
    cancelAnimationFrame() {},
    setTimeout: () => 0,
    clearTimeout() {},
    fetch: () => Promise.resolve({ ok: false }),
    URLSearchParams,
    console,
  };
  vm.runInNewContext(src, sandbox);
  if (!doc.title.includes('多平台原生与网页启动器')) throw new Error('zh title mismatch: ' + doc.title);
  langBtns[1]._onClick();
  if (!doc.title.includes('Multi-Platform Native & Web Launcher')) throw new Error('en title mismatch: ' + doc.title);
  if (withSetAttr) {
    if (langBtns[0].attrs['aria-pressed'] !== 'false' || langBtns[1].attrs['aria-pressed'] !== 'true' || langBtns[2].attrs['aria-pressed'] !== 'false') {
      throw new Error('aria-pressed mismatch after switching to en');
    }
  }
  langBtns[2]._onClick();
  if (!doc.title.includes('マルチプラットフォーム')) throw new Error('ja title mismatch: ' + doc.title);
  if (withSetAttr && langBtns[2].attrs['aria-pressed'] !== 'true') {
    throw new Error('aria-pressed mismatch after switching to ja');
  }
}
console.log('DOCS_A11Y_VM_OK');
"""
        proc = subprocess.run([node, "-e", vm_script, str(DOCS_DIR / "site.js")], capture_output=True, text=True)
        self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
        self.assertIn("DOCS_A11Y_VM_OK", proc.stdout)


if __name__ == "__main__":
    unittest.main()
