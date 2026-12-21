#!/usr/bin/env python3
"""Native C regression tests for streaming savefile_write, low-peak rsave/gsave,
non-mmap AFA concurrent pread safety, iOS mmap guard, and APK resource compat.
"""

from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib

XS4 = Path(__file__).resolve().parents[2]
REPO = XS4.parent
LIBSYS4_SRC = XS4 / "subprojects/libsys4/src"
LIBSYS4_UNITS = [
    LIBSYS4_SRC / "afa.c",
    LIBSYS4_SRC / "afa3.c",
    LIBSYS4_SRC / "archive.c",
    LIBSYS4_SRC / "buffer.c",
    LIBSYS4_SRC / "file.c",
    LIBSYS4_SRC / "hashtable.c",
    LIBSYS4_SRC / "mt19937int.c",
    LIBSYS4_SRC / "savefile.c",
    LIBSYS4_SRC / "string.c",
    LIBSYS4_SRC / "system.c",
    LIBSYS4_SRC / "utfsjis.c",
    LIBSYS4_SRC / "zlib.c",
]


def build_test_afa(path: Path, entries: list[tuple[bytes, bytes]]) -> None:
    """Build a minimal valid AFA v2 archive containing (name_bytes, payload_bytes)."""
    table = bytearray()
    data = bytearray()
    for name, payload in entries:
        off = 8 + len(data)
        data.extend(payload)
        table.extend(struct.pack("<II", len(name), len(name)))
        table.extend(name)
        table.extend(struct.pack("<IIII", 0, 0, off, len(payload)))
    comp_table = zlib.compress(bytes(table), 1)
    data_start = 44 + len(comp_table)
    hdr = bytearray()
    hdr.extend(b"AFAH")
    hdr.extend(struct.pack("<I", 28))
    hdr.extend(b"AlicArch")
    hdr.extend(struct.pack("<III", 2, 1, data_start))
    hdr.extend(b"INFO")
    hdr.extend(struct.pack("<III", len(comp_table) + 16, len(table), len(entries)))
    hdr.extend(comp_table)
    assert len(hdr) == data_start
    data_hdr = b"DATA" + struct.pack("<I", 8 + len(data))
    path.write_bytes(bytes(hdr) + data_hdr + bytes(data))


