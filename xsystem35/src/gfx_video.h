#ifndef __GFX_VIDEO_H__
#define __GFX_VIDEO_H__

#include <stdint.h>

void gfx_android_wake_idle(void);
void gfx_android_wait_translating(uint32_t max_ms);

#endif /* __GFX_VIDEO_H__ */
