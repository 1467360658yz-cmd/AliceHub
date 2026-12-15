#ifndef XSYSTEM35_MAIN_H
#define XSYSTEM35_MAIN_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif
int xsystem35_main(int argc, char **argv);
char *xsystem35_modifier_live_state(void);
void xsystem35_modifier_set_locks(int mask);
int xsystem35_modifier_get_locks(void);
void xsystem35_modifier_apply_action(const char *action);
void xsystem35_set_gamepad_config_json(const char *json);
void xsystem35_set_virtual_stick(int stick, float x, float y);
void xsystem35_set_virtual_dpad(int mode, bool left, bool right, bool up, bool down);
void xsystem35_set_virtual_button(int slot, int type, int code, int code2, bool toggle, bool pressed);
void xsystem35_clear_virtual_inputs(void);
bool xsystem35_save_screenshot(const char *path);
void xsystem35_set_game_speed(int speed_pct);
int xsystem35_get_game_speed(void);
void xsystem35_set_ctrl_skip(bool enabled);
bool xsystem35_get_ctrl_skip(void);
void xsystem35_set_audio_mixer(int master_pct, int bgm_pct, int se_pct, int voice_pct, unsigned mute_mask);
char *xsystem35_get_audio_mixer_json(void);
void xsystem35_set_font_scale(int font_pct);
int xsystem35_get_font_scale(void);
void xsystem35_reload_upscaler(void);
#ifdef __cplusplus
}
#endif

#endif
