import io
from pathlib import Path
import subprocess
import tarfile
import tempfile
import unittest
import zipfile


REPO = Path(__file__).resolve().parents[3]
HUB = REPO / "cmake/switch/hub"
ENGINE = REPO / "xsystem4"


class SwitchModsTest(unittest.TestCase):
    def test_catalog_and_overlay_transaction(self):
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp)
            originals = work / "xsystem4/games/My copy"
            originals.mkdir(parents=True)
            (originals / "Rance10.ain").write_bytes(b"vanilla")
            (originals / "AliceStart.ini").write_bytes(b"config")
            separate_saves = work / "xsystem4/saves/My copy"
            separate_saves.mkdir(parents=True)
            (separate_saves / "GlobalSave.asd").write_bytes(b"save")
            evenicle = work / "xsystem4/games/Other copy"
            evenicle.mkdir()
            (evenicle / "Evenicle2.ain").write_bytes(b"untranslated")
            sengoku = work / "xsystem4/games/Sengoku"
            (sengoku / "NSPic").mkdir(parents=True)
            (sengoku / "AliceCN.ain").write_bytes(b"vanilla-ain")
            (sengoku / "愴崙儔儞僗GA.ald").write_bytes(b"vanilla-ga")
            (sengoku / "System40.ini").write_bytes(b"vanilla-ini")
            (sengoku / "NSPic/cg10079.QNT").write_bytes(b"vanilla-10079")
            (sengoku / "NSPic/cg10111.QNT").write_bytes(b"vanilla-10111")
            dohna = work / "xsystem4/games/Dohna"
            dohna.mkdir()
            (dohna / "dohnadohna.ain").write_bytes(b"dohna-vanilla")
            custom4 = work / "xsystem4/games/Custom4"
            custom4.mkdir()
            (custom4 / "MyCustom.ain").write_bytes(b"custom-vanilla")
            sys35 = work / "xsystem35/games/Sys35"
            sys35.mkdir(parents=True)
            (sys35 / "GameSA.ALD").write_bytes(b"sys35-vanilla")
            (sys35 / "xsystem35.gr").write_bytes(b"SAGameSA.ALD\n")
            sys3 = work / "system3/games/Sys3"
            sys3.mkdir(parents=True)
            sys3_disk_vanilla = bytes([2, 0, 5, 0]) + b"V" * 2044
            sys3_disk_mod = bytes([2, 0, 5, 0]) + b"M" * 2044
            (sys3 / "ADISK.DAT").write_bytes(sys3_disk_vanilla)
            (sys3 / "ACG.DAT").write_bytes(b"acg-vanilla")
            fixtures = {
                "base.zip": {
                    "wrapper/RANCE10.AIN": b"mod",
                    "wrapper/data/new.txt": b"addition",
                    "wrapper/SaveData/GlobalSave.asd": b"ignored save",
                },
                "patch.zip": {"Rance10.ain": b"patched", "patch.txt": b"patch only"},
                "translation.zip": {
                    "wrapper/MAI/SC/Evenicle2.ain": b"translation",
                    "wrapper/Evenicle2CG.afa": b"cg",
                },
                "daisengoku.zip": {
                    "wrapper/System40.ini": b"dsr-ini",
                    "wrapper/DaiSengoku.ain": b"dsr-ain",
                    "wrapper/DaiSengokuGA.ald": b"dsr-ga",
                    "wrapper/DaiSengokuGM.ald": b"dsr-gm",
                    "wrapper/NSPic/cg10079.qnt": b"dsr-10079",
                    "wrapper/NSPic/new_dsr.qnt": b"dsr-new",
                },
                "bad.zip": {"Rance10.ain": b"bad", "../escaped": b"bad"},
                "empty-boot.zip": {"Rance10.ain": b""},
                "dohna-mod.zip": {
                    "DohnaMod/dohnadohna.ain": b"dohna-modded",
                    "DohnaMod/Extra.afa": b"dohna-extra",
                },
                "empty-custom-boot.zip": {"MyCustom.ain": b""},
                "saves-only.zip": {
                    "SaveData/GlobalSave.asd": b"ignored",
                    "save/slot.dat": b"ignored",
                    "saves/slot2.dat": b"ignored",
                    "slot.rsm": b"ignored",
                    "test.xpe": b"ignored",
                    "test.vsf": b"ignored",
                    "test.msgskip": b"ignored",
                    "ASLEEP_A.DAT": b"ignored",
                },
                "nonasset-wrapper.zip": {
                    "MyWrapper/bgm/custom.ogg": b"bgm-mod",
                    "MyWrapper/notes.txt": b"note-mod",
                    "MyWrapper/SaveDataDSR/slot.asd": b"ignored",
                    "MyWrapper/slot.rsm": b"ignored",
                },
                "nonasset-subdir.zip": {
                    "bgm/direct.ogg": b"direct-bgm",
                    "bgm/extra.ogg": b"extra-bgm",
                },
                "cg-subdir-asset.zip": {
                    "cg/image.bmp": b"cg-bmp",
                    "bgm/track.wav": b"bgm-wav",
                },
                "wrapped-cg-asset.zip": {
                    "MyMod/cg/image.bmp": b"wrapped-cg-bmp",
                    "MyMod/Data/Event.alk": b"wrapped-event-alk",
                },
                "empty-sys35.zip": {
                    "GameSA.ALD": b"",
                    "xsystem35.gr": b"",
                },
                "sys35-mod.zip": {
                    "wrapper/GameSA.ALD": b"sys35-modded",
                    "wrapper/GameGA.ALD": b"sys35-ga",
                    "wrapper/.xsys35rc": b"font_device: tt\n",
                    "wrapper/SaveData/ignore.asd": b"ignored",
                },
                "bad-sys3.zip": {
                    "ADISK.DAT": b"bad",
                },
            }
            for archive, entries in fixtures.items():
                with zipfile.ZipFile(work / archive, "w", compression=zipfile.ZIP_DEFLATED) as f:
                    for name, content in entries.items():
                        f.writestr(name, content)
            tar_fixtures = {
                "custom-mod.tar.gz": {
                    "./wrapper/MyCustom.ain": b"custom-tar-mod",
                    "./wrapper/uif_config.json": b"{}",
                },
                "sys3-mod.tar.gz": {
                    "wrapper/ADISK.DAT": sys3_disk_mod,
                    "wrapper/ACG.DAT": b"acg-modded",
                    "wrapper/AMUS.DAT": b"amus-added",
                    "wrapper/ASLEEP.DAT": b"ignored",
                    "wrapper/ASLEEP_A.DAT": b"ignored",
                    "wrapper/PSLEEP.DAT": b"ignored",
                    "wrapper/MSGSKIP.DAT": b"ignored",
                    "wrapper/KEYFILE.DAT": b"ignored",
                    "wrapper/KEY0104.DAT": b"ignored",
                },
            }
            for archive, entries in tar_fixtures.items():
                with tarfile.open(work / archive, "w:gz") as tf:
                    for name, content in entries.items():
                        info = tarfile.TarInfo(name=name)
                        info.size = len(content)
                        tf.addfile(info, io.BytesIO(content))
            subprocess.run(
                ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                 "-I", str(HUB), "-I", str(ENGINE / "include"),
                 *(str(HUB / f"{s}.c") for s in (
                     "model", "fs_util", "install_transaction", "mods_catalog", "mods_install",
                     "local_import", "import_zip", "import_iso", "import_fdi")),
                 str(ENGINE / "src/cJSON.c"), "-x", "c", "-", "-o", str(work / "test"),
                 "-larchive", "-lz", "-Wl,--wrap=rename"],
                input=r"""
#include "mods.h"
#include <assert.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define GAME "xsystem4/games/My copy"
#define EVENICLE "xsystem4/games/Other copy"
#define SENGOKU "xsystem4/games/Sengoku"
#define DOHNA "xsystem4/games/Dohna"
#define CUSTOM4 "xsystem4/games/Custom4"
#define SYS35 "xsystem35/games/Sys35"
#define SYS3 "system3/games/Sys3"
#define SHA "0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF"
#define RELEASE(ID, NAME, PATCH, GROUP) "{\"fileId\":" ID ",\"version\":\"" NAME "\",\"fileName\":\"" NAME ".zip\"," \
    "\"key\":\"mods/" NAME ".zip\",\"size\":1,\"sha256\":\"" SHA "\",\"isPatch\":" PATCH ",\"group\":\"" GROUP "\"}"

static bool fail_publish, fail_download, cancel;
int __real_rename(const char *, const char *);
int __wrap_rename(const char *from, const char *to)
{
    if (fail_publish && strstr(from, "/stage/") && !strncmp(to, "./" GAME "/", sizeof("./" GAME "/") - 1)) {
        errno = EIO;
        return -1;
    }
    return __real_rename(from, to);
}

static void expect(const char *path, const char *value)
{
    char bytes[64] = {0};
    FILE *f = fopen(path, "rb");
    assert(f && fread(bytes, 1, sizeof(bytes) - 1, f) == strlen(value) && !fclose(f));
    assert(!strcmp(bytes, value));
}

static void expect_disk_byte(const char *path, char fill)
{
    unsigned char buf[2048] = {0};
    FILE *f = fopen(path, "rb");
    assert(f && fread(buf, 1, sizeof(buf), f) == sizeof(buf) && !fclose(f));
    assert(buf[0] == 2 && buf[1] == 0 && buf[2] == 5 && buf[3] == 0);
    assert(buf[4] == (unsigned char)fill && buf[2047] == (unsigned char)fill);
}

static bool update(void *data, const char *detail, uint64_t done, uint64_t total)
{
    (void)data; (void)done; (void)total;
    return !cancel || strcmp(detail, "Applying archive");
}

static bool fetch(void *data, const ModsRelease *release, const char *path)
{
    (void)data;
    FILE *out = fopen(path, "wb");
    assert(out);
    if (release->kind == MODS_UNCENSORED || fail_download) {
        assert(fputs("standalone", out) >= 0 && !fclose(out));
        return !fail_download;
    }
    FILE *in = fopen(release->name, "rb");
    assert(in);
    for (int c; (c = fgetc(in)) != EOF;) assert(fputc(c, out) != EOF);
    assert(!fclose(in) && !fclose(out));
    return true;
}

int main(void)
{
    const ModsGame *descriptor = mods_game(GAME, HUB_XSYSTEM4);
    assert(descriptor && !strcmp(descriptor->id, "rance10") && descriptor->kind == MODS_ARCHIVE);
    assert(mods_game_has_catalog(descriptor, MODS_ARCHIVE));
    assert(!mods_game_has_catalog(descriptor, MODS_TRANSLATION));
    assert(mods_game_has_catalog(descriptor, MODS_UNCENSORED));
    assert(!mods_game_has_catalog(NULL, MODS_ARCHIVE));
    assert(!mods_game_has_catalog(NULL, MODS_TRANSLATION));
    assert(!mods_game_has_catalog(NULL, MODS_UNCENSORED));
    assert(mods_archive_name("a.zip") && mods_archive_name("a.rar") && mods_archive_name("a.7z") &&
           mods_archive_name("a.tar") && mods_archive_name("a.tar.gz") && mods_archive_name("a.tar.xz") &&
           mods_archive_name("a.tgz") && mods_archive_name("a.txz") && mods_archive_name("A.TAR.GZ"));
    assert(!mods_archive_name("a.txt") && !mods_archive_name("a.exe") && !mods_archive_name(NULL));
    assert(!mods_game(GAME, HUB_SYSTEM3));
    const ModsGame *ev2 = mods_game(EVENICLE, HUB_XSYSTEM4);
    assert(ev2 && !strcmp(ev2->id, "evenicle2") &&
           !mods_game_has_catalog(ev2, MODS_ARCHIVE) &&
           mods_game_has_catalog(ev2, MODS_TRANSLATION) &&
           !mods_game_has_catalog(ev2, MODS_UNCENSORED));
    ModsCatalog catalog = {0}, uncensored = {0};
    assert(mods_catalog_parse(&catalog, descriptor, "{\"releases\":["
        RELEASE("3", "patch", "true", "A") ","
        RELEASE("2", "unrelated", "false", "B") ","
        RELEASE("1", "base", "false", "A") "]}"));
    assert(catalog.count == 3 && catalog.rows[0].base_id == 1 &&
           !strcmp(catalog.rows[0].sha256, "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"));
    ModsGame cg = {.id = "rance10", .kind = MODS_UNCENSORED};
    assert(!mods_catalog_parse(&uncensored, &cg, "{\"gameId\":\"rance01\","
        "\"size\":10,\"key\":\"uncensored/x.afa\",\"fileName\":\"AliceHubUncensoredCG.afa\",\"sha256\":\"" SHA "\"}"));
    assert(!mods_catalog_parse(&uncensored, &cg, "{\"gameId\":\"rance10\","
        "\"size\":10,\"key\":\"uncensored/../x\",\"fileName\":\"AliceHubUncensoredCG.afa\",\"sha256\":\"" SHA "\"}"));
    assert(mods_catalog_parse(&uncensored, &cg, "{\"gameId\":\"rance10\","
        "\"size\":10,\"key\":\"uncensored/x.afa\",\"fileName\":\"AliceHubUncensoredCG.afa\",\"sha256\":\"" SHA "\"}"));
    ModsCallbacks cb = {.fetch = fetch, .update = update};
    ModsInstalled state;
    HubGame game;
    char error[160];
    assert(hub_game_init(&game, HUB_XSYSTEM4, "My copy"));
    assert(mods_installed(GAME, MODS_ARCHIVE, &state) && !state.installed);
    assert(!mods_apply(".", &game, MODS_ARCHIVE, NULL, NULL, "bad.zip", &cb, error));
    assert(access("escaped", F_OK));
    assert(!mods_apply(".", &game, MODS_ARCHIVE, NULL, NULL, "empty-boot.zip", &cb, error));
    cancel = true;
    assert(!mods_apply(".", &game, MODS_ARCHIVE, NULL, NULL, "base.zip", &cb, error));
    cancel = false;
    fail_publish = true;
    assert(!mods_apply(".", &game, MODS_ARCHIVE, NULL, NULL, "base.zip", &cb, error));
    fail_publish = false;
    expect(GAME "/Rance10.ain", "vanilla");
    assert(access(GAME "/Rance10.ain.vanilla.bak", F_OK));
    assert(mods_apply(".", &game, MODS_ARCHIVE, &catalog.rows[0], &catalog.rows[2], NULL, &cb, error));
    expect(GAME "/Rance10.ain", "patched");
    expect(GAME "/Rance10.ain.vanilla.bak", "vanilla");
    expect(GAME "/data/new.txt", "addition");
    assert(access(GAME "/SaveData", F_OK));
    assert(mods_installed(GAME, MODS_ARCHIVE, &state) && state.installed && state.file_id == 3 && state.base_id == 1);
    assert(mods_apply(".", &game, MODS_UNCENSORED, uncensored.rows, NULL, NULL, &cb, error));
    fail_download = true;
    assert(!mods_apply(".", &game, MODS_UNCENSORED, uncensored.rows, NULL, NULL, &cb, error));
    fail_download = false;
    assert(mods_installed(GAME, MODS_UNCENSORED, &state) && state.installed);
    assert(mods_apply(".", &game, MODS_ARCHIVE, NULL, NULL, NULL, &cb, error));
    expect(GAME "/Rance10.ain", "vanilla");
    assert(access(GAME "/Rance10.ain.vanilla.bak", F_OK));
    assert(access(GAME "/data/new.txt", F_OK) && access(GAME "/patch.txt", F_OK));
    expect(GAME "/AliceHubUncensoredCG.afa", "standalone");
    assert(mods_apply(".", &game, MODS_UNCENSORED, NULL, NULL, NULL, &cb, error));
    assert(mods_installed(GAME, MODS_UNCENSORED, &state) && !state.installed);
    expect("xsystem4/saves/My copy/GlobalSave.asd", "save");
    assert(hub_game_init(&game, HUB_XSYSTEM4, "Other copy"));
    assert(mods_apply(".", &game, MODS_TRANSLATION, NULL, NULL, "translation.zip", &cb, error));
    expect(EVENICLE "/Evenicle2.ain", "translation");
    expect(EVENICLE "/Evenicle2CG.afa", "cg");
    assert(mods_installed(EVENICLE, MODS_TRANSLATION, &state) && state.installed &&
           !strcmp(state.version, "translation.zip"));
    assert(mods_apply(".", &game, MODS_TRANSLATION, NULL, NULL, NULL, &cb, error));
    expect(EVENICLE "/Evenicle2.ain", "untranslated");
    assert(!strcmp(mods_game(SENGOKU, HUB_XSYSTEM4)->id, "sengokurance"));
    assert(hub_game_init(&game, HUB_XSYSTEM4, "Sengoku"));
    assert(mods_apply(".", &game, MODS_ARCHIVE, NULL, NULL, "daisengoku.zip", &cb, error));
    expect(SENGOKU "/System40.ini", "dsr-ini");
    expect(SENGOKU "/DaiSengoku.ain", "dsr-ain");
    expect(SENGOKU "/NSPicDSR/cg10079.qnt", "dsr-10079");
    expect(SENGOKU "/NSPicDSR/new_dsr.qnt", "dsr-new");
    expect(SENGOKU "/NSPic/cg10079.QNT", "vanilla-10079");
    expect(SENGOKU "/NSPic/cg10111.QNT", "vanilla-10111");
    assert(access(SENGOKU "/NSPic/cg10079.QNT.vanilla.bak", F_OK));
    assert(access(SENGOKU "/NSPic/new_dsr.qnt", F_OK));
    assert(mods_apply(".", &game, MODS_ARCHIVE, NULL, NULL, NULL, &cb, error));
    expect(SENGOKU "/System40.ini", "vanilla-ini");
    expect(SENGOKU "/NSPic/cg10079.QNT", "vanilla-10079");
    expect(SENGOKU "/NSPic/cg10111.QNT", "vanilla-10111");
    assert(access(SENGOKU "/DaiSengoku.ain", F_OK));
    assert(access(SENGOKU "/NSPicDSR", F_OK));

    /* (1) MODS_UNCENSORED-only title (dohnadohna): local MOD + uncensored coexist */
    const ModsGame *dohna_desc = mods_game(DOHNA, HUB_XSYSTEM4);
    assert(dohna_desc && !strcmp(dohna_desc->id, "dohnadohna") &&
           dohna_desc->kind == MODS_UNCENSORED &&
           !mods_game_has_catalog(dohna_desc, MODS_ARCHIVE) &&
           !mods_game_has_catalog(dohna_desc, MODS_TRANSLATION) &&
           mods_game_has_catalog(dohna_desc, MODS_UNCENSORED));
    ModsGame dohna_cg = {.id = "dohnadohna", .kind = MODS_UNCENSORED};
    ModsCatalog dohna_unc = {0};
    assert(mods_catalog_parse(&dohna_unc, &dohna_cg, "{\"gameId\":\"dohnadohna\","
        "\"size\":10,\"key\":\"uncensored/x.afa\",\"fileName\":\"AliceHubUncensoredCG.afa\",\"sha256\":\"" SHA "\"}"));
    assert(hub_game_init(&game, HUB_XSYSTEM4, "Dohna"));
    /* Online MODS_ARCHIVE release must be rejected on uncensored-only game */
    ModsRelease fake_dohna_mod = catalog.rows[2];
    strcpy(fake_dohna_mod.id, "dohnadohna");
    assert(!mods_apply(".", &game, MODS_ARCHIVE, &fake_dohna_mod, NULL, NULL, &cb, error));
    assert(mods_apply(".", &game, MODS_ARCHIVE, NULL, NULL, "dohna-mod.zip", &cb, error));
    expect(DOHNA "/dohnadohna.ain", "dohna-modded");
    expect(DOHNA "/Extra.afa", "dohna-extra");
    assert(mods_installed(DOHNA, MODS_ARCHIVE, &state) && state.installed &&
           !strcmp(state.version, "dohna-mod.zip"));
    assert(mods_apply(".", &game, MODS_UNCENSORED, dohna_unc.rows, NULL, NULL, &cb, error));
    expect(DOHNA "/AliceHubUncensoredCG.afa", "standalone");
    assert(mods_apply(".", &game, MODS_ARCHIVE, NULL, NULL, NULL, &cb, error));
    expect(DOHNA "/dohnadohna.ain", "dohna-vanilla");
    assert(access(DOHNA "/Extra.afa", F_OK));
    expect(DOHNA "/AliceHubUncensoredCG.afa", "standalone");
    assert(mods_apply(".", &game, MODS_UNCENSORED, NULL, NULL, NULL, &cb, error));
    assert(mods_installed(DOHNA, MODS_UNCENSORED, &state) && !state.installed);
    free(dohna_unc.rows);

    /* (2) Generic custom System 4 game + empty-boot rejection + non-asset fallback + .tar.gz */
    assert(!mods_game(CUSTOM4, HUB_XSYSTEM4));
    assert(hub_game_init(&game, HUB_XSYSTEM4, "Custom4"));
    assert(!mods_apply(".", &game, MODS_ARCHIVE, NULL, NULL, "empty-custom-boot.zip", &cb, error));
    expect(CUSTOM4 "/MyCustom.ain", "custom-vanilla");
    assert(!mods_apply(".", &game, MODS_ARCHIVE, NULL, NULL, "saves-only.zip", &cb, error));
    assert(mods_apply(".", &game, MODS_ARCHIVE, NULL, NULL, "nonasset-wrapper.zip", &cb, error));
    expect(CUSTOM4 "/bgm/custom.ogg", "bgm-mod");
    expect(CUSTOM4 "/notes.txt", "note-mod");
    assert(access(CUSTOM4 "/SaveDataDSR", F_OK) && access(CUSTOM4 "/slot.rsm", F_OK));
    assert(mods_installed(CUSTOM4, MODS_ARCHIVE, &state) && state.installed &&
           !strcmp(state.version, "nonasset-wrapper.zip"));
    assert(mods_apply(".", &game, MODS_ARCHIVE, NULL, NULL, NULL, &cb, error));
    assert(access(CUSTOM4 "/bgm/custom.ogg", F_OK) && access(CUSTOM4 "/bgm", F_OK) &&
           access(CUSTOM4 "/notes.txt", F_OK));
    assert(mods_apply(".", &game, MODS_ARCHIVE, NULL, NULL, "nonasset-subdir.zip", &cb, error));
    expect(CUSTOM4 "/bgm/direct.ogg", "direct-bgm");
    expect(CUSTOM4 "/bgm/extra.ogg", "extra-bgm");
    assert(mods_apply(".", &game, MODS_ARCHIVE, NULL, NULL, NULL, &cb, error));
    assert(access(CUSTOM4 "/bgm", F_OK));
    /* Asset-based selection must preserve known asset subdirectories (cg/, bgm/, Data/) */
    assert(mods_apply(".", &game, MODS_ARCHIVE, NULL, NULL, "cg-subdir-asset.zip", &cb, error));
    expect(CUSTOM4 "/cg/image.bmp", "cg-bmp");
    expect(CUSTOM4 "/bgm/track.wav", "bgm-wav");
    assert(access(CUSTOM4 "/image.bmp", F_OK));
    assert(mods_apply(".", &game, MODS_ARCHIVE, NULL, NULL, NULL, &cb, error));
    assert(access(CUSTOM4 "/cg", F_OK) && access(CUSTOM4 "/bgm", F_OK));
    assert(mods_apply(".", &game, MODS_ARCHIVE, NULL, NULL, "wrapped-cg-asset.zip", &cb, error));
    expect(CUSTOM4 "/cg/image.bmp", "wrapped-cg-bmp");
    expect(CUSTOM4 "/Data/Event.alk", "wrapped-event-alk");
    assert(access(CUSTOM4 "/MyMod", F_OK) && access(CUSTOM4 "/image.bmp", F_OK));
    assert(mods_apply(".", &game, MODS_ARCHIVE, NULL, NULL, NULL, &cb, error));
    assert(access(CUSTOM4 "/cg", F_OK) && access(CUSTOM4 "/Data", F_OK));
    assert(mods_apply(".", &game, MODS_ARCHIVE, NULL, NULL, "custom-mod.tar.gz", &cb, error));
    expect(CUSTOM4 "/MyCustom.ain", "custom-tar-mod");
    expect(CUSTOM4 "/uif_config.json", "{}");
    assert(mods_installed(CUSTOM4, MODS_ARCHIVE, &state) && state.installed &&
           !strcmp(state.version, "custom-mod.tar.gz"));
    assert(mods_apply(".", &game, MODS_ARCHIVE, NULL, NULL, NULL, &cb, error));
    expect(CUSTOM4 "/MyCustom.ain", "custom-vanilla");
    assert(access(CUSTOM4 "/uif_config.json", F_OK));

    /* (3) System 3.5 game */
    assert(!mods_game(SYS35, HUB_XSYSTEM35));
    assert(hub_game_init(&game, HUB_XSYSTEM35, "Sys35"));
    assert(!mods_apply(".", &game, MODS_ARCHIVE, NULL, NULL, "empty-sys35.zip", &cb, error));
    expect(SYS35 "/GameSA.ALD", "sys35-vanilla");
    assert(mods_apply(".", &game, MODS_ARCHIVE, NULL, NULL, "sys35-mod.zip", &cb, error));
    expect(SYS35 "/GameSA.ALD", "sys35-modded");
    expect(SYS35 "/GameGA.ALD", "sys35-ga");
    expect(SYS35 "/.xsys35rc", "font_device: tt\n");
    assert(access(SYS35 "/SaveData", F_OK));
    assert(mods_installed(SYS35, MODS_ARCHIVE, &state) && state.installed &&
           !strcmp(state.version, "sys35-mod.zip"));
    assert(mods_apply(".", &game, MODS_ARCHIVE, NULL, NULL, NULL, &cb, error));
    expect(SYS35 "/GameSA.ALD", "sys35-vanilla");
    assert(access(SYS35 "/GameGA.ALD", F_OK) && access(SYS35 "/.xsys35rc", F_OK));

    /* (4) System 1-3 game + (5) .tar.gz + System 3 save .dat filtering */
    assert(!mods_game(SYS3, HUB_SYSTEM3));
    assert(hub_game_init(&game, HUB_SYSTEM3, "Sys3"));
    assert(!mods_apply(".", &game, MODS_ARCHIVE, NULL, NULL, "bad-sys3.zip", &cb, error));
    expect_disk_byte(SYS3 "/ADISK.DAT", 'V');
    assert(mods_apply(".", &game, MODS_ARCHIVE, NULL, NULL, "sys3-mod.tar.gz", &cb, error));
    expect_disk_byte(SYS3 "/ADISK.DAT", 'M');
    expect(SYS3 "/ACG.DAT", "acg-modded");
    expect(SYS3 "/AMUS.DAT", "amus-added");
    assert(access(SYS3 "/ASLEEP.DAT", F_OK) && access(SYS3 "/ASLEEP_A.DAT", F_OK) &&
           access(SYS3 "/PSLEEP.DAT", F_OK) && access(SYS3 "/MSGSKIP.DAT", F_OK) &&
           access(SYS3 "/KEYFILE.DAT", F_OK) && access(SYS3 "/KEY0104.DAT", F_OK));
    assert(mods_installed(SYS3, MODS_ARCHIVE, &state) && state.installed &&
           !strcmp(state.version, "sys3-mod.tar.gz"));
    assert(mods_apply(".", &game, MODS_ARCHIVE, NULL, NULL, NULL, &cb, error));
    expect_disk_byte(SYS3 "/ADISK.DAT", 'V');
    expect(SYS3 "/ACG.DAT", "acg-vanilla");
    assert(access(SYS3 "/AMUS.DAT", F_OK));

    free(catalog.rows);
    free(uncensored.rows);
}
""",
                text=True, check=True,
            )
            subprocess.run([str(work / "test")], cwd=work, check=True)

    def test_selective_overlay_inode_rollback_crash_and_mod_switch(self):
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp)
            game_dir = work / "xsystem4/games/My copy"
            game_dir.mkdir(parents=True)
            (game_dir / "Rance10.ain").write_bytes(b"vanilla-ain")
            (game_dir / "AliceStart.ini").write_bytes(b"vanilla-ini")
            (game_dir / "Other.dat").write_bytes(b"vanilla-other")
            (game_dir / "BigCG.afa").write_bytes(b"G" * (512 * 1024))

            evenicle_dir = work / "xsystem4/games/Evenicle"
            evenicle_dir.mkdir(parents=True)
            (evenicle_dir / "Evenicle.ain").write_bytes(b"ev-vanilla")

            fixtures = {
                "mod1.zip": {
                    "Rance10.ain": b"mod1-ain",
                    "AliceStart.ini": b"mod1-ini",
                    "mod1_only/a.txt": b"m1-only",
                    "shared_new.txt": b"m1-shared",
                },
                "mod2.zip": {
                    "Rance10.ain": b"mod2-ain",
                    "Other.dat": b"mod2-other",
                    "shared_new.txt": b"m2-shared",
                    "mod2_only/b.txt": b"m2-only",
                },
                "spinoff.zip": {
                    "Evenicle.ain": b"ev-mod",
                    "EvenicleGaiden.ain": b"spinoff-marker",
                },
                "symlink_replace.zip": {
                    "Rance10.ain": b"evil-ain",
                    "data/file.dat": b"evil-mod",
                },
                "symlink_add.zip": {
                    "Rance10.ain": b"evil-ain",
                    "data/new.dat": b"evil-add",
                },
            }
            for archive, entries in fixtures.items():
                with zipfile.ZipFile(work / archive, "w", compression=zipfile.ZIP_DEFLATED) as f:
                    for name, content in entries.items():
                        f.writestr(name, content)

            subprocess.run(
                ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                 "-I", str(HUB), "-I", str(ENGINE / "include"),
                 *(str(HUB / f"{s}.c") for s in (
                     "model", "fs_util", "install_transaction", "mods_catalog", "mods_install",
                     "local_import", "import_zip", "import_iso", "import_fdi")),
                 str(ENGINE / "src/cJSON.c"), "-x", "c", "-", "-o", str(work / "test_overlay"),
                 "-larchive", "-lz", "-Wl,--wrap=rename", "-Wl,--wrap=fopen"],
                input=r"""
#include "mods.h"
#include "install_transaction.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define GAME "xsystem4/games/My copy"
#define EVENICLE "xsystem4/games/Evenicle"
#define WORK "./xsystem4/.install-v1/My copy"

static int stage_rename_count;
static int fail_on_stage_rename;
static int crash_on_stage_rename;
static int crash_on_any_target_rename;
static int any_target_rename_count;
static int big_cg_opens;
static bool track_big_cg;

int __real_rename(const char *, const char *);
int __wrap_rename(const char *from, const char *to)
{
    if (strstr(from, "/stage/") && !strncmp(to, "./" GAME "/", sizeof("./" GAME "/") - 1)) {
        ++stage_rename_count;
        if (crash_on_stage_rename && stage_rename_count == crash_on_stage_rename)
            _exit(42);
        if (fail_on_stage_rename && stage_rename_count == fail_on_stage_rename) {
            errno = EIO;
            return -1;
        }
    }
    if (crash_on_any_target_rename &&
        (!strncmp(from, "./" GAME "/", sizeof("./" GAME "/") - 1) ||
         !strncmp(to, "./" GAME "/", sizeof("./" GAME "/") - 1))) {
        ++any_target_rename_count;
        if (any_target_rename_count == crash_on_any_target_rename)
            _exit(43);
    }
    return __real_rename(from, to);
}

FILE *__real_fopen(const char *, const char *);
FILE *__wrap_fopen(const char *path, const char *mode)
{
    if (track_big_cg && path && strstr(path, "BigCG.afa"))
        ++big_cg_opens;
    if (track_big_cg && path && strstr(path, ".install-v1") && strstr(path, "BigCG.afa"))
        assert(false);
    return __real_fopen(path, mode);
}

static ino_t inode_of(const char *path)
{
    struct stat st;
    assert(!lstat(path, &st) && S_ISREG(st.st_mode));
    return st.st_ino;
}

static void expect(const char *path, const char *value)
{
    char bytes[64] = {0};
    FILE *f = __real_fopen(path, "rb");
    assert(f && fread(bytes, 1, sizeof(bytes) - 1, f) == strlen(value) && !fclose(f));
    assert(!strcmp(bytes, value));
}

static bool ok_verify(const char *dir, void *ctx)
{
    (void)dir;
    (void)ctx;
    return true;
}

int main(void)
{
    HubGame game, ev;
    assert(hub_game_init(&game, HUB_XSYSTEM4, "My copy"));
    assert(hub_game_init(&ev, HUB_XSYSTEM4, "Evenicle"));
    ModsCallbacks cb = {0};
    char error[160];

    ino_t big_ino = inode_of(GAME "/BigCG.afa");
    ino_t ain_ino = inode_of(GAME "/Rance10.ain");
    ino_t ini_ino = inode_of(GAME "/AliceStart.ini");
    ino_t other_ino = inode_of(GAME "/Other.dat");
    ino_t ev_ino = inode_of(EVENICLE "/Evenicle.ain");

    /* 0. Spinoff marker injection rejected by mods_game_virtual before touching target */
    assert(!mods_apply(".", &ev, MODS_TRANSLATION, NULL, NULL, "spinoff.zip", &cb, error));
    expect(EVENICLE "/Evenicle.ain", "ev-vanilla");
    assert(inode_of(EVENICLE "/Evenicle.ain") == ev_ino);
    assert(access(EVENICLE "/EvenicleGaiden.ain", F_OK) != 0);
    assert(access(EVENICLE "/Evenicle.ain.vanilla.bak", F_OK) != 0);

    /* 1. Mid-publish EIO failure on 2nd file rename rolls back 1st file cleanly */
    track_big_cg = true;
    stage_rename_count = 0;
    fail_on_stage_rename = 2;
    assert(!mods_apply(".", &game, MODS_ARCHIVE, NULL, NULL, "mod1.zip", &cb, error));
    assert(stage_rename_count == 2);
    fail_on_stage_rename = 0;
    assert(big_cg_opens == 0);
    expect(GAME "/Rance10.ain", "vanilla-ain");
    expect(GAME "/AliceStart.ini", "vanilla-ini");
    assert(inode_of(GAME "/Rance10.ain") == ain_ino);
    assert(inode_of(GAME "/AliceStart.ini") == ini_ino);
    assert(inode_of(GAME "/BigCG.afa") == big_ino);
    assert(access(GAME "/Rance10.ain.vanilla.bak", F_OK) != 0);
    assert(access(GAME "/AliceStart.ini.vanilla.bak", F_OK) != 0);
    assert(access(GAME "/mod1_only", F_OK) != 0);
    assert(access(GAME "/shared_new.txt", F_OK) != 0);
    assert(access(GAME "/.hub-mod-v1.json", F_OK) != 0);
    assert(access(WORK, F_OK) != 0);

    /* 2. fork() + _exit() mid-publish crash on install recovered cleanly by hub_install_recover(".") */
    pid_t child = fork();
    assert(child >= 0);
    if (child == 0) {
        stage_rename_count = 0;
        crash_on_stage_rename = 2;
        mods_apply(".", &game, MODS_ARCHIVE, NULL, NULL, "mod1.zip", &cb, error);
        _exit(99);
    }
    int status = 0;
    assert(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 42);
    /* Verify crash actually happened mid-publish with overlay-journal still present */
    assert(access(WORK "/overlay-journal", F_OK) == 0);
    assert(hub_install_pending(".", &game));
    assert(hub_install_recover("."));
    assert(access(WORK, F_OK) != 0);
    expect(GAME "/Rance10.ain", "vanilla-ain");
    expect(GAME "/AliceStart.ini", "vanilla-ini");
    assert(inode_of(GAME "/Rance10.ain") == ain_ino);
    assert(inode_of(GAME "/AliceStart.ini") == ini_ino);
    assert(inode_of(GAME "/BigCG.afa") == big_ino);
    assert(access(GAME "/Rance10.ain.vanilla.bak", F_OK) != 0);
    assert(access(GAME "/mod1_only", F_OK) != 0);
    assert(access(GAME "/.hub-mod-v1.json", F_OK) != 0);

    /* 3. Install Mod1; untouched BigCG.afa keeps exact st_ino and is never opened/copied */
    assert(mods_apply(".", &game, MODS_ARCHIVE, NULL, NULL, "mod1.zip", &cb, error));
    assert(big_cg_opens == 0);
    assert(inode_of(GAME "/BigCG.afa") == big_ino);
    expect(GAME "/Rance10.ain", "mod1-ain");
    expect(GAME "/Rance10.ain.vanilla.bak", "vanilla-ain");
    assert(inode_of(GAME "/Rance10.ain.vanilla.bak") == ain_ino);
    expect(GAME "/AliceStart.ini", "mod1-ini");
    expect(GAME "/AliceStart.ini.vanilla.bak", "vanilla-ini");
    assert(inode_of(GAME "/AliceStart.ini.vanilla.bak") == ini_ino);
    expect(GAME "/mod1_only/a.txt", "m1-only");
    expect(GAME "/shared_new.txt", "m1-shared");
    assert(access(GAME "/shared_new.txt.vanilla.bak", F_OK) != 0);

    /* 4. fork() + _exit() mid-publish crash while replacing Mod1 -> Mod2 recovers back to Mod1 */
    child = fork();
    assert(child >= 0);
    if (child == 0) {
        any_target_rename_count = 0;
        crash_on_any_target_rename = 5;
        mods_apply(".", &game, MODS_ARCHIVE, NULL, NULL, "mod2.zip", &cb, error);
        _exit(99);
    }
    assert(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 43);
    assert(access(WORK "/overlay-journal", F_OK) == 0);
    assert(hub_install_recover("."));
    assert(access(WORK, F_OK) != 0);
    expect(GAME "/Rance10.ain", "mod1-ain");
    expect(GAME "/Rance10.ain.vanilla.bak", "vanilla-ain");
    assert(inode_of(GAME "/Rance10.ain.vanilla.bak") == ain_ino);
    expect(GAME "/AliceStart.ini", "mod1-ini");
    expect(GAME "/AliceStart.ini.vanilla.bak", "vanilla-ini");
    expect(GAME "/Other.dat", "vanilla-other");
    assert(inode_of(GAME "/Other.dat") == other_ino);
    assert(access(GAME "/Other.dat.vanilla.bak", F_OK) != 0);
    expect(GAME "/mod1_only/a.txt", "m1-only");
    expect(GAME "/shared_new.txt", "m1-shared");
    assert(access(GAME "/mod2_only", F_OK) != 0);

    /* 5. Replace Mod1 with Mod2 cleanly */
    assert(mods_apply(".", &game, MODS_ARCHIVE, NULL, NULL, "mod2.zip", &cb, error));
    assert(big_cg_opens == 0);
    assert(inode_of(GAME "/BigCG.afa") == big_ino);
    expect(GAME "/Rance10.ain", "mod2-ain");
    expect(GAME "/Rance10.ain.vanilla.bak", "vanilla-ain");
    assert(inode_of(GAME "/Rance10.ain.vanilla.bak") == ain_ino);
    expect(GAME "/AliceStart.ini", "vanilla-ini");
    assert(inode_of(GAME "/AliceStart.ini") == ini_ino);
    assert(access(GAME "/AliceStart.ini.vanilla.bak", F_OK) != 0);
    assert(access(GAME "/mod1_only/a.txt", F_OK) != 0);
    assert(access(GAME "/mod1_only", F_OK) != 0);
    expect(GAME "/shared_new.txt", "m2-shared");
    assert(access(GAME "/shared_new.txt.vanilla.bak", F_OK) != 0);
    expect(GAME "/Other.dat", "mod2-other");
    expect(GAME "/Other.dat.vanilla.bak", "vanilla-other");
    assert(inode_of(GAME "/Other.dat.vanilla.bak") == other_ino);
    expect(GAME "/mod2_only/b.txt", "m2-only");

    /* 6. fork() + _exit() mid-uninstall crash recovers back to Mod2 */
    child = fork();
    assert(child >= 0);
    if (child == 0) {
        any_target_rename_count = 0;
        crash_on_any_target_rename = 3;
        mods_apply(".", &game, MODS_ARCHIVE, NULL, NULL, NULL, &cb, error);
        _exit(99);
    }
    assert(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 43);
    assert(access(WORK "/overlay-journal", F_OK) == 0);
    assert(hub_install_recover("."));
    expect(GAME "/Rance10.ain", "mod2-ain");
    expect(GAME "/Rance10.ain.vanilla.bak", "vanilla-ain");
    expect(GAME "/Other.dat", "mod2-other");
    expect(GAME "/Other.dat.vanilla.bak", "vanilla-other");
    expect(GAME "/mod2_only/b.txt", "m2-only");
    expect(GAME "/shared_new.txt", "m2-shared");

    /* 7. Clean uninstall of Mod2 restores exact vanilla files & inodes, BigCG.afa still untouched */
    assert(mods_apply(".", &game, MODS_ARCHIVE, NULL, NULL, NULL, &cb, error));
    assert(big_cg_opens == 0);
    assert(inode_of(GAME "/BigCG.afa") == big_ino);
    expect(GAME "/Rance10.ain", "vanilla-ain");
    assert(inode_of(GAME "/Rance10.ain") == ain_ino);
    expect(GAME "/AliceStart.ini", "vanilla-ini");
    assert(inode_of(GAME "/AliceStart.ini") == ini_ino);
    expect(GAME "/Other.dat", "vanilla-other");
    assert(inode_of(GAME "/Other.dat") == other_ino);
    assert(access(GAME "/Rance10.ain.vanilla.bak", F_OK) != 0);
    assert(access(GAME "/Other.dat.vanilla.bak", F_OK) != 0);
    assert(access(GAME "/shared_new.txt", F_OK) != 0);
    assert(access(GAME "/mod2_only", F_OK) != 0);
    assert(access(GAME "/.hub-mod-v1.json", F_OK) != 0);

    /* 8. Symlink directory ancestor inside game dir must be rejected before mutating outside files */
    assert(mkdir("outside_dir", 0755) == 0);
    {
        FILE *of = __real_fopen("outside_dir/file.dat", "wb");
        assert(of && fputs("outside-secret", of) >= 0 && fclose(of) == 0);
    }
    assert(symlink("../../../outside_dir", GAME "/data") == 0);
    assert(!mods_apply(".", &game, MODS_ARCHIVE, NULL, NULL, "symlink_replace.zip", &cb, error));
    expect(GAME "/Rance10.ain", "vanilla-ain");
    expect("outside_dir/file.dat", "outside-secret");
    assert(access("outside_dir/file.dat.vanilla.bak", F_OK) != 0);
    assert(access(GAME "/.hub-mod-v1.json", F_OK) != 0);

    assert(!mods_apply(".", &game, MODS_ARCHIVE, NULL, NULL, "symlink_add.zip", &cb, error));
    expect(GAME "/Rance10.ain", "vanilla-ain");
    assert(access("outside_dir/new.dat", F_OK) != 0);
    assert(access(GAME "/.hub-mod-v1.json", F_OK) != 0);

    /* Also exercise hub_install_overlay_commit directly to prove transaction layer rejects symlink ancestors */
    {
        HubInstallTransaction *tx = hub_install_begin(".", &game);
        assert(tx != NULL);
        char staged[HUB_PATH_SIZE];
        assert(hub_install_stage_file(tx, "data/file.dat", staged));
        FILE *sf = __real_fopen(staged, "wb");
        assert(sf && fputs("evil-direct", sf) >= 0 && fclose(sf) == 0);
        assert(hub_install_verify_overlay(tx, ok_verify, NULL));
        HubOverlayOp op = {HUB_OVERLAY_BACKUP_REPLACE, "data/file.dat", true};
        assert(!hub_install_overlay_commit(tx, &op, 1));
        assert(errno == ELOOP);
        assert(hub_install_rollback(tx));
        expect("outside_dir/file.dat", "outside-secret");
        assert(access("outside_dir/file.dat.vanilla.bak", F_OK) != 0);
    }
    {
        HubInstallTransaction *tx = hub_install_begin(".", &game);
        assert(tx != NULL);
        char staged[HUB_PATH_SIZE];
        assert(hub_install_stage_file(tx, "data/new.dat", staged));
        FILE *sf = __real_fopen(staged, "wb");
        assert(sf && fputs("evil-add-direct", sf) >= 0 && fclose(sf) == 0);
        assert(hub_install_verify_overlay(tx, ok_verify, NULL));
        HubOverlayOp op = {HUB_OVERLAY_ADD, "data/new.dat", false};
        assert(!hub_install_overlay_commit(tx, &op, 1));
        assert(errno == ELOOP);
        assert(hub_install_rollback(tx));
        assert(access("outside_dir/new.dat", F_OK) != 0);
    }
    assert(unlink(GAME "/data") == 0);
    return 0;
}
""",
                text=True, check=True,
            )
            subprocess.run([str(work / "test_overlay")], cwd=work, check=True)

    def test_mods_screen_local_only_and_catalog_gating(self):
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp)
            r10 = work / "xsystem4/games/Rance10"
            r10.mkdir(parents=True)
            (r10 / "Rance10.ain").write_bytes(b"r10-vanilla")
            dohna = work / "xsystem4/games/Dohna"
            dohna.mkdir()
            (dohna / "dohnadohna.ain").write_bytes(b"dohna-vanilla")
            sys3 = work / "system3/games/Sys3"
            sys3.mkdir(parents=True)
            (sys3 / "ADISK.DAT").write_bytes(bytes([2, 0, 5, 0]) + b"V" * 2044)
            (sys3 / "ACG.DAT").write_bytes(b"acg-vanilla")
            mod_zip = work / "sys3-patch.zip"
            with zipfile.ZipFile(mod_zip, "w", compression=zipfile.ZIP_DEFLATED) as zf:
                zf.writestr("Patch/ACG.DAT", b"acg-modded")
            subprocess.run(
                ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-DALICEHUB_LINUX",
                 "-I", str(HUB), "-I", str(ENGINE / "include"),
                 *(str(HUB / f"{s}.c") for s in (
                     "model", "fs_util", "install_transaction", "mods_catalog", "mods_install",
                     "mods_screen", "local_import", "import_zip", "import_iso", "import_fdi")),
                 str(ENGINE / "src/cJSON.c"), "-x", "c", "-", "-o", str(work / "test_screen"),
                 "-larchive", "-lz", "-lpthread"],
                input=r"""
#include "mods.h"
#include "online_download.h"
#include "platform.h"
#include <assert.h>
#include <string.h>
#include <unistd.h>

void hub_register_mods(HubApp *);

static char g_root[HUB_PATH_SIZE];
static char g_prompt_path[HUB_PATH_SIZE];
static const HubScreen *g_screens[8];
static size_t g_screen_count;
static const HubActionEntry *g_action;
static char g_pushed[64];
static int g_pops, g_invalidations, g_online_fetches, g_prompts;
static bool g_online_enabled;
static size_t g_last_count;
static char g_last_titles[4][128];

const char *hub_root(void) { return g_root; }
uint64_t hub_monotonic_ns(void) { static uint64_t t; return t += UINT64_C(200000000); }
bool hub_progress_publish(const HubProgress *p) { (void)p; return true; }
size_t hub_progress_snapshot(HubProgress *p, size_t c) { (void)p; (void)c; return 0; }
void hub_progress_remove(const char *id) { (void)id; }
void hub_notify_redraw(void) {}
bool hub_socket_acquire(void) { return true; }
void hub_socket_release(void) {}
bool hub_https_ready(void) { return true; }
bool hub_online_access_enabled(void) { return g_online_enabled; }
bool hub_online_worker_busy(void) { return false; }
void hub_exit_lock(void) {}
void hub_exit_unlock(void) {}
void hub_lifecycle_register(HubLifecycleNode *n, HubLifecycleCallback cb, void *ctx) { (void)n; (void)cb; (void)ctx; }
void hub_lifecycle_unregister(HubLifecycleNode *n) { (void)n; }
void hub_toast(HubApp *a, const char *m) { (void)a; (void)m; }
void hub_dialog(HubApp *a, const char *t, const char *d) { (void)a; (void)t; (void)d; }
bool hub_pop(HubApp *a) { (void)a; ++g_pops; return true; }
bool hub_push(HubApp *a, const char *id, const HubGame *g) {
    (void)a; (void)g;
    snprintf(g_pushed, sizeof(g_pushed), "%s", id);
    return true;
}
bool hub_refresh_library(HubApp *a) { (void)a; return true; }
void hub_details_invalidate(void) { ++g_invalidations; }
void hub_heading(HubApp *a, const char *t, const char *s) { (void)a; (void)t; (void)s; }
void hub_empty(HubApp *a, const char *t, const char *d) { (void)a; (void)t; (void)d; }
void hub_hints_extra(HubApp *a, const char *c, const char *b, const char *act, const char *sec, bool p) {
    (void)a; (void)c; (void)b; (void)act; (void)sec; (void)p;
}
void hub_list(HubApp *a, size_t count, size_t focus, HubItems fn, const void *data) {
    (void)a; (void)focus;
    g_last_count = count;
    memset(g_last_titles, 0, sizeof(g_last_titles));
    for (size_t i = 0; i < count && i < 4; ++i) {
        HubItem it = fn(data, i);
        snprintf(g_last_titles[i], sizeof(g_last_titles[i]), "%s", it.title ? it.title : "");
    }
}
bool hub_move_focus(size_t *f, size_t count, size_t cols, size_t page, HubInput in) {
    (void)cols; (void)page;
    if (!count) return false;
    if (in == HUB_DOWN && *f + 1 < count) { ++*f; return true; }
    if (in == HUB_UP && *f > 0) { --*f; return true; }
    return false;
}
const char *hub_storage_label(void) { return "storage"; }
const char *hub_browse_root(void) { return "/"; }
bool hub_is_absolute_browse_path(const char *p) { return p && p[0] == '/'; }
bool hub_set_clipboard_text(const char *t) { (void)t; return false; }
bool hub_text_prompt(HubApp *a, const char *h, const char *g, const char *init, bool num, char *out, size_t cap) {
    (void)a; (void)h; (void)g; (void)init; (void)num;
    ++g_prompts;
    snprintf(out, cap, "%s", g_prompt_path);
    return true;
}
bool hub_register_screen(HubApp *a, const HubScreen *s) {
    (void)a;
    g_screens[g_screen_count++] = s;
    return true;
}
bool hub_register_action(HubApp *a, HubActionGroup g, const HubActionEntry *e) {
    (void)a; (void)g;
    g_action = e;
    return true;
}
bool online_fetch_json(const char *id, const char *rel, size_t limit, char **out, OnlineTransfer *t) {
    (void)id; (void)rel; (void)limit; (void)out; (void)t;
    ++g_online_fetches;
    return false;
}
bool online_fetch_verified_to(const char *id, const OnlineEntry *e, const char *dest, OnlineTransfer *t) {
    (void)id; (void)e; (void)dest; (void)t;
    ++g_online_fetches;
    return false;
}
void online_transfer_cleanup(OnlineTransfer *t) {
    (void)t;
}

static const HubScreen *find_screen(const char *id) {
    for (size_t i = 0; i < g_screen_count; ++i)
        if (!strcmp(g_screens[i]->id, id)) return g_screens[i];
    assert(false);
    return NULL;
}

int main(int argc, char **argv)
{
    assert(argc == 3);
    hub_language_apply(HUB_LANG_EN, 0);
    snprintf(g_root, sizeof(g_root), "%s", argv[1]);
    snprintf(g_prompt_path, sizeof(g_prompt_path), "%s", argv[2]);
    hub_register_mods(NULL);
    const HubScreen *cats = find_screen("mods.categories");
    const HubScreen *rels = find_screen("mods.releases");
    const HubScreen *conf = find_screen("mods.confirm");

    HubGame r10, dohna, sys3;
    assert(hub_game_init(&r10, HUB_XSYSTEM4, "Rance10"));
    assert(hub_game_init(&dohna, HUB_XSYSTEM4, "Dohna"));
    assert(hub_game_init(&sys3, HUB_SYSTEM3, "Sys3"));
    assert(!g_action->available(NULL));
    assert(g_action->available(&r10));
    assert(g_action->available(&dohna));
    assert(g_action->available(&sys3));

    /* Rance 10: includes dedicated MOD UID Manager row on mods.categories */
    size_t r10_focus = (size_t)-1;
    cats->draw(NULL, &r10_focus, &r10);
    assert(g_last_count == 3);
    assert(!strcmp(g_last_titles[2], "MOD UID Manager"));
    r10_focus = 2;
    g_pushed[0] = 0;
    assert(cats->input(NULL, &r10_focus, &r10, HUB_CONFIRM) && !strcmp(g_pushed, "mods.uid"));

    /* Dohna Dohna: 2 categories -> row 0 = Mods (local-only), row 1 = Uncensored (online) */
    size_t focus = (size_t)-1;
    cats->draw(NULL, &focus, &dohna);
    assert(g_last_count == 2);
    assert(!strcmp(g_last_titles[0], "Mods and patches"));
    assert(!strcmp(g_last_titles[1], "Uncensored CG patch"));

    /* Enter row 0 (local-only MODs on Dohna) */
    g_online_enabled = false;
    assert(cats->input(NULL, &focus, &dohna, HUB_CONFIRM) && !strcmp(g_pushed, "mods.releases"));
    size_t rfocus = 0;
    rels->draw(NULL, &rfocus, &dohna);
    assert(g_last_count == 1 && !strcmp(g_last_titles[0], "Install local archive"));
    g_pushed[0] = 0;
    assert(rels->input(NULL, &rfocus, &dohna, HUB_CONFIRM));
    assert(!strcmp(g_pushed, "mods.confirm") && g_prompts == 1 && g_online_fetches == 0);

    /* Enter row 1 (online Uncensored on Dohna) -> prompts online.access when disabled */
    focus = 1;
    assert(cats->input(NULL, &focus, &dohna, HUB_CONFIRM) && !strcmp(g_pushed, "mods.releases"));
    rfocus = 0;
    rels->draw(NULL, &rfocus, &dohna);
    assert(g_last_count == 1 && !strcmp(g_last_titles[0], "Enable online access"));
    g_pushed[0] = 0;
    assert(rels->input(NULL, &rfocus, &dohna, HUB_CONFIRM) && !strcmp(g_pushed, "online.access"));

    /* System 3 game: 1 category (local-only MODs), full local install + details invalidate + remove row */
    focus = (size_t)-1;
    cats->draw(NULL, &focus, &sys3);
    assert(g_last_count == 1 && !strcmp(g_last_titles[0], "Mods and patches"));
    assert(cats->input(NULL, &focus, &sys3, HUB_CONFIRM));
    rfocus = 0;
    rels->draw(NULL, &rfocus, &sys3);
    assert(g_last_count == 1 && !strcmp(g_last_titles[0], "Install local archive"));
    assert(rels->input(NULL, &rfocus, &sys3, HUB_CONFIRM) && !strcmp(g_pushed, "mods.confirm"));
    size_t cfocus = 0;
    assert(conf->input(NULL, &cfocus, &sys3, HUB_CONFIRM));
    for (int tries = 0; tries < 200 && g_pops == 0; ++tries) {
        conf->draw(NULL, &cfocus, &sys3);
        usleep(10000);
    }
    assert(g_pops == 1 && g_invalidations == 1);

    /* Now installed -> 2 rows: Install local archive + Remove and restore original */
    rfocus = 0;
    rels->draw(NULL, &rfocus, &sys3);
    assert(g_last_count == 2);
    assert(!strcmp(g_last_titles[0], "Install local archive"));
    assert(!strcmp(g_last_titles[1], "Remove and restore original"));
    assert(rels->input(NULL, &rfocus, &sys3, HUB_DOWN) && rfocus == 1);
    g_pushed[0] = 0;
    assert(rels->input(NULL, &rfocus, &sys3, HUB_CONFIRM) && !strcmp(g_pushed, "mods.confirm"));
    assert(conf->input(NULL, &cfocus, &sys3, HUB_CONFIRM));
    for (int tries = 0; tries < 200 && g_pops == 1; ++tries) {
        conf->draw(NULL, &cfocus, &sys3);
        usleep(10000);
    }
    assert(g_pops == 2 && g_invalidations == 2 && g_online_fetches == 0);
    rels->draw(NULL, &rfocus, &sys3);
    assert(g_last_count == 1 && !strcmp(g_last_titles[0], "Install local archive"));
    return 0;
}
""",
                text=True, check=True,
            )
            subprocess.run([str(work / "test_screen"), str(work), str(mod_zip)], check=True)

    def test_single_pass_solid_archive_extraction_and_wrapper_detection(self):
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp)
            game_dir = work / "xsystem4/games/Rance10"
            game_dir.mkdir(parents=True)
            (game_dir / "Rance10.ain").write_bytes(b"vanilla-ain")
            (game_dir / "AliceStart.ini").write_bytes(b"vanilla-ini")

            def write_tar(path, mode, items):
                with tarfile.open(path, mode) as tf:
                    for name, content in items:
                        if isinstance(content, tuple) and content[0] == "symlink":
                            info = tarfile.TarInfo(name=name)
                            info.type = tarfile.SYMTYPE
                            info.linkname = content[1]
                            tf.addfile(info)
                        else:
                            info = tarfile.TarInfo(name=name)
                            info.size = len(content)
                            tf.addfile(info, io.BytesIO(content))

            big_patch = bytes((i * 37 + 11) & 0xFF for i in range(300 * 1024))
            write_tar(work / "solid-mod.tar.gz", "w:gz", [
                ("Release_v1/Rance10.ain", b"single-pass-ain"),
                ("Release_v1/Data/Patch.afa", big_patch),
                ("Release_v1/cg/title.bmp", b"bmp-data"),
                ("Release_v1/SaveData/ignored.asd", b"must-skip"),
            ])
            write_tar(work / "sound-pack.tar.xz", "w:xz", [
                ("SoundPack/bgm/track01.ogg", b"ogg-payload"),
                ("SoundPack/readme.txt", b"readme-payload"),
            ])
            write_tar(work / "symlink.tar.gz", "w:gz", [
                ("Wrapper/Rance10.ain", b"evil-ain"),
                ("Wrapper/evil_link", ("symlink", "/etc/passwd")),
            ])
            write_tar(work / "dup.tar.gz", "w:gz", [
                ("Wrapper/Rance10.ain", b"first-version"),
                ("Wrapper/Rance10.ain", b"second-version"),
            ])

            subprocess.run(
                ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                 "-I", str(HUB), "-I", str(ENGINE / "include"),
                 *(str(HUB / f"{s}.c") for s in (
                     "model", "fs_util", "install_transaction", "mods_catalog", "mods_install",
                     "local_import", "import_zip", "import_iso", "import_fdi")),
                 str(ENGINE / "src/cJSON.c"), "-x", "c", "-", "-o", str(work / "test_single_pass"),
                 "-larchive", "-lz",
                 "-Wl,--wrap=archive_read_open_filename",
                 "-Wl,--wrap=setvbuf"],
                input=r"""
#include "mods.h"
#include <archive.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define GAME "xsystem4/games/Rance10"

static int g_archive_opens;
static int g_setvbuf_256k;

int __real_archive_read_open_filename(struct archive *, const char *, size_t);
int __wrap_archive_read_open_filename(struct archive *a, const char *filename, size_t block_size)
{
    ++g_archive_opens;
    return __real_archive_read_open_filename(a, filename, block_size);
}

int __real_setvbuf(FILE *, char *, int, size_t);
int __wrap_setvbuf(FILE *stream, char *buf, int mode, size_t size)
{
    if (buf && mode == _IOFBF && size == 256 * 1024)
        ++g_setvbuf_256k;
    return __real_setvbuf(stream, buf, mode, size);
}

static void expect(const char *path, const char *value)
{
    char bytes[64] = {0};
    FILE *f = fopen(path, "rb");
    assert(f && fread(bytes, 1, sizeof(bytes) - 1, f) == strlen(value) && !fclose(f));
    assert(!strcmp(bytes, value));
}

int main(void)
{
    HubGame game;
    assert(hub_game_init(&game, HUB_XSYSTEM4, "Rance10"));
    ModsCallbacks cb = {0};
    char error[160];

    /* 1. .tar.gz with wrapper directory + large payload: strictly 1 open pass + 256KB setvbuf */
    g_archive_opens = 0;
    g_setvbuf_256k = 0;
    assert(mods_apply(".", &game, MODS_ARCHIVE, NULL, NULL, "solid-mod.tar.gz", &cb, error));
    assert(g_archive_opens == 1);
    assert(g_setvbuf_256k >= 3);
    expect(GAME "/Rance10.ain", "single-pass-ain");
    expect(GAME "/cg/title.bmp", "bmp-data");
    struct stat st;
    assert(!stat(GAME "/Data/Patch.afa", &st) && st.st_size == 300 * 1024);
    assert(access(GAME "/Release_v1", F_OK) != 0);
    assert(access(GAME "/SaveData", F_OK) != 0);
    assert(access("xsystem4/.install-v1/Rance10", F_OK) != 0);

    /* Restore vanilla */
    assert(mods_apply(".", &game, MODS_ARCHIVE, NULL, NULL, NULL, &cb, error));
    expect(GAME "/Rance10.ain", "vanilla-ain");

    /* 2. .tar.xz solid archive with non-asset wrapper directory: strictly 1 open pass */
    g_archive_opens = 0;
    g_setvbuf_256k = 0;
    assert(mods_apply(".", &game, MODS_ARCHIVE, NULL, NULL, "sound-pack.tar.xz", &cb, error));
    assert(g_archive_opens == 1);
    assert(g_setvbuf_256k >= 2);
    expect(GAME "/bgm/track01.ogg", "ogg-payload");
    expect(GAME "/readme.txt", "readme-payload");
    assert(access(GAME "/SoundPack", F_OK) != 0);
    assert(mods_apply(".", &game, MODS_ARCHIVE, NULL, NULL, NULL, &cb, error));

    /* 3. Symlink entry in archive must be rejected in single-pass mode without touching game */
    g_archive_opens = 0;
    assert(!mods_apply(".", &game, MODS_ARCHIVE, NULL, NULL, "symlink.tar.gz", &cb, error));
    assert(g_archive_opens == 1);
    expect(GAME "/Rance10.ain", "vanilla-ain");
    assert(access(GAME "/evil_link", F_OK) != 0);
    assert(access("xsystem4/.install-v1/Rance10", F_OK) != 0);

    /* 4. Duplicate archive entries preserve archive order (last entry wins) in single pass */
    g_archive_opens = 0;
    assert(mods_apply(".", &game, MODS_ARCHIVE, NULL, NULL, "dup.tar.gz", &cb, error));
    assert(g_archive_opens == 1);
    expect(GAME "/Rance10.ain", "second-version");
    assert(mods_apply(".", &game, MODS_ARCHIVE, NULL, NULL, NULL, &cb, error));
    expect(GAME "/Rance10.ain", "vanilla-ain");

    puts("SINGLE_PASS_MOD_ARCHIVE_OK");
    return 0;
}
""",
                text=True, check=True,
            )
            res = subprocess.run([str(work / "test_single_pass")], cwd=work, check=True, capture_output=True, text=True)
            self.assertIn("SINGLE_PASS_MOD_ARCHIVE_OK", res.stdout)
            self.assertEqual((game_dir / "Rance10.ain").read_bytes(), b"vanilla-ain")
