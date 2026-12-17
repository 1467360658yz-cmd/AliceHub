/*
 * volume.c  System39.ini volume controller
 *
 * Copyright (C) 1997-1998 Masaki Chikama (Wren) <chikama@kasumi.ipl.mech.nagoya-u.ac.jp>
 *               1998-                           <masaki-c@is.aist-nara.ac.jp>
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

#include "config.h"

#include <limits.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef PATH_MAX
#define PATH_MAX 4096
#endif
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif
#include "portab.h"
#include "system.h"
#include "nact.h"
#include "volume.h"
#include "utfsjis.h"
#include "music.h"
#include "modal.h"
#include "gfx_video.h"

#if (defined(__ELF__) || defined(__APPLE__)) && (defined(__GNUC__) || defined(__clang__)) && !defined(__EMSCRIPTEN__)
__attribute__((weak)) void gfx_android_wake_idle(void) {}
#endif

// Volume Valancer で扱う最大チャンネル数
#define MAXVOLCH 16

// One volume-valancer channel, as defined by VolumeValancer[] in System39.ini.
struct volume_channel {
	char *label;  // UTF-8 label, or NULL if this channel index is unused
	int vol;      // 0-100
	bool mute;
};

static int vval_max;  // 最大チャンネル番号
static struct volume_channel vval[MAXVOLCH];
static bool mute_on_unfocus;
static bool global_mute;

static atomic_int user_master_pct = 100;
static atomic_int user_bgm_pct = 100;
static atomic_int user_se_pct = 100;
static atomic_int user_voice_pct = 100;
static atomic_uint user_mute_mask = 0;
static atomic_bool user_overrides_dirty = false;
static atomic_bool user_overrides_explicitly_set = false;
static atomic_bool volume_initialized = false;
static atomic_bool volume_has_voice = false;

enum volume_channel_role {
	VOL_ROLE_BGM = 0,
	VOL_ROLE_SE,
	VOL_ROLE_VOICE,
};

static int volume_clamp(int v, int lo, int hi) {
	return v < lo ? lo : (v > hi ? hi : v);
}

static bool volume_label_contains_ci(const char *haystack, const char *needle) {
	if (!haystack || !needle || !needle[0])
		return false;
	size_t nlen = strlen(needle);
	for (const char *p = haystack; *p; p++) {
		size_t i = 0;
		while (i < nlen && p[i]) {
			unsigned char a = (unsigned char)p[i];
			unsigned char b = (unsigned char)needle[i];
			if (a >= 'A' && a <= 'Z') a += 'a' - 'A';
			if (b >= 'A' && b <= 'Z') b += 'a' - 'A';
			if (a != b)
				break;
			i++;
		}
		if (i == nlen)
			return true;
	}
	return false;
}

static enum volume_channel_role classify_volume_channel(int ch) {
	if (ch == BGM_VOLVAL_CH)
		return VOL_ROLE_BGM;
	const char *label = (ch >= 0 && ch < MAXVOLCH) ? vval[ch].label : NULL;
	if (label && label[0]) {
		if (volume_label_contains_ci(label, "voice") ||
		    strstr(label, "\xe9\x9f\xb3\xe5\xa3\xb0") != NULL || /* 音声 */
		    strstr(label, "\xe5\xa3\xb0") != NULL ||             /* 声 */
		    strstr(label, "\xe8\xaf\xad\xe9\x9f\xb3") != NULL || /* 语音 */
		    strstr(label, "\xe8\xaa\x9e\xe9\x9f\xb3") != NULL) { /* 語音 */
			return VOL_ROLE_VOICE;
		}
		if (volume_label_contains_ci(label, "bgm") ||
		    volume_label_contains_ci(label, "music") ||
		    strstr(label, "\xe9\x9f\xb3\xe6\xa5\xbd") != NULL || /* 音楽 */
		    strstr(label, "\xe9\x9f\xb3\xe4\xb9\x90") != NULL) { /* 音乐 */
			return VOL_ROLE_BGM;
		}
	}
	return VOL_ROLE_SE;
}

