#include "hub.h"
#include "platform.h"

#include <string.h>

enum { PLAY, GAME_FOLDER, SAVE_FOLDER, STATIC_COUNT };

static const char default_entry[] = "默认启动入口";
static HubBootEntries entries;
static bool loaded;
static size_t selected;
static HubTextEncoding selected_encoding;
static const HubActionEntry *cached_actions[32];
static size_t cached_action_count;
static bool cached_actions_valid;

void hub_details_invalidate(void)
{
    hub_boot_entries_free(&entries);
    loaded = false;
    selected = 0;
    selected_encoding = HUB_ENCODING_AUTO;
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

static size_t first_action(const HubGame *game)
{
    return encoding_row_index() + (supports_encoding_override(game) ? 1 : 0);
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
    case PLAY: return (HubItem){"Start game", NULL};
    case GAME_FOLDER: return (HubItem){"Game folder", hub_storage_label()};
    case SAVE_FOLDER: return (HubItem){"Save folder", hub_storage_label()};
    default:
        if (entries.count != 0 && index == boot_row_index())
            return (HubItem){"启动入口", selected ? entries.names[selected - 1] : default_entry};
        if (supports_encoding_override(details->game) && index == encoding_row_index())
            return (HubItem){"文字编码", hub_text_encoding_label(selected_encoding)};
    }
    size_t action_index = index - first_action(details->game);
    const HubActionEntry *entry = action_index < cached_action_count ? cached_actions[action_index] : NULL;
    return (HubItem){entry ? entry->label : "", NULL};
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
    snprintf(subtitle, sizeof(subtitle), "%s  /  LOCAL GAME", hub_engines[game->engine].label);
    hub_heading(app, game->name, subtitle);
    hub_list(app, count, *focus, item, &details);
    hub_hints_extra(app, *focus == PLAY ? "Start" : "Open", "Back", NULL, NULL, count > 5);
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
        hub_dialog(app, is_game ? "Game folder" : "Save folder", ok ? path : "Path is too long");
    } else if (entries.count != 0 && *focus == boot_row_index()) {
        hub_push(app, "details.boot", game);
    } else if (supports_encoding_override(game) && *focus == encoding_row_index()) {
        hub_push(app, "details.encoding", game);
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
    return (HubItem){index ? entries.names[index - 1] : default_entry,
                     index == selected ? "Selected" : NULL};
}

static void boot_draw(HubApp *app, size_t *focus, const HubGame *game)
{
    if (*focus > entries.count)
        *focus = selected;
    hub_heading(app, "启动入口", game->name);
    hub_list(app, entries.count + 1, *focus, boot_item, NULL);
    hub_hints_extra(app, "Select", "Back", NULL, NULL, entries.count + 1 > 5);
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
        hub_dialog(app, "Could not save launch entry", "Check that storage is writable.");
        return true;
    }
    selected = *focus;
    hub_pop(app);
    return true;
}

static HubItem encoding_item(const void *unused, size_t index)
{
    (void)unused;
    return (HubItem){hub_text_encoding_label((HubTextEncoding)index),
                     index == (size_t)selected_encoding ? "Selected" : NULL};
}

static void encoding_draw(HubApp *app, size_t *focus, const HubGame *game)
{
    if (*focus >= HUB_ENCODING_COUNT)
        *focus = (size_t)selected_encoding;
    hub_heading(app, "文字编码", game->name);
    hub_list(app, HUB_ENCODING_COUNT, *focus, encoding_item, NULL);
    hub_hints(app, "Select", "Back", NULL);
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
        hub_dialog(app, "Could not save text encoding", "Check that storage is writable.");
        return true;
    }
    selected_encoding = next;
    hub_pop(app);
    return true;
}

bool hub_register_details_screen(HubApp *app)
{
    static const HubScreen screen = {"details", draw, input};
    static const HubScreen boot = {"details.boot", boot_draw, boot_input};
    static const HubScreen encoding = {"details.encoding", encoding_draw, encoding_input};
    return hub_register_screen(app, &screen) &&
           hub_register_screen(app, &boot) &&
           hub_register_screen(app, &encoding);
}
