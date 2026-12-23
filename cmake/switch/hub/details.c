#include "hub.h"
#include "platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *default_entry_label(void)
{
    return hub_tr("默认启动入口", "既定の起動エントリ", "Default launch entry");
}

static const char *encoding_display_label(HubTextEncoding encoding)
{
    if (encoding == HUB_ENCODING_AUTO)
        return hub_tr("自动", "自動", "Auto");
    return hub_text_encoding_label(encoding);
}

static const char *upscaler_title(void)
{
    return hub_tr("画面超分辨率", "画面アップスケーリング", "Image upscaling");
}

static const char *upscaler_display_label(HubUpscaler mode)
{
    switch (mode) {
    case HUB_UPSCALER_ANIME4K: return "Anime4K";
    case HUB_UPSCALER_FSR: return "AMD FSR 1.0";
    case HUB_UPSCALER_CAS: return "FidelityFX CAS";
    case HUB_UPSCALER_LANCZOS: return "Lanczos";
    case HUB_UPSCALER_CATMULL_ROM: return "Catmull-Rom";
    case HUB_UPSCALER_XBRZ: return "xBR";
    case HUB_UPSCALER_SHARP_BILINEAR: return hub_tr("锐利双线性", "シャープバイリニア", "Sharp Bilinear");
    case HUB_UPSCALER_NEAREST: return hub_tr("最近邻", "最近傍補間", "Nearest neighbor");
    default: return hub_tr("默认", "既定", "Default");
    }
}

typedef struct {
    const char *zh, *ja, *en;
    HubUpscalingConfig cfg;
} UpscalerPreset;

static const UpscalerPreset upscaler_presets[] = {
    {"默认原画", "標準原画", "Original", {HUB_UPSCALER_DEFAULT, 0, 0, 0, 0, false, 0, 100, 100}},
    {"动漫均衡", "アニメ標準", "Anime Balanced", {HUB_UPSCALER_ANIME4K, 80, 0, 15, 0, true, 0, 100, 120}},
    {"线条极清", "線画くっきり", "Crisp Lines", {HUB_UPSCALER_ANIME4K, 130, 50, 20, 0, true, 10, 100, 110}},
    {"FSR 超清", "FSR 高精細", "FSR Ultra", {HUB_UPSCALER_FSR, 95, 0, 15, 0, true, 5, 100, 100}},
    {"锐利文字", "文字シャープ", "Sharp Text", {HUB_UPSCALER_CAS, 85, 0, 10, 0, false, 0, 100, 100}},
    {"柔润高清", "ソフト HD", "Soft HD", {HUB_UPSCALER_CATMULL_ROM, 15, 0, 0, 15, true, 5, 100, 100}},
    {"像素矢量", "ピクセル補完", "Pixel Vector", {HUB_UPSCALER_XBRZ, 100, 0, 20, 10, false, 0, 100, 100}},
    {"复古锐利", "レトロシャープ", "Retro Sharp", {HUB_UPSCALER_SHARP_BILINEAR, 0, 0, 0, 25, false, 0, 100, 100}},
};
#define UPSCALER_PRESET_COUNT (sizeof(upscaler_presets) / sizeof(*upscaler_presets))

static int upscaler_matching_preset(const HubUpscalingConfig *cfg)
{
    for (size_t i = 0; i < UPSCALER_PRESET_COUNT; ++i) {
        const HubUpscalingConfig *p = &upscaler_presets[i].cfg;
        if (cfg->mode == p->mode && cfg->strength == p->strength &&
            cfg->deblur == p->deblur && cfg->edge_threshold == p->edge_threshold &&
            cfg->softness == p->softness && cfg->anti_ring == p->anti_ring &&
            cfg->vibrance == p->vibrance && cfg->gamma_pct == p->gamma_pct &&
            cfg->min_scale_pct == p->min_scale_pct)
            return (int)i;
    }
    return -1;
}

enum { UPSCALER_MAX_ROWS = 11, FONT_ADJ_ROW_COUNT = 5 };

static HubBootEntries entries;
static bool loaded;
static size_t selected;
static HubTextEncoding selected_encoding;
static HubUpscalingConfig selected_upscaler;
static HubFontAdjustmentConfig selected_font_adj;
static char font_scale_buf[64];
static char font_adj_value_bufs[FONT_ADJ_ROW_COUNT][32];
static char upscaler_summary_buf[96];
static char upscaler_value_bufs[UPSCALER_MAX_ROWS][64];
static const HubActionEntry *cached_actions[32];
static size_t cached_action_count;
static bool cached_actions_valid;

static bool parse_json_int_field(const char *buf, const char *key, int *out)
{
    if (!buf || !key || !out)
        return false;
    const char *p = strstr(buf, key);
    if (!p)
        return false;
    p += strlen(key);
    while (*p == ' ' || *p == '\t' || *p == ':' || *p == '\r' || *p == '\n')
        ++p;
    char *end = NULL;
    long v = strtol(p, &end, 10);
    if (end == p)
        return false;
    *out = (int)v;
    return true;
}