static void apply_volume(void) {
	int vol[MAXVOLCH] = {0};
	int u_master = atomic_load_explicit(&user_master_pct, memory_order_relaxed);
	int u_bgm = atomic_load_explicit(&user_bgm_pct, memory_order_relaxed);
	int u_se = atomic_load_explicit(&user_se_pct, memory_order_relaxed);
	int u_voice = atomic_load_explicit(&user_voice_pct, memory_order_relaxed);
	unsigned u_mask = atomic_load_explicit(&user_mute_mask, memory_order_relaxed);
	bool master_muted = (u_mask & VOLUME_USER_MUTE_MASTER) != 0;

	for (int i = 0; i < MAXVOLCH; i++) {
		if (global_mute || vval[i].mute || master_muted) {
			vol[i] = 0;
			continue;
		}
		enum volume_channel_role role = classify_volume_channel(i);
		int role_pct = u_se;
		bool role_muted = (u_mask & VOLUME_USER_MUTE_SE) != 0;
		if (role == VOL_ROLE_BGM) {
			role_pct = u_bgm;
			role_muted = (u_mask & VOLUME_USER_MUTE_BGM) != 0;
		} else if (role == VOL_ROLE_VOICE) {
			role_pct = u_voice;
			role_muted = (u_mask & VOLUME_USER_MUTE_VOICE) != 0;
		}
		if (role_muted || u_master <= 0 || role_pct <= 0) {
			vol[i] = 0;
			continue;
		}
		long long scaled = ((long long)vval[i].vol * u_master * role_pct + 5000LL) / 10000LL;
		if (scaled < 0) scaled = 0;
		if (scaled > 300) scaled = 300;
		vol[i] = (int)scaled;
	}
	mus_vol_set_valance(vol, MAXVOLCH);
}

void volume_set_user_overrides(int master_pct, int bgm_pct, int se_pct, int voice_pct, unsigned mute_mask) {
	atomic_store_explicit(&user_master_pct, volume_clamp(master_pct, 0, 150), memory_order_relaxed);
	atomic_store_explicit(&user_bgm_pct, volume_clamp(bgm_pct, 0, 200), memory_order_relaxed);
	atomic_store_explicit(&user_se_pct, volume_clamp(se_pct, 0, 200), memory_order_relaxed);
	atomic_store_explicit(&user_voice_pct, volume_clamp(voice_pct, 0, 200), memory_order_relaxed);
	atomic_store_explicit(&user_mute_mask, mute_mask & 0x0fu, memory_order_relaxed);
	atomic_store_explicit(&user_overrides_explicitly_set, true, memory_order_release);
	atomic_store_explicit(&user_overrides_dirty, true, memory_order_release);
	gfx_android_wake_idle();
}

void volume_get_user_overrides(struct volume_user_state *out) {
	if (!out)
		return;
	out->master_pct = atomic_load_explicit(&user_master_pct, memory_order_relaxed);
	out->bgm_pct = atomic_load_explicit(&user_bgm_pct, memory_order_relaxed);
	out->se_pct = atomic_load_explicit(&user_se_pct, memory_order_relaxed);
	out->voice_pct = atomic_load_explicit(&user_voice_pct, memory_order_relaxed);
	out->mute_mask = atomic_load_explicit(&user_mute_mask, memory_order_relaxed);
	out->has_voice = atomic_load_explicit(&volume_has_voice, memory_order_acquire);
	out->initialized = atomic_load_explicit(&volume_initialized, memory_order_acquire);
}

void volume_reset_user_overrides(void) {
	volume_set_user_overrides(100, 100, 100, 100, 0);
}

void volume_poll_user_overrides(void) {
	if (!atomic_load_explicit(&volume_initialized, memory_order_acquire))
		return;
	if (atomic_exchange_explicit(&user_overrides_dirty, false, memory_order_acq_rel)) {
		apply_volume();
	}
}

void volume_apply_user_overrides(void) {
	if (!atomic_load_explicit(&volume_initialized, memory_order_acquire))
		return;
	atomic_store_explicit(&user_overrides_dirty, false, memory_order_release);
	apply_volume();
}

EMSCRIPTEN_KEEPALIVE
void xsystem35_set_audio_mixer(int master_pct, int bgm_pct, int se_pct, int voice_pct, unsigned mute_mask) {
	volume_set_user_overrides(master_pct, bgm_pct, se_pct, voice_pct, mute_mask);
#ifdef __EMSCRIPTEN__
	volume_apply_user_overrides();
#endif
}

EMSCRIPTEN_KEEPALIVE
char *xsystem35_get_audio_mixer_json(void) {
	struct volume_user_state st;
	volume_get_user_overrides(&st);
	char buf[256];
	int n = snprintf(buf, sizeof(buf),
		"{\"supported\":true,\"initialized\":%s,\"hasVoice\":%s,\"master\":%d,\"bgm\":%d,\"se\":%d,\"voice\":%d,\"muteMask\":%u}",
		st.initialized ? "true" : "false",
		st.has_voice ? "true" : "false",
		st.master_pct, st.bgm_pct, st.se_pct, st.voice_pct, st.mute_mask);
	if (n <= 0 || (size_t)n >= sizeof(buf))
		return NULL;
	char *out = malloc((size_t)n + 1);
	if (out)
		memcpy(out, buf, (size_t)n + 1);
	return out;
}

