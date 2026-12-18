"""Batch 3 P1 regression & performance verification tests for Apple (macOS & iOS):
1. Eliminate 70+ Hz idle IPC polling on macOS (cmake/macos/game_modifier.m & game_visibility.m):
   kqueue DISPATCH_SOURCE_TYPE_VNODE directory + request-file watchers, AppKit lifecycle notifications,
   and 2s safety fallback only when IPC dir is configured.
2. macOS launch speed & batch tool (macos/App/MacGameBundle.swift & MacCompatibility.swift):
   off-MainActor prepareAsync, incremental FileStamp/BundleStamp skipping unchanged engine/plist/icns,
   thread-safe NSBitmapImageRep icon rendering, and --mac-tool export-pc-batch with local header fast-path
   and SIGPIPE-free file-backed stdin.
3. iOS/macOS Language & Storage performance (HubLanguage.swift, SaveZip.swift, SaveSync.swift):
   thread-safe Bundle cache & skipping ICU StringTransform when native zh-Hant.lproj provides the string,
   streaming FileHandle+zlib SaveZip writer (including native zlib round-trip check), and (size/mtime/ctime/ino)
   local metadata caching for SaveSync & WebDavSaveSync + streaming exportAllSavesZip.
4. Main-thread I/O removal & macOS touch UI cleanup (SaveManagerView.swift, HubToolsView.swift,
   GameArtwork.swift, port-pages.py, macos/Shared/*.swift, MacOS.strings).
"""
from __future__ import annotations

from pathlib import Path
import plistlib
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
import zipfile


REPO = Path(__file__).resolve().parents[3]


def _parse_strings_file(path: Path) -> dict[str, str]:
    text = path.read_text(encoding="utf-8")
    if text.lstrip().startswith("<?xml"):
        return plistlib.loads(path.read_bytes())
    entries: dict[str, str] = {}
    for m in re.finditer(r'"((?:[^"\\]|\\.)*)"\s*=\s*"((?:[^"\\]|\\.)*)"\s*;', text):
        k = m.group(1).replace('\\"', '"').replace("\\\\", "\\")
        v = m.group(2).replace('\\"', '"').replace("\\\\", "\\")
        entries[k] = v
    return entries


def _strip_swift_comments_and_strings(src: str) -> str:
    """Strip Swift string literals and comments for balanced delimiter/directive checks."""
    out: list[str] = []
    i = 0
    n = len(src)
    while i < n:
        ch = src[i]
        nxt = src[i + 1] if i + 1 < n else ""
        if ch == "/" and nxt == "/":
            i += 2
            while i < n and src[i] != "\n":
                i += 1
            continue
        if ch == "/" and nxt == "*":
            depth = 1
            i += 2
            while i < n and depth > 0:
                if src[i : i + 2] == "/*":
                    depth += 1
                    i += 2
                elif src[i : i + 2] == "*/":
                    depth -= 1
                    i += 2
                else:
                    i += 1
            continue
        if src[i : i + 3] == '"""':
            i += 3
            while i < n and src[i : i + 3] != '"""':
                if src[i] == "\\":
                    i += 2
                else:
                    i += 1
            i += 3
            continue
        if ch == '"':
            i += 1
            while i < n and src[i] != '"':
                if src[i] == "\\" and i + 1 < n:
                    if src[i + 1] == "(":
                        # String interpolation: skip until matching ')'
                        i += 2
                        pdepth = 1
                        while i < n and pdepth > 0:
                            if src[i] == "(":
                                pdepth += 1
                            elif src[i] == ")":
                                pdepth -= 1
                            elif src[i] == '"':
                                i += 1
                                while i < n and src[i] != '"':
                                    i += 2 if src[i] == "\\" else 1
                            i += 1
                        continue
                    i += 2
                else:
                    i += 1
            i += 1
            continue
        out.append(ch)
        i += 1
    return "".join(out)


