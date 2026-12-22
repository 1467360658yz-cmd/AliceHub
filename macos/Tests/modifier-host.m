#import <AppKit/AppKit.h>
#include "../../xsystem4/include/modifier_api.h"
#include "../../xsystem35/src/xsystem35_main.h"
#include <string.h>
static int mask, speed = 100, actions, upscalerReloads, mixMaster = 100, mixBgm = 100, mixSe = 100, mixVoice = 100;
static char lastUpscalerMode[64] = "";
static unsigned mixMute = 0;
static bool skip;
const char *modifier_api_current_game(void) { return "rance03"; }
char *modifier_api_get_live_state_json(void) {
    NSDictionary *state = @{
        @"game": @"rance03",
        @"actions": @(actions),
        @"upscalerReloads": @(upscalerReloads),
        @"upscalerMode": @(lastUpscalerMode),
    };
    NSData *data = [NSJSONSerialization dataWithJSONObject:state options:0 error:nil];
    NSString *json = data ? [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding] : @"{}";
    return strdup(json.UTF8String);
}
int modifier_api_get_lock_mask(enum modifier_lock_game game) { return mask; }
void modifier_api_set_lock_mask(enum modifier_lock_game game, int value) { mask = value; }
int modifier_api_get_game_lock_mask(const char *game) { return mask; }
void modifier_api_set_game_lock_mask(const char *game, int value) { mask = value; }
void modifier_api_apply_live_action(const char *json) { actions++; }
void modifier_api_restart_game(void) { actions++; }
void modifier_api_quit_game(void) { actions++; }
static int fontScale = 100, scrollbarScale = 100, letterSpacing = 100, lineSpacing = 100;
static bool overflowGuard = true;
void modifier_api_set_ui_scale(int font, int scrollbar) { fontScale = font; scrollbarScale = scrollbar; }
int modifier_api_get_font_scale(void) { return fontScale; }
int modifier_api_get_scrollbar_scale(void) { return scrollbarScale; }
void modifier_api_set_letter_spacing(int pct) { letterSpacing = pct; }
int modifier_api_get_letter_spacing(void) { return letterSpacing; }
void modifier_api_set_line_spacing(int pct) { lineSpacing = pct; }
int modifier_api_get_line_spacing(void) { return lineSpacing; }
void modifier_api_set_overflow_guard(bool enabled) { overflowGuard = enabled; }
bool modifier_api_get_overflow_guard(void) { return overflowGuard; }
void modifier_api_reload_upscaler(void) { upscalerReloads++; actions++; }
bool modifier_api_set_upscaler_json(const char *json) {
    if (!json || !*json) {
        modifier_api_reload_upscaler();
        return true;
    }
    NSData *data = [NSData dataWithBytes:json length:strlen(json)];
    NSDictionary *obj = [NSJSONSerialization JSONObjectWithData:data options:0 error:nil];
    if (![obj isKindOfClass:NSDictionary.class]) return false;
    NSString *mode = [obj[@"mode"] isKindOfClass:NSString.class] ? obj[@"mode"] : @"default";
    snprintf(lastUpscalerMode, sizeof(lastUpscalerMode), "%s", mode.UTF8String);
    upscalerReloads++;
    actions++;
    return true;
}
void modifier_api_set_game_speed(int value) { speed = value; }
int modifier_api_get_game_speed(void) { return speed; }
void modifier_api_set_ctrl_skip(bool value) { skip = value; }
bool modifier_api_get_ctrl_skip(void) { return skip; }
void input_set_gamepad_config_json(const char *json) { (void)json; }
void modifier_api_set_audio_mixer(int m, int b, int s, int v, unsigned mute) { mixMaster = m; mixBgm = b; mixSe = s; mixVoice = v; mixMute = mute; }
char *modifier_api_get_audio_mixer_json(void) { return strdup([[NSString stringWithFormat:@"{\"supported\":true,\"initialized\":true,\"hasVoice\":true,\"master\":%d,\"bgm\":%d,\"se\":%d,\"voice\":%d,\"muteMask\":%u}", mixMaster, mixBgm, mixSe, mixVoice, mixMute] UTF8String]); }
char *modifier_api_quicksave_save(int slot) { return strdup([[NSString stringWithFormat:@"{\"ok\":true,\"slot\":%d,\"timestampMs\":1700000000000}", slot] UTF8String]); }
char *modifier_api_quicksave_load(int slot) { return strdup([[NSString stringWithFormat:@"{\"ok\":true,\"slot\":%d}", slot] UTF8String]); }
char *modifier_api_quicksave_list_json(void) { return strdup("{\"supported\":true,\"maxSlots\":10,\"slots\":[]}"); }
char *modifier_api_quicksave_delete(int slot) { return strdup([[NSString stringWithFormat:@"{\"ok\":true,\"slot\":%d}", slot] UTF8String]); }
char *xsystem35_modifier_live_state(void) { return modifier_api_get_live_state_json(); }
const char *xsystem35_modifier_current_game(void) { return "escalayer"; }
int xsystem35_modifier_get_locks(void) { return mask; }
void xsystem35_modifier_set_locks(int value) { mask = value; }
void xsystem35_modifier_apply_action(const char *value) { (void)value; actions++; }
void xsystem35_set_game_speed(int value) { speed = value; }
int xsystem35_get_game_speed(void) { return speed; }
void xsystem35_set_ctrl_skip(bool value) { skip = value; }
bool xsystem35_get_ctrl_skip(void) { return skip; }
void xsystem35_set_gamepad_config_json(const char *json) { (void)json; }
void xsystem35_set_audio_mixer(int m, int b, int s, int v, unsigned mute) { modifier_api_set_audio_mixer(m, b, s, v, mute); }
char *xsystem35_get_audio_mixer_json(void) { return modifier_api_get_audio_mixer_json(); }
static int s35FontScale = 100;
void xsystem35_set_font_scale(int font_pct) { s35FontScale = font_pct; }
int xsystem35_get_font_scale(void) { return s35FontScale; }
void xsystem35_set_letter_spacing(int pct) { modifier_api_set_letter_spacing(pct); }
int xsystem35_get_letter_spacing(void) { return modifier_api_get_letter_spacing(); }
void xsystem35_set_line_spacing(int pct) { modifier_api_set_line_spacing(pct); }
int xsystem35_get_line_spacing(void) { return modifier_api_get_line_spacing(); }
void xsystem35_set_overflow_guard(bool enabled) { modifier_api_set_overflow_guard(enabled); }
bool xsystem35_get_overflow_guard(void) { return modifier_api_get_overflow_guard(); }
void xsystem35_reload_upscaler(void) { upscalerReloads++; actions++; }
void xsystem35_set_upscaler_config(const struct xsystem35_upscaler_config *cfg) {
    if (cfg && cfg->mode[0]) {
        snprintf(lastUpscalerMode, sizeof(lastUpscalerMode), "%s", cfg->mode);
    } else {
        snprintf(lastUpscalerMode, sizeof(lastUpscalerMode), "default");
    }
    upscalerReloads++;
    actions++;
}
const char *alicehub_s3_current_game(void) { return "rance41"; }
char *alicehub_s3_live_state_json(void) { return strdup([[NSString stringWithFormat:@"{\"game\":\"rance41\",\"actions\":%d}", actions] UTF8String]); }
void alicehub_s3_set_game_locks(const char *game_id, int value) { (void)game_id; mask = value; }
int alicehub_s3_get_game_locks(const char *game_id) { (void)game_id; return mask; }
void alicehub_s3_apply_action(const char *action_spec) { (void)action_spec; actions++; }
void alicehub_s3_request_restart(void) { actions++; }
static bool writeStubScreenshot(const char *path, const void *bytes, size_t len) {
    if (!path || !*path) return false;
    NSString *nsPath = [NSString stringWithUTF8String:path];
    if (!nsPath.length) return false;
    NSData *data = [NSData dataWithBytes:bytes length:len];
    return [data writeToFile:nsPath atomically:YES];
}
static bool writeStubImageScreenshot(const char *path) {
    if (!path || !*path) return false;
    NSString *nsPath = [NSString stringWithUTF8String:path];
    if (!nsPath.length) return false;
    if ([nsPath.lowercaseString hasSuffix:@".bmp"]) {
        return writeStubScreenshot(path, "BM", 2);
    }
    static const unsigned char pngSig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    return writeStubScreenshot(path, pngSig, sizeof(pngSig));
}
char *modifier_api_save_screenshot(const char *path) {
    bool ok = writeStubImageScreenshot(path);
    NSDictionary *payload = ok
        ? @{@"ok": @YES, @"path": [NSString stringWithUTF8String:path]}
        : @{@"ok": @NO, @"error": @"capture_failed"};
    NSData *data = [NSJSONSerialization dataWithJSONObject:payload options:0 error:nil];
    NSString *json = data ? [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding] : @"{\"ok\":false,\"error\":\"capture_failed\"}";
    return strdup(json.UTF8String);
}
bool xsystem35_save_screenshot(const char *path) { return writeStubImageScreenshot(path); }
bool alicehub_s3_save_screenshot(const char *path) { return writeStubImageScreenshot(path); }
int main(void) { @autoreleasepool { [NSApplication sharedApplication]; [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited]; [NSApp run]; } }
