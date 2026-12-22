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

#include <assert.h>
#include <stdlib.h>
#include <string.h>

#include "system4.h"
#include "system4/archive.h"
#include "system4/buffer.h"

#include "asset_manager.h"
#include "audio.h"
#include "id_pool.h"
#include "mixer.h"
#include "xsystem4.h"

/*
 * Common audio interface for SACT2/KiwiSoundEngine.
 * This is just a wrapper over the generic audio interface in audio_mixer.c.
 */

static struct id_pool wav;
static struct id_pool bgm;

// Anonymous channels for playing sounds in-engine. audio_update must be called
// periodically to clean up channels that have finished playing.
#define NR_ANONYMOUS_CHANNELS 64
static struct channel *anonymous_channels[NR_ANONYMOUS_CHANNELS];
static bool anonymous_is_system[NR_ANONYMOUS_CHANNELS];
static bool audio_initialized;

void audio_init(void)
{
	if (audio_initialized)
		return;

	id_pool_init(&wav, 0);
	id_pool_init(&bgm, 0);

	for (int i = 0; i < NR_ANONYMOUS_CHANNELS; i++) {
		anonymous_channels[i] = NULL;
		anonymous_is_system[i] = false;
	}

	mixer_init();
	audio_initialized = true;
}

void audio_reset(void)
{
	for (int i = id_pool_get_first(&wav); i >= 0; i = id_pool_get_next(&wav, i)) {
		wav_unprepare(i);
	}
	for (int i = id_pool_get_first(&bgm); i >= 0; i = id_pool_get_next(&bgm, i)) {
		bgm_unprepare(i);
	}
	for (int i = 0; i < NR_ANONYMOUS_CHANNELS; i++) {
		if (anonymous_channels[i]) {
			channel_close(anonymous_channels[i]);
			anonymous_channels[i] = NULL;
		}
		anonymous_is_system[i] = false;
	}
}

void audio_update(void)
{
	mixer_flush_state(false);
	for (int i = 0; i < NR_ANONYMOUS_CHANNELS; i++) {
		if (anonymous_channels[i]) {
			if (!channel_is_playing(anonymous_channels[i])) {
				channel_close(anonymous_channels[i]);
				anonymous_channels[i] = NULL;
				anonymous_is_system[i] = false;
			}
		}
	}
}

#if defined(ALICEHUB_IOS) || defined(ALICEHUB_OHOS)
void audio_end_session(void)
{
	if (!audio_initialized)
		return;
	mixer_flush_state(true);
	audio_reset();
	id_pool_delete(&wav);
	id_pool_delete(&bgm);
	audio_initialized = false;
}
#endif

static bool audio_play_sound_ex(int sound_no, bool is_system)
{
	for (int i = 0; i < NR_ANONYMOUS_CHANNELS; i++) {
		if (!anonymous_channels[i]) {
			struct channel *ch = channel_open(ASSET_SOUND, sound_no);
			if (!ch)
				return false;
			if (!channel_play(ch)) {
				channel_close(ch);
				return false;
			}
			anonymous_channels[i] = ch;
			anonymous_is_system[i] = is_system;
			return true;
		}
	}
	WARNING("Failed to allocate anonymous audio channel");
	return false;
}

bool audio_play_sound(int sound_no)
{
	return audio_play_sound_ex(sound_no, false);
}

bool audio_play_system_sound(int sound_no)
{
	return audio_play_sound_ex(sound_no, true);
}

bool audio_play_archive_data(struct archive_data *dfile)
{
	if (!dfile)
		return false;
	for (int i = 0; i < NR_ANONYMOUS_CHANNELS; i++) {
		if (!anonymous_channels[i]) {
			struct channel *ch = channel_open_archive_data(dfile, ASSET_SOUND, AUDIO_NO_METADATA);
			if (!ch)
				return false;
			if (!channel_play(ch)) {
				channel_close(ch);
				return false;
			}
			anonymous_channels[i] = ch;
			anonymous_is_system[i] = false;
			return true;
		}
	}
	archive_free_data(dfile);
	WARNING("Failed to allocate anonymous audio channel");
	return false;
}