static bool read_sys4_display_json(const HubGame *game, int *font_out, int *scrollbar_out)
{
    char save_dir[HUB_PATH_SIZE], path[HUB_PATH_SIZE];
    if (!game || game->engine != HUB_XSYSTEM4 ||
        !hub_game_save_path(hub_root(), game, save_dir) ||
        (size_t)snprintf(path, sizeof(path), "%s/.alicehub-display.json", save_dir) >= sizeof(path))
        return false;
    FILE *fp = fopen(path, "rb");
    if (!fp)
        return false;
    char buf[256];
    size_t len = fread(buf, 1, sizeof(buf) - 1, fp);
    bool ok = feof(fp) && !ferror(fp);
    fclose(fp);
    if (!ok)
        return false;
    buf[len] = '\0';
    int ver = 0, font = 0, sb = 0;
    if (!parse_json_int_field(buf, "\"version\"", &ver) || ver != 1 ||
        !parse_json_int_field(buf, "\"font\"", &font) ||
        !parse_json_int_field(buf, "\"scrollbar\"", &sb) ||
        font < HUB_FONT_SCALE_MIN || font > HUB_FONT_SCALE_MAX ||
        sb < 75 || sb > 300)
        return false;
    if (font_out)
        *font_out = font;
    if (scrollbar_out)
        *scrollbar_out = sb;
    return true;
}

static void sync_sys4_display_json_font(const HubGame *game, int font_pct)
{
    int old_font = HUB_FONT_SCALE_DEFAULT, sb = 100;
    if (!read_sys4_display_json(game, &old_font, &sb) || old_font == font_pct)
        return;
    char save_dir[HUB_PATH_SIZE], path[HUB_PATH_SIZE], tmp[HUB_PATH_SIZE];
    if (!hub_game_save_path(hub_root(), game, save_dir) ||
        (size_t)snprintf(path, sizeof(path), "%s/.alicehub-display.json", save_dir) >= sizeof(path) ||
        (size_t)snprintf(tmp, sizeof(tmp), "%s/.alicehub-display.json.tmp", save_dir) >= sizeof(tmp))
        return;
    FILE *fp = fopen(tmp, "wb");
    if (!fp)
        return;
    bool wrote = fprintf(fp, "{\"version\":1,\"font\":%d,\"scrollbar\":%d}\n", font_pct, sb) > 0 &&
                 fflush(fp) == 0;
    if (fclose(fp) != 0)
        wrote = false;
    if (!wrote) {
        remove(tmp);
        return;
    }
    if (rename(tmp, path) != 0) {
        remove(path);
        if (rename(tmp, path) != 0)
            remove(tmp);
    }
}

static const char *font_scale_summary_label(const HubFontAdjustmentConfig *cfg)
{
    bool custom_layout = cfg->letter_spacing_pct != HUB_FONT_SPACING_DEFAULT ||
                         cfg->line_spacing_pct != HUB_FONT_SPACING_DEFAULT ||
                         !cfg->overflow_guard;
    if (custom_layout) {
        snprintf(font_scale_buf, sizeof(font_scale_buf), "%d%%%s",
                 cfg->font_scale_pct,
                 hub_tr(" · 排版", " · 組版", " · Custom"));
    } else {
        snprintf(font_scale_buf, sizeof(font_scale_buf), "%d%%", cfg->font_scale_pct);
    }
    return font_scale_buf;
}

static const char *upscaler_summary_label(const HubUpscalingConfig *cfg)
{
    const char *label = upscaler_display_label(cfg->mode);
    const char *tone = (cfg->mode != HUB_UPSCALER_DEFAULT &&
                        (cfg->vibrance != 0 || cfg->gamma_pct != 100))
        ? hub_tr(" · 调色", " · 色調", " · Tone")
        : "";
    switch (cfg->mode) {
    case HUB_UPSCALER_ANIME4K:
        if (cfg->deblur > 0)
            snprintf(upscaler_summary_buf, sizeof(upscaler_summary_buf), "%s %d%% · +%d%%%s",
                     label, cfg->strength, cfg->deblur, tone);
        else
            snprintf(upscaler_summary_buf, sizeof(upscaler_summary_buf), "%s %d%%%s",
                     label, cfg->strength, tone);
        return upscaler_summary_buf;
    case HUB_UPSCALER_FSR:
    case HUB_UPSCALER_CAS:
    case HUB_UPSCALER_XBRZ:
        snprintf(upscaler_summary_buf, sizeof(upscaler_summary_buf), "%s %d%%%s",
                 label, cfg->strength, tone);
        return upscaler_summary_buf;
    case HUB_UPSCALER_LANCZOS:
    case HUB_UPSCALER_CATMULL_ROM:
        if (cfg->strength > 0) {
            snprintf(upscaler_summary_buf, sizeof(upscaler_summary_buf), "%s +%d%%%s",
                     label, cfg->strength, tone);
            return upscaler_summary_buf;
        }
        if (*tone) {
            snprintf(upscaler_summary_buf, sizeof(upscaler_summary_buf), "%s%s", label, tone);
            return upscaler_summary_buf;
        }
        return label;
    case HUB_UPSCALER_SHARP_BILINEAR:
        if (cfg->softness > 0) {
            snprintf(upscaler_summary_buf, sizeof(upscaler_summary_buf), "%s %d%%%s",
                     label, cfg->softness, tone);
            return upscaler_summary_buf;
        }
        if (*tone) {
            snprintf(upscaler_summary_buf, sizeof(upscaler_summary_buf), "%s%s", label, tone);
            return upscaler_summary_buf;
        }
        return label;
    default:
        if (*tone) {
            snprintf(upscaler_summary_buf, sizeof(upscaler_summary_buf), "%s%s", label, tone);
            return upscaler_summary_buf;
        }
        return label;
    }
}