STREAM_ZIP_HARNESS = r"""
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v & 0xff); p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, (uint16_t)(v & 0xffff)); put16(p + 2, (uint16_t)(v >> 16)); }

/* Mirrors SaveZip.swift's exact seekable FileHandle + 64KiB chunked raw-deflate + local header +14 patch. */
static int write_streaming_zip(const char *path, const char **names, const uint8_t **datas, const size_t *lens, int count) {
    FILE *fp = fopen(path, "w+b");
    if (!fp) return -1;

    uint8_t *central = NULL;
    size_t central_len = 0, central_cap = 0;
    uint8_t out_buf[65536];

    for (int i = 0; i < count; i++) {
        const char *name = names[i];
        size_t nlen = strlen(name);
        long local_off = ftell(fp);
        assert(local_off >= 0);

        uint8_t lhdr[30];
        memset(lhdr, 0, sizeof(lhdr));
        put32(lhdr + 0, 0x04034b50u);
        put16(lhdr + 4, 20);
        put16(lhdr + 6, 0x0800);
        put16(lhdr + 8, 8);
        put16(lhdr + 26, (uint16_t)nlen);
        assert(fwrite(lhdr, 1, 30, fp) == 30);
        assert(fwrite(name, 1, nlen, fp) == nlen);

        z_stream zs;
        memset(&zs, 0, sizeof(zs));
        assert(deflateInit2(&zs, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) == Z_OK);

        uLong crc = crc32(0, Z_NULL, 0);
        size_t comp_len = 0;
        size_t cursor = 0;
        while (cursor < lens[i]) {
            size_t chunk = lens[i] - cursor;
            if (chunk > 65536) chunk = 65536;
            crc = crc32(crc, datas[i] + cursor, (uInt)chunk);
            zs.next_in = (Bytef *)(datas[i] + cursor);
            zs.avail_in = (uInt)chunk;
            while (zs.avail_in > 0) {
                zs.next_out = out_buf;
                zs.avail_out = sizeof(out_buf);
                int st = deflate(&zs, Z_NO_FLUSH);
                assert(st == Z_OK);
                size_t prod = sizeof(out_buf) - zs.avail_out;
                if (prod > 0) {
                    assert(fwrite(out_buf, 1, prod, fp) == prod);
                    comp_len += prod;
                }
            }
            cursor += chunk;
        }
        zs.next_in = Z_NULL;
        zs.avail_in = 0;
        for (;;) {
            zs.next_out = out_buf;
            zs.avail_out = sizeof(out_buf);
            int st = deflate(&zs, Z_FINISH);
            size_t prod = sizeof(out_buf) - zs.avail_out;
            if (prod > 0) {
                assert(fwrite(out_buf, 1, prod, fp) == prod);
                comp_len += prod;
            }
            if (st == Z_STREAM_END) break;
            assert(st == Z_OK || st == Z_BUF_ERROR);
        }
        deflateEnd(&zs);

        long end_off = ftell(fp);
        uint8_t patch[12];
        put32(patch + 0, (uint32_t)crc);
        put32(patch + 4, (uint32_t)comp_len);
        put32(patch + 8, (uint32_t)lens[i]);
        assert(fseek(fp, local_off + 14, SEEK_SET) == 0);
        assert(fwrite(patch, 1, 12, fp) == 12);
        assert(fseek(fp, end_off, SEEK_SET) == 0);

        size_t rec_len = 46 + nlen;
        if (central_len + rec_len > central_cap) {
            central_cap = (central_cap + rec_len) * 2 + 256;
            central = (uint8_t *)realloc(central, central_cap);
            assert(central != NULL);
        }
        uint8_t *cd = central + central_len;
        memset(cd, 0, 46);
        put32(cd + 0, 0x02014b50u);
        put16(cd + 4, 20);
        put16(cd + 6, 20);
        put16(cd + 8, 0x0800);
        put16(cd + 10, 8);
        put32(cd + 16, (uint32_t)crc);
        put32(cd + 20, (uint32_t)comp_len);
        put32(cd + 24, (uint32_t)lens[i]);
        put16(cd + 28, (uint16_t)nlen);
        put32(cd + 42, (uint32_t)local_off);
        memcpy(cd + 46, name, nlen);
        central_len += rec_len;
    }

    long cd_off = ftell(fp);
    if (central_len > 0) assert(fwrite(central, 1, central_len, fp) == central_len);
    uint8_t eocd[22];
    memset(eocd, 0, sizeof(eocd));
    put32(eocd + 0, 0x06054b50u);
    put16(eocd + 8, (uint16_t)count);
    put16(eocd + 10, (uint16_t)count);
    put32(eocd + 12, (uint32_t)central_len);
    put32(eocd + 16, (uint32_t)cd_off);
    assert(fwrite(eocd, 1, 22, fp) == 22);
    free(central);
    fclose(fp);
    return 0;
}

int main(int argc, char **argv) {
    assert(argc == 2);
    size_t big_len = 220 * 1024;
    uint8_t *big = (uint8_t *)malloc(big_len);
    assert(big != NULL);
    for (size_t i = 0; i < big_len; i++) big[i] = (uint8_t)((i * 131 + 17) & 0xff);
    const uint8_t small_data[] = "hello-save";
    const char *names[3] = {"empty.asd", "SaveData/big.asd", "日本語/small.asd"};
    const uint8_t *datas[3] = {(const uint8_t *)"", big, small_data};
    size_t lens[3] = {0, big_len, sizeof(small_data) - 1};
    assert(write_streaming_zip(argv[1], names, datas, lens, 3) == 0);
    free(big);
    return 0;
}
"""


