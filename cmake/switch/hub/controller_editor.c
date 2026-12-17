#include "controller_profile.h"
#include "hub.h"
#include "platform.h"

#define PROFILE_SCREEN "controller.profile"
#define TOUCH_SCREEN "controller.touch"
#define POSITION_SCREEN "controller.position"

enum {
    EDIT_TOUCH,
    STICK_DEADZONE,
    CURSOR_SENSITIVITY,
    ABXY_LAYOUT,
    FIRST_BINDING,
    RESET_PROFILE = FIRST_BINDING + CP_BUTTONS,
    PROFILE_ITEMS
};
enum { TOGGLE_TOUCH = CP_TOUCH_BUTTONS, TOUCH_ITEMS };

static ControllerProfile profile;
static ControllerProfileScope scope;
static size_t touch_slot;
static char labels[CP_TOUCH_BUTTONS][24], positions[CP_TOUCH_BUTTONS][48];
static char deadzone_value[16], sensitivity_value[16];
static const ControllerButton display_order[CP_BUTTONS] = {
    CP_A, CP_B, CP_X, CP_Y, CP_UP, CP_DOWN, CP_LEFT, CP_RIGHT,
    CP_L, CP_R, CP_ZL, CP_ZR, CP_MINUS, CP_PLUS, CP_LSTICK, CP_RSTICK
};

static const char *scope_name(void)
{
    switch (scope) {
    case CP_GAME: return hub_tr("单游戏独立配置", "ゲーム個別設定", "Per-game override");
    case CP_GLOBAL: return hub_tr("全局配置", "全体設定", "Global profile");
    case CP_UNREADABLE: return hub_tr("无法读取已保存的配置", "保存済み設定を読み込めません", "Could not read saved profile");
    default: return hub_tr("默认按键配置", "標準操作", "Standard controls");
    }
}

static void save(HubApp *app, const HubGame *game, ControllerProfile next)
{
    if (!controller_profile_save(hub_root(), game, &next)) {
        hub_dialog(app,
                   hub_tr("无法保存按键配置", "操作設定を保存できません", "Could not save controls"),
                   hub_tr("请检查存储目录是否可写。", "ストレージが書き込み可能か確認してください。", "Check that storage is writable."));
        return;
    }
    profile = next;
    scope = game ? CP_GAME : CP_GLOBAL;
}

static unsigned cycle(unsigned current, int delta, unsigned count)
{
    return (current + count + delta) % count;
}

static HubItem profile_item(const void *context, size_t index)
{
    const HubGame *game = context;
    if (index == EDIT_TOUCH)
        return (HubItem){
            hub_tr("触控布局", "タッチレイアウト", "Touch layout"),
            profile.touch_enabled ? hub_tr("已开启", "有効", "Enabled") : hub_tr("已关闭", "無効", "Disabled")
        };
    if (index == STICK_DEADZONE) {
        snprintf(deadzone_value, sizeof(deadzone_value), "%u%%", (unsigned)profile.deadzone_pct);
        return (HubItem){
            hub_tr("摇杆死区", "スティックデッドゾーン", "Stick deadzone"),
            deadzone_value
        };
    }
    if (index == CURSOR_SENSITIVITY) {
        snprintf(sensitivity_value, sizeof(sensitivity_value), "%u%%", (unsigned)profile.sensitivity_pct);
        return (HubItem){
            hub_tr("光标灵敏度", "カーソル感度", "Cursor sensitivity"),
            sensitivity_value
        };
    }
    if (index == ABXY_LAYOUT)
        return (HubItem){
            hub_tr("虚拟按键布局", "仮想ボタン配置", "Face layout"),
            profile.abxy_xbox_layout
                ? hub_tr("ABXY（Xbox）", "ABXY（Xbox）", "ABXY (Xbox)")
                : hub_tr("BAYX（任天堂）", "BAYX（任天堂）", "BAYX (Nintendo)")
        };
    if (index == RESET_PROFILE)
        return (HubItem){
            game ? hub_tr("恢复使用全局配置", "全体設定を使用", "Use global profile")
                 : hub_tr("重置全局配置", "全体設定をリセット", "Reset global profile"),
            scope_name()
        };
    ControllerButton button = display_order[index - FIRST_BINDING];
    return (HubItem){controller_button_names[button], controller_button_names[profile.binding[button]]};
}