void audio_stop_non_system_channels(void)
{
	for (int i = 0; i < NR_ANONYMOUS_CHANNELS; i++) {
		if (anonymous_channels[i] && !anonymous_is_system[i]) {
			channel_close(anonymous_channels[i]);
			anonymous_channels[i] = NULL;
		}
	}
}

bool wav_exists(int no) { return asset_exists(ASSET_SOUND, no); }
bool bgm_exists(int no) { return asset_exists(ASSET_BGM, no); }

static int audio_prepare(struct id_pool *pool, int id, enum asset_type type, int no)
{
	if (id < 0)
		return 0;
	struct channel *ch = channel_open(type, no);
	struct channel *old = id_pool_set(pool, id, ch);
	if (old)
		channel_close(old);
	return !!ch;
}

int wav_prepare(int id, int no) { return audio_prepare(&wav, id, ASSET_SOUND, no); }
int bgm_prepare(int id, int no) { return audio_prepare(&bgm, id, ASSET_BGM, no); }

static int audio_unprepare(struct id_pool *pool, int id)
{
	struct channel *ch = id_pool_release(pool, id);
	if (!ch)
		return 0;
	channel_close(ch);
	return 1;
}

int wav_unprepare(int id) { return audio_unprepare(&wav, id); }
int bgm_unprepare(int id) { return audio_unprepare(&bgm, id); }

static int audio_play(struct id_pool *pool, int id)
{
	if (id < 0)
		return 0;
	struct channel *ch = id_pool_get(pool, id);
	if (!ch) {
		/* Playing an unprepared valid channel (e.g. legacy quicksave without a
		 * WAV chunk or optional missing SE) degrades to a silent no-op instead
		 * of tripping fatal SACT2 "!SACT.Sound_Play(%d)" script errors. */
		WARNING("Tried to play from unprepared audio channel %d", id);
		return 1;
	}
	if (!channel_is_playing(ch)) {
		int sample_len = channel_get_sample_length(ch);
		if (sample_len > 0 && channel_get_sample_pos(ch) >= sample_len)
			channel_seek_sample(ch, 0);
	}
	if (!mixer_has_audio_clock())
		mixer_try_recover_audio_device();
	if (channel_play(ch))
		return 1;
	if (!mixer_has_audio_clock()) {
		/* Audio output is temporarily unavailable (e.g. Android audio route
		 * switch / backgrounded / headless). channel_play() leaves voice=-1 so
		 * IsPlay() wait loops never hang; return 1 so SACT2 scripts don't abort. */
		WARNING("Audio output unavailable while playing channel %d; continuing silently", id);
		return 1;
	}
	return 0;
}
int wav_play(int id) { return audio_play(&wav, id); }
int bgm_play(int id) { return audio_play(&bgm, id); }

static int audio_stop(struct id_pool *pool, int id)
{
	if (id < 0)
		return 0;
	struct channel *ch = id_pool_get(pool, id);
	if (!ch) {
		/* Stopping an already-stopped / unprepared valid channel is an
		 * idempotent success in SACT2.dll (avoids "!SACT.Sound_Stop(%d)"
		 * script errors in Rance 06 / Sengoku Rance). */
		return 1;
	}
	return channel_stop(ch);
}
int wav_stop(int id) { return audio_stop(&wav, id); }
int bgm_stop(int id) { return audio_stop(&bgm, id); }

static int audio_is_playing(struct id_pool *pool, int id)
{
	struct channel *ch = id_pool_get(pool, id);
	if (!ch || !channel_is_playing(ch))
		return 0;
#if defined(__EMSCRIPTEN__) || defined(ALICEHUB_TEST_EMSCRIPTEN_AUDIO_YIELD)
	if (mixer_yield_on_audio_poll()) {
		ch = id_pool_get(pool, id);
		return ch && channel_is_playing(ch);
	}
#endif
	return 1;
}
bool wav_is_playing(int id) { return audio_is_playing(&wav, id); }
bool bgm_is_playing(int id) { return audio_is_playing(&bgm, id); }

