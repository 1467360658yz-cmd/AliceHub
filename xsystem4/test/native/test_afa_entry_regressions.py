"""Verify that numbered AFA entries keep their payload across lookup and reload."""

from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

from test_savefile_stream_and_ios_mmap_regressions import LIBSYS4_SRC, LIBSYS4_UNITS
from test_uncensored_overlay_regression import make_afa


HARNESS = r"""
#include <assert.h>
#include <string.h>
#include "system4/afa.h"

static void check(struct archive_data *d, const char *name, int no, const char *payload)
{
    assert(d && d->no == no && !strcmp(d->name, name));
    assert(d->size == strlen(payload));
    assert(d->data && !memcmp(d->data, payload, d->size));
}

static void save_second(struct archive_data *d, void *user)
{
    if (strcmp(d->name, "Second.qnt"))
        return;
    assert(!d->data && archive_load_file(d));
    check(d, "Second.qnt", 6, "two");
    *(struct archive_data **)user = archive_copy_descriptor(d);
}

int main(int argc, char **argv)
{
    assert(argc == 4);
    int error = ARCHIVE_SUCCESS;
    int flags = !strcmp(argv[2], "mmap") ? ARCHIVE_MMAP : 0;
    struct afa_archive *afa = afa_open(argv[1], flags, &error);
    assert(afa && afa->has_number);
    struct archive *ar = &afa->ar;
    assert(ar->mmapped == (flags == ARCHIVE_MMAP));
    struct archive_data *d = NULL;
    if (!strcmp(argv[3], "name")) {
        d = archive_get_by_name(ar, "Second.qnt");
        check(d, "Second.qnt", 6, "two");
        archive_release_file(d);
        assert(!d->data && archive_load_file(d));
        check(d, "Second.qnt", 6, "two");
    } else if (!strcmp(argv[3], "basename")) {
        d = archive_get_by_basename(ar, "second.PNG");
        check(d, "Second.qnt", 6, "two");
    } else if (!strcmp(argv[3], "long")) {
        char name[600 + sizeof(".qnt")];
        memset(name, 'x', 600);
        strcpy(name + 600, ".qnt");
        d = archive_get_by_basename(ar, name);
        check(d, name, 2, "third");
        archive_free_data(d);
        d = archive_get_by_basename(ar, "FIRST.png");
        check(d, "First.qnt", 0, "first");
    } else if (!strcmp(argv[3], "iterate")) {
        archive_for_each(ar, save_second, &d);
        assert(d && !d->data && archive_load_file(d));
        check(d, "Second.qnt", 6, "two");
    } else if (!strcmp(argv[3], "sparse")) {
        d = archive_get_by_name(ar, "Third.qnt");
        check(d, "Third.qnt", 41, "third");
        // Resolving a known entry should not build the archive-wide ID index.
        assert(!afa->number_index);
        archive_free_data(d);
        assert(!archive_get(ar, 0));
        d = archive_get(ar, 6);
        check(d, "First.qnt", 6, "first");
        archive_free_data(d);
        d = archive_get(ar, 41);
        check(d, "Third.qnt", 41, "third");
    } else if (!strcmp(argv[3], "sequential")) {
        assert(!archive_exists(ar, -1));
        assert(!archive_exists(ar, 3));
        d = archive_get(ar, 1);
        check(d, "Second.qnt", 1, "two");
        assert(!afa->number_index);
    } else if (!strcmp(argv[3], "mixed")) {
        d = archive_get(ar, -1);
        check(d, "Second.qnt", -1, "two");
        archive_free_data(d);
        d = archive_get(ar, 1);
        check(d, "Third.qnt", 1, "third");
    } else {
        assert(0);
    }
    archive_free_data(d);
    archive_free(ar);
    return 0;
}
"""


class AfaEntryTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        cls.root = Path(tmp.name)
        (cls.root / "check.c").write_text(HARNESS)
        subprocess.run([
            "cc", "-std=gnu11", "-Werror=implicit-function-declaration",
            "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
            f"-I{LIBSYS4_SRC.parent / 'include'}", f"-I{LIBSYS4_SRC}",
            "check.c", *LIBSYS4_UNITS,
            *(["-framework", "CoreFoundation"] if sys.platform == "darwin" else []),
            "-o", "check", "-pthread", "-lm", "-lz",
        ], cwd=cls.root, check=True)

    def check_archive(self, ids, modes, version=1, third_name=b"Third.qnt"):
        entries = [
            (b"First.qnt", ids[0], 0, 0, b"first"),
            (b"Second.qnt", ids[1], 0, 0, b"two"),
            (third_name, ids[2], 0, 0, b"third"),
        ]
        archive = bytearray(make_afa(entries, version=1))
        archive[16:20] = version.to_bytes(4, "little")  # v2 can also carry explicit IDs
        (self.root / "game.afa").write_bytes(archive)
        for flags in ("file", "mmap"):
            for mode in modes:
                with self.subTest(version=version, ids=ids, flags=flags, mode=mode):
                    subprocess.run(["./check", "game.afa", flags, mode], cwd=self.root, check=True)

    def test_partially_duplicated_ids(self):
        for version in (1, 2):
            self.check_archive((7, 7, 42), ("name", "basename", "iterate", "sparse"), version)

    def test_basename_index_handles_long_and_short_keys(self):
        self.check_archive((1, 2, 3), ("long",), third_name=b"x" * 600 + b".qnt")

    def test_sequential_ids_avoid_numeric_index(self):
        for ids in ((1, 2, 3), (17, 17, 17)):
            self.check_archive(ids, ("sequential",))

    def test_mixed_zero_and_out_of_order_ids(self):
        self.check_archive((1, 0, 2), ("mixed",))
