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

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef __ANDROID__
#include <pthread.h>
#include <time.h>
#endif
#include "sdl_compat.h"
#include "scenario.h"
#include "texthook.h"
#include "nact.h"
#if defined(ALICEHUB_WINDOWS) || defined(ALICEHUB_DESKTOP_POSIX)
#include "../../cmake/windows/game_translation.h"

static char subtitle_line[ALICEHUB_TRANSLATION_MAX + 1];
static size_t subtitle_length;

static void flush_subtitle(void) {
	if (subtitle_length) {
		alicehub_translation_request('S', subtitle_line, NULL);
		subtitle_length = 0;
	}
}

bool texthook_windows_is_inject_enabled(void) {
	return alicehub_translation_mode() == 'I';
}

static bool pump_translation_events(void) {
	SDL_PumpEvents();
	return !SDL_HasEvent(SDL_QUIT);
}

char *texthook_windows_translate_for_inject(const char *utf8, bool cache_only) {
	return alicehub_translation_request(cache_only ? 'C' : 'I', utf8, pump_translation_events);
}
#endif

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

#ifndef __EMSCRIPTEN__
static struct {
	int newlines;
} print;

static void texthook_print_message(const char *m) {
	if (print.newlines)
		printf("%d:", sl_getPage());
	char *utf = toUTF8(m);
	printf("%s", utf);
	free(utf);
	print.newlines = 0;
}

static void texthook_print_newline(void) {
	if (print.newlines < 2) {
		putchar('\n');
		fflush(stdout);
		print.newlines++;
	}
}

static void texthook_print_nextpage(void) {
	while (print.newlines < 2) {
		putchar('\n');
		fflush(stdout);
		print.newlines++;
	}
}

static void texthook_print_keywait(void) {
	texthook_print_newline();
}

static struct {
	char *buf;
	size_t size;
	size_t pos;
} copy;

static void texthook_copy_message(const char *m) {
	size_t len = strlen(m);
	if (copy.pos + len + 1 > copy.size) {
		copy.size += min(copy.pos + len + 1, 100);
		copy.buf = realloc(copy.buf, copy.size);
	}
	strcpy(copy.buf + copy.pos, m);
	copy.pos += len;
}

static void texthook_copy_newline(void) {
	if (copy.pos == 0)
		return;
	texthook_message("\n");
}

static void texthook_copy_to_clipboard(void) {
	char *utf = toUTF8(copy.buf);
	SDL_SetClipboardText(utf);
	free(utf);
	copy.pos = 0;
}

static void texthook_copy_nextpage(void) {
	if (copy.pos > 0)
		texthook_copy_to_clipboard();
}

static void texthook_copy_keywait(void) {
	if (copy.pos > 0)
		texthook_copy_to_clipboard();
}
#endif  // !__EMSCRIPTEN__

static enum texthook_mode mode = TEXTHOOK_NONE;
static int *suppression_list = NULL;
static enum {
	INIT,
	SUPPRESSING,
	EMITTING,
} suppression_state = INIT;

#ifdef __ANDROID__
#define S35_CAP_RING_CAP 64
#define S35_CAP_ENTRY_MAX 4096
#define S35_CAP_IDLE_FLUSH_MS 450

struct s35_cap_entry {
	int64_t seq;
	char kind;
	char *text;
	size_t len;
};

static int s35_cap_enabled = 0;
static pthread_mutex_t s35_cap_lock = PTHREAD_MUTEX_INITIALIZER;
static struct s35_cap_entry s35_cap_ring[S35_CAP_RING_CAP];
static int s35_cap_head = 0;
static int s35_cap_count = 0;
static int64_t s35_cap_seq = 0;
static char s35_cap_pending[S35_CAP_ENTRY_MAX + 1];
static size_t s35_cap_pending_len = 0;
static int64_t s35_cap_last_append_ms = 0;

static int64_t s35_cap_now_ms(void) {
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t)ts.tv_sec * 1000LL + (int64_t)(ts.tv_nsec / 1000000L);
}

static void s35_cap_flush_locked(void) {
	if (s35_cap_pending_len == 0)
		return;
	const char *start = s35_cap_pending;
	size_t len = s35_cap_pending_len;
	while (len > 0 && ((unsigned char)start[0] <= 0x20)) {
		start++;
		len--;
	}
	while (len > 0 && ((unsigned char)start[len - 1] <= 0x20)) {
		len--;
	}
	if (len == 0) {
		s35_cap_pending_len = 0;
		s35_cap_pending[0] = '\0';
		return;
	}

	char *copy = (char *)malloc(len + 1);
	if (!copy) {
		s35_cap_pending_len = 0;
		s35_cap_pending[0] = '\0';
		return;
	}
	for (size_t i = 0; i < len; i++) {
		unsigned char ch = (unsigned char)start[i];
		copy[i] = (ch == 0x1e || ch == 0x00) ? ' ' : (char)ch;
	}
	copy[len] = '\0';
	s35_cap_pending_len = 0;
	s35_cap_pending[0] = '\0';

	int slot = (s35_cap_head + s35_cap_count) % S35_CAP_RING_CAP;
	if (s35_cap_count == S35_CAP_RING_CAP) {
		free(s35_cap_ring[s35_cap_head].text);
		s35_cap_ring[s35_cap_head].text = NULL;
		s35_cap_head = (s35_cap_head + 1) % S35_CAP_RING_CAP;
	} else {
		s35_cap_count++;
	}
	s35_cap_seq++;
	s35_cap_ring[slot].seq = s35_cap_seq;
	s35_cap_ring[slot].kind = 'F';
	s35_cap_ring[slot].text = copy;
	s35_cap_ring[slot].len = len;
}