void volume_set_mute_on_unfocus(bool enable) {
	mute_on_unfocus = enable;
}

void volume_on_window_focus(bool focused) {
	bool mute = mute_on_unfocus && !focused;
	if (global_mute == mute)
		return;
	global_mute = mute;
	apply_volume();
}

// Volume.sav per-channel record, matching the format used by the original
// System39.exe.
struct volume_sav_channel {
	uint8_t volume;    // 0-100
	uint8_t mute;
	uint8_t reserved;  // zero
};

void volume_fini(void) {
	for (int i = 0; i < MAXVOLCH; i++) {
		free(vval[i].label);
		vval[i].label = NULL;
		vval[i].vol = 0;
		vval[i].mute = false;
	}
	vval_max = 0;
	mute_on_unfocus = false;
	global_mute = false;
	atomic_store_explicit(&volume_initialized, false, memory_order_release);
	atomic_store_explicit(&volume_has_voice, false, memory_order_release);
	atomic_store_explicit(&user_overrides_dirty, false, memory_order_release);
	atomic_store_explicit(&user_overrides_explicitly_set, false, memory_order_release);
	atomic_store_explicit(&user_master_pct, 100, memory_order_relaxed);
	atomic_store_explicit(&user_bgm_pct, 100, memory_order_relaxed);
	atomic_store_explicit(&user_se_pct, 100, memory_order_relaxed);
	atomic_store_explicit(&user_voice_pct, 100, memory_order_relaxed);
	atomic_store_explicit(&user_mute_mask, 0, memory_order_relaxed);
}

void volume_init(void) {
	int i;
	char fn[PATH_MAX];
	int nvalancer = 0;

	for (i = 0; i < MAXVOLCH; i++) {
		free(vval[i].label);
		vval[i].label = NULL;
	}
	vval_max = 0;

	FILE *fp = nact->files.init ? fopen(nact->files.init, "r") : NULL;
	if (fp) {
		char s[256], s1[256];
		while (fgets(s, 255, fp) != NULL) {
			s1[0] = '\0';
			if (sscanf(s, "VolumeValancer[%d] = \"%255[^\"]\"", &i, s1) != 2)
				continue;
			if (s1[0] == '\0') continue;
			if (i >= MAXVOLCH || i < 0) continue;
			if (!sys_isCharacterEncodingLocked() && nact->encoding == SHIFT_JIS && cjk_looks_like_gbk((const uint8_t *)s1)) {
				sys_setDefaultCharacterEncoding(GBK, false);
			}
			// Decode mixed System39.ini labels accurately even if game text and INI encodings differ.
			int sjis_err = 0, gbk_err = 0, gbk_valid = 0;
			cjk_score_sample((const uint8_t *)s1, &sjis_err, &gbk_err, &gbk_valid);
			CharacterEncoding label_enc = (gbk_valid > 0 && sjis_err > gbk_err) ? GBK
				: (nact->encoding == GBK && gbk_err > sjis_err) ? SHIFT_JIS
				: nact->encoding;
			free(vval[i].label);
			vval[i].label = codeconv(UTF8, label_enc, s1);
			vval_max = max(vval_max, i);
			nvalancer++;
		}
		fclose(fp);
	}

	if (nvalancer == 0) {
		// No VolumeValancer[] is defined (or there is no System39.ini). Fall back
		// to two generic channels that control BGM and sound effects separately.
		vval[BGM_VOLVAL_CH].label = strdup(_("BGM"));
		vval[SE_VOLVAL_CH].label = strdup(_("Sound effects"));
		vval_max = SE_VOLVAL_CH;
	}

	for (i = 0; i < MAXVOLCH; i++) {
		vval[i].vol = 100;
		vval[i].mute = false;
	}

	// Load Volume.sav if it exists.
	snprintf(fn, sizeof(fn), "%s/Volume.sav", nact->files.save_path);
	if (NULL != (fp = fopen(fn, "rb"))) {
		uint8_t header[2];
		if (fread(header, 1, 2, fp) == 2) {
			int nr_channels = header[1];
			for (i = 0; i < nr_channels; i++) {
				struct volume_sav_channel ch;
				if (fread(&ch, sizeof(ch), 1, fp) != 1)
					break;
				if (i >= MAXVOLCH)
					continue;
				vval[i].vol = ch.volume <= 100 ? ch.volume : 100;
				vval[i].mute = ch.mute;
			}
		}
		fclose(fp);
	}

	bool has_voice = false;
	for (i = 0; i <= vval_max && i < MAXVOLCH; i++) {
		if (vval[i].label && classify_volume_channel(i) == VOL_ROLE_VOICE) {
			has_voice = true;
			break;
		}
	}
	atomic_store_explicit(&volume_has_voice, has_voice, memory_order_release);
	atomic_store_explicit(&volume_initialized, true, memory_order_release);
	if (!atomic_load_explicit(&user_overrides_explicitly_set, memory_order_acquire)) {
		const char *env = SDL_getenv("ALICEHUB_AUDIO_MIXER");
		if (env && env[0]) {
			int m = 100, b = 100, s = 100, v = 100;
			unsigned mask = 0;
			if (sscanf(env, "%d,%d,%d,%d,%u", &m, &b, &s, &v, &mask) == 5)
				volume_set_user_overrides(m, b, s, v, mask);
		}
	}
	atomic_store_explicit(&user_overrides_dirty, false, memory_order_release);
	apply_volume();
}

