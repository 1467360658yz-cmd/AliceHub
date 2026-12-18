/*
 * bgm.emscripten.c  BGM (*BA.ALD) emscripten implementation
 *
 * Copyright (C) 2021 <KichikuouChrome@gmail.com>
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
#include <emscripten.h>
#include "portab.h"
#include "ald_manager.h"
#include "nact.h"
#include "bgm.h"
#include "audio_meta.h"
#include "system.h"
#include "music_private.h"

static DRIFILETYPE bgm_dri_type = DRIFILE_BGM;
static int bgm_base_no = 0;

bool musbgm_init(DRIFILETYPE type, int base_no) {
	bgm_dri_type = type;
	bgm_base_no = base_no;
	if (type == DRIFILE_BGM)
		return bgi_read(nact->files.bgi);
	else
		EM_ASM({ xsystem35.cdPlayer.setBGMLoader($0, $1); }, type, base_no);
	return true;
}

void musbgm_exit(void) {
	musbgm_stopall(0);
}

void musbgm_reset(void) {
	musbgm_stopall(0);
}

EM_JS(void, bgm_play_data_js, (int no, int time, int vol, int loop, double loop_start, double loop_end, const uint8_t *buf, uint32_t len), {
	xsystem35.cdPlayer.playData(no, buf, len, loop, loop_start, loop_end, time * 10, vol / 100);
});

EM_JS(void, bgm_play_fallback_js, (int no, int time, int vol, int loop, double loop_start, double loop_end), {
	xsystem35.cdPlayer.play(no, loop, loop_start, loop_end, time * 10, vol / 100);
});

bool musbgm_play(int no, int time, int vol, int loop_count) {
	double loop_start = 0.0;
	double loop_end = 0.0;
	bgi_t *bgi = bgi_find(no);
	if (bgi && bgi->len > bgi->looptop && bgi->looptop >= 0) {
		loop_start = (double)bgi->looptop / 44100.0;
		loop_end = (double)bgi->len / 44100.0;
	}
	dridata *dfile = ald_getdata(bgm_dri_type, no + bgm_base_no - 1);
	if (!dfile && bgm_dri_type != DRIFILE_BGM)
		dfile = ald_getdata(DRIFILE_BGM, no - 1);
	if (dfile) {
		bgm_play_data_js(no, time, vol, loop_count == 0 ? 1 : 0, loop_start, loop_end, dfile->data, dfile->size);
		ald_freedata(dfile);
		return true;
	}
	bgm_play_fallback_js(no, time, vol, loop_count == 0 ? 1 : 0, loop_start, loop_end);
	return true;
}

EM_JS(void, musbgm_stop, (int no, int time), {
	xsystem35.cdPlayer.stop(time * 10);
});

EM_JS(void, musbgm_fade, (int no, int time, int vol), {
	xsystem35.cdPlayer.fade(time * 10, vol / 100);
});

int musbgm_getpos(int no) {
	int t = EM_ASM_INT({ return xsystem35.cdPlayer.getPosition(); });
	if (!t || (t & 0xff) != no)
		return 0;
	return (t >> 8) * 100 / 75;  // frame -> 10ms
}

int musbgm_getlen(int no) {
	bgi_t *bgi = bgi_find(no);
	if (!bgi) return 0;

	// FIXME: This assumes 44.1kHz
	return bgi->len / 441;
}

bool musbgm_isplaying(int no) {
	int t = EM_ASM_INT({ return xsystem35.cdPlayer.getPosition(); });
	return ((t & 0xff) == no);
}

void musbgm_stopall(int time) {
	musbgm_stop(0, time);
}

void musbgm_wait(int no, int timeout) {
	for (int i = 0; i * 16 < timeout * 10; i++) {
		if (!musbgm_isplaying(no))
			break;
		sys_wait_vsync();
	}
}

void musbgm_reapply_valance(void) {
	EM_ASM({ xsystem35.cdPlayer.setValance($0); }, prv.volval[BGM_VOLVAL_CH]);
}