void hub_details_invalidate(void)
{
    hub_boot_entries_free(&entries);
    loaded = false;
    selected = 0;
    selected_encoding = HUB_ENCODING_AUTO;
    selected_upscaler = hub_upscaler_defaults(HUB_UPSCALER_DEFAULT);
    selected_font_adj = hub_font_adj_defaults();
    cached_action_count = 0;
    cached_actions_valid = false;
}

static bool supports_encoding_override(const HubGame *game)
{
    return game && (game->engine == HUB_XSYSTEM4 || game->engine == HUB_XSYSTEM35);
}

static bool supports_font_scale(const HubGame *game)
{
    return game && (game->engine == HUB_XSYSTEM4 || game->engine == HUB_XSYSTEM35);
}

static void load_entries(const HubGame *game)
{
    loaded = true;
    char dir[HUB_PATH_SIZE], entry[HUB_NAME_SIZE];
    if (!hub_game_path(hub_root(), game, dir))
        return;
    if (supports_encoding_override(game))
        selected_encoding = hub_game_encoding_get(dir);
    selected_upscaler = hub_game_upscaler_config_get(dir);
    selected_font_adj = supports_font_scale(game)
        ? hub_game_font_adj_get(dir, "default")
        : hub_font_adj_defaults();
    if (game->engine == HUB_XSYSTEM4 && hub_font_adj_is_default(&selected_font_adj)) {
        int legacy_font = HUB_FONT_SCALE_DEFAULT;
        if (read_sys4_display_json(game, &legacy_font, NULL))
            selected_font_adj.font_scale_pct = legacy_font;
    }
    if (game->engine != HUB_XSYSTEM4 ||
        !hub_system4_boot_entries(dir, &entries) || !hub_game_boot_get(dir, entry))
        return;
    for (size_t i = 0; i < entries.count; ++i)
        if (!strcmp(entries.names[i], entry)) {
            selected = i + 1;
            break;
        }
}

typedef enum {
    DETAIL_PLAY,
    DETAIL_GAME_FOLDER,
    DETAIL_SAVE_FOLDER,
    DETAIL_BOOT,
    DETAIL_ENCODING,
    DETAIL_ACTION,
    DETAIL_FONT_SCALE,
    DETAIL_UPSCALER,
} DetailRowKind;

typedef struct {
    DetailRowKind kind;
    const HubActionEntry *action;
} DetailRow;

#define DETAIL_MAX_ROWS 48

typedef struct {
    DetailRow rows[DETAIL_MAX_ROWS];
    size_t row_count;
} Details;

static void ensure_actions(const HubApp *app, const HubGame *game)
{
    if (cached_actions_valid)
        return;
    cached_action_count = 0;
    const HubActionEntry *entry;
    while (cached_action_count < sizeof(cached_actions) / sizeof(*cached_actions) &&
           (entry = hub_action_entry(app, HUB_DETAIL_ACTION, game, cached_action_count)) != NULL) {
        cached_actions[cached_action_count++] = entry;
    }
    cached_actions_valid = true;
}

static const HubActionEntry *find_detail_action(const char *screen_id)
{
    for (size_t i = 0; i < cached_action_count; ++i)
        if (cached_actions[i] && cached_actions[i]->screen_id &&
            !strcmp(cached_actions[i]->screen_id, screen_id))
            return cached_actions[i];
    return NULL;
}

static bool is_grouped_action(const HubActionEntry *entry)
{
    if (!entry || !entry->screen_id)
        return false;
    static const char *const grouped[] = {
        "official.store", "mods.categories", "saves.manager", "instances.copy",
        "instances.delete", "save-editor.menu", "controller.profile", "support.manual",
    };
    for (size_t i = 0; i < sizeof(grouped) / sizeof(*grouped); ++i)
        if (!strcmp(entry->screen_id, grouped[i]))
            return true;
    return false;
}

static void append_action_row(DetailRow *rows, size_t *count, const HubActionEntry *entry)
{
    if (!entry || *count >= DETAIL_MAX_ROWS)
        return;
    rows[*count].kind = DETAIL_ACTION;
    rows[*count].action = entry;
    ++*count;
}

static void append_cached_action(DetailRow *rows, size_t *count, const char *screen_id)
{
    append_action_row(rows, count, find_detail_action(screen_id));
}

static size_t build_rows(HubApp *app, const HubGame *game, DetailRow *rows)
{
    ensure_actions(app, game);
    size_t count = 0;
    rows[count++] = (DetailRow){DETAIL_PLAY, NULL};
    rows[count++] = (DetailRow){DETAIL_GAME_FOLDER, NULL};
    rows[count++] = (DetailRow){DETAIL_SAVE_FOLDER, NULL};
    if (entries.count != 0)
        rows[count++] = (DetailRow){DETAIL_BOOT, NULL};
    if (supports_encoding_override(game))
        rows[count++] = (DetailRow){DETAIL_ENCODING, NULL};

    /* Card 1: the official store sits on its own at the top. */
    append_cached_action(rows, &count, "official.store");

    /* Card 2: entries that change files on the local device. */
    append_cached_action(rows, &count, "mods.categories");
    append_cached_action(rows, &count, "saves.manager");
    if (supports_font_scale(game))
        rows[count++] = (DetailRow){DETAIL_FONT_SCALE, NULL};
    append_cached_action(rows, &count, "instances.copy");
    append_cached_action(rows, &count, "instances.delete");

    /* Card 3: game tools. */
    rows[count++] = (DetailRow){DETAIL_UPSCALER, NULL};
    append_cached_action(rows, &count, "save-editor.menu");
    append_cached_action(rows, &count, "controller.profile");
    append_cached_action(rows, &count, "support.manual");

    /* Keep any future detail actions reachable at the end of the tools group. */
    for (size_t i = 0; i < cached_action_count && count < DETAIL_MAX_ROWS; ++i)
        if (!is_grouped_action(cached_actions[i]))
            append_action_row(rows, &count, cached_actions[i]);
    return count;
}

