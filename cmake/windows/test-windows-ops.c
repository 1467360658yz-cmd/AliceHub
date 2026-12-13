#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "fs_util.h"
#include "hub_win32_compat.h"
#include "install_transaction.h"
#include "local_import.h"
#include "model.h"
#include "online_install.h"
#include "update_check.h"

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <windows.h>
#include <shellapi.h>
#include <winioctl.h>

_Static_assert(sizeof(off_t) == 8, "off_t must be 64-bit on Windows");
_Static_assert(sizeof(((struct stat *)0)->st_size) == 8, "struct stat.st_size must be 64-bit on Windows");

static int failures = 0;

#define CHECK(cond, msg) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL: %s (line %d, errno=%d)\n", (msg), __LINE__, errno); \
        failures++; \
    } \
} while (0)

static const wchar_t manual_path[] = L"C:/Games/\u904A\u6232 #1/Manual/index.html";

static HINSTANCE mock_open_manual(HWND hwnd, LPCWSTR verb, LPCWSTR path,
                                  LPCWSTR args, LPCWSTR directory, INT show)
{
    CHECK(!hwnd && !args && !directory && show == SW_SHOWNORMAL, "manual opens as a document");
    CHECK(wcscmp(verb, L"open") == 0, "manual uses the default document action");
    CHECK(wcscmp(path, manual_path) == 0, "manual forwards the Unicode path unchanged");
    return (HINSTANCE)(INT_PTR)42;
}

#define ShellExecuteW mock_open_manual
#include "../../xsystem4/src/hll/manual_win32.h"
#undef ShellExecuteW

/* ---- Mock online_download hooks for isolated online_install() test ---- */
static char mock_payload_path[HUB_PATH_SIZE];
static uint64_t mock_payload_size = 0;
static char mock_zip_path[HUB_PATH_SIZE];
static uint64_t mock_zip_size = 0;

bool online_fetch_manifest(const char *id, OnlineManifest *out, OnlineTransfer *transfer)
{
    (void)id;
    (void)transfer;
    memset(out, 0, sizeof(*out));
    snprintf(out->folder, sizeof(out->folder), "win_test_game");
    out->files = calloc(2, sizeof(OnlineEntry));
    if (!out->files)
        return false;
    out->count = 2;

    out->files[0].path = strdup("payload.ain");
    out->files[0].key = strdup("payload.ain");
    out->files[0].size = mock_payload_size;
    out->files[0].order = 0;
    out->files[0].extract = false;

    out->files[1].path = strdup("bundle.zip");
    out->files[1].key = strdup("bundle.zip");
    out->files[1].size = mock_zip_size;
    out->files[1].order = 1;
    out->files[1].extract = true;

    out->total = mock_payload_size + mock_zip_size;
    out->direct_bytes = mock_payload_size;
    return true;
}

uint64_t online_cached_bytes(const char *id, const OnlineEntry *entry, const char *cache_dir)
{
    (void)id;
    (void)entry;
    (void)cache_dir;
    return 0;
}

bool online_fetch_file(const char *id, const OnlineEntry *entry, const char *cache,
                       char path[HUB_PATH_SIZE], OnlineTransfer *transfer)
{
    (void)id;
    (void)cache;
    (void)transfer;
    snprintf(path, HUB_PATH_SIZE, "%s", entry->extract ? mock_zip_path : mock_payload_path);
    return true;
}

bool online_verified_file(const char *path, const OnlineEntry *entry, OnlineTransfer *transfer)
{
    (void)transfer;
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode) && (uint64_t)st.st_size == entry->size;
}

static bool never_stop(void *ctx)
{
    (void)ctx;
    return false;
}

static void noop_step(void *ctx, const char *step, uint64_t done, uint64_t total)
{
    (void)ctx;
    (void)step;
    (void)done;
    (void)total;
}

static bool write_bytes(const char *path, const unsigned char *data, size_t len)
{
    FILE *f = fopen(path, "wb");
    if (!f)
        return false;
    bool ok = fwrite(data, 1, len, f) == len;
    if (fclose(f) != 0)
        ok = false;
    return ok;
}

static bool file_equals(const char *path, const unsigned char *expected, size_t len)
{
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode) || (uint64_t)st.st_size != (uint64_t)len)
        return false;
    FILE *f = fopen(path, "rb");
    if (!f)
        return false;
    unsigned char *buf = malloc(len ? len : 1);
    bool ok = buf && fread(buf, 1, len, f) == len && memcmp(buf, expected, len) == 0;
    free(buf);
    fclose(f);
    return ok;
}

