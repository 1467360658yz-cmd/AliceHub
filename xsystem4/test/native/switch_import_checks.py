"""Exercise the hub's local import without libnx or commercial game data."""
import os
from pathlib import Path
import shutil
import stat
import subprocess
import tempfile
import unittest
import zipfile


def iso9660(files, *, raw=False, joliet=False):
    def both(number, size):
        return number.to_bytes(size, "little") + number.to_bytes(size, "big")

    def record(name, block, length, flags=0):
        result = bytearray(33 + len(name) + (1 - len(name) % 2))
        result[0] = len(result)
        result[2:10] = both(block, 4)
        result[10:18] = both(length, 4)
        result[25] = flags
        result[28:32] = both(1, 2)
        result[32] = len(name)
        result[33:33 + len(name)] = name
        return result

    sectors = [bytearray(2048) for _ in range(24 + len(files))]
    root = record(b"\0", 20, 2048, 2)
    for i, kind in enumerate([1, 2, 255] if joliet else [1, 255], 16):
        descriptor = sectors[i]
        descriptor[:7] = bytes([kind]) + b"CD001\1"
        descriptor[128:132] = both(2048, 2)
        descriptor[156:190] = root
        if kind == 2:
            descriptor[88:91] = b"%/E"
    directory = root + record(b"\1", 20, 2048, 2)
    for block, (name, contents) in enumerate(files.items(), 24):
        identifier = (name + ";1").encode("utf-16-be" if joliet else "ascii")
        directory += record(identifier, block, len(contents))
        sectors[block][:len(contents)] = contents
    sectors[20][:len(directory)] = directory
    if raw:
        return b"".join(bytes(16) + sector + bytes(2352 - 16 - 2048) for sector in sectors)
    return b"".join(sectors)


class SwitchImportTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.tmp.cleanup)
        cls.runner = Path(cls.tmp.name) / "import"
        hub = Path(__file__).resolve().parents[3] / "cmake/switch/hub"
        zlib = ["-lz"]
        devkitpro = os.environ.get("DEVKITPRO")
        if devkitpro and not Path("/usr/include/zlib.h").exists():
            headers = Path(devkitpro) / "portlibs/switch/include"
            zlib = ["-idirafter", str(headers), "-l:libz.so.1"]
        subprocess.run(
            ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-I", str(hub),
             *(str(hub / source) for source in
               ("model.c", "fs_util.c", "install_transaction.c", "local_import.c", "import_zip.c", "import_iso.c", "import_fdi.c")),
             "-x", "c", "-", *zlib, "-Wl,--wrap=rename", "-o", str(cls.runner)],
            input=r"""
#include "install_transaction.h"
#include "local_import.h"
#include "fs_util.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

int __real_rename(const char *, const char *);

int __wrap_rename(const char *source, const char *dest)
{
    struct stat st;
    if (getenv("NO_DIR_RENAME") && !lstat(source, &st) && S_ISDIR(st.st_mode)) {
        errno = ENOSYS;
        return -1;
    }
    return __real_rename(source, dest);
}

static bool update(void *data, const char *detail, uint64_t current, uint64_t total)
{
    (void)total;
    return !data || !current || strcmp(detail, "Demo.ain");
}

int main(int argc, char **argv)
{
    if (argc == 3 && !strcmp(argv[2], "--recover"))
        return hub_install_recover(argv[1]) ? 0 : 1;
    if (argc == 4 && !strcmp(argv[3], "--publish"))
        return hub_rename_dir(argv[1], argv[2]) ? 1 : 0;
    ImportCallbacks cb = {.data = argc > 3 ? argv[3] : NULL, .update = update};
    HubGame game;
    char error[160];
    if (hub_local_import(argv[1], argv[2], &cb, &game, error)) {
        puts(game.instance_id);
        return 0;
    }
    puts(error);
    return 1;
}
""", text=True, check=True,
        )

    def setUp(self):
        tmp = tempfile.TemporaryDirectory(dir=self.tmp.name)
        self.addCleanup(tmp.cleanup)
        self.sd = Path(tmp.name)
        self.library = self.sd / "library"
        self.library.mkdir()

    def run_import(self, source, *, result=0, cancel=False, no_dir_rename=False):
        args = [self.runner, self.library, source]
        if cancel:
            args.append("cancel")
        env = dict(os.environ, NO_DIR_RENAME="1") if no_dir_rename else None
        run = subprocess.run(args, text=True, capture_output=True, env=env)
        self.assertEqual(run.returncode, result, run.stdout + run.stderr)
        self.assertFalse((self.library / ".local-import-v1").exists())
        return run.stdout.strip()

    def test_folder_detection_pruning_cancel_and_duplicate(self):
        source = self.sd / "Demo"
        source.mkdir()
        (source / "System40.ini").write_text('CodeName = "Demo.ain"\n')
        (source / "Demo.ain").write_bytes(b"stub")
        (source / "uninstaller.exe").touch()
        (source / "test.DLL").touch()
        (source / ".xsys35rc").write_text("keep")
        (source / "SaveData").mkdir()
        (source / "SaveData/OldSave").touch()
        (source / "link").symlink_to(source / "Demo.ain")
        self.run_import(source, result=1, cancel=True)
        self.assertFalse((self.library / "xsystem4/games/Demo").exists())
        self.assertEqual(self.run_import(source), "local:xsystem4:Demo")
        installed = self.library / "xsystem4/games/Demo"
        self.assertEqual({p.name for p in installed.iterdir()}, {"System40.ini", "Demo.ain", ".xsys35rc"})
        (source / "Demo.ain").write_bytes(b"replacement")
        self.assertIn("already installed", self.run_import(source, result=1))
        self.assertEqual((installed / "Demo.ain").read_bytes(), b"stub")
        self.assertTrue((source / "SaveData/OldSave").exists())

    def test_configured_chs_and_legacy_data(self):
        source = self.sd / "CHS"
        source.mkdir()
        (source / "System40.ini").write_text('CodeName = "data\\中文.chs"\n')
        (source / "中文.chs").write_bytes(b"stub")
        self.assertEqual(self.run_import(source), "local:xsystem4:CHS")
        legacy = self.sd / "Legacy"
        legacy.mkdir()
        (legacy / "ADISK.DAT").write_bytes(b"\1\0\2\0" + bytes(300))
        self.run_import(legacy, result=1)
        (legacy / "ACG0.DAT").write_bytes(b"data")
        self.assertEqual(self.run_import(legacy), "local:system3:Legacy")

    def test_custom_system4_launcher_with_nested_code(self):
        source = self.sd / "Wrapper"
        data = source / "Translated" / "Data"
        data.mkdir(parents=True)
        (data.parent / "ChineseLauncher.ini").write_text('CodeName = ".\\dAtA\\PATCH.CHS"\n')
        (data / "Patch.chs").write_bytes(b"code")
        self.assertEqual(self.run_import(source), "local:xsystem4:Translated")
        installed = self.library / "xsystem4/games/Translated"
        self.assertEqual((installed / "Data/Patch.chs").read_bytes(), b"code")

    def test_zip_wrapped_game_descriptors_and_zip64(self):
        class StreamingZip:
            def __init__(self, file):
                self.file = file

            def write(self, data):
                return self.file.write(data)

            def flush(self):
                return self.file.flush()

        source = self.sd / "wrapper.zip"
        payload = bytes(range(256)) * 530
        with source.open("wb") as file, zipfile.ZipFile(StreamingZip(file), "w", zipfile.ZIP_DEFLATED) as archive:
            archive.writestr("日本語/System40.ini", "INI")
            with archive.open("日本語/Game.ain", "w", force_zip64=True) as entry:
                entry.write(payload)
            archive.writestr("日本語/DirectX/test", "pruned")
        self.assertEqual(self.run_import(source), "local:xsystem4:日本語")
        installed = self.library / "xsystem4/games/日本語"
        self.assertEqual((installed / "Game.ain").read_bytes(), payload)
        self.assertFalse((installed / "DirectX").exists())

    def test_malformed_zip_is_not_published(self):
        source = self.sd / "bad.zip"
        for bad in ["/absolute", "Game/../escape", r"Game\..\escape", "sdmc:/new", "Game/link"]:
            with zipfile.ZipFile(source, "w") as archive:
                archive.writestr("Game/System40.ini", "INI")
                archive.writestr("Game/Test.ain", "code")
                if bad.endswith("link"):
                    entry = zipfile.ZipInfo(bad)
                    entry.create_system = 3
                    entry.external_attr = (stat.S_IFLNK | 0o777) << 16
                    archive.writestr(entry, "/")
                else:
                    archive.writestr(bad, "invalid")
            self.run_import(source, result=1)
        with zipfile.ZipFile(source, "w") as archive:
            archive.writestr("System40.ini", "CONFIG")
            archive.writestr("Test.ain", "CODE")
        source.write_bytes(source.read_bytes().replace(b"CODE", b"DOCE", 1))
        self.run_import(source, result=1)
        self.assertFalse((self.library / "xsystem4/games/Game").exists())
        self.assertFalse((self.library / "xsystem4/games/bad").exists())

    def test_iso_and_numbered_images_merge_only_companion_assets(self):
        source = self.sd / "Standalone.iso"
        files = {"System40.ini": 'CodeName="遊戯.chs"'.encode(), "遊戯.chs": b"code"}
        source.write_bytes(iso9660(files, joliet=True))
        self.assertEqual(self.run_import(source), "local:xsystem4:Standalone")
        images = self.sd / "images"
        images.mkdir()
        first = iso9660({"System40.ini": b"INI", "Rance.ain": b"code", "RanceCG.afa": b"primary"})
        second = iso9660({"rancecg.AFA": b"duplicate", "RanceSound.afa": b"companion", "Other.afa": b"skip"}, raw=True)
        (images / "Rance CD 1.iso").write_bytes(first)
        (images / "Rance CD 2.mdf").write_bytes(second)
        self.assertEqual(self.run_import(images), "local:xsystem4:Rance")
        installed = self.library / "xsystem4/games/Rance"
        self.assertEqual((installed / "RanceCG.afa").read_bytes(), b"primary")
        self.assertEqual((installed / "RanceSound.afa").read_bytes(), b"companion")
        self.assertFalse((installed / "Other.afa").exists())
        shutil.rmtree(installed)
        (images / "Unrelated Disc 1.iso").write_bytes(b"invalid image")
        self.assertEqual(self.run_import(images / "Rance CD 1.iso"), "local:xsystem4:Rance")
        self.assertEqual((installed / "RanceCG.afa").read_bytes(), b"primary")
        self.assertEqual((installed / "RanceSound.afa").read_bytes(), b"companion")
        malformed = self.sd / "short.iso"
        malformed.write_bytes(first[:-2048])
        self.run_import(malformed, result=1)

    def test_system35_disc_folders_in_zip(self):
        source = self.sd / "Game Set.zip"
        with zipfile.ZipFile(source, "w") as archive:
            archive.writestr("Disc1/GAMEDATA/RanceSA.ALD", "scenario")
            archive.writestr("Disc2/GAMEDATA/RanceSB.ALD", "companion")
            archive.writestr("Disc3/GAMEDATA/OtherSA.ALD", "unrelated")
            archive.writestr("Disc3/GAMEDATA/OtherSB.ALD", "must not merge")
        self.assertEqual(self.run_import(source), "local:xsystem35:Game Set")
        installed = self.library / "xsystem35/games/Game Set"
        self.assertEqual({p.name for p in installed.iterdir()}, {"RanceSA.ALD", "RanceSB.ALD"})

    def test_import_without_directory_rename(self):
        source = self.sd / "No rename.zip"
        with zipfile.ZipFile(source, "w", zipfile.ZIP_DEFLATED) as archive:
            archive.writestr("System40.ini", 'CodeName = "Demo.ain"')
            archive.writestr("Demo.ain", "code")
            archive.writestr("nested/game.dat", "assets")
        saves = self.library / "xsystem4/saves/No rename"
        saves.mkdir(parents=True)
        (saves / "existing.dat").write_bytes(b"save")
        self.assertEqual(self.run_import(source, no_dir_rename=True), "local:xsystem4:No rename")
        target = self.library / "xsystem4/games/No rename"
        self.assertEqual((target / "nested/game.dat").read_bytes(), b"assets")
        self.assertEqual((saves / "existing.dat").read_bytes(), b"save")
        self.assertFalse((self.library / "xsystem4/.install-v1/No rename").exists())
        self.run_import(source, result=1, no_dir_rename=True)
        self.assertEqual((target / "Demo.ain").read_bytes(), b"code")

    def test_publish_failure_preserves_source_and_existing_destination(self):
        source = self.sd / "Stage"
        dest = self.sd / "New"
        source.mkdir()
        (source / "Demo.ain").write_bytes(b"code")
        (source / "invalid").symlink_to(source / "Demo.ain")
        args = [self.runner, source, dest, "--publish"]
        env = dict(os.environ, NO_DIR_RENAME="1")
        self.assertEqual(subprocess.run(args, env=env).returncode, 1)
        self.assertFalse(dest.exists())
        self.assertEqual((source / "Demo.ain").read_bytes(), b"code")
        dest.mkdir()
        (dest / "Demo.ain").write_bytes(b"existing")
        self.assertEqual(subprocess.run(args, env=env).returncode, 1)
        self.assertEqual((dest / "Demo.ain").read_bytes(), b"existing")

    def test_recovery_removes_only_unfinished_install(self):
        games = self.library / "xsystem4/games"
        incomplete = games / "Interrupted"
        incomplete.mkdir(parents=True)
        (incomplete / "part.dat").touch()
        (games / "Existing").mkdir()
        work = self.library / "xsystem4/.install-v1/Interrupted"
        work.mkdir(parents=True)
        (work / "publishing").touch()
        sav = self.library / "xsystem4/saves/Interrupted"
        sav.mkdir(parents=True)
        (sav / "save.dat").touch()
        subprocess.run([self.runner, self.library, "--recover"], check=True)
        self.assertFalse(incomplete.exists())
        self.assertFalse(work.exists())
        self.assertTrue((games / "Existing").is_dir())
        self.assertTrue((sav / "save.dat").is_file())

    def test_multilang_non_utf8_zip_macosx_xsys4rc_and_multidisc_ains(self):
        # 1. Non-UTF-8 Shift-JIS ZIP with 0x5C trail bytes ('ソ' = 83 5C, '表' = 95 5C),
        #    __MACOSX AppleDouble entries, and .xsys4rc preserved.
        import struct, zlib
        def make_raw_zip(entries):
            local_parts = []
            cd_parts = []
            offset = 0
            for raw_name, data, flags in entries:
                crc = zlib.crc32(data) & 0xffffffff
                lh = struct.pack("<IHHHHHIIIHH", 0x04034b50, 20, flags, 0, 0, 0, crc, len(data), len(data), len(raw_name), 0)
                local_parts.append(lh + raw_name + data)
                ch = struct.pack("<IHHHHHHIIIHHHHHII", 0x02014b50, 20, 20, flags, 0, 0, 0, crc, len(data), len(data), len(raw_name), 0, 0, 0, 0, 0, offset)
                cd_parts.append(ch + raw_name)
                offset += len(lh) + len(raw_name) + len(data)
            cd = b"".join(cd_parts)
            eocd = struct.pack("<IHHHHIIH", 0x06054b50, 0, 0, len(entries), len(entries), len(cd), offset, 0)
            return b"".join(local_parts) + cd + eocd

        sjis_zip = self.sd / "sjis_5c.zip"
        # 'ソ' (83 5C) folder, backslash separator (5C), '表.ain' (95 5C + '.ain')
        sjis_zip.write_bytes(make_raw_zip([
            (b"\x83\x5c\\System40.ini", b"codename = \x95\x5c.ain ; unquoted\n", 0),
            (b"\x83\x5c\\\x95\x5c.ain", b"code", 0),
            (b"\x83\x5c\\\x92n.ain", b"kanji_chi", 0),
            (b"\x83\x5c\\Map\xe9A.ain", b"kanji_upper", 0),
            (b"\x83\x5c\\.xsys4rc", b"font=ok", 0),
            (b"__MACOSX/._weird:name", b"appledouble", 0),
        ]))
        self.assertEqual(self.run_import(sjis_zip), "local:xsystem4:ソ")
        installed = self.library / "xsystem4/games/ソ"
        self.assertEqual((installed / "表.ain").read_bytes(), b"code")
        self.assertEqual((installed / "地.ain").read_bytes(), b"kanji_chi")
        self.assertEqual((installed / "Map顴.ain").read_bytes(), b"kanji_upper")
        self.assertEqual((installed / ".xsys4rc").read_bytes(), b"font=ok")
        self.assertFalse((installed / "__MACOSX").exists())

        # 2. Non-UTF-8 CP1252 European ZIP ('Café\Rance’s Guide.txt', 'Café\I’m Ready.txt')
        cp1252_zip = self.sd / "eu_cp1252.zip"
        cp1252_zip.write_bytes(make_raw_zip([
            (b"Caf\xe9\\System40.ini", b"codename = RanceVI.ain\n", 0),
            (b"Caf\xe9\\RanceVI.ain", b"code", 0),
            (b"Caf\xe9\\Rance\x92s Guide.txt", b"readme", 0),
            (b"Caf\xe9\\I\x92m Ready.txt", b"ready", 0),
        ]))
        self.assertEqual(self.run_import(cp1252_zip), "local:xsystem4:Café")
        installed_eu = self.library / "xsystem4/games/Café"
        self.assertEqual((installed_eu / "Rance\u2019s Guide.txt").read_bytes(), b"readme")
        self.assertEqual((installed_eu / "I\u2019m Ready.txt").read_bytes(), b"ready")

        # 3. Multi-disc System 4 with both AliceCN.ain and Rance10.ain on Disc 1 merges Rance10Sound.afa from Disc 2
        images = self.sd / "multidisc_en"
        images.mkdir()
        disc1 = iso9660({
            "System40.ini": b"codename = Rance10.ain\n",
            "AliceCN.ain": b"cn_patch",
            "Rance10.ain": b"base_code",
            "Rance10CG.afa": b"cg",
        })
        disc2 = iso9660({
            "Rance10Sound.afa": b"sound",
            "Unrelated.afa": b"skip",
        })
        (images / "Rance10 Disc 1.iso").write_bytes(disc1)
        (images / "Rance10 Disc 2.iso").write_bytes(disc2)
        self.assertEqual(self.run_import(images), "local:xsystem4:Rance10")
        installed_r10 = self.library / "xsystem4/games/Rance10"
        self.assertEqual((installed_r10 / "Rance10Sound.afa").read_bytes(), b"sound")
        self.assertFalse((installed_r10 / "Unrelated.afa").exists())

    def test_pc98_fdi_in_zip_copies_companion_font_bmp(self):
        import struct
        hdr_size = 4096
        bps = 1024
        tot_secs = 1232
        fdd_size = bps * tot_secs
        fdi = bytearray(hdr_size + fdd_size)
        struct.pack_into("<8I", fdi, 0, 0, 0x90, hdr_size, fdd_size, bps, 8, 2, 77)
        raw = bytearray(fdd_size)
        raw[0:11] = b"\xeb\x3c\x90NEC  5.0"
        struct.pack_into("<HBHBHHBH", raw, 11, bps, 1, 1, 2, 192, tot_secs, 0xFE, 2)
        fat_off = bps
        root_off = 5 * bps
        data_off = 11 * bps

        def set_fat12(c, val):
            off = fat_off + (c * 3) // 2
            cur = raw[off] | (raw[off + 1] << 8)
            cur = ((cur & 0x000F) | ((val & 0x0FFF) << 4)) if (c & 1) else ((cur & 0xF000) | (val & 0x0FFF))
            raw[off] = cur & 0xFF
            raw[off + 1] = (cur >> 8) & 0xFF

        def dir_ent(off, name8, ext3, attr, clus, size):
            raw[off:off + 8] = name8.ljust(8, b" ")
            raw[off + 8:off + 11] = ext3.ljust(3, b" ")
            raw[off + 11] = attr
            struct.pack_into("<HI", raw, off + 26, clus, size)

        adisk = struct.pack("<HH", 2, 3) + b"\x00" * 1020
        acg = b"GL3TEST" + b"\x00" * 25
        for c in (2, 3, 4, 5):
            set_fat12(c, 0xFFF)
        dir_ent(root_off, b"IO", b"SYS", 0x27, 2, 16)
        dir_ent(root_off + 32, b"FUKEI", b"", 0x10, 3, 0)
        fukei_dir = data_off + (3 - 2) * bps
        dir_ent(fukei_dir, b"ADISK", b"DAT", 0x20, 4, len(adisk))
        dir_ent(fukei_dir + 32, b"ACG", b"DAT", 0x20, 5, len(acg))
        raw[data_off + (4 - 2) * bps:data_off + (4 - 2) * bps + len(adisk)] = adisk
        raw[data_off + (5 - 2) * bps:data_off + (5 - 2) * bps + len(acg)] = acg
        fdi[hdr_size:] = raw

        font_bmp = bytearray(62 + 256 * 2048)
        font_bmp[0:2] = b"BM"
        struct.pack_into("<III", font_bmp, 2, len(font_bmp), 0, 62)
        struct.pack_into("<IiiHHII", font_bmp, 14, 40, 2048, 2048, 1, 1, 0, 256 * 2048)
        struct.pack_into("<II", font_bmp, 54, 0x00000000, 0x00FFFFFF)

        bundle = self.sd / "Fukei-san_VX.zip"
        with zipfile.ZipFile(bundle, "w") as archive:
            archive.writestr("FUKEI.fdi", bytes(fdi))
            archive.writestr("FONT.bmp", bytes(font_bmp))
            archive.writestr("dosbox.conf", "[autoexec]\n")
        self.assertEqual(self.run_import(bundle), "local:system3:FUKEI")
        installed = self.library / "system3/games/FUKEI"
        self.assertEqual((installed / "ADISK.DAT").read_bytes(), adisk)
        self.assertEqual((installed / "ACG.DAT").read_bytes(), acg)
        self.assertEqual((installed / "FONT.bmp").read_bytes(), bytes(font_bmp))
        self.assertFalse((installed / "IO.SYS").exists())

        # Direct FDI import next to FONT.bmp copies immediate sibling font without recursing elsewhere
        shutil.rmtree(installed)
        direct_dir = self.sd / "direct_fukei"
        direct_dir.mkdir()
        (direct_dir / "FUKEI.fdi").write_bytes(bytes(fdi))
        (direct_dir / "FONT.bmp").write_bytes(bytes(font_bmp))
        self.assertEqual(self.run_import(direct_dir / "FUKEI.fdi"), "local:system3:FUKEI")
        self.assertEqual((installed / "FONT.bmp").read_bytes(), bytes(font_bmp))

        # Direct numbered multi-floppy FDI set merges companion BDISK.DAT from Disk 2
        shutil.rmtree(installed)
        multi_dir = self.sd / "multi_fdi"
        multi_dir.mkdir()
        raw2 = bytearray(fdd_size)
        raw2[0:11] = b"\xeb\x3c\x90NEC  5.0"
        struct.pack_into("<HBHBHHBH", raw2, 11, bps, 1, 1, 2, 192, tot_secs, 0xFE, 2)
        off2 = fat_off + (2 * 3) // 2
        raw2[off2] = 0xFF
        raw2[off2 + 1] = 0x0F
        bdisk = b"BDISK_COMPANION_PAYLOAD"
        raw2[root_off:root_off + 8] = b"BDISK   "
        raw2[root_off + 8:root_off + 11] = b"DAT"
        raw2[root_off + 11] = 0x20
        struct.pack_into("<HI", raw2, root_off + 26, 2, len(bdisk))
        raw2[data_off:data_off + len(bdisk)] = bdisk
        fdi2 = bytearray(hdr_size + fdd_size)
        struct.pack_into("<8I", fdi2, 0, 0, 0x90, hdr_size, fdd_size, bps, 8, 2, 77)
        fdi2[hdr_size:] = raw2
        (multi_dir / "Fukei Disk 1.fdi").write_bytes(bytes(fdi))
        (multi_dir / "Fukei Disk 2.fdi").write_bytes(bytes(fdi2))
        (multi_dir / "FONT.bmp").write_bytes(bytes(font_bmp))
        self.assertEqual(self.run_import(multi_dir / "Fukei Disk 1.fdi"), "local:system3:Fukei")
        multi_installed = self.library / "system3/games/Fukei"
        self.assertEqual((multi_installed / "ADISK.DAT").read_bytes(), adisk)
        self.assertEqual((multi_installed / "BDISK.DAT").read_bytes(), bdisk)
        self.assertEqual((multi_installed / "FONT.bmp").read_bytes(), bytes(font_bmp))

        # Corrupt non-empty file with start_cluster == 0 must fail cleanly (no null fwrite)
        corrupt = bytearray(fdi)
        struct.pack_into("<H", corrupt, hdr_size + fukei_dir + 32 + 26, 0)
        corrupt_path = self.sd / "corrupt_zero_cluster.fdi"
        corrupt_path.write_bytes(bytes(corrupt))
        self.run_import(corrupt_path, result=1)

    def test_pc98_hdm_and_partitioned_hdi_import(self):
        import struct
        # 1. Raw headerless PC-98 2HD .hdm inside ZIP (Bunkasai pattern)
        bps = 1024
        tot_secs = 1232
        hdm = bytearray(bps * tot_secs)
        hdm[0:11] = b"\xeb\x1c\x90NEC 2.00"
        struct.pack_into("<HBHBHHBHHH", hdm, 11, bps, 1, 1, 2, 192, tot_secs, 0xFE, 2, 8, 2)
        fat_off = bps
        root_off = 5 * bps
        data_off = 11 * bps
        hdm[fat_off:fat_off + 3] = b"\xfe\xff\xff"

        def set_fat12(buf, foff, c, val):
            off = foff + (c * 3) // 2
            cur = buf[off] | (buf[off + 1] << 8)
            cur = ((cur & 0x000F) | ((val & 0x0FFF) << 4)) if (c & 1) else ((cur & 0xF000) | (val & 0x0FFF))
            buf[off] = cur & 0xFF
            buf[off + 1] = (cur >> 8) & 0xFF

        def dir_ent(buf, off, name8, ext3, attr, clus, size):
            buf[off:off + 8] = name8.ljust(8, b" ")
            buf[off + 8:off + 11] = ext3.ljust(3, b" ")
            buf[off + 11] = attr
            struct.pack_into("<HI", buf, off + 26, clus, size)

        adisk_b = struct.pack("<HH", 2, 3) + b"BUNKASAI" + b"\x00" * 1012
        acg_b = b"BUNKASAI_CG" + b"\x00" * 21
        for c in (2, 3, 4):
            set_fat12(hdm, fat_off, c, 0xFFF)
        dir_ent(hdm, root_off, b"COMMAND", b"COM", 0x20, 2, 16)
        dir_ent(hdm, root_off + 32, b"ADISK", b"DAT", 0x20, 3, len(adisk_b))
        dir_ent(hdm, root_off + 64, b"ACG", b"DAT", 0x20, 4, len(acg_b))
        hdm[data_off + (3 - 2) * bps:data_off + (3 - 2) * bps + len(adisk_b)] = adisk_b
        hdm[data_off + (4 - 2) * bps:data_off + (4 - 2) * bps + len(acg_b)] = acg_b

        hdm_zip = self.sd / "AbunaiBunkasai.zip"
        with zipfile.ZipFile(hdm_zip, "w") as archive:
            archive.writestr("AbunaiBunkasai.hdm", bytes(hdm))
        self.assertEqual(self.run_import(hdm_zip), "local:system3:AbunaiBunkasai")
        b_inst = self.library / "system3/games/AbunaiBunkasai"
        self.assertEqual((b_inst / "ADISK.DAT").read_bytes(), adisk_b)
        self.assertEqual((b_inst / "ACG.DAT").read_bytes(), acg_b)
        self.assertFalse((b_inst / "COMMAND.COM").exists())

        # 2. Partitioned Anex86 .hdi directly (Ningyo PC-9801 pattern)
        hdr_size = 4096
        sec_size = 512
        spt = 17
        heads = 4
        cyls = 40
        hdd_size = sec_size * spt * heads * cyls
        hdi = bytearray(hdr_size + hdd_size)
        struct.pack_into("<8I", hdi, 0, 0, 5, hdr_size, hdd_size, sec_size, spt, heads, cyls)
        pt_off = hdr_size + sec_size
        hdi[pt_off] = 0x20
        hdi[pt_off + 1] = 0x81
        hdi[pt_off + 8] = 0
        hdi[pt_off + 9] = 0
        struct.pack_into("<H", hdi, pt_off + 10, 1)
        part_off = hdr_size + (1 * heads * spt) * sec_size
        hdi[part_off:part_off + 3] = b"\xeb\x45\x90"
        struct.pack_into("<HBHBHHBH", hdi, part_off + 11, 1024, 2, 1, 2, 512, 1000, 0xF8, 4)
        p_fat = part_off + 1024
        p_root = part_off + 9 * 1024
        p_data = p_root + 512 * 32
        hdi[p_fat:p_fat + 3] = b"\xfe\xff\xff"
        adisk_n = struct.pack("<HH", 2, 3) + b"NINGYO98" + b"\x00" * 1012
        acg_n = b"NINGYO_CG" + b"\x00" * 23
        for c in (2, 3, 4):
            set_fat12(hdi, p_fat, c, 0xFFF)
        dir_ent(hdi, p_root, b"DBLSPACE", b"BIN", 0x27, 2, 32)
        dir_ent(hdi, p_root + 32, b"ADISK", b"DAT", 0x20, 3, len(adisk_n))
        dir_ent(hdi, p_root + 64, b"ACG", b"DAT", 0x20, 4, len(acg_n))
        hdi[p_data + (3 - 2) * 2048:p_data + (3 - 2) * 2048 + len(adisk_n)] = adisk_n
        hdi[p_data + (4 - 2) * 2048:p_data + (4 - 2) * 2048 + len(acg_n)] = acg_n

        hdi_path = self.sd / "NingyoTsutako.hdi"
        hdi_path.write_bytes(bytes(hdi))
        self.assertEqual(self.run_import(hdi_path), "local:system3:NingyoTsutako")
        n_inst = self.library / "system3/games/NingyoTsutako"
        self.assertEqual((n_inst / "ADISK.DAT").read_bytes(), adisk_n)
        self.assertEqual((n_inst / "ACG.DAT").read_bytes(), acg_n)
        self.assertFalse((n_inst / "DBLSPACE.BIN").exists())

        # 3. Non-FAT garbage named .hdm must fail cleanly
        bad_hdm = self.sd / "not_a_disk.hdm"
        bad_hdm.write_bytes(b"PK\x03\x04" + b"\x00" * 4092)
        self.run_import(bad_hdm, result=1)

        # 4. MBR .hdi with DOS-only primary C: + game ONLY on EBR logical drive D:,
        #    AND two unrelated multi-partition HDIs must not collide on generated "part0"/"part1" names!
        def make_mbr_ebr_hdi(adisk_payload, acg_payload):
            img = bytearray(hdr_size + 512 * 17 * 4 * 60)
            struct.pack_into("<8I", img, 0, 0, 5, hdr_size, len(img) - hdr_size, 512, 17, 4, 60)
            img[hdr_size + 510:hdr_size + 512] = b"\x55\xaa"
            # Primary 0 (DOS-only C:) at LBA 64, Extended (0x05) at LBA 1200
            img[hdr_size + 446 + 4] = 0x06
            struct.pack_into("<II", img, hdr_size + 446 + 8, 64, 1024)
            img[hdr_size + 462 + 4] = 0x05
            struct.pack_into("<II", img, hdr_size + 462 + 8, 1200, 1500)
            # EBR at LBA 1200 -> logical D: at relative LBA 64 (abs LBA 1264)
            ebr_off = hdr_size + 1200 * 512
            img[ebr_off + 510:ebr_off + 512] = b"\x55\xaa"
            img[ebr_off + 446 + 4] = 0x06
            struct.pack_into("<II", img, ebr_off + 446 + 8, 64, 1024)

            def write_fat(vol_off, adisk_p, acg_p):
                img[vol_off:vol_off + 3] = b"\xeb\x45\x90"
                struct.pack_into("<HBHBHHBH", img, vol_off + 11, 1024, 2, 1, 2, 64, 400, 0xF8, 2)
                fo = vol_off + 1024
                ro = vol_off + 5 * 1024
                do = ro + 64 * 32
                img[fo:fo + 3] = b"\xf8\xff\xff"
                if adisk_p is None:
                    set_fat12(img, fo, 2, 0xFFF)
                    dir_ent(img, ro, b"COMMAND", b"COM", 0x20, 2, 16)
                else:
                    set_fat12(img, fo, 2, 0xFFF)
                    set_fat12(img, fo, 3, 0xFFF)
                    dir_ent(img, ro, b"ADISK", b"DAT", 0x20, 2, len(adisk_p))
                    dir_ent(img, ro + 32, b"ACG", b"DAT", 0x20, 3, len(acg_p))
                    img[do:do + len(adisk_p)] = adisk_p
                    img[do + 2048:do + 2048 + len(acg_p)] = acg_p

            write_fat(hdr_size + 64 * 512, None, None)
            write_fat(hdr_size + 1264 * 512, adisk_payload, acg_payload)
            return bytes(img)

        hdi_a = self.sd / "LogicalGameA.hdi"
        hdi_b = self.sd / "LogicalGameB.hdi"
        hdi_a.write_bytes(make_mbr_ebr_hdi(adisk_b, acg_b))
        hdi_b.write_bytes(make_mbr_ebr_hdi(adisk_n, acg_n))
        self.assertEqual(self.run_import(hdi_a), "local:system3:LogicalGameA")
        self.assertEqual(self.run_import(hdi_b), "local:system3:LogicalGameB")
        self.assertEqual((self.library / "system3/games/LogicalGameA/ACG.DAT").read_bytes(), acg_b)
        self.assertEqual((self.library / "system3/games/LogicalGameB/ACG.DAT").read_bytes(), acg_n)

    def test_recovery_and_reimport_clean_stale_local_import_dir_with_readonly_nested_files(self):
        keep_dir = self.library / "xsystem4/games/KeepMe"
        keep_dir.mkdir(parents=True)
        keep_file = keep_dir / "data.bin"
        keep_file.write_bytes(b"keep-intact")
        keep_file.chmod(0o644)

        def populate_stale_work():
            work = self.library / ".local-import-v1"
            deep = work / "source/deep"
            many = work / "source/many"
            sub = deep / "sub"
            sub.mkdir(parents=True)
            many.mkdir(parents=True)
            ro_file = deep / "readonly.bin"
            ro_file.write_bytes(b"readonly-payload")
            ro_file.chmod(0o444)
            (sub / "leaf.bin").write_bytes(b"nested")
            (deep / "link").symlink_to(keep_file)
            for i in range(80):
                (many / f"file_{i:03d}.bin").write_bytes(b"x")
            deep.chmod(0o555)
            return work, deep

        # 1. Startup recovery removes stale .local-import-v1 (read-only + >64 files + symlink)
        work, deep = populate_stale_work()
        try:
            subprocess.run([self.runner, self.library, "--recover"], check=True)
        finally:
            if deep.exists():
                deep.chmod(0o755)
        self.assertFalse(work.exists())
        self.assertEqual(keep_file.read_bytes(), b"keep-intact")
        self.assertEqual(stat.S_IMODE(keep_file.stat().st_mode), 0o644)

        # 2. Direct re-import cleans stale .local-import-v1 without prior recovery
        work, deep = populate_stale_work()
        good_zip = self.sd / "FreshGame.zip"
        with zipfile.ZipFile(good_zip, "w", zipfile.ZIP_DEFLATED) as archive:
            archive.writestr("FreshGame/System40.ini", 'CodeName = "Fresh.ain"\n')
            archive.writestr("FreshGame/Fresh.ain", b"fresh-code")
        try:
            self.assertEqual(self.run_import(good_zip), "local:xsystem4:FreshGame")
        finally:
            if deep.exists():
                deep.chmod(0o755)
        self.assertFalse(work.exists())
        self.assertEqual((self.library / "xsystem4/games/FreshGame/Fresh.ain").read_bytes(), b"fresh-code")
        self.assertEqual(keep_file.read_bytes(), b"keep-intact")
        self.assertEqual(stat.S_IMODE(keep_file.stat().st_mode), 0o644)

        # 3. Importing into a non-existent root directory creates root and succeeds
        fresh_root = self.sd / "new-library"
        run = subprocess.run([self.runner, fresh_root, good_zip], text=True, capture_output=True)
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertEqual(run.stdout.strip(), "local:xsystem4:FreshGame")
        self.assertFalse((fresh_root / ".local-import-v1").exists())

        # 4. Verify close-before-delete invariant (no unlink/rmdir while any DIR* is open)
        hub = Path(__file__).resolve().parents[3] / "cmake/switch/hub"
        checker = Path(self.tmp.name) / "check_close_before_delete"
        subprocess.run(
            ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-I", str(hub),
             str(hub / "model.c"), str(hub / "fs_util.c"), str(hub / "install_transaction.c"),
             "-x", "c", "-", "-Wl,--wrap=opendir,--wrap=closedir,--wrap=unlink,--wrap=rmdir",
             "-o", str(checker)],
            input=r"""
#include "fs_util.h"
#include "install_transaction.h"
#include <assert.h>
#include <dirent.h>
#include <unistd.h>

static int open_dirs = 0;

DIR *__real_opendir(const char *);
int __real_closedir(DIR *);
int __real_unlink(const char *);
int __real_rmdir(const char *);

DIR *__wrap_opendir(const char *path)
{
    DIR *d = __real_opendir(path);
    if (d) ++open_dirs;
    return d;
}

int __wrap_closedir(DIR *d)
{
    if (d) --open_dirs;
    return __real_closedir(d);
}

int __wrap_unlink(const char *path)
{
    assert(open_dirs == 0);
    return __real_unlink(path);
}

int __wrap_rmdir(const char *path)
{
    assert(open_dirs == 0);
    return __real_rmdir(path);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    assert(hub_install_recover(argv[1]));
    assert(open_dirs == 0);
    return 0;
}
""", text=True, check=True,
        )
        work, deep = populate_stale_work()
        orphan_copy = self.library / "xsystem4/.hub-copy-99"
        orphan_copy.mkdir(parents=True)
        (orphan_copy / "part.bin").write_bytes(b"orphan")
        try:
            subprocess.run([checker, self.library], check=True)
        finally:
            if deep.exists():
                deep.chmod(0o755)
        self.assertFalse(work.exists())
        self.assertFalse(orphan_copy.exists())

    def test_zip64_sentinels_and_repacked_local_flags(self):
        import struct
        import zlib

        def build_custom_zip(entries, *, eocd_sentinels=False, locator_total_disks=1,
                             zip64_disk=0, zip64_cd_disk=0):
            local_parts = []
            cd_parts = []
            offset = 0
            for spec in entries:
                name = spec["name"]
                data = spec["data"]
                method = spec.get("method", 0)
                cd_flags = spec.get("cd_flags", 0)
                local_flags = spec.get("local_flags", cd_flags)
                local_name = spec.get("local_name", name)
                crc = spec.get("crc", zlib.crc32(data) & 0xFFFFFFFF)
                if method == 8:
                    co = zlib.compressobj(level=6, wbits=-15)
                    payload = co.compress(data) + co.flush()
                else:
                    payload = data
                raw_size = len(data)
                raw_packed = len(payload)
                cd_size = spec.get("cd_size", raw_size)
                cd_packed = spec.get("cd_packed", raw_packed)
                cd_offset = spec.get("cd_offset", offset)
                cd_disk = spec.get("cd_disk", 0)
                extra_prefix = spec.get("extra_prefix", b"")
                zip64_mode = spec.get("zip64_mode", None)
                external_attr = spec.get("external_attr", 0)
                create_system = spec.get("create_system", 0)

                z64_payload = b""
                if zip64_mode == "strict":
                    if cd_size == 0xFFFFFFFF:
                        z64_payload += struct.pack("<Q", raw_size)
                    if cd_packed == 0xFFFFFFFF:
                        z64_payload += struct.pack("<Q", raw_packed)
                    if cd_offset == 0xFFFFFFFF:
                        z64_payload += struct.pack("<Q", offset)
                    if cd_disk == 0xFFFF:
                        z64_payload += struct.pack("<I", spec.get("z64_disk", 0))
                elif zip64_mode == "full24":
                    z64_payload = struct.pack(
                        "<QQQ",
                        spec.get("z64_size", raw_size),
                        spec.get("z64_packed", raw_packed),
                        spec.get("z64_offset", offset),
                    )
                elif zip64_mode == "full28":
                    z64_payload = struct.pack(
                        "<QQQI",
                        spec.get("z64_size", raw_size),
                        spec.get("z64_packed", raw_packed),
                        spec.get("z64_offset", offset),
                        spec.get("z64_disk", 0),
                    )

                cd_extra = extra_prefix
                if z64_payload:
                    cd_extra += struct.pack("<HH", 0x0001, len(z64_payload)) + z64_payload

                lh = struct.pack(
                    "<IHHHHHIIIHH",
                    0x04034B50, 45, local_flags, method, 0, 0,
                    0 if (local_flags & 0x0008) else crc,
                    0 if (local_flags & 0x0008) else raw_packed,
                    0 if (local_flags & 0x0008) else raw_size,
                    len(local_name), 0,
                )
                local_parts.append(lh + local_name + payload)
                ch = struct.pack(
                    "<IHHHHHHIIIHHHHHII",
                    0x02014B50, (create_system << 8) | 45, 45, cd_flags, method, 0, 0,
                    crc, cd_packed, cd_size, len(name), len(cd_extra), 0,
                    cd_disk, 0, external_attr, cd_offset,
                )
                cd_parts.append(ch + name + cd_extra)
                offset += len(lh) + len(local_name) + len(payload)

            cd = b"".join(cd_parts)
            cd_offset = offset
            tail = b""
            if eocd_sentinels:
                z64_eocd_offset = cd_offset + len(cd)
                z64_eocd = struct.pack(
                    "<IQHHIIQQQQ",
                    0x06064B50, 44, 45, 45,
                    zip64_disk, zip64_cd_disk,
                    len(entries), len(entries),
                    len(cd), cd_offset,
                )
                z64_loc = struct.pack(
                    "<IIQI",
                    0x07064B50, 0, z64_eocd_offset, locator_total_disks,
                )
                eocd = struct.pack(
                    "<IHHHHIIH",
                    0x06054B50, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF,
                    0xFFFFFFFF, 0xFFFFFFFF, 0,
                )
                tail = z64_eocd + z64_loc + eocd
            else:
                tail = struct.pack(
                    "<IHHHHIIH",
                    0x06054B50, 0, 0, len(entries), len(entries),
                    len(cd), cd_offset, 0,
                )
            return b"".join(local_parts) + cd + tail

        # 1. ZIP64 EOCD sentinels (0xFFFF disk/entries) + total_disks=0 + CD disk_start=0xFFFF
        #    with an earlier 0x5455 extra field before 0x0001
        extra_ts = struct.pack("<HHBI", 0x5455, 5, 1, 1700000000)
        z1 = self.sd / "zip64_sentinels.zip"
        z1.write_bytes(build_custom_zip(
            [
                {
                    "name": b"Zip64Game/System40.ini",
                    "data": b'CodeName = "Dohna.ain"\n',
                    "method": 8,
                    "cd_offset": 0xFFFFFFFF,
                    "cd_disk": 0xFFFF,
                    "extra_prefix": extra_ts,
                    "zip64_mode": "strict",
                    "z64_disk": 0,
                },
                {
                    "name": b"Zip64Game/Dohna.ain",
                    "data": b"dohna-script-data" * 64,
                    "method": 8,
                    "cd_size": 0xFFFFFFFF,
                    "cd_packed": 0xFFFFFFFF,
                    "cd_offset": 0xFFFFFFFF,
                    "cd_disk": 0xFFFF,
                    "zip64_mode": "strict",
                    "z64_disk": 0,
                },
            ],
            eocd_sentinels=True,
            locator_total_disks=0,
        ))
        self.assertEqual(self.run_import(z1), "local:xsystem4:Zip64Game")
        self.assertEqual(
            (self.library / "xsystem4/games/Zip64Game/Dohna.ain").read_bytes(),
            b"dohna-script-data" * 64,
        )

        # 2. Non-strict 24-byte and 28-byte 0x0001 extra fields when only offset (and disk_start) use sentinels
        z2 = self.sd / "zip64_nonstrict.zip"
        z2.write_bytes(build_custom_zip(
            [
                {
                    "name": b"NonStrict24/System40.ini",
                    "data": b'CodeName = "Patch.ain"\n',
                    "method": 0,
                    "cd_offset": 0xFFFFFFFF,
                    "zip64_mode": "full24",
                },
                {
                    "name": b"NonStrict24/Patch.ain",
                    "data": b"patched-payload-28",
                    "method": 8,
                    "cd_offset": 0xFFFFFFFF,
                    "cd_disk": 0xFFFF,
                    "zip64_mode": "full28",
                    "z64_disk": 0,
                },
            ],
            eocd_sentinels=True,
            locator_total_disks=1,
        ))
        self.assertEqual(self.run_import(z2), "local:xsystem4:NonStrict24")
        self.assertEqual(
            (self.library / "xsystem4/games/NonStrict24/Patch.ain").read_bytes(),
            b"patched-payload-28",
        )

        # 3. Repacked ZIP where Local Header flags differ from Central Directory in bits 1-3 (0x0006/0x0008)
        #    and UTF-8 flag bit 11 (0x0800) with same decoded name
        z3 = self.sd / "repacked_flags.zip"
        z3.write_bytes(build_custom_zip(
            [
                {
                    "name": "补丁版/System40.ini".encode("utf-8"),
                    "local_name": "补丁版/System40.ini".encode("gbk"),
                    "data": b'CodeName = "Game.ain"\n',
                    "method": 8,
                    "cd_flags": 0x0800,
                    "local_flags": 0x0002,
                },
                {
                    "name": "补丁版/Game.ain".encode("utf-8"),
                    "data": b"repacked-deflate-body" * 10,
                    "method": 8,
                    "cd_flags": 0x0800,
                    "local_flags": 0x080E,
                },
            ],
        ))
        self.assertEqual(self.run_import(z3), "local:xsystem4:补丁版")
        self.assertEqual(
            (self.library / "xsystem4/games/补丁版/Game.ain").read_bytes(),
            b"repacked-deflate-body" * 10,
        )

        # 4. Security regressions: malformed, spoofed, multi-disk, encrypted, symlink, CRC-bad must STILL fail
        reject_cases = [
            # Spoofed non-strict 24-byte ZIP64 size mismatch
            build_custom_zip([
                {"name": b"Bad1/System40.ini", "data": b"INI"},
                {"name": b"Bad1/Game.ain", "data": b"code", "cd_offset": 0xFFFFFFFF,
                 "zip64_mode": "full24", "z64_size": 999},
            ]),
            # Multi-disk ZIP64 disk_start == 1
            build_custom_zip([
                {"name": b"Bad2/System40.ini", "data": b"INI"},
                {"name": b"Bad2/Game.ain", "data": b"code", "cd_disk": 0xFFFF,
                 "zip64_mode": "strict", "z64_disk": 1},
            ]),
            # Multi-disk ZIP64 EOCD locator total_disks == 2
            build_custom_zip([
                {"name": b"Bad3/System40.ini", "data": b"INI"},
                {"name": b"Bad3/Game.ain", "data": b"code"},
            ], eocd_sentinels=True, locator_total_disks=2),
            # Encrypted only in Local Header
            build_custom_zip([
                {"name": b"Bad4/System40.ini", "data": b"INI"},
                {"name": b"Bad4/Game.ain", "data": b"code", "cd_flags": 0, "local_flags": 0x0001},
            ]),
            # Encrypted in Central Directory
            build_custom_zip([
                {"name": b"Bad5/System40.ini", "data": b"INI"},
                {"name": b"Bad5/Game.ain", "data": b"code", "cd_flags": 0x0001, "local_flags": 0x0001},
            ]),
            # Unsupported mismatched flag bit (0x0020)
            build_custom_zip([
                {"name": b"Bad6/System40.ini", "data": b"INI"},
                {"name": b"Bad6/Game.ain", "data": b"code", "cd_flags": 0, "local_flags": 0x0020},
            ]),
            # Symlink entry
            build_custom_zip([
                {"name": b"Bad7/System40.ini", "data": b"INI"},
                {"name": b"Bad7/Game.ain", "data": b"code"},
                {"name": b"Bad7/link", "data": b"/etc/passwd", "create_system": 3,
                 "external_attr": (stat.S_IFLNK | 0o777) << 16},
            ]),
            # Corrupted CRC-32
            build_custom_zip([
                {"name": b"Bad8/System40.ini", "data": b"INI"},
                {"name": b"Bad8/Game.ain", "data": b"code", "crc": 0xDEADBEEF},
            ]),
        ]
        for idx, blob in enumerate(reject_cases):
            bad_zip = self.sd / f"reject_{idx}.zip"
            bad_zip.write_bytes(blob)
            self.run_import(bad_zip, result=1)
            self.assertFalse((self.library / f"xsystem4/games/Bad{idx + 1}").exists())

    def test_chinese_zip_unicode_extra_bogus_utf8_flag_and_auxiliary_quirks(self):
        import struct
        import zlib

        def make_upath(raw_name: bytes, unicode_bytes: bytes, *, version: int = 1, crc: int | None = None) -> bytes:
            name_crc = (zlib.crc32(raw_name) & 0xFFFFFFFF) if crc is None else crc
            payload = struct.pack("<BI", version, name_crc) + unicode_bytes
            return struct.pack("<HH", 0x7075, len(payload)) + payload

        def build_zip(entries):
            local_parts = []
            cd_parts = []
            offset = 0
            for spec in entries:
                name = spec["name"]
                local_name = spec.get("local_name", name)
                data = spec["data"]
                method = spec.get("method", 0)
                cd_flags = spec.get("cd_flags", 0)
                local_flags = spec.get("local_flags", cd_flags)
                cd_extra = spec.get("cd_extra", b"")
                local_extra = spec.get("local_extra", b"")
                create_system = spec.get("create_system", 0)
                external_attr = spec.get("external_attr", 0)
                cd_offset = spec.get("cd_offset", offset)
                crc = spec.get("crc", zlib.crc32(data) & 0xFFFFFFFF)
                if method == 8:
                    co = zlib.compressobj(level=6, wbits=-15)
                    payload = co.compress(data) + co.flush()
                else:
                    payload = data
                lh = struct.pack(
                    "<IHHHHHIIIHH",
                    0x04034B50, 45, local_flags, method, 0, 0,
                    crc, len(payload), len(data), len(local_name), len(local_extra),
                )
                local_parts.append(lh + local_name + local_extra + payload)
                ch = struct.pack(
                    "<IHHHHHHIIIHHHHHII",
                    0x02014B50, (create_system << 8) | 45, 45, cd_flags, method, 0, 0,
                    crc, len(payload), len(data), len(name), len(cd_extra), 0,
                    0, 0, external_attr, cd_offset,
                )
                cd_parts.append(ch + name + cd_extra)
                offset += len(lh) + len(local_name) + len(local_extra) + len(payload)
            cd = b"".join(cd_parts)
            eocd = struct.pack("<IHHHHIIH", 0x06054B50, 0, 0, len(entries), len(entries), len(cd), offset, 0)
            return b"".join(local_parts) + cd + eocd

        # 1. Bogus utf8_flag (0x0800) set on raw GBK Chinese names, Info-ZIP 0x7075 Unicode Path
        #    (both CD+Local and CD-only, plus combined with ZIP64 0x0001 in both orders, plus stale CRC fallback),
        #    and graceful skipping of non-core auxiliary Chinese files with FAT/length quirks.
        q_name1 = b"DohnaCN/????.txt"
        u_name1 = "DohnaCN/汉化说明.txt".encode("utf-8")
        q_name2 = b"DohnaCN/?????.txt"
        u_name2 = "DohnaCN/攻略文档.txt".encode("utf-8")
        q_local_core = b"DohnaCN/??.afa"
        u_local_core = "DohnaCN/中文语音.afa".encode("utf-8")
        q_local_legacy = b"DohnaCN/legacy_note.txt"
        u_local_legacy = "DohnaCN/本地扩展说明.txt".encode("utf-8")
        q_local_dir = b"DohnaCN/??dir/"
        u_local_dir = "DohnaCN/本地目录/".encode("utf-8")
        q_name3 = b"DohnaCN/z64_upath.txt"
        u_name3 = "DohnaCN/大包说明一.txt".encode("utf-8")
        q_name4 = b"DohnaCN/upath_z64.txt"
        u_name4 = "DohnaCN/大包说明二.txt".encode("utf-8")
        stale_gbk = "DohnaCN/回退中文.txt".encode("gbk")

        # Build entries incrementally so ZIP64 offset extras match exact local header offsets.
        base_entries = [
            {"name": b"DohnaCN/System40.ini", "data": b'CodeName = "Dohna.ain"\n', "method": 8},
            {"name": b"DohnaCN/Dohna.ain", "data": b"dohna-main-code", "method": 8},
            # Falsely flagged 0x0800 with raw GBK bytes
            {
                "name": "DohnaCN/伪标UTF8说明.txt".encode("gbk"),
                "data": b"bogus-utf8-flag-ok",
                "cd_flags": 0x0800,
                "local_flags": 0x0800,
            },
            # Info-ZIP 0x7075 in both CD and Local Header over '?' placeholders
            {
                "name": q_name1,
                "data": b"upath-both",
                "cd_extra": make_upath(q_name1, u_name1),
                "local_extra": make_upath(q_name1, u_name1),
            },
            # Info-ZIP 0x7075 in CD only; Local Header keeps identical raw '?' name
            {
                "name": q_name2,
                "data": b"upath-cd-only",
                "cd_extra": make_upath(q_name2, u_name2),
            },
            # Info-ZIP 0x7075 in Local Header only over unwritable core placeholder, writable legacy file, and directory
            {
                "name": q_local_dir,
                "data": b"",
                "local_extra": make_upath(q_local_dir, u_local_dir),
            },
            {
                "name": q_local_core,
                "data": b"upath-local-core",
                "method": 8,
                "local_extra": make_upath(q_local_core, u_local_core),
            },
            {
                "name": q_local_legacy,
                "data": b"upath-local-legacy",
                "local_extra": make_upath(q_local_legacy, u_local_legacy),
            },
            # Stale CRC in 0x7075 must be ignored and fall back to GBK header name
            {
                "name": stale_gbk,
                "data": b"stale-crc-fallback",
                "cd_extra": make_upath(stale_gbk, "DohnaCN/错误名字.txt".encode("utf-8"), crc=0x12345678),
            },
            # Auxiliary Chinese files that hit FAT / length / trailing-space quirks -> safely skipped
            {"name": ("DohnaCN/" + "长" * 95 + ".txt").encode("utf-8"), "data": b"overlong-leaf"},
            {"name": ("DohnaCN/" + "深" * 60 + "/" + "层" * 60 + "/" + "说" * 60 + ".txt").encode("utf-8"), "data": b"overlong-path"},
            {"name": ("DohnaCN/" + "长" * 180 + ".txt").encode("gbk"), "data": b"overlong-gbk-expanded"},
            {"name": "DohnaCN/汉化说明 /".encode("utf-8"), "data": b""},
            {"name": "DohnaCN/汉化说明 /必看说明.txt ".encode("utf-8"), "data": b"trailing-space"},
            {"name": "DohnaCN/补丁说明.pdf.".encode("utf-8"), "data": b"trailing-dot"},
            {"name": b"DohnaCN/????_no_upath.txt", "data": b"question-mark-aux"},
            {"name": "DohnaCN/攻略|必看?.html".encode("utf-8"), "data": b"pipe-q-html"},
            {"name": "DohnaCN/汉化启动器?.exe".encode("utf-8"), "data": b"aux-exe"},
            {"name": ("DohnaCN/特典相关/" + "壁" * 95 + ".png").encode("utf-8"), "data": b"excluded-dir-png"},
            {"name": "DohnaCN/全CG存档/存档?.asd".encode("utf-8"), "data": b"excluded-dir-save"},
        ]
        # Compute running offset before appending two ZIP64 + 0x7075 combined entries
        running_offset = 0
        for spec in base_entries:
            data = spec["data"]
            if spec.get("method", 0) == 8:
                co = zlib.compressobj(level=6, wbits=-15)
                plen = len(co.compress(data) + co.flush())
            else:
                plen = len(data)
            running_offset += 30 + len(spec.get("local_name", spec["name"])) + len(spec.get("local_extra", b"")) + plen
        z64_first = struct.pack("<HHQ", 0x0001, 8, running_offset) + make_upath(q_name3, u_name3)
        base_entries.append({
            "name": q_name3,
            "data": b"z64-then-upath",
            "cd_offset": 0xFFFFFFFF,
            "cd_extra": z64_first,
        })
        running_offset += 30 + len(q_name3) + len(b"z64-then-upath")
        upath_first = make_upath(q_name4, u_name4) + struct.pack("<HHQ", 0x0001, 8, running_offset)
        base_entries.append({
            "name": q_name4,
            "data": b"upath-then-z64",
            "cd_offset": 0xFFFFFFFF,
            "cd_extra": upath_first,
        })

        cn_zip = self.sd / "dohna_cn_hardened.zip"
        cn_zip.write_bytes(build_zip(base_entries))
        self.assertEqual(self.run_import(cn_zip), "local:xsystem4:DohnaCN")
        installed = self.library / "xsystem4/games/DohnaCN"
        self.assertEqual((installed / "Dohna.ain").read_bytes(), b"dohna-main-code")
        self.assertEqual((installed / "伪标UTF8说明.txt").read_bytes(), b"bogus-utf8-flag-ok")
        self.assertEqual((installed / "汉化说明.txt").read_bytes(), b"upath-both")
        self.assertEqual((installed / "攻略文档.txt").read_bytes(), b"upath-cd-only")
        self.assertTrue((installed / "本地目录").is_dir())
        self.assertEqual((installed / "中文语音.afa").read_bytes(), b"upath-local-core")
        self.assertEqual((installed / "本地扩展说明.txt").read_bytes(), b"upath-local-legacy")
        self.assertFalse((installed / "legacy_note.txt").exists())
        self.assertEqual((installed / "回退中文.txt").read_bytes(), b"stale-crc-fallback")
        self.assertEqual((installed / "大包说明一.txt").read_bytes(), b"z64-then-upath")
        self.assertEqual((installed / "大包说明二.txt").read_bytes(), b"upath-then-z64")
        self.assertFalse((installed / "错误名字.txt").exists())

        # 2. Security & core-file regressions: traversal, colon/device, symlink, encryption,
        #    tampered local header, and unwritable core game files MUST STILL FAIL.
        must_reject = [
            # Path traversal hidden inside valid-CRC 0x7075
            build_zip([
                {"name": b"Sec1/System40.ini", "data": b"INI"},
                {"name": b"Sec1/Game.ain", "data": b"code"},
                {"name": b"Sec1/safe.txt", "data": b"x",
                 "cd_extra": make_upath(b"Sec1/safe.txt", b"Sec1/../escape.txt")},
            ]),
            # Path traversal inside >512-byte auxiliary .txt
            build_zip([
                {"name": b"Sec2/System40.ini", "data": b"INI"},
                {"name": b"Sec2/Game.ain", "data": b"code"},
                {"name": ("Sec2/" + "a" * 200 + "/" + "b" * 200 + "/" + "c" * 200 + "/../escape.txt").encode("utf-8"),
                 "data": b"x"},
            ]),
            # Colon / device prefix even on auxiliary .txt
            build_zip([
                {"name": b"Sec3/System40.ini", "data": b"INI"},
                {"name": b"Sec3/Game.ain", "data": b"code"},
                {"name": b"sdmc:/readme.txt", "data": b"x"},
            ]),
            build_zip([
                {"name": b"Sec4/System40.ini", "data": b"INI"},
                {"name": b"Sec4/Game.ain", "data": b"code"},
                {"name": b"Sec4/C:/readme.txt", "data": b"x"},
            ]),
            # Symlink disguised with quirky auxiliary .txt name
            build_zip([
                {"name": b"Sec5/System40.ini", "data": b"INI"},
                {"name": b"Sec5/Game.ain", "data": b"code"},
                {"name": b"Sec5/????.txt", "data": b"/etc/passwd",
                 "create_system": 3, "external_attr": (stat.S_IFLNK | 0o777) << 16},
            ]),
            # Encrypted Local Header disguised with quirky auxiliary .txt name
            build_zip([
                {"name": b"Sec6/System40.ini", "data": b"INI"},
                {"name": b"Sec6/Game.ain", "data": b"code"},
                {"name": b"Sec6/????.txt", "data": b"secret", "cd_flags": 0, "local_flags": 0x0001},
            ]),
            # Tampered Local Header raw name mismatching CD 0x7075
            build_zip([
                {"name": b"Sec7/System40.ini", "data": b"INI"},
                {"name": b"Sec7/Game.ain", "data": b"code"},
                {"name": q_name1, "local_name": b"Sec7/evil.txt", "data": b"x",
                 "cd_extra": make_upath(q_name1, b"Sec7/readme.txt")},
            ]),
            # Core game files with FAT/length quirks must NEVER be silently skipped
            build_zip([
                {"name": b"Sec8/System40.ini", "data": b"INI"},
                {"name": b"Sec8/Game.ain", "data": b"code"},
                {"name": b"Sec8/Voice?.afa", "data": b"voice"},
            ]),
            build_zip([
                {"name": b"Sec9/System40.ini", "data": b"INI"},
                {"name": ("Sec9/" + "码" * 95 + ".ain").encode("utf-8"), "data": b"code"},
            ]),
            build_zip([
                {"name": b"Sec10/System40.ini", "data": b"INI"},
                {"name": b"Sec10/Game.ain", "data": b"code"},
                {"name": b"Sec10/alice.exe ", "data": b"exe"},
            ]),
            # Path traversal hidden inside local-only 0x7075
            build_zip([
                {"name": b"Sec11/System40.ini", "data": b"INI"},
                {"name": b"Sec11/Game.ain", "data": b"code"},
                {"name": b"Sec11/safe.txt", "data": b"x",
                 "local_extra": make_upath(b"Sec11/safe.txt", b"Sec11/../escape.txt")},
            ]),
            # Corrupted CRC on soft-skipped auxiliary file must STILL fail (Store & Deflate)
            build_zip([
                {"name": b"Sec12/System40.ini", "data": b"INI"},
                {"name": b"Sec12/Game.ain", "data": b"code"},
                {"name": b"Sec12/????.txt", "data": b"damaged-store", "crc": 0xDEADBEEF},
            ]),
            build_zip([
                {"name": b"Sec13/System40.ini", "data": b"INI"},
                {"name": b"Sec13/Game.ain", "data": b"code"},
                {"name": ("Sec13/" + "长" * 95 + ".txt").encode("utf-8"),
                 "data": b"damaged-deflate" * 4, "method": 8, "crc": 0xCAFEBABE},
            ]),
        ]
        for idx, blob in enumerate(must_reject):
            z = self.sd / f"sec_reject_{idx}.zip"
            z.write_bytes(blob)
            self.run_import(z, result=1)
            self.assertFalse((self.library / f"xsystem4/games/Sec{idx + 1}").exists())

        # 3. Verify Switch-style utfsjis.c path (ALICEHUB_USE_UTFSJIS) AND FS EINVAL fallback behavior
        repo_root = Path(__file__).resolve().parents[3]
        hub = repo_root / "cmake/switch/hub"
        libsys4 = repo_root / "xsystem4/subprojects/libsys4"
        utfsjis_runner = Path(self.tmp.name) / "import_utfsjis"
        zlib_flags = ["-lz"]
        devkitpro = os.environ.get("DEVKITPRO")
        if devkitpro and not Path("/usr/include/zlib.h").exists():
            headers = Path(devkitpro) / "portlibs/switch/include"
            zlib_flags = ["-idirafter", str(headers), "-l:libz.so.1"]
        subprocess.run(
            ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
             "-ffunction-sections", "-fdata-sections",
             "-DALICEHUB_LINUX", "-DALICEHUB_HUB_APP",
             "-I", str(hub), "-I", str(libsys4 / "include"),
             *(str(hub / s) for s in
               ("model.c", "fs_util.c", "install_transaction.c", "local_import.c",
                "import_zip.c", "import_iso.c", "import_fdi.c")),
             str(libsys4 / "src/utfsjis.c"),
             "-x", "c", "-", *zlib_flags, "-Wl,--gc-sections", "-Wl,--wrap=fopen", "-o", str(utfsjis_runner)],
            input=r"""
#include "local_import.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

FILE *__real_fopen(const char *, const char *);

FILE *__wrap_fopen(const char *path, const char *mode)
{
    const char *needle = getenv("FAIL_FOPEN_NEEDLE");
    if (needle && *needle && mode && strchr(mode, 'w') && strstr(path, needle)) {
        const char *err = getenv("FAIL_FOPEN_ERRNO");
        errno = (err && !strcmp(err, "ENOSPC")) ? ENOSPC : EINVAL;
        return NULL;
    }
    return __real_fopen(path, mode);
}

int main(int argc, char **argv)
{
    if (argc != 3) return 2;
    HubGame game;
    char error[160];
    if (hub_local_import(argv[1], argv[2], NULL, &game, error)) {
        puts(game.instance_id);
        return 0;
    }
    puts(error);
    return 1;
}
""", text=True, check=True,
        )

        # 3a. Re-import cn_zip via utfsjis.c path into a fresh library
        lib_u = self.sd / "lib_utfsjis"
        lib_u.mkdir()
        r = subprocess.run([utfsjis_runner, lib_u, cn_zip], text=True, capture_output=True)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertEqual(r.stdout.strip(), "local:xsystem4:DohnaCN")
        self.assertEqual((lib_u / "xsystem4/games/DohnaCN/伪标UTF8说明.txt").read_bytes(), b"bogus-utf8-flag-ok")
        self.assertEqual((lib_u / "xsystem4/games/DohnaCN/汉化说明.txt").read_bytes(), b"upath-both")

        # 3b. Switch FS EINVAL on an auxiliary .txt skips cleanly, ENOSPC still fails, EINVAL on .afa still fails
        fs_zip = self.sd / "fs_einval.zip"
        fs_zip.write_bytes(build_zip([
            {"name": b"FsTest/System40.ini", "data": b'CodeName = "Demo.ain"\n'},
            {"name": b"FsTest/Demo.ain", "data": b"code"},
            {"name": b"FsTest/DemoVoice.afa", "data": b"voice"},
            {"name": "FsTest/特殊符号说明.txt".encode("utf-8"), "data": b"aux"},
        ]))
        lib_e1 = self.sd / "lib_einval_aux"
        lib_e1.mkdir()
        r1 = subprocess.run(
            [utfsjis_runner, lib_e1, fs_zip], text=True, capture_output=True,
            env=dict(os.environ, FAIL_FOPEN_NEEDLE="特殊符号说明.txt", FAIL_FOPEN_ERRNO="EINVAL"),
        )
        self.assertEqual(r1.returncode, 0, r1.stdout + r1.stderr)
        self.assertEqual((lib_e1 / "xsystem4/games/FsTest/DemoVoice.afa").read_bytes(), b"voice")
        self.assertFalse((lib_e1 / "xsystem4/games/FsTest/特殊符号说明.txt").exists())

        lib_e2 = self.sd / "lib_enospc_aux"
        lib_e2.mkdir()
        r2 = subprocess.run(
            [utfsjis_runner, lib_e2, fs_zip], text=True, capture_output=True,
            env=dict(os.environ, FAIL_FOPEN_NEEDLE="特殊符号说明.txt", FAIL_FOPEN_ERRNO="ENOSPC"),
        )
        self.assertEqual(r2.returncode, 1, r2.stdout + r2.stderr)
        self.assertIn("free space", r2.stdout)

        lib_e3 = self.sd / "lib_einval_core"
        lib_e3.mkdir()
        r3 = subprocess.run(
            [utfsjis_runner, lib_e3, fs_zip], text=True, capture_output=True,
            env=dict(os.environ, FAIL_FOPEN_NEEDLE="DemoVoice.afa", FAIL_FOPEN_ERRNO="EINVAL"),
        )
        self.assertEqual(r3.returncode, 1, r3.stdout + r3.stderr)
        self.assertFalse((lib_e3 / "xsystem4/games/FsTest").exists())

        # 3c. FS EINVAL fallback on an auxiliary .txt with corrupted CRC must STILL fail
        bad_fs_zip = self.sd / "fs_einval_bad_crc.zip"
        bad_fs_zip.write_bytes(build_zip([
            {"name": b"FsBad/System40.ini", "data": b'CodeName = "Demo.ain"\n'},
            {"name": b"FsBad/Demo.ain", "data": b"code"},
            {"name": "FsBad/特殊符号说明.txt".encode("utf-8"), "data": b"aux", "crc": 0xBAD0C0DE},
        ]))
        lib_e4 = self.sd / "lib_einval_bad_crc"
        lib_e4.mkdir()
        r4 = subprocess.run(
            [utfsjis_runner, lib_e4, bad_fs_zip], text=True, capture_output=True,
            env=dict(os.environ, FAIL_FOPEN_NEEDLE="特殊符号说明.txt", FAIL_FOPEN_ERRNO="EINVAL"),
        )
        self.assertEqual(r4.returncode, 1, r4.stdout + r4.stderr)
        self.assertFalse((lib_e4 / "xsystem4/games/FsBad").exists())
