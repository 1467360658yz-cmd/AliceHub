/*
 * Copyright (C) 2019 <KichikuouChrome@gmail.com>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 *
*/

#ifndef __TEXTHOOK__
#define __TEXTHOOK__

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum texthook_mode {
	TEXTHOOK_NONE,
	TEXTHOOK_PRINT,
	TEXTHOOK_COPY,
};

void texthook_set_mode(enum texthook_mode mode);
void texthook_set_suppression_list(const char *suppressions);
void texthook_message(const char *m);
void texthook_newline(void);
void texthook_nextpage(void);
void texthook_keywait(void);
#if defined(ALICEHUB_WINDOWS) || defined(ALICEHUB_DESKTOP_POSIX)
bool texthook_windows_is_inject_enabled(void);
char *texthook_windows_translate_for_inject(const char *utf8, bool cache_only);
#endif
#if defined(ALICEHUB_OHOS) || defined(ALICEHUB_IOS) || defined(ALICEHUB_MACOS) || defined(__SWITCH__) || defined(ALICEHUB_VITA) || defined(ALICEHUB_RUNTIME_MENU) || defined(__EMSCRIPTEN__)
#define ALICEHUB_S35_CALLBACK_AI 1
bool texthook_alicehub_is_inject_enabled(void);
char *texthook_alicehub_translate_for_inject(const char *utf8, bool cache_only);
#else
#define ALICEHUB_S35_CALLBACK_AI 0
#endif
#if defined(__ANDROID__) || defined(ALICEHUB_WINDOWS) || defined(ALICEHUB_DESKTOP_POSIX) || ALICEHUB_S35_CALLBACK_AI
#define ALICEHUB_S35_HAS_TRANSLATE 1
#else
#define ALICEHUB_S35_HAS_TRANSLATE 0
#endif
#ifdef __ANDROID__
void texthook_android_set_capture_enabled(bool enabled);
uint8_t *texthook_android_poll_captured(int64_t after_seq, size_t *out_len);
bool texthook_android_is_inject_enabled(void);
bool texthook_android_is_prefetch_enabled(void);
char *texthook_android_begin_inject(const char *utf8, bool cache_only, bool *out_pending);
char *texthook_android_poll_inject(const char *utf8, bool *out_still_running);
char *texthook_android_translate_for_inject(const char *utf8, bool cache_only);
void texthook_android_prefetch_batch(const char *payload_utf8, size_t len, bool blocking);
#endif

#endif /* __TEXTHOOK__ */