static void profile_draw(HubApp *app, size_t *focus, const HubGame *game)
{
    if (*focus >= PROFILE_ITEMS) {
        *focus = FIRST_BINDING;
        scope = controller_profile_load(hub_root(), game, &profile);
    }
    hub_heading(app,
                hub_tr("手柄与按键配置", "コントローラー設定", "Controller profile"),
                game ? game->name : hub_tr("全局控制", "全体操作", "Global controls"));
    hub_list(app, PROFILE_ITEMS, *focus, profile_item, game);
    hub_hints(app,
              (*focus == STICK_DEADZONE || *focus == CURSOR_SENSITIVITY)
                  ? hub_tr("调整", "調整", "Adjust")
                  : *focus == ABXY_LAYOUT
                      ? hub_tr("切换", "切替", "Toggle")
                  : (*focus >= FIRST_BINDING && *focus < RESET_PROFILE)
                      ? hub_tr("改键", "変更", "Remap")
                      : hub_tr("选择", "決定", "Select"),
              hub_tr("返回", "戻る", "Back"),
              hub_tr("触控布局", "タッチ配置", "Touch layout"));
}

static unsigned cycle_button(const HubGame *game, unsigned current, int delta)
{
    unsigned count = game && game->engine != HUB_XSYSTEM4 ? CP_L : CP_BUTTONS;
    unsigned index = current < count ? current : count;
    unsigned next = cycle(index, delta, count + 1);
    return next < count ? next : CP_BUTTONS;
}

static bool profile_input(HubApp *app, size_t *focus, const HubGame *game, HubInput input)
{
    if (input == HUB_ACTION || (input == HUB_CONFIRM && *focus == EDIT_TOUCH))
        return hub_push(app, TOUCH_SCREEN, game);
    if (input == HUB_CONFIRM && *focus == RESET_PROFILE) {
        if (controller_profile_reset(hub_root(), game)) {
            scope = controller_profile_load(hub_root(), game, &profile);
            hub_toast(app, game
                ? hub_tr("已恢复使用全局控制配置", "全体設定を使用します", "Using global controls")
                : hub_tr("已恢复默认控制配置", "標準設定に戻しました", "Using standard controls"));
        } else {
            hub_dialog(app,
                       hub_tr("无法重置按键配置", "操作設定をリセットできません", "Could not reset controls"),
                       hub_tr("请检查存储目录是否可写。", "ストレージが書き込み可能か確認してください。", "Check that storage is writable."));
        }
        return true;
    }
    if (*focus == STICK_DEADZONE && (input == HUB_LEFT || input == HUB_RIGHT || input == HUB_CONFIRM)) {
        int delta = input == HUB_LEFT ? -5 : 5;
        int dz = (int)profile.deadzone_pct + delta;
        if (input == HUB_CONFIRM && dz > CP_DEADZONE_MAX)
            dz = 0;
        if (dz < 0)
            dz = 0;
        if (dz > CP_DEADZONE_MAX)
            dz = CP_DEADZONE_MAX;
        if (dz != (int)profile.deadzone_pct) {
            ControllerProfile next = profile;
            next.deadzone_pct = (uint8_t)dz;
            save(app, game, next);
        }
        return true;
    }
    if (*focus == CURSOR_SENSITIVITY && (input == HUB_LEFT || input == HUB_RIGHT || input == HUB_CONFIRM)) {
        int delta = input == HUB_LEFT ? -25 : 25;
        int sens = (int)profile.sensitivity_pct + delta;
        if (input == HUB_CONFIRM && sens > CP_SENSITIVITY_MAX)
            sens = CP_SENSITIVITY_MIN;
        if (sens < CP_SENSITIVITY_MIN)
            sens = CP_SENSITIVITY_MIN;
        if (sens > CP_SENSITIVITY_MAX)
            sens = CP_SENSITIVITY_MAX;
        if (sens != (int)profile.sensitivity_pct) {
            ControllerProfile next = profile;
            next.sensitivity_pct = (uint16_t)sens;
            save(app, game, next);
        }
        return true;
    }
    if (*focus == ABXY_LAYOUT && (input == HUB_LEFT || input == HUB_RIGHT || input == HUB_CONFIRM)) {
        ControllerProfile next = profile;
        next.abxy_xbox_layout = !next.abxy_xbox_layout;
        save(app, game, next);
        return true;
    }
    if (*focus >= FIRST_BINDING && *focus < RESET_PROFILE &&
        (input == HUB_LEFT || input == HUB_RIGHT || input == HUB_CONFIRM)) {
        ControllerProfile next = profile;
        ControllerButton button = display_order[*focus - FIRST_BINDING];
        next.binding[button] = cycle_button(game, profile.binding[button], input == HUB_LEFT ? -1 : 1);
        save(app, game, next);
        return true;
    }
    return hub_move_focus(focus, PROFILE_ITEMS, 1, 5, input);
}

