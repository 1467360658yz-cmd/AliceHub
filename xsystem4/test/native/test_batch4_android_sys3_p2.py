#!/usr/bin/env python3
"""Native ASan/UBSan & static regression tests for Batch 4 Track 3:
1. AndroidManifest.xml dead USB_DEVICE_ATTACHED removal (keeping usb.host uses-feature) &
   build.gradle enableV1Signing=false (V2/V3 enabled, minSdkVersion 26).
2. FontSettings live-synced adjustment strings across values, values-zh, values-ja.
3. System 3 Android live upscaler hot-reload JNI bridge (ags_mark_textures_lost + wake_idle)
   and Kotlin live-reload wiring.
4. archive_jni/archive_jni.c O(1) power-of-2 FNV-1a hardlink hash table (growth, duplicate
   overwrite freeing old path, 7zip exclusion, large tar stress test under ASan/UBSan).
5. cmake/system3/platform.cpp thread-safe & session-restart-safe PR_SET_TIMERSLACK
   (per-thread TLS dedup, engine TID guard, cross-thread background/foreground sync,
   epoch force-reapply, and new-thread session restart under ASan/UBSan).
"""
import io
import os
from pathlib import Path
import re
import shutil
import subprocess
import tarfile
import tempfile
import time
import unittest
import xml.etree.ElementTree as ET

REPO_ROOT = Path(__file__).resolve().parents[3]
ANDROID_APP = REPO_ROOT / "project" / "app"
SYS3_DIR = REPO_ROOT / "cmake" / "system3"
ARCHIVE_JNI_DIR = REPO_ROOT / "archive_jni"

_ANDROID_NS = "{http://schemas.android.com/apk/res/android}"

_MOCK_JNI_H = """\
#pragma once
#include <stdint.h>
typedef uint8_t jboolean;
typedef int8_t jbyte;
typedef int32_t jint;
typedef int64_t jlong;
typedef int32_t jsize;
typedef float jfloat;
typedef void* jobject;
typedef jobject jclass;
typedef jobject jstring;
typedef jobject jbyteArray;
typedef void* jmethodID;
#define JNI_TRUE 1
#define JNI_FALSE 0
#define JNI_OK 0
#define JNI_EDETACHED (-2)
#define JNI_VERSION_1_6 0x00010006
#define JNIEXPORT
#define JNICALL
#ifdef __cplusplus
struct JNIEnv {
    jsize GetArrayLength(jbyteArray) { return 0; }
    void GetByteArrayRegion(jbyteArray, jsize, jsize, jbyte*) {}
    jbyteArray NewByteArray(jsize) { return nullptr; }
    void SetByteArrayRegion(jbyteArray, jsize, jsize, const jbyte*) {}
    jobject CallStaticObjectMethod(jclass, jmethodID, ...) { return nullptr; }
    void CallStaticVoidMethod(jclass, jmethodID, ...) {}
    jboolean ExceptionCheck() { return 0; }
    void ExceptionClear() {}
    void DeleteLocalRef(jobject) {}
    jint GetJavaVM(struct JavaVM**) { return 0; }
    jobject NewGlobalRef(jobject) { return nullptr; }
    jmethodID GetStaticMethodID(jclass, const char*, const char*) { return nullptr; }
    const char* GetStringUTFChars(jstring, jboolean*) { return ""; }
    void ReleaseStringUTFChars(jstring, const char*) {}
    jstring NewStringUTF(const char*) { return nullptr; }
};
struct JavaVM {
    jint GetEnv(void**, jint) { return 0; }
    jint AttachCurrentThread(JNIEnv**, void*) { return 0; }
    jint DetachCurrentThread() { return 0; }
};
#else
struct JNINativeInterface_;
typedef const struct JNINativeInterface_* JNIEnv;
struct JNIInvokeInterface_;
typedef const struct JNIInvokeInterface_* JavaVM;
struct JNINativeInterface_ {
    jsize (*GetArrayLength)(JNIEnv*, jbyteArray);
    void (*GetByteArrayRegion)(JNIEnv*, jbyteArray, jsize, jsize, jbyte*);
    jbyteArray (*NewByteArray)(JNIEnv*, jsize);
    void (*SetByteArrayRegion)(JNIEnv*, jbyteArray, jsize, jsize, const jbyte*);
    jobject (*CallStaticObjectMethod)(JNIEnv*, jclass, jmethodID, ...);
    void (*CallStaticVoidMethod)(JNIEnv*, jclass, jmethodID, ...);
    jboolean (*ExceptionCheck)(JNIEnv*);
    void (*ExceptionClear)(JNIEnv*);
    void (*DeleteLocalRef)(JNIEnv*, jobject);
    jint (*GetJavaVM)(JNIEnv*, JavaVM**);
    jobject (*NewGlobalRef)(JNIEnv*, jobject);
    jmethodID (*GetStaticMethodID)(JNIEnv*, jclass, const char*, const char*);
    const char* (*GetStringUTFChars)(JNIEnv*, jstring, jboolean*);
    void (*ReleaseStringUTFChars)(JNIEnv*, jstring, const char*);
    jstring (*NewStringUTF)(JNIEnv*, const char*);
};
struct JNIInvokeInterface_ {
    jint (*GetEnv)(JavaVM*, void**, jint);
    jint (*AttachCurrentThread)(JavaVM*, JNIEnv**, void*);
    jint (*DetachCurrentThread)(JavaVM*);
};
#endif
"""

