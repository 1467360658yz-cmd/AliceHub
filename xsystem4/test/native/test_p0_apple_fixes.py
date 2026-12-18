"""Batch 2 P0 regression tests for Apple (macOS & iOS) fixes:
1. Bundled XSYSTEM35_FONT_MINCHO (fonts/HanaMinA.ttf) on macOS & iOS instead of deleted mincho.ttf.
2. iOS System 3.5 modifier ID fallback (resolvedCatalogID ?? artworkKey ?? id).
3. Thread-local newlocale/uselocale/freelocale in ios/App/ArchiveBridge.c (no process-wide setlocale).
4. Deadlock-free cmake/macos/game_audio.c + autoreleasepool & non-spinning cmake/macos/game_visibility.m.
5. macOS AliceHubGitCommit Info.plist/project defaults, arch-aware UpdateCheck + store.000.moe endpoints,
   re-enabled macOS update UI, MacOS.strings coverage, and port-pages.py reproducibility.
"""
from __future__ import annotations

import json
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


AUDIO_TOOLBOX_STUB = r"""
#ifndef MOCK_AUDIOTOOLBOX_H
#define MOCK_AUDIOTOOLBOX_H
#include <stdint.h>

typedef struct OpaqueAudioQueue *AudioQueueRef;
typedef int32_t OSStatus;
typedef struct AudioTimeStamp AudioTimeStamp;

enum {
    noErr = 0,
    kAudio_ParamError = -50,
    kAudioQueueErr_DisposalPending = -66685,
    kAudioQueueErr_CannotStart = -66681,
    kAudioQueueErr_InvalidDevice = -66680,
    kAudioQueueErr_InvalidRunState = -66678,
    kAudioQueueErr_QueueInvalidated = -66671,
};

OSStatus AudioQueuePause(AudioQueueRef inAQ);
OSStatus AudioQueueStart(AudioQueueRef inAQ, const AudioTimeStamp *inStartTime);
#endif
"""

GAME_AUDIO_HARNESS = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <AudioToolbox/AudioToolbox.h>
#include "game_audio.h"

void alicehub_audio_queue_opened(AudioQueueRef queue);
void alicehub_audio_queue_closed(AudioQueueRef queue);

static OSStatus g_pause_status = noErr;
static OSStatus g_start_status = noErr;
static int g_pause_calls = 0;
static int g_start_calls = 0;
static AudioQueueRef g_last_paused = NULL;
static AudioQueueRef g_last_started = NULL;
static AudioQueueRef g_close_on_pause_target = NULL;
static AudioQueueRef g_close_on_start_target = NULL;
static bool g_resume_during_pause = false;

OSStatus AudioQueuePause(AudioQueueRef inAQ)
{
    g_pause_calls++;
    g_last_paused = inAQ;
    if (g_close_on_pause_target) {
        AudioQueueRef target = g_close_on_pause_target;
        g_close_on_pause_target = NULL;
        /* Re-entrant callback into alicehub_audio_queue_closed MUST NOT deadlock! */
        alicehub_audio_queue_closed(target);
    }
    if (g_resume_during_pause) {
        g_resume_during_pause = false;
        /* Simulate concurrent resume racing with queue open while suspended. */
        (void)alicehub_audio_set_suspended(false);
    }
    return g_pause_status;
}

OSStatus AudioQueueStart(AudioQueueRef inAQ, const AudioTimeStamp *inStartTime)
{
    (void)inStartTime;
    g_start_calls++;
    g_last_started = inAQ;
    if (g_close_on_start_target) {
        AudioQueueRef target = g_close_on_start_target;
        g_close_on_start_target = NULL;
        alicehub_audio_queue_closed(target);
    }
    return g_start_status;
}

static AudioQueueRef fake_queue(uintptr_t id)
{
    return (AudioQueueRef)(id * 0x100);
}