static int audio_set_loop_count(struct id_pool *pool, int id, int count)
{
	struct channel *ch = id_pool_get(pool, id);
	if (!ch)
		return 0;
	return channel_set_loop_count(ch, count);
}
int wav_set_loop_count(int id, int count) { return audio_set_loop_count(&wav, id, count); }
int bgm_set_loop_count(int id, int count) { return audio_set_loop_count(&bgm, id, count); }

static int audio_get_loop_count(struct id_pool *pool, int id)
{
	struct channel *ch = id_pool_get(pool, id);
	if (!ch)
		return 0;
	return channel_get_loop_count(ch);
}
int wav_get_loop_count(int id) { return audio_get_loop_count(&wav, id); }
int bgm_get_loop_count(int id) { return audio_get_loop_count(&bgm, id); }

static int audio_set_loop_start_pos(struct id_pool *pool, int id, int pos)
{
	struct channel *ch = id_pool_get(pool, id);
	if (!ch)
		return 0;
	return channel_set_loop_start_pos(ch, pos);
}
int wav_set_loop_start_pos(int id, int pos) { return audio_set_loop_start_pos(&wav, id, pos); }
int bgm_set_loop_start_pos(int id, int pos) { return audio_set_loop_start_pos(&bgm, id, pos); }

static int audio_set_loop_end_pos(struct id_pool *pool, int id, int pos)
{
	struct channel *ch = id_pool_get(pool, id);
	if (!ch)
		return 0;
	return channel_set_loop_end_pos(ch, pos);
}
int wav_set_loop_end_pos(int id, int pos) { return audio_set_loop_end_pos(&wav, id, pos); }
int bgm_set_loop_end_pos(int id, int pos) { return audio_set_loop_end_pos(&bgm, id, pos); }

static int audio_fade(struct id_pool *pool, int id, int time, int volume, bool stop)
{
	struct channel *ch = id_pool_get(pool, id);
	if (!ch)
		return 0;
	return channel_fade(ch, time, volume, stop);
}
int wav_fade(int id, int time, int volume, bool stop) { return audio_fade(&wav, id, time, volume, stop); }
int bgm_fade(int id, int time, int volume, bool stop) { return audio_fade(&bgm, id, time, volume, stop); }

static int audio_stop_fade(struct id_pool *pool, int id)
{
	if (id < 0)
		return 0;
	struct channel *ch = id_pool_get(pool, id);
	if (!ch)
		return 1;
	return channel_stop_fade(ch);
}
int wav_stop_fade(int id) { return audio_stop_fade(&wav, id); }
int bgm_stop_fade(int id) { return audio_stop_fade(&bgm, id); }

static bool audio_is_fading(struct id_pool *pool, int id)
{
	struct channel *ch = id_pool_get(pool, id);
	if (!ch || !channel_is_fading(ch))
		return false;
#if defined(__EMSCRIPTEN__) || defined(ALICEHUB_TEST_EMSCRIPTEN_AUDIO_YIELD)
	if (mixer_yield_on_audio_poll()) {
		ch = id_pool_get(pool, id);
		return ch && channel_is_fading(ch);
	}
#endif
	return true;
}
bool wav_is_fading(int id) { return audio_is_fading(&wav, id); }
bool bgm_is_fading(int id) { return audio_is_fading(&bgm, id); }

static int audio_pause(struct id_pool *pool, int id)
{
	struct channel *ch = id_pool_get(pool, id);
	if (!ch)
		return 0;
	return channel_pause(ch);
}
int wav_pause(int id) { return audio_pause(&wav, id); }
int bgm_pause(int id) { return audio_pause(&bgm, id); }

static int audio_restart(struct id_pool *pool, int id)
{
	struct channel *ch = id_pool_get(pool, id);
	if (!ch)
		return 0;
	return channel_restart(ch);
}
int wav_restart(int id) { return audio_restart(&wav, id); }
int bgm_restart(int id) { return audio_restart(&bgm, id); }

static bool audio_is_paused(struct id_pool *pool, int id)
{
	struct channel *ch = id_pool_get(pool, id);
	if (!ch)
		return 0;
	return channel_is_paused(ch);
}
bool wav_is_paused(int id) { return audio_is_paused(&wav, id); }
bool bgm_is_paused(int id) { return audio_is_paused(&bgm, id); }

