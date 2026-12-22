#ifndef XSYSTEM35_MAIN_H
#define XSYSTEM35_MAIN_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif
int xsystem35_main(int argc, char **argv);
char *xsystem35_modifier_live_state(void);
const char *xsystem35_modifier_current_game(void);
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
#define XSYSTEM35_HAS_FONT_ADJUSTMENTS 1
void xsystem35_set_letter_spacing(int pct);
int xsystem35_get_letter_spacing(void);
void xsystem35_set_line_spacing(int pct);
int xsystem35_get_line_spacing(void);
void xsystem35_set_overflow_guard(bool enabled);
bool xsystem35_get_overflow_guard(void);
typedef void (*xsystem35_ai_translate_cb_t)(const char *source_utf8);
void xsystem35_set_ai_callback(xsystem35_ai_translate_cb_t cb);
void xsystem35_submit_ai_translation(const char *source_utf8, const char *translated_utf8);
void xsystem35_set_ai_enabled(bool enabled, bool prefetch);
void xsystem35_set_text_capture_enabled(bool enabled);
char *xsystem35_poll_captured_text(int64_t after_seq);
#define XSYSTEM35_HAS_UPSCALER_CONFIG 1
struct xsystem35_upscaler_config {
	char mode[32];
	bool has_strength;
	int strength;
	bool has_deblur;
	int deblur;
	bool has_edge_threshold;
	int edge_threshold;
	bool has_softness;
	int softness;
	bool has_anti_ring;
	int anti_ring;
	bool has_vibrance;
	int vibrance;
	bool has_gamma;
	int gamma_pct;
	bool has_min_scale;
	int min_scale_pct;
};
void xsystem35_reload_upscaler(void);
void xsystem35_set_upscaler_config(const struct xsystem35_upscaler_config *cfg);
#ifdef __cplusplus
}
#endif

#endif
