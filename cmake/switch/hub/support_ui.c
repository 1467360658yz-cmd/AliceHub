#include "support_ui.h"
#include "platform.h"
#include "support_files.h"
#include "support_text.h"

#include <dirent.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

static SupportText document;
static const char *document_title;

const char *support_tr(const char *zh, const char *ja, const char *en)
{
    return hub_tr(zh, ja, en);
}

static const char *select_hint(void)
{
    return support_tr("打开", "開く", "Open");
}

static bool show_document(HubApp *app, const char *title, const char *path, bool html)
{
    if (!support_text_load(&document, path, html)) {
        hub_dialog(app, title, support_tr("无法读取文件", "ファイルを読み込めません", "Could not read the file"));
        return true;
    }
    document_title = title;
    if (!hub_push(app, "support.document", NULL))
        support_text_free(&document);
    return true;
}

static HubItem doc_line(const void *data, size_t i)
{
    return (HubItem){((const SupportText *)data)->lines[i], NULL};
}

static void document_draw(HubApp *app, size_t *focus, const HubGame *game)
{
    (void)game;
    if (*focus >= document.count)
        *focus = 0;
    char page[64];
    snprintf(page, sizeof(page), "%s %zu / %zu", support_tr("页", "ページ", "Page"),
             *focus / 5 + 1, (document.count + 4) / 5);
    hub_heading(app, document_title, page);
    hub_list(app, document.count, *focus, doc_line, &document);
    hub_hints(app, NULL, support_back(), NULL);
}

static bool document_input(HubApp *app, size_t *focus, const HubGame *game, HubInput event)
{
    (void)app;
    (void)game;
    if (event == HUB_BACK)
        support_text_free(&document);
    return hub_move_focus(focus, document.count, 1, 5, event);
}

static const char *manual_title(void)
{
    return support_tr("游戏说明书", "ゲームマニュアル", "Game Manual");
}

static bool find_child_icase(const char *dir_path, const char *target, bool want_dir,
                             char out[HUB_PATH_SIZE])
{
    int n = snprintf(out, HUB_PATH_SIZE, "%s/%s", dir_path, target);
    struct stat st;
    if (n >= 0 && n < HUB_PATH_SIZE && !stat(out, &st) &&
        (want_dir ? S_ISDIR(st.st_mode) : S_ISREG(st.st_mode)))
        return true;
    DIR *d = opendir(dir_path);
    if (!d)
        return false;
    bool found = false;
    for (struct dirent *e; !found && (e = readdir(d));) {
        if (strcasecmp(e->d_name, target) != 0)
            continue;
        n = snprintf(out, HUB_PATH_SIZE, "%s/%s", dir_path, e->d_name);
        if (n >= 0 && n < HUB_PATH_SIZE && !stat(out, &st) &&
            (want_dir ? S_ISDIR(st.st_mode) : S_ISREG(st.st_mode)))
            found = true;
    }
    closedir(d);
    return found;
}

static bool manual_path(const HubGame *game, char out[HUB_PATH_SIZE])
{
    char folder[HUB_PATH_SIZE], manual_dir[HUB_PATH_SIZE];
    if (!game || !hub_game_path(hub_root(), game, folder))
        return false;
    return find_child_icase(folder, "Manual", true, manual_dir) &&
           find_child_icase(manual_dir, "index.html", false, out);
}

static bool manual_available(const HubGame *game)
{
    char path[HUB_PATH_SIZE];
    return manual_path(game, path);
}

static void manual_draw(HubApp *app, size_t *focus, const HubGame *game)
{
    (void)game;
    *focus = 0;
    const HubItem entry[] = {{select_hint(), NULL}};
    hub_heading(app, manual_title(), support_tr("离线文本阅读", "オフラインのテキスト表示", "Offline text view"));
    hub_list(app, 1, *focus, support_item, entry);
    hub_hints(app, select_hint(), support_back(), NULL);
}

static bool manual_input(HubApp *app, size_t *focus, const HubGame *game, HubInput event)
{
    (void)focus;
    if (event != HUB_CONFIRM)
        return false;
    char path[HUB_PATH_SIZE];
    if (manual_path(game, path))
        return show_document(app, manual_title(), path, true);
    hub_dialog(app, manual_title(), support_tr("找不到说明书", "マニュアルが見つかりません", "Manual not found"));
    return true;
}

