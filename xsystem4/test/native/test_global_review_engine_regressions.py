"""Regression tests for all 13 verified Core Engine global review fixes.

Covers:
1. xsystem4/src/3d/renderer.c: GFX_UNIFORM_VALID everywhere (vitaGL negative uniform locs)
2. xsystem4/src/movie_plmpeg.c: GL_LUMINANCE internalformat/format under __vita__
3. xsystem4/src/parts/save_native.inc: CFlatSprite CG replacement type guard, proxy_cg_names,
   intra-FLAT fallback, and save/load round-trip
4. archive_jni/archive_jni.c: unlink pending_path when close(out_fd) fails (and not when open fails)
5. xsystem35/src/savedata.c & filecheck.c: atomic .tmp + fsync + rename on non-Emscripten,
   Windows .bak backup, and load_vars_from_file / load_strs_from_file bounds guards
6. cmake/system3/CMakeLists.txt: FILEIO_SAVEDATA | FILEIO_WRITE_BINARY atomic staging & commit
7. xsystem4/src/audio_mixer.c & quicksave.c: fsync before close & non-destructive replace
8. xsystem4/subprojects/libsys4/src/ain.c: CODE truncation, interface bounds, section count
   validation, variable type recursion depth cap, and ain_free() error cleanup
9. xsystem35/src/{s39ain,pms,qnt,vsp,cg}.c: bounds-checked s39ain + CG decoders + static-lib
   override of cg.c ELF weak fallbacks
10. xsystem4/subprojects/libsys4/src/{ald,alk}.c: non-mmap size tracking, >2 GiB unsigned
    dataptr, header/data bounds checks, and alk nr_files validation
11. xsystem35/src/savedata.c: load_vars_from_file & load_strs_from_file bounds
12. xsystem35/src/xsystem35.c: unconditional font_fini() outside if (graphics_started)
13. xsystem4/subprojects/libsys4/src/file.c: Apple normalize_to_nfc NULL guards & Windows
    realpath_utf8 free(relpath)
"""

from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

REPO_ROOT = Path(__file__).resolve().parents[3]
XS4_ROOT = REPO_ROOT / "xsystem4"
LIBSYS4_ROOT = XS4_ROOT / "subprojects" / "libsys4"
LIBSYS4_SRC = LIBSYS4_ROOT / "src"
LIBSYS4_INC = LIBSYS4_ROOT / "include"
XS35_SRC = REPO_ROOT / "xsystem35" / "src"
XS35_MODS = REPO_ROOT / "xsystem35" / "modules"


def pkg_flags(*pkgs: str, mode: str = "--cflags") -> list[str]:
    if not pkgs:
        return []
    res = subprocess.run(
        ["pkg-config", mode, *pkgs],
        capture_output=True,
        text=True,
        check=True,
    )
    return res.stdout.split()


def compile_and_run_c(
    harness_code: str,
    sources: list[Path],
    include_dirs: list[Path],
    cflags: list[str] | None = None,
    ldflags: list[str] | None = None,
    run_args: list[str] | None = None,
    compiler: str = "gcc",
    std: str = "gnu11",
    ext: str = ".c",
    extra_files: dict[str, str] | None = None,
    sanitizer: bool = True,
) -> str:
    with tempfile.TemporaryDirectory(prefix="global_review_eng_") as tmp:
        td = Path(tmp)
        if extra_files:
            for name, content in extra_files.items():
                fp = td / name
                fp.parent.mkdir(parents=True, exist_ok=True)
                fp.write_text(content, encoding="utf-8")
        src_path = td / f"harness{ext}"
        bin_path = td / "test_bin"
        src_path.write_text(harness_code, encoding="utf-8")
        cmd = [compiler, f"-std={std}", "-g", "-O1", "-D_DEFAULT_SOURCE"]
        if sanitizer:
            cmd += ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"]
        cmd += [f"-I{td}"]
        cmd += [f"-I{d}" for d in include_dirs]
        if cflags:
            cmd += cflags
        cmd += [str(src_path), *[str(s) for s in sources], "-o", str(bin_path)]
        if ldflags:
            cmd += ldflags
        comp = subprocess.run(cmd, capture_output=True, text=True)
        if comp.returncode != 0:
            raise AssertionError(
                f"Compile failed ({comp.returncode}):\nCMD: {' '.join(cmd)}\n"
                f"STDERR:\n{comp.stderr}\nSTDOUT:\n{comp.stdout}"
            )
        run = subprocess.run(
            [str(bin_path), *(run_args or [])],
            capture_output=True,
            text=True,
            timeout=60,
        )
        if run.returncode != 0:
            raise AssertionError(
                f"Run failed ({run.returncode}):\nSTDERR:\n{run.stderr}\nSTDOUT:\n{run.stdout}"
            )
        return run.stdout.strip()


LIBSYS4_CORE = [
    LIBSYS4_SRC / "buffer.c",
    LIBSYS4_SRC / "file.c",
    LIBSYS4_SRC / "hashtable.c",
    LIBSYS4_SRC / "mt19937int.c",
    LIBSYS4_SRC / "string.c",
    LIBSYS4_SRC / "system.c",
    LIBSYS4_SRC / "utfsjis.c",
    LIBSYS4_SRC / "zlib.c",
]