int main(void)
{
    /* 1. Basic open -> suspend -> resume -> close */
    AudioQueueRef q1 = fake_queue(1);
    alicehub_audio_queue_opened(q1);
    assert(alicehub_audio_set_suspended(true));
    assert(g_pause_calls == 1 && g_last_paused == q1);
    assert(alicehub_audio_set_suspended(false));
    assert(g_start_calls == 1 && g_last_started == q1);

    /* 2. Re-entrant close of SAME queue during AudioQueuePause: must NOT deadlock */
    g_pause_calls = 0;
    g_close_on_pause_target = q1;
    assert(alicehub_audio_set_suspended(true));
    assert(g_pause_calls == 1);

    /* 3. Re-entrant close of SIBLING queue during AudioQueuePause: sibling is skipped cleanly */
    assert(alicehub_audio_set_suspended(false));
    AudioQueueRef q2 = fake_queue(2);
    AudioQueueRef q3 = fake_queue(3);
    alicehub_audio_queue_opened(q2);
    alicehub_audio_queue_opened(q3);
    g_pause_calls = 0;
    g_close_on_pause_target = q3;
    assert(alicehub_audio_set_suspended(true));
    assert(g_pause_calls == 1 && g_last_paused == q2);

    /* 4. Re-entrant close during alicehub_audio_queue_opened while suspended: must NOT deadlock */
    AudioQueueRef q4 = fake_queue(4);
    g_pause_calls = 0;
    g_close_on_pause_target = q4;
    alicehub_audio_queue_opened(q4);
    assert(g_pause_calls == 1 && g_last_paused == q4);

    /* 5. Concurrent resume racing with queue open while suspended restores playback */
    AudioQueueRef q5 = fake_queue(5);
    g_pause_calls = 0;
    g_start_calls = 0;
    g_resume_during_pause = true;
    alicehub_audio_queue_opened(q5);
    assert(g_pause_calls == 1);
    assert(g_start_calls >= 1);
    alicehub_audio_queue_closed(q2);
    alicehub_audio_queue_closed(q5);

    /* 6. Non-fatal CoreAudio status codes (device removed / invalid run state / disposed) */
    AudioQueueRef q6 = fake_queue(6);
    alicehub_audio_queue_opened(q6);
    OSStatus nonfatal[] = {
        kAudioQueueErr_InvalidRunState,
        kAudioQueueErr_InvalidDevice,
        kAudioQueueErr_CannotStart,
        kAudioQueueErr_DisposalPending,
        kAudioQueueErr_QueueInvalidated,
        kAudio_ParamError,
    };
    for (size_t i = 0; i < sizeof(nonfatal) / sizeof(nonfatal[0]); i++) {
        g_pause_status = nonfatal[i];
        g_start_status = nonfatal[i];
        assert(alicehub_audio_set_suspended(true));
        assert(alicehub_audio_set_suspended(false));
    }
    /* Unexpected status still reports false (non-fatal handling is targeted) */
    g_pause_status = -12345;
    assert(!alicehub_audio_set_suspended(true));
    g_pause_status = noErr;
    g_start_status = noErr;
    assert(alicehub_audio_set_suspended(false));
    alicehub_audio_queue_closed(q6);

    /* 7. Overflow (> 16 simultaneous queues) + mixed close + promotion + zero leaks */
    AudioQueueRef many[24];
    for (int i = 0; i < 24; i++) {
        many[i] = fake_queue((uintptr_t)(100 + i));
        alicehub_audio_queue_opened(many[i]);
    }
    g_pause_calls = 0;
    assert(alicehub_audio_set_suspended(true));
    assert(g_pause_calls == 24);
    /* Close half from the inline range so overflow nodes promote cleanly */
    for (int i = 0; i < 12; i++) {
        alicehub_audio_queue_closed(many[i]);
    }
    g_start_calls = 0;
    assert(alicehub_audio_set_suspended(false));
    assert(g_start_calls == 12);
    for (int i = 12; i < 24; i++) {
        alicehub_audio_queue_closed(many[i]);
    }
    g_pause_calls = 0;
    assert(alicehub_audio_set_suspended(true));
    assert(g_pause_calls == 0);
    assert(alicehub_audio_set_suspended(false));

    /* 8. NULL queue is safely ignored */
    alicehub_audio_queue_opened(NULL);
    alicehub_audio_queue_closed(NULL);

    return 0;
}
"""

ARCHIVE_BRIDGE_HARNESS = r"""
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <locale.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "ArchiveBridge.h"

struct ctx {
    const char *out_dir;
    int seen;
};

static char *on_entry(void *opaque, const uint8_t *raw, size_t size, int64_t entry_size)
{
    (void)entry_size;
    struct ctx *c = (struct ctx *)opaque;
    c->seen++;
    char name[256];
    size_t n = size < sizeof(name) - 1 ? size : sizeof(name) - 1;
    memcpy(name, raw, n);
    name[n] = '\0';
    for (size_t i = 0; i < n; i++) {
        if (name[i] == '/') name[i] = '_';
    }
    size_t cap = strlen(c->out_dir) + 1 + n + 1;
    char *dst = malloc(cap);
    assert(dst != NULL);
    snprintf(dst, cap, "%s/%s", c->out_dir, name);
    return dst;
}

