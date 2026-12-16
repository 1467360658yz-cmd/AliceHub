import os
from pathlib import Path
import shlex
import subprocess
import tarfile
import tempfile
import unittest
import zipfile


REPO = Path(__file__).resolve().parents[3]
HUB = REPO / "cmake/switch/hub"
IOS_APP = REPO / "ios/App"
ANDROID_SRC = REPO / "project/app/src/main/java/io/github/kichikuou/xsystem4"
ARCHIVE_JNI = REPO / "archive_jni/archive_jni.c"


class OnlineExtractionOptimizationsTest(unittest.TestCase):
    def test_ios_archive_extract_and_bridge_behavioral(self):
        """ArchiveExtract.c and ArchiveBridge.c coalesce writes, extract >256KiB files accurately, and support cancellable skips."""
        pkg = subprocess.run(
            ["pkg-config", "--cflags", "--libs", "libarchive"],
            check=True,
            capture_output=True,
            text=True,
        )
        flags = shlex.split(pkg.stdout)
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp)
            big_data = bytes((i * 37 + 13) & 0xFF for i in range(600 * 1024))
            small_data = b"hello alicehub extraction!\n"

            zip_path = work / "sample.zip"
            with zipfile.ZipFile(zip_path, "w", compression=zipfile.ZIP_DEFLATED) as zf:
                zf.writestr("sub/big.bin", big_data)
                zf.writestr("skip_me.dat", b"X" * (400 * 1024))
                zf.writestr("sub/small.txt", small_data)

            tar_path = work / "sample.tar"
            with tarfile.open(tar_path, "w") as tf:
                for name, payload in [("skip_huge.bin", b"S" * (1024 * 1024)), ("keep.bin", big_data)]:
                    p = work / name
                    p.write_bytes(payload)
                    tf.add(p, arcname=name)

            out_extract = work / "out_extract"
            out_bridge = work / "out_bridge"
            out_extract.mkdir()
            out_bridge.mkdir()

            exe = work / "test_ios_extractors"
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
    int progress_calls;
    int cancel_after_progress;
    int64_t last_bytes;
} Ctx;

static int on_entry_extract(void *vctx, const unsigned char *raw, size_t len, int64_t size, char **out)
{
    (void)size;
    Ctx *ctx = vctx;
    char rel[512];
    if (len >= sizeof(rel)) return -1;
    memcpy(rel, raw, len);
    rel[len] = 0;
    if (strstr(rel, "skip_")) return 0;
    char full[1024];
    snprintf(full, sizeof(full), "%s/%s", ctx->root, rel);
    char *slash = strrchr(full, '/');
    if (slash) { *slash = 0; mkdir(full, 0755); *slash = '/'; }
    *out = strdup(full);
    return 1;
}

static int on_progress_extract(void *vctx, int64_t bytes)
{
    Ctx *ctx = vctx;
    ctx->progress_calls++;
    ctx->last_bytes = bytes;
    if (ctx->cancel_after_progress > 0 && ctx->progress_calls >= ctx->cancel_after_progress)
        return 0;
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
    if (strstr(rel, "skip_")) return NULL;
    char full[1024];
    snprintf(full, sizeof(full), "%s/%s", ctx->root, rel);
    char *slash = strrchr(full, '/');
    if (slash) { *slash = 0; mkdir(full, 0755); *slash = '/'; }
    return strdup(full);
}

static int on_progress_bridge(void *vctx, int64_t bytes)
{
    Ctx *ctx = vctx;
    ctx->progress_calls++;
    ctx->last_bytes = bytes;
    if (ctx->cancel_after_progress > 0 && ctx->progress_calls >= ctx->cancel_after_progress)
        return 1;
    return 0;
}