static void volume_save(void) {
	char fn[PATH_MAX];

	snprintf(fn, sizeof(fn), "%s/Volume.sav", nact->files.save_path);
	FILE *fp = fopen(fn, "wb");
	if (!fp) {
		WARNING("Failed to save Volume.sav");
		return;
	}

	int nr_channels = vval_max + 1;
	uint8_t header[2] = { 0, nr_channels };
	fwrite(header, 1, 2, fp);
	for (int i = 0; i < nr_channels; i++) {
		struct volume_sav_channel ch = {
			.volume = vval[i].vol,
			.mute = vval[i].mute,
			.reserved = 0,
		};
		fwrite(&ch, sizeof(ch), 1, fp);
	}
	fclose(fp);
#ifdef __EMSCRIPTEN__
	EM_ASM(if (globalThis.xsystem35?.shell?.syncfs) globalThis.xsystem35.shell.syncfs(););
#endif
}

// The volume controller dialog.

struct volume_state {
	modal base;
};

static bool volume_build(mu_Context *ctx, modal *modal) {
	struct volume_state *st = (struct volume_state *)modal;
	bool keep_open = true;
	int count = vval_max + 1;
	struct volume_channel *ch = vval;

	int nch = 0;
	int label_w = 0;
	for (int i = 0; i < count; i++) {
		if (!ch[i].label)
			continue;
		nch++;
		int lw = ctx->text_width(ctx->style->font, ch[i].label, -1);
		if (lw > label_w)
			label_w = lw;
	}
	label_w += ctx->style->padding * 2;

	int row_h = ctx->text_height(ctx->style->font) + ctx->style->padding * 2;
	int slider_w = 144;
	int gap_w = 16;      // extra space between the slider and the mute checkbox
	const char *mute_label = _("mute");
	int mute_w = row_h + ctx->style->padding * 2
	             + ctx->text_width(ctx->style->font, mute_label, -1);
	int w = label_w + slider_w + gap_w + mute_w + ctx->style->spacing * 3
	        + ctx->style->padding * 2;
	int h = (nch + 1) * (row_h + ctx->style->spacing) + ctx->style->padding * 2
	        + ctx->style->title_height;
	mu_Rect r = modal_centered_rect(w, h);

	if (mu_begin_window_ex(ctx, _("Sound Settings"), r,
	        MU_OPT_NORESIZE | MU_OPT_NOSCROLL)) {
		for (int i = 0; i < count; i++) {
			if (!ch[i].label)
				continue;
			// Each control derives its id from the value pointer, which is the
			// same across rows; push the channel index so the ids stay unique.
			mu_push_id(ctx, &i, sizeof(i));
			mu_layout_row(ctx, 4, (int[]){ label_w, slider_w, gap_w, mute_w }, 0);
			mu_label(ctx, ch[i].label);
			float v = ch[i].vol;
			if (mu_slider_ex(ctx, &v, 0, 100, 1, "%.0f", MU_OPT_ALIGNCENTER)) {
				ch[i].vol = (int)v;
				apply_volume();
			}
			mu_layout_next(ctx);  // spacer cell (gap_w)
			int m = ch[i].mute;
			if (mu_checkbox(ctx, mute_label, &m)) {
				ch[i].mute = m;
				apply_volume();
			}
			mu_pop_id(ctx);
		}

		mu_layout_row(ctx, 1, (int[]){ -1 }, 0);
		if (mu_button(ctx, _("Close")))
			keep_open = false;
		mu_end_window(ctx);
	} else {
		keep_open = false;  // The title-bar close button was clicked.
	}

	if (st->base.cancelled)  // Esc
		keep_open = false;
	return keep_open;
}

EMSCRIPTEN_KEEPALIVE
void volume_dialog_open(void) {
	struct volume_state st = {
		.base = { .build = volume_build, .handler = modal_default_handler },
	};
	modal_run(&st.base);
	volume_save();
}