static const HubItem licenses[] = {
    /* Core application & bundled engines */
    {"AliceHub", "GPL-2.0"},
    {"xsystem4", "GPL-2.0"},
    {"libsys4", "GPL-2.0"},
    {"xsystem35", "GPL-2.0"},
    {"system3-sdl2", "GPL-2.0"},

    /* Core native, audio, video & archive libraries */
    {"SDL2", "zlib"},
    {"SDL2_mixer", "zlib"},
    {"SDL2_ttf", "zlib"},
    {"ymfm", "BSD-3-Clause"},
    {"dr_mp3", "MIT-0 / PD"},
    {"stb_vorbis", "MIT / PD"},
    {"TinySoundFont", "MIT"},
    {"TimGM6mb SoundFont", "GPL-2.0"},
    {"cglm", "MIT"},
    {"FreeType", "FTL / GPL-2.0"},
    {"libarchive", "BSD-2-Clause"},
    {"XZ Utils (liblzma)", "0BSD"},
    {"zlib", "zlib"},
    {"bzip2", "bzip2"},
    {"Zstandard (zstd)", "BSD-3-Clause"},
    {"curl / libcurl", "curl"},
    {"libffi", "MIT"},
    {"libjpeg-turbo", "IJG / BSD-3 / zlib"},
    {"libogg", "BSD-3-Clause"},
    {"libopus", "BSD-3-Clause"},
    {"libpng", "libpng"},
    {"libsndfile", "LGPL-2.1"},
    {"libvorbis", "BSD-3-Clause"},
    {"libwebp", "BSD-3-Clause"},

    /* Platform-specific libraries */
#if defined(ALICEHUB_LINUX) && !defined(ALICEHUB_VITA)
    {"Mbed TLS", "Apache-2.0 / GPL-2.0"},
#endif
#ifdef ALICEHUB_LINUX
    {"minimp3", "CC0-1.0"},
    {"dr_flac", "MIT-0 / PD"},
    {"FLAC (libFLAC)", "BSD-3-Clause"},
    {"Brotli", "MIT"},
#else
    {"libnx", "ISC"},
    {"LZ4", "BSD-2-Clause"},
    {"Expat", "MIT"},
    {"HarfBuzz", "MIT"},
    {"Mesa / libdrm_nouveau", "MIT"},
#endif

    /* Vendored engine components */
    {"cJSON", "MIT"},
    {"PL_MPEG", "MIT"},
    {"sts_mixer", "Unlicense"},
    {"kvec (klib)", "MIT"},
    {"GARbro (AFAv3)", "MIT"},
    {"MT19937", "LGPL-2.0+"},
    {"wpa_supplicant Base64", "BSD-3-Clause"},
    {"BSD sys/queue.h", "BSD-3-Clause"},
    {"NanoJPEG", "MIT"},
    {"microui", "MIT"},

    /* Bundled fonts */
    {"VL Gothic Regular", "BSD / M+"},
    {"Hanazono Mincho A", "Hanazono / OFL"},
    {"MTLc3m", "Apache-2.0"},
    {"IPAex Mincho", "IPA Font v1.0"},
};
static const char *const license_paths[] = {
    /* Core application & bundled engines */
    "romfs:/support/AliceHub.txt",
    "romfs:/support/xsystem4.txt",
    "romfs:/support/libsys4.txt",
    "romfs:/support/xsystem35.txt",
    "romfs:/support/system3-sdl2.txt",

    /* Core native, audio, video & archive libraries */
    "romfs:/support/SDL.txt",
    "romfs:/support/SDL2_mixer.txt",
    "romfs:/support/SDL2_ttf.txt",
    "romfs:/support/ymfm.txt",
    "romfs:/support/dr_mp3.txt",
    "romfs:/support/stb_vorbis.txt",
    "romfs:/support/TinySoundFont.txt",
    "romfs:/support/TimGM6mb.txt",
    "romfs:/support/cglm.txt",
    "romfs:/support/freetype.txt",
    "romfs:/support/libarchive.txt",
    "romfs:/support/xz.txt",
    "romfs:/support/zlib.txt",
    "romfs:/support/bzip2.txt",
    "romfs:/support/zstd.txt",
    "romfs:/support/curl.txt",
    "romfs:/support/libffi.txt",
    "romfs:/support/libjpeg-turbo.txt",
    "romfs:/support/libogg.txt",
    "romfs:/support/libopus.txt",
    "romfs:/support/libpng.txt",
    "romfs:/support/libsndfile.txt",
    "romfs:/support/libvorbis.txt",
    "romfs:/support/libwebp.txt",

    /* Platform-specific libraries */
#if defined(ALICEHUB_LINUX) && !defined(ALICEHUB_VITA)
    "romfs:/support/mbedtls.txt",
#endif
#ifdef ALICEHUB_LINUX
    "romfs:/support/minimp3.txt",
    "romfs:/support/dr_flac.txt",
    "romfs:/support/flac.txt",
    "romfs:/support/brotli.txt",
#else
    "romfs:/support/libnx.txt",
    "romfs:/support/lz4.txt",
    "romfs:/support/expat.txt",
    "romfs:/support/harfbuzz.txt",
    "romfs:/support/mesa.txt",
#endif

    /* Vendored engine components */
    "romfs:/support/cJSON.txt",
    "romfs:/support/pl_mpeg.txt",
    "romfs:/support/sts_mixer.txt",
    "romfs:/support/kvec.txt",
    "romfs:/support/GARbro.txt",
    "romfs:/support/MT19937.txt",
    "romfs:/support/base64.txt",
    "romfs:/support/bsd-queue.txt",
    "romfs:/support/nanojpeg.txt",
    "romfs:/support/microui.txt",

    /* Bundled fonts */
    "romfs:/fonts/VL-Gothic-Regular.license",
    "romfs:/fonts/HanaMinA.license",
    "romfs:/support/MTLc3m.txt",
    "romfs:/support/mincho.txt",
};
#define COUNT(array) (sizeof(array) / sizeof(*(array)))
_Static_assert(COUNT(licenses) == COUNT(license_paths), "license entries require a path");

