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
void input_set_gamepad_config_json(const char *json) { (void)json; }
char *xsystem35_modifier_live_state(void) { return modifier_api_get_live_state_json(); }
int xsystem35_modifier_get_locks(void) { return mask; }
void xsystem35_modifier_set_locks(int value) { mask = value; }
void xsystem35_modifier_apply_action(const char *value) { (void)value; actions++; }
void xsystem35_set_game_speed(int value) { speed = value; }
int xsystem35_get_game_speed(void) { return speed; }
void xsystem35_set_ctrl_skip(bool value) { skip = value; }
bool xsystem35_get_ctrl_skip(void) { return skip; }
void xsystem35_set_gamepad_config_json(const char *json) { (void)json; }
const char *alicehub_s3_current_game(void) { return "rance41"; }
char *alicehub_s3_live_state_json(void) { return strdup([[NSString stringWithFormat:@"{\"game\":\"rance41\",\"actions\":%d}", actions] UTF8String]); }
void alicehub_s3_set_game_locks(const char *game_id, int value) { (void)game_id; mask = value; }
int alicehub_s3_get_game_locks(const char *game_id) { (void)game_id; return mask; }
void alicehub_s3_apply_action(const char *action_spec) { (void)action_spec; actions++; }
void alicehub_s3_request_restart(void) { actions++; }
int main(void) { @autoreleasepool { [NSApplication sharedApplication]; [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited]; [NSApp run]; } }