static int on_progress(void *opaque, int64_t bytes)
{
    (void)opaque;
    (void)bytes;
    return 0;
}

struct worker_arg {
    const char *zip_path;
    const char *out_dir;
    int count;
};

static void *worker_main(void *arg)
{
    struct worker_arg *w = (struct worker_arg *)arg;
    locale_t c_loc = newlocale(LC_CTYPE_MASK, "C", (locale_t)0);
    assert(c_loc != (locale_t)0);
    locale_t orig = uselocale(c_loc);
    struct ctx c = { .out_dir = w->out_dir, .seen = 0 };
    char err[256] = {0};
    w->count = ah_archive_extract(w->zip_path, on_entry, on_progress, &c, err, sizeof(err));
    /* Thread-local locale MUST be restored to c_loc after ah_archive_extract returns! */
    assert(uselocale((locale_t)0) == c_loc);

    /* Error path (missing file) MUST also restore thread-local locale */
    char err2[256] = {0};
    int bad = ah_archive_extract("/nonexistent/archive.zip", on_entry, on_progress, &c, err2, sizeof(err2));
    assert(bad < 0);
    assert(uselocale((locale_t)0) == c_loc);

    uselocale(orig);
    freelocale(c_loc);
    return NULL;
}

int main(int argc, char **argv)
{
    assert(argc == 4);
    assert(setlocale(LC_CTYPE, "C") != NULL);
    const char *before = setlocale(LC_CTYPE, NULL);
    assert(before != NULL && strcmp(before, "C") == 0);

    struct worker_arg w1 = { .zip_path = argv[1], .out_dir = argv[2], .count = -1 };
    struct worker_arg w2 = { .zip_path = argv[1], .out_dir = argv[3], .count = -1 };
    pthread_t t1, t2;
    assert(pthread_create(&t1, NULL, worker_main, &w1) == 0);
    assert(pthread_create(&t2, NULL, worker_main, &w2) == 0);
    assert(pthread_join(t1, NULL) == 0);
    assert(pthread_join(t2, NULL) == 0);

    assert(w1.count == 2);
    assert(w2.count == 2);

    /* Process-wide LC_CTYPE must remain untouched ("C")! */
    const char *after = setlocale(LC_CTYPE, NULL);
    assert(after != NULL && strcmp(after, "C") == 0);
    return 0;
}
"""


class P0AppleFixesTests(unittest.TestCase):
    def test_1_xsystem35_mincho_font_exists_on_macos_and_ios(self) -> None:
        mac_lib = (REPO / "macos/App/MacLibrary.swift").read_text(encoding="utf-8")
        self.assertNotIn("mincho.ttf", mac_lib)
        self.assertIn('env[prefix + "_FONT_MINCHO"] = resources.appendingPathComponent("fonts/HanaMinA.ttf").path', mac_lib)
        self.assertTrue((REPO / "xsystem4/fonts/HanaMinA.ttf").is_file())

        ios_lib = (REPO / "ios/App/GameLibrary.swift").read_text(encoding="utf-8")
        self.assertNotIn("mincho.ttf", ios_lib)
        self.assertIn(
            'setenv("XSYSTEM35_FONT_MINCHO", resources.appendingPathComponent("fonts/HanaMinA.ttf").path, 1)',
            ios_lib,
        )
        # Verify ios/project.yml bundles ../xsystem4/fonts (which contains HanaMinA.ttf)
        ios_proj = (REPO / "ios/project.yml").read_text(encoding="utf-8")
        self.assertIn("../xsystem4/fonts", ios_proj)
        self.assertNotIn("mincho.ttf", ios_proj)

    def test_2_ios_system35_modifier_id_fallback_matches_system3_and_macos(self) -> None:
        ios_lib = (REPO / "ios/App/GameLibrary.swift").read_text(encoding="utf-8")
        launch_idx = ios_lib.rindex("func launch(_ game: Game)")
        s35_idx = ios_lib.index("case .system3:", launch_idx)
        s4_idx = ios_lib.index("case .system4:", s35_idx)
        s35_block = ios_lib[s35_idx:s4_idx]
        self.assertIn(
            "let modifierGameID = Self.resolvedCatalogID(for: game) ?? game.artworkKey ?? game.id",
            s35_block,
        )
        mac_lib = (REPO / "macos/App/MacLibrary.swift").read_text(encoding="utf-8")
        self.assertIn("GameLibrary.catalogIDResolver?(game) ?? game.artworkKey ?? game.id", mac_lib)

    def test_3_archive_bridge_uses_thread_local_locale_and_compiles_cleanly(self) -> None:
        src = (REPO / "ios/App/ArchiveBridge.c").read_text(encoding="utf-8")
        self.assertNotIn("setlocale(", src)
        self.assertNotIn("pthread_once", src)
        self.assertIn("newlocale(LC_CTYPE_MASK", src)
        self.assertIn("uselocale(", src)
        self.assertIn("freelocale(", src)

        if not shutil.which("pkg-config") or subprocess.run(["pkg-config", "--exists", "libarchive"]).returncode != 0:
            self.skipTest("libarchive development headers required for native compile check")
        flags = subprocess.check_output(["pkg-config", "--cflags", "--libs", "libarchive"], text=True).split()

        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            sample_zip = tmp_path / "sample.zip"
            with zipfile.ZipFile(sample_zip, "w") as zf:
                zf.writestr("hello.txt", "world")
                zf.writestr("日本語_中文.txt", "utf8-content")
            out1 = tmp_path / "out1"
            out2 = tmp_path / "out2"
            out1.mkdir()
            out2.mkdir()
            harness = tmp_path / "test_archive_bridge.c"
            binary = tmp_path / "test_archive_bridge"
            harness.write_text(ARCHIVE_BRIDGE_HARNESS, encoding="utf-8")
            subprocess.run(
                [
                    "cc",
                    "-std=gnu11",
                    "-Wall",
                    "-Wextra",
                    "-Werror",
                    "-I" + str(REPO / "ios/App"),
                    str(harness),
                    str(REPO / "ios/App/ArchiveBridge.c"),
                    "-o",
                    str(binary),
                    *flags,
                    "-lpthread",
                ],
                check=True,
            )
            subprocess.run([str(binary), str(sample_zip), str(out1), str(out2)], check=True, timeout=15)
            self.assertEqual((out1 / "hello.txt").read_text(encoding="utf-8"), "world")
            self.assertEqual((out2 / "日本語_中文.txt").read_text(encoding="utf-8"), "utf8-content")

    def test_4_game_audio_deadlock_free_and_game_visibility_no_spin(self) -> None:
        # Compile and run cmake/macos/game_audio.c against a mock AudioToolbox header.
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            inc_dir = tmp_path / "AudioToolbox"
            inc_dir.mkdir()
            (inc_dir / "AudioToolbox.h").write_text(AUDIO_TOOLBOX_STUB, encoding="utf-8")
            harness = tmp_path / "test_game_audio.c"
            binary = tmp_path / "test_game_audio"
            harness.write_text(GAME_AUDIO_HARNESS, encoding="utf-8")
            subprocess.run(
                [
                    "cc",
                    "-std=gnu11",
                    "-Wall",
                    "-Wextra",
                    "-Werror",
                    "-I" + str(tmp_path),
                    "-I" + str(REPO / "cmake/macos"),
                    str(harness),
                    str(REPO / "cmake/macos/game_audio.c"),
                    "-o",
                    str(binary),
                    "-lpthread",
                ],
                check=True,
            )
            subprocess.run([str(binary)], check=True, timeout=10)

        # Verify game_audio.c has no permanent tracking_failed latch.
        audio_src = (REPO / "cmake/macos/game_audio.c").read_text(encoding="utf-8")
        self.assertNotIn("tracking_failed", audio_src)

        # Verify game_visibility.m wraps constructor in @autoreleasepool and never aborts hide/show/ack on audio error.
        vis_src = (REPO / "cmake/macos/game_visibility.m").read_text(encoding="utf-8")
        self.assertRegex(
            vis_src,
            r"__attribute__\(\(constructor\)\)\s+static\s+void\s+AliceHubVisibilityStart\(void\)\s*\{\s*@autoreleasepool\s*\{",
        )
        self.assertNotIn("if (!alicehub_audio_set_suspended(", vis_src)
        self.assertIn("(void)alicehub_audio_set_suspended(true);", vis_src)
        self.assertIn("(void)alicehub_audio_set_suspended(false);", vis_src)
        self.assertIn("[NSApp hide:nil];", vis_src)
        self.assertIn("[NSApp unhideWithoutActivation];", vis_src)
        # Ensure stat snapshot is updated outside the ack-write success guard so failed writes don't spin.
        ack_block = vis_src[vis_src.index("writeToFile:ackPath") :]
        self.assertRegex(ack_block, r"lastAcked\s*=\s*request;\s*\}\s*//[^\n]*\n\s*//[^\n]*\n\s*lastIno\s*=\s*snapIno;")

    def test_5_macos_update_check_info_plist_and_adapters(self) -> None:
        # 1. Info.plist, project.yml, and project.pbxproj define AliceHubGitCommit / ALICEHUB_GIT_COMMIT.
        plist = plistlib.loads((REPO / "macos/App/Info.plist").read_bytes())
        self.assertEqual(plist.get("AliceHubGitCommit"), "$(ALICEHUB_GIT_COMMIT)")

        proj_yml = json.loads((REPO / "macos/project.yml").read_text(encoding="utf-8"))
        self.assertEqual(proj_yml["settings"]["base"].get("ALICEHUB_GIT_COMMIT"), "")

        pbxproj = (REPO / "macos/AliceHub.xcodeproj/project.pbxproj").read_text(encoding="utf-8")
        self.assertEqual(pbxproj.count('ALICEHUB_GIT_COMMIT = "";'), 2)

        # 2. UpdateCheck.swift handles macOS arm64 & x86_64 assets/endpoints while preserving iOS .ipa/AltStore.
        upd = (REPO / "ios/App/UpdateCheck.swift").read_text(encoding="utf-8")
        self.assertIn("#if os(macOS) && !ALICEHUB_IOS_TESTS", upd)
        self.assertIn("#if arch(x86_64)", upd)
        self.assertIn('"-macos-x86_64.zip"', upd)
        self.assertIn('"-macos-arm64.zip"', upd)
        self.assertIn("https://store.000.moe/macos-intel/latest.json", upd)
        self.assertIn("https://store.000.moe/macos/latest.json", upd)
        # iOS paths untouched
        self.assertIn("https://store.000.moe/altstore/source.json", upd)
        self.assertIn("static func parseAltStoreSource(", upd)
        self.assertIn("static func mergeAltStoreMirror(", upd)
        self.assertIn('".ipa"', upd)

        # 3. MacCompatibility.swift HubUpdateSheet links to release.releaseURL & download URL (not stale Xcode-only text).
        compat = (REPO / "macos/App/MacCompatibility.swift").read_text(encoding="utf-8")
        self.assertIn("release.releaseURL", compat)
        self.assertIn("release.ipaURLs.first", compat)
        self.assertNotIn("Xcode 原始碼更新", compat)

        # 4. macOS Shared views re-enable update check toggle/button and startup check.
        settings_swift = (REPO / "macos/Shared/HubSettingsView.swift").read_text(encoding="utf-8")
        launcher_swift = (REPO / "macos/Shared/LauncherView.swift").read_text(encoding="utf-8")
        self.assertIn('Toggle("检查更新", isOn: $checkForUpdates)', settings_swift)
        self.assertIn("checkUpdateNow()", settings_swift)
        self.assertIn("await UpdateCheck.checkForUpdate()", launcher_swift)

        # 5. All 4 MacOS.strings have valid syntax, no duplicate keys, and cover every macLocalized/macText call site.
        keys: set[str] = set()
        for directory in ("App", "Shared"):
            for swift in (REPO / "macos" / directory).glob("*.swift"):
                keys.update(re.findall(r'mac(?:Localized|Text)\("([^"\n]*)"', swift.read_text(encoding="utf-8")))
        line_re = re.compile(r'^"((?:[^"\\]|\\.)*)"\s*=\s*"((?:[^"\\]|\\.)*)"\s*;$')
        for lang in ("en", "ja", "zh-Hans", "zh-Hant"):
            path = REPO / "macos/Resources" / f"{lang}.lproj/MacOS.strings"
            seen: set[str] = set()
            for lineno, raw_line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
                stripped = raw_line.strip()
                if not stripped:
                    continue
                m = line_re.match(stripped)
                self.assertIsNotNone(m, f"Invalid .strings syntax in {path}:{lineno}: {raw_line!r}")
                k = m.group(1)
                self.assertNotIn(k, seen, f"Duplicate key {k!r} in {path}:{lineno}")
                seen.add(k)
            table = _parse_strings_file(path)
            missing = keys - set(table.keys())
            self.assertFalse(missing, f"Missing MacOS.strings keys in {lang}: {missing}")

        # 6. port-pages.py produces zero diff on macos/Shared/*.swift.
        before = {p.name: p.read_bytes() for p in (REPO / "macos/Shared").glob("*.swift")}
        subprocess.run([sys.executable, str(REPO / "macos/Scripts/port-pages.py")], cwd=REPO, check=True)
        after = {p.name: p.read_bytes() for p in (REPO / "macos/Shared").glob("*.swift")}
        self.assertEqual(before, after, "macos/Shared/*.swift drifted from port-pages.py output")


if __name__ == "__main__":
    unittest.main()