/* 1. Verify online_install (copy_payload + unpack_file via open_stage_output) preserves LF/CRLF/0x1A/0x00 bytes. */
static void test_binary_install_integrity(const char *root, const char *zip_path)
{
    static const unsigned char payload[] = {
        0x00, 0x0A, 0x0A, 0x0D, 0x0A, 0x1A, 0xFF, 0x0A,
        'A', 'L', 'I', 'C', 'E', '\n', 'B', 'I', 'N', '\n', 0x00, 0x1A, 0x0A
    };
    char data_root[HUB_PATH_SIZE];
    snprintf(data_root, sizeof(data_root), "%s/online_root", root);
    CHECK(mkdir(data_root, 0777) == 0, "create isolated online_root");
    char games_dir[HUB_PATH_SIZE];
    snprintf(games_dir, sizeof(games_dir), "%s/games", data_root);
    CHECK(mkdir(games_dir, 0777) == 0, "create isolated online_root/games");
    _putenv_s("ALICEHUB_DATA_DIR", data_root);

    snprintf(mock_payload_path, sizeof(mock_payload_path), "%s/src_payload.bin", root);
    CHECK(write_bytes(mock_payload_path, payload, sizeof(payload)), "write binary source payload");
    mock_payload_size = sizeof(payload);

    snprintf(mock_zip_path, sizeof(mock_zip_path), "%s", zip_path);
    struct stat zst;
    CHECK(stat(mock_zip_path, &zst) == 0 && zst.st_size > 0, "stat test bundle zip");
    mock_zip_size = (uint64_t)zst.st_size;

    OnlineTransfer transfer = {
        .stopping = never_stop,
        .context = NULL,
    };
    OnlinePlan plan = {0};
    bool inspected = online_inspect("win-test-game", &plan, &transfer);
    if (!inspected)
        fprintf(stderr, "online_inspect error: %s\n", transfer.error);
    CHECK(inspected, "online_inspect succeeds for isolated test manifest");

    bool installed = inspected && online_install("win-test-game", &plan, &transfer, noop_step);
    if (inspected && !installed)
        fprintf(stderr, "online_install error: %s\n", transfer.error);
    CHECK(installed, "online_install completes with binary payload + zip unpack");

    char target_dir[HUB_PATH_SIZE];
    CHECK(hub_game_path(data_root, &plan.game, target_dir), "resolve installed game target path");

    char installed_bin[HUB_PATH_SIZE];
    snprintf(installed_bin, sizeof(installed_bin), "%s/payload.ain", target_dir);
    CHECK(file_equals(installed_bin, payload, sizeof(payload)),
          "copied online payload matches byte-for-byte (no LF->CRLF corruption)");

    char installed_ain[HUB_PATH_SIZE];
    snprintf(installed_ain, sizeof(installed_ain), "%s/test.ain", target_dir);
    static const unsigned char expected_ain[] = {
        'V', 'E', 'R', 'S', 0x0A, 0x00, 0x1A, 0x0A, 0x0D, 0x0A, 0x0A, 0xFF
    };
    CHECK(file_equals(installed_ain, expected_ain, sizeof(expected_ain)),
          "unpacked archive binary file matches byte-for-byte (no LF->CRLF corruption)");
}

static bool create_ntfs_junction(const char *link_path, const char *target_path)
{
    char link_win[HUB_PATH_SIZE], target_win[HUB_PATH_SIZE];
    snprintf(link_win, sizeof(link_win), "%s", link_path);
    snprintf(target_win, sizeof(target_win), "%s", target_path);
    for (char *p = link_win; *p; ++p)
        if (*p == '/') *p = '\\';
    for (char *p = target_win; *p; ++p)
        if (*p == '/') *p = '\\';
    char cmd[HUB_PATH_SIZE * 3];
    snprintf(cmd, sizeof(cmd), "cmd /c mklink /J \"%s\" \"%s\" >NUL", link_win, target_win);
    return system(cmd) == 0;
}

