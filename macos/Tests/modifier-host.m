#import <AppKit/AppKit.h>
#include "../../xsystem4/include/modifier_api.h"
#include <string.h>
static int mask, speed = 100, actions;
static bool skip;
const char *modifier_api_current_game(void) { return "rance03"; }
char *modifier_api_get_live_state_json(void) { return strdup([[NSString stringWithFormat:@"{\"game\":\"rance03\",\"actions\":%d}", actions] UTF8String]); }
int modifier_api_get_lock_mask(enum modifier_lock_game game) { return mask; }
void modifier_api_set_lock_mask(enum modifier_lock_game game, int value) { mask = value; }
int modifier_api_get_game_lock_mask(const char *game) { return mask; }
void modifier_api_set_game_lock_mask(const char *game, int value) { mask = value; }
void modifier_api_apply_live_action(const char *json) { actions++; }
void modifier_api_restart_game(void) { actions++; }
void modifier_api_set_ui_scale(int font, int scrollbar) {}
void modifier_api_set_game_speed(int value) { speed = value; }
int modifier_api_get_game_speed(void) { return speed; }
void modifier_api_set_ctrl_skip(bool value) { skip = value; }
bool modifier_api_get_ctrl_skip(void) { return skip; }
char *xsystem35_modifier_live_state(void) { return modifier_api_get_live_state_json(); }
int xsystem35_modifier_get_locks(void) { return mask; }
void xsystem35_modifier_set_locks(int value) { mask = value; }
void xsystem35_modifier_apply_action(const char *value) { actions++; }
int main(void) { @autoreleasepool { [NSApplication sharedApplication]; [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited]; [NSApp run]; } }
