/* Copyright (C) 2019 Nunuhara Cabbage <nunuhara@haniwa.technology>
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
 * along with this program; if not, see <http://gnu.org/licenses/>.
 */

#ifndef SYSTEM4_MIXER_H
#define SYSTEM4_MIXER_H

#include <stdbool.h>
#include <stdint.h>

struct bgi {
	int no;
	int loop_count;
	int loop_start;
	int loop_end;
	int channel;
	int volume;
};

struct wai {
	//int uk1;
	//int uk2;
	int channel;
	//int uk3; // version 4+
};

void bgi_read(const char *path);
struct bgi *bgi_get(int no);
void wai_load(const char *path);
struct wai *wai_get(int no);

void mixer_init(void);
int mixer_get_stream_capacity(void);
void mixer_set_global_focus(bool enabled);
void mixer_set_window_focus(bool focused);
void mixer_set_app_backgrounded(bool backgrounded);
void mixer_flush_state(bool force);
void mixer_handle_device_removed(uint32_t dev);
void mixer_retry_audio_device(void);
bool mixer_has_audio_clock(void);
bool mixer_try_recover_audio_device(void);
#if defined(__EMSCRIPTEN__) || defined(ALICEHUB_TEST_EMSCRIPTEN_AUDIO_YIELD)
void mixer_note_main_thread_yield(void);
uint64_t mixer_last_main_thread_yield_ms(void);
bool mixer_yield_on_audio_poll(void);
#endif
#if defined(ALICEHUB_IOS) || defined(ALICEHUB_OHOS)
bool mixer_fini(void);
#elif defined(__SWITCH__)
void mixer_switch_fini(void);
#endif
int mixer_get_numof(void);
const char *mixer_get_name(int n);
int mixer_set_name(int n, const char *name);
int mixer_get_volume(int n, int *volume);
int mixer_set_volume(int n, int volume);
int mixer_get_mute(int n, int *mute);
int mixer_set_mute(int n, int mute);

#define MIXER_USER_MUTE_MASTER (1u << 0)
#define MIXER_USER_MUTE_BGM    (1u << 1)
#define MIXER_USER_MUTE_SE     (1u << 2)
#define MIXER_USER_MUTE_VOICE  (1u << 3)

struct mixer_user_state {
	int master_pct;
	int bgm_pct;
	int se_pct;
	int voice_pct;
	unsigned mute_mask;
	bool has_voice;
	bool initialized;
};

void mixer_set_user_volumes(int master_pct, int bgm_pct, int se_pct, int voice_pct, unsigned mute_mask);
void mixer_get_user_volumes(struct mixer_user_state *out);
void mixer_reset_user_volumes(void);

struct sts_mixer_stream_t;
int mixer_stream_play(struct sts_mixer_stream_t* stream, int volume);
bool mixer_stream_set_volume(int voice, int volume);
bool mixer_stream_set_volume_stream(struct sts_mixer_stream_t *stream, int volume);
void mixer_stream_stop(int voice);
void mixer_stream_stop_stream(struct sts_mixer_stream_t *stream);

struct archive_data;
struct channel;
enum asset_type;

struct channel *channel_open(enum asset_type type, int no);
// Takes ownership of dfile. Metadata is not applied if metadata_no is negative.
struct channel *channel_open_archive_data(struct archive_data *dfile,
					  enum asset_type type, int metadata_no);
struct channel *channel_open_file(const char *path);
void channel_close(struct channel *ch);
int channel_play(struct channel *ch);
int channel_stop(struct channel *ch);
int channel_is_playing(struct channel *ch);
int channel_set_loop_count(struct channel *ch, int count);
int channel_get_loop_count(struct channel *ch);
int channel_set_loop_start_pos(struct channel *ch, int pos);
int channel_get_loop_start_pos(struct channel *ch);
int channel_set_loop_end_pos(struct channel *ch, int pos);
int channel_get_loop_end_pos(struct channel *ch);
int channel_fade(struct channel *ch, int time, int volume, bool stop);
int channel_fade_with_curve(struct channel *ch, int time, int volume, bool stop, int curve);
int channel_stop_fade(struct channel *ch);
int channel_is_fading(struct channel *ch);
int channel_pause(struct channel *ch);
int channel_restart(struct channel *ch);
int channel_is_paused(struct channel *ch);
int channel_get_pos(struct channel *ch);
int channel_get_length(struct channel *ch);
int channel_get_sample_pos(struct channel *ch);
int channel_get_sample_length(struct channel *ch);
int channel_seek(struct channel *ch, int pos);
int channel_seek_sample(struct channel *ch, int sample_pos);
int channel_reverse_LR(struct channel *ch);
bool channel_is_reversed_LR(struct channel *ch);
int channel_get_volume(struct channel *ch);
int channel_get_time_length(struct channel *ch);
enum channel_source {
	CHANNEL_SOURCE_NONE = 0,
	CHANNEL_SOURCE_ARCHIVE_ID = 1,
	CHANNEL_SOURCE_FILE = 2,
	CHANNEL_SOURCE_ARCHIVE_NAME = 3,
};

int channel_get_data_no(struct channel *ch);
enum channel_source channel_get_source(struct channel *ch);
const char *channel_get_file_path(struct channel *ch);
const char *channel_get_asset_name(struct channel *ch);
void channel_set_archive_name(struct channel *ch, const char *name);
int channel_get_group(struct channel *ch);
bool channel_set_group(struct channel *ch, int group);

#endif /* SYSTEM4_MIXER_H */