static int audio_get_pos(struct id_pool *pool, int id)
{
	struct channel *ch = id_pool_get(pool, id);
	if (!ch)
		return 0;
#if defined(__EMSCRIPTEN__) || defined(ALICEHUB_TEST_EMSCRIPTEN_AUDIO_YIELD)
	if (channel_is_playing(ch) && mixer_yield_on_audio_poll()) {
		ch = id_pool_get(pool, id);
		if (!ch)
			return 0;
	}
#endif
	return channel_get_pos(ch);
}
int wav_get_pos(int id) { return audio_get_pos(&wav, id); }
int bgm_get_pos(int id) { return audio_get_pos(&bgm, id); }

static int audio_get_length(struct id_pool *pool, int id)
{
	struct channel *ch = id_pool_get(pool, id);
	if (!ch)
		return 0;
	return channel_get_length(ch);
}
int wav_get_length(int id) { return audio_get_length(&wav, id); }
int bgm_get_length(int id) { return audio_get_length(&bgm, id); }

static int audio_get_sample_pos(struct id_pool *pool, int id)
{
	struct channel *ch = id_pool_get(pool, id);
	if (!ch)
		return 0;
#if defined(__EMSCRIPTEN__) || defined(ALICEHUB_TEST_EMSCRIPTEN_AUDIO_YIELD)
	if (channel_is_playing(ch) && mixer_yield_on_audio_poll()) {
		ch = id_pool_get(pool, id);
		if (!ch)
			return 0;
	}
#endif
	return channel_get_sample_pos(ch);
}
int wav_get_sample_pos(int id) { return audio_get_sample_pos(&wav, id); }
int bgm_get_sample_pos(int id) { return audio_get_sample_pos(&bgm, id); }

static int audio_get_sample_length(struct id_pool *pool, int id)
{
	struct channel *ch = id_pool_get(pool, id);
	if (!ch)
		return 0;
	return channel_get_sample_length(ch);
}
int wav_get_sample_length(int id) { return audio_get_sample_length(&wav, id); }
int bgm_get_sample_length(int id) { return audio_get_sample_length(&bgm, id); }

static int audio_seek(struct id_pool *pool, int id, int pos)
{
	struct channel *ch = id_pool_get(pool, id);
	if (!ch)
		return 0;
	return channel_seek(ch, pos);
}
int wav_seek(int id, int pos) { return audio_seek(&wav, id, pos); }
int bgm_seek(int id, int pos) { return audio_seek(&bgm, id, pos); }

int wav_get_unused_channel(void) { return id_pool_get_unused(&wav); }
int bgm_get_unused_channel(void) { return id_pool_get_unused(&bgm); }

static int audio_reverse_LR(struct id_pool *pool, int id)
{
	struct channel *ch = id_pool_get(pool, id);
	if (!ch)
		return 0;
	return channel_reverse_LR(ch);
}
int wav_reverse_LR(int id) { return audio_reverse_LR(&wav, id); }
int bgm_reverse_LR(int id) { return audio_reverse_LR(&bgm, id); }

static int audio_get_volume(struct id_pool *pool, int id)
{
	struct channel *ch = id_pool_get(pool, id);
	if (!ch)
		return 0;
#if defined(__EMSCRIPTEN__) || defined(ALICEHUB_TEST_EMSCRIPTEN_AUDIO_YIELD)
	if (channel_is_fading(ch) && mixer_yield_on_audio_poll()) {
		ch = id_pool_get(pool, id);
		if (!ch)
			return 0;
	}
#endif
	return channel_get_volume(ch);
}
int wav_get_volume(int id) { return audio_get_volume(&wav, id); }
int bgm_get_volume(int id) { return audio_get_volume(&bgm, id); }

static int audio_get_time_length(struct id_pool *pool, int id)
{
	struct channel *ch = id_pool_get(pool, id);
	if (!ch)
		return 0;
	return channel_get_time_length(ch);
}
int wav_get_time_length(int id) { return audio_get_time_length(&wav, id); }
int bgm_get_time_length(int id) { return audio_get_time_length(&bgm, id); }