_JAVA_EXTRACTOR = r'''
package io.github.kichikuou.xsystem4;
import java.io.*;
import java.lang.reflect.Field;
import java.nio.charset.StandardCharsets;

public class ArchiveExtractor {
    private static native int nativeExtractFd(int fd, Object callback);
    public static class Callback {
        private final File root;
        Callback(File root) throws IOException {
            this.root = root.getCanonicalFile();
        }
        public String onEntry(byte[] rawPath, long size) throws IOException {
            String name = new String(rawPath, StandardCharsets.UTF_8);
            File out = new File(root, name).getCanonicalFile();
            if (!out.getPath().startsWith(root.getPath() + File.separator))
                throw new IOException("Entry escapes extraction root");
            out.getParentFile().mkdirs();
            return out.getPath();
        }
        public void onProgress(long bytes) {}
    }
    public static void main(String[] args) throws Exception {
        System.load(args[0]);
        try (FileInputStream in = new FileInputStream(args[1])) {
            Field fd = FileDescriptor.class.getDeclaredField("fd");
            fd.setAccessible(true);
            int count = nativeExtractFd(fd.getInt(in.getFD()), new Callback(new File(args[2])));
            System.out.println("EXTRACTED " + count);
        }
    }
}
'''


def _pkg_flags(pkg: str, flag: str) -> list[str]:
    return subprocess.check_output(["pkg-config", flag, pkg], text=True).split()


def _run_env() -> dict[str, str]:
    env = os.environ.copy()
    opts = env.get("ASAN_OPTIONS", "")
    extra = "detect_leaks=0:halt_on_error=1:abort_on_error=1"
    env["ASAN_OPTIONS"] = f"{opts}:{extra}" if opts else extra
    env.setdefault("SDL_VIDEODRIVER", "dummy")
    env.setdefault("SDL_AUDIODRIVER", "dummy")
    return env