/* 2. Verify hub_remove_tree deletes directory junctions without touching target files. */
static void test_junction_safe_deletion(const char *root)
{
    char target[HUB_PATH_SIZE], target_file[HUB_PATH_SIZE], target_sub[HUB_PATH_SIZE], target_save[HUB_PATH_SIZE];
    char junc_direct[HUB_PATH_SIZE], parent_dir[HUB_PATH_SIZE], junc_nested[HUB_PATH_SIZE], parent_file[HUB_PATH_SIZE];

    snprintf(target, sizeof(target), "%s/external_game_target", root);
    snprintf(target_file, sizeof(target_file), "%s/AliceStart.ini", target);
    snprintf(target_sub, sizeof(target_sub), "%s/SaveData", target);
    snprintf(target_save, sizeof(target_save), "%s/slot1.asd", target_sub);

    CHECK(mkdir(target, 0777) == 0, "create external junction target dir");
    CHECK(mkdir(target_sub, 0777) == 0, "create external target SaveData dir");
    static const unsigned char ini_bytes[] = "GameName = Test\nCodeName = test.ain\n";
    static const unsigned char save_bytes[] = { 'S', 'A', 'V', 'E', 0x00, 0x0A, 0x1A, 0x42 };
    CHECK(write_bytes(target_file, ini_bytes, sizeof(ini_bytes) - 1), "write target AliceStart.ini");
    CHECK(write_bytes(target_save, save_bytes, sizeof(save_bytes)), "write target slot1.asd");

    snprintf(junc_direct, sizeof(junc_direct), "%s/linked_game_direct", root);
    CHECK(create_ntfs_junction(junc_direct, target), "create direct NTFS junction");

    struct stat st;
    CHECK(lstat(junc_direct, &st) == 0, "lstat on NTFS junction succeeds");
    CHECK(S_ISLNK(st.st_mode), "lstat reports S_ISLNK for NTFS junction");
    CHECK(!S_ISDIR(st.st_mode), "lstat does not report S_ISDIR for NTFS junction");

    CHECK(hub_remove_tree(junc_direct), "hub_remove_tree removes direct NTFS junction");
    CHECK(lstat(junc_direct, &st) != 0 && errno == ENOENT, "direct junction is removed");
    CHECK(file_equals(target_file, ini_bytes, sizeof(ini_bytes) - 1), "target AliceStart.ini preserved");
    CHECK(file_equals(target_save, save_bytes, sizeof(save_bytes)), "target SaveData/slot1.asd preserved");

    /* Nested junction inside a directory being recursively deleted */
    snprintf(parent_dir, sizeof(parent_dir), "%s/parent_with_junction", root);
    snprintf(junc_nested, sizeof(junc_nested), "%s/sub_link", parent_dir);
    snprintf(parent_file, sizeof(parent_file), "%s/local.txt", parent_dir);
    CHECK(mkdir(parent_dir, 0777) == 0, "create parent dir for nested junction");
    CHECK(write_bytes(parent_file, ini_bytes, sizeof(ini_bytes) - 1), "write local.txt in parent");
    CHECK(create_ntfs_junction(junc_nested, target), "create nested NTFS junction");

    CHECK(hub_remove_tree(parent_dir), "hub_remove_tree removes parent dir containing junction");
    CHECK(lstat(parent_dir, &st) != 0 && errno == ENOENT, "parent dir is removed");
    CHECK(file_equals(target_file, ini_bytes, sizeof(ini_bytes) - 1), "target AliceStart.ini preserved after nested delete");
    CHECK(file_equals(target_save, save_bytes, sizeof(save_bytes)), "target SaveData/slot1.asd preserved after nested delete");
}