static int audio_get_data_length(enum asset_type type, int no) {
	struct channel *ch = channel_open(type, no);
	if (!ch)
		return 0;
	int len = channel_get_time_length(ch);
	channel_close(ch);
	return len;
}

int wav_get_data_length(int no) { return audio_get_data_length(ASSET_SOUND, no); }
int bgm_get_data_length(int no) { return audio_get_data_length(ASSET_BGM, no); }

static int audio_get_data_no(struct id_pool *pool, int id)
{
	struct channel *ch = id_pool_get(pool, id);
	if (!ch)
		return -1;
	return channel_get_data_no(ch);
}

int wav_get_group_num(int id)
{
	int no = audio_get_data_no(&wav, id);
	if (no < 0)
		return 0;
	return wav_get_group_num_from_data_num(no);
}
//int bgm_get_group_num(int channel);

static int audio_prepare_from_file(struct id_pool *pool, int id, char *filename)
{
	if (id < 0)
		return 0;
	struct channel *ch = channel_open_file(filename);
	struct channel *old = id_pool_set(pool, id, ch);
	if (old)
		channel_close(old);
	return !!ch;
}

int wav_prepare_from_file(int id, char *filename) { return audio_prepare_from_file(&wav, id, filename); }
int bgm_prepare_from_file(int id, char *filename) { return audio_prepare_from_file(&bgm, id, filename); }

static int audio_prepare_from_archive_data(struct id_pool *pool, int id,
					   enum asset_type type, int metadata_no,
					   struct archive_data *dfile)
{
	if (!dfile)
		return 0;
	if (id < 0) {
		archive_free_data(dfile);
		return 0;
	}
	struct channel *ch = channel_open_archive_data(dfile, type, metadata_no);
	struct channel *old = id_pool_set(pool, id, ch);
	if (old)
		channel_close(old);
	return !!ch;
}

int wav_prepare_from_archive_data(int id, int metadata_no, struct archive_data *dfile)
{
	return audio_prepare_from_archive_data(
		&wav, id, ASSET_SOUND, metadata_no, dfile);
}

int bgm_prepare_from_archive_data(int id, int metadata_no, struct archive_data *dfile)
{
	return audio_prepare_from_archive_data(
		&bgm, id, ASSET_BGM, metadata_no, dfile);
}

static int audio_prepare_by_name(struct id_pool *pool, int id,
				 enum asset_type type, int metadata_no,
				 const char *name)
{
	if (id < 0 || !name || !name[0] || !asset_supports_name(type))
		return 0;
	struct archive_data *dfile = asset_get_by_name(type, name, NULL);
	if (!dfile)
		return 0;
	int r = audio_prepare_from_archive_data(pool, id, type, metadata_no, dfile);
	if (r) {
		struct channel *ch = id_pool_get(pool, id);
		if (ch)
			channel_set_archive_name(ch, name);
	}
	return r;
}

int wav_prepare_by_name(int id, int metadata_no, const char *name)
{
	return audio_prepare_by_name(&wav, id, ASSET_SOUND, metadata_no, name);
}

int bgm_prepare_by_name(int id, int metadata_no, const char *name)
{
	return audio_prepare_by_name(&bgm, id, ASSET_BGM, metadata_no, name);
}

int wav_get_group_num_from_data_num(int no)
{
	struct wai *wai = wai_get(no);
	return wai ? wai->channel : 0;
}

static bool audio_channel_source_info(struct channel *ch, enum channel_source *src_out,
				      int *data_no_out, const char **str_out, size_t *str_len_out)
{
	enum channel_source src = channel_get_source(ch);
	int data_no = channel_get_data_no(ch);
	const char *str = NULL;
	size_t str_len = 0;

	if (src == CHANNEL_SOURCE_ARCHIVE_ID) {
		if (data_no <= 0)
			return false;
	} else if (src == CHANNEL_SOURCE_FILE) {
		str = channel_get_file_path(ch);
		if (!str || !str[0])
			return false;
		str_len = strlen(str);
		if (str_len > 4096)
			return false;
		data_no = 0;
	} else if (src == CHANNEL_SOURCE_ARCHIVE_NAME) {
		str = channel_get_asset_name(ch);
		if (!str || !str[0])
			return false;
		str_len = strlen(str);
		if (str_len > 4096)
			return false;
	} else {
		return false;
	}

	*src_out = src;
	*data_no_out = data_no;
	*str_out = str;
	*str_len_out = str_len;
	return true;
}