static HubItem touch_item(const void *context, size_t index)
{
    (void)context;
    if (index == TOGGLE_TOUCH)
        return (HubItem){
            hub_tr("游戏内虚拟触控层", "ゲーム内タッチオーバーレイ", "In-game touch overlay"),
            profile.touch_enabled ? hub_tr("已开启", "有効", "Enabled") : hub_tr("已关闭", "無効", "Disabled")
        };
    return (HubItem){labels[index], positions[index]};
}

static void touch_draw(HubApp *app, size_t *focus, const HubGame *game)
{
    if (*focus >= TOUCH_ITEMS)
        *focus = TOGGLE_TOUCH;
    for (size_t i = 0; i < CP_TOUCH_BUTTONS; ++i) {
        ControllerTouchButton button = profile.touch[i];
        snprintf(labels[i], sizeof(labels[i]), hub_tr("虚拟按键 %zu", "仮想ボタン %zu", "Virtual button %zu"), i + 1);
        snprintf(positions[i], sizeof(positions[i]),
                 hub_tr("%s  /  第 %u 列，第 %u 行", "%s  /  列 %u、行 %u", "%s  /  Col %u, Row %u"),
                 controller_button_names[controller_profile_layout_button(&profile, button.button)],
                 button.column + 1u, button.row + 1u);
    }
    hub_heading(app,
                hub_tr("触控布局", "タッチレイアウト", "Touch layout"),
                game ? game->name : hub_tr("全局控制", "全体操作", "Global controls"));
    hub_list(app, TOUCH_ITEMS, *focus, touch_item, NULL);
    hub_hints(app,
              *focus == TOGGLE_TOUCH ? hub_tr("开关", "切替", "Toggle") : hub_tr("编辑", "編集", "Edit"),
              hub_tr("返回", "戻る", "Back"),
              hub_tr("重置布局", "配置をリセット", "Reset layout"));
}

static bool touch_input(HubApp *app, size_t *focus, const HubGame *game, HubInput input)
{
    if (input == HUB_CONFIRM) {
        if (*focus == TOGGLE_TOUCH) {
            ControllerProfile next = profile;
            next.touch_enabled = !next.touch_enabled;
            save(app, game, next);
            return true;
        }
        if (*focus < CP_TOUCH_BUTTONS) {
            touch_slot = *focus;
            return hub_push(app, POSITION_SCREEN, game);
        }
    } else if (input == HUB_ACTION) {
        ControllerProfile next = profile;
        ControllerProfile defaults;
        controller_profile_defaults(&defaults);
        for (size_t i = 0; i < CP_TOUCH_BUTTONS; ++i)
            next.touch[i] = defaults.touch[i];
        save(app, game, next);
        return true;
    }
    return hub_move_focus(focus, TOUCH_ITEMS, 1, 5, input);
}