class GlobalReviewEngineRegressionsTest(unittest.TestCase):
    def test_01_ain_corrupt_inputs_and_cleanup(self):
        """Finding 8: ain.c CODE truncation, interface bounds, section counts, recursion cap, ain_free cleanup."""
        harness = r"""
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "system4.h"
#include "system4/ain.h"
#include "system4/little_endian.h"

struct buf {
    uint8_t *data;
    size_t len;
    size_t cap;
};

static void buf_grow(struct buf *b, size_t need) {
    if (b->len + need <= b->cap) return;
    size_t ncap = b->cap ? b->cap * 2 : 256;
    while (ncap < b->len + need) ncap *= 2;
    b->data = realloc(b->data, ncap);
    assert(b->data != NULL);
    b->cap = ncap;
}
static void buf_bytes(struct buf *b, const void *p, size_t n) {
    buf_grow(b, n);
    memcpy(b->data + b->len, p, n);
    b->len += n;
}
static void buf_tag(struct buf *b, const char tag[4]) { buf_bytes(b, tag, 4); }
static void buf_i32(struct buf *b, int32_t v) {
    uint8_t tmp[4];
    LittleEndian_putDW(tmp, 0, (uint32_t)v);
    buf_bytes(b, tmp, 4);
}
static void buf_cstr(struct buf *b, const char *s) { buf_bytes(b, s, strlen(s) + 1); }

static void write_encrypted_ain(const char *path, const struct buf *b) {
    uint8_t *enc = malloc(b->len);
    assert(enc != NULL);
    memcpy(enc, b->data, b->len);
    ain_decrypt(enc, b->len); // symmetric XOR
    FILE *fp = fopen(path, "wb");
    assert(fp != NULL);
    assert(fwrite(enc, 1, b->len, fp) == b->len);
    assert(fclose(fp) == 0);
    free(enc);
}

static char *dup_conv(const char *s) { return strdup(s); }

int main(void) {
    char tmpdir[] = "/tmp/ain_reg_XXXXXX";
    assert(mkdtemp(tmpdir) != NULL);
    char path[256];
    snprintf(path, sizeof(path), "%s/test.ain", tmpdir);
    int err = 0;

    // 1. Valid minimal v6 AIN opens & frees cleanly
    {
        struct buf b = {0};
        buf_tag(&b, "VERS"); buf_i32(&b, 6);
        buf_tag(&b, "CODE"); buf_i32(&b, 4); buf_bytes(&b, "\x00\x00\x00\x00", 4);
        buf_tag(&b, "STR0"); buf_i32(&b, 1); buf_cstr(&b, "hello");
        write_encrypted_ain(path, &b);
        free(b.data);
        struct ain *a = ain_open_conv(path, dup_conv, &err);
        assert(a != NULL && err == AIN_SUCCESS);
        assert(a->version == 6 && a->code_size == 4 && a->nr_strings == 1);
        ain_free(a);
    }

    // 2. Truncated CODE section (code_size > remaining) -> rejected cleanly
    {
        struct buf b = {0};
        buf_tag(&b, "VERS"); buf_i32(&b, 6);
        buf_tag(&b, "CODE"); buf_i32(&b, 50000); buf_bytes(&b, "\x01\x02\x03\x04", 4);
        write_encrypted_ain(path, &b);
        free(b.data);
        struct ain *a = ain_open_conv(path, dup_conv, &err);
        assert(a == NULL && err == AIN_INVALID);
    }

    // 3. Negative CODE size -> rejected cleanly
    {
        struct buf b = {0};
        buf_tag(&b, "VERS"); buf_i32(&b, 6);
        buf_tag(&b, "CODE"); buf_i32(&b, -16);
        write_encrypted_ain(path, &b);
        free(b.data);
        struct ain *a = ain_open_conv(path, dup_conv, &err);
        assert(a == NULL && err == AIN_INVALID);
    }

    // 4. Huge / negative section counts (STR0, FUNC, GLOB, MSG0, MSG1, HLL0, SWI0) -> rejected before calloc
    {
        const char *tags[] = { "STR0", "FUNC", "GLOB", "MSG0", "HLL0", "SWI0", "STRT" };
        for (size_t t = 0; t < sizeof(tags) / sizeof(tags[0]); t++) {
            int32_t bad_counts[] = { -1, 0x10000000 };
            for (int c = 0; c < 2; c++) {
                struct buf b = {0};
                buf_tag(&b, "VERS"); buf_i32(&b, 6);
                buf_tag(&b, "CODE"); buf_i32(&b, 4); buf_bytes(&b, "\x00\x00\x00\x00", 4);
                buf_tag(&b, tags[t]); buf_i32(&b, bad_counts[c]);
                write_encrypted_ain(path, &b);
                free(b.data);
                struct ain *a = ain_open_conv(path, dup_conv, &err);
                assert(a == NULL && err == AIN_INVALID);
            }
        }
    }

    // 5. Out-of-bounds interface struct_type in STRT (v11+) -> rejected cleanly without assert/OOB
    {
        struct buf b = {0};
        buf_tag(&b, "VERS"); buf_i32(&b, 11);
        buf_tag(&b, "CODE"); buf_i32(&b, 4); buf_bytes(&b, "\x00\x00\x00\x00", 4);
        buf_tag(&b, "STRT");
        buf_i32(&b, 1); // 1 struct
        buf_cstr(&b, "MyStruct");
        buf_i32(&b, 1); // 1 interface
        buf_i32(&b, 99); // OOB struct_type!
        buf_i32(&b, 0);  // vtable_offset
        buf_i32(&b, -1); // ctor
        buf_i32(&b, -1); // dtor
        buf_i32(&b, 0);  // nr_members
        write_encrypted_ain(path, &b);
        free(b.data);
        struct ain *a = ain_open_conv(path, dup_conv, &err);
        assert(a == NULL && err == AIN_INVALID);
    }

    // 6. Deeply nested v11+ variable type recursion (>32 levels) -> rejected cleanly
    {
        struct buf b = {0};
        buf_tag(&b, "VERS"); buf_i32(&b, 11);
        buf_tag(&b, "GLOB");
        buf_i32(&b, 1); // 1 global
        buf_cstr(&b, "deep_arr");
        for (int depth = 0; depth < 64; depth++) {
            buf_i32(&b, AIN_ARRAY);
            buf_i32(&b, -1);
            buf_i32(&b, 1); // has sub-type
        }
        buf_i32(&b, AIN_INT);
        buf_i32(&b, -1);
        buf_i32(&b, 0);
        buf_i32(&b, 0); // group_index
        write_encrypted_ain(path, &b);
        free(b.data);
        struct ain *a = ain_open_conv(path, dup_conv, &err);
        assert(a == NULL && err == AIN_INVALID);
    }

    // 7. Partial valid sections followed by corrupt section -> ain_free cleans up everything (ASan/LSan)
    {
        struct buf b = {0};
        buf_tag(&b, "VERS"); buf_i32(&b, 6);
        buf_tag(&b, "CODE"); buf_i32(&b, 8); buf_bytes(&b, "\x00\x00\x00\x00\x00\x00\x00\x00", 8);
        buf_tag(&b, "STR0"); buf_i32(&b, 2); buf_cstr(&b, "alpha"); buf_cstr(&b, "beta");
        buf_tag(&b, "MSG1"); buf_i32(&b, 1); buf_i32(&b, 0); buf_i32(&b, 999999); // invalid msg1 length
        write_encrypted_ain(path, &b);
        free(b.data);
        struct ain *a = ain_open_conv(path, dup_conv, &err);
        assert(a == NULL && err == AIN_INVALID);
    }

    unlink(path);
    rmdir(tmpdir);
    puts("OK");
    return 0;
}
"""
        out = compile_and_run_c(
            harness,
            sources=[*LIBSYS4_CORE, LIBSYS4_SRC / "ain.c", LIBSYS4_SRC / "instructions.c"],
            include_dirs=[LIBSYS4_INC, LIBSYS4_SRC],
            ldflags=["-lz", "-lm"],
        )
        self.assertEqual(out, "OK")

    def test_02_ald_alk_bounds_and_over_2gib_dataptr(self):
        """Finding 10: ald.c non-mmap size + >2GiB unsigned dataptr + bounds; alk.c nr_files bounds."""
        harness = r"""
#include <assert.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "system4.h"
#include "system4/ald.h"
#include "system4/alk.h"
#include "system4/archive.h"
#include "system4/little_endian.h"

static void put3b(uint8_t *b, size_t off, uint32_t v) {
    b[off + 0] = (uint8_t)(v & 0xff);
    b[off + 1] = (uint8_t)((v >> 8) & 0xff);
    b[off + 2] = (uint8_t)((v >> 16) & 0xff);
}

// Write a minimal valid ALD with 1 file at `entry_sector * 256` (sector = byte_offset >> 8)
static void write_ald(const char *path, uint32_t entry_sector, uint32_t hdr_size,
                      uint32_t data_size, const char *name, const void *payload,
                      size_t payload_len, uint64_t total_size) {
    int fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0644);
    assert(fd >= 0);
    assert(ftruncate(fd, (off_t)total_size) == 0);

    // Sector 0: pointer table (ptrsize = 1 sector, mapsize = 1 sector => link_end = 2)
    uint8_t sec0[256] = {0};
    put3b(sec0, 0, 1); // ptrsize = 1 sector (256 bytes)
    put3b(sec0, 3, 2); // link_table_end = 2 sectors => mapsize = 2 - 1 = 1
    // ptr[0] is at offset 3 in sec0? Wait: get_ptrmap reads i*3+3!
    // Wait: ptr[0] = b[3..5], ptr[1] = b[6..8]!
    // Wait: get_table_sizes reads b[0..2]=ptrsize, b[3..5]=ptrsize+mapsize!
    // So entry 0's ptr index in map should be 1 (so map_ptr[0] = 1 -> fileptr[1] at b[6..8], fileptr[2] at b[9..11])!
    put3b(sec0, 6, entry_sector);
    put3b(sec0, 9, entry_sector + 1); // end sector > entry_sector
    assert(pwrite(fd, sec0, sizeof(sec0), 0) == (ssize_t)sizeof(sec0));

    // Sector 1: file map (map_disk[0] = disk 0 -> byte 1, map_ptr[0] = ptr 1 -> word 2)
    uint8_t sec1[256] = {0};
    sec1[0] = 1; // disk 0 (stored as disk+1)
    LittleEndian_putW(sec1, 1, 2); // ptr 1 (stored as ptr+1)
    assert(pwrite(fd, sec1, sizeof(sec1), 256) == (ssize_t)sizeof(sec1));

    // Entry header at entry_sector * 256
    uint8_t hdr[64] = {0};
    LittleEndian_putDW(hdr, 0, hdr_size);
    LittleEndian_putDW(hdr, 4, data_size);
    if (name && strlen(name) < sizeof(hdr) - 16)
        memcpy(hdr + 16, name, strlen(name) + 1);
    uint64_t off = (uint64_t)entry_sector * 256ULL;
    size_t write_hdr = hdr_size <= sizeof(hdr) ? hdr_size : 16;
    assert(pwrite(fd, hdr, write_hdr, (off_t)off) == (ssize_t)write_hdr);
    if (payload && payload_len > 0 && hdr_size <= sizeof(hdr)) {
        assert(pwrite(fd, payload, payload_len, (off_t)(off + hdr_size)) == (ssize_t)payload_len);
    }
    assert(close(fd) == 0);
}

int main(void) {
    char tmpdir[] = "/tmp/ald_alk_reg_XXXXXX";
    assert(mkdtemp(tmpdir) != NULL);
    char ald_path[256], big_ald_path[256], bad_ald_path[256], alk_path[256];
    snprintf(ald_path, sizeof(ald_path), "%s/small.ald", tmpdir);
    snprintf(big_ald_path, sizeof(big_ald_path), "%s/big_over2g.ald", tmpdir);
    snprintf(bad_ald_path, sizeof(bad_ald_path), "%s/bad.ald", tmpdir);
    snprintf(alk_path, sizeof(alk_path), "%s/test.alk", tmpdir);

    // 1. Valid small ALD: both mmapped and non-mmapped populate files[0].size & load payload
    const char *msg = "RanceALD!";
    write_ald(ald_path, 2, 32, (uint32_t)strlen(msg), "hello.dat", msg, strlen(msg), 4096);
    for (int m = 0; m < 2; m++) {
        int flags = m ? ARCHIVE_MMAP : 0;
        int err = 0;
        char *files[1] = { ald_path };
        struct archive *ar = ald_open(files, 1, flags, &err);
        assert(ar != NULL);
        struct ald_archive *ald = (struct ald_archive *)ar;
        assert(ald->files[0].size == 4096);
        struct archive_data *d = archive_get(ar, 0);
        assert(d != NULL);
        assert(strcmp(d->name, "hello.dat") == 0);
        assert(d->size == strlen(msg));
        assert(memcmp(d->data, msg, strlen(msg)) == 0);
        archive_free_data(d);
        archive_free(ar);
    }

    // 2. Corrupt ALD with huge hdr_size / data_size: rejected cleanly in BOTH mmapped and non-mmapped modes!
    write_ald(bad_ald_path, 2, 0x70000000u, 16, NULL, NULL, 0, 4096);
    for (int m = 0; m < 2; m++) {
        int err = 0;
        char *files[1] = { bad_ald_path };
        struct archive *ar = ald_open(files, 1, m ? ARCHIVE_MMAP : 0, &err);
        assert(ar != NULL);
        assert(archive_get(ar, 0) == NULL);
        archive_free(ar);
    }
    write_ald(bad_ald_path, 2, 32, 0x70000000u, "huge.dat", NULL, 0, 4096);
    for (int m = 0; m < 2; m++) {
        int err = 0;
        char *files[1] = { bad_ald_path };
        struct archive *ar = ald_open(files, 1, m ? ARCHIVE_MMAP : 0, &err);
        assert(ar != NULL);
        assert(archive_get(ar, 0) == NULL);
        archive_free(ar);
    }

    // 3. Sparse >2 GiB ALD: entry at sector 0x800001 (offset 0x80000100 = 2 GiB + 256 bytes, negative as int32!)
    if (sizeof(void *) >= 8) {
        const char *big_msg = "OVER_2GIB_OK";
        uint32_t over2g_sector = 0x800001u;
        uint64_t big_size = (uint64_t)over2g_sector * 256ULL + 4096ULL;
        write_ald(big_ald_path, over2g_sector, 32, (uint32_t)strlen(big_msg),
                  "over2g.bin", big_msg, strlen(big_msg), big_size);
        for (int m = 0; m < 2; m++) {
            int err = 0;
            char *files[1] = { big_ald_path };
            struct archive *ar = ald_open(files, 1, m ? ARCHIVE_MMAP : 0, &err);
            assert(ar != NULL);
            struct archive_data *d = archive_get(ar, 0);
            assert(d != NULL);
            assert(strcmp(d->name, "over2g.bin") == 0);
            assert(d->size == strlen(big_msg));
            assert(memcmp(d->data, big_msg, strlen(big_msg)) == 0);
            archive_free_data(d);
            archive_free(ar);
        }
        // Oversized data_size past EOF on >2 GiB file must also be rejected!
        write_ald(big_ald_path, over2g_sector, 32, 8192, "oob2g.bin", NULL, 0, big_size);
        for (int m = 0; m < 2; m++) {
            int err = 0;
            char *files[1] = { big_ald_path };
            struct archive *ar = ald_open(files, 1, m ? ARCHIVE_MMAP : 0, &err);
            assert(ar != NULL);
            assert(archive_get(ar, 0) == NULL);
            archive_free(ar);
        }
        unlink(big_ald_path);
    }

    // 4. ALK: reject nr_files > (file_size - 8) / 8 and truncated files before xcalloc
    {
        uint8_t bad_alk[16] = { 'A', 'L', 'K', '0', 0, 0, 0, 0x10, 0 }; // nr_files = 0x10000000
        FILE *fp = fopen(alk_path, "wb");
        assert(fp && fwrite(bad_alk, 1, sizeof(bad_alk), fp) == sizeof(bad_alk) && fclose(fp) == 0);
        int err = 0;
        assert(alk_open(alk_path, 0, &err) == NULL);
        assert(err == ARCHIVE_BAD_ARCHIVE_ERROR);

        // Truncated (< 8 bytes)
        fp = fopen(alk_path, "wb");
        assert(fp && fwrite("ALK0", 1, 4, fp) == 4 && fclose(fp) == 0);
        err = 0;
        assert(alk_open(alk_path, 0, &err) == NULL);
        assert(err == ARCHIVE_BAD_ARCHIVE_ERROR);

        // Valid ALK with 1 entry
        uint8_t good_alk[32] = {0};
        memcpy(good_alk, "ALK0", 4);
        LittleEndian_putDW(good_alk, 4, 1);  // nr_files = 1
        LittleEndian_putDW(good_alk, 8, 16); // off = 16
        LittleEndian_putDW(good_alk, 12, 5); // size = 5
        memcpy(good_alk + 16, "HELLO", 5);
        fp = fopen(alk_path, "wb");
        assert(fp && fwrite(good_alk, 1, sizeof(good_alk), fp) == sizeof(good_alk) && fclose(fp) == 0);
        for (int m = 0; m < 2; m++) {
            err = 0;
            struct alk_archive *alk = alk_open(alk_path, m ? ARCHIVE_MMAP : 0, &err);
            assert(alk != NULL);
            struct archive_data *d = archive_get(&alk->ar, 0);
            assert(d != NULL && d->size == 5 && memcmp(d->data, "HELLO", 5) == 0);
            archive_free_data(d);
            archive_free(&alk->ar);
        }
    }

    unlink(ald_path);
    unlink(bad_ald_path);
    unlink(alk_path);
    rmdir(tmpdir);
    puts("OK");
    return 0;
}
"""
        out = compile_and_run_c(
            harness,
            sources=[*LIBSYS4_CORE, LIBSYS4_SRC / "ald.c", LIBSYS4_SRC / "alk.c", LIBSYS4_SRC / "archive.c"],
            include_dirs=[LIBSYS4_INC, LIBSYS4_SRC],
            ldflags=["-lz", "-lm"],
        )
        self.assertEqual(out, "OK")

    def test_03_xsystem35_s39ain_bounds_and_cleanup(self):
        """Finding 9 (s39ain.c): bounds checks against end, memchr, count caps, and s39ain_fini cleanup."""
        harness = r"""
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "portab.h"
#include "LittleEndian.h"
#include "s39ain.h"
#include "xsystem35.h"

void s39ain_fini(S39AIN *ain);

// Minimal stubs required by s39ain.c
static int g_v_set_names_calls = 0;
static int g_v_set_names_last_cnt = -1;
static int g_resolve_calls = 0;

void sys_message(int lv, char *fmt, ...) { (void)lv; (void)fmt; }
char *fc_resolve_existing_path(const char *path) { return path ? strdup(path) : NULL; }
void v_set_names(int cnt, char **names) {
    (void)names;
    g_v_set_names_calls++;
    g_v_set_names_last_cnt = cnt;
}
bool sys_isCharacterEncodingLocked(void) { return true; }
void sys_setDefaultCharacterEncoding(CharacterEncoding e, bool locked) { (void)e; (void)locked; }
void resolve_module(S39AIN_DLLINF *dll) { (void)dll; g_resolve_calls++; }

struct buf { uint8_t *d; size_t len, cap; };
static void b_add(struct buf *b, const void *p, size_t n) {
    if (b->len + n > b->cap) {
        size_t nc = b->cap ? b->cap * 2 : 128;
        while (nc < b->len + n) nc *= 2;
        b->d = realloc(b->d, nc);
        b->cap = nc;
    }
    memcpy(b->d + b->len, p, n);
    b->len += n;
}
static void b_u32(struct buf *b, uint32_t v) {
    uint8_t t[4] = { v & 0xff, (v >> 8) & 0xff, (v >> 16) & 0xff, (v >> 24) & 0xff };
    b_add(b, t, 4);
}
static void b_u16(struct buf *b, uint16_t v) {
    uint8_t t[2] = { v & 0xff, (v >> 8) & 0xff };
    b_add(b, t, 2);
}
static void b_cstr(struct buf *b, const char *s) { b_add(b, s, strlen(s) + 1); }

static void write_encoded_s39ain(const char *path, const struct buf *plain) {
    uint8_t *enc = malloc(plain->len);
    assert(enc != NULL);
    memcpy(enc, plain->d, plain->len);
    // Inverse of decode (rol 2) is ror 2 on bytes 4..len-1
    for (size_t i = 4; i < plain->len; i++) {
        uint8_t x = enc[i];
        enc[i] = (uint8_t)((x >> 2) | (x << 6));
    }
    FILE *fp = fopen(path, "wb");
    assert(fp && fwrite(enc, 1, plain->len, fp) == plain->len && fclose(fp) == 0);
    free(enc);
}

int main(void) {
    char tmpdir[] = "/tmp/s39ain_reg_XXXXXX";
    assert(mkdtemp(tmpdir) != NULL);
    char path[256];
    snprintf(path, sizeof(path), "%s/System39.ain", tmpdir);

    // 1. Valid AIN with DLL, FUNC, VARI, MSGI
    {
        struct buf b = {0};
        b_add(&b, "AIN\0", 4); b_u32(&b, 0);
        b_add(&b, "HEL0", 4); b_u32(&b, 0);
        b_u32(&b, 1); // 1 DLL
        b_cstr(&b, "MockDLL");
        b_u32(&b, 1); // 1 function
        b_cstr(&b, "DoThing");
        b_u32(&b, 2); b_u32(&b, 1); b_u32(&b, 2);
        b_add(&b, "FUNC", 4); b_u32(&b, 0); b_u32(&b, 1);
        b_cstr(&b, "MainFn"); b_u16(&b, 3); b_u32(&b, 42);
        b_add(&b, "VARI", 4); b_u32(&b, 0); b_u32(&b, 1);
        b_cstr(&b, "g_hp");
        b_add(&b, "MSGI", 4); b_u32(&b, 0); b_u32(&b, 1);
        b_cstr(&b, "Hello!");
        write_encoded_s39ain(path, &b);
        free(b.d);

        S39AIN ain;
        g_v_set_names_calls = 0;
        g_resolve_calls = 0;
        assert(s39ain_init(path, &ain));
        assert(ain.dllnum == 1 && strcmp(ain.dll[0].name, "MockDLL") == 0);
        assert(ain.dll[0].function_num == 1 && ain.dll[0].function[0].argc == 2);
        assert(ain.fncnum == 1 && ain.fnc[0].page == 3 && ain.fnc[0].index == 42);
        assert(ain.varnum == 1 && strcmp(ain.var[0], "g_hp") == 0);
        assert(ain.msgnum == 1 && strcmp(ain.msg[0], "Hello!") == 0);
        assert(g_v_set_names_calls == 1 && g_v_set_names_last_cnt == 1);
        assert(g_resolve_calls == 1);
        s39ain_fini(&ain);
    }

    // 2. Huge dllnum -> rejected cleanly without OOM
    {
        struct buf b = {0};
        b_add(&b, "AIN\0", 4); b_u32(&b, 0);
        b_add(&b, "HEL0", 4); b_u32(&b, 0);
        b_u32(&b, 0x10000000u);
        write_encoded_s39ain(path, &b);
        free(b.d);
        S39AIN ain;
        assert(!s39ain_init(path, &ain));
        assert(ain.dll == NULL && ain.dllnum == 0);
    }

    // 3. Unterminated string in DLL name (no NUL before end) -> rejected without OOB read
    {
        struct buf b = {0};
        b_add(&b, "AIN\0", 4); b_u32(&b, 0);
        b_add(&b, "HEL0", 4); b_u32(&b, 0);
        b_u32(&b, 1);
        b_add(&b, "NONULSTRING", 11);
        write_encoded_s39ain(path, &b);
        free(b.d);
        S39AIN ain;
        assert(!s39ain_init(path, &ain));
        assert(ain.dll == NULL && ain.dllnum == 0);
    }

    // 4. Valid DLL + VARI followed by corrupt MSGI -> cleans up all allocations and NEVER calls v_set_names!
    {
        struct buf b = {0};
        b_add(&b, "AIN\0", 4); b_u32(&b, 0);
        b_add(&b, "HEL0", 4); b_u32(&b, 0);
        b_u32(&b, 1); b_cstr(&b, "D"); b_u32(&b, 1); b_cstr(&b, "F"); b_u32(&b, 1); b_u32(&b, 7);
        b_add(&b, "VARI", 4); b_u32(&b, 0); b_u32(&b, 1); b_cstr(&b, "v0");
        b_add(&b, "MSGI", 4); b_u32(&b, 0); b_u32(&b, 5000); // impossible msgnum!
        write_encoded_s39ain(path, &b);
        free(b.d);
        S39AIN ain;
        g_v_set_names_calls = 0;
        assert(!s39ain_init(path, &ain));
        assert(g_v_set_names_calls == 0);
        assert(ain.dll == NULL && ain.var == NULL && ain.msg == NULL);
    }

    unlink(path);
    rmdir(tmpdir);
    puts("OK");
    return 0;
}
"""
        out = compile_and_run_c(
            harness,
            sources=[XS35_SRC / "s39ain.c", XS35_SRC / "utfsjis.c"],
            include_dirs=[XS35_SRC, XS35_MODS],
            cflags=["-DXSYSTEM35_SDL_VERSION=2", "-DALICEHUB_IOS", "-Wno-pointer-sign", *pkg_flags("sdl2", mode="--cflags")],
            ldflags=[*pkg_flags("sdl2", mode="--libs"), "-lm"],
            extra_files={"config.h": '#define VERSION "test"\n#define ENABLE_SDL2 1\n'},
        )
        self.assertEqual(out, "OK")

    def test_04_xsystem35_pms_qnt_vsp_bounds_and_cg_static_link(self):
        """Finding 9 (pms/qnt/vsp/cg): crafted CG bounds + static libsrc_lib.a strong override of cg.c."""
        harness = r"""
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>
#include "portab.h"
#include "LittleEndian.h"
#include "nact.h"
#include "cg.h"
#include "pms.h"
#include "qnt.h"
#include "vsp.h"
#include "ald_manager.h"

NACTINFO nact_storage;
NACTINFO *nact = &nact_storage;

static uint8_t *g_ald_data = NULL;
static size_t g_ald_size = 0;
dridata *ald_getdata(DRIFILETYPE type, int no) {
    (void)type; (void)no;
    if (!g_ald_data) return NULL;
    dridata *d = calloc(1, sizeof(dridata));
    d->data = (char *)g_ald_data;
    d->size = (int)g_ald_size;
    return d;
}
void ald_freedata(dridata *d) { free(d); }
bool bmp256_checkfmt(uint8_t *d) { (void)d; return false; }
bool bmp16m_checkfmt(uint8_t *d) { (void)d; return false; }
bool jpeg_checkfmt(uint8_t *d) { (void)d; return false; }
cgdata *bmp256_extract(uint8_t *d) { (void)d; return NULL; }
cgdata *bmp16m_extract(uint8_t *d) { (void)d; return NULL; }
cgdata *jpeg_extract(uint8_t *d, size_t s) { (void)d; (void)s; return NULL; }
void ags_drawCg(cgdata *cg, int x, int y, int br, int sc, bool ab) { (void)cg;(void)x;(void)y;(void)br;(void)sc;(void)ab; }
void ags_updateArea(int x, int y, int w, int h) { (void)x;(void)y;(void)w;(void)h; }
void ags_setPalettes(SDL_Color *p, int s, int c) { (void)p;(void)s;(void)c; }
void ags_setPaletteToSystem(int s, int c) { (void)s;(void)c; }
void ags_alpha_setPixel(int x, int y, int w, int h, uint8_t *b) { (void)x;(void)y;(void)w;(void)h;(void)b; }
void ags_drawCgAlphaMap(cgdata *cg, int x, int y) { (void)cg;(void)x;(void)y; }
FILE *fc_open(const char *f, char m) { (void)f;(void)m; return NULL; }
void sys_exit(int c) { (void)c; abort(); }
void sys_error(char *fmt, ...) { (void)fmt; abort(); }
void sys_message(int lv, char *fmt, ...) { (void)lv; (void)fmt; }

static void put_le32(uint8_t *b, size_t off, uint32_t v) {
    b[off+0] = v & 0xff; b[off+1] = (v >> 8) & 0xff;
    b[off+2] = (v >> 16) & 0xff; b[off+3] = (v >> 24) & 0xff;
}
static void put_le16(uint8_t *b, size_t off, uint16_t v) {
    b[off+0] = v & 0xff; b[off+1] = (v >> 8) & 0xff;
}

int main(void) {
    nact->ags.world_depth = 24;
    cg_init();

    // --- 1. PMS8 & PMS16 crafted inputs ---
    uint8_t tiny[8] = { 'P', 'M', 0, 0, 0, 0, 8, 0 };
    assert(!pms256_checkfmt_sized(tiny, sizeof(tiny)));
    assert(pms256_extract_sized(tiny, sizeof(tiny)) == NULL);

    // Via cg_get_info -> proves strong pms256_checkfmt_sized from libsrc_lib.a overrode cg.c weak fallback!
    g_ald_data = tiny;
    g_ald_size = sizeof(tiny);
    SDL_Rect info = {1, 1, 1, 1};
    cg_get_info(0, &info);
    assert(info.w == 0 && info.h == 0);

    // Zero dims & overflow dims rejected
    uint8_t bad_pms[64] = {0};
    bad_pms[0] = 'P'; bad_pms[1] = 'M'; bad_pms[6] = 8;
    put_le32(bad_pms, 24, 0); put_le32(bad_pms, 28, 4);
    assert(!pms256_checkfmt_sized(bad_pms, sizeof(bad_pms)));
    put_le32(bad_pms, 24, 0x40000); put_le32(bad_pms, 28, 0x40000);
    assert(!pms256_checkfmt_sized(bad_pms, sizeof(bad_pms)));

    // PMS8 backward lookback on row 0 (0xff, 0xfe) + oversized RLE run (0xfd, 0xfc) -> ZERO heap underflow/overflow!
    {
        uint8_t buf[1024] = {0};
        buf[0] = 'P'; buf[1] = 'M'; buf[6] = 8;
        put_le32(buf, 24, 4);  // w = 4
        put_le32(buf, 28, 2);  // h = 2
        put_le32(buf, 36, 44); // palette at 44 (768 bytes -> ends at 812)
        put_le32(buf, 32, 812); // pixel data at 812
        // Row 0: 0xff count=255 (lookback on row 0 + huge run clamped to 4)
        // Row 1: 0xfe count=255 (2-row lookback on row 1 + huge run clamped to 4)
        buf[812] = 0xff; buf[813] = 255;
        buf[814] = 0xfe; buf[815] = 255;
        cgdata *cg = pms256_extract_sized(buf, 816);
        assert(cg != NULL && cg->width == 4 && cg->height == 2);
        for (int i = 0; i < 8; i++) assert(cg->pic[i] == 0);
        cgdata_free(cg);

        // OOB palette offset rejected
        put_le32(buf, 36, 900);
        assert(pms256_extract_sized(buf, 950) == NULL);
    }

    // PMS16 backward lookbacks (0xfb, 0xfa, 0xff, 0xfe) + 0xf9 clamped run + valid pixel check
    {
        uint8_t buf[128] = {0};
        buf[0] = 'P'; buf[1] = 'M'; buf[6] = 16;
        put_le32(buf, 24, 3);  // w = 3
        put_le32(buf, 28, 2);  // h = 2
        put_le32(buf, 32, 48); // dp = 48
        put_le32(buf, 36, 0);  // no alpha
        size_t o = 48;
        buf[o++] = 0xfb; // row 0 col 0 lookback (loc < scanline + 1) -> 0
        buf[o++] = 0xfa; // row 0 col 1 lookback (loc < scanline) -> 0
        buf[o++] = 0xfd; buf[o++] = 250; buf[o++] = 0x34; buf[o++] = 0x12; // run clamped to 1
        // row 1: 0xf9 run of 5 pixels (clamped to 3, consumes all 5 input lo bytes)
        buf[o++] = 0xf9; buf[o++] = 4; buf[o++] = 0xe0;
        buf[o++] = 0x01; buf[o++] = 0x02; buf[o++] = 0x03; buf[o++] = 0x04; buf[o++] = 0x05;
        cgdata *cg = pms64k_extract_sized(buf, o);
        assert(cg != NULL && cg->width == 3 && cg->height == 2);
        uint16_t *px = (uint16_t *)cg->pic;
        assert(px[0] == 0 && px[1] == 0 && px[2] == 0x1234);
        cgdata_free(cg);
    }

    // --- 2. QNT crafted + valid odd-dimension v1 QNT with alpha ---
    {
        uint8_t bad_qnt[12] = { 'Q', 'N', 'T', 0 };
        assert(!qnt_checkfmt_sized(bad_qnt, sizeof(bad_qnt)));
        assert(qnt_extract_sized(bad_qnt, sizeof(bad_qnt)) == NULL);

        // Oversized pixel_size rejected
        uint8_t hdr_oob[64] = { 'Q', 'N', 'T', 0 };
        put_le32(hdr_oob, 4, 0); // v0
        put_le32(hdr_oob, 16, 4); put_le32(hdr_oob, 20, 4);
        put_le32(hdr_oob, 32, 99999);
        assert(qnt_extract_sized(hdr_oob, sizeof(hdr_oob)) == NULL);

        // Valid v1 odd-dimension (3x3) QNT with alpha
        uint8_t raw_pix[4 * 4 * 3] = {0};
        uint8_t raw_alp[4 * 4] = {0};
        raw_alp[0] = 0x80;
        uint8_t comp_pix[256], comp_alp[256];
        uLongf cplen = sizeof(comp_pix), calen = sizeof(comp_alp);
        assert(compress(comp_pix, &cplen, raw_pix, sizeof(raw_pix)) == Z_OK);
        assert(compress(comp_alp, &calen, raw_alp, sizeof(raw_alp)) == Z_OK);

        size_t total = 48 + cplen + calen;
        uint8_t *qbuf = calloc(total, 1);
        qbuf[0] = 'Q'; qbuf[1] = 'N'; qbuf[2] = 'T';
        put_le32(qbuf, 4, 1);  // v1
        put_le32(qbuf, 8, 48); // hdr_size
        put_le32(qbuf, 20, 3); // w = 3 (odd!)
        put_le32(qbuf, 24, 3); // h = 3 (odd!)
        put_le32(qbuf, 28, 24);
        put_le32(qbuf, 36, (uint32_t)cplen);
        put_le32(qbuf, 40, (uint32_t)calen);
        memcpy(qbuf + 48, comp_pix, cplen);
        memcpy(qbuf + 48 + cplen, comp_alp, calen);

        cgdata *cg = qnt_extract_sized(qbuf, total);
        assert(cg != NULL && cg->width == 3 && cg->height == 3 && cg->alpha != NULL);
        assert(cg->alpha[0] == 0x80);
        cgdata_free(cg);

        // Truncated by 1 byte -> rejected!
        assert(qnt_extract_sized(qbuf, total - 1) == NULL);
        free(qbuf);
    }

    // --- 3. VSP crafted (short buffer, w=0, RLE overflow on 0x02/0x01/0x00) + valid ---
    {
        uint8_t short_vsp[16] = {0};
        put_le16(short_vsp, 4, 1); put_le16(short_vsp, 6, 4);
        assert(!vsp_checkfmt_sized(short_vsp, sizeof(short_vsp)));

        // Zero width rejected
        uint8_t zero_vsp[0x40] = {0};
        put_le16(zero_vsp, 4, 0); put_le16(zero_vsp, 6, 4);
        assert(!vsp_checkfmt_sized(zero_vsp, sizeof(zero_vsp)));

        // RLE overflow in opcode 0x02 (pair repeat l=256 on height=3) + 0x00 on col 0 -> ZERO heap overflow/UB!
        uint8_t vbuf[0x50] = {0};
        put_le16(vbuf, 0, 0); put_le16(vbuf, 2, 0);
        put_le16(vbuf, 4, 1); // xw = 1 (8 px wide)
        put_le16(vbuf, 6, 3); // yw = 3
        size_t o = 0x3a;
        vbuf[o++] = 0x02; vbuf[o++] = 255; vbuf[o++] = 0xaa; vbuf[o++] = 0x55; // plane 0: overflows 3!
        vbuf[o++] = 0x00; vbuf[o++] = 255; // plane 1: copy bp on col 0 + overflows 3!
        vbuf[o++] = 0x01; vbuf[o++] = 255; vbuf[o++] = 0xff; // plane 2: memset overflows 3!
        vbuf[o++] = 0x03; vbuf[o++] = 255; // plane 3: copy plane 0 + overflows 3!
        cgdata *cg = vsp_extract_sized(vbuf, o);
        assert(cg != NULL && cg->width == 8 && cg->height == 3);
        cgdata_free(cg);
    }

    puts("OK");
    return 0;
}
"""
        with tempfile.TemporaryDirectory(prefix="global_review_cg_static_") as tmp:
            td = Path(tmp)
            (td / "config.h").write_text('#define VERSION "test"\n#define ENABLE_SDL2 1\n', encoding="utf-8")
            (td / "harness.c").write_text(harness, encoding="utf-8")
            sdl_cflags = pkg_flags("sdl2", mode="--cflags")
            sdl_libs = pkg_flags("sdl2", mode="--libs")
            base_cflags = [
                "-std=gnu11", "-O2", "-ffunction-sections", "-fdata-sections",
                "-D_DEFAULT_SOURCE", "-DXSYSTEM35_SDL_VERSION=2", "-Wno-pointer-sign",
                "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
                f"-I{td}", f"-I{XS35_SRC}", *sdl_cflags,
            ]
            # Build pms.o, qnt.o, vsp.o into static archive libsrc_lib.a (mirroring xsystem35/src/CMakeLists.txt!)
            objs = []
            for src in (XS35_SRC / "pms.c", XS35_SRC / "qnt.c", XS35_SRC / "vsp.c"):
                obj = td / (src.stem + ".o")
                res = subprocess.run(["gcc", *base_cflags, "-c", str(src), "-o", str(obj)], capture_output=True, text=True)
                self.assertEqual(res.returncode, 0, msg=res.stderr)
                objs.append(str(obj))
            lib_a = td / "libsrc_lib.a"
            res = subprocess.run(["ar", "rcs", str(lib_a), *objs], capture_output=True, text=True)
            self.assertEqual(res.returncode, 0, msg=res.stderr)

            bin_path = td / "cg_test"
            cmd = [
                "gcc", *base_cflags, "-Wl,--gc-sections",
                str(td / "harness.c"),
                str(XS35_SRC / "cg.c"),
                str(XS35_SRC / "cache.c"),
                str(XS35_SRC / "variable.c"),
                str(XS35_SRC / "utfsjis.c"),
                str(lib_a),
                "-o", str(bin_path),
                *sdl_libs, "-lz", "-lm",
            ]
            comp = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(comp.returncode, 0, msg=comp.stderr)
            run = subprocess.run([str(bin_path)], capture_output=True, text=True, timeout=30)
            self.assertEqual(run.returncode, 0, msg=f"STDERR:\n{run.stderr}\nSTDOUT:\n{run.stdout}")
            self.assertEqual(run.stdout.strip(), "OK")

    def test_05_xsystem35_savedata_atomic_and_bounds_plus_font_fini(self):
        """Findings 5, 11, 12: xsystem35 savedata.c atomic staging, load_vars/strs guards, filecheck .bak, font_fini."""
        harness = r"""
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "portab.h"
#include "savedata.h"
#include "scenario.h"
#include "filecheck.h"
#include "variable.h"
#include "xsystem35.h"

NACTINFO nact_storage;
NACTINFO *nact = &nact_storage;

static int g_fail_rename = 0;
static int g_rename_calls = 0;
int __real_rename(const char *oldpath, const char *newpath);
int __wrap_rename(const char *oldpath, const char *newpath) {
    g_rename_calls++;
    if (g_fail_rename) {
        errno = EIO;
        return -1;
    }
    return __real_rename(oldpath, newpath);
}

// Stubs required by savedata.c
void sys_message(int lv, char *fmt, ...) { (void)lv; (void)fmt; }
void sys_error(char *fmt, ...) { (void)fmt; abort(); }
void sys_exit(int c) { (void)c; abort(); }
int sl_page = 0;
int sl_index = 0;
bool sl_jmpFar2(int p, int i) { sl_page = p; sl_index = i; return true; }
uint8_t *sl_saveStack(enum save_format format, int *size) { (void)format; *size = 0; return NULL; }
void sl_loadStack(enum save_format format, uint8_t *data, int size) { (void)format; (void)data; (void)size; }
void sl_getStackInfo(struct stack_info *info) { memset(info, 0, sizeof(*info)); }
struct stack_frame_info *sl_next_stack_frame(struct stack_frame_info *f) { (void)f; return NULL; }

static void read_file_all(const char *path, char *out, size_t cap, size_t *len_out) {
    FILE *fp = fopen(path, "rb");
    assert(fp != NULL);
    *len_out = fread(out, 1, cap, fp);
    fclose(fp);
}

int main(void) {
    char tmpdir[] = "/tmp/xs35_save_reg_XXXXXX";
    assert(mkdtemp(tmpdir) != NULL);
    fc_init(tmpdir);
    v_init();
    svar_init(16);

    char save_path[256], tmp_path[272];
    snprintf(save_path, sizeof(save_path), "%s/slot0.asd", tmpdir);
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", save_path);
    nact->files.save_fname[0] = save_path;

    // 1. Atomic save_saveAll succeeds via .tmp + rename, leaving no .tmp
    g_fail_rename = 0;
    g_rename_calls = 0;
    assert(save_saveAll(0) == SAVE_SAVEOK1);
    assert(g_rename_calls >= 1);
    assert(access(save_path, F_OK) == 0);
    assert(access(tmp_path, F_OK) != 0);

    // Replace save_path with known sentinel bytes, then fail rename() on overwrite
    const char *sentinel = "ORIGINAL_SAVE_BYTES_MUST_SURVIVE";
    {
        FILE *fp = fopen(save_path, "wb");
        assert(fp && fwrite(sentinel, 1, strlen(sentinel), fp) == strlen(sentinel) && fclose(fp) == 0);
    }
    g_fail_rename = 1;
    assert(save_saveAll(0) == SAVE_SAVEERR);
    g_fail_rename = 0;
    // Original save file MUST remain untouched and .tmp MUST be cleaned up!
    assert(access(tmp_path, F_OK) != 0);
    char check[128] = {0};
    size_t clen = 0;
    read_file_all(save_path, check, sizeof(check), &clen);
    assert(clen == strlen(sentinel) && memcmp(check, sentinel, clen) == 0);

    // 2. load_vars_from_file bounds guards (Finding 11)
    assert(v_allocatePage(1, 4, true));
    struct VarRef bad_null = { .var = 1, .page = 2, .index = 0 }; // unallocated page 2
    struct VarRef bad_neg_page = { .var = 1, .page = -1, .index = 0 };
    struct VarRef bad_oob_page = { .var = 1, .page = 256, .index = 0 };
    struct VarRef bad_neg_idx = { .var = 1, .page = 1, .index = -1 };
    struct VarRef good_ref = { .var = 1, .page = 1, .index = 0 };

    assert(load_vars_from_file("vars.dat", NULL, 2) == SAVE_LOADERR);
    assert(load_vars_from_file("vars.dat", &bad_null, 2) == SAVE_LOADERR);
    assert(load_vars_from_file("vars.dat", &bad_neg_page, 2) == SAVE_LOADERR);
    assert(load_vars_from_file("vars.dat", &bad_oob_page, 2) == SAVE_LOADERR);
    assert(load_vars_from_file("vars.dat", &bad_neg_idx, 2) == SAVE_LOADERR);
    assert(load_vars_from_file("vars.dat", &good_ref, 0) == SAVE_LOADERR);
    assert(load_vars_from_file("vars.dat", &good_ref, -10) == SAVE_LOADERR);

    // Round-trip valid vars + clamped cnt > slice
    varPage[1].value[0] = 111;
    varPage[1].value[1] = 222;
    varPage[1].value[2] = 333;
    varPage[1].value[3] = 444;
    assert(save_vars_to_file("vars.dat", &good_ref, 4) == SAVE_SAVEOK0);
    memset(varPage[1].value, 0, 4 * sizeof(vmvar_t));
    assert(load_vars_from_file("vars.dat", &good_ref, 1000) == SAVE_LOADOK);
    assert(varPage[1].value[0] == 111 && varPage[1].value[3] == 444);

    // 3. load_strs_from_file bounds guards (Finding 11): cnt <= 0 and empty 0-byte file
    assert(load_strs_from_file("strs.dat", 0, 0) == SAVE_LOADERR);
    assert(load_strs_from_file("strs.dat", 0, -5) == SAVE_LOADERR);
    char empty_path[256];
    snprintf(empty_path, sizeof(empty_path), "%s/empty.dat", tmpdir);
    {
        FILE *fp = fopen(empty_path, "wb");
        assert(fp && fclose(fp) == 0);
    }
    assert(load_strs_from_file("empty.dat", 0, 1) == SAVE_LOADERR);

    // Valid string round-trip
    svar_set(0, "Alice");
    svar_set(1, "Sill");
    assert(save_strs_to_file("strs.dat", 0, 2) == 0);
    svar_set(0, ""); svar_set(1, "");
    assert(load_strs_from_file("strs.dat", 0, 2) == 0);
    assert(strcmp(svar_get(0), "Alice") == 0 && strcmp(svar_get(1), "Sill") == 0);

    // Cleanup temp dir
    unlink(save_path);
    unlink(empty_path);
    char vpath[256], spath[256];
    snprintf(vpath, sizeof(vpath), "%s/vars.dat", tmpdir);
    snprintf(spath, sizeof(spath), "%s/strs.dat", tmpdir);
    unlink(vpath);
    unlink(spath);
    fc_fini();
    v_reset();
    rmdir(tmpdir);
    puts("OK");
    return 0;
}
"""
        out = compile_and_run_c(
            harness,
            sources=[
                XS35_SRC / "savedata.c",
                XS35_SRC / "filecheck.c",
                XS35_SRC / "variable.c",
                XS35_SRC / "utfsjis.c",
            ],
            include_dirs=[XS35_SRC],
            cflags=["-DXSYSTEM35_SDL_VERSION=2", "-Wno-pointer-sign", *pkg_flags("sdl2", mode="--cflags")],
            ldflags=["-Wl,--wrap=rename", *pkg_flags("sdl2", mode="--libs"), "-lm"],
            extra_files={"config.h": '#define VERSION "test"\n#define ENABLE_SDL2 1\n'},
        )
        self.assertEqual(out, "OK")

        # Verify Finding 12: font_fini() is outside if (graphics_started) in xsystem35.c
        xs35_src = (XS35_SRC / "xsystem35.c").read_text(encoding="utf-8")
        m = re.search(
            r"if\s*\(graphics_started\)\s*\{([^}]*)\}\s*else\s*\{([^}]*)\}\s*font_fini\(\);",
            xs35_src,
            re.DOTALL,
        )
        self.assertIsNotNone(m, "font_fini() must be called unconditionally after if (graphics_started) { ... } else { ... }")
        self.assertNotIn("font_fini()", m.group(1))

        # Verify Finding 5 Windows .bak in filecheck.c
        fc_src = (XS35_SRC / "filecheck.c").read_text(encoding="utf-8")
        self.assertIn("#if defined(__SWITCH__) || defined(_WIN32)", fc_src)
        self.assertIn("MoveFileExW(wsrc, wdst, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)", fc_src)

    def test_06_xsystem4_save_native_flat_proxy_cgs(self):
        """Finding 3: save_native.inc CFlatSprite FLAT_LIB_CG check, proxy_cg_names, intra-FLAT fallback & round-trip."""
        harness = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "system4.h"
