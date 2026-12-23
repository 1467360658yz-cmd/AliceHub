/*
 * bgm_loop.h: Inject BGI loop points into in-memory Ogg Vorbis / WAV BGM streams
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef __BGM_LOOP_H__
#define __BGM_LOOP_H__

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
	uint8_t *data;      // malloc'd buffer when patched; NULL otherwise
	size_t size;        // byte length of patched buffer
	bool loop_embedded; // true when finite loop_count is encoded in the container
} bgm_patched_t;

/*
 * Applies loop points to an in-memory BGM audio buffer so SDL_mixer loops
 * seamlessly between loop_start and loop_end instead of restarting from 0:00.
 *
 * - Ogg Vorbis: rewrites the Vorbis comment header with LOOPSTART / LOOPEND
 *   (clamped to the stream's total PCM samples from the last Ogg granule pos).
 * - Uncompressed WAV: injects or updates the "smpl" loop chunk (inclusive end).
 * - If has_bgi is false, repairs broken/incomplete embedded loop tags (e.g.
 *   OGG LOOPSTART without LOOPEND or loop_end past EOF, or WAV smpl end >= EOF).
 *
 * Returns true if out->data was allocated (caller owns and must free(out->data)).
 * Returns false if the original buffer should be passed unchanged.
 */
bool bgm_apply_loop_points(
	const uint8_t *data,
	size_t size,
	bool has_bgi,
	int64_t bgi_looptop,
	int64_t bgi_len,
	int loop_count,
	bgm_patched_t *out);

#endif /* __BGM_LOOP_H__ */
