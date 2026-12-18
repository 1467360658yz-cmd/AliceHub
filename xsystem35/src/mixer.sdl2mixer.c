/*
 * Copyright (C) 2026 kichikuou <KichikuouChrome@gmail.com>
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

#include <math.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "sdl_compat.h"
#include <SDL_mixer.h>

#include "mixer.h"

// MIX_INIT_FLUIDSYNTH was renamed to MIX_INIT_MID in SDL_mixer 2.0.2
#if (SDL_MIXER_MAJOR_VERSION == 2) && (SDL_MIXER_MINOR_VERSION == 0) && (SDL_MIXER_PATCHLEVEL < 2)
#define MIX_INIT_MID MIX_INIT_FLUIDSYNTH
#endif

#define SAMPLE_RATE 44100
#define BYTES_PER_FRAME 4
#define MIXER_MAX_BOOST_CHANNELS 256
#define MIXER_BOOST_EPSILON 1.0001f

struct mixer_sound {
	Mix_Chunk *chunk;
	int16_t *samples;  // owned by this sound if not NULL
};

// SDL_mixer plays one Mix_Music at a time. These functions control the music
// only while it is the one that played last.
struct mixer_music {
	Mix_Music *mus;
	float gain;
};

static int output_rate = SAMPLE_RATE;
static _Atomic uint16_t output_format_atomic = AUDIO_S16LSB;
static mixer_music *current_music;
static int current_music_loops;
static bool current_music_paused;
static bool resume_music_on_reopen;
static int saved_num_channels;
static int saved_buffer_size;
static bool mixer_initialized;
static bool mixer_paused;

static float channel_desired_gain[MIXER_MAX_BOOST_CHANNELS];
static _Atomic uint32_t channel_boost_bits[MIXER_MAX_BOOST_CHANNELS];
static _Atomic bool channel_effect_active[MIXER_MAX_BOOST_CHANNELS];
static _Atomic uint32_t post_boost_bits;
static _Atomic bool post_effect_active;

static bool mixer_reopen_device(void);

#ifndef AUDIO_S16MSB
#define AUDIO_S16MSB 0x9010
#endif
#ifndef AUDIO_F32LSB
#define AUDIO_F32LSB 0x8120
#endif
#ifndef AUDIO_F32MSB
#define AUDIO_F32MSB 0x9120
#endif
#ifndef SDLCALL
#define SDLCALL
#endif

static inline uint32_t f32_to_u32(float v) {
	uint32_t bits = 0;
	memcpy(&bits, &v, sizeof(bits));
	return bits;
}

static inline float u32_to_f32(uint32_t bits) {
	float v = 0.0f;
	memcpy(&v, &bits, sizeof(v));
	return v;
}

static inline uint16_t read_u16_end(const uint8_t *p, bool be) {
	return be ? (uint16_t)(((uint16_t)p[0] << 8) | p[1])
	          : (uint16_t)(((uint16_t)p[1] << 8) | p[0]);
}

static inline void write_u16_end(uint8_t *p, uint16_t v, bool be) {
	if (be) {
		p[0] = (uint8_t)(v >> 8);
		p[1] = (uint8_t)(v & 0xffu);
	} else {
		p[0] = (uint8_t)(v & 0xffu);
		p[1] = (uint8_t)(v >> 8);
	}
}

static inline uint32_t read_u32_end(const uint8_t *p, bool be) {
	return be ? (((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3])
	          : (((uint32_t)p[3] << 24) | ((uint32_t)p[2] << 16) | ((uint32_t)p[1] << 8) | p[0]);
}

static inline void write_u32_end(uint8_t *p, uint32_t v, bool be) {
	if (be) {
		p[0] = (uint8_t)((v >> 24) & 0xffu);
		p[1] = (uint8_t)((v >> 16) & 0xffu);
		p[2] = (uint8_t)((v >> 8) & 0xffu);
		p[3] = (uint8_t)(v & 0xffu);
	} else {
		p[0] = (uint8_t)(v & 0xffu);
		p[1] = (uint8_t)((v >> 8) & 0xffu);
		p[2] = (uint8_t)((v >> 16) & 0xffu);
		p[3] = (uint8_t)((v >> 24) & 0xffu);
	}
}

static inline float mixer_soft_clip(float s) {
	if (!isfinite(s))
		return 0.0f;
	if (s > 0.9f)
		return 0.9f + 0.1f * tanhf((s - 0.9f) / 0.1f);
	if (s < -0.9f)
		return -0.9f + 0.1f * tanhf((s + 0.9f) / 0.1f);
	return s;
}

static inline bool mixer_boost_format_supported(Uint16 fmt) {
	return fmt == AUDIO_S16LSB || fmt == AUDIO_S16MSB ||
	       fmt == AUDIO_F32LSB || fmt == AUDIO_F32MSB;
}

#ifdef MIX_CHANNEL_POST
static void apply_boost_to_stream(void *stream, int len, float boost, Uint16 fmt) {
	if (!stream || len <= 0 || !(boost > MIXER_BOOST_EPSILON))
		return;
	uint8_t *bytes = (uint8_t *)stream;
	if (fmt == AUDIO_S16LSB || fmt == AUDIO_S16MSB) {
		int count = len / 2;
		bool be = (fmt == AUDIO_S16MSB);
		for (int i = 0; i < count; i++) {
			int16_t s = (int16_t)read_u16_end(bytes + i * 2, be);
			float norm = (float)s / 32768.0f;
			float y = mixer_soft_clip(norm * boost);
			long scaled = lroundf(y * 32767.0f);
			if (scaled > 32767)
				scaled = 32767;
			else if (scaled < -32768)
				scaled = -32768;
			write_u16_end(bytes + i * 2, (uint16_t)(int16_t)scaled, be);
		}
	} else if (fmt == AUDIO_F32LSB || fmt == AUDIO_F32MSB) {
		int count = len / 4;
		bool be = (fmt == AUDIO_F32MSB);
		for (int i = 0; i < count; i++) {
			float s = u32_to_f32(read_u32_end(bytes + i * 4, be));
			float y = mixer_soft_clip(s * boost);
			write_u32_end(bytes + i * 4, f32_to_u32(y), be);
		}
	}
}

static void SDLCALL channel_boost_effect(int chan, void *stream, int len, void *udata) {
	(void)udata;
	if (chan < 0 || chan >= MIXER_MAX_BOOST_CHANNELS)
		return;
	float boost = u32_to_f32(atomic_load_explicit(&channel_boost_bits[chan], memory_order_relaxed));
	if (!(boost > MIXER_BOOST_EPSILON))
		return;
	Uint16 fmt = atomic_load_explicit(&output_format_atomic, memory_order_relaxed);
	apply_boost_to_stream(stream, len, boost, fmt);
}

static void SDLCALL channel_boost_done(int chan, void *udata) {
	(void)udata;
	if (chan >= 0 && chan < MIXER_MAX_BOOST_CHANNELS)
		atomic_store_explicit(&channel_effect_active[chan], false, memory_order_release);
}

static void SDLCALL post_boost_effect(int chan, void *stream, int len, void *udata) {
	(void)chan;
	(void)udata;
	float boost = u32_to_f32(atomic_load_explicit(&post_boost_bits, memory_order_relaxed));
	if (!(boost > MIXER_BOOST_EPSILON))
		return;
	Uint16 fmt = atomic_load_explicit(&output_format_atomic, memory_order_relaxed);
	apply_boost_to_stream(stream, len, boost, fmt);
}

static void SDLCALL post_boost_done(int chan, void *udata) {
	(void)chan;
	(void)udata;
	atomic_store_explicit(&post_effect_active, false, memory_order_release);
}
#endif

static int to_mix_volume(float gain) {
	if (!(gain > 0.0f))
		return 0;
	if (gain >= 1.0f)
		return MIX_MAX_VOLUME;
	int v = (int)(gain * MIX_MAX_VOLUME + 0.5f);
	return v > MIX_MAX_VOLUME ? MIX_MAX_VOLUME : v;
}

static float sanitize_gain(float gain) {
	if (!isfinite(gain) || gain < 0.0f)
		return 0.0f;
	if (gain > 3.0f)
		return 3.0f;
	return gain;
}

static void reset_boost_state(void) {
	uint32_t one = f32_to_u32(1.0f);
	for (int i = 0; i < MIXER_MAX_BOOST_CHANNELS; i++) {
		channel_desired_gain[i] = 1.0f;
		atomic_store_explicit(&channel_boost_bits[i], one, memory_order_relaxed);
		atomic_store_explicit(&channel_effect_active[i], false, memory_order_relaxed);
	}
	atomic_store_explicit(&post_boost_bits, one, memory_order_relaxed);
	atomic_store_explicit(&post_effect_active, false, memory_order_relaxed);
}

static void sync_channel_gain(int channel) {
	if (channel < 0 || channel >= MIXER_MAX_BOOST_CHANNELS)
		return;
	float desired = sanitize_gain(channel_desired_gain[channel]);
	float post = u32_to_f32(atomic_load_explicit(&post_boost_bits, memory_order_relaxed));
	if (!(post > 1.0f))
		post = 1.0f;
	float eff = desired / post;
	Uint16 fmt = atomic_load_explicit(&output_format_atomic, memory_order_relaxed);

	if (eff > MIXER_BOOST_EPSILON && mixer_boost_format_supported(fmt)) {
		atomic_store_explicit(&channel_boost_bits[channel], f32_to_u32(eff), memory_order_relaxed);
		if (mixer_initialized) {
			Mix_Volume(channel, MIX_MAX_VOLUME);
#ifdef MIX_CHANNEL_POST
			if (!atomic_exchange_explicit(&channel_effect_active[channel], true, memory_order_acq_rel)) {
				if (!Mix_RegisterEffect(channel, channel_boost_effect, channel_boost_done, NULL))
					atomic_store_explicit(&channel_effect_active[channel], false, memory_order_release);
			}
#endif
		}
	} else {
		atomic_store_explicit(&channel_boost_bits[channel], f32_to_u32(1.0f), memory_order_relaxed);
		if (mixer_initialized) {
			Mix_Volume(channel, to_mix_volume(eff));
#ifdef MIX_CHANNEL_POST
			if (atomic_load_explicit(&channel_effect_active[channel], memory_order_acquire))
				Mix_UnregisterEffect(channel, channel_boost_effect);
#endif
		}
	}
}

static void sync_all_channel_gains(void) {
	int limit = saved_num_channels < MIXER_MAX_BOOST_CHANNELS ? saved_num_channels : MIXER_MAX_BOOST_CHANNELS;
	for (int i = 0; i < limit; i++)
		sync_channel_gain(i);
}

static void sync_music_gain(void) {
	float old_post = u32_to_f32(atomic_load_explicit(&post_boost_bits, memory_order_relaxed));
	float desired = (current_music && !current_music_paused) ? sanitize_gain(current_music->gain) : 0.0f;
	Uint16 fmt = atomic_load_explicit(&output_format_atomic, memory_order_relaxed);
	float new_post = 1.0f;

#ifdef MIX_CHANNEL_POST
	if (desired > MIXER_BOOST_EPSILON && mixer_boost_format_supported(fmt)) {
		new_post = desired;
		atomic_store_explicit(&post_boost_bits, f32_to_u32(new_post), memory_order_relaxed);
		if (mixer_initialized) {
			Mix_VolumeMusic(MIX_MAX_VOLUME);
			if (!atomic_exchange_explicit(&post_effect_active, true, memory_order_acq_rel)) {
				if (!Mix_RegisterEffect(MIX_CHANNEL_POST, post_boost_effect, post_boost_done, NULL))
					atomic_store_explicit(&post_effect_active, false, memory_order_release);
			}
		}
	} else {
		atomic_store_explicit(&post_boost_bits, f32_to_u32(1.0f), memory_order_relaxed);
		if (mixer_initialized) {
			if (current_music)
				Mix_VolumeMusic(to_mix_volume(sanitize_gain(current_music->gain)));
			if (atomic_load_explicit(&post_effect_active, memory_order_acquire))
				Mix_UnregisterEffect(MIX_CHANNEL_POST, post_boost_effect);
		}
	}
#else
	(void)desired;
	(void)fmt;
	atomic_store_explicit(&post_boost_bits, f32_to_u32(1.0f), memory_order_relaxed);
	if (mixer_initialized && current_music)
		Mix_VolumeMusic(to_mix_volume(sanitize_gain(current_music->gain)));
#endif

	if (fabsf(new_post - old_post) > 1e-5f)
		sync_all_channel_gains();
}

bool mixer_init(int num_channels, int buffer_size) {
	saved_num_channels = 0;
	saved_buffer_size = 0;
	mixer_initialized = false;
	mixer_paused = false;
	current_music = NULL;
	current_music_loops = 0;
	current_music_paused = false;
	resume_music_on_reopen = false;
	reset_boost_state();
	Mix_Init(MIX_INIT_MP3 | MIX_INIT_OGG);
	if (Mix_OpenAudioDevice(SAMPLE_RATE, AUDIO_S16LSB, 2, buffer_size, NULL, SDL_AUDIO_ALLOW_FREQUENCY_CHANGE) < 0)
		return false;
	saved_num_channels = num_channels;
	saved_buffer_size = buffer_size;
	mixer_initialized = true;
	Uint16 fmt = AUDIO_S16LSB;
	Mix_QuerySpec(&output_rate, &fmt, NULL);
	atomic_store_explicit(&output_format_atomic, fmt, memory_order_relaxed);
	Mix_AllocateChannels(num_channels);
#if defined(ALICEHUB_IOS) || defined(__SWITCH__) || defined(ALICEHUB_LINUX) || defined(ALICEHUB_OHOS)
	extern void midi_tsf_audio_ready(void);
	midi_tsf_audio_ready();
#endif
	return true;
}

void mixer_quit(void) {
#ifdef MIX_CHANNEL_POST
	if (mixer_initialized && atomic_load_explicit(&post_effect_active, memory_order_acquire))
		Mix_UnregisterEffect(MIX_CHANNEL_POST, post_boost_effect);
#endif
	mixer_initialized = false;
	mixer_paused = false;
	saved_num_channels = 0;
	current_music = NULL;
	current_music_loops = 0;
	current_music_paused = false;
	resume_music_on_reopen = false;
	reset_boost_state();
	Mix_CloseAudio();
	Mix_Quit();
}

bool mixer_init_midi(void) {
	return Mix_Init(MIX_INIT_MID) == MIX_INIT_MID;
}

void mixer_quit_midi(void) {
	Mix_Quit();
}

static mixer_sound *sound_new(Mix_Chunk *chunk, int16_t *samples) {
	mixer_sound *sound = malloc(sizeof(mixer_sound));
	sound->chunk = chunk;
	sound->samples = samples;
	return sound;
}

mixer_sound *mixer_sound_load(const void *data, size_t size) {
	Mix_Chunk *chunk = Mix_LoadWAV_RW(SDL_IOFromConstMem(data, size), 1);
	if (!chunk)
		return NULL;
	return sound_new(chunk, NULL);
}

mixer_sound *mixer_sound_from_samples(int16_t *samples, size_t frames) {
	Mix_Chunk *chunk = Mix_QuickLoad_RAW((Uint8 *)samples, frames * BYTES_PER_FRAME);
	if (!chunk) {
		free(samples);
		return NULL;
	}
	return sound_new(chunk, samples);
}

void mixer_sound_free(mixer_sound *sound) {
	Mix_FreeChunk(sound->chunk);
	free(sound->samples);
	free(sound);
}

int mixer_sound_duration_ms(mixer_sound *sound) {
	return sound->chunk->alen * 1000LL / (output_rate * BYTES_PER_FRAME);
}

int16_t *mixer_decode(const void *data, size_t size, size_t *frames) {
	Mix_Chunk *chunk = Mix_LoadWAV_RW(SDL_IOFromConstMem(data, size), 1);
	if (!chunk)
		return NULL;
	int16_t *samples = malloc(chunk->alen);
	if (samples) {
		memcpy(samples, chunk->abuf, chunk->alen);
		*frames = chunk->alen / BYTES_PER_FRAME;
	}
	Mix_FreeChunk(chunk);
	return samples;
}

bool mixer_channel_play(int channel, mixer_sound *sound, int loops) {
	int played = Mix_PlayChannel(channel, sound->chunk, loops);
	if (played < 0)
		return false;
	sync_channel_gain(played);
	return true;
}

void mixer_channel_halt(int channel) {
	Mix_HaltChannel(channel);
}

void mixer_channel_fade_out(int channel, int ms) {
	Mix_FadeOutChannel(channel, ms);
}

void mixer_channel_pause(int channel) {
	Mix_Pause(channel);
}

void mixer_channel_resume(int channel) {
	Mix_Resume(channel);
}

bool mixer_channel_playing(int channel) {
	return Mix_Playing(channel);
}

void mixer_channel_set_gain(int channel, float gain) {
	float clean = sanitize_gain(gain);
	if (channel >= 0 && channel < MIXER_MAX_BOOST_CHANNELS) {
		channel_desired_gain[channel] = clean;
		sync_channel_gain(channel);
	} else {
		Mix_Volume(channel, to_mix_volume(clean));
	}
}

static mixer_music *music_new(Mix_Music *mus) {
	if (!mus)
		return NULL;
	mixer_music *music = malloc(sizeof(mixer_music));
	music->mus = mus;
	music->gain = 1.0f;
	return music;
}

mixer_music *mixer_music_load(const void *data, size_t size) {
	return music_new(Mix_LoadMUS_RW(SDL_IOFromConstMem(data, size), SDL_TRUE));
}

mixer_music *mixer_music_load_midi(const void *data, size_t size) {
	return music_new(Mix_LoadMUSType_RW(SDL_IOFromConstMem(data, size), MUS_MID, SDL_TRUE));
}

mixer_music *mixer_music_load_file(const char *path) {
	return music_new(Mix_LoadMUS(path));
}

void mixer_music_free(mixer_music *music) {
	if (music == current_music) {
		current_music = NULL;
		current_music_loops = 0;
		current_music_paused = false;
		resume_music_on_reopen = false;
		sync_music_gain();
	}
	Mix_FreeMusic(music->mus);
	free(music);
}

bool mixer_music_play(mixer_music *music, int play_count, int fade_in_ms) {
	if (!mixer_initialized && saved_num_channels > 0 && !mixer_paused)
		mixer_reopen_device();
	if (Mix_FadeInMusic(music->mus, play_count, fade_in_ms) != 0)
		return false;
	current_music = music;
	current_music_loops = play_count;
	current_music_paused = false;
	resume_music_on_reopen = false;
	sync_music_gain();
	return true;
}

void mixer_music_fade_out(mixer_music *music, int ms) {
	if (music == current_music) {
		resume_music_on_reopen = false;
		Mix_FadeOutMusic(ms);
	}
}

void mixer_music_pause(mixer_music *music) {
	if (music == current_music) {
		current_music_paused = true;
		Mix_PauseMusic();
		sync_music_gain();
	}
}

void mixer_music_resume(mixer_music *music) {
	if (music == current_music) {
		current_music_paused = false;
		Mix_ResumeMusic();
		sync_music_gain();
	}
}

bool mixer_music_playing(mixer_music *music) {
	return music == current_music && (Mix_PlayingMusic() || resume_music_on_reopen);
}

void mixer_music_set_gain(mixer_music *music, float gain) {
	music->gain = sanitize_gain(gain);
	if (music == current_music)
		sync_music_gain();
}

static bool mixer_reopen_device(void) {
	if (mixer_initialized || saved_num_channels <= 0)
		return mixer_initialized;
	int rate = output_rate > 0 ? output_rate : SAMPLE_RATE;
	if (Mix_OpenAudioDevice(rate, AUDIO_S16LSB, 2, saved_buffer_size, NULL, 0) < 0)
		return false;
	mixer_initialized = true;
	Uint16 fmt = AUDIO_S16LSB;
	Mix_QuerySpec(&output_rate, &fmt, NULL);
	atomic_store_explicit(&output_format_atomic, fmt, memory_order_relaxed);
	for (int i = 0; i < MIXER_MAX_BOOST_CHANNELS; i++)
		atomic_store_explicit(&channel_effect_active[i], false, memory_order_relaxed);
	atomic_store_explicit(&post_effect_active, false, memory_order_relaxed);
	Mix_AllocateChannels(saved_num_channels);
#if defined(ALICEHUB_IOS) || defined(__SWITCH__) || defined(ALICEHUB_LINUX) || defined(ALICEHUB_OHOS)
	extern void midi_tsf_audio_ready(void);
	midi_tsf_audio_ready();
#endif
	if (resume_music_on_reopen && current_music) {
		resume_music_on_reopen = false;
		if (Mix_PlayMusic(current_music->mus, current_music_loops) == 0) {
			if (current_music_paused)
				Mix_PauseMusic();
		}
	}
	sync_music_gain();
	sync_all_channel_gains();
	if (mixer_paused)
		mixer_pause_all(true);
	return true;
}

void mixer_pause_all(bool paused) {
	mixer_paused = paused;
	if (!paused && !mixer_initialized && saved_num_channels > 0)
		mixer_reopen_device();
#if defined(ALICEHUB_IOS) || defined(__SWITCH__) || defined(ALICEHUB_LINUX) || defined(ALICEHUB_OHOS)
	extern void midi_tsf_pause_all(bool paused);
	midi_tsf_pause_all(paused);
#endif
	if (paused) {
		Mix_Pause(-1);
		Mix_PauseMusic();
	} else {
		Mix_Resume(-1);
		if (!current_music_paused)
			Mix_ResumeMusic();
	}
#if SDL_MIXER_VERSION_ATLEAST(2, 8, 0)
	if (mixer_initialized)
		Mix_PauseAudio(paused ? 1 : 0);
#endif
}

void mixer_handle_device_removed(void) {
	if (!mixer_initialized || saved_num_channels <= 0)
		return;
	if (current_music && Mix_PlayingMusic())
		resume_music_on_reopen = true;
	mixer_initialized = false;
	Mix_CloseAudio();
	if (!mixer_paused)
		mixer_reopen_device();
}

void mixer_retry_audio_device(void) {
	if (!mixer_initialized && saved_num_channels > 0 && !mixer_paused)
		mixer_reopen_device();
}
