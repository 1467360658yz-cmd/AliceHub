from pathlib import Path
import subprocess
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
    char bytes[32] = {0};
    FILE *f = fopen(path, "rb");
    assert(f && fread(bytes, 1, sizeof(bytes) - 1, f) == strlen(value) && !fclose(f));
    assert(!strcmp(bytes, value));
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
    assert(!mods_game(GAME, HUB_SYSTEM3));
    assert(!strcmp(mods_game(EVENICLE, HUB_XSYSTEM4)->id, "evenicle2"));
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