static HubItem item(const void *data, size_t index)
{
    const Details *details = data;
    if (index >= details->row_count)
        return (HubItem){"", NULL};
    const DetailRow *row = &details->rows[index];
    switch (row->kind) {
    case DETAIL_PLAY: return (HubItem){hub_tr("启动游戏", "ゲームを起動", "Start game"), NULL};
    case DETAIL_GAME_FOLDER: return (HubItem){hub_tr("游戏目录", "ゲームフォルダー", "Game folder"), hub_storage_label()};
    case DETAIL_SAVE_FOLDER: return (HubItem){hub_tr("存档目录", "セーブフォルダー", "Save folder"), hub_storage_label()};
    case DETAIL_BOOT:
        return (HubItem){
            hub_tr("启动入口", "起動エントリ", "Launch entry"),
            selected ? entries.names[selected - 1] : default_entry_label()
        };
    case DETAIL_ENCODING:
        return (HubItem){hub_tr("文字编码", "文字コード", "Text encoding"), encoding_display_label(selected_encoding)};
    case DETAIL_UPSCALER:
        return (HubItem){upscaler_title(), upscaler_summary_label(&selected_upscaler)};
    case DETAIL_FONT_SCALE:
        return (HubItem){hub_tr("字体大小", "文字サイズ", "Font size"),
                         font_scale_summary_label(&selected_font_adj)};
    case DETAIL_ACTION:
    default:
        return (HubItem){hub_action_label(row->action), NULL};
    }
}

static void draw(HubApp *app, size_t *focus, const HubGame *game)
{
    if (!game)
        return;
    if (*focus == (size_t)-1)
        hub_details_invalidate();
    if (!loaded)
        load_entries(game);
    Details details = {0};
    details.row_count = build_rows(app, game, details.rows);
    if (*focus >= details.row_count)
        *focus = 0;
    char subtitle[64];
    snprintf(subtitle, sizeof(subtitle), "%s  /  %s",
             hub_engines[game->engine].label,
             hub_tr("本地游戏", "ローカルゲーム", "LOCAL GAME"));
    hub_heading(app, game->name, subtitle);
    hub_list(app, details.row_count, *focus, item, &details);
    const HubActionEntry *official_store = find_detail_action("official.store");
    hub_hints_extra(app,
                    *focus == 0 ? hub_tr("启动", "起動", "Start") : hub_tr("打开", "開く", "Open"),
                    hub_tr("返回", "戻る", "Back"), NULL,
                    official_store ? hub_action_label(official_store) : NULL, details.row_count > 5);
}

static bool input(HubApp *app, size_t *focus, const HubGame *game, HubInput event)
{
    if (!game)
        return false;
    if (event == HUB_BACK) {
        hub_details_invalidate();
        return false;
    }
    if (event == HUB_SECONDARY) {
        ensure_actions(app, game);
        const HubActionEntry *official_store = find_detail_action("official.store");
        if (official_store) {
            cached_actions_valid = false;
            hub_push(app, official_store->screen_id, game);
            return true;
        }
        return false;
    }
    DetailRow rows[DETAIL_MAX_ROWS];
    size_t count = build_rows(app, game, rows);
    if (event != HUB_CONFIRM)
        return hub_move_focus(focus, count, 1, 5, event);
    if (*focus >= count)
        return true;
    const DetailRow *row = &rows[*focus];
    switch (row->kind) {
    case DETAIL_PLAY:
        hub_launch(app, game);
        break;
    case DETAIL_GAME_FOLDER:
    case DETAIL_SAVE_FOLDER: {
        char path[HUB_PATH_SIZE];
        bool is_game = row->kind == DETAIL_GAME_FOLDER;
        bool ok = is_game ? hub_game_path(hub_root(), game, path) : hub_game_save_path(hub_root(), game, path);
        hub_dialog(app,
                   is_game ? hub_tr("游戏目录", "ゲームフォルダー", "Game folder")
                           : hub_tr("存档目录", "セーブフォルダー", "Save folder"),
                   ok ? path : hub_tr("路径过长", "パスが長すぎます", "Path is too long"));
        break;
    }
    case DETAIL_BOOT:
        hub_push(app, "details.boot", game);
        break;
    case DETAIL_ENCODING:
        hub_push(app, "details.encoding", game);
        break;
    case DETAIL_UPSCALER:
        hub_push(app, "details.upscaler", game);
        break;
    case DETAIL_FONT_SCALE:
        hub_push(app, "details.font_scale", game);
        break;
    case DETAIL_ACTION:
    default:
        if (row->action) {
            cached_actions_valid = false;
            hub_push(app, row->action->screen_id, game);
        }
        break;
    }
    return true;
}

static HubItem boot_item(const void *unused, size_t index)
{
    (void)unused;
    return (HubItem){index ? entries.names[index - 1] : default_entry_label(),
                     index == selected ? hub_tr("当前已选", "選択中", "Selected") : NULL};
}

