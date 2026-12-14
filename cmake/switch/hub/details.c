#include "hub.h"
#include "platform.h"

#include <string.h>

enum { PLAY, GAME_FOLDER, SAVE_FOLDER, STATIC_COUNT };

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
    case HUB_UPSCALER_LANCZOS: return "Lanczos";
    case HUB_UPSCALER_NEAREST: return hub_tr("最近邻", "最近傍補間", "Nearest neighbor");
    default: return hub_tr("默认", "既定", "Default");
    }
}

static HubBootEntries entries;
static bool loaded;
static size_t selected;
static HubTextEncoding selected_encoding;
static HubUpscaler selected_upscaler;
static const HubActionEntry *cached_actions[32];
static size_t cached_action_count;
static bool cached_actions_valid;

void hub_details_invalidate(void)
{
    hub_boot_entries_free(&entries);
    loaded = false;
    selected = 0;
    selected_encoding = HUB_ENCODING_AUTO;
    selected_upscaler = HUB_UPSCALER_DEFAULT;
    cached_action_count = 0;
    cached_actions_valid = false;
}

static bool supports_encoding_override(const HubGame *game)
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
    selected_upscaler = hub_game_upscaler_get(dir);
    if (game->engine != HUB_XSYSTEM4 ||
        !hub_system4_boot_entries(dir, &entries) || !hub_game_boot_get(dir, entry))
        return;
    for (size_t i = 0; i < entries.count; ++i)
        if (!strcmp(entries.names[i], entry)) {
            selected = i + 1;
            break;
        }
}

static size_t boot_row_index(void)
{
    return STATIC_COUNT;
}

static size_t encoding_row_index(void)
{
    return STATIC_COUNT + (entries.count != 0);
}

static size_t upscaler_row_index(const HubGame *game)
{
    return encoding_row_index() + (supports_encoding_override(game) ? 1 : 0);
}

static size_t first_action(const HubGame *game)
{
    return upscaler_row_index(game) + 1;
}