static const char *licenses_title(void)
{
    return support_tr("开源许可证", "オープンソースライセンス", "Open Source Licenses");
}

static void licenses_draw(HubApp *app, size_t *focus, const HubGame *game)
{
    (void)game;
    if (*focus >= COUNT(licenses))
        *focus = 0;
    char subtitle[128];
    snprintf(subtitle, sizeof(subtitle), "%s · %s %zu / %zu",
             support_tr("随应用提供的许可文本", "同梱のライセンス文書", "Bundled license texts"),
             support_tr("页", "ページ", "Page"),
             *focus / 5 + 1, (COUNT(licenses) + 4) / 5);
    hub_heading(app, licenses_title(), subtitle);
    hub_list(app, COUNT(licenses), *focus, support_item, licenses);
    hub_hints(app, select_hint(), support_back(), NULL);
}

static bool licenses_input(HubApp *app, size_t *focus, const HubGame *game, HubInput event)
{
    (void)game;
    if (event == HUB_CONFIRM && *focus < COUNT(licenses)) {
        char path[HUB_PATH_SIZE];
        if (!hub_asset_path(path, license_paths[*focus])) {
            hub_dialog(app, licenses[*focus].title, support_tr("无法读取文件", "ファイルを読み込めません", "Could not read the file"));
            return true;
        }
        return show_document(app, licenses[*focus].title, path, false);
    }
    return hub_move_focus(focus, COUNT(licenses), 1, 5, event);
}

static const char *links_title(void)
{
    return support_tr("关于与链接", "情報とリンク", "About & Links");
}

static const char *const links[] = {
    "https://github.com/TomorrowX6/AliceHub",
    "https://github.com/TomorrowX6/AliceHub/issues",
    "https://t.me/alicehub_xyz",
    "https://discord.gg/YfSPQUaAZB",
};

static void links_draw(HubApp *app, size_t *focus, const HubGame *game)
{
    (void)game;
    const HubItem rows[] = {
        {links[0], "GitHub"},
        {links[1], support_tr("反馈问题", "問題を報告", "Report an issue")},
        {links[2], "Telegram"},
        {links[3], "Discord"},
        {support_tr("QQ交流群", "QQ交流グループ", "QQ Group"), "383917628"},
    };
    if (*focus >= COUNT(rows))
        *focus = 0;
    char subtitle[64];
    snprintf(subtitle, sizeof(subtitle), "AliceHub · %s", hub_platform_name());
    hub_heading(app, links_title(), subtitle);
    hub_list(app, COUNT(rows), *focus, support_item, rows);
    hub_hints(app, *focus < COUNT(links) ? select_hint() : NULL, support_back(), NULL);
}