/* 3. Verify 64-bit stat/fstat/lstat/import_seek on >2 GiB sparse file and real ZIP import. */
static void test_large_file_import(const char *root, const char *zip_path)
{
    char sparse_path[HUB_PATH_SIZE];
    snprintf(sparse_path, sizeof(sparse_path), "%s/large_2p2gib.bin", root);

    HANDLE h = CreateFileA(sparse_path, GENERIC_READ | GENERIC_WRITE, 0, NULL,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    CHECK(h != INVALID_HANDLE_VALUE, "create sparse file handle");
    if (h != INVALID_HANDLE_VALUE) {
        DWORD br = 0;
        CHECK(DeviceIoControl(h, FSCTL_SET_SPARSE, NULL, 0, NULL, 0, &br, NULL) != 0,
              "mark test file sparse on NTFS");

        const uint64_t offset = UINT64_C(2362232000); /* > 2.2 GiB */
        static const unsigned char magic[16] = "ALICEHUB_64BIT!";
        LARGE_INTEGER pos;
        pos.QuadPart = (LONGLONG)offset;
        CHECK(SetFilePointerEx(h, pos, NULL, FILE_BEGIN) != 0, "seek past 2 GiB with Win32");
        DWORD written = 0;
        CHECK(WriteFile(h, magic, sizeof(magic), &written, NULL) != 0 && written == sizeof(magic),
              "write magic marker past 2 GiB");
        CloseHandle(h);

        const uint64_t expected_size = offset + sizeof(magic);
        struct stat st;
        CHECK(stat(sparse_path, &st) == 0 && (uint64_t)st.st_size == expected_size,
              "stat() reports >2 GiB size accurately");
        CHECK(lstat(sparse_path, &st) == 0 && (uint64_t)st.st_size == expected_size,
              "lstat() reports >2 GiB size accurately");

        FILE *fp = fopen(sparse_path, "rb");
        CHECK(fp != NULL, "fopen() >2 GiB sparse file");
        if (fp) {
            struct stat fst;
            CHECK(fstat(fileno(fp), &fst) == 0 && (uint64_t)fst.st_size == expected_size,
                  "fstat() reports >2 GiB size accurately");
            CHECK(import_seek(fp, offset), "import_seek() seeks past 2 GiB");
            unsigned char read_back[16] = {0};
            CHECK(fread(read_back, 1, sizeof(read_back), fp) == sizeof(read_back) &&
                  memcmp(read_back, magic, sizeof(magic)) == 0,
                  "fread() reads exact magic bytes past 2 GiB");
            fclose(fp);
        }
        unlink(sparse_path);
    }

    /* Also run real import_zip() into an isolated folder and check binary integrity */
    char zip_dest[HUB_PATH_SIZE];
    snprintf(zip_dest, sizeof(zip_dest), "%s/imported_zip_game", root);
    CHECK(mkdir(zip_dest, 0777) == 0, "create zip_dest dir");
    CHECK(import_zip(zip_path, zip_dest, NULL), "import_zip extracts synthetic game archive");
    char extracted_ain[HUB_PATH_SIZE];
    snprintf(extracted_ain, sizeof(extracted_ain), "%s/test.ain", zip_dest);
    static const unsigned char expected_ain[] = {
        'V', 'E', 'R', 'S', 0x0A, 0x00, 0x1A, 0x0A, 0x0D, 0x0A, 0x0A, 0xFF
    };
    CHECK(file_equals(extracted_ain, expected_ain, sizeof(expected_ain)),
          "import_zip preserves binary file contents");
}

/* 4. Verify update-check commit validation and Windows ZIP release parsing. */
static void test_update_check(const char *expected_commit)
{
    CHECK(hub_update_valid_commit(expected_commit), "embedded commit is valid 40-char hex SHA");
    CHECK(!hub_update_valid_commit("unknown"), "unknown commit is rejected");

    static const char *release_json =
        "{"
        "\"tag_name\":\"1234567\","
        "\"published_at\":\"2026-12-13T00:00:00Z\","
        "\"assets\":["
        "{\"name\":\"AliceHub-1234567-linux-x86_64.AppImage\",\"size\":1000,"
        " \"browser_download_url\":\"https://github.com/TomorrowX6/AliceHub/releases/download/1234567/AliceHub-1234567-linux-x86_64.AppImage\"},"
        "{\"name\":\"AliceHub-1234567-windows-x86_64.zip\",\"size\":23456789,"
        " \"browser_download_url\":\"https://github.com/TomorrowX6/AliceHub/releases/download/1234567/AliceHub-1234567-windows-x86_64.zip\"}"
        "]"
        "}";
    HubUpdateRelease rel;
    CHECK(hub_update_parse_github_release(release_json, "windows-x86_64.zip", &rel),
          "hub_update_parse_github_release matches windows-x86_64.zip asset");
    CHECK(strcmp(rel.tag, "1234567") == 0, "parsed release tag matches");
    CHECK(rel.size == 23456789, "parsed release size matches");
    CHECK(strstr(rel.primary_url, "windows-x86_64.zip") != NULL, "parsed download URL matches Windows ZIP");

    char compare_url[HUB_UPDATE_COMPARE_URL_SIZE];
    CHECK(hub_update_compare_url(expected_commit, rel.tag, compare_url),
          "hub_update_compare_url builds compare URL for embedded commit");
}

int test_windows_input(void);

int main(int argc, char **argv)
{
    if (argc < 4) {
        fprintf(stderr, "Usage: %s <temp-root> <test-zip> <expected-commit>\n", argv[0]);
        return 2;
    }
    const char *root = argv[1];
    const char *zip_path = argv[2];
    const char *expected_commit = argv[3];

    test_binary_install_integrity(root, zip_path);
    test_junction_safe_deletion(root);
    test_large_file_import(root, zip_path);
    test_update_check(expected_commit);
    CHECK(open_manual_win32(manual_path), "manual reports successful shell dispatch");
    failures += test_windows_input();

    if (failures == 0) {
        printf("ALL WINDOWS OPS TESTS PASSED (binary install, junction delete, >2GiB stat/seek + zip import, update check, manual opening)\n");
        return 0;
    }
    fprintf(stderr, "WINDOWS OPS TESTS FAILED: %d failure(s)\n", failures);
    return 1;
}
