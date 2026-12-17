#ifndef __ALICEHUB_BRIDGE_H__
#define __ALICEHUB_BRIDGE_H__

#include <stdbool.h>

// Implemented in event.c to update input state without exposing static globals.
void event_inject_mouse_motion(int x, int y);
void event_inject_mouse_button(int sdl_button, bool pressed, int x, int y);
void event_inject_mouse_wheel(int dir);
void event_inject_rawkey(int keycode, bool pressed);
void event_inject_joy_mask(int mask, bool pressed);

#if defined(__ANDROID__) || defined(ALICEHUB_IOS) || defined(ALICEHUB_MACOS) || defined(ALICEHUB_OHOS)
void alicehub_pump_events(void);
void alicehub_on_touch_input(void);
void alicehub_bridge_reset(void);
bool alicehub_has_active_continuous_input(void);
void alicehub_bridge_set_ctrl_skip(bool enabled);
bool alicehub_bridge_get_ctrl_skip(void);
#else
static inline void alicehub_pump_events(void) {}
static inline void alicehub_on_touch_input(void) {}
static inline void alicehub_bridge_reset(void) {}
static inline bool alicehub_has_active_continuous_input(void) { return false; }
#endif

#endif /* __ALICEHUB_BRIDGE_H__ */