static void boot_draw(HubApp *app, size_t *focus, const HubGame *game)
{
    if (*focus > entries.count)
        *focus = selected;
    hub_heading(app, hub_tr("启动入口", "起動エントリ", "Launch entry"), game->name);
    hub_list(app, entries.count + 1, *focus, boot_item, NULL);
    hub_hints_extra(app, hub_tr("选择", "決定", "Select"), hub_tr("返回", "戻る", "Back"),
                    NULL, NULL, entries.count + 1 > 5);
}

static bool boot_input(HubApp *app, size_t *focus, const HubGame *game, HubInput event)
{
    if (event != HUB_CONFIRM)
        return hub_move_focus(focus, entries.count + 1, 1, 5, event);
    if (*focus > entries.count)
        return true;
    char dir[HUB_PATH_SIZE];
    const char *entry = *focus ? entries.names[*focus - 1] : "";
    if (*focus != selected && (!hub_game_path(hub_root(), game, dir) || !hub_game_boot_set(dir, entry))) {
        hub_dialog(app,
                   hub_tr("无法保存启动入口", "起動エントリを保存できません", "Could not save launch entry"),
                   hub_tr("请检查存储目录是否可写。", "ストレージが書き込み可能か確認してください。", "Check that storage is writable."));
        return true;
    }
    selected = *focus;
    hub_pop(app);
    return true;
}

static HubItem encoding_item(const void *unused, size_t index)
{
    (void)unused;
    return (HubItem){encoding_display_label((HubTextEncoding)index),
                     index == (size_t)selected_encoding ? hub_tr("当前已选", "選択中", "Selected") : NULL};
}

static void encoding_draw(HubApp *app, size_t *focus, const HubGame *game)
{
    if (*focus >= HUB_ENCODING_COUNT)
        *focus = (size_t)selected_encoding;
    hub_heading(app, hub_tr("文字编码", "文字コード", "Text encoding"), game->name);
    hub_list(app, HUB_ENCODING_COUNT, *focus, encoding_item, NULL);
    hub_hints(app, hub_tr("选择", "決定", "Select"), hub_tr("返回", "戻る", "Back"), NULL);
}

static bool encoding_input(HubApp *app, size_t *focus, const HubGame *game, HubInput event)
{
    if (event != HUB_CONFIRM)
        return hub_move_focus(focus, HUB_ENCODING_COUNT, 1, 5, event);
    if (*focus >= HUB_ENCODING_COUNT)
        return true;
    char dir[HUB_PATH_SIZE];
    HubTextEncoding next = (HubTextEncoding)*focus;
    if (next != selected_encoding &&
        (!hub_game_path(hub_root(), game, dir) || !hub_game_encoding_set(dir, next))) {
        hub_dialog(app,
                   hub_tr("无法保存文字编码", "文字コードを保存できません", "Could not save text encoding"),
                   hub_tr("请检查存储目录是否可写。", "ストレージが書き込み可能か確認してください。", "Check that storage is writable."));
        return true;
    }
    selected_encoding = next;
    hub_pop(app);
    return true;
}

typedef enum {
    UP_ROW_PRESET,
    UP_ROW_MODE,
    UP_ROW_STRENGTH,
    UP_ROW_DEBLUR,
    UP_ROW_EDGE_THRESHOLD,
    UP_ROW_SOFTNESS,
    UP_ROW_ANTI_RING,
    UP_ROW_VIBRANCE,
    UP_ROW_GAMMA,
    UP_ROW_MIN_SCALE,
    UP_ROW_RESET,
} UpscalerRowKind;

static size_t upscaler_build_rows(UpscalerRowKind rows[UPSCALER_MAX_ROWS])
{
    size_t n = 0;
    rows[n++] = UP_ROW_PRESET;
    rows[n++] = UP_ROW_MODE;
    if (selected_upscaler.mode != HUB_UPSCALER_DEFAULT) {
        if (hub_upscaler_supports_strength(selected_upscaler.mode))
            rows[n++] = UP_ROW_STRENGTH;
        if (hub_upscaler_supports_deblur(selected_upscaler.mode))
            rows[n++] = UP_ROW_DEBLUR;
        if (hub_upscaler_supports_edge_threshold(selected_upscaler.mode))
            rows[n++] = UP_ROW_EDGE_THRESHOLD;
        if (hub_upscaler_supports_softness(selected_upscaler.mode))
            rows[n++] = UP_ROW_SOFTNESS;
        if (hub_upscaler_supports_anti_ring(selected_upscaler.mode))
            rows[n++] = UP_ROW_ANTI_RING;
        rows[n++] = UP_ROW_VIBRANCE;
        rows[n++] = UP_ROW_GAMMA;
        rows[n++] = UP_ROW_MIN_SCALE;
        rows[n++] = UP_ROW_RESET;
    }
    return n;
}

