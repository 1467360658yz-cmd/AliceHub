#include "hub.h"
#include "platform.h"

#include <stdint.h>
#include <string.h>

static char query[257];
static char selected_id[HUB_ID_SIZE];

enum { ONLINE_DOWNLOAD, FIRST_GAME, GAME_COLUMNS = 4 };

typedef struct {
    const HubLibrary *library;
    size_t count;
} LibraryView;

static LibraryView library_view(HubApp *app)
{
    LibraryView view = {.library = hub_library(app)};
    if (!*query)
        view.count = view.library->count;
    else
        for (size_t i = 0; i < view.library->count; ++i)
            view.count += hub_game_matches(&view.library->games[i], query);
    return view;
}

static const HubGame *game_at(const LibraryView *view, size_t index)
{
    if (index >= view->count)
        return NULL;
    if (!*query)
        return &view->library->games[index];
    for (size_t i = 0; i < view->library->count; ++i) {
        const HubGame *game = &view->library->games[i];
        if (hub_game_matches(game, query) && !index--)
            return game;
    }
    return NULL;
}

static HubItem game_item(const void *data, size_t index)
{
    const HubGame *game = game_at(data, index);
    return (HubItem){game->name, hub_engines[game->engine].label};
}

static bool game_artwork(const void *data, size_t index, char key[HUB_PATH_SIZE])
{
    return hub_game_path(hub_root(), game_at(data, index), key);
}

static size_t find_focus(const LibraryView *view, const char *id)
{
    if (*id) {
        size_t index = 0;
        for (size_t i = 0; i < view->library->count; ++i) {
            const HubGame *game = &view->library->games[i];
            if (hub_game_matches(game, query)) {
                if (!strcmp(game->instance_id, id))
                    return FIRST_GAME + index;
                ++index;
            }
        }
    }
    return ONLINE_DOWNLOAD;
}

static void search(HubApp *app, size_t *focus)
{
    char text[65] = {0};
    if (hub_text_prompt(app,
                        hub_tr("搜索游戏库", "ゲームを検索", "Search your games"),
                        hub_tr("输入游戏名称的一部分", "ゲーム名の一部を入力", "Enter part of a game name"),
                        query, false, text, sizeof(text))) {
        snprintf(query, sizeof(query), "%s", text);
        *focus = library_view(app).count ? FIRST_GAME : ONLINE_DOWNLOAD;
    }
}

static void draw(HubApp *app, size_t *focus, const HubGame *unused)
{
    (void)unused;
    const LibraryView view = library_view(app);
    if (*focus == (size_t)-1) {
        *focus = find_focus(&view, *selected_id ? selected_id : hub_returned_instance(app));
        *selected_id = 0;
    }
    if (*focus > view.count)
        *focus = view.count;
    char subtitle[sizeof(query) + 80];
    const char *sort = hub_settings(app)->sort == HUB_SORT_ENGINE
        ? hub_tr("按引擎", "エンジン順", "ENGINE")
        : hub_tr("按名称", "名前順", "NAME");
    if (*query)
        snprintf(subtitle, sizeof(subtitle),
                 hub_tr("搜索：%s  /  排序：%s", "検索: %s  /  並び順: %s", "SEARCH: %s  /  SORT: %s"),
                 query, sort);
    else
        snprintf(subtitle, sizeof(subtitle),
                 hub_tr("全部引擎  /  排序：%s", "全エンジン  /  並び順: %s", "ALL ENGINES  /  SORT: %s"),
                 sort);
    hub_library_heading(app, subtitle, *focus == ONLINE_DOWNLOAD);
    if (*query && !view.count) {
#ifdef ALICEHUB_VITA
        char empty_hint[128];
        const char *back_btn = hub_vita_confirm_is_circle() ? "×" : "○";
        snprintf(empty_hint, sizeof(empty_hint),
                 hub_tr("按 □ 修改搜索关键词，或按 %s 清空搜索。",
                        "□ で検索語を変更、または %s でクリアします。",
                        "Press □ to edit your search or %s to clear it."),
                 back_btn);
        hub_empty(app,
                  hub_tr("没有匹配的游戏", "一致するゲームがありません", "No matching games"),
                  empty_hint);
#else
        hub_empty(app,
                  hub_tr("没有匹配的游戏", "一致するゲームがありません", "No matching games"),
                  hub_tr("按 X 修改搜索关键词，或按 B 清空搜索。",
                         "X で検索語を変更、または B でクリアします。",
                         "Press X to edit your search or B to clear it."));
#endif
    } else
        hub_grid_art(app, view.count, *focus == ONLINE_DOWNLOAD ? SIZE_MAX : *focus - FIRST_GAME,
                     game_item, game_artwork, &view);
    hub_hints_extra(app,
                    *focus == ONLINE_DOWNLOAD ? hub_tr("打开", "開く", "Open") : hub_tr("详情", "詳細", "Details"),
                    *query ? hub_tr("清空", "クリア", "Clear") : hub_tr("退出", "終了", "Exit"),
                    hub_tr("搜索", "検索", "Search"),
                    hub_tr("设置", "設定", "Settings"),
                    view.count > GAME_COLUMNS);
}

static bool input(HubApp *app, size_t *focus, const HubGame *unused, HubInput event)
{
    (void)unused;
    if (event == HUB_ACTION) {
        search(app, focus);
        return true;
    }
    if (event == HUB_BACK && *query) {
        *query = 0;
        *focus = ONLINE_DOWNLOAD;
        return true;
    }
    const LibraryView view = library_view(app);
    if (event == HUB_CONFIRM && *focus == ONLINE_DOWNLOAD)
        return hub_push(app, "online.catalog", NULL);
    if (event == HUB_CONFIRM || event == HUB_SECONDARY) {
        const HubGame *game = *focus == ONLINE_DOWNLOAD ? NULL : game_at(&view, *focus - FIRST_GAME);
        if (event == HUB_CONFIRM && !game)
            return false;
        if (event == HUB_CONFIRM ? hub_push(app, "details", game) : hub_push(app, "settings", NULL)) {
            snprintf(selected_id, sizeof(selected_id), "%s", game ? game->instance_id : "");
            *focus = (size_t)-1;
        }
        return true;
    }
    if (*focus == ONLINE_DOWNLOAD) {
        if (view.count && (event == HUB_DOWN || event == HUB_NEXT_PAGE)) {
            *focus = FIRST_GAME;
            return true;
        }
        return false;
    }
    size_t game = *focus - FIRST_GAME;
    if (event == HUB_UP && game < GAME_COLUMNS) {
        *focus = ONLINE_DOWNLOAD;
        return true;
    }
    if (!hub_move_focus(&game, view.count, GAME_COLUMNS, GAME_COLUMNS, event))
        return false;
    *focus = FIRST_GAME + game;
    return true;
}

bool hub_register_library_screen(HubApp *app)
{
    static const HubScreen screen = {"library", draw, input};
    return hub_register_screen(app, &screen);
}