class Batch4AndroidSys3P2Test(unittest.TestCase):
    def test_android_manifest_usb_cleanup_and_gradle_v1_signing_disabled(self):
        manifest_path = ANDROID_APP / "src" / "main" / "AndroidManifest.xml"
        tree = ET.parse(manifest_path)
        root = tree.getroot()

        # Keep optional usb.host uses-feature at manifest level.
        usb_features = [
            el for el in root.findall("uses-feature")
            if el.attrib.get(f"{_ANDROID_NS}name") == "android.hardware.usb.host"
        ]
        self.assertEqual(len(usb_features), 1, "android.hardware.usb.host uses-feature must be kept")
        self.assertEqual(usb_features[0].attrib.get(f"{_ANDROID_NS}required"), "false")

        # Remove dead USB_DEVICE_ATTACHED intent-filter from unexported XSystem4Activity.
        app = root.find("application")
        self.assertIsNotNone(app)
        xs_act = None
        for act in app.findall("activity"):
            if act.attrib.get(f"{_ANDROID_NS}name") == "io.github.kichikuou.xsystem4.XSystem4Activity":
                xs_act = act
                break
        self.assertIsNotNone(xs_act)
        self.assertEqual(xs_act.attrib.get(f"{_ANDROID_NS}exported"), "false")
        actions = [
            action.attrib.get(f"{_ANDROID_NS}name")
            for filt in xs_act.findall("intent-filter")
            for action in filt.findall("action")
        ]
        self.assertNotIn("android.hardware.usb.action.USB_DEVICE_ATTACHED", actions)
        self.assertEqual(actions, [])

        # build.gradle disables V1 signing (minSdkVersion 26 >= 24) while keeping V2 & V3.
        gradle_text = (ANDROID_APP / "build.gradle").read_text(encoding="utf-8")
        self.assertIn("minSdkVersion 26", gradle_text)
        self.assertIn("enableV1Signing false", gradle_text)
        self.assertNotIn("enableV1Signing true", gradle_text)
        self.assertIn("enableV2Signing true", gradle_text)
        self.assertIn("enableV3Signing true", gradle_text)

    def test_font_settings_live_sync_strings_across_all_locales(self):
        target_keys = (
            "font_settings_saved_restart",
            "font_setting_size_applied",
            "font_setting_spacing_applied",
            "font_setting_line_spacing_applied",
        )
        formatted_keys = (
            "font_setting_size_applied",
            "font_setting_spacing_applied",
            "font_setting_line_spacing_applied",
        )
        for locale_dir in ("values", "values-zh", "values-ja"):
            path = ANDROID_APP / "src" / "main" / "res" / locale_dir / "strings.xml"
            root = ET.parse(path).getroot()
            strings = {el.attrib["name"]: (el.text or "") for el in root.findall("string")}
            for key in target_keys:
                self.assertIn(key, strings, f"Missing {key} in {locale_dir}")
                val = strings[key]
                self.assertNotIn("restart", val.lower(), f"{locale_dir}/{key} still says restart: {val}")
                self.assertNotIn("重启", val, f"{locale_dir}/{key} still says 重启: {val}")
                self.assertNotIn("再起動", val, f"{locale_dir}/{key} still says 再起動: {val}")
            for key in formatted_keys:
                self.assertIn("%1$d%%", strings[key], f"{locale_dir}/{key} must keep %1$d%% placeholder")
            # Font file change restart hint stays intact.
            self.assertIn("font_settings_restart_hint", strings)
            self.assertTrue(len(strings["font_settings_restart_hint"].strip()) > 0)

        activity_kt = (
            ANDROID_APP / "src" / "main" / "java" / "io" / "github" / "kichikuou" / "xsystem4" / "FontSettingsActivity.kt"
        ).read_text(encoding="utf-8")
        self.assertIn("if (isCurrentGameRunning())", activity_kt)
        self.assertIn("R.string.font_settings_restart_hint", activity_kt)

    def test_system3_android_native_reload_upscaler_and_kotlin_wiring(self):
        sdl_cflags = _pkg_flags("sdl2", "--cflags")
        sdl_libs = _pkg_flags("sdl2", "--libs")
        mock_ags_h = """\
#pragma once
class AGS {
public:
    bool save_screenshot(const char *) { return true; }
};
"""
        mock_nact_h = """\
#pragma once
#include <cstdint>
#include <SDL.h>
class AGS;
constexpr int MAX_VAR = 768;
constexpr int NACT_RESTART = -2;
struct GameId {
    enum Id { UNKNOWN = 0, RANCE41 = 1, RANCE42 = 2, GAKUEN_KING = 3 };
    Id game = UNKNOWN;
    bool is(Id id) const { return game == id; }
};
class NACT {
public:
    GameId game_id;
    AGS *ags = nullptr;
    uint16_t var[MAX_VAR] = {};
    int scenario_page = 0;
    int quit_code = 0;
    uint16_t get_var(int index) const { return var[index]; }
    void set_var(int index, uint16_t value) { var[index] = value; }
    int get_scenario_page() const { return scenario_page; }
    void quit(int code) { quit_code = code; }
};
"""
        harness = r"""
#include <atomic>
#include <cassert>
#include <cstdio>
#include <jni.h>

static std::atomic<int> g_mark_lost_calls{0};
static std::atomic<int> g_wake_idle_calls{0};

void ags_mark_textures_lost() {
    g_mark_lost_calls.fetch_add(1, std::memory_order_acq_rel);
}

extern "C" void alicehub_sys3_wake_idle(void) {
    g_wake_idle_calls.fetch_add(1, std::memory_order_acq_rel);
}

extern "C" JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeReloadUpscaler(
    JNIEnv *env, jclass clazz);

int main() {
    assert(g_mark_lost_calls.load() == 0);
    assert(g_wake_idle_calls.load() == 0);
    Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeReloadUpscaler(nullptr, nullptr);
    assert(g_mark_lost_calls.load() == 1);
    assert(g_wake_idle_calls.load() == 1);
    Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeReloadUpscaler(nullptr, nullptr);
    assert(g_mark_lost_calls.load() == 2);
    assert(g_wake_idle_calls.load() == 2);
    std::puts("OK");
    return 0;
}
"""
        with tempfile.TemporaryDirectory(prefix="batch4_sys3_upscale_") as tmp:
            tmp_path = Path(tmp)
            inc_dir = tmp_path / "inc"
            inc_dir.mkdir()
            (inc_dir / "jni.h").write_text(_MOCK_JNI_H, encoding="utf-8")
            (inc_dir / "ags.h").write_text(mock_ags_h, encoding="utf-8")
            (inc_dir / "nact.h").write_text(mock_nact_h, encoding="utf-8")
            harness_cpp = tmp_path / "harness.cpp"
            harness_cpp.write_text(harness, encoding="utf-8")
            exe = tmp_path / "test_sys3_upscale"
            cmd = [
                os.environ.get("CXX", "c++"),
                "-std=c++17",
                "-Wall",
                "-Wextra",
                "-Wno-unused-parameter",
                "-D__ANDROID__",
                "-fsanitize=address,undefined",
                "-fno-omit-frame-pointer",
                "-pthread",
                f"-I{inc_dir}",
                f"-I{SYS3_DIR}",
                *sdl_cflags,
                str(SYS3_DIR / "system3_modifier.cpp"),
                str(harness_cpp),
                *sdl_libs,
                "-pthread",
                "-o",
                str(exe),
            ]
            res = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(res.returncode, 0, f"compile failed:\n{res.stderr}")
            run = subprocess.run([str(exe)], capture_output=True, text=True, env=_run_env(), timeout=20)
            self.assertEqual(run.returncode, 0, f"run failed:\n{run.stdout}\n{run.stderr}")
            self.assertEqual(run.stdout.strip(), "OK")

        # Verify all Kotlin live-upscaling sites for System 3.
        kt_root = ANDROID_APP / "src" / "main" / "java" / "io" / "github" / "kichikuou" / "xsystem4"
        bridge_kt = (kt_root / "GameModifierBridge.kt").read_text(encoding="utf-8")
        m_reload = re.search(r"fun reloadUpscalerNative\(\)\s*\{[^}]+\}", bridge_kt)
        self.assertIsNotNone(m_reload)
        self.assertNotIn("loadedEngineIsSystem3", m_reload.group(0))

        xs_kt = (kt_root / "XSystem4Activity.kt").read_text(encoding="utf-8")
        self.assertRegex(xs_kt, r"fun supportsLiveUpscalingReload\(isLegacySystem3: Boolean\): Boolean =\s*true")
        self.assertGreaterEqual(xs_kt.count("reloadUpscalingFromConfig()"), 4)

        overlay_kt = (kt_root / "FloatingModifierOverlay.kt").read_text(encoding="utf-8")
        self.assertIn("val liveApply = xsAct?.supportsLiveUpscaling() ?: true", overlay_kt)

        upscale_act_kt = (kt_root / "GameUpscalingActivity.kt").read_text(encoding="utf-8")
        self.assertIn("val liveApply = true", upscale_act_kt)

        catalog_kt = (kt_root / "GameCatalog.kt").read_text(encoding="utf-8")
        self.assertNotIn("(isLegacySys3 && GameUpscalingConfig.parse(runningState.upscaling) != upscaling)", catalog_kt)

    def test_archive_jni_hash_table_semantics_and_large_tar_stress(self):
        # 1. Direct C ASan/UBSan test of the hash table & 7zip exclusion in archive_jni.c.
        archive_src = (ARCHIVE_JNI_DIR / "archive_jni.c").read_text(encoding="utf-8")
        self.assertIn("fmt_base != ARCHIVE_FORMAT_ZIP && fmt_base != ARCHIVE_FORMAT_7ZIP", archive_src)

        c_harness = r"""
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "archive_jni.c"

int main(void) {
    struct extracted_path_table tbl = {0};
    assert(extracted_table_find(&tbl, "missing") == NULL);

    /* Insert 2000 unique entries to exercise multiple power-of-2 growths (256 -> 512 -> 1024 -> 2048 -> 4096). */
    const int N = 2000;
    for (int i = 0; i < N; i++) {
        char kbuf[64], vbuf[96];
        snprintf(kbuf, sizeof(kbuf), "dir_%02d/file_%04d.dat", i % 17, i);
        snprintf(vbuf, sizeof(vbuf), "/tmp/out/dir_%02d/file_%04d.dat", i % 17, i);
        char *k = strdup(kbuf);
        char *v = strdup(vbuf);
        assert(k && v);
        assert(extracted_table_insert(&tbl, k, v) == 0);
        if (i == 0) {
            assert(tbl.bucket_count == 256);
        }
        /* Power-of-2 bucket count invariant. */
        assert((tbl.bucket_count & (tbl.bucket_count - 1)) == 0);
        /* Load factor stays <= 75% (count <= bucket_count * 3 / 4). */
        assert(tbl.count <= (tbl.bucket_count / 4) * 3);
    }
    assert(tbl.count == (size_t)N);
    assert(tbl.bucket_count == 4096);

    /* Duplicate key replacement must update path, free old path (checked by ASan), and keep count unchanged. */
    for (int i = 0; i < 200; i++) {
        char kbuf[64], vbuf[96];
        snprintf(kbuf, sizeof(kbuf), "dir_%02d/file_%04d.dat", i % 17, i);
        snprintf(vbuf, sizeof(vbuf), "/tmp/out/replaced_%04d.dat", i);
        assert(extracted_table_insert(&tbl, strdup(kbuf), strdup(vbuf)) == 0);
    }
    assert(tbl.count == (size_t)N);
    assert(tbl.bucket_count == 4096);

    for (int i = 0; i < N; i++) {
        char kbuf[64], expected[96];
        snprintf(kbuf, sizeof(kbuf), "dir_%02d/file_%04d.dat", i % 17, i);
        if (i < 200) {
            snprintf(expected, sizeof(expected), "/tmp/out/replaced_%04d.dat", i);
        } else {
            snprintf(expected, sizeof(expected), "/tmp/out/dir_%02d/file_%04d.dat", i % 17, i);
        }
        struct extracted_path *found = extracted_table_find(&tbl, kbuf);
        assert(found != NULL);
        assert(strcmp(found->path, expected) == 0);
    }
    assert(extracted_table_find(&tbl, "dir_00/nonexistent.dat") == NULL);

    extracted_table_free(&tbl);
    assert(tbl.buckets == NULL && tbl.bucket_count == 0 && tbl.count == 0);
    /* Double free is safe no-op. */
    extracted_table_free(&tbl);
    puts("OK");
    return 0;
}
"""
        java_home = Path(shutil.which("javac")).resolve().parents[1]
        with tempfile.TemporaryDirectory(prefix="batch4_archive_ht_") as tmp:
            tmp_path = Path(tmp)
            harness_c = tmp_path / "test_ht.c"
            harness_c.write_text(c_harness, encoding="utf-8")
            exe = tmp_path / "test_ht"
            cmd = [
                "cc",
                "-Wall",
                "-Wextra",
                "-Werror",
                "-fsanitize=address,undefined",
                "-fno-omit-frame-pointer",
                f"-I{ARCHIVE_JNI_DIR}",
                f"-I{java_home / 'include'}",
                f"-I{java_home / 'include/linux'}",
                str(harness_c),
                "-larchive",
                "-lpthread",
                "-o",
                str(exe),
            ]
            res = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(res.returncode, 0, f"compile failed:\n{res.stderr}")
            run = subprocess.run([str(exe)], capture_output=True, text=True, env=_run_env(), timeout=20)
            self.assertEqual(run.returncode, 0, f"run failed:\n{run.stdout}\n{run.stderr}")
            self.assertEqual(run.stdout.strip(), "OK")

            # 2. End-to-end JNI extraction stress test: 3000 files + 1500 hardlinks + chained + duplicate overwrite.
            so_path = tmp_path / "libarchive_jni.so"
            subprocess.run(
                [
                    "cc", "-shared", "-fPIC", "-Wall", "-Wextra", "-Werror",
                    f"-I{java_home / 'include'}", f"-I{java_home / 'include/linux'}",
                    str(ARCHIVE_JNI_DIR / "archive_jni.c"), "-larchive", "-lpthread",
                    "-o", str(so_path),
                ],
                check=True,
            )
            java_src = tmp_path / "ArchiveExtractor.java"
            java_src.write_text(_JAVA_EXTRACTOR, encoding="utf-8")
            subprocess.run(["javac", "-d", str(tmp_path), str(java_src)], check=True)

            tar_path = tmp_path / "stress.tar"
            out_dir = tmp_path / "out"
            out_dir.mkdir()
            num_files = 3000
            num_links = 1500
            with tarfile.open(tar_path, "w", format=tarfile.USTAR_FORMAT) as tar:
                for i in range(num_files):
                    data = f"payload-{i}".encode()
                    ti = tarfile.TarInfo(f"sub/f_{i:04d}.txt")
                    ti.size = len(data)
                    tar.addfile(ti, io.BytesIO(data))
                # Overwrite sub/f_0007.txt with updated content; subsequent hardlink must see the new content.
                updated = b"updated-payload-0007"
                ti_upd = tarfile.TarInfo("./sub/f_0007.txt")
                ti_upd.size = len(updated)
                tar.addfile(ti_upd, io.BytesIO(updated))
                for i in range(num_links):
                    idx = (i * 2) % num_files
                    ti = tarfile.TarInfo(f"links/l_{i:04d}.txt")
                    ti.type = tarfile.LNKTYPE
                    ti.linkname = f"./sub/f_{idx:04d}.txt"
                    tar.addfile(ti)
                # Link to overwritten entry + chained link.
                ti_ov = tarfile.TarInfo("links/overwritten_link.txt")
                ti_ov.type = tarfile.LNKTYPE
                ti_ov.linkname = "sub/f_0007.txt"
                tar.addfile(ti_ov)
                ti_ch = tarfile.TarInfo("links/chained_link.txt")
                ti_ch.type = tarfile.LNKTYPE
                ti_ch.linkname = "./links/overwritten_link.txt"
                tar.addfile(ti_ch)

            t0 = time.monotonic()
            jres = subprocess.run(
                [
                    "java", "--add-opens=java.base/java.io=ALL-UNNAMED",
                    "-cp", str(tmp_path),
                    "io.github.kichikuou.xsystem4.ArchiveExtractor",
                    str(so_path), str(tar_path), str(out_dir),
                ],
                capture_output=True, text=True, timeout=30,
            )
            elapsed = time.monotonic() - t0
            self.assertEqual(jres.returncode, 0, jres.stdout + jres.stderr)
            expected_total = num_files + 1 + num_links + 2
            self.assertIn(f"EXTRACTED {expected_total}", jres.stdout)
            self.assertLess(elapsed, 15.0, f"Hash-table extraction too slow: {elapsed:.2f}s")
            self.assertEqual((out_dir / "links" / "l_0000.txt").read_bytes(), b"payload-0")
            self.assertEqual((out_dir / "links" / "l_1499.txt").read_bytes(), b"payload-2998")
            self.assertEqual((out_dir / "links" / "overwritten_link.txt").read_bytes(), updated)
            self.assertEqual((out_dir / "links" / "chained_link.txt").read_bytes(), updated)

    def test_system3_timerslack_multithread_isolation_and_session_restart_under_asan(self):
        sdl_cflags = _pkg_flags("sdl2", "--cflags")
        sdl_libs = _pkg_flags("sdl2", "--libs")
        harness = r"""
#include <atomic>
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <mutex>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <thread>
#include <unistd.h>
#include <utility>
#include <vector>

static std::mutex g_spy_mu;
static std::vector<std::pair<long, unsigned long>> g_spy_calls;

static int spy_prctl(int option, ...) {
    va_list ap;
    va_start(ap, option);
    unsigned long arg2 = va_arg(ap, unsigned long);
    va_end(ap);
    if (option == PR_SET_TIMERSLACK) {
        long tid = static_cast<long>(syscall(SYS_gettid));
        std::lock_guard<std::mutex> lock(g_spy_mu);
        g_spy_calls.emplace_back(tid, arg2);
    }
    return 0;
}
#define prctl spy_prctl

extern "C" void system3_drain_stale_taps_after_wait(void) {}
#include "platform.cpp"

static std::vector<std::pair<long, unsigned long>> snapshot_calls() {
    std::lock_guard<std::mutex> lock(g_spy_mu);
    return g_spy_calls;
}

int main() {
    assert(SDL_Init(SDL_INIT_EVENTS) == 0);
    const long ui_tid = static_cast<long>(syscall(SYS_gettid));

    /* Session 1: engine thread T1 registers via alicehub_sys3_create_android_renderer. */
    std::mutex step_mu;
    std::condition_variable step_cv;
    int step = 0;
    long t1_tid = 0;

    std::thread t1([&] {
        t1_tid = static_cast<long>(syscall(SYS_gettid));
        (void)alicehub_sys3_create_android_renderer(nullptr);
        /* Repeat active mode -> per-thread dedup avoids redundant prctl. */
        alicehub_sys3_set_timerslack_mode(0);
        {
            std::lock_guard<std::mutex> lk(step_mu);
            step = 1;
        }
        step_cv.notify_all();

        /* Wait for UI thread to call alicehub_sys3_on_background(true). */
        {
            std::unique_lock<std::mutex> lk(step_mu);
            step_cv.wait(lk, [&] { return step == 2; });
        }
        /* Engine thread calls set_timerslack_mode(1) while backgrounded -> must pick up 10ms on T1, NOT 4ms! */
        alicehub_sys3_set_timerslack_mode(1);
        {
            std::lock_guard<std::mutex> lk(step_mu);
            step = 3;
        }
        step_cv.notify_all();

        /* Wait for UI thread to call alicehub_sys3_on_background(false). */
        {
            std::unique_lock<std::mutex> lk(step_mu);
            step_cv.wait(lk, [&] { return step == 4; });
        }
        /* Engine thread syncs -> must apply 50us on T1. */
        alicehub_sys3_sync_timerslack();
        /* Calling sync again while unchanged must be a no-op. */
        alicehub_sys3_sync_timerslack();
        {
            std::lock_guard<std::mutex> lk(step_mu);
            step = 5;
        }
        step_cv.notify_all();

        /* Wait for UI thread to do bg(true) -> bg(false) while T1 was frozen at 50us. */
        {
            std::unique_lock<std::mutex> lk(step_mu);
            step_cv.wait(lk, [&] { return step == 6; });
        }
        /* Foreground epoch bump must force re-applying 50us on T1 even though tl_applied was 50us. */
        alicehub_sys3_sync_timerslack();
        {
            std::lock_guard<std::mutex> lk(step_mu);
            step = 7;
        }
        step_cv.notify_all();
    });

    {
        std::unique_lock<std::mutex> lk(step_mu);
        step_cv.wait(lk, [&] { return step == 1; });
    }
    assert(t1_tid != 0 && t1_tid != ui_tid);
    auto c = snapshot_calls();
    assert(c.size() == 1);
    assert(c[0].first == t1_tid && c[0].second == 50000UL);

    /* UI thread sends background=true: MUST NOT call prctl on UI thread! */
    alicehub_sys3_on_background(true);
    c = snapshot_calls();
    assert(c.size() == 1);
    /* Non-engine set_timerslack_mode also must not call prctl on UI thread. */
    alicehub_sys3_set_timerslack_mode(2);
    c = snapshot_calls();
    assert(c.size() == 1);

    {
        std::lock_guard<std::mutex> lk(step_mu);
        step = 2;
    }
    step_cv.notify_all();
    {
        std::unique_lock<std::mutex> lk(step_mu);
        step_cv.wait(lk, [&] { return step == 3; });
    }
    c = snapshot_calls();
    assert(c.size() == 2);
    assert(c[1].first == t1_tid && c[1].second == 10000000UL);

    /* UI thread sends background=false: MUST NOT call prctl on UI thread! */
    alicehub_sys3_on_background(false);
    c = snapshot_calls();
    assert(c.size() == 2);

    {
        std::lock_guard<std::mutex> lk(step_mu);
        step = 4;
    }
    step_cv.notify_all();
    {
        std::unique_lock<std::mutex> lk(step_mu);
        step_cv.wait(lk, [&] { return step == 5; });
    }
    c = snapshot_calls();
    assert(c.size() == 3);
    assert(c[2].first == t1_tid && c[2].second == 50000UL);

    /* UI thread sends bg(true) then bg(false) while T1 is paused/frozen. */
    alicehub_sys3_on_background(true);
    alicehub_sys3_on_background(false);
    c = snapshot_calls();
    assert(c.size() == 3);

    {
        std::lock_guard<std::mutex> lk(step_mu);
        step = 6;
    }
    step_cv.notify_all();
    {
        std::unique_lock<std::mutex> lk(step_mu);
        step_cv.wait(lk, [&] { return step == 7; });
    }
    t1.join();

    c = snapshot_calls();
    assert(c.size() == 4);
    assert(c[3].first == t1_tid && c[3].second == 50000UL);

    /* Session 2: brand new engine thread T2 starts while desired is ALREADY 50000UL.
     * Per-thread TLS dedup & renderer reset ensure T2 ALWAYS applies prctl on itself! */
    long t2_tid = 0;
    std::thread t2([&] {
        t2_tid = static_cast<long>(syscall(SYS_gettid));
        (void)alicehub_sys3_create_android_renderer(nullptr);
        /* Recreating renderer on T2 also resets tl_applied and re-applies prctl. */
        (void)alicehub_sys3_create_android_renderer(nullptr);
        /* Subsequent duplicate mode 0 call is deduped. */
        alicehub_sys3_set_timerslack_mode(0);
    });
    t2.join();

    assert(t2_tid != 0 && t2_tid != ui_tid);
    c = snapshot_calls();
    assert(c.size() == 6);
    assert(c[4].first == t2_tid && c[4].second == 50000UL);
    assert(c[5].first == t2_tid && c[5].second == 50000UL);

    /* Verify UI thread NEVER received any prctl call across the entire lifecycle. */
    for (const auto &entry : c) {
        assert(entry.first != ui_tid);
    }

    SDL_Quit();
    std::puts("OK");
    return 0;
}
"""
        with tempfile.TemporaryDirectory(prefix="batch4_sys3_slack_") as tmp:
            tmp_path = Path(tmp)
            inc_dir = tmp_path / "inc"
            inc_dir.mkdir()
            (inc_dir / "jni.h").write_text(_MOCK_JNI_H, encoding="utf-8")
            src = tmp_path / "harness.cpp"
            src.write_text(harness, encoding="utf-8")
            exe = tmp_path / "test_sys3_slack"
            cmd = [
                os.environ.get("CXX", "c++"),
                "-std=c++17",
                "-Wall",
                "-Wextra",
                "-Wno-unused-parameter",
                "-Wno-unused-function",
                "-D__ANDROID__",
                "-DSDL_MAIN_HANDLED",
                "-fsanitize=address,undefined",
                "-fno-omit-frame-pointer",
                "-pthread",
                f"-I{inc_dir}",
                f"-I{SYS3_DIR}",
                *sdl_cflags,
                str(src),
                *sdl_libs,
                "-pthread",
                "-o",
                str(exe),
            ]
            res = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(res.returncode, 0, f"compile failed:\n{res.stderr}")
            run = subprocess.run([str(exe)], capture_output=True, text=True, env=_run_env(), timeout=20)
            self.assertEqual(run.returncode, 0, f"run failed:\n{run.stdout}\n{run.stderr}")
            self.assertEqual(run.stdout.strip(), "OK")


if __name__ == "__main__":
    unittest.main(verbosity=2)