int main(int argc, char **argv)
{
    assert(argc == 5);
    const char *zip_path = argv[1];
    const char *tar_path = argv[2];
    const char *out_extract = argv[3];
    const char *out_bridge = argv[4];
    char err[256] = {0};

    /* 1. ArchiveExtract.c on ZIP */
    int fd = open(zip_path, O_RDONLY);
    assert(fd >= 0);
    Ctx ctx1 = {.root = out_extract};
    int n1 = AHExtractArchiveFD(fd, &ctx1, on_entry_extract, on_progress_extract, err, sizeof(err));
    close(fd);
    assert(n1 == 2);
    assert(ctx1.progress_calls >= 1);
    assert(ctx1.last_bytes == 600 * 1024 + 27);

    /* 2. ArchiveExtract.c cancels during solid/tar skip */
    fd = open(tar_path, O_RDONLY);
    assert(fd >= 0);
    Ctx ctx_cancel = {.root = out_extract, .cancel_after_progress = 1};
    int nc = AHExtractArchiveFD(fd, &ctx_cancel, on_entry_extract, on_progress_extract, err, sizeof(err));
    close(fd);
    assert(nc < 0);

    /* 3. ArchiveBridge.c on ZIP */
    Ctx ctx2 = {.root = out_bridge};
    int n2 = ah_archive_extract(zip_path, on_entry_bridge, on_progress_bridge, &ctx2, err, sizeof(err));
    assert(n2 == 2);
    assert(ctx2.last_bytes == 600 * 1024 + 27);

    /* 4. ArchiveBridge.c cancels during tar skip */
    Ctx ctx_bc = {.root = out_bridge, .cancel_after_progress = 3};
    int nbc = ah_archive_extract(tar_path, on_entry_bridge, on_progress_bridge, &ctx_bc, err, sizeof(err));
    assert(nbc < 0);

    return 0;
}
"""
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
            subprocess.run(
                [str(exe), str(zip_path), str(tar_path), str(out_extract), str(out_bridge)],
                check=True,
            )
            self.assertEqual((out_extract / "sub/big.bin").read_bytes(), big_data)
            self.assertEqual((out_extract / "sub/small.txt").read_bytes(), small_data)
            self.assertFalse((out_extract / "skip_me.dat").exists())
            self.assertEqual((out_bridge / "sub/big.bin").read_bytes(), big_data)
            self.assertEqual((out_bridge / "sub/small.txt").read_bytes(), small_data)
            self.assertFalse((out_bridge / "skip_me.dat").exists())

    def test_switch_online_install_clear_cache_and_no_per_file_fsync(self):
        """online_install.c removes per-file fsync, retries EINTR, handles f_frsize==0, and closes DIR* before unlink."""
        src = (HUB / "online_install.c").read_text(encoding="utf-8")
        self.assertIn("ONLINE_IO_BUFFER (256 * 1024)", src)
        self.assertIn("st.f_frsize ? (uint64_t)st.f_frsize : (uint64_t)st.f_bsize", src)
        self.assertIn("errno == EINTR", src)

        unpack_fn = src.split("static bool unpack_file(", 1)[1].split("static bool unpack(", 1)[0]
        self.assertNotIn("fsync(", unpack_fn)
        copy_fn = src.split("static bool copy_payload(", 1)[1].split("typedef struct {", 1)[0]
        self.assertNotIn("fsync(", copy_fn)
        # Final commit marker must still fsync, plus Linux single-barrier syncfs.
        self.assertIn("fsync(fileno(owner))", src)
        self.assertIn("syncfs(fileno(owner))", src)

        clear_fn = src.split("bool online_clear_cache(", 1)[1].split("static bool available(", 1)[0]
        self.assertLess(clear_fn.index("closedir(dir)"), clear_fn.index("unlink(path)"))

        mods_src = (HUB / "mods_install.c").read_text(encoding="utf-8")
        self.assertIn("#define BUFFER (256 * 1024)", mods_src)
        collect_unc = mods_src.split("static bool collect_uncensored(", 1)[1].split("static bool save_ledger(", 1)[0]
        self.assertIn("closedir(dir)", collect_unc)
        self.assertNotIn("unlink(", collect_unc)
        self.assertNotIn("remove_file(", collect_unc)

    def test_android_and_ios_extraction_and_crash_report_invariants(self):
        jni = ARCHIVE_JNI.read_text(encoding="utf-8")
        self.assertIn("ARCHIVE_JNI_IO_BUF_SIZE (256 * 1024)", jni)
        self.assertIn("O_NOFOLLOW", jni)
        self.assertIn("archive_entry_hardlink_utf8", jni)
        self.assertIn("CLOCK_MONOTONIC", jni)

        online_kt = (ANDROID_SRC / "OnlineInstaller.kt").read_text(encoding="utf-8")
        copy_fn = online_kt.split("private fun copyRecursivelyVerified(", 1)[1].split("private fun ", 1)[0]
        self.assertIn("output.fd.sync()", copy_fn)
        self.assertIn("onProgress = {", online_kt)
        self.assertIn("val isNoSpace =", online_kt)

        game_list_kt = (ANDROID_SRC / "GameList.kt").read_text(encoding="utf-8")
        self.assertIn("copyFileBuffered(", game_list_kt)
        self.assertIn("dirListingCache", game_list_kt)
        self.assertIn("plannedDestByKey", game_list_kt)

        fg_kt = (ANDROID_SRC / "InstallForegroundService.kt").read_text(encoding="utf-8")
        self.assertIn("notifyExecutor", fg_kt)
        self.assertIn("lastChannelsLocaleTag", fg_kt)

        err_kt = (ANDROID_SRC / "ErrorReportKit.kt").read_text(encoding="utf-8")
        self.assertIn("checkAndShowPendingCrashInternal", err_kt)
        self.assertIn("retryAttempt < 3", err_kt)

        ios_ext = (IOS_APP / "ArchiveExtractor.swift").read_text(encoding="utf-8")
        self.assertIn("checkSpaceBatched", ios_ext)
        self.assertIn("statvfs(", ios_ext)

        ios_mod_ext = (IOS_APP / "ModArchiveExtractor.swift").read_text(encoding="utf-8")
        self.assertIn("checkSpaceBatched", ios_mod_ext)
        self.assertIn("statvfs(", ios_mod_ext)

        ios_online = (IOS_APP / "OnlineGameInstaller.swift").read_text(encoding="utf-8")
        self.assertIn("onProgress: { bytes, relativePath in", ios_online)

        ios_overlay = (IOS_APP / "ModOverlay.swift").read_text(encoding="utf-8")
        self.assertIn("static func cloneOrCopy(", ios_overlay)
        self.assertIn("Darwin.clonefile(", ios_overlay)


if __name__ == "__main__":
    unittest.main()
