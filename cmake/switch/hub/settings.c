#include "hub.h"
#include "platform.h"

enum { LANGUAGE, SORT, RESCAN, SETTING_ENTRIES };

static char auto_language_subtitle[64];

static const char *language_row_subtitle(HubLanguage setting)
{
    if (setting != HUB_LANG_AUTO)
        return hub_language_name(setting);
    snprintf(auto_language_subtitle, sizeof(auto_language_subtitle), "%s (%s)",
             hub_language_name(HUB_LANG_AUTO),
             hub_language_name(hub_effective_language()));
    return auto_language_subtitle;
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
    const HubActionEntry *entry = hub_action_entry(app, HUB_SETTING_ENTRY, NULL, index - SETTING_ENTRIES);
    return (HubItem){hub_action_label(entry), NULL};
}

static size_t count_entries(HubApp *app)
{
    size_t n = 0;
    while (hub_action_entry(app, HUB_SETTING_ENTRY, NULL, n))
        ++n;
    return n + SETTING_ENTRIES;
}

static void draw(HubApp *app, size_t *focus, const HubGame *unused)
{
    (void)unused;
    size_t count = count_entries(app);
    if (*focus >= count)
        *focus = 0;
    hub_heading(app, hub_tr("设置", "設定", "Settings"), hub_tr("全局设置  /  ALICEHUB", "全体設定  /  ALICEHUB", "GLOBAL  /  ALICEHUB"));
    hub_list(app, count, *focus, item, &app);
    hub_hints_extra(app,
                    *focus == SORT ? hub_tr("切换", "切替", "Change") : hub_tr("选择", "決定", "Select"),
                    hub_tr("返回", "戻る", "Back"),
                    NULL, NULL, count > 5);
}

static void save_language(HubApp *app, HubLanguage next_lang)
{
    HubSettings next = *hub_settings(app);
    if (next.language == next_lang)
        return;
    next.language = next_lang;
    if (!hub_apply_settings(app, &next))
        hub_dialog(app,
                   hub_tr("无法保存设置", "設定を保存できません", "Could not save settings"),
                   hub_tr("请检查存储目录是否可写。", "ストレージが書き込み可能か確認してください。", "Check that storage is writable."));
}

static bool input(HubApp *app, size_t *focus, const HubGame *unused, HubInput event)
{
    (void)unused;
    if (*focus == LANGUAGE && (event == HUB_LEFT || event == HUB_RIGHT)) {
        unsigned cur = (unsigned)hub_settings(app)->language;
        unsigned next = (cur + HUB_LANG_COUNT + (event == HUB_LEFT ? -1 : 1)) % HUB_LANG_COUNT;
        save_language(app, (HubLanguage)next);
        return true;
    }
    if (event != HUB_CONFIRM)
        return hub_move_focus(focus, count_entries(app), 1, 5, event);
    if (*focus == LANGUAGE) {
        hub_push(app, "settings.language", NULL);
    } else if (*focus == SORT) {
        HubSettings next = *hub_settings(app);
        next.sort = next.sort == HUB_SORT_ENGINE ? HUB_SORT_NAME : HUB_SORT_ENGINE;
        if (!hub_apply_settings(app, &next))
            hub_dialog(app,
                       hub_tr("无法保存设置", "設定を保存できません", "Could not save settings"),
                       hub_tr("请检查存储目录是否可写。", "ストレージが書き込み可能か確認してください。", "Check that storage is writable."));
    } else if (*focus == RESCAN) {
        hub_toast(app, hub_refresh_library(app)
            ? hub_tr("游戏库已刷新", "ゲームライブラリを更新しました", "Game library refreshed")
            : hub_tr("无法扫描游戏库", "ゲームライブラリをスキャンできません", "Could not scan the game library"));
    } else {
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
