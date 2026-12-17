#include "official_store.h"
#include "allcg_saves.h"
#include "official_stores.inc"
#include "platform.h"

#include <stdio.h>
#include <string.h>

#define STORE_VIEW_MAX 32

typedef struct {
    char online_id[64];
    char title[HUB_NAME_SIZE];
    const HubOfficialStoreLink *links;
    size_t count;
    bool resolved;
    bool resolved_from_game;
    char resolved_instance[HUB_ID_SIZE];
    char resolved_name[HUB_NAME_SIZE];
} StorePickerState;

typedef struct {
    size_t count;
    char labels[STORE_VIEW_MAX][128];
    char hosts[STORE_VIEW_MAX][128];
} StoreListView;

static StorePickerState state;

static bool normalize_game_id(const char *raw_id, char out[64])
{
    if (!out)
        return false;
    out[0] = '\0';
    if (!raw_id)
        return false;
    while (*raw_id == ' ' || *raw_id == '\t' || *raw_id == '\r' || *raw_id == '\n')
        ++raw_id;
    size_t len = strlen(raw_id);
    while (len > 0 && (raw_id[len - 1] == ' ' || raw_id[len - 1] == '\t' ||
                       raw_id[len - 1] == '\r' || raw_id[len - 1] == '\n'))
        --len;
    if (len == 0 || len >= 64)
        return false;
    for (size_t i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)raw_id[i];
        if (c >= 'A' && c <= 'Z')
            c = (unsigned char)(c - 'A' + 'a');
        out[i] = (char)c;
    }
    out[len] = '\0';
    return true;
}

static const HubOfficialStoreLink *lookup_normalized(const char *raw_id, size_t *out_count)
{
    char norm[64];
    if (!normalize_game_id(raw_id, norm))
        return hub_official_store_lookup(NULL, out_count);
    return hub_official_store_lookup(norm, out_count);
}

const char *hub_official_store_action_label(void)
{
    return hub_tr("支持正版", "正規品を応援", "Support Official");
}

const char *hub_official_store_hint_label(void)
{
    return hub_tr("支持正版", "正規品を応援", "Official");
}

size_t hub_official_store_count_for_id(const char *game_id)
{
    size_t count = 0;
    (void)lookup_normalized(game_id, &count);
    return count;
}

bool hub_official_store_format_label(const char *store, const char *lang,
                                     HubLanguage ui_lang, char *out, size_t cap)
{
    if (!out || cap == 0)
        return false;
    out[0] = '\0';
    if (!store || !*store)
        return false;

    HubLanguage eff = ui_lang == HUB_LANG_AUTO ? hub_effective_language() : ui_lang;
    bool is_zh = eff == HUB_LANG_ZH;
    bool is_ja = eff == HUB_LANG_JA;

    const char *lang_tag;
    if (lang && !strcmp(lang, "zh-Hans"))
        lang_tag = is_zh ? "官方简体中文" : (is_ja ? "公式簡体字中国語" : "Simplified Chinese");
    else if (lang && !strcmp(lang, "zh-Hant"))
        lang_tag = is_zh ? "官方繁体中文" : (is_ja ? "公式繁体字中国語" : "Traditional Chinese");
    else if (lang && !strcmp(lang, "en"))
        lang_tag = is_zh ? "英文版" : (is_ja ? "英語版" : "English");
    else
        lang_tag = is_zh ? "日文原版" : (is_ja ? "日本語版" : "Japanese");

    int written;
    if (!strcmp(store, "dlsite")) {
        written = snprintf(out, cap, "DLsite · %s", lang_tag);
    } else if (!strcmp(store, "steam")) {
        written = snprintf(out, cap, "Steam · %s", lang_tag);
    } else if (!strcmp(store, "fanza")) {
        written = snprintf(out, cap, "%s",
                           is_zh ? "FANZA / DMM · 数字版"
                                 : (is_ja ? "FANZA / DMM・DL版" : "FANZA / DMM · Digital"));
    } else if (!strcmp(store, "mangagamer")) {
        written = snprintf(out, cap, "MangaGamer · %s", lang_tag);
    } else if (!strcmp(store, "gog")) {
        written = snprintf(out, cap, "GOG · %s", lang_tag);
    } else if (!strcmp(store, "johren")) {
        written = snprintf(out, cap, "Johren · %s", lang_tag);
    } else if (!strcmp(store, "jast")) {
        written = snprintf(out, cap, "JAST USA · %s", lang_tag);
    } else if (!strcmp(store, "kagura")) {
        written = snprintf(out, cap, "Kagura Games · %s", lang_tag);
    } else if (!strcmp(store, "dmm_pkg")) {
        written = snprintf(out, cap, "%s",
                           is_zh ? "DMM / FANZA · 合集/实体版"
                                 : (is_ja ? "DMM / FANZA・パッケージ" : "DMM / FANZA · Package"));
    } else if (!strcmp(store, "dlsite_maker")) {
        written = snprintf(out, cap, "%s",
                           is_zh ? "DLsite · AliceSoft 官方社团页"
                                 : (is_ja ? "DLsite・アリスソフト公式ページ"
                                          : "DLsite · AliceSoft Catalog"));
    } else if (!strcmp(store, "alicesoft")) {
        written = snprintf(out, cap, "%s",
                           is_zh ? "AliceSoft 官网"
                                 : (is_ja ? "アリスソフト公式サイト" : "AliceSoft Official Site"));
    } else {
        written = snprintf(out, cap, "%s", store);
    }
    return written > 0 && (size_t)written < cap;
}