static void s35_cap_append_utf8(const char *utf) {
	if (!utf || !*utf)
		return;
	size_t n = strlen(utf);
	pthread_mutex_lock(&s35_cap_lock);
	if (s35_cap_pending_len + n > S35_CAP_ENTRY_MAX) {
		n = S35_CAP_ENTRY_MAX - s35_cap_pending_len;
		while (n > 0 && (((unsigned char)utf[n] & 0xC0) == 0x80))
			n--;
	}
	if (n > 0) {
		memcpy(s35_cap_pending + s35_cap_pending_len, utf, n);
		s35_cap_pending_len += n;
		s35_cap_pending[s35_cap_pending_len] = '\0';
		s35_cap_last_append_ms = s35_cap_now_ms();
	}
	pthread_mutex_unlock(&s35_cap_lock);
}

static void s35_cap_append_newline(void) {
	pthread_mutex_lock(&s35_cap_lock);
	if (s35_cap_pending_len > 0 &&
			s35_cap_pending[s35_cap_pending_len - 1] != '\n' &&
			s35_cap_pending_len < S35_CAP_ENTRY_MAX) {
		s35_cap_pending[s35_cap_pending_len++] = '\n';
		s35_cap_pending[s35_cap_pending_len] = '\0';
		s35_cap_last_append_ms = s35_cap_now_ms();
	}
	pthread_mutex_unlock(&s35_cap_lock);
}

static void s35_cap_flush(void) {
	pthread_mutex_lock(&s35_cap_lock);
	s35_cap_flush_locked();
	pthread_mutex_unlock(&s35_cap_lock);
}

void texthook_android_set_capture_enabled(bool enabled) {
	__atomic_store_n(&s35_cap_enabled, enabled ? 1 : 0, __ATOMIC_RELEASE);
	if (!enabled) {
		pthread_mutex_lock(&s35_cap_lock);
		s35_cap_pending_len = 0;
		s35_cap_pending[0] = '\0';
		pthread_mutex_unlock(&s35_cap_lock);
	}
}

uint8_t *texthook_android_poll_captured(int64_t after_seq, size_t *out_len) {
	if (out_len)
		*out_len = 0;
	pthread_mutex_lock(&s35_cap_lock);
	if (__atomic_load_n(&s35_cap_enabled, __ATOMIC_RELAXED) &&
			s35_cap_pending_len > 0 &&
			(s35_cap_now_ms() - s35_cap_last_append_ms) >= S35_CAP_IDLE_FLUSH_MS) {
		s35_cap_flush_locked();
	}
	if (s35_cap_count == 0 || s35_cap_seq <= after_seq) {
		pthread_mutex_unlock(&s35_cap_lock);
		return NULL;
	}

	char header[32];
	int hlen = snprintf(header, sizeof(header), "%lld\n", (long long)s35_cap_seq);
	if (hlen < 0)
		hlen = 0;

	size_t total = (size_t)hlen;
	int matched = 0;
	for (int i = 0; i < s35_cap_count; i++) {
		int idx = (s35_cap_head + i) % S35_CAP_RING_CAP;
		if (s35_cap_ring[idx].seq > after_seq && s35_cap_ring[idx].text) {
			if (matched > 0)
				total += 1;
			total += 2 + s35_cap_ring[idx].len;
			matched++;
		}
	}
	if (matched == 0) {
		pthread_mutex_unlock(&s35_cap_lock);
		return NULL;
	}

	uint8_t *buf = (uint8_t *)malloc(total);
	if (!buf) {
		pthread_mutex_unlock(&s35_cap_lock);
		return NULL;
	}
	size_t pos = 0;
	memcpy(buf + pos, header, (size_t)hlen);
	pos += (size_t)hlen;
	int emitted = 0;
	for (int i = 0; i < s35_cap_count; i++) {
		int idx = (s35_cap_head + i) % S35_CAP_RING_CAP;
		if (s35_cap_ring[idx].seq > after_seq && s35_cap_ring[idx].text) {
			if (emitted > 0)
				buf[pos++] = 0x1e;
			buf[pos++] = (uint8_t)s35_cap_ring[idx].kind;
			buf[pos++] = '\t';
			memcpy(buf + pos, s35_cap_ring[idx].text, s35_cap_ring[idx].len);
			pos += s35_cap_ring[idx].len;
			emitted++;
		}
	}
	pthread_mutex_unlock(&s35_cap_lock);
	if (out_len)
		*out_len = pos;
	return buf;
}
#endif

