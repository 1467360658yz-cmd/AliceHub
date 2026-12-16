/* Copyright (C) 2026 AliceHub Contributors
 *
 * Shared zero-libpng compressed PNG writer for SDL2 / SDL3 surfaces using zlib.
 * Supports 8-bit indexed, 16-bit, 24-bit, and 32-bit surfaces on all platforms,
 * using SDL file I/O so UTF-8 paths work cleanly on Windows as well as POSIX.
 */
#ifndef ALICEHUB_SDL_PNG_SAVE_H
#define ALICEHUB_SDL_PNG_SAVE_H

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#if defined(XSYSTEM35_SDL_VERSION) && XSYSTEM35_SDL_VERSION == 3
#include <SDL3/SDL.h>
#else
#include <SDL.h>
#endif

static inline bool alicehub_path_has_bmp_suffix(const char *path)
{
	if (!path)
		return false;
	size_t len = strlen(path);
	if (len < 4)
		return false;
	const char *ext = path + (len - 4);
	return ext[0] == '.' &&
	       (ext[1] == 'b' || ext[1] == 'B') &&
	       (ext[2] == 'm' || ext[2] == 'M') &&
	       (ext[3] == 'p' || ext[3] == 'P');
}

static inline void alicehub_png_put_be32(uint8_t out[4], uint32_t v)
{
	out[0] = (uint8_t)((v >> 24) & 0xffu);
	out[1] = (uint8_t)((v >> 16) & 0xffu);
	out[2] = (uint8_t)((v >> 8) & 0xffu);
	out[3] = (uint8_t)(v & 0xffu);
}

#if SDL_MAJOR_VERSION >= 3
static inline bool alicehub_png_write_all(SDL_IOStream *io, const void *buf, size_t len)
{
	return len == 0 || SDL_WriteIO(io, buf, len) == len;
}
#else
static inline bool alicehub_png_write_all(SDL_RWops *io, const void *buf, size_t len)
{
	return len == 0 || SDL_RWwrite(io, buf, 1, len) == len;
}
#endif

#if SDL_MAJOR_VERSION >= 3
static inline bool alicehub_png_write_chunk(SDL_IOStream *io, const char type[4],
					    const uint8_t *data, uint32_t len)
#else
static inline bool alicehub_png_write_chunk(SDL_RWops *io, const char type[4],
					    const uint8_t *data, uint32_t len)
#endif
{
	uint8_t hdr[8];
	alicehub_png_put_be32(hdr, len);
	memcpy(hdr + 4, type, 4);
	uLong crc = crc32(0L, Z_NULL, 0);
	crc = crc32(crc, (const Bytef *)type, 4);
	if (len > 0 && data)
		crc = crc32(crc, (const Bytef *)data, len);
	uint8_t crc_be[4];
	alicehub_png_put_be32(crc_be, (uint32_t)crc);
	return alicehub_png_write_all(io, hdr, sizeof(hdr)) &&
	       alicehub_png_write_all(io, data, len) &&
	       alicehub_png_write_all(io, crc_be, sizeof(crc_be));
}

static inline bool alicehub_save_sdl_surface_png(SDL_Surface *src, const char *path)
{
	if (!src || !path || !path[0] || src->w <= 0 || src->h <= 0)
		return false;

	const uint32_t w = (uint32_t)src->w;
	const uint32_t h = (uint32_t)src->h;
	if (w > 16384u || h > 16384u)
		return false;

#if SDL_MAJOR_VERSION >= 3
	SDL_Surface *rgb = SDL_ConvertSurface(src, SDL_PIXELFORMAT_RGB24);
#else
	SDL_Surface *rgb = SDL_ConvertSurfaceFormat(src, SDL_PIXELFORMAT_RGB24, 0);
#endif
	if (!rgb)
		return false;

	const size_t row_bytes = (size_t)w * 3u;
	const size_t raw_size = (size_t)h * (row_bytes + 1u);
	uint8_t *raw = (uint8_t *)malloc(raw_size);
	if (!raw) {
#if SDL_MAJOR_VERSION >= 3
		SDL_DestroySurface(rgb);
#else
		SDL_FreeSurface(rgb);
#endif
		return false;
	}

	bool locked = false;
	if (SDL_MUSTLOCK(rgb)) {
#if SDL_MAJOR_VERSION >= 3
		locked = SDL_LockSurface(rgb);
#else
		locked = (SDL_LockSurface(rgb) == 0);
#endif
		if (!locked) {
			free(raw);
#if SDL_MAJOR_VERSION >= 3
			SDL_DestroySurface(rgb);
#else
			SDL_FreeSurface(rgb);
#endif
			return false;
		}
	}

	const uint8_t *pixels = (const uint8_t *)rgb->pixels;
	const int pitch = rgb->pitch;
	for (uint32_t y = 0; y < h; y++) {
		const uint8_t *src_row = pixels + (size_t)y * (size_t)pitch;
		uint8_t *dst_row = raw + (size_t)y * (row_bytes + 1u);
		/* PNG filter type 1 (Sub): compresses 2D game graphics tightly. */
		dst_row[0] = 1;
		uint8_t *out = dst_row + 1;
		for (size_t x = 0; x < row_bytes; x++) {
			uint8_t left = (x >= 3u) ? src_row[x - 3u] : 0u;
			out[x] = (uint8_t)(src_row[x] - left);
		}
	}

	if (locked)
		SDL_UnlockSurface(rgb);
#if SDL_MAJOR_VERSION >= 3
	SDL_DestroySurface(rgb);
#else
	SDL_FreeSurface(rgb);
#endif

	uLongf zlen = compressBound((uLong)raw_size);
	uint8_t *zbuf = (uint8_t *)malloc((size_t)zlen);
	if (!zbuf) {
		free(raw);
		return false;
	}
	int zrc = compress2(zbuf, &zlen, raw, (uLong)raw_size, Z_DEFAULT_COMPRESSION);
	free(raw);
	if (zrc != Z_OK || zlen > 0xffffffffUL) {
		free(zbuf);
		return false;
	}

#if SDL_MAJOR_VERSION >= 3
	SDL_IOStream *io = SDL_IOFromFile(path, "wb");
#else
	SDL_RWops *io = SDL_RWFromFile(path, "wb");
#endif
	if (!io) {
		free(zbuf);
		return false;
	}

	static const uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
	uint8_t ihdr[13];
	alicehub_png_put_be32(ihdr, w);
	alicehub_png_put_be32(ihdr + 4, h);
	ihdr[8] = 8;  /* bit depth */
	ihdr[9] = 2;  /* color type: RGB */
	ihdr[10] = 0; /* compression */
	ihdr[11] = 0; /* filter */
	ihdr[12] = 0; /* interlace */

	bool ok = alicehub_png_write_all(io, sig, sizeof(sig)) &&
	          alicehub_png_write_chunk(io, "IHDR", ihdr, sizeof(ihdr)) &&
	          alicehub_png_write_chunk(io, "IDAT", zbuf, (uint32_t)zlen) &&
	          alicehub_png_write_chunk(io, "IEND", NULL, 0);

#if SDL_MAJOR_VERSION >= 3
	bool closed = SDL_CloseIO(io);
#else
	bool closed = (SDL_RWclose(io) == 0);
#endif
	free(zbuf);
	return ok && closed;
}

#endif /* ALICEHUB_SDL_PNG_SAVE_H */