static HubItem upscaler_item(const void *data, size_t index)
{
    const UpscalerRowKind *rows = data;
    UpscalerRowKind kind = rows[index];
    switch (kind) {
    case UP_ROW_PRESET: {
        int match = upscaler_matching_preset(&selected_upscaler);
        const char *val = match >= 0
            ? hub_tr(upscaler_presets[match].zh, upscaler_presets[match].ja, upscaler_presets[match].en)
            : hub_tr("自定义", "カスタム", "Custom");
        return (HubItem){hub_tr("场景预设", "プリセット", "Scene preset"), val};
    }
    case UP_ROW_MODE:
        return (HubItem){hub_tr("超分算法", "アルゴリズム", "Algorithm"),
                         upscaler_display_label(selected_upscaler.mode)};
    case UP_ROW_STRENGTH: {
        snprintf(upscaler_value_bufs[index], sizeof(upscaler_value_bufs[index]), "%d%%", selected_upscaler.strength);
        const char *title = (selected_upscaler.mode == HUB_UPSCALER_LANCZOS ||
                             selected_upscaler.mode == HUB_UPSCALER_CATMULL_ROM)
            ? hub_tr("后置微锐化", "後処理シャープ化", "Post-sharpening")
            : selected_upscaler.mode == HUB_UPSCALER_XBRZ
            ? hub_tr("矢量融合强度", "ベクター補完強度", "Vector blend strength")
            : hub_tr("锐化增强强度", "シャープ強調強度", "Enhancement strength");
        return (HubItem){title, upscaler_value_bufs[index]};
    }
    case UP_ROW_DEBLUR:
        snprintf(upscaler_value_bufs[index], sizeof(upscaler_value_bufs[index]), "%d%%", selected_upscaler.deblur);
        return (HubItem){hub_tr("边缘去模糊", "エッジ復元 / 線細化", "Line deblur"),
                         upscaler_value_bufs[index]};
    case UP_ROW_EDGE_THRESHOLD:
        snprintf(upscaler_value_bufs[index], sizeof(upscaler_value_bufs[index]), "%d%%",
                 selected_upscaler.edge_threshold);
        return (HubItem){hub_tr("边缘降噪阈值", "エッジノイズ閾値", "Edge noise threshold"),
                         upscaler_value_bufs[index]};
    case UP_ROW_SOFTNESS:
        snprintf(upscaler_value_bufs[index], sizeof(upscaler_value_bufs[index]), "%d%%",
                 selected_upscaler.softness);
        return (HubItem){hub_tr("画面柔和度", "ソフトネス", "Softness"),
                         upscaler_value_bufs[index]};
    case UP_ROW_ANTI_RING:
        return (HubItem){hub_tr("抗振铃保护", "アンチリンギング保護", "Anti-ringing"),
                         selected_upscaler.anti_ring
                             ? hub_tr("开启", "オン", "On")
                             : hub_tr("关闭", "オフ", "Off")};
    case UP_ROW_VIBRANCE:
        if (selected_upscaler.vibrance > 0)
            snprintf(upscaler_value_bufs[index], sizeof(upscaler_value_bufs[index]), "+%d%%",
                     selected_upscaler.vibrance);
        else
            snprintf(upscaler_value_bufs[index], sizeof(upscaler_value_bufs[index]), "%d%%",
                     selected_upscaler.vibrance);
        return (HubItem){hub_tr("色彩鲜艳度", "自然な彩度", "Natural vibrance"),
                         upscaler_value_bufs[index]};
    case UP_ROW_GAMMA:
        snprintf(upscaler_value_bufs[index], sizeof(upscaler_value_bufs[index]), "%.2f",
                 selected_upscaler.gamma_pct / 100.0);
        return (HubItem){hub_tr("伽马校正", "ガンマ補正", "Gamma"),
                         upscaler_value_bufs[index]};
    case UP_ROW_MIN_SCALE:
        snprintf(upscaler_value_bufs[index], sizeof(upscaler_value_bufs[index]), "%.2fx",
                 selected_upscaler.min_scale_pct / 100.0);
        return (HubItem){hub_tr("最低生效倍率", "最小適用倍率", "Min scale threshold"),
                         upscaler_value_bufs[index]};
    case UP_ROW_RESET:
    default:
        return (HubItem){hub_tr("恢复默认设置", "標準に戻す", "Restore default"),
                         hub_tr("关闭超分", "オフ", "Disable")};
    }
}

static void upscaler_draw(HubApp *app, size_t *focus, const HubGame *game)
{
    UpscalerRowKind rows[UPSCALER_MAX_ROWS];
    size_t count = upscaler_build_rows(rows);
    if (*focus >= count)
        *focus = count - 1;
    hub_heading(app, upscaler_title(), game->name);
    hub_list(app, count, *focus, upscaler_item, rows);
    hub_hints_extra(app,
                    hub_tr("切换 / 调整", "変更 / 調整", "Adjust"),
                    hub_tr("返回", "戻る", "Back"),
                    hub_tr("恢复默认", "初期化", "Reset"),
                    NULL, count > 5);
}

static bool upscaler_persist(HubApp *app, const HubGame *game, const HubUpscalingConfig *next)
{
    char dir[HUB_PATH_SIZE];
    if (!hub_game_path(hub_root(), game, dir) || !hub_game_upscaler_config_set(dir, next)) {
        hub_dialog(app,
                   hub_tr("无法保存超分辨率设置", "アップスケーリング設定を保存できません", "Could not save upscaling setting"),
                   hub_tr("请检查存储目录是否可写。", "ストレージが書き込み可能か確認してください。", "Check that storage is writable."));
        return false;
    }
    selected_upscaler = *next;
    hub_upscaler_normalize(&selected_upscaler);
    return true;
}