typedef struct {
    HubApp *app;
    const HubGame *game;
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

static HubItem item(const void *data, size_t index)
{
    const Details *details = data;
    switch (index) {
    case PLAY: return (HubItem){hub_tr("启动游戏", "ゲームを起動", "Start game"), NULL};
    case GAME_FOLDER: return (HubItem){hub_tr("游戏目录", "ゲームフォルダー", "Game folder"), hub_storage_label()};
    case SAVE_FOLDER: return (HubItem){hub_tr("存档目录", "セーブフォルダー", "Save folder"), hub_storage_label()};
    default:
        if (entries.count != 0 && index == boot_row_index())
            return (HubItem){
                hub_tr("启动入口", "起動エントリ", "Launch entry"),
                selected ? entries.names[selected - 1] : default_entry_label()
            };
        if (supports_encoding_override(details->game) && index == encoding_row_index())
            return (HubItem){
                hub_tr("文字编码", "文字コード", "Text encoding"),
                encoding_display_label(selected_encoding)
            };
        if (index == upscaler_row_index(details->game))
            return (HubItem){upscaler_title(), upscaler_display_label(selected_upscaler)};
    }
    size_t action_index = index - first_action(details->game);
    const HubActionEntry *entry = action_index < cached_action_count ? cached_actions[action_index] : NULL;
    return (HubItem){hub_action_label(entry), NULL};
}

static size_t count_actions(HubApp *app, const HubGame *game)
{
    ensure_actions(app, game);
    return cached_action_count + first_action(game);
}

static void draw(HubApp *app, size_t *focus, const HubGame *game)
{
    if (!game)
        return;
    if (*focus == (size_t)-1)
        hub_details_invalidate();
    if (!loaded)
        load_entries(game);
    size_t count = count_actions(app, game);
    if (*focus >= count)
        *focus = 0;
    Details details = {app, game};
    char subtitle[64];
    snprintf(subtitle, sizeof(subtitle), "%s  /  %s",
             hub_engines[game->engine].label,
             hub_tr("本地游戏", "ローカルゲーム", "LOCAL GAME"));
    hub_heading(app, game->name, subtitle);
    hub_list(app, count, *focus, item, &details);
    hub_hints_extra(app,
                    *focus == PLAY ? hub_tr("启动", "起動", "Start") : hub_tr("打开", "開く", "Open"),
                    hub_tr("返回", "戻る", "Back"), NULL, NULL, count > 5);
}

static bool input(HubApp *app, size_t *focus, const HubGame *game, HubInput event)
{
    if (!game)
        return false;
    if (event == HUB_BACK) {
        hub_details_invalidate();
        return false;
    }
    if (event != HUB_CONFIRM)
        return hub_move_focus(focus, count_actions(app, game), 1, 5, event);
    if (*focus == PLAY)
        hub_launch(app, game);
    else if (*focus == GAME_FOLDER || *focus == SAVE_FOLDER) {
        char path[HUB_PATH_SIZE];
        bool is_game = *focus == GAME_FOLDER;
        bool ok = is_game ? hub_game_path(hub_root(), game, path) : hub_game_save_path(hub_root(), game, path);
        hub_dialog(app,
                   is_game ? hub_tr("游戏目录", "ゲームフォルダー", "Game folder")
                           : hub_tr("存档目录", "セーブフォルダー", "Save folder"),
                   ok ? path : hub_tr("路径过长", "パスが長すぎます", "Path is too long"));
    } else if (entries.count != 0 && *focus == boot_row_index()) {
        hub_push(app, "details.boot", game);
    } else if (supports_encoding_override(game) && *focus == encoding_row_index()) {
        hub_push(app, "details.encoding", game);
    } else if (*focus == upscaler_row_index(game)) {
        hub_push(app, "details.upscaler", game);
    } else {
        ensure_actions(app, game);
        size_t action_index = *focus - first_action(game);
        const HubActionEntry *entry = action_index < cached_action_count ? cached_actions[action_index] : NULL;
        if (entry) {
            cached_actions_valid = false;
            hub_push(app, entry->screen_id, game);
        }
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

static HubItem upscaler_item(const void *unused, size_t index)
{
    (void)unused;
    return (HubItem){upscaler_display_label((HubUpscaler)index),
                     index == (size_t)selected_upscaler ? hub_tr("当前已选", "選択中", "Selected") : NULL};
}

static void upscaler_draw(HubApp *app, size_t *focus, const HubGame *game)
{
    if (*focus >= HUB_UPSCALER_COUNT)
        *focus = (size_t)selected_upscaler;
    hub_heading(app, upscaler_title(), game->name);
    hub_list(app, HUB_UPSCALER_COUNT, *focus, upscaler_item, NULL);
    hub_hints(app, hub_tr("选择", "決定", "Select"), hub_tr("返回", "戻る", "Back"), NULL);
}

static bool upscaler_input(HubApp *app, size_t *focus, const HubGame *game, HubInput event)
{
    if (event != HUB_CONFIRM)
        return hub_move_focus(focus, HUB_UPSCALER_COUNT, 1, 5, event);
    if (*focus >= HUB_UPSCALER_COUNT)
        return true;
    char dir[HUB_PATH_SIZE];
    HubUpscaler next = (HubUpscaler)*focus;
    if (next != selected_upscaler &&
        (!hub_game_path(hub_root(), game, dir) || !hub_game_upscaler_set(dir, next))) {
        hub_dialog(app,
                   hub_tr("无法保存超分辨率设置", "アップスケーリング設定を保存できません", "Could not save upscaling setting"),
                   hub_tr("请检查存储目录是否可写。", "ストレージが書き込み可能か確認してください。", "Check that storage is writable."));
        return true;
    }
    selected_upscaler = next;
    hub_pop(app);
    return true;
}

bool hub_register_details_screen(HubApp *app)
{
    static const HubScreen screen = {"details", draw, input};
    static const HubScreen boot = {"details.boot", boot_draw, boot_input};
    static const HubScreen encoding = {"details.encoding", encoding_draw, encoding_input};
    static const HubScreen upscaler = {"details.upscaler", upscaler_draw, upscaler_input};
    return hub_register_screen(app, &screen) &&
           hub_register_screen(app, &boot) &&
           hub_register_screen(app, &encoding) &&
           hub_register_screen(app, &upscaler);
}