#include "system4/ain.h"
#include "system4/cg.h"
#include "system4/flat.h"
#include "system4/hashtable.h"
#include "system4/string.h"
#include "gfx/gfx.h"
#include "asset_manager.h"
#include "hll/iarray.h"
#include "parts.h"
#include "parts_internal.h"
#include "reign.h"
#include "sact.h"
#include "scene.h"
#include "vm.h"
#include "vm/heap.h"
#include "vm/page.h"
#include "xsystem4.h"

struct ain *ain = NULL;
static struct ain_hll_function mock_pe_funcs[2] = {
    { .name = "SaveBackScene" },
    { .name = "SetWantSaveBackScene" },
};
static struct ain_library mock_libs[1] = {
    { .name = "PartsEngine", .nr_functions = 2, .functions = mock_pe_funcs },
};
static struct ain mock_ain = {
    .version = 7,
    .nr_libraries = 1,
    .libraries = mock_libs,
};
struct config config = { .view_width = 1024, .view_height = 768 };
bool game_rance10 = false;
bool game_okusama = false;
bool parts_began_click = false;
float parts_message_window_mul_color_rate = 1.0f;
float parts_message_window_alpha_rate = 1.0f;
bool scene_is_dirty = false;
uint64_t parts_render_gen = 1;

static int g_deleted_textures = 0;
static GLuint g_next_tex_handle = 100;