static bool audio_validate_tagged_records(const uint8_t *data, size_t len,
					  int32_t max_count, size_t tail_bytes)
{
	struct buffer vr;
	buffer_init(&vr, (uint8_t *)data, len);
	if (buffer_remaining(&vr) < 8)
		return false;
	(void)buffer_read_int32(&vr);
	int32_t count = buffer_read_int32(&vr);
	if (count < 0 || count > max_count)
		return false;
	for (int i = 0; i < count; i++) {
		if (buffer_remaining(&vr) < 16)
			return false;
		int32_t id = buffer_read_int32(&vr);
		int32_t src = buffer_read_int32(&vr);
		(void)buffer_read_int32(&vr); // data_no
		int32_t str_len = buffer_read_int32(&vr);
		if (id < 0 || id >= 262144 || str_len < 0 || str_len > 4096 ||
				buffer_remaining(&vr) < (size_t)str_len + tail_bytes)
			return false;
		if (src == CHANNEL_SOURCE_ARCHIVE_ID) {
			if (str_len != 0)
				return false;
		} else if (src == CHANNEL_SOURCE_FILE || src == CHANNEL_SOURCE_ARCHIVE_NAME) {
			if (str_len == 0 || memchr(buffer_data(&vr), '\0', (size_t)str_len))
				return false;
		} else {
			return false;
		}
		buffer_skip(&vr, (size_t)str_len + tail_bytes);
	}
	return buffer_remaining(&vr) == 0;
}

uint8_t *audio_quicksave_bgm(size_t *len_out)
{
	if (!len_out)
		return NULL;
	*len_out = 0;
	if (!audio_initialized)
		return NULL;

	bool need_v2 = false;
	for (int id = id_pool_get_first(&bgm); id >= 0; id = id_pool_get_next(&bgm, id)) {
		struct channel *ch = id_pool_get(&bgm, id);
		enum channel_source src;
		int data_no;
		const char *str;
		size_t str_len;
		if (ch && audio_channel_source_info(ch, &src, &data_no, &str, &str_len) &&
				src != CHANNEL_SOURCE_ARCHIVE_ID) {
			need_v2 = true;
			break;
		}
	}

	struct buffer w;
	buffer_init(&w, NULL, 0);
	buffer_write_int32(&w, need_v2 ? 2 : 1); // version
	size_t count_pos = w.index;
	buffer_write_int32(&w, 0);

	int count = 0;
	for (int id = id_pool_get_first(&bgm); id >= 0; id = id_pool_get_next(&bgm, id)) {
		struct channel *ch = id_pool_get(&bgm, id);
		if (!ch)
			continue;
		enum channel_source src;
		int data_no;
		const char *str;
		size_t str_len;
		if (!audio_channel_source_info(ch, &src, &data_no, &str, &str_len))
			continue;
		buffer_write_int32(&w, id);
		if (need_v2) {
			buffer_write_int32(&w, (int32_t)src);
			buffer_write_int32(&w, data_no);
			buffer_write_int32(&w, (uint32_t)str_len);
			if (str_len > 0)
				buffer_write_bytes(&w, (const uint8_t *)str, str_len);
		} else {
			buffer_write_int32(&w, data_no);
		}
		buffer_write_int32(&w, channel_is_playing(ch) ? 1 : 0);
		buffer_write_int32(&w, channel_is_paused(ch) ? 1 : 0);
		buffer_write_int32(&w, channel_get_volume(ch));
		buffer_write_int32(&w, channel_get_loop_count(ch));
		buffer_write_int32(&w, channel_get_loop_start_pos(ch));
		buffer_write_int32(&w, channel_get_loop_end_pos(ch));
		buffer_write_int32(&w, channel_get_sample_pos(ch));
		count++;
	}
	if (count == 0) {
		free(w.buf);
		return NULL;
	}
	buffer_write_int32_at(&w, count_pos, (uint32_t)count);
	*len_out = w.index;
	return w.buf;
}

