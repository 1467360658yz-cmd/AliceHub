#include "hub.h"
#include "platform.h"

enum { LANGUAGE, SORT, RESCAN, SETTING_ENTRIES };
enum { TAIL_TARGET_FPS, TAIL_VSYNC, TAIL_COUNT };

static const int fps_options[] = {0, 30, 60, 90, 120, 144};
static char auto_language_subtitle[64];
static char fps_subtitle[32];

static const char *language_row_subtitle(HubLanguage setting)
{
    if (setting != HUB_LANG_AUTO)
        return hub_language_name(setting);
    snprintf(auto_language_subtitle, sizeof(auto_language_subtitle), "%s (%s)",
             hub_language_name(HUB_LANG_AUTO),
             hub_language_name(hub_effective_language()));
    return auto_language_subtitle;
}

static const char *fps_row_subtitle(int target_fps)
{
    if (target_fps <= 0)
        return hub_tr("自动", "自動", "Auto");
    snprintf(fps_subtitle, sizeof(fps_subtitle), "%d FPS", target_fps);
    return fps_subtitle;
}

static const char *vsync_row_subtitle(int vsync_mode)
{
    switch (vsync_mode) {
    case HUB_VSYNC_ON: return hub_tr("开启", "オン", "On");
    case HUB_VSYNC_OFF: return hub_tr("关闭", "オフ", "Off");
    default: return hub_tr("自动", "自動", "Auto");
    }
}

static size_t count_action_entries(HubApp *app)
{
    size_t n = 0;
    while (hub_action_entry(app, HUB_SETTING_ENTRY, NULL, n))
        ++n;
    return n;
}

static size_t count_entries(HubApp *app)
{
    return SETTING_ENTRIES + count_action_entries(app) + TAIL_COUNT;
}

static HubItem item(const void *data, size_t index)
{
    HubApp *app = *(HubApp *const *)data;
    if (index == LANGUAGE)
        return (HubItem){
            hub_tr("界面语言", "表示言語", "Language"),
            language_row_subtitle(hub_settings(app)->language)
        };
    if (index == SORT)
        return (HubItem){
            hub_tr("游戏库排序", "ライブラリの並び順", "Library sort order"),
            hub_settings(app)->sort == HUB_SORT_ENGINE
                ? hub_tr("按引擎", "エンジン順", "By engine")
                : hub_tr("按名称", "名前順", "By name")
        };
    if (index == RESCAN)
        return (HubItem){
            hub_tr("重新扫描游戏目录", "ゲームフォルダーを再スキャン", "Rescan game folders"),
            hub_storage_label()
        };
    size_t action_count = count_action_entries(app);
    if (index < SETTING_ENTRIES + action_count) {
        const HubActionEntry *entry = hub_action_entry(app, HUB_SETTING_ENTRY, NULL, index - SETTING_ENTRIES);
        return (HubItem){hub_action_label(entry), NULL};
    }
    size_t tail = index - (SETTING_ENTRIES + action_count);
    if (tail == TAIL_TARGET_FPS)
        return (HubItem){
            hub_tr("目标帧率", "目標フレームレート", "Target FPS"),
            fps_row_subtitle(hub_settings(app)->target_fps)
        };
    return (HubItem){
        hub_tr("垂直同步", "垂直同期 (VSync)", "VSync"),
        vsync_row_subtitle(hub_settings(app)->vsync_mode)
    };
}

static void draw(HubApp *app, size_t *focus, const HubGame *unused)
{
    (void)unused;
    size_t action_count = count_action_entries(app);
    size_t tail_base = SETTING_ENTRIES + action_count;
    size_t count = tail_base + TAIL_COUNT;
    if (*focus >= count)
        *focus = 0;
    hub_heading(app, hub_tr("设置", "設定", "Settings"), hub_tr("全局设置  /  ALICEHUB", "全体設定  /  ALICEHUB", "GLOBAL  /  ALICEHUB"));
    hub_list(app, count, *focus, item, &app);
    bool is_cycle = *focus == SORT || *focus >= tail_base;
    hub_hints_extra(app,
                    is_cycle ? hub_tr("切换", "切替", "Change") : hub_tr("选择", "決定", "Select"),
                    hub_tr("返回", "戻る", "Back"),
                    NULL, NULL, count > 5);
}

static void save_settings_or_dialog(HubApp *app, const HubSettings *next)
{
    if (!hub_apply_settings(app, next))
        hub_dialog(app,
                   hub_tr("无法保存设置", "設定を保存できません", "Could not save settings"),
                   hub_tr("请检查存储目录是否可写。", "ストレージが書き込み可能か確認してください。", "Check that storage is writable."));
}

static void save_language(HubApp *app, HubLanguage next_lang)
{
    HubSettings next = *hub_settings(app);
    if (next.language == next_lang)
        return;
    next.language = next_lang;
    save_settings_or_dialog(app, &next);
}