void glBindTexture(GLenum target, GLuint tex) { (void)target;(void)tex; }
void glGetTexParameteriv(GLenum target, GLenum pname, GLint *params) { (void)target;(void)pname; *params = GL_LINEAR; }
void glTexParameteri(GLenum target, GLenum pname, GLint param) { (void)target;(void)pname;(void)param; }
void glGetIntegerv(GLenum pname, GLint *params) { (void)pname; *params = 0; }
void glGenerateMipmap(GLenum target) { (void)target; }
bool gfx_texture_is_alive(Texture *t) { return t && t->handle != 0; }
void *gfx_get_pixels(Texture *t) { (void)t; return NULL; }
bool parts_input_is_busy(void) { return false; }
void PE_UpdateInputState(int t) { (void)t; }
void PE_ReleaseActivities(void) {}
void parts_text_rerender_all(struct parts *p, struct parts_text *t) { (void)p;(void)t; }
void parts_text_flush_idle_glyphs(void) {}
void parts_widget_rebuild_label(struct parts *p) { (void)p; }
void parts_scrollbar_hitbox(struct parts *p, int st, Rectangle *r) { (void)p;(void)st; memset(r, 0, sizeof(*r)); }
bool parts_message_window_update(struct parts *p, int ms) { (void)p;(void)ms; return false; }
void parts_message_window_rebuild_text(struct parts *p) { (void)p; }
void parts_message_window_free(struct parts *p) { (void)p; }
void parts_message_window_create(struct parts *p) { (void)p; }
void parts_widget_create(struct parts *p) { (void)p; }
void parts_checkbox_create(struct parts *p) { (void)p; }
void parts_panel_create(struct parts *p) { (void)p; }
void parts_scrollbar_create(struct parts *p, bool h) { (void)p;(void)h; }
void parts_sliderbar_create(struct parts *p, bool h) { (void)p;(void)h; }
bool parts_flat_hittest(struct parts_flat *f, float x, float y) { (void)f;(void)x;(void)y; return false; }
void parts_flat_recover_widget_skin(struct parts_flat *f, bool s) { (void)f;(void)s; }
void parts_update_layout_tree(struct parts *p) { (void)p; }
void parts_get_layout_size(struct parts *p, int *w, int *h) { (void)p; *w = 0; *h = 0; }
void parts_scrollbar_update_links(void) {}
void parts_scrollbar_notify_changes(void) {}
bool parts_cg_async_is_enabled(void) { return false; }
void parts_text_set_cache_limit(int n) { (void)n; }
void parts_cproc_set_cache_budget(size_t b, int n) { (void)b;(void)n; }
void parts_flat_set_idle_limit(int n) { (void)n; }
void parts_flat_set_idle_vram_budget(size_t b) { (void)b; }
void _vm_error(const char *fmt, ...) { fprintf(stderr, "VM_ERROR: %s\n", fmt); abort(); }
enum ain_data_type array_type(enum ain_data_type t) { return t; }
char *savedir_path(const char *filename) { return strdup(filename ? filename : ""); }
struct cg *cg_load_file(const char *path) { (void)path; return NULL; }
const char *display_sjis0(const char *s) { return s ? s : ""; }
void audio_update(void) {}
bool gfx_remap_texture(struct texture *t) { return t && t->handle != 0; }
struct parts_state *parts_display_state(struct parts *p) { return &p->states[p->state]; }
struct sact_sprite *sact_try_get_sprite(int sp) { (void)sp; return NULL; }
struct RE_plugin *RE_get_plugin(int p) { (void)p; return NULL; }
void RE_plugin_save(struct RE_plugin *p, struct iarray_writer *w) { (void)p;(void)w; }
bool RE_plugin_load(struct RE_plugin *p, struct iarray_reader *r) { (void)p;(void)r; return false; }
struct RE_plugin *RE_plugin_new(enum RE_plugin_version v) { (void)v; return NULL; }
bool RE_plugin_bind(struct RE_plugin *p, int sp) { (void)p;(void)sp; return false; }
void scene_register_sprite(struct sprite *sp) { (void)sp; }
void scene_unregister_sprite(struct sprite *sp) { (void)sp; }
bool scene_sprite_check_z_order(struct sprite *sp, int z, int z2) { (void)sp;(void)z;(void)z2; return true; }
void scene_set_sprite_z(struct sprite *sp, int z) { sp->z = z; }
void scene_set_sprite_z2(struct sprite *sp, int z, int z2) { sp->z = z; sp->z2 = z2; }
void gfx_init_texture_blank(Texture *dst, int w, int h) { memset(dst, 0, sizeof(*dst)); dst->handle = g_next_tex_handle++; dst->w = w; dst->h = h; }
void gfx_init_texture_with_cg(Texture *dst, struct cg *cg) { memset(dst, 0, sizeof(*dst)); dst->handle = g_next_tex_handle++; dst->w = cg->metrics.w; dst->h = cg->metrics.h; }
void gfx_init_texture_with_pixels(Texture *dst, int w, int h, void *px) { (void)px; gfx_init_texture_blank(dst, w, h); }
void gfx_delete_texture(Texture *t) { if (t && t->handle) g_deleted_textures++; memset(t, 0, sizeof(*t)); }
void gfx_copy_main_surface(Texture *dst) { (void)dst; }
bool gfx_set_antialias(bool on) { (void)on; return false; }
void gfx_copy_with_alpha_map(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_render_texture(Texture *t, Rectangle *r) { (void)t;(void)r; }
void gfx_fill(Texture *dst, int x, int y, int w, int h, int r, int g, int b) { (void)dst;(void)x;(void)y;(void)w;(void)h;(void)r;(void)g;(void)b; }
void gfx_fill_amap(Texture *dst, int x, int y, int w, int h, int a) { (void)dst;(void)x;(void)y;(void)w;(void)h;(void)a; }
void gfx_fill_with_alpha(Texture *dst, int x, int y, int w, int h, int r, int g, int b, int a) { (void)dst;(void)x;(void)y;(void)w;(void)h;(void)r;(void)g;(void)b;(void)a; }
float gfx_size_text(struct text_style *ts, const char *str) { (void)ts; return (float)strlen(str) * 8.0f; }
int gfx_render_text(Texture *dst, float x, int y, char *str, struct text_style *ts, bool aa) { (void)dst;(void)x;(void)y;(void)str;(void)ts;(void)aa; return 0; }
void gfx_render_text_to_bitmap(Texture *dst, float x, float y, char *str, struct text_style *ts) { (void)dst;(void)x;(void)y;(void)str;(void)ts; }
void gfx_draw_line(Texture *dst, int x0, int y0, int x1, int y1, int r, int g, int b) { (void)dst;(void)x0;(void)y0;(void)x1;(void)y1;(void)r;(void)g;(void)b; }
void gfx_copy(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_copy_amap(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_copy_stretch(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh) { (void)dst;(void)dx;(void)dy;(void)dw;(void)dh;(void)src;(void)sx;(void)sy;(void)sw;(void)sh; }
void gfx_copy_stretch_amap(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh) { (void)dst;(void)dx;(void)dy;(void)dw;(void)dh;(void)src;(void)sx;(void)sy;(void)sw;(void)sh; }
void gfx_copy_reverse_LR(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_copy_reverse_UD(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_copy_rot_zoom(Texture *dst, Texture *src, int sx, int sy, int w, int h, float r, float z) { (void)dst;(void)src;(void)sx;(void)sy;(void)w;(void)h;(void)r;(void)z; }
void gfx_copy_grayscale(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_fill_multiply_color(Texture *dst, int x, int y, int w, int h, int r, int g, int b) { (void)dst;(void)x;(void)y;(void)w;(void)h;(void)r;(void)g;(void)b; }
void gfx_fill_screen(Texture *dst, int x, int y, int w, int h, int r, int g, int b) { (void)dst;(void)x;(void)y;(void)w;(void)h;(void)r;(void)g;(void)b; }
void gfx_copy_bright(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h, int rate) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h;(void)rate; }
void gfx_copy_use_amap_under(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h, int alpha) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h;(void)alpha; }
void gfx_copy_amap_max(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_copy_amap_min(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_copy_color_reverse(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_draw_rect(Texture *dst, int x, int y, int w, int h, int r, int g, int b) { (void)dst;(void)x;(void)y;(void)w;(void)h;(void)r;(void)g;(void)b; }
void gfx_copy_add_saturate(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_copy_sub_saturate(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_copy_blend(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h, int alpha) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h;(void)alpha; }
void gfx_copy_sprite(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h, SDL_Color c) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h;(void)c; }
void gfx_copy_amap_add(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_copy_amap_sub(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_copy_stretch_blend(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh, int a) { (void)dst;(void)dx;(void)dy;(void)dw;(void)dh;(void)src;(void)sx;(void)sy;(void)sw;(void)sh;(void)a; }
void gfx_copy_stretch_blend_screen(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh) { (void)dst;(void)dx;(void)dy;(void)dw;(void)dh;(void)src;(void)sx;(void)sy;(void)sw;(void)sh; }
void gfx_copy_stretch_with_alpha_map(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh) { (void)dst;(void)dx;(void)dy;(void)dw;(void)dh;(void)src;(void)sx;(void)sy;(void)sw;(void)sh; }
void gfx_copy_stretch_amap_max(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh) { (void)dst;(void)dx;(void)dy;(void)dw;(void)dh;(void)src;(void)sx;(void)sy;(void)sw;(void)sh; }
void gfx_copy_stretch_amap_min(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh) { (void)dst;(void)dx;(void)dy;(void)dw;(void)dh;(void)src;(void)sx;(void)sy;(void)sw;(void)sh; }
void gfx_fill_alpha_color(Texture *dst, int x, int y, int w, int h, int r, int g, int b, int rate) { (void)dst;(void)x;(void)y;(void)w;(void)h;(void)r;(void)g;(void)b;(void)rate; }
void gfx_copy_saturate_dp_da(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_copy_lighten_dp_da(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_copy_darken_dp_da(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_copy_screen_dp_da(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_copy_multiply_dp_da(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_copy_linear_dodge_dp_da(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_copy_use_amap_border(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h, int a) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h;(void)a; }
void gfx_copy_amap_border(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h, int a) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h;(void)a; }
void gfx_draw_text_to_amap(Texture *dst, int x, int y, char *str) { (void)dst;(void)x;(void)y;(void)str; }
void gfx_copy_stretch_blend_amap(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh) { (void)dst;(void)dx;(void)dy;(void)dw;(void)dh;(void)src;(void)sx;(void)sy;(void)sw;(void)sh; }
void gfx_fill_alpha_color_amap(Texture *dst, int x, int y, int w, int h, int r, int g, int b, int a) { (void)dst;(void)x;(void)y;(void)w;(void)h;(void)r;(void)g;(void)b;(void)a; }
void gfx_copy_color_key(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h, int r, int g, int b) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h;(void)r;(void)g;(void)b; }
void gfx_copy_amap_multiply(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_copy_stretch_amap_multiply(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh) { (void)dst;(void)dx;(void)dy;(void)dw;(void)dh;(void)src;(void)sx;(void)sy;(void)sw;(void)sh; }
void gfx_copy_use_amap_max(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_copy_use_amap_min(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_copy_use_amap_add(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_copy_use_amap_sub(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_copy_use_amap_multiply(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_copy_use_amap_screen(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_copy_use_amap_overlay(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_copy_use_amap_hard_light(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_copy_use_amap_darken(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_copy_use_amap_lighten(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_copy_stretch_color_key(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh, int r, int g, int b) { (void)dst;(void)dx;(void)dy;(void)dw;(void)dh;(void)src;(void)sx;(void)sy;(void)sw;(void)sh;(void)r;(void)g;(void)b; }
void gfx_copy_stretch_bright(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh, int rate) { (void)dst;(void)dx;(void)dy;(void)dw;(void)dh;(void)src;(void)sx;(void)sy;(void)sw;(void)sh;(void)rate; }
void gfx_copy_stretch_grayscale(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh) { (void)dst;(void)dx;(void)dy;(void)dw;(void)dh;(void)src;(void)sx;(void)sy;(void)sw;(void)sh; }
void gfx_copy_stretch_color_reverse(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh) { (void)dst;(void)dx;(void)dy;(void)dw;(void)dh;(void)src;(void)sx;(void)sy;(void)sw;(void)sh; }
void gfx_copy_stretch_add_saturate(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh) { (void)dst;(void)dx;(void)dy;(void)dw;(void)dh;(void)src;(void)sx;(void)sy;(void)sw;(void)sh; }
void gfx_copy_stretch_sub_saturate(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh) { (void)dst;(void)dx;(void)dy;(void)dw;(void)dh;(void)src;(void)sx;(void)sy;(void)sw;(void)sh; }
void gfx_copy_stretch_multiply_dp_da(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh) { (void)dst;(void)dx;(void)dy;(void)dw;(void)dh;(void)src;(void)sx;(void)sy;(void)sw;(void)sh; }
void gfx_copy_stretch_screen_dp_da(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh) { (void)dst;(void)dx;(void)dy;(void)dw;(void)dh;(void)src;(void)sx;(void)sy;(void)sw;(void)sh; }
void gfx_copy_stretch_lighten_dp_da(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh) { (void)dst;(void)dx;(void)dy;(void)dw;(void)dh;(void)src;(void)sx;(void)sy;(void)sw;(void)sh; }
void gfx_copy_stretch_darken_dp_da(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh) { (void)dst;(void)dx;(void)dy;(void)dw;(void)dh;(void)src;(void)sx;(void)sy;(void)sw;(void)sh; }
void gfx_copy_stretch_saturate_dp_da(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh) { (void)dst;(void)dx;(void)dy;(void)dw;(void)dh;(void)src;(void)sx;(void)sy;(void)sw;(void)sh; }
void gfx_copy_stretch_linear_dodge_dp_da(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh) { (void)dst;(void)dx;(void)dy;(void)dw;(void)dh;(void)src;(void)sx;(void)sy;(void)sw;(void)sh; }
void gfx_copy_use_amap_under_stretch(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh, int a) { (void)dst;(void)dx;(void)dy;(void)dw;(void)dh;(void)src;(void)sx;(void)sy;(void)sw;(void)sh;(void)a; }
void gfx_copy_stretch_amap_add(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh) { (void)dst;(void)dx;(void)dy;(void)dw;(void)dh;(void)src;(void)sx;(void)sy;(void)sw;(void)sh; }
void gfx_copy_stretch_amap_sub(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh) { (void)dst;(void)dx;(void)dy;(void)dw;(void)dh;(void)src;(void)sx;(void)sy;(void)sw;(void)sh; }
void gfx_copy_stretch_use_amap_max(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh) { (void)dst;(void)dx;(void)dy;(void)dw;(void)dh;(void)src;(void)sx;(void)sy;(void)sw;(void)sh; }
void gfx_copy_stretch_use_amap_min(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh) { (void)dst;(void)dx;(void)dy;(void)dw;(void)dh;(void)src;(void)sx;(void)sy;(void)sw;(void)sh; }
void gfx_copy_stretch_use_amap_add(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh) { (void)dst;(void)dx;(void)dy;(void)dw;(void)dh;(void)src;(void)sx;(void)sy;(void)sw;(void)sh; }
void gfx_copy_stretch_use_amap_sub(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh) { (void)dst;(void)dx;(void)dy;(void)dw;(void)dh;(void)src;(void)sx;(void)sy;(void)sw;(void)sh; }
void gfx_copy_stretch_use_amap_multiply(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh) { (void)dst;(void)dx;(void)dy;(void)dw;(void)dh;(void)src;(void)sx;(void)sy;(void)sw;(void)sh; }
void gfx_copy_stretch_use_amap_screen(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh) { (void)dst;(void)dx;(void)dy;(void)dw;(void)dh;(void)src;(void)sx;(void)sy;(void)sw;(void)sh; }
void gfx_copy_stretch_use_amap_overlay(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh) { (void)dst;(void)dx;(void)dy;(void)dw;(void)dh;(void)src;(void)sx;(void)sy;(void)sw;(void)sh; }
void gfx_copy_stretch_use_amap_hard_light(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh) { (void)dst;(void)dx;(void)dy;(void)dw;(void)dh;(void)src;(void)sx;(void)sy;(void)sw;(void)sh; }
void gfx_copy_stretch_use_amap_darken(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh) { (void)dst;(void)dx;(void)dy;(void)dw;(void)dh;(void)src;(void)sx;(void)sy;(void)sw;(void)sh; }
void gfx_copy_stretch_use_amap_lighten(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh) { (void)dst;(void)dx;(void)dy;(void)dw;(void)dh;(void)src;(void)sx;(void)sy;(void)sw;(void)sh; }

struct string *string_format(struct string *fmt, union vm_value arg, enum string_format_type type) { (void)arg;(void)type; return string_dup(fmt); }
struct page *alloc_page(enum page_type type, int type_index, int nr_vars) {
    struct page *p = xcalloc(1, sizeof(struct page) + (size_t)nr_vars * sizeof(union vm_value));
    p->type = type; p->index = type_index; p->nr_vars = nr_vars;
    return p;
}
struct page *realloc_array(struct page *src, int rank, union vm_value *dimensions, enum ain_data_type data_type, int struct_type, bool init) {
    (void)rank;(void)data_type;(void)struct_type;(void)init;
    int n = dimensions[0].i;
    struct page *p = alloc_page(ARRAY_PAGE, AIN_ARRAY_INT, n);
    p->a_type = AIN_ARRAY_INT; p->array.rank = 1;
    if (src) {
        int copy = src->nr_vars < n ? src->nr_vars : n;
        for (int i = 0; i < copy; i++) p->values[i] = src->values[i];
        free(src);
    }
    return p;
}
void free_page(struct page *p) { free(p); }
void delete_page(int slot) { (void)slot; }
struct page *heap_get_page(int slot) { (void)slot; return NULL; }
int heap_alloc_page(struct page *p) { (void)p; return 0; }
void heap_set_page(int slot, struct page *p) { (void)slot;(void)p; }
void variable_fini(union vm_value v, enum ain_data_type t, bool f) { (void)v;(void)t;(void)f; }
union vm_value variable_initval(enum ain_data_type t) { (void)t; return (union vm_value){0}; }
void exit_page(struct page *p) { (void)p; }
bool asset_cg_get_metrics(int no, struct cg_metrics *m) { (void)no;(void)m; return false; }
bool asset_cg_get_metrics_by_name(const char *n, struct cg_metrics *m) { (void)n;(void)m; return false; }
struct cg *asset_cg_load(int no) { (void)no; return NULL; }
bool asset_exists_by_name(enum asset_type t, const char *n, int *no) { (void)t;(void)n;(void)no; return false; }
void cg_free(struct cg *cg) { free(cg); }

// Mock asset_cg_load_by_name: succeeds ONLY for names starting with "ext_"
struct cg *asset_cg_load_by_name(const char *name, int *cg_no) {
    if (cg_no) *cg_no = 0;
    if (name && strncmp(name, "ext_", 4) == 0) {
        struct cg *cg = xcalloc(1, sizeof(struct cg));
        cg->metrics.w = 64;
        cg->metrics.h = 32;
        if (cg_no) *cg_no = 77;
        return cg;
    }
    return NULL;
}

// Mock parts_flat + parts_flat_asset with 4 libraries:
// 0: "cg_slot_a" (FLAT_LIB_CG, base handle 10)
// 1: "cg_slot_b" (FLAT_LIB_CG, base handle 20)
// 2: "alt_intra" (FLAT_LIB_CG, base handle 30)
// 3: "tl_not_cg" (FLAT_LIB_TIMELINE, base handle 0)
static struct flat g_mock_flat;
static struct flat_library g_mock_libs[4];
static struct parts_flat_asset g_mock_asset;
static Texture g_mock_base_tex[4];

static void init_mock_flat(void) {
    memset(&g_mock_flat, 0, sizeof(g_mock_flat));
    memset(g_mock_libs, 0, sizeof(g_mock_libs));
    memset(&g_mock_asset, 0, sizeof(g_mock_asset));
    memset(g_mock_base_tex, 0, sizeof(g_mock_base_tex));
    g_mock_libs[0].type = FLAT_LIB_CG;       g_mock_libs[0].name = cstr_to_string("cg_slot_a");
    g_mock_libs[1].type = FLAT_LIB_CG;       g_mock_libs[1].name = cstr_to_string("cg_slot_b");
    g_mock_libs[2].type = FLAT_LIB_CG;       g_mock_libs[2].name = cstr_to_string("alt_intra");
    g_mock_libs[3].type = FLAT_LIB_TIMELINE; g_mock_libs[3].name = cstr_to_string("tl_not_cg");
    g_mock_flat.nr_libraries = 4;
    g_mock_flat.libraries = g_mock_libs;
    g_mock_base_tex[0] = (Texture){ .handle = 10, .w = 16, .h = 16 };
    g_mock_base_tex[1] = (Texture){ .handle = 20, .w = 16, .h = 16 };
    g_mock_base_tex[2] = (Texture){ .handle = 30, .w = 48, .h = 48 };
    g_mock_base_tex[3] = (Texture){ .handle = 0,  .w = 0,  .h = 0  };
    g_mock_asset.flat = &g_mock_flat;
    g_mock_asset.nr_libraries = 4;
    g_mock_asset.base_textures = g_mock_base_tex;
    g_mock_asset.width = 100;
    g_mock_asset.height = 100;
}

static void fini_mock_flat(void) {
    for (int i = 0; i < 4; i++) free_string(g_mock_libs[i].name);
}

void parts_flat_free(struct parts_flat *f) {
    if (f->name) { free_string(f->name); f->name = NULL; }
    if (f->textures) {
        for (size_t i = 0; i < f->nr_libraries; i++) {
            if (f->owns_texture && f->owns_texture[i])
                gfx_delete_texture(&f->textures[i]);
        }
        free(f->textures);
        f->textures = NULL;
    }
    free(f->owns_texture);
    f->owns_texture = NULL;
    if (f->proxy_cg_names) {
        for (size_t i = 0; i < f->nr_libraries; i++) {
            if (f->proxy_cg_names[i]) free_string(f->proxy_cg_names[i]);
        }
        free(f->proxy_cg_names);
        f->proxy_cg_names = NULL;
    }
    f->flat = NULL;
    f->asset = NULL;
    f->nr_libraries = 0;
}
void parts_flat_cache_clear(void) {}
bool parts_flat_load(struct parts *p, struct parts_flat *f, struct string *n) {
    (void)p;
    parts_flat_free(f);
    f->name = string_dup(n);
    f->asset = &g_mock_asset;
    f->flat = &g_mock_flat;
    f->nr_libraries = 4;
    f->textures = xcalloc(4, sizeof(Texture));
    memcpy(f->textures, g_mock_base_tex, sizeof(g_mock_base_tex));
    f->owns_texture = xcalloc(4, sizeof(bool));
    f->proxy_cg_names = xcalloc(4, sizeof(struct string *));
    return true;
}
bool parts_flat_is_origin_centered(const struct parts_flat *f) { (void)f; return false; }
bool parts_flat_update(struct parts_flat *f, int ms) { (void)f;(void)ms; return false; }
struct flat_layer_state *parts_flat_layer_state_new(size_t n) { (void)n; return NULL; }
void parts_flat_layer_state_free(struct flat_layer_state *s) { (void)s; }
void parts_flat_clear_emitter_births(struct flat_layer_state *s) { (void)s; }
int parts_flat_find_library(struct flat *fl, const char *n) {
    if (!fl || !n) return -1;
    for (size_t i = 0; i < fl->nr_libraries; i++) {
        if (fl->libraries[i].name && strcmp(fl->libraries[i].name->text, n) == 0)
            return (int)i;
    }
    return -1;
}
void parts_render_init(void) {}
void parts_render_fini(void) {}
void parts_render_update(void) {}
bool parts_is_dirty(void) { return false; }
void parts_engine_dirty(void) {}
void parts_engine_clean(void) {}
void parts_dirty(struct parts *p) { (void)p; }
void parts_sprite_render(struct sprite *sp) { (void)sp; }
void parts_render_pass_begin(void) {}
void parts_render_pass_end(void) {}
bool parts_render_pass_suspend(void) { return false; }
void parts_render_pass_resume(bool w) { (void)w; }
bool parts_sprite_is_fullscreen_opaque(struct sprite *sp) { (void)sp; return false; }
bool parts_cg_on_screen(struct parts *p, struct parts_common *c) { (void)p;(void)c; return true; }
void parts_render(struct parts *p) { (void)p; }
void parts_render_family(struct parts *p) { (void)p; }
void parts_debug_init(void) {}
cJSON *parts_engine_to_json(struct sprite *sp, bool v) { (void)sp;(void)v; return NULL; }
cJSON *parts_sprite_to_json(struct sprite *sp, bool v) { (void)sp;(void)v; return NULL; }
bool PE_IsEnableInput(void) { return true; }
void PE_SetEnableInput(bool e) { (void)e; }
void parts_input_init(void) {}
void parts_input_fini(void) {}
void parts_input_reset_part(struct parts *p) { (void)p; }
void parts_input_reset(void) {}
void parts_input_save_state(struct iarray_writer *w) { (void)w; }
void parts_input_load_state(struct iarray_reader *r, int v) { (void)r;(void)v; }
void parts_input_load_legacy_state(void) {}
void parts_input_load_native_depth(int d) { (void)d; }
void parts_motion_init(void) {}
void parts_motion_fini(void) {}
void parts_motion_update(int ms) { (void)ms; }
void parts_motion_save(struct iarray_writer *w) { (void)w; }
bool parts_motion_load(struct iarray_reader *r) { (void)r; return true; }
void parts_motion_reset_all(void) {}
void parts_motion_delete_for_parts(struct parts *p) { (void)p; }
bool parts_motion_is_active(void) { return false; }
void parts_motion_get_progress(int *t, int *end_t) { if (t) *t = 0; if (end_t) *end_t = 0; }
void parts_motion_restore_progress(bool active, int t, int end_t) { (void)active;(void)t;(void)end_t; }
void parts_motion_restore_state(bool active, int t, int end_t) { (void)active;(void)t;(void)end_t; }
void parts_motion_end_session(void) {}
void parts_clear_motion(struct parts *p) { (void)p; }
void parts_add_motion(struct parts *p, struct parts_motion *m) { (void)p; free(m); }
void PE_AddMotionSound(int no, int bt) { (void)no;(void)bt; }
void PE_AddMotionSound_name(struct string *name, int bt) { (void)name;(void)bt; }
void PE_ReleaseMessage(void) {}
void parts_msg_push(struct parts *p, int t, const char *fmt, ...) { (void)p;(void)t;(void)fmt; }
void parts_text_free(struct parts_text *t) { (void)t; }
void parts_text_init(struct parts_text *t) { (void)t; }
void parts_text_end_session(void) {}
void parts_message_window_end_session(void) {}
void parts_render_end_session(void) {}
void parts_text_append(struct parts *p, struct parts_text *t, struct string *txt) { (void)p;(void)t;(void)txt; }
struct string *parts_text_line_get(struct parts_text_line *l) { (void)l; return string_ref(&EMPTY_STRING); }
void parts_add_cp_op(struct parts_construction_process *c, struct parts_cp_op *op) { (void)c; free(op); }
bool parts_build_construction_process(struct parts *p, struct parts_construction_process *c) { (void)p;(void)c; return true; }
bool parts_clear_construction_process(struct parts_construction_process *c) { (void)c; return true; }
void parts_cproc_cache_clear(void) {}
void parts_flash_free(struct parts_flash *f) { (void)f; }
bool parts_flash_load(struct parts *p, struct parts_flash *f, struct string *n) { (void)p;(void)f;(void)n; return false; }
bool parts_flash_update(struct parts_flash *f, int ms) { (void)f;(void)ms; return false; }
bool parts_flash_seek(struct parts_flash *f, int fr) { (void)f;(void)fr; return false; }
void parts_do_layout(struct parts *p) { (void)p; }
void parts_widget_free(struct parts *p) { (void)p; }
void parts_widget_rebuild(struct parts *p) { (void)p; }
void parts_widget_get_size(struct parts *p, int *w, int *h) { (void)p; *w = 0; *h = 0; }
void parts_widget_restore_plain_skin(struct parts *p, struct parts_state *s, int i, bool c) { (void)p;(void)s;(void)i;(void)c; }
struct text_style parts_get_effective_text_style(const struct text_style *src) { return *src; }
void parts_panel_free(struct parts *p) { (void)p; }
void parts_panel_rebuild(struct parts *p) { (void)p; }
void parts_scrollbar_free(struct parts *p) { (void)p; }
void parts_scrollbar_rebuild(struct parts *p) { (void)p; }
void parts_scrollbar_end_session(void) {}
bool parts_scrollbar_update(struct parts *p, int ms) { (void)p;(void)ms; return false; }
void PE_SetClickMissSoundName(struct string *n) { (void)n; }
struct string *PE_GetClickMissSoundName(void) { return string_ref(&EMPTY_STRING); }
bool parts_has_activities(void) { return false; }
void parts_activities_save(struct iarray_writer *w) { (void)w; }
void parts_activities_load(struct iarray_reader *r, int v) { (void)r; (void)v; }
void parts_activities_reconcile_legacy(void) {}
struct parts_native_activity;
void parts_activities_restore_native(const struct parts_native_activity *a, int n) { (void)a;(void)n; }
void parts_activity_save_native(struct iarray_writer *w) { (void)w; }
bool parts_activity_load_native(struct iarray_reader *r, bool apply) { (void)r;(void)apply; return true; }
void parts_activity_clear_all(void) {}
void parts_activity_end_session(void) {}
void parts_activity_on_part_released(int no) { (void)no; }
void parts_activity_recover_legacy_named(struct string *n) { (void)n; }
int PE_GetSpecialComponentType(int no) { (void)no; return -1; }
void PE_SetSpecialComponentType(int no, int t) { (void)no;(void)t; }
void parts_movie_free(struct parts_movie *m) { (void)m; }
bool parts_movie_update(struct parts_movie *m) { (void)m; return false; }
bool parts_has_movie(void) { return false; }
void delete_page_vars(struct page *p) { (void)p; }
struct page *alloc_array(int rank, union vm_value *dims, enum ain_data_type dt, int st, bool init) {
    (void)st;(void)init;
    struct page *p = alloc_page(ARRAY_PAGE, dt, dims[0].i);
    p->a_type = dt; p->array.rank = rank; return p;
}
struct page *array_pushback(struct page *dst, union vm_value v, enum ain_data_type dt, int st) { (void)v;(void)dt;(void)st; return dst; }
int heap_alloc_string(struct string *s) { (void)s; return 0; }
struct string *heap_get_string(int s) { (void)s; return &EMPTY_STRING; }
int heap_alloc_slot(enum vm_pointer_type t) { (void)t; return 0; }
struct vm_pointer *heap = NULL;
void vm_time_sleep(int ms) { (void)ms; }
bool modifier_is_ui_scale_active(void) { return false; }
int modifier_get_ui_scale_pct(void) { return 100; }
int modifier_get_game_font_scale_pct(void) { return 100; }
float gfx_size_char(struct text_style *ts, const char *ch) { (void)ts;(void)ch; return 8.0f; }
void gfx_init_texture_rgba(Texture *dst, int w, int h, SDL_Color color) { (void)color; gfx_init_texture_blank(dst, w, h); }
void gfx_begin_draw_target(Texture *dst) { (void)dst; }
void gfx_end_draw_target(void) {}
float gfx_render_textf(Texture *dst, float x, int y, char *msg, struct text_style *ts, bool blend) { (void)dst;(void)x;(void)y;(void)msg;(void)ts;(void)blend; return 16.0f; }
static Texture mock_main_surface = { .handle = 1, .w = 1024, .h = 768 };
Texture *gfx_main_surface(void) { return &mock_main_surface; }
int gfx_save_texture(Texture *t, const char *path, enum cg_type fmt) { (void)t;(void)path;(void)fmt; return 1; }
void gfx_register_reset_callback(void (*cb)(void *), void *u) { (void)cb;(void)u; }
bool gfx_set_font_size(unsigned size) { (void)size; return true; }
bool gfx_set_font_face(enum font_face face) { (void)face; return true; }
bool gfx_set_font_weight(int weight) { (void)weight; return true; }
bool gfx_set_font_underline(bool on) { (void)on; return true; }
bool gfx_set_font_strikeout(bool on) { (void)on; return true; }
bool gfx_set_font_space(int space) { (void)space; return true; }
bool gfx_set_font_color(SDL_Color color) { (void)color; return true; }
void gfx_set_font_name(const char *name) { (void)name; }
void gfx_set_font_scale_x(float s) { (void)s; }
void gfx_set_font_space_scale_x(float s) { (void)s; }
uint64_t asset_cg_archive_gen(void) { return 0; }
void asset_cg_set_base_cache_budget(size_t b) { (void)b; }
bool asset_cg_supports_name(void) { return true; }
void asset_cg_clear_base_cache(void) {}
struct archive_data *asset_get(enum asset_type t, int no) { (void)t;(void)no; return NULL; }
struct archive_data *asset_get_by_name(enum asset_type t, const char *n, int *id) { (void)t;(void)n;(void)id; return NULL; }
bool asset_exists(enum asset_type t, int no) { (void)t;(void)no; return false; }
void audio_se_play(int ch, int no, int vol) { (void)ch;(void)no;(void)vol; }
bool audio_se_is_playing(int ch) { (void)ch; return false; }
void audio_se_stop(int ch) { (void)ch; }
bool sact_is_sprite_valid(int sp) { (void)sp; return false; }
Texture *sact_get_sprite_texture(int sp) { (void)sp; return NULL; }
int sact_SP_Delete(int sp) { (void)sp; return 1; }
int sact_SP_GetUnuseNum(int min) { return min; }
int sact_init(int n, enum sprite_engine_type e) { (void)n;(void)e; return 1; }
void sact_ModuleFini(void) {}
struct sact_sprite *sact_create_sprite(int sp, int w, int h, int r, int g, int b, int a) { (void)sp;(void)w;(void)h;(void)r;(void)g;(void)b;(void)a; return NULL; }
Texture *sprite_get_texture(struct sact_sprite *sp) { (void)sp; return NULL; }
void movie_free(struct movie_context *mc) { (void)mc; }
struct movie_context *movie_load(const char *fn) { (void)fn; return NULL; }
bool movie_play(struct movie_context *mc) { (void)mc; return false; }
bool movie_is_end(struct movie_context *mc) { (void)mc; return true; }
bool movie_draw(struct movie_context *mc, struct sact_sprite *sp) { (void)mc;(void)sp; return false; }
int movie_get_position(struct movie_context *mc) { (void)mc; return 0; }
bool movie_set_volume(struct movie_context *mc, int v) { (void)mc;(void)v; return false; }
void reign_delete_plugin(int p) { (void)p; }
bool reign_render_plugin(int p, int sp) { (void)p;(void)sp; return false; }
int ReignEngine_create_plugin(enum RE_plugin_version v) { (void)v; return -1; }
int ReignEngine_create_plugin_at(int h, enum RE_plugin_version v) { (void)h;(void)v; return -1; }
bool ReignEngine_BindPlugin(int h, int sp) { (void)h;(void)sp; return false; }
bool ReignEngine_ReleasePlugin(int h) { (void)h; return true; }
struct flat_emitter_birth *parts_flat_get_emitter_birth(
    struct flat_layer_state *s, const struct flat_timeline *tl, int idx, int frame, unsigned int inst, bool create) {
    (void)s;(void)tl;(void)idx;(void)frame;(void)inst;(void)create; return NULL;
}

#include "hll/iarray.c"
#include "parts/parts.c"
#include "parts/texture.c"
#include "parts/save.c"

int main(void) {
    ain = &mock_ain;
    parts_v2 = true;
    init_mock_flat();
    PE_Init();

    // Build a part with a CFlatSprite containing:
    // - slot 0 ("cg_slot_a"): external CG replacement ("ext_portrait")
    // - slot 1 ("cg_slot_b"): intra-FLAT replacement ("alt_intra", owns_texture = false)
    // - slot 3 ("tl_not_cg"): timeline (non-CG!) -> must NOT be saved or replaced
    struct parts *p = parts_get(1);
    parts_state_reset(&p->states[0], PARTS_FLAT);
    struct string *fname = cstr_to_string("hero_anim.flat");
    assert(parts_flat_load(p, &p->states[0].flat, fname));
    free_string(fname);

    struct parts_flat *f = &p->states[0].flat;
    f->owns_texture[0] = true;
    f->textures[0] = (Texture){ .handle = 555, .w = 64, .h = 32 };
    f->proxy_cg_names[0] = cstr_to_string("ext_portrait");

    f->owns_texture[1] = false;
    f->textures[1] = g_mock_base_tex[2];
    f->proxy_cg_names[1] = cstr_to_string("alt_intra");

    // Poison timeline slot proxy name to ensure writer skips non-FLAT_LIB_CG entries too
    f->proxy_cg_names[3] = cstr_to_string("ext_should_ignore");

    // Serialize native single part via PE_SavePartsNative (uses save_native.inc writer!)
    struct page *buf = alloc_page(ARRAY_PAGE, AIN_ARRAY_INT, 0);
    buf->a_type = AIN_ARRAY_INT;
    buf->array.rank = 1;
    assert(PE_SavePartsNative(1, &buf));

    // Round-trip the saved buffer into a clean parts system!
    PE_ReleaseAllPartsWithoutSystem();
    assert(PE_LoadPartsNative(1, &buf));

    struct parts *p2 = parts_try_get(1);
    assert(p2 != NULL && p2->states[0].type == PARTS_FLAT);
    struct parts_flat *f2 = &p2->states[0].flat;
    assert(f2->textures != NULL && f2->owns_texture != NULL && f2->proxy_cg_names != NULL);

    // Slot 0: external CG loaded, owns_texture = true, proxy_cg_names[0] == "ext_portrait"!
    assert(f2->owns_texture[0] == true);
    assert(f2->textures[0].w == 64 && f2->textures[0].h == 32);
    assert(f2->proxy_cg_names[0] != NULL && strcmp(f2->proxy_cg_names[0]->text, "ext_portrait") == 0);

    // Slot 1: intra-FLAT fallback loaded, owns_texture = false, handle == 30 (alt_intra), proxy_cg_names[1] == "alt_intra"!
    assert(f2->owns_texture[1] == false);
    assert(f2->textures[1].handle == 30 && f2->textures[1].w == 48);
    assert(f2->proxy_cg_names[1] != NULL && strcmp(f2->proxy_cg_names[1]->text, "alt_intra") == 0);

    // Slot 3 (timeline): untouched!
    assert(f2->proxy_cg_names[3] == NULL && f2->textures[3].handle == 0);

    // Now manually exercise npe_read_ll_sprite with:
    // (a) non-CG target ("tl_not_cg" -> "ext_bad") -> ignored
    // (b) slot 0 replaced by "ext_first", then replaced by "alt_intra" (verifies owned texture deleted & proxy_cg_names freed/overwritten!)
    struct native_pe_writer w = { .version = 10 };
    npe_write_i32(&w, 20);
    npe_write_cstr_raw(&w, "hero_anim.flat");
    npe_write_surface_area(&w, (Rectangle){0, 0, 100, 100});
    npe_write_i32(&w, 3);
    npe_write_cstr_raw(&w, "tl_not_cg"); npe_write_cstr_raw(&w, "ext_bad");
    npe_write_cstr_raw(&w, "cg_slot_a"); npe_write_cstr_raw(&w, "ext_first");
    npe_write_cstr_raw(&w, "cg_slot_a"); npe_write_cstr_raw(&w, "alt_intra");
    npe_write_i32(&w, 0); // snd_rep_cnt
    npe_write_f32(&w, 1.5f);

    struct native_pe_reader r = { .data = w.data, .size = w.size, .pos = 0, .version = 10 };
    int del_before = g_deleted_textures;
    assert(npe_read_ll_sprite(&r, p2, &p2->states[0], true));
    assert(g_deleted_textures > del_before); // old owned texture from "ext_first" was deleted when switching to intra-FLAT!
    assert(f2->owns_texture[0] == false);
    assert(f2->textures[0].handle == 30);
    assert(f2->proxy_cg_names[0] != NULL && strcmp(f2->proxy_cg_names[0]->text, "alt_intra") == 0);
    assert(f2->proxy_cg_names[3] == NULL);

    free(w.data);
    free_page(buf);
    PE_ReleaseAllPartsWithoutSystem();
    fini_mock_flat();
    puts("OK");
    return 0;
}
"""
        out = compile_and_run_c(
            harness,
            sources=[*LIBSYS4_CORE],
            include_dirs=[
                XS4_ROOT / "include",
                XS4_ROOT / "src",
                XS4_ROOT / "src" / "parts",
                XS4_ROOT / "src" / "hll",
                LIBSYS4_INC,
                LIBSYS4_SRC,
            ],
            cflags=["-DUSE_GLES", *pkg_flags("sdl2", "cglm", mode="--cflags")],
            ldflags=[*pkg_flags("sdl2", mode="--libs"), "-lz", "-lm"],
        )
        self.assertEqual(out, "OK")

    def test_07_xsystem4_audio_mixer_and_quicksave_nondestructive_replace(self):
        """Finding 7: audio_mixer.c fsync + non-destructive rename; quicksave.c non-destructive rename."""
        # 7A: audio_mixer.c real compile with --wrap=rename & --wrap=fsync
        mixer_harness = r"""
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <SDL.h>

static int g_fsync_calls = 0;
static int g_fail_rename = 0;
int __real_fsync(int fd);
int __wrap_fsync(int fd) {
    g_fsync_calls++;
    return __real_fsync(fd);
}
int __real_rename(const char *oldpath, const char *newpath);
int __wrap_rename(const char *oldpath, const char *newpath) {
    if (g_fail_rename) {
        errno = EACCES;
        return -1;
    }
    return __real_rename(oldpath, newpath);
}

// Stubs for audio_mixer.c
#include "system4.h"
#include "system4/archive.h"
#include "asset_manager.h"
#include "xsystem4.h"

struct config config = {0};
bool game_rance10, game_dohnadohna, game_evenicle2, game_rance03, game_ixseal;
bool game_okusama, game_haharanman, game_night_remaster, game_tsumamigui3_jun, game_tsumamigui3_ntr;
bool game_escalayer_reboot, game_tsumamigui3, game_maman;

int SDL_InitSubSystem(Uint32 flags) { (void)flags; return 0; }
SDL_AudioDeviceID SDL_OpenAudioDevice(const char *dev, int cap, const SDL_AudioSpec *want,
                                      SDL_AudioSpec *have, int allowed) {
    (void)dev;(void)cap;(void)allowed;
    *have = *want;
    return 2;
}
void SDL_PauseAudioDevice(SDL_AudioDeviceID dev, int pause) { (void)dev;(void)pause; }
void SDL_CloseAudioDevice(SDL_AudioDeviceID dev) { (void)dev; }
void SDL_LockAudioDevice(SDL_AudioDeviceID dev) { (void)dev; }
void SDL_UnlockAudioDevice(SDL_AudioDeviceID dev) { (void)dev; }
const char *SDL_GetError(void) { return ""; }
Uint32 SDL_GetTicks(void) { return 0; }

bool asset_exists_by_name(enum asset_type t, const char *n, int *id) { (void)t;(void)n;(void)id; return false; }
struct archive_data *asset_get(enum asset_type t, int no) { (void)t;(void)no; return NULL; }
struct archive_data *asset_get_by_name(enum asset_type t, const char *n, int *id) { (void)t;(void)n;(void)id; return NULL; }
void asset_foreach_file(enum asset_type t, void (*cb)(struct archive_data*, void*), void *u) { (void)t;(void)cb;(void)u; }
void bgi_read(const char *path) { (void)path; }
struct bgi *bgi_get(int no) { (void)no; return NULL; }
void wai_load(const char *path) { (void)path; }
struct wai *wai_get(int no) { (void)no; return NULL; }
const char *display_sjis0(const char *s) { return s ? s : ""; }
char *gamedir_path_icase(const char *p) { (void)p; return NULL; }
void audio_init(void) {}

#include "audio_mixer.c"

int main(void) {
    char tmpdir[] = "/tmp/mixer_reg_XXXXXX";
    assert(mkdtemp(tmpdir) != NULL);
    static char *ch_names[2] = { "BGM", "SE" };
    static int ch_vols[2] = { 100, 100 };
    config.save_dir = tmpdir;
    config.default_volume = 100;
    config.mixer_nr_channels = 2;
    config.mixer_channels = ch_names;
    config.mixer_volumes = ch_vols;

    mixer_init();
    assert(mixer_set_volume(0, 80));

    // 1. Normal flush calls fsync() and writes alicehub_mixer.cfg atomically
    g_fsync_calls = 0;
    g_fail_rename = 0;
    atomic_store(&mixer_state_dirty, true);
    mixer_state_persisted_valid = false;
    mixer_flush_state(true);
    assert(g_fsync_calls >= 1);

    char cfg_path[256], tmp_path[272];
    snprintf(cfg_path, sizeof(cfg_path), "%s/%s", tmpdir, MIXER_STATE_FILENAME);
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", cfg_path);
    assert(access(cfg_path, F_OK) == 0);
    assert(access(tmp_path, F_OK) != 0);

    // Read persisted content
    char orig[256] = {0};
    FILE *fp = fopen(cfg_path, "rb");
    assert(fp != NULL);
    size_t orig_len = fread(orig, 1, sizeof(orig) - 1, fp);
    fclose(fp);
    assert(orig_len > 0 && strstr(orig, "0=80,0") != NULL);

    // 2. When rename() fails, existing cfg MUST NOT be deleted and .tmp MUST be removed!
    g_fail_rename = 1;
    assert(mixer_set_volume(0, 25));
    mixer_flush_state(true);
    g_fail_rename = 0;

    assert(access(cfg_path, F_OK) == 0);
    assert(access(tmp_path, F_OK) != 0);
    char after[256] = {0};
    fp = fopen(cfg_path, "rb");
    assert(fp != NULL);
    size_t after_len = fread(after, 1, sizeof(after) - 1, fp);
    fclose(fp);
    assert(after_len == orig_len && memcmp(after, orig, orig_len) == 0);

    for (int i = 0; i < nr_mixers; i++) {
        free(mixers[i].name);
        free(mixers[i].children);
    }
    free(mixers);
    mixers = master = NULL;
    nr_mixers = 0;
    unlink(cfg_path);
    rmdir(tmpdir);
    puts("OK");
    return 0;
}
"""
        out_m = compile_and_run_c(
            mixer_harness,
            sources=[*LIBSYS4_CORE],
            include_dirs=[XS4_ROOT / "include", XS4_ROOT / "src", LIBSYS4_INC, LIBSYS4_SRC],
            cflags=[*pkg_flags("sdl2", "sndfile", mode="--cflags")],
            ldflags=["-Wl,--wrap=rename", "-Wl,--wrap=fsync", *pkg_flags("sdl2", "sndfile", mode="--libs"), "-lz", "-lm"],
        )
        self.assertEqual(out_m, "OK")

        # 7B: quicksave.c qs_rename_replace non-destructive test (extract exact qs_rename_replace)
        qs_src = (XS4_ROOT / "src" / "quicksave.c").read_text(encoding="utf-8")
        m = re.search(r"static bool qs_rename_replace\(const char \*src, const char \*dst\)\n\{.*?\n\}", qs_src, re.DOTALL)
        self.assertIsNotNone(m)
        qs_fn = m.group(0)
        self.assertNotIn("remove_utf8(dst)", qs_fn)
        self.assertIn("MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH", qs_fn)

        qs_harness = f"""
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int g_mutations = 0;
static void file_note_fs_mutation(void) {{ g_mutations++; }}
static int g_fail_rename = 0;
int __real_rename(const char *o, const char *n);
int __wrap_rename(const char *o, const char *n) {{
    if (g_fail_rename) {{ errno = EACCES; return -1; }}
    return __real_rename(o, n);
}}

{qs_fn}

int main(void) {{
    char tmpdir[] = "/tmp/qs_ren_reg_XXXXXX";
    assert(mkdtemp(tmpdir) != NULL);
    char dst[256], src[256];
    snprintf(dst, sizeof(dst), "%s/slot1.png", tmpdir);
    snprintf(src, sizeof(src), "%s/slot1.png.tmp", tmpdir);

    FILE *fp = fopen(dst, "wb"); assert(fp && fputs("OLD_PNG", fp) >= 0 && fclose(fp) == 0);
    fp = fopen(src, "wb"); assert(fp && fputs("NEW_PNG", fp) >= 0 && fclose(fp) == 0);

    // Failed rename MUST NOT delete dst!
    g_fail_rename = 1;
    assert(!qs_rename_replace(src, dst));
    assert(g_mutations == 0);
    assert(access(dst, F_OK) == 0);
    char buf[32] = {{0}};
    fp = fopen(dst, "rb"); assert(fp && fread(buf, 1, sizeof(buf) - 1, fp) == 7 && fclose(fp) == 0);
    assert(strcmp(buf, "OLD_PNG") == 0);

    // Successful rename replaces dst atomically
    g_fail_rename = 0;
    assert(qs_rename_replace(src, dst));
    assert(g_mutations == 1);
    memset(buf, 0, sizeof(buf));
    fp = fopen(dst, "rb"); assert(fp && fread(buf, 1, sizeof(buf) - 1, fp) == 7 && fclose(fp) == 0);
    assert(strcmp(buf, "NEW_PNG") == 0);

    unlink(dst);
    rmdir(tmpdir);
    puts("OK");
    return 0;
}}
"""
        out_q = compile_and_run_c(
            qs_harness,
            sources=[],
            include_dirs=[],
            ldflags=["-Wl,--wrap=rename"],
        )
        self.assertEqual(out_q, "OK")

    def test_08_archive_jni_close_failure_unlinks_pending_path(self):
        """Finding 4: archive_jni.c unlinks pending_path when close(out_fd) fails, and preserves pre-existing path if open fails."""
        jni_h = r"""
#ifndef MOCK_JNI_H
#define MOCK_JNI_H
#include <stdint.h>
typedef int32_t jint;
typedef int64_t jlong;
typedef int8_t jbyte;
typedef uint16_t jchar;
typedef jint jsize;
typedef uint8_t jboolean;
typedef void* jobject;
typedef void* jclass;
typedef void* jstring;
typedef void* jbyteArray;
typedef void* jthrowable;
typedef void* jmethodID;
#define JNI_FALSE 0
#define JNI_TRUE 1
#define JNIEXPORT
#define JNICALL
struct JNINativeInterface_;
typedef const struct JNINativeInterface_* JNIEnv;
struct JNINativeInterface_ {
    jclass (*FindClass)(JNIEnv*, const char*);
    jint (*ThrowNew)(JNIEnv*, jclass, const char*);
    jint (*Throw)(JNIEnv*, jthrowable);
    void (*DeleteLocalRef)(JNIEnv*, jobject);
    jboolean (*ExceptionCheck)(JNIEnv*);
    jclass (*GetObjectClass)(JNIEnv*, jobject);
    jmethodID (*GetMethodID)(JNIEnv*, jclass, const char*, const char*);
    jobject (*NewObject)(JNIEnv*, jclass, jmethodID, ...);
    jstring (*NewString)(JNIEnv*, const jchar*, jsize);
    jbyteArray (*NewByteArray)(JNIEnv*, jsize);
    void (*SetByteArrayRegion)(JNIEnv*, jbyteArray, jsize, jsize, const jbyte*);
    jobject (*CallObjectMethod)(JNIEnv*, jobject, jmethodID, ...);
    void (*CallVoidMethod)(JNIEnv*, jobject, jmethodID, ...);
    const char* (*GetStringUTFChars)(JNIEnv*, jstring, jboolean*);
    jsize (*GetStringLength)(JNIEnv*, jstring);
    void (*ReleaseStringUTFChars)(JNIEnv*, jstring, const char*);
};
#endif
"""
        harness = r"""
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "jni.h"

// Wrap close() to inject ENOSPC on the extracted output file descriptor!
static bool g_fail_next_out_close = false;
static int g_tracked_out_fd = -1;
int __real_open(const char *path, int flags, ...);
int __real_close(int fd);

static char g_target_out_path[512] = "";
static char g_last_exception[512] = "";
static bool g_has_exception = false;

int __wrap_open(const char *path, int flags, ...) {
    mode_t mode = 0;
    if (flags & O_CREAT) {
        va_list ap;
        va_start(ap, flags);
        mode = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    int fd = (flags & O_CREAT) ? __real_open(path, flags, mode) : __real_open(path, flags);
    if (fd >= 0 && path && g_target_out_path[0] && strcmp(path, g_target_out_path) == 0) {
        g_tracked_out_fd = fd;
    }
    return fd;
}

int __wrap_close(int fd) {
    int rc = __real_close(fd);
    if (g_fail_next_out_close && fd >= 0 && fd == g_tracked_out_fd) {
        g_fail_next_out_close = false;
        g_tracked_out_fd = -1;
        errno = ENOSPC;
        return -1;
    }
    if (fd == g_tracked_out_fd)
        g_tracked_out_fd = -1;
    return rc;
}

// Minimal mock JNI implementation
struct mock_str { char *s; };
static jclass mock_FindClass(JNIEnv *e, const char *n) { (void)e;(void)n; return (jclass)1; }
static jint mock_ThrowNew(JNIEnv *e, jclass c, const char *msg) {
    (void)e;(void)c;
    g_has_exception = true;
    snprintf(g_last_exception, sizeof(g_last_exception), "%s", msg ? msg : "");
    return 0;
}
static jint mock_Throw(JNIEnv *e, jthrowable t) {
    (void)e;
    g_has_exception = true;
    if (t) {
        struct mock_str *ms = (struct mock_str *)t;
        snprintf(g_last_exception, sizeof(g_last_exception), "%s", ms->s ? ms->s : "");
    }
    return 0;
}
static void mock_DeleteLocalRef(JNIEnv *e, jobject o) {
    (void)e;
    if (o && o != (jobject)1 && o != (jobject)2) {
        struct mock_str *ms = (struct mock_str *)o;
        free(ms->s);
        free(ms);
    }
}
static jboolean mock_ExceptionCheck(JNIEnv *e) { (void)e; return g_has_exception ? JNI_TRUE : JNI_FALSE; }
static jclass mock_GetObjectClass(JNIEnv *e, jobject o) { (void)e;(void)o; return (jclass)1; }
static jmethodID mock_GetMethodID(JNIEnv *e, jclass c, const char *name, const char *sig) {
    (void)e;(void)c;(void)sig;
    if (strcmp(name, "onEntry") == 0) return (jmethodID)10;
    if (strcmp(name, "onProgress") == 0) return (jmethodID)11;
    if (strcmp(name, "<init>") == 0) return (jmethodID)12;
    return (jmethodID)13;
}
static jobject mock_NewObject(JNIEnv *e, jclass c, jmethodID m, ...) {
    (void)e;(void)c;(void)m;
    va_list ap;
    va_start(ap, m);
    struct mock_str *msg = va_arg(ap, struct mock_str *);
    va_end(ap);
    struct mock_str *ex = calloc(1, sizeof(*ex));
    ex->s = strdup(msg && msg->s ? msg->s : "");
    return ex;
}
static jstring mock_NewString(JNIEnv *e, const jchar *u16, jsize len) {
    (void)e;
    struct mock_str *ms = calloc(1, sizeof(*ms));
    ms->s = calloc((size_t)len + 1, 1);
    for (jsize i = 0; i < len; i++) ms->s[i] = (char)(u16[i] & 0x7f);
    return ms;
}
static jbyteArray mock_NewByteArray(JNIEnv *e, jsize len) {
    (void)e;
    struct mock_str *ms = calloc(1, sizeof(*ms));
    ms->s = calloc((size_t)len + 1, 1);
    return ms;
}
static void mock_SetByteArrayRegion(JNIEnv *e, jbyteArray arr, jsize st, jsize len, const jbyte *buf) {
    (void)e;
    struct mock_str *ms = (struct mock_str *)arr;
    memcpy(ms->s + st, buf, (size_t)len);
}
static jobject mock_CallObjectMethod(JNIEnv *e, jobject o, jmethodID m, ...) {
    (void)e;(void)o;(void)m;
    struct mock_str *ms = calloc(1, sizeof(*ms));
    ms->s = strdup(g_target_out_path);
    return ms;
}
static void mock_CallVoidMethod(JNIEnv *e, jobject o, jmethodID m, ...) { (void)e;(void)o;(void)m; }
static const char *mock_GetStringUTFChars(JNIEnv *e, jstring s, jboolean *ic) {
    (void)e;
    if (ic) *ic = JNI_FALSE;
    return ((struct mock_str *)s)->s;
}
static jsize mock_GetStringLength(JNIEnv *e, jstring s) {
    (void)e;
    return (jsize)strlen(((struct mock_str *)s)->s);
}
static void mock_ReleaseStringUTFChars(JNIEnv *e, jstring s, const char *c) { (void)e;(void)s;(void)c; }

static const struct JNINativeInterface_ g_jni_vtable = {
    .FindClass = mock_FindClass,
    .ThrowNew = mock_ThrowNew,
    .Throw = mock_Throw,
    .DeleteLocalRef = mock_DeleteLocalRef,
    .ExceptionCheck = mock_ExceptionCheck,
    .GetObjectClass = mock_GetObjectClass,
    .GetMethodID = mock_GetMethodID,
    .NewObject = mock_NewObject,
    .NewString = mock_NewString,
    .NewByteArray = mock_NewByteArray,
    .SetByteArrayRegion = mock_SetByteArrayRegion,
    .CallObjectMethod = mock_CallObjectMethod,
    .CallVoidMethod = mock_CallVoidMethod,
    .GetStringUTFChars = mock_GetStringUTFChars,
    .GetStringLength = mock_GetStringLength,
    .ReleaseStringUTFChars = mock_ReleaseStringUTFChars,
};

extern jint Java_io_github_kichikuou_xsystem4_ArchiveExtractor_nativeExtractFd(
    JNIEnv *env, jclass clazz, jint fd, jobject callback);

// Write a minimal valid POSIX USTAR .tar file with 1 entry "hello.txt"
static void write_tar(const char *path, const char *entry_name, const char *content) {
    uint8_t blk[2048];
    memset(blk, 0, sizeof(blk));
    size_t clen = strlen(content);
    snprintf((char *)blk, 100, "%s", entry_name);
    snprintf((char *)blk + 100, 8, "0000644");
    snprintf((char *)blk + 108, 8, "0000000");
    snprintf((char *)blk + 116, 8, "0000000");
    snprintf((char *)blk + 124, 12, "%011lo", (unsigned long)clen);
    snprintf((char *)blk + 136, 12, "00000000000");
    memset(blk + 148, ' ', 8);
    blk[156] = '0'; // regular file
    memcpy(blk + 257, "ustar", 6);
    memcpy(blk + 263, "00", 2);
    unsigned sum = 0;
    for (int i = 0; i < 512; i++) sum += blk[i];
    snprintf((char *)blk + 148, 8, "%06o", sum);
    memcpy(blk + 512, content, clen);
    FILE *fp = fopen(path, "wb");
    assert(fp && fwrite(blk, 1, sizeof(blk), fp) == sizeof(blk) && fclose(fp) == 0);
}

int main(void) {
    char tmpdir[] = "/tmp/archjni_reg_XXXXXX";
    assert(mkdtemp(tmpdir) != NULL);
    char tar_path[256], out_path[256], link_path[256];
    snprintf(tar_path, sizeof(tar_path), "%s/sample.tar", tmpdir);
    snprintf(out_path, sizeof(out_path), "%s/hello.txt", tmpdir);
    snprintf(link_path, sizeof(link_path), "%s/symlink.txt", tmpdir);
    write_tar(tar_path, "hello.txt", "Hello ArchiveJNI!");

    JNIEnv env_ptr = &g_jni_vtable;
    JNIEnv *env = &env_ptr;

    // 1. Normal extraction succeeds
    snprintf(g_target_out_path, sizeof(g_target_out_path), "%s", out_path);
    g_fail_next_out_close = false;
    g_has_exception = false;
    int fd = __real_open(tar_path, O_RDONLY);
    assert(fd >= 0);
    jint n = Java_io_github_kichikuou_xsystem4_ArchiveExtractor_nativeExtractFd(env, (jclass)1, fd, (jobject)2);
    __real_close(fd);
    assert(n == 1 && !g_has_exception);
    assert(access(out_path, F_OK) == 0);
    unlink(out_path);

    // 2. close(out_fd) returns -1 (ENOSPC) -> MUST unlink pending_path and throw ENOSPC!
    g_fail_next_out_close = true;
    g_has_exception = false;
    g_last_exception[0] = '\0';
    fd = __real_open(tar_path, O_RDONLY);
    assert(fd >= 0);
    n = Java_io_github_kichikuou_xsystem4_ArchiveExtractor_nativeExtractFd(env, (jclass)1, fd, (jobject)2);
    __real_close(fd);
    assert(n == -1 && g_has_exception);
    assert(strstr(g_last_exception, "ENOSPC") != NULL);
    assert(access(out_path, F_OK) != 0); // partial/unflushed output file MUST be unlinked!

    // 3. open() fails with ELOOP on pre-existing symlink -> MUST NOT unlink symlink!
    assert(symlink(tar_path, link_path) == 0);
    snprintf(g_target_out_path, sizeof(g_target_out_path), "%s", link_path);
    g_fail_next_out_close = false;
    g_has_exception = false;
    fd = __real_open(tar_path, O_RDONLY);
    assert(fd >= 0);
    n = Java_io_github_kichikuou_xsystem4_ArchiveExtractor_nativeExtractFd(env, (jclass)1, fd, (jobject)2);
    __real_close(fd);
    assert(n == -1 && g_has_exception);
    struct stat lst;
    assert(lstat(link_path, &lst) == 0 && S_ISLNK(lst.st_mode)); // symlink still intact!

    unlink(link_path);
    unlink(tar_path);
    rmdir(tmpdir);
    puts("OK");
    return 0;
}
"""
        out = compile_and_run_c(
            harness,
            sources=[REPO_ROOT / "archive_jni" / "archive_jni.c"],
            include_dirs=[],
            cflags=[*pkg_flags("libarchive", mode="--cflags")],
            ldflags=["-Wl,--wrap=open", "-Wl,--wrap=close", *pkg_flags("libarchive", mode="--libs")],
            extra_files={"jni.h": jni_h},
            # Note: ASan intercepts open/close differently from --wrap on some distros; test without ASan interceptor clash
            sanitizer=False,
        )
        self.assertEqual(out, "OK")

    def test_09_vita_renderer_movie_system3_fileio_and_libsys4_file(self):
        """Findings 1, 2, 6, 13: renderer.c GFX_UNIFORM_VALID, movie_plmpeg.c GL_LUMINANCE, system3 FILEIO atomicity, libsys4 file.c."""
        # 9A. Finding 1: renderer.c has ZERO remaining raw signed uniform location checks
        rend_src = (XS4_ROOT / "src" / "3d" / "renderer.c").read_text(encoding="utf-8")
        self.assertIsNone(re.search(r"p->[a-zA-Z0-9_.\[\]]+\s*>=\s*0", rend_src))
        self.assertIsNone(re.search(r"if\s*\(\s*loc\s*<\s*0\s*\)", rend_src))
        self.assertGreaterEqual(rend_src.count("GFX_UNIFORM_VALID("), 45)
        self.assertEqual(rend_src.count("if (!GFX_UNIFORM_VALID(loc))"), 5)

        # 9B. Finding 2: compile movie_plmpeg.c's update_texture() under -D__vita__ and non-Vita
        movie_src = (XS4_ROOT / "src" / "movie_plmpeg.c").read_text(encoding="utf-8")
        m_upd = re.search(r"static void update_texture\(.*?\n\}", movie_src, re.DOTALL)
        self.assertIsNotNone(m_upd)
        upd_fn = m_upd.group(0)
        for is_vita in (True, False):
            mv_harness = f"""
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
typedef unsigned int GLuint;
typedef unsigned int GLenum;
typedef int GLint;
typedef int GLsizei;
#define GL_TEXTURE_2D 0x0DE1
#define GL_UNSIGNED_BYTE 0x1401
#define GL_LUMINANCE 0x1909
#define GL_R8 0x8229
#define GL_RED 0x1903
typedef struct {{ int width, height; uint8_t *data; }} plm_plane_t;
struct movie_context {{ GLuint textures[3]; int tex_w[3]; int tex_h[3]; }};
static GLenum last_ifmt = 0, last_fmt = 0, last_sub_fmt = 0;
static void glActiveTexture(GLuint u) {{ (void)u; }}
static void glBindTexture(GLenum t, GLuint id) {{ (void)t;(void)id; }}
static void glTexImage2D(GLenum t, GLint l, GLint ifmt, GLsizei w, GLsizei h, GLint b, GLenum fmt, GLenum ty, const void *p) {{
    (void)t;(void)l;(void)w;(void)h;(void)b;(void)ty;(void)p;
    last_ifmt = (GLenum)ifmt; last_fmt = fmt;
}}
static void glTexSubImage2D(GLenum t, GLint l, GLint x, GLint y, GLsizei w, GLsizei h, GLenum fmt, GLenum ty, const void *p) {{
    (void)t;(void)l;(void)x;(void)y;(void)w;(void)h;(void)ty;(void)p;
    last_sub_fmt = fmt;
}}
{upd_fn}
int main(void) {{
    struct movie_context mc = {{ .textures = {{1, 2, 3}} }};
    uint8_t px[16] = {{0}};
    plm_plane_t pl = {{ .width = 4, .height = 4, .data = px }};
    update_texture(0, &mc, 0, &pl);
    update_texture(0, &mc, 0, &pl);
#ifdef __vita__
    assert(last_ifmt == GL_LUMINANCE && last_fmt == GL_LUMINANCE && last_sub_fmt == GL_LUMINANCE);
#else
    assert(last_ifmt == GL_R8 && last_fmt == GL_RED && last_sub_fmt == GL_RED);
#endif
    puts("OK");
    return 0;
}}
"""
            out = compile_and_run_c(
                mv_harness,
                sources=[],
                include_dirs=[],
                cflags=["-D__vita__"] if is_vita else [],
            )
            self.assertEqual(out, "OK")

        # 9C. Finding 6: extract and compile+run the patched system3 FILEIO C++ block from cmake/system3/CMakeLists.txt
        cm_src = (REPO_ROOT / "cmake" / "system3" / "CMakeLists.txt").read_text(encoding="utf-8")
        # Grab the second replacement block in "fileio.cpp cached case-insensitive directory lookup"
        m_fio = re.search(
            r'alicehub_patch_replace\(patched_fileio_cpp\s*\[=\[std::string FindFile.*?\]=\]\s*\[=\[(.*?)\]=\]\s*"fileio\.cpp cached case-insensitive directory lookup"\)',
            cm_src,
            re.DOTALL,
        )
        self.assertIsNotNone(m_fio, "Could not locate patched fileio.cpp block in cmake/system3/CMakeLists.txt")
        fio_body = m_fio.group(1)
        self.assertIn("MoveFileExW", fio_body)
        self.assertIn("MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH", fio_body)
        self.assertIn("fsync(fileno(fp))", fio_body)
        self.assertIn("_commit(_fileno(fp))", fio_body)

        sys3_harness = f"""
#include <assert.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <memory>
#include <mutex>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include <unordered_map>

#define FILEIO_READ_BINARY  1
#define FILEIO_WRITE_BINARY 2
#define FILEIO_SAVEDATA     4

static int g_fail_rename = 0;
extern "C" int __real_rename(const char *o, const char *n);
extern "C" int __wrap_rename(const char *o, const char *n) {{
    if (g_fail_rename) {{ errno = EACCES; return -1; }}
    return __real_rename(o, n);
}}

class FILEIO {{
public:
    FILE *fp;
    int mode_;
    static std::string savedir;
    FILEIO(FILE *f, int m) : fp(f), mode_(m) {{}}
    ~FILEIO();
    static void set_savedir(const std::string& dir);
    static int stat_save(int index, struct stat* buf);
    static std::unique_ptr<FILEIO> open(const char *file_name, int mode);
    static std::string savefile_name(int index) {{ return "SAVE" + std::to_string(index) + ".DAT"; }}
}};
std::string FILEIO::savedir = ".";

namespace {{
{fio_body}

int main() {{
    char tmpdir[] = "/tmp/sys3_fio_reg_XXXXXX";
    assert(mkdtemp(tmpdir) != nullptr);
    FILEIO::set_savedir(tmpdir);

    std::string final_p = std::string(tmpdir) + "/SAVE0.DAT";
    std::string tmp_p = final_p + ".tmp";

    // 1. Atomic staged save succeeds and removes .tmp
    {{
        auto fio = FILEIO::open("SAVE0.DAT", FILEIO_SAVEDATA | FILEIO_WRITE_BINARY);
        assert(fio != nullptr);
        // While open, .tmp exists and final does NOT yet exist
        assert(access(tmp_p.c_str(), F_OK) == 0);
        assert(access(final_p.c_str(), F_OK) != 0);
        assert(fwrite("SAVE_V1", 1, 7, fio->fp) == 7);
    }}
    assert(access(final_p.c_str(), F_OK) == 0);
    assert(access(tmp_p.c_str(), F_OK) != 0);

    // 2. When rename fails on overwrite, SAVE_V1 survives intact and .tmp is unlinked!
    g_fail_rename = 1;
    {{
        auto fio = FILEIO::open("SAVE0.DAT", FILEIO_SAVEDATA | FILEIO_WRITE_BINARY);
        assert(fio != nullptr);
        assert(fwrite("SAVE_V2_BROKEN", 1, 14, fio->fp) == 14);
    }}
    g_fail_rename = 0;
    assert(access(tmp_p.c_str(), F_OK) != 0);
    {{
        auto fio = FILEIO::open("SAVE0.DAT", FILEIO_SAVEDATA | FILEIO_READ_BINARY);
        assert(fio != nullptr);
        char buf[32] = {{0}};
        assert(fread(buf, 1, sizeof(buf) - 1, fio->fp) == 7);
        assert(strcmp(buf, "SAVE_V1") == 0);
    }}

    // 3. Simulated stream error (ferror) aborts commit, keeps SAVE_V1, and unlinks .tmp!
    {{
        auto fio = FILEIO::open("SAVE0.DAT", FILEIO_SAVEDATA | FILEIO_WRITE_BINARY);
        assert(fio != nullptr);
        // Reading from a write-only FILE* sets ferror(fp) cleanly
        fgetc(fio->fp);
        assert(ferror(fio->fp) != 0);
    }}
    assert(access(tmp_p.c_str(), F_OK) != 0);
    {{
        auto fio = FILEIO::open("SAVE0.DAT", FILEIO_SAVEDATA | FILEIO_READ_BINARY);
        assert(fio != nullptr);
        char buf[32] = {{0}};
        assert(fread(buf, 1, sizeof(buf) - 1, fio->fp) == 7);
        assert(strcmp(buf, "SAVE_V1") == 0);
    }}

    unlink(final_p.c_str());
    rmdir(tmpdir);
    puts("OK");
    return 0;
}}
"""
        out_s3 = compile_and_run_c(
            sys3_harness,
            sources=[],
            include_dirs=[],
            compiler="g++",
            std="c++17",
            ext=".cpp",
            ldflags=["-Wl,--wrap=rename"],
        )
        self.assertEqual(out_s3, "OK")

        # 9C-Vita: Verify ALICEHUB_VITA non-replacing rename (EEXIST on existing dst) overwrites cleanly
        vita_sys3_harness = f"""
#include <assert.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <memory>
#include <mutex>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include <unordered_map>

#define FILEIO_READ_BINARY  1
#define FILEIO_WRITE_BINARY 2
#define FILEIO_SAVEDATA     4

extern "C" int __real_rename(const char *o, const char *n);
extern "C" int __wrap_rename(const char *o, const char *n) {{
    if (access(n, F_OK) == 0) {{ errno = EEXIST; return -1; }}
    return __real_rename(o, n);
}}

class FILEIO {{
public:
    FILE *fp;
    int mode_;
    static std::string savedir;
    FILEIO(FILE *f, int m) : fp(f), mode_(m) {{}}
    ~FILEIO();
    static void set_savedir(const std::string& dir);
    static int stat_save(int index, struct stat* buf);
    static std::unique_ptr<FILEIO> open(const char *file_name, int mode);
    static std::string savefile_name(int index) {{ return "SAVE" + std::to_string(index) + ".DAT"; }}
}};
std::string FILEIO::savedir = ".";

namespace {{
{fio_body}

int main() {{
    char tmpdir[] = "/tmp/sys3_vita_fio_XXXXXX";
    assert(mkdtemp(tmpdir) != nullptr);
    FILEIO::set_savedir(tmpdir);

    std::string final_p = std::string(tmpdir) + "/SAVE0.DAT";
    std::string tmp_p = final_p + ".tmp";
    std::string bak_p = final_p + ".switch-old";

    {{
        auto fio = FILEIO::open("SAVE0.DAT", FILEIO_SAVEDATA | FILEIO_WRITE_BINARY);
        assert(fio != nullptr);
        assert(fwrite("VITA_V1", 1, 7, fio->fp) == 7);
    }}
    {{
        auto fio = FILEIO::open("SAVE0.DAT", FILEIO_SAVEDATA | FILEIO_WRITE_BINARY);
        assert(fio != nullptr);
        assert(fwrite("VITA_V2_OK", 1, 10, fio->fp) == 10);
    }}
    assert(access(tmp_p.c_str(), F_OK) != 0);
    assert(access(bak_p.c_str(), F_OK) != 0);
    {{
        auto fio = FILEIO::open("SAVE0.DAT", FILEIO_SAVEDATA | FILEIO_READ_BINARY);
        assert(fio != nullptr);
        char buf[32] = {{0}};
        assert(fread(buf, 1, sizeof(buf) - 1, fio->fp) == 10);
        assert(strcmp(buf, "VITA_V2_OK") == 0);
    }}

    unlink(final_p.c_str());
    rmdir(tmpdir);
    puts("OK");
    return 0;
}}
"""
        out_s3_vita = compile_and_run_c(
            vita_sys3_harness,
            sources=[],
            include_dirs=[],
            compiler="g++",
            std="c++17",
            ext=".cpp",
            cflags=["-DALICEHUB_VITA"],
            ldflags=["-Wl,--wrap=rename"],
        )
        self.assertEqual(out_s3_vita, "OK")

        # 9D. Finding 13: libsys4/src/file.c Apple normalize_to_nfc NULL guards & Windows realpath_utf8 free(relpath)
        file_c = (LIBSYS4_SRC / "file.c").read_text(encoding="utf-8")
        self.assertIn("if (!cfstr)\n\t\treturn xstrdup(str);", file_c.replace("\r\n", "\n"))
        self.assertIn("if (!normalized) {\n\t\tCFRelease(cfstr);\n\t\treturn xstrdup(str);\n\t}", file_c.replace("\r\n", "\n"))
        m_rp = re.search(r"char \*realpath_utf8\(const char \*upath\).*?\n\}", file_c.replace("\r\n", "\n"), re.DOTALL)
        self.assertIsNotNone(m_rp)
        self.assertGreaterEqual(m_rp.group(0).count("free(relpath);"), 2)

    def test_10_xsystem35_bmp_bounds_and_cg_static_link(self):
        """Item 1: xsystem35 BMP 8/24-bit sized bounds/overflow hardening + cg.c wiring & static lib override."""
        harness = r"""
#include <assert.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "portab.h"
#include "LittleEndian.h"
#include "nact.h"
#include "cg.h"
#include "bmp.h"
#include "pms.h"
#include "qnt.h"
#include "vsp.h"
#include "ald_manager.h"

NACTINFO nact_storage;
NACTINFO *nact = &nact_storage;

static uint8_t *g_ald_data = NULL;
static size_t g_ald_size = 0;
dridata *ald_getdata(DRIFILETYPE type, int no) {
    (void)type; (void)no;
    if (!g_ald_data) return NULL;
    dridata *d = calloc(1, sizeof(dridata));
    d->data = (char *)g_ald_data;
    d->size = (int)g_ald_size;
    return d;
}
void ald_freedata(dridata *d) { free(d); }
bool jpeg_checkfmt(uint8_t *d) { (void)d; return false; }
cgdata *jpeg_extract(uint8_t *d, size_t s) { (void)d; (void)s; return NULL; }
void ags_drawCg(cgdata *cg, int x, int y, int br, int sc, bool ab) { (void)cg;(void)x;(void)y;(void)br;(void)sc;(void)ab; }
void ags_updateArea(int x, int y, int w, int h) { (void)x;(void)y;(void)w;(void)h; }
void ags_setPalettes(SDL_Color *p, int s, int c) { (void)p;(void)s;(void)c; }
void ags_setPaletteToSystem(int s, int c) { (void)s;(void)c; }
void ags_alpha_setPixel(int x, int y, int w, int h, uint8_t *b) { (void)x;(void)y;(void)w;(void)h;(void)b; }
void ags_drawCgAlphaMap(cgdata *cg, int x, int y) { (void)cg;(void)x;(void)y; }
FILE *fc_open(const char *f, char m) { (void)f;(void)m; return NULL; }
void sys_exit(int c) { (void)c; abort(); }
void sys_error(char *fmt, ...) { (void)fmt; abort(); }
void sys_message(int lv, char *fmt, ...) { (void)lv; (void)fmt; }

static void put_le32(uint8_t *b, size_t off, uint32_t v) {
    b[off+0] = (uint8_t)(v & 0xff);
    b[off+1] = (uint8_t)((v >> 8) & 0xff);
    b[off+2] = (uint8_t)((v >> 16) & 0xff);
    b[off+3] = (uint8_t)((v >> 24) & 0xff);
}
static void put_le16(uint8_t *b, size_t off, uint16_t v) {
    b[off+0] = (uint8_t)(v & 0xff);
    b[off+1] = (uint8_t)((v >> 8) & 0xff);
}

int main(void) {
    nact->ags.world_depth = 24;
    cg_init();

    // 1. Short buffers (< 54 bytes) and NULL rejected
    uint8_t tiny[16] = { 'B', 'M' };
    assert(!bmp256_checkfmt_sized(NULL, 100));
    assert(!bmp16m_checkfmt_sized(NULL, 100));
    assert(!bmp256_checkfmt_sized(tiny, sizeof(tiny)));
    assert(!bmp16m_checkfmt_sized(tiny, sizeof(tiny)));
    assert(bmp256_extract_sized(tiny, sizeof(tiny)) == NULL);
    assert(bmp16m_extract_sized(tiny, sizeof(tiny)) == NULL);

    // 2. Zero, negative, and oversized dimensions rejected
    uint8_t hdr[64] = {0};
    hdr[0] = 'B'; hdr[1] = 'M';
    put_le32(hdr, 14, 40);
    put_le16(hdr, 28, 8);
    put_le32(hdr, 18, 0); put_le32(hdr, 22, 4);
    assert(!bmp256_checkfmt_sized(hdr, sizeof(hdr)));
    put_le32(hdr, 18, 4); put_le32(hdr, 22, 0);
    assert(!bmp256_checkfmt_sized(hdr, sizeof(hdr)));
    put_le32(hdr, 18, (uint32_t)-4); put_le32(hdr, 22, 4);
    assert(!bmp256_checkfmt_sized(hdr, sizeof(hdr)));
    put_le32(hdr, 18, 32769); put_le32(hdr, 22, 4);
    assert(!bmp256_checkfmt_sized(hdr, sizeof(hdr)));
    put_le32(hdr, 18, 16384); put_le32(hdr, 22, 16384); // > 64M pixels
    assert(!bmp256_checkfmt_sized(hdr, sizeof(hdr)));

    put_le16(hdr, 28, 24);
    put_le32(hdr, 18, 0); put_le32(hdr, 22, 2);
    assert(!bmp16m_checkfmt_sized(hdr, sizeof(hdr)));
    put_le32(hdr, 18, 32769); put_le32(hdr, 22, 2);
    assert(!bmp16m_checkfmt_sized(hdr, sizeof(hdr)));

    // 3. 8-bit BMP: valid 5x2 (row_stride = 8, pixel_bytes = 16) + malformed variants
    {
        size_t pal_off = 54;
        size_t pix_off = 54 + 1024;
        size_t total = pix_off + 8 * 2;
        uint8_t *buf = calloc(total, 1);
        buf[0] = 'B'; buf[1] = 'M';
        put_le32(buf, 2, (uint32_t)total);
        put_le32(buf, 10, (uint32_t)pix_off);
        put_le32(buf, 14, 40);
        put_le32(buf, 18, 5); // w=5 -> row_stride=8
        put_le32(buf, 22, 2); // h=2
        put_le16(buf, 28, 8);
        // Palette entry 7: B=0x11, G=0x22, R=0x33
        buf[pal_off + 7 * 4 + 0] = 0x11;
        buf[pal_off + 7 * 4 + 1] = 0x22;
        buf[pal_off + 7 * 4 + 2] = 0x33;
        // Bottom row (y=1 in output) at pix_off + 0: [1,2,3,4,5, pad, pad, pad]
        for (int j = 0; j < 5; j++) buf[pix_off + j] = (uint8_t)(1 + j);
        // Top row (y=0 in output) at pix_off + 8: [7,8,9,10,11, pad, pad, pad]
        for (int j = 0; j < 5; j++) buf[pix_off + 8 + j] = (uint8_t)(7 + j);

        cgdata *cg = bmp256_extract_sized(buf, total);
        assert(cg != NULL && cg->type == ALCG_BMP8 && cg->width == 5 && cg->height == 2 && cg->depth == 8);
        assert(cg->pal[7].b == 0x11 && cg->pal[7].g == 0x22 && cg->pal[7].r == 0x33 && cg->pal[7].a == 255);
        assert(cg->pic[0] == 7 && cg->pic[4] == 11);
        assert(cg->pic[5] == 1 && cg->pic[9] == 5);
        cgdata_free(cg);

        // Truncated by 1 byte -> rejected!
        assert(bmp256_extract_sized(buf, total - 1) == NULL);

        // Via cg_get_info -> proves strong bmp256_extract_sized from libsrc_lib.a overrode cg.c weak fallback!
        g_ald_data = buf;
        g_ald_size = total - 1;
        SDL_Rect info = {1, 1, 1, 1};
        cg_get_info(1, &info);
        assert(info.w == 0 && info.h == 0);

        g_ald_size = total;
        cg_get_info(2, &info);
        assert(info.w == 5 && info.h == 2);

        // Signed overflow in info_size (14 + INT_MAX) rejected
        put_le32(buf, 14, (uint32_t)INT_MAX);
        assert(bmp256_extract_sized(buf, total) == NULL);
        // Palette OOB (pp + 1024 > size) rejected
        put_le32(buf, 14, 100);
        assert(bmp256_extract_sized(buf, total) == NULL);
        // Negative/high-bit bmpDp rejected
        put_le32(buf, 14, 40);
        put_le32(buf, 10, 0x80000000u);
        assert(bmp256_extract_sized(buf, total) == NULL);

        free(buf);
    }

    // 4. 24-bit BMP: valid 3x2 (row_stride = 12, pixel_bytes = 24) + truncated + cg_load_as_sdlsurface_from_data
    {
        size_t pix_off = 54;
        size_t total = pix_off + 12 * 2;
        uint8_t *buf = calloc(total, 1);
        buf[0] = 'B'; buf[1] = 'M';
        put_le32(buf, 2, (uint32_t)total);
        put_le32(buf, 10, (uint32_t)pix_off);
        put_le32(buf, 14, 40);
        put_le32(buf, 18, 3); // w=3 -> 3*3=9 -> padded row_stride=12
        put_le32(buf, 22, 2); // h=2
        put_le16(buf, 28, 24);
        // Top row (y=0 in output) is at pix_off + 12: pixel (0,0) = pure red (B=0, G=0, R=0xFF)
        buf[pix_off + 12 + 0] = 0x00;
        buf[pix_off + 12 + 1] = 0x00;
        buf[pix_off + 12 + 2] = 0xff;
        // Bottom row (y=1 in output) is at pix_off + 0: pixel (0,1) = pure blue (B=0xFF, G=0, R=0)
        buf[pix_off + 0] = 0xff;
        buf[pix_off + 1] = 0x00;
        buf[pix_off + 2] = 0x00;

        cgdata *cg = bmp16m_extract_sized(buf, total);
        assert(cg != NULL && cg->type == ALCG_BMP24 && cg->width == 3 && cg->height == 2 && cg->depth == 16);
        uint16_t *px = (uint16_t *)cg->pic;
        assert(px[0] == (uint16_t)(31u << 11)); // red in RGB565
        assert(px[3] == (uint16_t)31u);         // blue in RGB565
        cgdata_free(cg);

        // Truncated by 1 byte -> rejected by both bmp16m_extract_sized and cg_load_as_sdlsurface_from_data!
        assert(bmp16m_extract_sized(buf, total - 1) == NULL);
        assert(cg_load_as_sdlsurface_from_data(buf, total - 1, false, false) == NULL);

        SDL_Surface *sf = cg_load_as_sdlsurface_from_data(buf, total, false, false);
        assert(sf != NULL && sf->w == 3 && sf->h == 2);
        SDL_FreeSurface(sf);

        // Negative/OOB bmpDp rejected
        put_le32(buf, 10, 0x80000000u);
        assert(bmp16m_extract_sized(buf, total) == NULL);

        free(buf);
    }

    puts("OK");
    return 0;
}
"""
        with tempfile.TemporaryDirectory(prefix="global_review_bmp_static_") as tmp:
            td = Path(tmp)
            (td / "config.h").write_text('#define VERSION "test"\n#define ENABLE_SDL2 1\n', encoding="utf-8")
            (td / "harness.c").write_text(harness, encoding="utf-8")
            sdl_cflags = pkg_flags("sdl2", mode="--cflags")
            sdl_libs = pkg_flags("sdl2", mode="--libs")
            base_cflags = [
                "-std=gnu11", "-O2", "-ffunction-sections", "-fdata-sections",
                "-D_DEFAULT_SOURCE", "-DXSYSTEM35_SDL_VERSION=2", "-Wno-pointer-sign",
                "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
                f"-I{td}", f"-I{XS35_SRC}", *sdl_cflags,
            ]
            objs = []
            for src in (XS35_SRC / "bmp.c", XS35_SRC / "pms.c", XS35_SRC / "qnt.c", XS35_SRC / "vsp.c"):
                obj = td / (src.stem + ".o")
                res = subprocess.run(["gcc", *base_cflags, "-c", str(src), "-o", str(obj)], capture_output=True, text=True)
                self.assertEqual(res.returncode, 0, msg=res.stderr)
                objs.append(str(obj))
            lib_a = td / "libsrc_lib.a"
            res = subprocess.run(["ar", "rcs", str(lib_a), *objs], capture_output=True, text=True)
            self.assertEqual(res.returncode, 0, msg=res.stderr)

            bin_path = td / "bmp_test"
            cmd = [
                "gcc", *base_cflags, "-Wl,--gc-sections",
                str(td / "harness.c"),
                str(XS35_SRC / "cg.c"),
                str(XS35_SRC / "cache.c"),
                str(XS35_SRC / "variable.c"),
                str(XS35_SRC / "utfsjis.c"),
                str(lib_a),
                "-o", str(bin_path),
                *sdl_libs, "-lz", "-lm",
            ]
            comp = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(comp.returncode, 0, msg=comp.stderr)
            run = subprocess.run([str(bin_path)], capture_output=True, text=True, timeout=30)
            self.assertEqual(run.returncode, 0, msg=f"STDERR:\n{run.stderr}\nSTDOUT:\n{run.stdout}")
            self.assertEqual(run.stdout.strip(), "OK")

    def test_11_xsystem35_sl_loadstack_bounds_and_save_loadall_prevalidation(self):
        """Item 2: xsystem35 sl_loadStack() bounds/infinite-loop hardening & save_loadAll() pre-validation."""
        harness = r"""
#include <assert.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "portab.h"
#include "LittleEndian.h"
#include "ald_manager.h"
#include "filecheck.h"
#include "message.h"
#include "savedata.h"
#include "scenario.h"
#include "variable.h"
#include "xsystem35.h"

NACTINFO nact_storage;
NACTINFO *nact = &nact_storage;

static uint8_t g_fake_sco[64] = { 'S', '3', '8', '0', 8, 0, 0, 0 };
dridata *ald_getdata(DRIFILETYPE type, int no) {
    (void)type;
    if (no < 0 || no > 10) return NULL;
    dridata *d = calloc(1, sizeof(dridata));
    d->data = (char *)g_fake_sco;
    d->size = (int)sizeof(g_fake_sco);
    return d;
}
void ald_freedata(dridata *d) { free(d); }
void sl_restoreTextColor(uint8_t type, uint8_t color) { (void)type; (void)color; }
void sl_restoreTextSize(uint8_t type, int size) { (void)type; (void)size; }
void msg_setMessageLocation(int x, int y) { (void)x; (void)y; }
FILE *fc_open(const char *f, char m) { (void)f; (void)m; return NULL; }
char *fc_resolve_existing_path(const char *path) {
    return (path && access(path, F_OK) == 0) ? strdup(path) : NULL;
}
int fc_remove_case_variants(const char *p, bool keep, const char *bak) { (void)p;(void)keep;(void)bak; return 0; }
void sys_exit(int c) { (void)c; abort(); }
void sys_error(char *fmt, ...) { (void)fmt; abort(); }
void sys_message(int lv, char *fmt, ...) { (void)lv; (void)fmt; }

int main(void) {
    char tmpdir[] = "/tmp/xs35_stack_reg_XXXXXX";
    assert(mkdtemp(tmpdir) != NULL);
    char slot0[256];
    snprintf(slot0, sizeof(slot0), "%s/save0.asd", tmpdir);
    nact->files.save_fname[0] = slot0;

    v_init();
    svar_init(4);
    svar_set(1, "hello");
    assert(sl_init());

    // Push a valid stack (nearcall + farcall + textstate) and snapshot it in SAVEFMT_XSYS35
    sl_callNear(0x1234);
    sl_pushTextColor(1, 7);
    sl_pushTextSize(2, 24);
    sl_pushTextLoc(10, 20);
    int saved_size = 0;
    uint8_t *saved_stack = sl_saveStack(SAVEFMT_XSYS35, &saved_size);
    assert(saved_stack != NULL && saved_size > 0 && (size_t)saved_size % sizeof(int) == 0);

    // 1. Round-trip valid SAVEFMT_XSYS35 stack
    sl_clearStack(false);
    sl_loadStack(SAVEFMT_XSYS35, saved_stack, saved_size);
    struct stack_info info;
    sl_getStackInfo(&info);
    assert(info.label_calls == 1);

    // 2. Malicious sl_loadStack payloads must NOT hang, crash, leak, or mutate live stack!
    // (a) negative size & unaligned size & oversized
    sl_loadStack(SAVEFMT_XSYS35, saved_stack, -4);
    sl_loadStack(SAVEFMT_XSYS35, saved_stack, 5);
    sl_loadStack(SAVEFMT_XSYS35, saved_stack, 32 * 1024 * 1024);
    sl_loadStack(SAVEFMT_SYS38, saved_stack, -1);
    sl_loadStack(SAVEFMT_SYS38, saved_stack, 32 * 1024 * 1024);
    sl_getStackInfo(&info);
    assert(info.label_calls == 1);

    // (b) raw_len == -2 (previously infinite loop: len = -2 + 2 = 0, p -= 0)
    int loop_payload[2] = { -2, 1 };
    sl_loadStack(SAVEFMT_XSYS35, (uint8_t *)loop_payload, (int)sizeof(loop_payload));
    sl_getStackInfo(&info);
    assert(info.label_calls == 1);

    // (c) raw_len == -10 (previously advances p past end of buffer -> heap OOB read)
    int neg_payload[2] = { -10, 1 };
    sl_loadStack(SAVEFMT_XSYS35, (uint8_t *)neg_payload, (int)sizeof(neg_payload));
    sl_getStackInfo(&info);
    assert(info.label_calls == 1);

    // (d) raw_len == INT_MAX (previously signed overflow in p[-2] + 2)
    int ovf_payload[2] = { INT_MAX, 1 };
    sl_loadStack(SAVEFMT_XSYS35, (uint8_t *)ovf_payload, (int)sizeof(ovf_payload));
    sl_getStackInfo(&info);
    assert(info.label_calls == 1);

    // (e) raw_len larger than remaining ints (underflow past data start)
    int under_payload[3] = { 0, 50, 1 };
    sl_loadStack(SAVEFMT_XSYS35, (uint8_t *)under_payload, (int)sizeof(under_payload));
    sl_getStackInfo(&info);
    assert(info.label_calls == 1);

    // (f) 1 valid trailing frame preceded by 1 stray int (tests partial linked-list cleanup under ASan/LSan!)
    int partial_payload[4] = { 99, 0x1234, 1, 1 }; // trailing SAVE_NEARJMP (len=3), leaving 1 int (<2)!
    sl_loadStack(SAVEFMT_XSYS35, (uint8_t *)partial_payload, (int)sizeof(partial_payload));
    sl_getStackInfo(&info);
    assert(info.label_calls == 1);

    // (g) unknown frame tag preceded by valid frame (tests cleanup & no SYSERROR abort!)
    int badtag_payload[6] = { 0, 1, 99, 0x1234, 1, 1 };
    sl_loadStack(SAVEFMT_XSYS35, (uint8_t *)badtag_payload, (int)sizeof(badtag_payload));
    sl_getStackInfo(&info);
    assert(info.label_calls == 1);

    free(saved_stack);

    // 3. Full save_loadAll() pre-validation: corrupted SAVEFMT_XSYS35 stack must return SAVE_LOADERR
    //    BEFORE mutating live nact / scenario page / stack!
    assert(save_setFormat("xsystem35"));
    nact->sel.MsgFontSize = 18;
    assert(save_saveAll(0) == SAVE_SAVEOK1);

    // Read save file and corrupt its stack section with raw_len = -2
    FILE *fp = fopen(slot0, "r+b");
    assert(fp != NULL);
    fseek(fp, 0, SEEK_END);
    long fsz = ftell(fp);
    assert(fsz > 0);
    fseek(fp, 0, SEEK_SET);
    uint8_t *fbuf = malloc((size_t)fsz);
    assert(fread(fbuf, 1, (size_t)fsz, fp) == (size_t)fsz);
    // asd_baseHdr has 96 bytes before selWinInfo[SELWINMAX] + msgWinInfo[MSGWINMAX] (8 bytes each).
    size_t stackinfo_field_off = 96u + (size_t)(SELWINMAX + MSGWINMAX) * 8u;
    int stack_off = 0;
    memcpy(&stack_off, fbuf + stackinfo_field_off, sizeof(int));
    assert(stack_off > 0 && (size_t)stack_off + 16 < (size_t)fsz);
    int stack_len = 0;
    memcpy(&stack_len, fbuf + stack_off, sizeof(int));
    assert(stack_len >= 8 && (size_t)stack_off + 16 + (size_t)stack_len <= (size_t)fsz);
    // Corrupt raw_len of the last frame (at end - 8) to -2
    int bad_raw_len = -2;
    memcpy(fbuf + stack_off + 16 + stack_len - 8, &bad_raw_len, sizeof(int));
    fseek(fp, 0, SEEK_SET);
    assert(fwrite(fbuf, 1, (size_t)fsz, fp) == (size_t)fsz);
    fclose(fp);
    free(fbuf);

    // Mutate live state to sentinel values and attempt load -> must fail and preserve live state!
    nact->sel.MsgFontSize = 77;
    assert(save_loadAll(0) == SAVE_LOADERR);
    assert(nact->sel.MsgFontSize == 77);
    sl_getStackInfo(&info);
    assert(info.label_calls == 1);

    unlink(slot0);
    rmdir(tmpdir);
    puts("OK");
    return 0;
}
"""
        out = compile_and_run_c(
            harness,
            sources=[
                XS35_SRC / "scenario.c",
                XS35_SRC / "savedata.c",
                XS35_SRC / "variable.c",
                XS35_SRC / "utfsjis.c",
            ],
            include_dirs=[XS35_SRC],
            cflags=["-DXSYSTEM35_SDL_VERSION=2", "-Wno-pointer-sign", *pkg_flags("sdl2", mode="--cflags")],
            ldflags=[*pkg_flags("sdl2", mode="--libs"), "-lm"],
            extra_files={"config.h": '#define VERSION "test"\n#define ENABLE_SDL2 1\n'},
        )
        self.assertEqual(out, "OK")

    def test_12_ain_string_initvals_leak_and_duplicate_index_uaf(self):
        """Item 9: ain.c undistributed AIN_STRING initvals leak (dup GSET + err:) & duplicate-index UAF."""
        harness = r"""
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "system4.h"
#include "system4/ain.h"
#include "system4/little_endian.h"

struct buf { uint8_t *data; size_t len, cap; };
static void buf_bytes(struct buf *b, const void *p, size_t n) {
    if (b->len + n > b->cap) {
        size_t nc = b->cap ? b->cap * 2 : 256;
        while (nc < b->len + n) nc *= 2;
        b->data = realloc(b->data, nc);
        assert(b->data != NULL);
        b->cap = nc;
    }
    memcpy(b->data + b->len, p, n);
    b->len += n;
}
static void buf_tag(struct buf *b, const char tag[4]) { buf_bytes(b, tag, 4); }
static void buf_i32(struct buf *b, int32_t v) {
    uint8_t tmp[4]; LittleEndian_putDW(tmp, 0, (uint32_t)v); buf_bytes(b, tmp, 4);
}
static void buf_cstr(struct buf *b, const char *s) { buf_bytes(b, s, strlen(s) + 1); }

static void write_encrypted_ain(const char *path, const struct buf *b) {
    uint8_t *enc = malloc(b->len);
    assert(enc != NULL);
    memcpy(enc, b->data, b->len);
    ain_decrypt(enc, b->len);
    FILE *fp = fopen(path, "wb");
    assert(fp != NULL && fwrite(enc, 1, b->len, fp) == b->len && fclose(fp) == 0);
    free(enc);
}
static char *dup_conv(const char *s) { return strdup(s); }

static void append_one_string_global(struct buf *b) {
    // v6 GLOB entry: name, data_type (AIN_STRING=12), struct_type (-1), rank (0), group_index (0)
    buf_tag(b, "GLOB");
    buf_i32(b, 1);
    buf_cstr(b, "g_str");
    buf_i32(b, AIN_STRING);
    buf_i32(b, -1);
    buf_i32(b, 0);
    buf_i32(b, 0);
}

int main(void) {
    char tmpdir[] = "/tmp/ain_gset_reg_XXXXXX";
    assert(mkdtemp(tmpdir) != NULL);
    char path[256];
    snprintf(path, sizeof(path), "%s/gset.ain", tmpdir);
    int err = 0;

    // 1. Duplicate GSET sections with AIN_STRING initvals -> first GSET strings freed (zero leak under ASan/LSan!)
    {
        struct buf b = {0};
        buf_tag(&b, "VERS"); buf_i32(&b, 6);
        append_one_string_global(&b);
        buf_tag(&b, "GSET"); buf_i32(&b, 1);
        buf_i32(&b, 0); buf_i32(&b, AIN_STRING); buf_cstr(&b, "leaked_if_not_freed");
        buf_tag(&b, "GSET"); buf_i32(&b, 1);
        buf_i32(&b, 0); buf_i32(&b, AIN_STRING); buf_cstr(&b, "final_value");
        write_encrypted_ain(path, &b);
        free(b.data);

        struct ain *a = ain_open_conv(path, dup_conv, &err);
        assert(a != NULL && err == AIN_SUCCESS);
        assert(a->globals[0].has_initval && strcmp(a->globals[0].initval.s, "final_value") == 0);
        ain_free(a);
    }

    // 2. Parse error AFTER GSET with AIN_STRING initvals -> err: frees undistributed strings (zero leak!)
    {
        struct buf b = {0};
        buf_tag(&b, "VERS"); buf_i32(&b, 6);
        append_one_string_global(&b);
        buf_tag(&b, "GSET"); buf_i32(&b, 2);
        buf_i32(&b, 0); buf_i32(&b, AIN_STRING); buf_cstr(&b, "undistributed_one");
        buf_i32(&b, 0); buf_i32(&b, AIN_STRING); buf_cstr(&b, "undistributed_two");
        buf_tag(&b, "CODE"); buf_i32(&b, 999999); // truncated -> triggers r.error & goto err!
        buf_i32(&b, 0);
        write_encrypted_ain(path, &b);
        free(b.data);

        struct ain *a = ain_open_conv(path, dup_conv, &err);
        assert(a == NULL && err == AIN_INVALID);
    }

    // 3. Duplicate global_index for AIN_STRING within same GSET -> earlier string_value NULLed (zero UAF!)
    {
        struct buf b = {0};
        buf_tag(&b, "VERS"); buf_i32(&b, 6);
        append_one_string_global(&b);
        buf_tag(&b, "GSET"); buf_i32(&b, 3);
        buf_i32(&b, 0); buf_i32(&b, AIN_STRING); buf_cstr(&b, "first_value");
        buf_i32(&b, 0); buf_i32(&b, AIN_STRING); buf_cstr(&b, "second_value");
        buf_i32(&b, 0); buf_i32(&b, AIN_STRING); buf_cstr(&b, "third_value");
        write_encrypted_ain(path, &b);
        free(b.data);

        struct ain *a = ain_open_conv(path, dup_conv, &err);
        assert(a != NULL && err == AIN_SUCCESS);
        assert(a->nr_initvals == 3);
        assert(a->global_initvals[0].string_value == NULL);
        assert(a->global_initvals[1].string_value == NULL);
        assert(a->global_initvals[2].string_value == a->globals[0].initval.s);
        assert(strcmp(a->globals[0].initval.s, "third_value") == 0);
        // Simulate vm.c iterating all global_initvals and reading non-NULL string_value
        for (int i = 0; i < a->nr_initvals; i++) {
            if (a->global_initvals[i].data_type == AIN_STRING && a->global_initvals[i].string_value) {
                assert(strlen(a->global_initvals[i].string_value) == strlen("third_value"));
            }
        }
        ain_free(a);
    }

    unlink(path);
    rmdir(tmpdir);
    puts("OK");
    return 0;
}
"""
        out = compile_and_run_c(
            harness,
            sources=[LIBSYS4_SRC / "ain.c", LIBSYS4_SRC / "instructions.c", *LIBSYS4_CORE],
            include_dirs=[LIBSYS4_INC, LIBSYS4_SRC],
            ldflags=["-lz", "-lm"],
        )
        self.assertEqual(out, "OK")

    def test_13_vita_atomic_replace_and_shader_cache_disable_env(self):
        """Items 6 & 7: Vita mixer_rename_replace / qs_rename_replace safe ordering & ALICEHUB_SHADER_CACHE."""
        # 13A. Vita rename ordering in audio_mixer.c & quicksave.c
        mixer_src = (XS4_ROOT / "src" / "audio_mixer.c").read_text(encoding="utf-8").replace("\r\n", "\n")
        qs_src = (XS4_ROOT / "src" / "quicksave.c").read_text(encoding="utf-8").replace("\r\n", "\n")
        m_mix = re.search(r"static bool mixer_rename_replace\(const char \*tmp_path, const char \*dst_path\)\n\{.*?\n\}", mixer_src, re.DOTALL)
        m_qs = re.search(r"static bool qs_rename_replace\(const char \*src, const char \*dst\)\n\{.*?\n\}", qs_src, re.DOTALL)
        self.assertIsNotNone(m_mix)
        self.assertIsNotNone(m_qs)

        vita_rename_harness = f"""
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int g_mutations = 0;
static void file_note_fs_mutation(void) {{ g_mutations++; }}
static int g_fail_promote = 0;
static int g_direct_overwrite_violations = 0;

int __real_rename(const char *o, const char *n);
int __wrap_rename(const char *o, const char *n) {{
    /* On Vita, newlib _rename_r() unlinks dst before renaming src -> dst!
     * A safe Vita replace MUST NEVER call rename(src, dst) while dst exists. */
    if (access(n, F_OK) == 0) {{
        g_direct_overwrite_violations++;
        errno = EEXIST;
        return -1;
    }}
    if (g_fail_promote && strstr(o, ".tmp") != NULL) {{
        errno = EIO;
        return -1;
    }}
    return __real_rename(o, n);
}}

{m_mix.group(0)}

{m_qs.group(0)}

static void write_str(const char *p, const char *s) {{
    FILE *fp = fopen(p, "wb");
    assert(fp && fwrite(s, 1, strlen(s), fp) == strlen(s) && fclose(fp) == 0);
}}
static void assert_content(const char *p, const char *expected) {{
    char buf[64] = {{0}};
    FILE *fp = fopen(p, "rb");
    assert(fp != NULL);
    size_t n = fread(buf, 1, sizeof(buf) - 1, fp);
    fclose(fp);
    assert(n == strlen(expected) && strcmp(buf, expected) == 0);
}}

int main(void) {{
    char tmpdir[] = "/tmp/vita_ren_reg_XXXXXX";
    assert(mkdtemp(tmpdir) != NULL);
    char m_dst[256], m_tmp[272], m_bak[280];
    char q_dst[256], q_tmp[272], q_bak[280];
    snprintf(m_dst, sizeof(m_dst), "%s/mixer.cfg", tmpdir);
    snprintf(m_tmp, sizeof(m_tmp), "%s/mixer.cfg.tmp", tmpdir);
    snprintf(m_bak, sizeof(m_bak), "%s/mixer.cfg.switch-old", tmpdir);
    snprintf(q_dst, sizeof(q_dst), "%s/qs.dat", tmpdir);
    snprintf(q_tmp, sizeof(q_tmp), "%s/qs.dat.tmp", tmpdir);
    snprintf(q_bak, sizeof(q_bak), "%s/qs.dat.switch-old", tmpdir);

    // 1. Fresh create (dst missing) -> direct rename succeeds
    write_str(m_tmp, "MIX_V1");
    assert(mixer_rename_replace(m_tmp, m_dst));
    assert_content(m_dst, "MIX_V1");

    // 2. Replace existing dst -> moves dst to .switch-old FIRST (zero direct-overwrite calls!)
    write_str(m_tmp, "MIX_V2");
    assert(mixer_rename_replace(m_tmp, m_dst));
    assert_content(m_dst, "MIX_V2");
    assert(access(m_bak, F_OK) != 0);

    // 3. Rollback on promote failure preserves previous dst!
    write_str(m_tmp, "MIX_V3");
    g_fail_promote = 1;
    assert(!mixer_rename_replace(m_tmp, m_dst));
    g_fail_promote = 0;
    assert_content(m_dst, "MIX_V2");
    assert(access(m_bak, F_OK) != 0);
    unlink(m_tmp);

    // 4. Same 3 tests for qs_rename_replace
    write_str(q_tmp, "QS_V1");
    assert(qs_rename_replace(q_tmp, q_dst));
    assert_content(q_dst, "QS_V1");

    write_str(q_tmp, "QS_V2");
    assert(qs_rename_replace(q_tmp, q_dst));
    assert_content(q_dst, "QS_V2");
    assert(access(q_bak, F_OK) != 0);

    write_str(q_tmp, "QS_V3");
    g_fail_promote = 1;
    assert(!qs_rename_replace(q_tmp, q_dst));
    g_fail_promote = 0;
    assert_content(q_dst, "QS_V2");
    assert(access(q_bak, F_OK) != 0);
    unlink(q_tmp);

    assert(g_direct_overwrite_violations == 0);

    unlink(m_dst);
    unlink(q_dst);
    rmdir(tmpdir);
    puts("OK");
    return 0;
}}
"""
        out_ren = compile_and_run_c(
            vita_rename_harness,
            sources=[],
            include_dirs=[],
            cflags=["-DALICEHUB_VITA"],
            ldflags=["-Wl,--wrap=rename"],
        )
        self.assertEqual(out_ren, "OK")

        # 13B. vita_glsl.c ALICEHUB_SHADER_CACHE disable flag
        vita_src = (XS4_ROOT / "src" / "vita_glsl.c").read_text(encoding="utf-8")
        m_dis = re.search(r"static bool vita_shader_cache_disabled_by_env\(void\)\n\{.*?\n\}", vita_src, re.DOTALL)
        m_cfg = re.search(r"void vita_configure_vgl_before_context\(void\)\n\{.*?\n\}", vita_src, re.DOTALL)
        self.assertIsNotNone(m_dis)
        self.assertIsNotNone(m_cfg)

        vita_cache_harness = f"""
#include <assert.h>
#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GL_TRUE 1
#define VGL_MODE_POSTPONED 1

static int g_mkdir_cache = 0;
static int g_mkdir_other = 0;
static int g_set_cache_path = 0;
static int g_use_cached_mem = 0;
static int g_set_semantic = 0;

static void sceIoMkdir(const char *path, int mode) {{
    (void)mode;
    if (!strcmp(path, "ux0:data/shader_cache")) g_mkdir_cache++;
    else g_mkdir_other++;
}}
static void vglUseCachedMem(int enable) {{ (void)enable; g_use_cached_mem++; }}
static void vglSetSemanticBindingMode(int mode) {{ (void)mode; g_set_semantic++; }}
static void vglSetShaderCachePath(const char *path) {{
    assert(!strcmp(path, "ux0:data/shader_cache"));
    g_set_cache_path++;
}}

{m_dis.group(0)}

{m_cfg.group(0)}

static void reset_counters(void) {{
    g_mkdir_cache = g_mkdir_other = g_set_cache_path = g_use_cached_mem = g_set_semantic = 0;
}}

int main(void) {{
    const char *enabled_vals[] = {{ NULL, "", "1", "on", "true", "yes" }};
    for (size_t i = 0; i < sizeof(enabled_vals) / sizeof(*enabled_vals); i++) {{
        if (enabled_vals[i]) setenv("ALICEHUB_SHADER_CACHE", enabled_vals[i], 1);
        else unsetenv("ALICEHUB_SHADER_CACHE");
        reset_counters();
        vita_configure_vgl_before_context();
        assert(g_mkdir_other == 2 && g_use_cached_mem == 1 && g_set_semantic == 1);
        assert(g_mkdir_cache == 1 && g_set_cache_path == 1);
    }}

    const char *disabled_vals[] = {{ "0", "off", "OFF", "Off", "false", "FALSE", "False" }};
    for (size_t i = 0; i < sizeof(disabled_vals) / sizeof(*disabled_vals); i++) {{
        setenv("ALICEHUB_SHADER_CACHE", disabled_vals[i], 1);
        reset_counters();
        vita_configure_vgl_before_context();
        assert(g_mkdir_other == 2 && g_use_cached_mem == 1 && g_set_semantic == 1);
        assert(g_mkdir_cache == 0 && g_set_cache_path == 0);
    }}

    puts("OK");
    return 0;
}}
"""
        out_cache = compile_and_run_c(vita_cache_harness, sources=[], include_dirs=[])
        self.assertEqual(out_cache, "OK")

    def test_14_vita_startup_async_shutdown_ohos_quit_and_swipe_native(self):
        """Items 3, 4, 5, 8: Vita handlers, parts-cg async self-join, OHOS force-quit guard, v7 swipe_type."""
        # 14A. Item 3 & 4 source invariants in system4.c and video.c
        sys4_src = (XS4_ROOT / "src" / "system4.c").read_text(encoding="utf-8")
        self.assertIn(
            "#if defined(__SWITCH__) || defined(ALICEHUB_VITA)\n"
            "\tsys_error_handler = error_handler;\n"
            "\tsys_exit_handler = NULL;\n"
            "#endif",
            sys4_src,
        )
        self.assertIn(
            "#if defined(__SWITCH__) || defined(ALICEHUB_VITA)\n"
            "void parts_cg_async_shutdown(void);\n"
            "#endif",
            sys4_src,
        )
        sw_start = sys4_src.index("int alicehub_switch_engine_main")
        sw_main = sys4_src[sw_start:sys4_src.index("#elif defined(ALICEHUB_IOS)", sw_start)]
        self.assertEqual(sw_main.count("parts_cg_async_shutdown();"), 2)
        first_cg = sw_main.index("parts_cg_async_shutdown();")
        first_mix = sw_main.index("mixer_flush_state(true);")
        second_cg = sw_main.index("parts_cg_async_shutdown();", first_mix)
        second_mix = sw_main.index("mixer_flush_state(true);", first_mix + 1)
        self.assertLess(first_cg, first_mix)
        self.assertLess(second_cg, second_mix)

        video_src = (XS4_ROOT / "src" / "video.c").read_text(encoding="utf-8").replace("\r\n", "\n")
        self.assertRegex(video_src, r"#if defined\(__SWITCH__\) \|\| defined\(__vita__\).*\nvoid parts_cg_async_shutdown\(void\);")
        gfx_fini_src = video_src[video_src.index("void gfx_fini(void)"):video_src.index("Texture *gfx_main_surface")]
        self.assertRegex(gfx_fini_src, r"#if defined\(__SWITCH__\) \|\| defined\(__vita__\)\s*\n\tparts_cg_async_shutdown\(\);")
        self.assertLess(
            gfx_fini_src.index("atomic_store_explicit(&gfx_sdl_video_active, false"),
            gfx_fini_src.index("SDL_Quit();"),
        )
        gfx_init_src = video_src[video_src.index("int gfx_init(void)"):video_src.index("void gfx_android_fini")]
        self.assertLess(
            gfx_init_src.index("if (SDL_Init(flags) < 0)"),
            gfx_init_src.index("atomic_store_explicit(&gfx_sdl_video_active, true"),
        )

        # 14B. Item 4 runtime test: parts_cg_async_shutdown() skips self-join when called from a worker thread
        parts_src = (XS4_ROOT / "src" / "parts" / "parts.c").read_text(encoding="utf-8")
        m_shut = re.search(r"void parts_cg_async_shutdown\(void\)\n\{.*?\n\}", parts_src, re.DOTALL)
        self.assertIsNotNone(m_shut)

        async_harness = f"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "queue.h"

typedef unsigned long SDL_threadID;
typedef struct {{ SDL_threadID id; }} SDL_Thread;
typedef int SDL_mutex;
typedef int SDL_cond;

static SDL_threadID g_self_id = 100;
static int g_wait_calls = 0;
static SDL_threadID g_waited_ids[4];
static int g_freed_jobs = 0;

static SDL_threadID SDL_ThreadID(void) {{ return g_self_id; }}
static SDL_threadID SDL_GetThreadID(SDL_Thread *t) {{ return t ? t->id : 0; }}
static void SDL_WaitThread(SDL_Thread *t, int *st) {{
    (void)st;
    assert(t && t->id != g_self_id && "must never self-join worker thread!");
    g_waited_ids[g_wait_calls++] = t->id;
}}
static void SDL_LockMutex(SDL_mutex *m) {{ (void)m; }}
static void SDL_UnlockMutex(SDL_mutex *m) {{ (void)m; }}
static void SDL_CondBroadcast(SDL_cond *c) {{ (void)c; }}
static void SDL_DestroyCond(SDL_cond *c) {{ (void)c; }}
static void SDL_DestroyMutex(SDL_mutex *m) {{ (void)m; }}

struct parts_cg_async_job {{
    TAILQ_ENTRY(parts_cg_async_job) queue_entry;
}};
static void parts_cg_async_free_job(struct parts_cg_async_job *j) {{ g_freed_jobs++; free(j); }}

static struct {{
    bool initialized;
    bool shutdown;
    SDL_mutex *mutex;
    SDL_cond *work_cond;
    SDL_cond *done_cond;
    SDL_Thread *workers[4];
    int nr_workers;
    TAILQ_HEAD(, parts_cg_async_job) pending_q;
    TAILQ_HEAD(, parts_cg_async_job) ready_q;
    void *active_buckets[4];
    int nr_queued, nr_decoding, nr_ready;
    size_t ready_bytes;
}} cg_async;

{m_shut.group(0)}

int main(void) {{
    static SDL_mutex m; static SDL_cond wc, dc;
    static SDL_Thread w0 = {{ 201 }}, w1 = {{ 202 }};

    // Case 1: Main thread (id 100) joins both workers (201, 202)
    TAILQ_INIT(&cg_async.pending_q);
    TAILQ_INIT(&cg_async.ready_q);
    cg_async.initialized = true;
    cg_async.mutex = &m; cg_async.work_cond = &wc; cg_async.done_cond = &dc;
    cg_async.workers[0] = &w0; cg_async.workers[1] = &w1; cg_async.nr_workers = 2;
    g_self_id = 100;
    g_wait_calls = 0;
    parts_cg_async_shutdown();
    assert(!cg_async.initialized && cg_async.nr_workers == 0);
    assert(g_wait_calls == 2 && g_waited_ids[0] == 201 && g_waited_ids[1] == 202);

    // Case 2: Worker 201 calls parts_cg_async_shutdown() (e.g., fatal exit atexit) -> skips self-join!
    TAILQ_INIT(&cg_async.pending_q);
    TAILQ_INIT(&cg_async.ready_q);
    struct parts_cg_async_job *j = calloc(1, sizeof(*j));
    TAILQ_INSERT_TAIL(&cg_async.pending_q, j, queue_entry);
    cg_async.initialized = true;
    cg_async.mutex = &m; cg_async.work_cond = &wc; cg_async.done_cond = &dc;
    cg_async.workers[0] = &w0; cg_async.workers[1] = &w1; cg_async.nr_workers = 2;
    g_self_id = 201;
    g_wait_calls = 0;
    parts_cg_async_shutdown();
    assert(!cg_async.initialized && cg_async.nr_workers == 0);
    assert(g_wait_calls == 1 && g_waited_ids[0] == 202);
    assert(g_freed_jobs == 1);

    puts("OK");
    return 0;
}}
"""
        out_async = compile_and_run_c(async_harness, sources=[], include_dirs=[XS4_ROOT / "include"])
        self.assertEqual(out_async, "OK")

        # 14C. Item 5 runtime test: input_request_force_quit() guards SDL_PushEvent via gfx_is_sdl_video_active()
        input_src = (XS4_ROOT / "src" / "input.c").read_text(encoding="utf-8").replace("\r\n", "\n")
        m_fq = re.search(r"void input_request_force_quit\(void\)\n\{.*?\n\}", input_src, re.DOTALL)
        self.assertIsNotNone(m_fq)

        fq_harness = f"""
#include <assert.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum {{ SDL_QUIT = 0x100 }};
typedef struct {{ uint32_t type; }} SDL_Event;
static atomic_bool force_quit_requested = false;
static atomic_bool touch_ctrl_skip = false;
static atomic_bool g_video_active = false;
static int g_pushed = 0;

bool gfx_is_sdl_video_active(void) {{ return atomic_load(&g_video_active); }}
static int SDL_PushEvent(SDL_Event *ev) {{ if (ev && ev->type == SDL_QUIT) g_pushed++; return 1; }}

{m_fq.group(0)}

int main(void) {{
    // Before gfx_init() / after gfx_fini() starts: flag IS set, touch skip cleared, NO SDL_PushEvent!
    atomic_store(&g_video_active, false);
    atomic_store(&force_quit_requested, false);
    atomic_store(&touch_ctrl_skip, true);
    input_request_force_quit();
    assert(atomic_load(&force_quit_requested) == true);
    assert(atomic_load(&touch_ctrl_skip) == false);
    assert(g_pushed == 0);

    // While SDL video is active: flag IS set AND SDL_QUIT IS pushed!
    atomic_store(&g_video_active, true);
    atomic_store(&force_quit_requested, false);
    atomic_store(&touch_ctrl_skip, true);
    input_request_force_quit();
    assert(atomic_load(&force_quit_requested) == true);
    assert(atomic_load(&touch_ctrl_skip) == false);
    assert(g_pushed == 1);

    // After gfx_fini() clears flag: no further SDL_PushEvent!
    atomic_store(&g_video_active, false);
    input_request_force_quit();
    assert(g_pushed == 1);

    puts("OK");
    return 0;
}}
"""
        out_fq = compile_and_run_c(fq_harness, sources=[], include_dirs=[])
        self.assertEqual(out_fq, "OK")

        # 14D. Item 8 runtime test: npe_part_is_native_supported() rejects non-zero swipe_type
        sn_src = (XS4_ROOT / "src" / "parts" / "save_native.inc").read_text(encoding="utf-8")
        m_sup = re.search(r"static bool npe_part_is_native_supported\(const struct parts \*p, int max_cproc_op\)\n\{.*?\n\}", sn_src, re.DOTALL)
        self.assertIsNotNone(m_sup)

        swipe_harness = f"""
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "system4/string.h"
#include "parts/parts_internal.h"

static bool npe_state_is_native_supported(const struct parts_state *s, int m) {{ (void)s;(void)m; return true; }}

{m_sup.group(0)}

int main(void) {{
    struct parts p = {{0}};
    p.enable_input = true;
    p.swipe_type = 0;
    assert(npe_part_is_native_supported(&p, 22) == true);

    for (int st = 1; st <= 4; st++) {{
        p.swipe_type = st;
        assert(npe_part_is_native_supported(&p, 22) == false);
    }}
    p.swipe_type = -1;
    assert(npe_part_is_native_supported(&p, 22) == false);

    puts("OK");
    return 0;
}}
"""
        out_swipe = compile_and_run_c(
            swipe_harness,
            sources=[],
            include_dirs=[XS4_ROOT / "include", XS4_ROOT / "src", LIBSYS4_INC],
            cflags=[*pkg_flags("sdl2", "cglm", mode="--cflags")],
        )
        self.assertEqual(out_swipe, "OK")


if __name__ == "__main__":
    unittest.main()
