/* Copyright (C) 2026 AliceHub Contributors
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

#ifndef SYSTEM4_GFX_SHADER_CACHE_H
#define SYSTEM4_GFX_SHADER_CACHE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "gfx/gl.h"

struct gfx_shader_attrib {
	GLuint index;
	const char *name;
};

struct gfx_shader_cache_stats {
	bool enabled;
	uint32_t hits;
	uint32_t misses;
	uint32_t stores;
	uint32_t load_failures;
	uint32_t store_failures;
	uint32_t purged_files;
	uint64_t driver_fingerprint;
};

/* Initialize (or re-initialize after GL context recovery) the persistent
 * OpenGL ES / OpenGL program binary cache. Must be called with an active
 * GL context.
 */
void gfx_shader_cache_init(void);

/* Release resources and log cumulative cache statistics. */
void gfx_shader_cache_fini(void);

/* Returns true if program binary caching is active for the current context. */
bool gfx_shader_cache_is_enabled(void);

/* Copy a snapshot of runtime cache statistics into *out. */
void gfx_shader_cache_get_stats(struct gfx_shader_cache_stats *out);

/* Compute the 32-char lowercase hex cache key (128-bit truncated SHA-256)
 * binding the active GPU driver fingerprint, full vertex/fragment shader
 * source parts, and any explicit glBindAttribLocation bindings.
 */
bool gfx_shader_cache_compute_key(
	const char *const *vs_parts, size_t nr_vs,
	const char *const *fs_parts, size_t nr_fs,
	const struct gfx_shader_attrib *attribs, size_t nr_attribs,
	char key_hex_out[33]);

/* Attempt to create and load a linked GL program from the binary cache.
 * Returns a valid linked program ID on cache hit, or 0 on miss/failure
 * (automatically removing corrupt or driver-rejected cache files).
 */
GLuint gfx_shader_cache_load_program(const char *key_hex);

/* Mark a newly created program with GL_PROGRAM_BINARY_RETRIEVABLE_HINT
 * before glLinkProgram() so the driver retains binary data for retrieval.
 */
void gfx_shader_cache_prepare_program(GLuint program);

/* Extract and atomically persist a successfully linked program binary. */
bool gfx_shader_cache_store_program(const char *key_hex, GLuint program);

#endif /* SYSTEM4_GFX_SHADER_CACHE_H */