static bool has_www_prefix(const char *s)
{
    return (s[0] == 'w' || s[0] == 'W') &&
           (s[1] == 'w' || s[1] == 'W') &&
           (s[2] == 'w' || s[2] == 'W') &&
           s[3] == '.';
}

bool hub_official_store_extract_host(const char *url, char *out, size_t cap)
{
    if (!out || cap == 0)
        return false;
    out[0] = '\0';
    if (!url || !*url)
        return false;

    const char *p = strstr(url, "://");
    p = p ? p + 3 : url;
    if (has_www_prefix(p))
        p += 4;

    size_t len = 0;
    while (p[len] && p[len] != '/' && p[len] != '?' && p[len] != '#')
        ++len;
    if (len == 0)
        return false;
    if (len >= cap)
        len = cap - 1;
    memcpy(out, p, len);
    out[len] = '\0';
    return true;
}

static void ensure_resolved(const HubGame *game)
{
    if (game) {
        if (state.resolved && state.resolved_from_game &&
            !strcmp(state.resolved_instance, game->instance_id) &&
            !strcmp(state.resolved_name, game->name))
            return;

        char slug[64] = {0};
        bool found = hub_allcg_resolve_game_slug(game, hub_root(), slug, sizeof(slug));
        state.links = lookup_normalized(found ? slug : NULL, &state.count);
        snprintf(state.title, sizeof(state.title), "%s", game->name);
        snprintf(state.resolved_instance, sizeof(state.resolved_instance), "%s", game->instance_id);
        snprintf(state.resolved_name, sizeof(state.resolved_name), "%s", game->name);
        state.resolved_from_game = true;
        state.resolved = true;
    } else {
        if (state.resolved && !state.resolved_from_game)
            return;
        state.links = lookup_normalized(state.online_id, &state.count);
        state.resolved_instance[0] = '\0';
        state.resolved_name[0] = '\0';
        state.resolved_from_game = false;
        state.resolved = true;
    }
}

bool hub_official_store_open_online(HubApp *app, const char *game_id, const char *title)
{
    snprintf(state.online_id, sizeof(state.online_id), "%s", game_id ? game_id : "");
    snprintf(state.title, sizeof(state.title), "%s",
             (title && *title) ? title : (game_id ? game_id : ""));
    state.resolved = false;
    state.resolved_from_game = false;
    return hub_push(app, HUB_OFFICIAL_STORE_SCREEN, NULL);
}

static HubItem store_list_item(const void *data, size_t index)
{
    const StoreListView *view = data;
    if (!view || index >= view->count)
        return (HubItem){"", NULL};
    return (HubItem){
        view->labels[index],
        view->hosts[index][0] ? view->hosts[index] : NULL,
    };
}

