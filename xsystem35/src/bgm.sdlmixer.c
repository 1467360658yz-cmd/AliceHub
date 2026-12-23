/*
 * bgm.sdlmixer.c: BGM (*BA.ALD) playback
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

#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "sdl_compat.h"

#include "portab.h"
#include "system.h"
#include "nact.h"
#include "bgm.h"
#include "bgm_loop.h"
#include "audio_meta.h"
#include "music_private.h"
#include "ald_manager.h"
#include "mixer.h"

static DRIFILETYPE dri_type;
static int base_no;
static int current_no;
static int current_vol = 100;  // game-requested volume (0-100)
static mixer_music *music;
static dridata* dfile;
static uint8_t *patched_data;
static Uint32 start_time;

static void apply_music_volume(int vol) {
	if (vol < 0) vol = 0;
	if (vol > 100) vol = 100;
	current_vol = vol;
	if (music)
		mixer_music_set_gain(music, current_vol * prv.volval[BGM_VOLVAL_CH] / 10000.0f);
}

void musbgm_reapply_valance(void) {
	apply_music_volume(current_vol);
}

static void free_music() {
	current_no = 0;
	if (music) {
		mixer_music_free(music);
		music = NULL;
	}
	if (patched_data) {
		free(patched_data);
		patched_data = NULL;
	}
	if (dfile) {
		ald_freedata(dfile);
		dfile = NULL;
	}
}

static mixer_music *bgm_load(int no, int loop_count, bool *loop_embedded) {
	free_music();
	if (loop_embedded)
		*loop_embedded = false;

	int ald_no = no + base_no - 1;
	dfile = ald_getdata(dri_type, ald_no);
	if (dfile == NULL) {
		WARNING("Failed to open BGM %d", ald_no);
		return NULL;
	}

	const void *load_data = dfile->data;
	size_t load_size = dfile->size;
	bgi_t *bgi = (dri_type == DRIFILE_BGM) ? bgi_find(no) : NULL;
	bgm_patched_t patched = {0};
	if (bgm_apply_loop_points(dfile->data, dfile->size,
	                          bgi != NULL,
	                          bgi ? (int64_t)bgi->looptop : 0,
	                          bgi ? (int64_t)bgi->len : 0,
	                          loop_count,
	                          &patched)) {
		patched_data = patched.data;
		load_data = patched.data;
		load_size = patched.size;
	}
	if (loop_embedded)
		*loop_embedded = patched.loop_embedded;

	music = mixer_music_load(load_data, load_size);
	if (music == NULL && patched_data != NULL) {
		free(patched_data);
		patched_data = NULL;
		if (loop_embedded)
			*loop_embedded = false;
		music = mixer_music_load(dfile->data, dfile->size);
	}
	if (music == NULL) {
		WARNING("Failed to load BGM %d: %s", ald_no, SDL_GetError());
		free_music();
		return NULL;
	}

	current_no = no;
	return music;
}

bool musbgm_init(DRIFILETYPE type, int base) {
	dri_type = type;
	base_no = base;
	if (type == DRIFILE_BGM)
		return bgi_read(nact->files.bgi);
	return true;
}

void musbgm_exit(void) {
	free_music();
	bgi_clear();
	current_vol = 100;
}

void musbgm_reset(void) {
	free_music();
}

bool musbgm_play(int no, int time, int vol, int loop_count) {
	if (current_no)
		musbgm_stop(current_no, 0);

	bool loop_embedded = false;
	if (!bgm_load(no, loop_count, &loop_embedded))
		return false;

	apply_music_volume(vol);
	// mixer_music_play takes total play count (-1 = infinite, 1 = once, 2 = twice).
	// When finite repeats are encoded inside the container (e.g. WAV smpl),
	// play the outer stream once so the loop count is not multiplied.
	int loops = loop_count <= 0 ? -1 : (loop_embedded ? 1 : loop_count);
	if (!mixer_music_play(music, loops, time * 10)) {
		free_music();
		return false;
	}
	start_time = SDL_GetTicks();

	return true;
}

void musbgm_stop(int no, int time) {
	if (no && no == current_no && music)
		mixer_music_fade_out(music, time * 10);
}

void musbgm_fade(int no, int time, int vol) {
	if (!no || no != current_no)
		return;

	// SDL_mixer doesn't provide arbitrary fading, so just set the volume immediately.
	apply_music_volume(vol);
}

int musbgm_getpos(int no) {
	if (!musbgm_isplaying(no))
		return 0;

	// FIXME: This is not correct after loop
	return (SDL_GetTicks() - start_time) / 10;
}

int musbgm_getlen(int no) {
	bgi_t *bgi = bgi_find(no);
	if (!bgi) return 0;

	// FIXME: This assumes 44.1kHz
	return bgi->len / 441;
}

bool musbgm_isplaying(int no) {
	return no && no == current_no && music && mixer_music_playing(music);
}

void musbgm_stopall(int time) {
	musbgm_stop(current_no, time);
}

void musbgm_wait(int no, int timeout) {
	while (timeout-- > 0 && !nact->is_quit && musbgm_isplaying(no))
		sys_sleep(10);
}