bool audio_quickload_bgm(const uint8_t *data, size_t len)
{
	if (!audio_initialized)
		return true;

	int32_t ver = 0;
	if (data && len > 0) {
		struct buffer vr;
		buffer_init(&vr, (uint8_t *)data, len);
		if (buffer_remaining(&vr) < 8)
			return false;
		ver = buffer_read_int32(&vr);
		int32_t count = buffer_read_int32(&vr);
		if (ver == 1) {
			if (count < 0 || count > 1024)
				return false;
			if (buffer_remaining(&vr) != (size_t)count * 36)
				return false;
		} else if (ver == 2) {
			if (!audio_validate_tagged_records(data, len, 1024, 28))
				return false;
		} else {
			return false;
		}
	}

	audio_reset();
	if (!data || len == 0)
		return true;

	struct buffer r;
	buffer_init(&r, (uint8_t *)data, len);
	ver = buffer_read_int32(&r);
	int32_t count = buffer_read_int32(&r);
	for (int i = 0; i < count; i++) {
		int32_t id = buffer_read_int32(&r);
		int32_t src = CHANNEL_SOURCE_ARCHIVE_ID;
		int32_t data_no = 0;
		char *str_buf = NULL;
		if (ver == 2) {
			src = buffer_read_int32(&r);
			data_no = buffer_read_int32(&r);
			int32_t str_len = buffer_read_int32(&r);
			if (str_len > 0) {
				str_buf = xmalloc((size_t)str_len + 1);
				memcpy(str_buf, buffer_data(&r), (size_t)str_len);
				str_buf[str_len] = '\0';
				buffer_skip(&r, (size_t)str_len);
			}
		} else {
			data_no = buffer_read_int32(&r);
		}
		int32_t playing = buffer_read_int32(&r);
		int32_t paused = buffer_read_int32(&r);
		int32_t volume = buffer_read_int32(&r);
		int32_t loop_count = buffer_read_int32(&r);
		int32_t loop_start = buffer_read_int32(&r);
		int32_t loop_end = buffer_read_int32(&r);
		int32_t sample_pos = buffer_read_int32(&r);

		bool prepared = false;
		if (id >= 0 && id < 262144) {
			if (src == CHANNEL_SOURCE_ARCHIVE_ID && data_no > 0) {
				prepared = bgm_prepare(id, data_no) != 0;
			} else if (src == CHANNEL_SOURCE_FILE && str_buf) {
				prepared = bgm_prepare_from_file(id, str_buf) != 0;
			} else if (src == CHANNEL_SOURCE_ARCHIVE_NAME && str_buf) {
				prepared = bgm_prepare_by_name(id, data_no, str_buf) != 0;
			}
		}
		free(str_buf);

		if (prepared) {
			struct channel *ch = id_pool_get(&bgm, id);
			if (ch) {
				channel_set_loop_count(ch, loop_count);
				if (loop_end > loop_start) {
					channel_set_loop_start_pos(ch, loop_start);
					channel_set_loop_end_pos(ch, loop_end);
				}
				channel_fade(ch, 0, volume, false);
				if (sample_pos > 0)
					channel_seek_sample(ch, sample_pos);
				if (playing) {
					channel_play(ch);
					if (paused)
						channel_pause(ch);
				}
			}
		}
	}
	return true;
}