static void store_draw(HubApp *app, size_t *focus, const HubGame *game)
{
    if (*focus == (size_t)-1)
        state.resolved = false;
    ensure_resolved(game);

    size_t count = state.count < STORE_VIEW_MAX ? state.count : STORE_VIEW_MAX;
    if (count == 0) {
        hub_heading(app, hub_official_store_action_label(), state.title);
        hub_empty(app,
                  hub_tr("暂无官方渠道", "公式ストア情報なし", "No official stores"),
                  hub_tr("请访问 AliceSoft 官网了解更多信息。",
                         "詳細はアリスソフト公式サイトをご確認ください。",
                         "Visit the AliceSoft official site for more information."));
        hub_hints_extra(app, NULL, hub_tr("返回", "戻る", "Back"), NULL, NULL, false);
        return;
    }

    if (*focus >= count)
        *focus = 0;

    StoreListView view = {.count = count};
    HubLanguage lang = hub_effective_language();
    for (size_t i = 0; i < count; ++i) {
        const HubOfficialStoreLink *link = &state.links[i];
        hub_official_store_format_label(link->store, link->lang, lang,
                                        view.labels[i], sizeof(view.labels[i]));
        if (!hub_official_store_extract_host(link->url, view.hosts[i], sizeof(view.hosts[i])))
            snprintf(view.hosts[i], sizeof(view.hosts[i]), "%s", link->url ? link->url : "");
    }

    char subtitle[HUB_NAME_SIZE + 96];
    const char *game_label = state.title[0]
        ? state.title
        : hub_tr("官方购买渠道", "公式ストア", "Official stores");
    if (count > 5) {
        unsigned page_num = (unsigned)(*focus / 5u + 1u);
        unsigned page_total = (unsigned)((count + 4u) / 5u);
        snprintf(subtitle, sizeof(subtitle), "%s · %s %u / %u",
                 game_label,
                 hub_tr("页", "ページ", "Page"),
                 page_num, page_total);
    } else {
        snprintf(subtitle, sizeof(subtitle), "%s · %s",
                 game_label,
                 hub_tr("官方购买与主页", "公式ストア・公式サイト", "Official stores & site"));
    }

    hub_heading(app, hub_official_store_action_label(), subtitle);
    hub_list(app, view.count, *focus, store_list_item, &view);
    hub_hints_extra(app,
                    hub_tr("打开链接", "開く", "Open link"),
                    hub_tr("返回", "戻る", "Back"),
                    hub_tr("查看网址", "URLを表示", "View URL"),
                    NULL, count > 5);
}

static bool store_input(HubApp *app, size_t *focus, const HubGame *game, HubInput event)
{
    if (event == HUB_BACK) {
        state.resolved = false;
        return false;
    }
    ensure_resolved(game);
    size_t count = state.count < STORE_VIEW_MAX ? state.count : STORE_VIEW_MAX;
    if (count == 0)
        return false;
    if (*focus >= count)
        *focus = 0;

    if (event == HUB_ACTION) {
        const HubOfficialStoreLink *link = &state.links[*focus];
        char label[128];
        hub_official_store_format_label(link->store, link->lang, hub_effective_language(),
                                        label, sizeof(label));
        hub_dialog(app, label[0] ? label : hub_official_store_action_label(),
                   link->url ? link->url : "");
        return true;
    }

    if (event == HUB_CONFIRM) {
        const HubOfficialStoreLink *link = &state.links[*focus];
        bool ok = hub_open_url(link->url);
        hub_wait_for_release(app);
        if (ok) {
            hub_toast(app, hub_tr("已在浏览器中打开官方链接",
                                  "ブラウザーで公式リンクを開きました",
                                  "Opened official link in browser"));
        } else {
            hub_toast(app, hub_tr("浏览器不可用，请在其他设备打开该链接。",
                                  "ブラウザーを利用できません。他の端末で開いてください。",
                                  "Browser unavailable. Open this URL on another device."));
            hub_dialog(app,
                       hub_tr("浏览器不可用", "ブラウザーを利用できません", "Browser unavailable"),
                       link->url ? link->url : "");
        }
        return true;
    }

    return hub_move_focus(focus, count, 1, 5, event);
}

void hub_register_official_store(HubApp *app)
{
    static const HubScreen screen = {"official.store", store_draw, store_input};
    static const HubActionEntry entry = {
        .screen_id = "official.store",
        .label_fn = hub_official_store_action_label,
    };
    hub_register_screen(app, &screen);
    hub_register_action(app, HUB_DETAIL_ACTION, &entry);
}