class TestSavefileStreamAndIosMmapRegressions(unittest.TestCase):
    def test_vita_afa_large_offsets_and_short_reads(self):
        """Exercise real AFA parsing with sparse files and Vita's 32-bit stdio limit."""
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            io = root / "psp2/io"
            io.mkdir(parents=True)
            (io / "stat.h").write_text(r"""
#pragma once
#include <sys/stat.h>
#include <stdint.h>
typedef int64_t SceOff;
typedef struct stat SceIoStat;
#define SCE_S_ISREG S_ISREG
#define sceIoGetstat stat
""")
            (io / "fcntl.h").write_text(r"""
#pragma once
#include <psp2/io/stat.h>
#include <fcntl.h>
#include <unistd.h>
typedef int SceUID;
typedef uint32_t SceSize;
#define SCE_O_RDONLY O_RDONLY
extern int live_fds;
static inline int sceIoOpen(const char *path, int flags, int mode) {
    int fd = open(path, flags, mode);
    if (fd >= 0) ++live_fds;
    return fd;
}
static inline int sceIoClose(int fd) { --live_fds; return close(fd); }
static inline int sceIoPread(int fd, void *buf, SceSize n, SceOff at) {
    return pread(fd, buf, n > 3 ? 3 : n, at);
}
""")
            (root / "main.c").write_text(r"""
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "system4/afa.h"

int live_fds;
#ifdef __linux__
off_t __wrap_ftello(FILE *f) { return (int32_t)ftell(f); }
#endif
int main(void) {
    const char *paths[] = {"payload.afa", "header.afa", "v3.afa", "boundary.afa", "small.afa"};
    for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); ++i) {
        int err = ARCHIVE_SUCCESS;
        struct afa_archive *ar = afa_open(paths[i], i == 0 ? 0 : ARCHIVE_MMAP, &err);
        assert(ar && !ar->ar.mmapped && err == ARCHIVE_SUCCESS);
        assert(live_fds == (ar->file_size > INT32_MAX));
        bool v3 = !strcmp(paths[i], "v3.afa");
        assert(ar->version == (v3 ? 3 : 2));
        struct archive_data *d = archive_get(&ar->ar, 0);
        assert(d && d->size == 7 && !memcmp(d->data, "payload", 7));
        archive_free_data(d);
        assert(truncate(paths[i], ar->file_size - 1) == 0);
        assert(!archive_get(&ar->ar, 0));
        archive_free(&ar->ar);
        assert(live_fds == 0);
        if (v3) {
            // AFA3 has no DATA chunk. Its index must still fit the file.
            assert(truncate(paths[i], 64) == 0);
        }
        assert(!afa_open(paths[i], 0, &err) && err != ARCHIVE_SUCCESS);
        assert(live_fds == 0);
    }
}
""")
            for name, start, offset in (
                ("payload", 128, 3 << 30),
                ("header", (1 << 31) + 32, 8),
                ("boundary", 128, (1 << 31) - 128 - 7),
                ("small", 128, 8),
            ):
                table = struct.pack("<II4sIIII", 4, 4, b"file", 0, 0, offset, 7)
                packed = zlib.compress(table)
                # Fan-patched archives sometimes omit the 16-byte INFO header from its size.
                info_size = len(packed) if name == "boundary" else len(packed) + 16
                with (root / f"{name}.afa").open("wb") as f:
                    f.write(struct.pack("<4sI8sIII4sIII", b"AFAH", 28, b"AlicArch", 2, 1, start,
                                        b"INFO", info_size, len(table), 1))
                    f.write(packed)
                    f.seek(start)
                    f.write(struct.pack("<4sI", b"DATA", offset + 7))
                    f.seek(start + offset)
                    f.write(b"payload")

            def prepend_zero_bits(data, bits):
                return (int.from_bytes(data, "big") << (8 - bits)).to_bytes(len(data) + 1, "big")

            # AFA3 with one unnamed entry, an empty dictionary and a high offset.
            entry = struct.pack("<5I", 0, 0, 0, 3 << 30, 7)
            table = prepend_zero_bits(struct.pack("<I", 1) + prepend_zero_bits(entry, 2), 1)
            packed = zlib.compress(table)
            with (root / "v3.afa").open("wb") as f:
                f.write(struct.pack("<4sII", b"AFAH", 120, 3))
                f.write(prepend_zero_bits(struct.pack("<III", 0, len(packed), len(table)) + packed, 1))
                f.seek(128 + (3 << 30))
                f.write(b"payload")
            subprocess.run([
                "cc", "-std=gnu11", "-D__vita__", "-Werror=implicit-function-declaration",
                "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                "-I.", f"-I{LIBSYS4_SRC.parent / 'include'}", f"-I{LIBSYS4_SRC}",
                "main.c", *LIBSYS4_UNITS,
                *(["-framework", "CoreFoundation"] if sys.platform == "darwin" else []),
                *(["-Wl,--wrap=ftello"] if sys.platform.startswith("linux") else []),
                "-o", "test_afa", "-pthread", "-lm", "-lz",
            ], cwd=root, check=True)
            subprocess.run(["./test_afa"], cwd=root, check=True)

    def test_streaming_savefile_write_and_concurrent_non_mmap_afa_pread(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            exe = tmp_path / "test_save_stream"
            afa_path = tmp_path / "test.afa"
            entries = [
                (f"cg_{i:02d}.bin".encode("ascii"), bytes([(i * 37 + j) & 0xFF for j in range(65536 + i * 137)]))
                for i in range(8)
            ]
            build_test_afa(afa_path, entries)

            src = r'''
#define _GNU_SOURCE
#include <assert.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "system4.h"
#include "system4/afa.h"
#include "system4/archive.h"
#include "system4/mt19937int.h"
#include "system4/savefile.h"
#include "system4/string.h"
#include "system4/zlib.h"

struct afa_worker_arg {
    struct archive *ar;
    int entry_no;
    size_t expected_len;
};

static void *afa_reader_thread(void *ud) {
    struct afa_worker_arg *arg = ud;
    for (int iter = 0; iter < 16; iter++) {
        struct archive_data *d = archive_get(arg->ar, arg->entry_no);
        assert(d != NULL);
        assert(d->size == arg->expected_len);
        for (size_t j = 0; j < d->size; j++) {
            uint8_t expect = (uint8_t)((arg->entry_no * 37 + (int)j) & 0xFF);
            assert(d->data[j] == expect);
        }
        archive_free_data(d);
    }
    return NULL;
}

static void verify_savefile_roundtrip(const char *path, size_t len, bool encrypted, int level) {
    uint8_t *raw = len ? malloc(len) : NULL;
    for (size_t i = 0; i < len; i++) {
        raw[i] = (uint8_t)((i * 131u + (i >> 8) * 17u + (encrypted ? 7u : 3u)) & 0xFFu);
    }
    struct savefile sf = {
        .buf = raw,
        .len = len,
        .encrypted = encrypted,
        .compression_level = level,
    };
    FILE *fp = fopen(path, "wb");
    assert(fp != NULL);
    enum savefile_error werr = savefile_write(&sf, fp);
    assert(werr == SAVEFILE_SUCCESS);
    assert(fclose(fp) == 0);

    enum savefile_error rerr = SAVEFILE_SUCCESS;
    struct savefile *loaded = savefile_read(path, &rerr);
    assert(loaded != NULL && rerr == SAVEFILE_SUCCESS);
    assert(loaded->len == len);
    assert(loaded->encrypted == encrypted);
    if (len > 0) {
        assert(memcmp(loaded->buf, raw, len) == 0);
    }
    savefile_free(loaded);
    free(raw);
}

int main(int argc, char **argv) {
    assert(argc == 3);
    const char *out_dir = argv[1];
    const char *afa_file = argv[2];
    char path[1024];

    // 1. Small saves (<= 1 MiB one-shot path): empty, tiny, encrypted, unencrypted, levels 0/1/6/9
    snprintf(path, sizeof(path), "%s/small_empty.asd", out_dir);
    verify_savefile_roundtrip(path, 0, false, 1);
    snprintf(path, sizeof(path), "%s/small_enc0.asd", out_dir);
    verify_savefile_roundtrip(path, 4096, true, 0);
    snprintf(path, sizeof(path), "%s/small_plain9.asd", out_dir);
    verify_savefile_roundtrip(path, 32768, false, 9);

    // 2. Large saves (> 1 MiB streaming path): both unencrypted (Evenicle 2 / AIN >= 6.0) and encrypted (AIN < 6.0)
    snprintf(path, sizeof(path), "%s/large_plain.asd", out_dir);
    verify_savefile_roundtrip(path, 2600000, false, 1);
    snprintf(path, sizeof(path), "%s/large_enc.asd", out_dir);
    verify_savefile_roundtrip(path, 1500000, true, 1);
    snprintf(path, sizeof(path), "%s/large_level0.asd", out_dir);
    verify_savefile_roundtrip(path, 1200000, false, 0);

    // 3. rsave_write_and_free (RSM v14 without func_names) roundtrip
    snprintf(path, sizeof(path), "%s/rsm14.asd", out_dir);
    struct rsave *rs = xcalloc(1, sizeof(*rs));
    rs->version = 14;
    rs->key = xstrdup("Evenicle2");
    rs->ip.return_addr = 0x27112e;
    rs->ip.caller_func = xstrdup("gamesave::detail::save");
    rs->ip.local_addr = 0x2be;
    rs->ip.crc = 0x12345678;
    rs->nr_call_frames = 1;
    rs->call_frames = xcalloc(1, sizeof(*rs->call_frames));
    rs->call_frames[0].type = RSAVE_CALL_STACK_BOTTOM;
    rs->call_frames[0].local_ptr = -1;
    rs->nr_return_records = 0;
    rs->nr_heap_objs = 2;
    rs->heap = xcalloc(2, sizeof(void *));
    struct rsave_heap_string *hs = xmalloc(sizeof(*hs) + 12);
    hs->tag = RSAVE_STRING;
    hs->ref = 1;
    hs->seq = 0;
    hs->uk = 0;
    hs->len = 12;
    memcpy(hs->text, "hello_ios!!", 12);
    rs->heap[0] = hs;
    rs->heap[1] = rsave_null;

    FILE *fp = fopen(path, "wb");
    assert(fp != NULL);
    assert(rsave_write_and_free(rs, fp, false, 1) == SAVEFILE_SUCCESS);
    assert(fclose(fp) == 0);

    enum savefile_error err = SAVEFILE_SUCCESS;
    struct rsave *rs2 = rsave_read(path, RSAVE_READ_ALL, &err);
    assert(rs2 != NULL && err == SAVEFILE_SUCCESS);
    assert(rs2->version == 14 && strcmp(rs2->key, "Evenicle2") == 0);
    assert(rs2->nr_heap_objs == 2 && rs2->nr_func_names == 0);
    struct rsave_heap_string *hs2 = rs2->heap[0];
    assert(hs2->tag == RSAVE_STRING && strcmp(hs2->text, "hello_ios!!") == 0);
    rsave_free(rs2);

    // 4. gsave_write_and_free roundtrip (encrypted + unencrypted)
    snprintf(path, sizeof(path), "%s/gsave_enc.asd", out_dir);
    struct gsave *gs = gsave_create(5, "TestKey", 1, "GroupA");
    gsave_add_globals_record(gs, 1);
    gs->globals[0].name = xstrdup("g_gold");
    gs->globals[0].type = AIN_INT;
    gs->globals[0].value = 12345;
    fp = fopen(path, "wb");
    assert(fp != NULL);
    assert(gsave_write_and_free(gs, fp, true, 1) == SAVEFILE_SUCCESS);
    assert(fclose(fp) == 0);

    struct gsave *gs2 = gsave_read(path, &err);
    assert(gs2 != NULL && err == SAVEFILE_SUCCESS);
    assert(gs2->nr_globals == 1 && gs2->globals[0].value == 12345);
    gsave_free(gs2);

    // 5. Non-mmap AFA concurrent pread safety across 8 threads
    int aerr = ARCHIVE_SUCCESS;
    struct afa_archive *afa = afa_open(afa_file, 0, &aerr);
    assert(afa != NULL && aerr == ARCHIVE_SUCCESS);
    assert(!afa->ar.mmapped);
    pthread_t th[8];
    struct afa_worker_arg args[8];
    for (int i = 0; i < 8; i++) {
        args[i].ar = &afa->ar;
        args[i].entry_no = i;
        args[i].expected_len = (size_t)(65536 + i * 137);
        assert(pthread_create(&th[i], NULL, afa_reader_thread, &args[i]) == 0);
    }
    for (int i = 0; i < 8; i++) {
        assert(pthread_join(th[i], NULL) == 0);
    }
    archive_free(&afa->ar);

    puts("savefile stream and non-mmap afa pread regression passed");
    return 0;
}
'''
            c_file = tmp_path / "test_save_stream.c"
            c_file.write_text(src, encoding="utf-8")

            cmd = [
                "cc", "-std=gnu11", "-Wall", "-Wextra",
                "-Werror=implicit-function-declaration",
                "-Wno-unused-parameter", "-Wno-unused-function",
                "-Wno-sign-compare", "-Wno-type-limits",
                "-I", str(XS4 / "subprojects/libsys4/include"),
                "-I", str(XS4 / "subprojects/libsys4/src"),
                str(c_file),
                *[str(p) for p in LIBSYS4_UNITS],
                *(["-framework", "CoreFoundation"] if sys.platform == "darwin" else []),
                "-o", str(exe),
                "-pthread", "-lm", "-lz",
            ]
            subprocess.run(cmd, check=True)
            out = subprocess.check_output([str(exe), str(tmp_path), str(afa_path)], text=True)
            self.assertIn("savefile stream and non-mmap afa pread regression passed", out)

    def test_ios_mmap_guard_and_android_res_compat_contracts(self):
        xsystem4_h = (XS4 / "include/xsystem4.h").read_text(encoding="utf-8")
        self.assertIn("#if defined(__SWITCH__) || defined(ALICEHUB_IOS)", xsystem4_h)

        for name in ("afa.c", "ald.c", "aar.c", "alk.c", "dlf.c"):
            txt = (LIBSYS4_SRC / name).read_text(encoding="utf-8")
            self.assertIn("TARGET_OS_IPHONE", txt, f"{name} must disable ARCHIVE_MMAP on iOS")

        resume_c = (XS4 / "src/resume.c").read_text(encoding="utf-8")
        self.assertIn("if (save->version < 14)", resume_c)
        self.assertIn("parts_evict_idle_caches();", resume_c)
        self.assertIn("rsave_write_and_free(", resume_c)

        gradle_props = (REPO / "project/gradle.properties").read_text(encoding="utf-8")
        self.assertIn("android.enableResourceOptimizations=false", gradle_props)


if __name__ == "__main__":
    unittest.main()