static int cycle_target_fps(int current, int delta)
{
    size_t count = sizeof(fps_options) / sizeof(*fps_options);
    size_t idx = 0;
    for (size_t i = 0; i < count; ++i) {
        if (fps_options[i] == current) {
            idx = i;
            break;
        }
    }
    return fps_options[(idx + count + (delta < 0 ? count - 1 : 1)) % count];
}

static bool input(HubApp *app, size_t *focus, const HubGame *unused, HubInput event)
{
    (void)unused;
    size_t action_count = count_action_entries(app);
    size_t tail_base = SETTING_ENTRIES + action_count;
    if (*focus == LANGUAGE && (event == HUB_LEFT || event == HUB_RIGHT)) {
        unsigned cur = (unsigned)hub_settings(app)->language;
        unsigned next = (cur + HUB_LANG_COUNT + (event == HUB_LEFT ? -1 : 1)) % HUB_LANG_COUNT;
        save_language(app, (HubLanguage)next);
        return true;
    }
    if (*focus >= tail_base && (event == HUB_LEFT || event == HUB_RIGHT || event == HUB_CONFIRM)) {
        int delta = event == HUB_LEFT ? -1 : 1;
        size_t tail = *focus - tail_base;
        HubSettings next = *hub_settings(app);
        if (tail == TAIL_TARGET_FPS) {
            next.target_fps = cycle_target_fps(next.target_fps, delta);
        } else {
            int cur = next.vsync_mode >= 0 && next.vsync_mode < HUB_VSYNC_COUNT ? next.vsync_mode : 0;
            next.vsync_mode = (cur + HUB_VSYNC_COUNT + delta) % HUB_VSYNC_COUNT;
        }
        save_settings_or_dialog(app, &next);
        return true;
    }
    if (event != HUB_CONFIRM)
        return hub_move_focus(focus, count_entries(app), 1, 5, event);
    if (*focus == LANGUAGE) {
        hub_push(app, "settings.language", NULL);
    } else if (*focus == SORT) {
        HubSettings next = *hub_settings(app);
        next.sort = next.sort == HUB_SORT_ENGINE ? HUB_SORT_NAME : HUB_SORT_ENGINE;
        save_settings_or_dialog(app, &next);
    } else if (*focus == RESCAN) {
        hub_toast(app, hub_refresh_library(app)
            ? hub_tr("游戏库已刷新", "ゲームライブラリを更新しました", "Game library refreshed")
            : hub_tr("无法扫描游戏库", "ゲームライブラリをスキャンできません", "Could not scan the game library"));
    } else if (*focus < tail_base) {
        const HubActionEntry *entry = hub_action_entry(app, HUB_SETTING_ENTRY, NULL, *focus - SETTING_ENTRIES);
        if (entry)
            hub_push(app, entry->screen_id, NULL);
    }
    return true;
}

static HubItem language_item(const void *data, size_t index)
{
    HubApp *app = *(HubApp *const *)data;
    HubLanguage option = (HubLanguage)index;
    bool selected = hub_settings(app)->language == option;
    const char *sub = selected ? hub_tr("当前已选", "選択中", "Selected") : NULL;
    if (option == HUB_LANG_AUTO && !selected) {
        int sys = hub_system_language();
        HubLanguage detected = sys == 2 ? HUB_LANG_ZH : sys == 1 ? HUB_LANG_JA : HUB_LANG_EN;
        sub = hub_language_name(detected);
    }
    return (HubItem){hub_language_name(option), sub};
}

static void language_draw(HubApp *app, size_t *focus, const HubGame *unused)
{
    (void)unused;
    if (*focus >= HUB_LANG_COUNT)
        *focus = (size_t)hub_settings(app)->language;
    hub_heading(app,
                hub_tr("界面语言", "表示言語", "Language"),
                hub_tr("立即生效并自动保存", "すぐに適用され自動保存されます", "Applies immediately and saves automatically"));
    hub_list(app, HUB_LANG_COUNT, *focus, language_item, &app);
    hub_hints_extra(app, hub_tr("选择", "決定", "Select"), hub_tr("返回", "戻る", "Back"), NULL, NULL, false);
}

static bool language_input(HubApp *app, size_t *focus, const HubGame *unused, HubInput event)
{
    (void)unused;
    if (event != HUB_CONFIRM)
        return hub_move_focus(focus, HUB_LANG_COUNT, 1, 5, event);
    if (*focus >= HUB_LANG_COUNT)
        return true;
    save_language(app, (HubLanguage)*focus);
    hub_pop(app);
    return true;
}

bool hub_register_settings_screen(HubApp *app)
{
    static const HubScreen screen = {"settings", draw, input};
    static const HubScreen language = {"settings.language", language_draw, language_input};
    return hub_register_screen(app, &screen) && hub_register_screen(app, &language);
}