static bool upscaler_input(HubApp *app, size_t *focus, const HubGame *game, HubInput event)
{
    UpscalerRowKind rows[UPSCALER_MAX_ROWS];
    size_t count = upscaler_build_rows(rows);
    if (*focus >= count)
        *focus = count - 1;

    if (event == HUB_ACTION) {
        HubUpscalingConfig def = hub_upscaler_defaults(HUB_UPSCALER_DEFAULT);
        upscaler_persist(app, game, &def);
        return true;
    }

    if (event != HUB_CONFIRM && event != HUB_LEFT && event != HUB_RIGHT)
        return hub_move_focus(focus, count, 1, 5, event);

    int delta = event == HUB_LEFT ? -1 : 1;
    HubUpscalingConfig next = selected_upscaler;
    switch (rows[*focus]) {
    case UP_ROW_PRESET: {
        int cur = upscaler_matching_preset(&selected_upscaler);
        int idx = cur < 0
            ? (delta > 0 ? 1 : (int)UPSCALER_PRESET_COUNT - 1)
            : (cur + delta + (int)UPSCALER_PRESET_COUNT) % (int)UPSCALER_PRESET_COUNT;
        next = upscaler_presets[idx].cfg;
        break;
    }
    case UP_ROW_MODE: {
        int m = ((int)selected_upscaler.mode + delta + (int)HUB_UPSCALER_COUNT) % (int)HUB_UPSCALER_COUNT;
        next = hub_upscaler_defaults((HubUpscaler)m);
        break;
    }
    case UP_ROW_STRENGTH: {
        int s = selected_upscaler.strength + delta * 10;
        if (event == HUB_CONFIRM && s > 200) s = 0;
        if (s < 0) s = 0;
        if (s > 200) s = 200;
        next.strength = s;
        break;
    }
    case UP_ROW_DEBLUR: {
        int d = selected_upscaler.deblur + delta * 10;
        if (event == HUB_CONFIRM && d > 100) d = 0;
        if (d < 0) d = 0;
        if (d > 100) d = 100;
        next.deblur = d;
        break;
    }
    case UP_ROW_EDGE_THRESHOLD: {
        int e = selected_upscaler.edge_threshold + delta * 10;
        if (event == HUB_CONFIRM && e > 100) e = 0;
        if (e < 0) e = 0;
        if (e > 100) e = 100;
        next.edge_threshold = e;
        break;
    }
    case UP_ROW_SOFTNESS: {
        int sf = selected_upscaler.softness + delta * 10;
        if (event == HUB_CONFIRM && sf > 100) sf = 0;
        if (sf < 0) sf = 0;
        if (sf > 100) sf = 100;
        next.softness = sf;
        break;
    }
    case UP_ROW_ANTI_RING:
        next.anti_ring = !selected_upscaler.anti_ring;
        break;
    case UP_ROW_VIBRANCE: {
        int v = selected_upscaler.vibrance + delta * 5;
        if (event == HUB_CONFIRM && v > 50) v = -50;
        if (v < -50) v = -50;
        if (v > 50) v = 50;
        next.vibrance = v;
        break;
    }
    case UP_ROW_GAMMA: {
        int g = selected_upscaler.gamma_pct + delta * 5;
        if (event == HUB_CONFIRM && g > 130) g = 70;
        if (g < 70) g = 70;
        if (g > 130) g = 130;
        next.gamma_pct = g;
        break;
    }
    case UP_ROW_MIN_SCALE: {
        int ms = selected_upscaler.min_scale_pct + delta * 10;
        if (event == HUB_CONFIRM && ms > 200) ms = 100;
        if (ms < 100) ms = 100;
        if (ms > 200) ms = 200;
        next.min_scale_pct = ms;
        break;
    }
    case UP_ROW_RESET:
        if (event != HUB_CONFIRM)
            return true;
        next = hub_upscaler_defaults(HUB_UPSCALER_DEFAULT);
        break;
    }
    hub_upscaler_normalize(&next);
    upscaler_persist(app, game, &next);
    return true;
}

typedef enum {
    FONT_ROW_SCALE = 0,
    FONT_ROW_LETTER = 1,
    FONT_ROW_LINE = 2,
    FONT_ROW_OVERFLOW = 3,
    FONT_ROW_RESET = 4,
} FontAdjRowKind;

static HubItem font_scale_item(const void *unused, size_t index)
{
    (void)unused;
    switch ((FontAdjRowKind)index) {
    case FONT_ROW_SCALE:
        if (selected_font_adj.font_scale_pct == HUB_FONT_SCALE_DEFAULT) {
            snprintf(font_adj_value_bufs[index], sizeof(font_adj_value_bufs[index]), "%d%% (%s)",
                     selected_font_adj.font_scale_pct, hub_tr("默认", "既定", "Default"));
        } else {
            snprintf(font_adj_value_bufs[index], sizeof(font_adj_value_bufs[index]), "%d%%",
                     selected_font_adj.font_scale_pct);
        }
        return (HubItem){hub_tr("字体大小", "文字サイズ", "Font size"),
                         font_adj_value_bufs[index]};
    case FONT_ROW_LETTER:
        snprintf(font_adj_value_bufs[index], sizeof(font_adj_value_bufs[index]), "%d%%",
                 selected_font_adj.letter_spacing_pct);
        return (HubItem){hub_tr("字间距", "字間", "Letter spacing"),
                         font_adj_value_bufs[index]};
    case FONT_ROW_LINE:
        snprintf(font_adj_value_bufs[index], sizeof(font_adj_value_bufs[index]), "%d%%",
                 selected_font_adj.line_spacing_pct);
        return (HubItem){hub_tr("行间距", "行間", "Line spacing"),
                         font_adj_value_bufs[index]};
    case FONT_ROW_OVERFLOW:
        return (HubItem){hub_tr("防文本溢出保护", "はみ出し防止", "Overflow guard"),
                         selected_font_adj.overflow_guard
                             ? hub_tr("开启", "オン", "On")
                             : hub_tr("关闭", "オフ", "Off")};
    case FONT_ROW_RESET:
    default:
        return (HubItem){hub_tr("恢复默认设置", "標準に戻す", "Restore default"), "100%"};
    }
}