void texthook_set_mode(enum texthook_mode m) {
	mode = m;
}

// suppressions is a comma-separated list of page numbers to suppress.
EMSCRIPTEN_KEEPALIVE
void texthook_set_suppression_list(const char *suppressions) {
	if (suppression_list != NULL) {
		free(suppression_list);
	}
	if (!suppressions) {
		suppression_list = NULL;
		return;
	}

	int count = 1;
	for (const char *p = suppressions; *p; p++) {
		if (*p == ',')
			count++;
	}

	suppression_list = (int*)malloc((count + 1) * sizeof(int));

	int index = 0;
	char *buf = strdup(suppressions);
	char *token = strtok(buf, ",");
	while (token) {
		suppression_list[index++] = atoi(token);
		token = strtok(NULL, ",");
	}
	free(buf);

	suppression_list[index] = -1;  // sentinel
}

static void set_suppression_state(void) {
	int page = sl_getPage();
	if (suppression_list != NULL) {
		for (int i = 0; suppression_list[i] != -1; i++) {
			if (page == suppression_list[i]) {
				suppression_state = SUPPRESSING;
				return;
			}
		}
	}
	suppression_state = EMITTING;
}

void texthook_message(const char *m) {
	if (suppression_state == INIT)
		set_suppression_state();
	if (suppression_state == SUPPRESSING)
		return;

#if defined(ALICEHUB_WINDOWS) || defined(ALICEHUB_DESKTOP_POSIX)
	if (alicehub_translation_mode() == 'S' && m && *m && strcmp(m, "\n")) {
		char *utf8 = toUTF8(m);
		if (utf8) {
			size_t len = strlen(utf8);
			if (len > ALICEHUB_TRANSLATION_MAX - subtitle_length)
				flush_subtitle();
			if (len <= ALICEHUB_TRANSLATION_MAX) {
				memcpy(subtitle_line + subtitle_length, utf8, len + 1);
				subtitle_length += len;
			}
			free(utf8);
		}
	}
#endif
#ifdef __ANDROID__
	if (__atomic_load_n(&s35_cap_enabled, __ATOMIC_RELAXED) && m && !(m[0] == '\n' && m[1] == '\0')) {
		char *utf = toUTF8(m);
		if (utf) {
			s35_cap_append_utf8(utf);
			free(utf);
		}
	}
#endif

#ifdef __EMSCRIPTEN__
	char *utf = toUTF8(m);
	EM_ASM(xsystem35.texthook.message(UTF8ToString($0)), utf);
	free(utf);
#else
	switch (mode) {
	case TEXTHOOK_NONE:
		break;
	case TEXTHOOK_PRINT:
		texthook_print_message(m);
		break;
	case TEXTHOOK_COPY:
		texthook_copy_message(m);
		break;
	}
#endif
}

void texthook_newline(void) {
#if defined(ALICEHUB_WINDOWS) || defined(ALICEHUB_DESKTOP_POSIX)
	flush_subtitle();
#endif
#ifdef __ANDROID__
	if (__atomic_load_n(&s35_cap_enabled, __ATOMIC_RELAXED))
		s35_cap_append_newline();
#endif
#ifdef __EMSCRIPTEN__
	EM_ASM(xsystem35.texthook.newline());
#else
	switch (mode) {
	case TEXTHOOK_NONE:
		break;
	case TEXTHOOK_PRINT:
		texthook_print_newline();
		break;
	case TEXTHOOK_COPY:
		texthook_copy_newline();
		break;
	}
#endif
	suppression_state = INIT;
}

void texthook_nextpage(void) {
#if defined(ALICEHUB_WINDOWS) || defined(ALICEHUB_DESKTOP_POSIX)
	flush_subtitle();
#endif
#ifdef __ANDROID__
	if (__atomic_load_n(&s35_cap_enabled, __ATOMIC_RELAXED))
		s35_cap_flush();
#endif
#ifdef __EMSCRIPTEN__
	EM_ASM(xsystem35.texthook.nextpage());
#else
	switch (mode) {
	case TEXTHOOK_NONE:
		break;
	case TEXTHOOK_PRINT:
		texthook_print_nextpage();
		break;
	case TEXTHOOK_COPY:
		texthook_copy_nextpage();
		break;
	}
#endif
	suppression_state = INIT;
}

void texthook_keywait(void) {
#if defined(ALICEHUB_WINDOWS) || defined(ALICEHUB_DESKTOP_POSIX)
	flush_subtitle();
#endif
#ifdef __ANDROID__
	if (__atomic_load_n(&s35_cap_enabled, __ATOMIC_RELAXED))
		s35_cap_flush();
#endif
#ifdef __EMSCRIPTEN__
	EM_ASM(xsystem35.texthook.keywait());
#else
	switch (mode) {
	case TEXTHOOK_NONE:
		break;
	case TEXTHOOK_PRINT:
		texthook_print_keywait();
		break;
	case TEXTHOOK_COPY:
		texthook_copy_keywait();
		break;
	}
#endif
	suppression_state = INIT;
}