static bool links_input(HubApp *app, size_t *focus, const HubGame *game, HubInput event)
{
    (void)game;
    if (event == HUB_CONFIRM && *focus < COUNT(links)) {
        bool ok = hub_open_url(links[*focus]);
        hub_wait_for_release(app);
        if (!ok)
            hub_dialog(app, support_tr("浏览器不可用", "ブラウザーを利用できません", "Browser unavailable"), links[*focus]);
        return true;
    }
    return hub_move_focus(focus, COUNT(links) + 1, 1, 5, event);
}

static const char *logs_title(void)
{
    return support_tr("错误报告", "エラーレポート", "Error Reports");
}

static bool support_file_path(char out[HUB_PATH_SIZE], const char *name)
{
    int n = snprintf(out, HUB_PATH_SIZE, "%s/%s", hub_root(), name);
    return n >= 0 && (size_t)n < HUB_PATH_SIZE;
}

static bool log_avail_cached;
static bool log_avail_value;

static bool log_available(void)
{
    char path[HUB_PATH_SIZE];
    struct stat st;
    return support_file_path(path, HUB_SUPPORT_LOG) && !stat(path, &st) && S_ISREG(st.st_mode) && st.st_size > 0;
}

static bool log_available_cached(bool force_refresh)
{
    if (force_refresh || !log_avail_cached) {
        log_avail_value = log_available();
        log_avail_cached = true;
    }
    return log_avail_value;
}

static void logs_draw(HubApp *app, size_t *focus, const HubGame *game)
{
    (void)game;
    bool available = log_available_cached(*focus == (size_t)-1);
    if (*focus >= 2 || !available)
        *focus = 0;
    hub_heading(app, logs_title(),
                available ? support_tr("最近一次游戏启动错误", "直近のゲーム起動エラー", "Most recent game launch error") :
                support_tr("暂无日志", "ログはありません", "No logs yet"));
    if (available) {
        const HubItem rows[] = {
            {support_tr("查看日志", "ログを表示", "View log"), NULL},
#ifdef ALICEHUB_LINUX
            {support_tr("导出错误报告", "レポートを書き出す", "Export report"), NULL},
#else
            {support_tr("导出至 SD 卡", "SD カードに書き出す", "Export to SD card"), NULL},
#endif
        };
        hub_list(app, COUNT(rows), *focus, support_item, rows);
    }
    hub_hints(app, available ? select_hint() : NULL, support_back(), NULL);
}

static bool logs_input(HubApp *app, size_t *focus, const HubGame *game, HubInput event)
{
    (void)game;
    if (event == HUB_BACK) {
        log_avail_cached = false;
        return false;
    }
    if (!log_available_cached(false))
        return false;
    if (event == HUB_CONFIRM && *focus == 0) {
        char log_path[HUB_PATH_SIZE];
        if (!support_file_path(log_path, HUB_SUPPORT_LOG))
            return true;
        bool ok = show_document(app, logs_title(), log_path, false);
        (void)log_available_cached(true);
        return ok;
    }
    if (event == HUB_CONFIRM && *focus == 1) {
        char report_path[HUB_PATH_SIZE];
        if (hub_support_export_error(hub_root()) && support_file_path(report_path, HUB_SUPPORT_REPORT))
            hub_dialog(app, support_tr("报告已导出", "書き出しました", "Report exported"), report_path);
        else
            hub_dialog(app, logs_title(), support_tr("无法导出报告", "書き出せません", "Could not export the report"));
        (void)log_available_cached(true);
        return true;
    }
    return hub_move_focus(focus, 2, 1, 5, event);
}

void hub_register_support(HubApp *app)
{
    static const HubScreen screens[] = {
        {"support.document", document_draw, document_input},
        {"support.manual", manual_draw, manual_input},
        {"support.licenses", licenses_draw, licenses_input},
        {"support.links", links_draw, links_input},
        {"support.logs", logs_draw, logs_input},
    };
    for (size_t i = 0; i < COUNT(screens); i++)
        hub_register_screen(app, &screens[i]);
    static const HubActionEntry entries[] = {
        {.screen_id = "support.manual", .available = manual_available, .label_fn = manual_title},
        {.screen_id = "support.licenses", .label_fn = licenses_title},
        {.screen_id = "support.links", .label_fn = links_title},
        {.screen_id = "support.logs", .label_fn = logs_title},
    };
    hub_register_action(app, HUB_DETAIL_ACTION, &entries[0]);
    support_register_storage(app);
    hub_register_action(app, HUB_SETTING_ENTRY, &entries[3]);
    hub_register_action(app, HUB_SETTING_ENTRY, &entries[1]);
    hub_register_action(app, HUB_SETTING_ENTRY, &entries[2]);
}