static void font_scale_draw(HubApp *app, size_t *focus, const HubGame *game)
{
    if (*focus >= FONT_ADJ_ROW_COUNT)
        *focus = 0;
    hub_heading(app, hub_tr("字体与排版", "文字サイズ・組版", "Font & typography"), game->name);
    hub_list(app, FONT_ADJ_ROW_COUNT, *focus, font_scale_item, NULL);
    hub_hints_extra(app,
                    hub_tr("切换 / 调整", "変更 / 調整", "Adjust"),
                    hub_tr("返回", "戻る", "Back"),
                    hub_tr("恢复默认", "初期化", "Reset"),
                    NULL, false);
}

static bool font_adj_persist(HubApp *app, const HubGame *game, const HubFontAdjustmentConfig *next)
{
    char dir[HUB_PATH_SIZE];
    HubFontAdjustmentConfig norm = *next;
    hub_font_adj_normalize(&norm);
    if (!hub_game_path(hub_root(), game, dir) || !hub_game_font_adj_set(dir, "default", &norm)) {
        hub_dialog(app,
                   hub_tr("无法保存字体大小", "文字サイズを保存できません", "Could not save font size"),
                   hub_tr("请检查存储目录是否可写。", "ストレージが書き込み可能か確認してください。", "Check that storage is writable."));
        return false;
    }
    selected_font_adj = norm;
    if (game->engine == HUB_XSYSTEM4)
        sync_sys4_display_json_font(game, norm.font_scale_pct);
    return true;
}

static bool font_scale_input(HubApp *app, size_t *focus, const HubGame *game, HubInput event)
{
    if (*focus >= FONT_ADJ_ROW_COUNT)
        *focus = 0;
    if (event == HUB_ACTION) {
        HubFontAdjustmentConfig def = hub_font_adj_defaults();
        font_adj_persist(app, game, &def);
        return true;
    }
    if (event != HUB_CONFIRM && event != HUB_LEFT && event != HUB_RIGHT)
        return hub_move_focus(focus, FONT_ADJ_ROW_COUNT, 1, 5, event);

    int delta = event == HUB_LEFT ? -1 : 1;
    HubFontAdjustmentConfig next = selected_font_adj;
    switch ((FontAdjRowKind)*focus) {
    case FONT_ROW_SCALE: {
        int v = selected_font_adj.font_scale_pct + delta * 5;
        if (event == HUB_CONFIRM && v > HUB_FONT_SCALE_MAX)
            v = HUB_FONT_SCALE_MIN;
        if (v < HUB_FONT_SCALE_MIN) v = HUB_FONT_SCALE_MIN;
        if (v > HUB_FONT_SCALE_MAX) v = HUB_FONT_SCALE_MAX;
        next.font_scale_pct = v;
        break;
    }
    case FONT_ROW_LETTER: {
        int v = selected_font_adj.letter_spacing_pct + delta * 5;
        if (event == HUB_CONFIRM && v > HUB_FONT_SPACING_MAX)
            v = HUB_FONT_SPACING_MIN;
        if (v < HUB_FONT_SPACING_MIN) v = HUB_FONT_SPACING_MIN;
        if (v > HUB_FONT_SPACING_MAX) v = HUB_FONT_SPACING_MAX;
        next.letter_spacing_pct = v;
        break;
    }
    case FONT_ROW_LINE: {
        int v = selected_font_adj.line_spacing_pct + delta * 5;
        if (event == HUB_CONFIRM && v > HUB_FONT_SPACING_MAX)
            v = HUB_FONT_SPACING_MIN;
        if (v < HUB_FONT_SPACING_MIN) v = HUB_FONT_SPACING_MIN;
        if (v > HUB_FONT_SPACING_MAX) v = HUB_FONT_SPACING_MAX;
        next.line_spacing_pct = v;
        break;
    }
    case FONT_ROW_OVERFLOW:
        next.overflow_guard = !selected_font_adj.overflow_guard;
        break;
    case FONT_ROW_RESET:
        if (event != HUB_CONFIRM)
            return true;
        next = hub_font_adj_defaults();
        break;
    }
    font_adj_persist(app, game, &next);
    return true;
}

bool hub_register_details_screen(HubApp *app)
{
    static const HubScreen screen = {"details", draw, input};
    static const HubScreen boot = {"details.boot", boot_draw, boot_input};
    static const HubScreen encoding = {"details.encoding", encoding_draw, encoding_input};
    static const HubScreen upscaler = {"details.upscaler", upscaler_draw, upscaler_input};
    static const HubScreen font_scale = {"details.font_scale", font_scale_draw, font_scale_input};
    return hub_register_screen(app, &screen) &&
           hub_register_screen(app, &boot) &&
           hub_register_screen(app, &encoding) &&
           hub_register_screen(app, &upscaler) &&
           hub_register_screen(app, &font_scale);
}
