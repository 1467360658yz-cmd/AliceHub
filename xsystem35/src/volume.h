/*
 * volume.h  System39.ini volume controller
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

#ifndef __VOLUME_H__
#define __VOLUME_H__

#include <stdbool.h>

// Reads System39.ini / Volume.sav and applies the volumes.
void volume_init(void);

// Releases allocated volume-valancer state.
void volume_fini(void);

// Opens the modal volume controller dialog.
void volume_dialog_open(void);

// Enables muting audio while the window is unfocused (-mute_on_unfocus).
void volume_set_mute_on_unfocus(bool enable);

// Notifies the volume controller of window focus changes.
void volume_on_window_focus(bool focused);

#define VOLUME_USER_MUTE_MASTER (1u << 0)
#define VOLUME_USER_MUTE_BGM    (1u << 1)
#define VOLUME_USER_MUTE_SE     (1u << 2)
#define VOLUME_USER_MUTE_VOICE  (1u << 3)

struct volume_user_state {
	int master_pct;
	int bgm_pct;
	int se_pct;
	int voice_pct;
	unsigned mute_mask;
	bool has_voice;
	bool initialized;
};

// Thread-safe live user audio mixer overrides (non-destructive; never written to Volume.sav).
void volume_set_user_overrides(int master_pct, int bgm_pct, int se_pct, int voice_pct, unsigned mute_mask);
void volume_get_user_overrides(struct volume_user_state *out);
void volume_reset_user_overrides(void);
// Called on the main game thread (e.g. from nact_callback) to apply pending JNI overrides safely.
void volume_poll_user_overrides(void);
// Immediate apply for main-thread / unit-test callers.
void volume_apply_user_overrides(void);

#endif /* __VOLUME_H__ */