uint8_t *audio_quicksave_wav(size_t *len_out)
{
	if (!len_out)
		return NULL;
	*len_out = 0;
	if (!audio_initialized)
		return NULL;

	struct buffer w;
	buffer_init(&w, NULL, 0);
	buffer_write_int32(&w, 1); // version
	size_t count_pos = w.index;
	buffer_write_int32(&w, 0);

	int count = 0;
	for (int id = id_pool_get_first(&wav); id >= 0; id = id_pool_get_next(&wav, id)) {
		struct channel *ch = id_pool_get(&wav, id);
		if (!ch)
			continue;
		enum channel_source src;
		int data_no;
		const char *str;
		size_t str_len;
		if (!audio_channel_source_info(ch, &src, &data_no, &str, &str_len))
			continue;
		buffer_write_int32(&w, id);
		buffer_write_int32(&w, (int32_t)src);
		buffer_write_int32(&w, data_no);
		buffer_write_int32(&w, (uint32_t)str_len);
		if (str_len > 0)
			buffer_write_bytes(&w, (const uint8_t *)str, str_len);
		buffer_write_int32(&w, channel_is_playing(ch) ? 1 : 0);
		buffer_write_int32(&w, channel_is_paused(ch) ? 1 : 0);
		buffer_write_int32(&w, channel_get_volume(ch));
		buffer_write_int32(&w, channel_get_loop_count(ch));
		buffer_write_int32(&w, channel_get_loop_start_pos(ch));
		buffer_write_int32(&w, channel_get_loop_end_pos(ch));
		buffer_write_int32(&w, channel_get_sample_pos(ch));
		buffer_write_int32(&w, channel_is_reversed_LR(ch) ? 1 : 0);
		count++;
	}
	if (count == 0) {
		free(w.buf);
		return NULL;
	}
	buffer_write_int32_at(&w, count_pos, (uint32_t)count);
	*len_out = w.index;
	return w.buf;
}

bool audio_quickload_wav(const uint8_t *data, size_t len)
{
	if (!audio_initialized)
		return true;

	if (data && len > 0) {
		struct buffer vr;
		buffer_init(&vr, (uint8_t *)data, len);
		if (buffer_remaining(&vr) < 8)
			return false;
		if (buffer_read_int32(&vr) != 1)
			return false;
		if (!audio_validate_tagged_records(data, len, 4096, 32))
			return false;
	}

	for (int id = id_pool_get_first(&wav); id >= 0; id = id_pool_get_next(&wav, id)) {
		wav_unprepare(id);
	}
	if (!data || len == 0)
		return true;

	struct buffer r;
	buffer_init(&r, (uint8_t *)data, len);
	(void)buffer_read_int32(&r);
	int32_t count = buffer_read_int32(&r);
	for (int i = 0; i < count; i++) {
		int32_t id = buffer_read_int32(&r);
		int32_t src = buffer_read_int32(&r);
		int32_t data_no = buffer_read_int32(&r);
		int32_t str_len = buffer_read_int32(&r);
		char *str_buf = NULL;
		if (str_len > 0) {
			str_buf = xmalloc((size_t)str_len + 1);
			memcpy(str_buf, buffer_data(&r), (size_t)str_len);
			str_buf[str_len] = '\0';
			buffer_skip(&r, (size_t)str_len);
		}
		int32_t playing = buffer_read_int32(&r);
		int32_t paused = buffer_read_int32(&r);
		int32_t volume = buffer_read_int32(&r);
		int32_t loop_count = buffer_read_int32(&r);
		int32_t loop_start = buffer_read_int32(&r);
		int32_t loop_end = buffer_read_int32(&r);
		int32_t sample_pos = buffer_read_int32(&r);
		int32_t swapped = buffer_read_int32(&r);

		bool prepared = false;
		if (id >= 0 && id < 262144) {
			if (src == CHANNEL_SOURCE_ARCHIVE_ID && data_no > 0) {
				prepared = wav_prepare(id, data_no) != 0;
			} else if (src == CHANNEL_SOURCE_FILE && str_buf) {
				prepared = wav_prepare_from_file(id, str_buf) != 0;
			} else if (src == CHANNEL_SOURCE_ARCHIVE_NAME && str_buf) {
				prepared = wav_prepare_by_name(id, data_no, str_buf) != 0;
			}
		}
		free(str_buf);

		if (prepared) {
			struct channel *ch = id_pool_get(&wav, id);
			if (ch) {
				channel_set_loop_count(ch, loop_count);
				if (loop_end > loop_start) {
					channel_set_loop_start_pos(ch, loop_start);
					channel_set_loop_end_pos(ch, loop_end);
				}
				channel_fade(ch, 0, volume, false);
				if (swapped)
					channel_reverse_LR(ch);
				if (playing) {
					if (sample_pos > 0)
						channel_seek_sample(ch, sample_pos);
					channel_play(ch);
					if (paused)
						channel_pause(ch);
				}
			}
		}
	}
	return true;
}