class P1ApplePerfTests(unittest.TestCase):
    def test_1_macos_ipc_vnode_watchers_replace_70hz_polling(self) -> None:
        mod_src = (REPO / "cmake/macos/game_modifier.m").read_text(encoding="utf-8")
        vis_src = (REPO / "cmake/macos/game_visibility.m").read_text(encoding="utf-8")

        # 1. No aggressive 15-50ms timers or 1Hz UI timer remain.
        self.assertNotIn("20*NSEC_PER_MSEC", mod_src)
        self.assertNotIn("20 * NSEC_PER_MSEC", mod_src)
        self.assertNotIn("uiTimer", mod_src)
        self.assertNotIn("50 * NSEC_PER_MSEC", vis_src)
        self.assertNotIn("50*NSEC_PER_MSEC", vis_src)

        # 2. Both files use DISPATCH_SOURCE_TYPE_VNODE with O_EVTONLY on dir + file and 2s fallback.
        for label, src in [("game_modifier.m", mod_src), ("game_visibility.m", vis_src)]:
            self.assertIn("#include <fcntl.h>", src, label)
            self.assertIn("O_EVTONLY", src, label)
            self.assertIn("DISPATCH_SOURCE_TYPE_VNODE", src, label)
            self.assertIn(
                "DISPATCH_VNODE_WRITE | DISPATCH_VNODE_RENAME | DISPATCH_VNODE_EXTEND",
                src,
                label,
            )
            self.assertIn("DISPATCH_VNODE_DELETE | DISPATCH_VNODE_RENAME", src, label)
            self.assertIn("dispatch_source_set_cancel_handler", src, label)
            self.assertIn("close(dirFd)", src, label)
            self.assertIn("close(reqFd)", src, label)
            self.assertIn("2 * NSEC_PER_SEC", src, label)
            self.assertIn('getenv("ALICEHUB_VISIBILITY_DIR")', src, label)
            self.assertIn('getenv("ALICEHUB_RUNTIME_IPC_DIR")', src, label)
            self.assertIn("@autoreleasepool", src, label)

        # 3. game_modifier.m uses window/app notifications for titlebar button instead of polling.
        for notif in (
            "NSWindowDidBecomeKeyNotification",
            "NSWindowDidBecomeMainNotification",
            "NSWindowDidChangeOcclusionStateNotification",
            "NSApplicationDidUnhideNotification",
        ):
            self.assertIn(notif, mod_src)

        # 4. game_visibility.m uses notifications + pendingRescan so overlapping requests don't stall.
        for notif in (
            "NSWindowDidBecomeKeyNotification",
            "NSWindowDidMiniaturizeNotification",
            "NSApplicationDidHideNotification",
            "NSApplicationDidUnhideNotification",
        ):
            self.assertIn(notif, vis_src)
        self.assertIn("pendingRescan", vis_src)

    def test_2_macos_bundle_staging_and_batch_mac_tool(self) -> None:
        bundle_src = (REPO / "macos/App/MacGameBundle.swift").read_text(encoding="utf-8")
        # Off-MainActor async entry point + preserved sync entry point for SessionChecks/MacLibrary.
        self.assertIn("static func prepare(engine: URL, game: Game, title: String, root: URL, resources: URL) throws -> URL", bundle_src)
        self.assertIn("static func prepareAsync(engine: URL, game: Game, title: String, root: URL, resources: URL) async throws -> URL", bundle_src)
        self.assertIn("Task.detached(priority: .userInitiated)", bundle_src)
        # Incremental metadata stamp skips unchanged 12MB engine copy, plist, and icns generation.
        self.assertIn("struct FileStamp: Codable, Equatable", bundle_src)
        self.assertIn("struct BundleStamp: Codable, Equatable", bundle_src)
        self.assertIn(".bundle-stamp.json", bundle_src)
        self.assertIn("if !engineMatches", bundle_src)
        self.assertIn("if !infoMatches", bundle_src)
        self.assertIn("if !iconMatches", bundle_src)
        self.assertIn("replaceItemAt(executable", bundle_src)
        # Thread-safe offscreen bitmap rendering instead of deprecated NSImage.lockFocus() + TIFF roundtrip.
        self.assertNotIn("lockFocus()", bundle_src)
        self.assertNotIn("tiffRepresentation", bundle_src)
        self.assertIn("NSGraphicsContext(bitmapImageRep: rep)", bundle_src)
        self.assertIn("NSGraphicsContext.saveGraphicsState()", bundle_src)

        compat_src = (REPO / "macos/App/MacCompatibility.swift").read_text(encoding="utf-8")
        # Must NOT call variadic C fcntl() from Swift (won't compile under Swift Clang importer).
        self.assertNotIn("fcntl(", compat_src)
        # File-backed stdin avoids SIGPIPE and pipe buffer deadlocks.
        self.assertIn("process.standardInput = handle", compat_src)
        self.assertIn("struct ExportPCJob: Codable, Sendable", compat_src)
        self.assertIn("struct ExportPCResult: Codable, Sendable", compat_src)
        self.assertIn('run(["export-pc-batch", ain ?? ""], stdin: payload)', compat_src)
        self.assertIn("static func exportPCBatch(", compat_src)
        self.assertIn("final class ExportPCSession", compat_src)
        # Local header fast-path skips spawning xsystem4 for non-GD11 / non-X4SS files.
        self.assertIn("static func isGD11File(", compat_src)
        self.assertIn("static func needsEngineExport(", compat_src)
        self.assertIn("guard MacEngineTool.isGD11File(path) else { return false }", compat_src)
        self.assertIn("MacFileExport.copyAtomically", compat_src)

    def test_3_hub_language_cache_and_zh_hant_fast_path(self) -> None:
        lang_src = (REPO / "ios/App/HubLanguage.swift").read_text(encoding="utf-8")
        self.assertIn("private static let bundleCacheLock = NSLock()", lang_src)
        self.assertIn("private static var bundleCache: [String: ResolvedBundle]", lang_src)
        self.assertIn("hasNativeZhHant", lang_src)
        self.assertIn("missingSentinel", lang_src)
        # Must skip applyingTransform when native zh-Hant.lproj already provided the localized string.
        self.assertIn("if native != Self.missingSentinel {", lang_src)
        self.assertIn("format = native", lang_src)
        # var locale must consult the cache rather than hitting Bundle.main.url(forResource:) repeatedly.
        locale_block = lang_src[lang_src.index("var locale: Locale") : lang_src.index("func text(")]
        self.assertNotIn('Bundle.main.url(forResource: "zh-Hant"', locale_block)
        self.assertIn("resolvedBundle(for: .traditionalChinese, in: .main).hasNativeZhHant", locale_block)

    def test_4_streaming_save_zip_and_native_zlib_roundtrip(self) -> None:
        zip_src = (REPO / "ios/App/SaveZip.swift").read_text(encoding="utf-8")
        # No giant in-memory archive buffer or monolithic deflateBound allocation.
        self.assertNotIn("var out = Data()", zip_src)
        self.assertNotIn("deflateBound(", zip_src)
        self.assertIn("struct StreamEntry", zip_src)
        self.assertIn("case file(URL, expectedSize: Int? = nil)", zip_src)
        self.assertIn("static func write(_ entries: [Entry], to url: URL) throws", zip_src)
        self.assertIn("static func write(_ entries: [StreamEntry], to url: URL) throws", zip_src)
        self.assertIn("FileHandle(forUpdating: tempURL)", zip_src)
        self.assertIn("deflate(&stream, Z_NO_FLUSH)", zip_src)
        self.assertIn("deflate(&stream, Z_FINISH)", zip_src)
        self.assertIn("try handle.seek(toOffset: localOffset + 14)", zip_src)
        self.assertIn("try handle.seek(toOffset: endOffset)", zip_src)
        self.assertIn("replaceItemAt(url, withItemAt: tempURL)", zip_src)

        # Native zlib streaming ZIP round-trip test (empty, small UTF-8 path, >64 KiB multi-chunk payload).
        if not shutil.which("cc"):
            self.skipTest("C compiler required for zlib streaming ZIP check")
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            harness = tmp_path / "test_stream_zip.c"
            binary = tmp_path / "test_stream_zip"
            out_zip = tmp_path / "out.zip"
            harness.write_text(STREAM_ZIP_HARNESS, encoding="utf-8")
            subprocess.run(
                ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror", str(harness), "-lz", "-o", str(binary)],
                check=True,
            )
            subprocess.run([str(binary), str(out_zip)], check=True, timeout=10)
            with zipfile.ZipFile(out_zip, "r") as zf:
                self.assertIsNone(zf.testzip())
                self.assertEqual(zf.namelist(), ["empty.asd", "SaveData/big.asd", "日本語/small.asd"])
                self.assertEqual(zf.read("empty.asd"), b"")
                self.assertEqual(zf.read("日本語/small.asd"), b"hello-save")
                expected_big = bytes((i * 131 + 17) & 0xFF for i in range(220 * 1024))
                self.assertEqual(zf.read("SaveData/big.asd"), expected_big)

    def test_5_save_sync_metadata_stamp_cache_and_streaming_export(self) -> None:
        for rel in ("ios/App/SaveSync.swift", "macos/Shared/SaveSync.swift"):
            src = (REPO / rel).read_text(encoding="utf-8")
            self.assertIn("fileprivate struct SyncFileStamp: Codable, Equatable", src, rel)
            self.assertIn("func isTrusted(nowSec: Int64) -> Bool", src, rel)
            self.assertIn("var localStamp: SyncFileStamp? = nil", src, rel)
            self.assertIn("var remoteStamp: SyncFileStamp? = nil", src, rel)
            self.assertIn("private func coordinatedStat(", src, rel)
            # WebDAV syncPath skips readStableData & sha256Hex when remote metadata and local stamp match.
            wd_idx = src.index("func syncPath(_ relPath: String) throws")
            wd_body = src[wd_idx : wd_idx + 1200]
            self.assertLess(wd_body.index("currentStamp == cachedStamp"), wd_body.index("readStableDataWithStamp(localURL)"), rel)
            self.assertLess(wd_body.index("currentStamp == cachedStamp"), wd_body.index("sha256Hex(localData)"), rel)
            # exportAllSavesZip uses streaming SaveZip.StreamEntry (.file) instead of loading all files into RAM.
            exp_idx = src.index("static func exportAllSavesZip(")
            imp_idx = src.index("static func importAllSavesZip(")
            exp_body = src[exp_idx:imp_idx]
            self.assertIn("var entries: [SaveZip.StreamEntry] = []", exp_body, rel)
            self.assertIn("source: .file(child, expectedSize: fileSize)", exp_body, rel)
            self.assertNotIn("Data(contentsOf: child)", exp_body, rel)

    def test_6_main_thread_io_removed_and_game_artwork_downsampling(self) -> None:
        # 1. SaveManagerView (iOS & macOS) moves config resolution, list/backups/conflicts, and backup dates off main thread.
        for rel in ("ios/App/SaveManagerView.swift", "macos/Shared/SaveManagerView.swift"):
            src = (REPO / rel).read_text(encoding="utf-8")
            self.assertNotIn("private var resolvedBootEntry:", src, rel)
            self.assertNotIn("private var saveFolderName:", src, rel)
            self.assertNotIn("private var ainPath:", src, rel)
            self.assertNotIn("private func backupTime(", src, rel)
            self.assertNotIn(".onAppear { refresh() }", src, rel)
            self.assertIn("private func refreshAsync() async", src, rel)
            self.assertIn("Task.detached(priority: .userInitiated)", src, rel)
            self.assertIn(".task { await refreshAsync() }", src, rel)
            self.assertIn("MacEngineTool.ExportPCSession", src, rel)

        # 2. HubToolsView (iOS & macOS) loads licenses and license text off main thread & avoids double cache scan.
        for rel in ("ios/App/HubToolsView.swift", "macos/Shared/HubToolsView.swift"):
            src = (REPO / rel).read_text(encoding="utf-8")
            self.assertNotIn("private var entries: [LicenseEntry] {", src, rel)
            self.assertIn("@State private var entries: [LicenseEntry]?", src, rel)
            self.assertIn("private struct HubToolFileTextView: View", src, rel)
            self.assertIn("Self.loadEntries(in: directory)", src, rel)
            self.assertIn("let routinePaths = Set(routineTargets.map", src, rel)

        # 3. GameArtwork (iOS & macOS) downsamples via ImageIO off main thread without preparingForDisplay on full bitmaps.
        for rel in ("ios/App/GameArtwork.swift", "macos/Shared/GameArtwork.swift"):
            src = (REPO / rel).read_text(encoding="utf-8")
            self.assertIn("import ImageIO", src, rel)
            self.assertIn("CGImageSourceCreateWithURL", src, rel)
            self.assertIn("CGImageSourceCreateThumbnailAtIndex", src, rel)
            self.assertIn("kCGImageSourceShouldCache: false", src, rel)
            self.assertIn("kCGImageSourceCreateThumbnailFromImageAlways: true", src, rel)
            self.assertIn("kCGImageSourceShouldCacheImmediately: true", src, rel)
            self.assertIn("kCGImageSourceThumbnailMaxPixelSize", src, rel)
            self.assertIn("@Environment(\\.displayScale)", src, rel)
            self.assertNotIn("preparingForDisplay()", src, rel)
            self.assertIn("downsampleCGImage(", src, rel)

        # 4. macOS hides touch-only UI cleanly with #if !os(macOS) without dangling/double dividers.
        mac_settings = (REPO / "macos/Shared/HubSettingsView.swift").read_text(encoding="utf-8")
        self.assertRegex(
            mac_settings,
            r"#if !os\(macOS\)\s+NavigationLink \{ TouchControlsGuideView[^\n]+\n[^\n]+触屏操作说明[^\n]+\n\s+\}\s+#endif",
        )
        self.assertRegex(
            mac_settings,
            r'#if !os\(macOS\)\s+Toggle\(padText\("Long Press to Skip \(Hold Ctrl\)"\), isOn: \$longPressCtrl\)\s+#endif',
        )
        self.assertIn('HubActionLabel(title: "手柄设置", symbol: "gamecontroller")', mac_settings)

        mac_detail = (REPO / "macos/Shared/GameDetailView.swift").read_text(encoding="utf-8")
        self.assertRegex(
            mac_detail,
            r'#if !os\(macOS\)\s+Divider\(\)\s+action\("触屏操作说明", "hand\.tap", \.touchGuide\)\s+#endif',
        )
        # Ensure upscalingActionRow is not followed directly by an unconditional Divider before conditional rows.
        card_start = mac_detail.index("upscalingActionRow(for: active)")
        card_block = mac_detail[card_start : card_start + 500]
        self.assertNotIn("upscalingActionRow(for: active)\n                        Divider()", card_block)

    def test_7_port_pages_zero_drift_strings_parity_and_syntax_balance(self) -> None:
        # 1. port-pages.py produces zero drift.
        before = {p.name: p.read_bytes() for p in (REPO / "macos/Shared").glob("*.swift")}
        subprocess.run([sys.executable, str(REPO / "macos/Scripts/port-pages.py")], cwd=REPO, check=True)
        after = {p.name: p.read_bytes() for p in (REPO / "macos/Shared").glob("*.swift")}
        self.assertEqual(before, after, "macos/Shared/*.swift drifted from port-pages.py")

        # 2. All 4 MacOS.strings locales have 100% key parity with each other and cover every call site.
        call_keys: set[str] = set()
        for directory in ("App", "Shared"):
            for swift in (REPO / "macos" / directory).glob("*.swift"):
                call_keys.update(re.findall(r'mac(?:Localized|Text)\("([^"\n]*)"', swift.read_text(encoding="utf-8")))
        tables: dict[str, set[str]] = {}
        for lang in ("en", "ja", "zh-Hans", "zh-Hant"):
            path = REPO / "macos/Resources" / f"{lang}.lproj/MacOS.strings"
            parsed = _parse_strings_file(path)
            tables[lang] = set(parsed.keys())
            missing = call_keys - tables[lang]
            self.assertFalse(missing, f"Missing MacOS.strings keys in {lang}: {missing}")
        self.assertEqual(tables["en"], tables["ja"])
        self.assertEqual(tables["en"], tables["zh-Hans"])
        self.assertEqual(tables["en"], tables["zh-Hant"])

        # 3. Balanced delimiters & #if/#endif across all edited Swift files.
        swift_files = [
            "macos/App/MacGameBundle.swift",
            "macos/App/MacCompatibility.swift",
            "ios/App/HubLanguage.swift",
            "ios/App/SaveZip.swift",
            "ios/App/SaveSync.swift",
            "ios/App/SaveManagerView.swift",
            "ios/App/HubToolsView.swift",
            "ios/App/GameArtwork.swift",
            "macos/Shared/SaveSync.swift",
            "macos/Shared/SaveManagerView.swift",
            "macos/Shared/HubToolsView.swift",
            "macos/Shared/GameArtwork.swift",
            "macos/Shared/HubSettingsView.swift",
            "macos/Shared/GameDetailView.swift",
        ]
        for rel in swift_files:
            raw = (REPO / rel).read_text(encoding="utf-8")
            stripped = _strip_swift_comments_and_strings(raw)
            self.assertEqual(stripped.count("{"), stripped.count("}"), f"Unbalanced braces in {rel}")
            self.assertEqual(stripped.count("("), stripped.count(")"), f"Unbalanced parens in {rel}")
            self.assertEqual(stripped.count("["), stripped.count("]"), f"Unbalanced brackets in {rel}")
            if_count = len(re.findall(r"^\s*#if\b", raw, re.MULTILINE))
            endif_count = len(re.findall(r"^\s*#endif\b", raw, re.MULTILINE))
            self.assertEqual(if_count, endif_count, f"Unbalanced #if/#endif in {rel}")


if __name__ == "__main__":
    unittest.main()