enum { VIRTUAL_BINDING, VIRTUAL_COLUMN, VIRTUAL_ROW, POSITION_ITEMS };

static HubItem position_item(const void *context, size_t index)
{
    const char *const *values = context;
    const char *names[] = {
        hub_tr("映射按键", "割り当て", "Binding"),
        hub_tr("列位置（从左到右）", "列（左から右）", "Column (left to right)"),
        hub_tr("行位置（从上到下）", "行（上から下）", "Row (top to bottom)")
    };
    return (HubItem){names[index], values[index]};
}

static void position_draw(HubApp *app, size_t *focus, const HubGame *game)
{
    (void)game;
    if (*focus >= POSITION_ITEMS)
        *focus = 0;
    ControllerTouchButton button = profile.touch[touch_slot];
    char column[24], row[24];
    snprintf(column, sizeof(column), "%u / %u", button.column + 1u, CP_COLUMNS);
    snprintf(row, sizeof(row), "%u / %u", button.row + 1u, CP_ROWS);
    const char *values[] = {
        controller_button_names[controller_profile_layout_button(&profile, button.button)], column, row
    };
    hub_heading(app, labels[touch_slot],
                hub_tr("按左/右调整；移到其他按键位置将自动交换",
                       "左右で変更。他のボタンと重なると位置を入れ替えます",
                       "Left / right to change; moving onto another button swaps positions"));
    hub_list(app, POSITION_ITEMS, *focus, position_item, values);
    hub_hints(app, hub_tr("调整", "変更", "Change"), hub_tr("返回", "戻る", "Back"), NULL);
}

static bool position_input(HubApp *app, size_t *focus, const HubGame *game, HubInput input)
{
    if (*focus < POSITION_ITEMS && (input == HUB_LEFT || input == HUB_RIGHT || input == HUB_CONFIRM)) {
        int delta = input == HUB_LEFT ? -1 : 1;
        ControllerProfile next = profile;
        ControllerTouchButton button = next.touch[touch_slot];
        switch (*focus) {
        case VIRTUAL_BINDING: {
            unsigned displayed = controller_profile_layout_button(&next, button.button);
            unsigned next_displayed = cycle_button(game, displayed, delta);
            next.touch[touch_slot].button = controller_profile_layout_button(&next, next_displayed);
            break;
        }
        case VIRTUAL_COLUMN:
            controller_profile_move(&next, touch_slot, cycle(button.column, delta, CP_COLUMNS), button.row);
            break;
        case VIRTUAL_ROW:
            controller_profile_move(&next, touch_slot, button.column, cycle(button.row, delta, CP_ROWS));
            break;
        }
        save(app, game, next);
        return true;
    }
    return hub_move_focus(focus, POSITION_ITEMS, 1, 5, input);
}

static const char *controller_action_label(void)
{
    return hub_tr("手柄与按键配置", "コントローラー設定", "Controller profile");
}

void hub_register_controller_profiles(HubApp *app)
{
    static const HubScreen editor = {PROFILE_SCREEN, profile_draw, profile_input};
    static const HubScreen touch = {TOUCH_SCREEN, touch_draw, touch_input};
    static const HubScreen position = {POSITION_SCREEN, position_draw, position_input};
    static const HubActionEntry entry = {.screen_id = PROFILE_SCREEN, .label_fn = controller_action_label};
    hub_register_screen(app, &editor);
    hub_register_screen(app, &touch);
    hub_register_screen(app, &position);
    hub_register_action(app, HUB_SETTING_ENTRY, &entry);
    hub_register_action(app, HUB_DETAIL_ACTION, &entry);
}
