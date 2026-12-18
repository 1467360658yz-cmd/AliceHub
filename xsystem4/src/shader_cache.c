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

#include <ctype.h>
#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#include <direct.h>
#include <process.h>
#include <sys/stat.h>
#include <wchar.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#endif

#include <SDL.h>
#include "system4.h"
#include "system4/file.h"
#include "gfx/shader_cache.h"

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

#ifndef GL_VENDOR
#define GL_VENDOR 0x1F00
#endif
#ifndef GL_RENDERER
#define GL_RENDERER 0x1F01
#endif
#ifndef GL_VERSION
#define GL_VERSION 0x1F02
#endif
#ifndef GL_SHADING_LANGUAGE_VERSION
#define GL_SHADING_LANGUAGE_VERSION 0x8B8C
#endif
#ifndef GL_PROGRAM_BINARY_RETRIEVABLE_HINT
#define GL_PROGRAM_BINARY_RETRIEVABLE_HINT 0x8257
#endif
#ifndef GL_PROGRAM_BINARY_LENGTH
#define GL_PROGRAM_BINARY_LENGTH 0x8741
#endif
#ifndef GL_NUM_PROGRAM_BINARY_FORMATS
#define GL_NUM_PROGRAM_BINARY_FORMATS 0x87FE
#endif
#ifndef GL_PROGRAM_BINARY_FORMATS
#define GL_PROGRAM_BINARY_FORMATS 0x87FF
#endif

#if defined(GL_APIENTRY)
#define SC_GLAPIENTRY GL_APIENTRY
#elif defined(APIENTRY)
#define SC_GLAPIENTRY APIENTRY
#elif defined(_WIN32)
#define SC_GLAPIENTRY __stdcall
#else
#define SC_GLAPIENTRY
#endif

typedef void (SC_GLAPIENTRY *pfn_glProgramParameteri_t)(GLuint program, GLenum pname, GLint value);
typedef void (SC_GLAPIENTRY *pfn_glGetProgramBinary_t)(
	GLuint program, GLsizei bufSize, GLsizei *length, GLenum *binaryFormat, void *binary);
typedef void (SC_GLAPIENTRY *pfn_glProgramBinary_t)(
	GLuint program, GLenum binaryFormat, const void *binary, GLsizei length);

#define SC_MAGIC_0 'A'
#define SC_MAGIC_1 'H'
#define SC_MAGIC_2 'S'
#define SC_MAGIC_3 'C'
#define SC_FORMAT_VERSION 1u
#define SC_HEADER_SIZE 28u
#define SC_KEY_HEX_LEN 32u

#define SC_MAX_BINARY_SIZE (16u * 1024u * 1024u)
#define SC_DEFAULT_MAX_FILES 256u
#define SC_DEFAULT_MAX_BYTES (32u * 1024u * 1024u)
#define SC_MAX_SUPPORTED_FORMATS 4096

static struct {
	bool initialized;
	bool enabled;
	char *cache_dir;
	GLint *formats;
	GLint num_formats;
	uint64_t driver_fingerprint;
	uint32_t max_files;
	size_t max_bytes;
	bool budget_tracked;
	size_t tracked_files;
	size_t tracked_bytes;
	uint32_t hits;
	uint32_t misses;
	uint32_t stores;
	uint32_t load_failures;
	uint32_t store_failures;
	uint32_t purged_files;
	pfn_glProgramParameteri_t fn_program_parameteri;
	pfn_glGetProgramBinary_t fn_get_program_binary;
	pfn_glProgramBinary_t fn_program_binary;
} sc;

/* --------------------------------------------------------------------------
 * Minimal self-contained FIPS 180-4 SHA-256 (zero external dependencies)
 * -------------------------------------------------------------------------- */

struct sha256_ctx {
	uint32_t state[8];
	uint64_t bitcount;
	uint8_t buffer[64];
	size_t buf_len;
};

static const uint32_t sha256_k[64] = {
	0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u,
	0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
	0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
	0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
	0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
	0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
	0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
	0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
	0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
	0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
	0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u,
	0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
	0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
	0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
	0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
	0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
};

static inline uint32_t sc_rotr32(uint32_t x, unsigned n)
{
	return (x >> n) | (x << (32u - n));
}

static void sha256_transform(struct sha256_ctx *ctx, const uint8_t block[64])
{
	uint32_t w[64];
	for (int i = 0; i < 16; i++) {
		w[i] = ((uint32_t)block[i * 4 + 0] << 24)
		     | ((uint32_t)block[i * 4 + 1] << 16)
		     | ((uint32_t)block[i * 4 + 2] << 8)
		     | ((uint32_t)block[i * 4 + 3]);
	}
	for (int i = 16; i < 64; i++) {
		uint32_t s0 = sc_rotr32(w[i - 15], 7) ^ sc_rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
		uint32_t s1 = sc_rotr32(w[i - 2], 17) ^ sc_rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
		w[i] = w[i - 16] + s0 + w[i - 7] + s1;
	}

	uint32_t a = ctx->state[0];
	uint32_t b = ctx->state[1];
	uint32_t c = ctx->state[2];
	uint32_t d = ctx->state[3];
	uint32_t e = ctx->state[4];
	uint32_t f = ctx->state[5];
	uint32_t g = ctx->state[6];
	uint32_t h = ctx->state[7];

	for (int i = 0; i < 64; i++) {
		uint32_t S1 = sc_rotr32(e, 6) ^ sc_rotr32(e, 11) ^ sc_rotr32(e, 25);
		uint32_t ch = (e & f) ^ ((~e) & g);
		uint32_t temp1 = h + S1 + ch + sha256_k[i] + w[i];
		uint32_t S0 = sc_rotr32(a, 2) ^ sc_rotr32(a, 13) ^ sc_rotr32(a, 22);
		uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
		uint32_t temp2 = S0 + maj;

		h = g;
		g = f;
		f = e;
		e = d + temp1;
		d = c;
		c = b;
		b = a;
		a = temp1 + temp2;
	}

	ctx->state[0] += a;
	ctx->state[1] += b;
	ctx->state[2] += c;
	ctx->state[3] += d;
	ctx->state[4] += e;
	ctx->state[5] += f;
	ctx->state[6] += g;
	ctx->state[7] += h;
}

static void sha256_init(struct sha256_ctx *ctx)
{
	ctx->state[0] = 0x6a09e667u;
	ctx->state[1] = 0xbb67ae85u;
	ctx->state[2] = 0x3c6ef372u;
	ctx->state[3] = 0xa54ff53au;
	ctx->state[4] = 0x510e527fu;
	ctx->state[5] = 0x9b05688cu;
	ctx->state[6] = 0x1f83d9abu;
	ctx->state[7] = 0x5be0cd19u;
	ctx->bitcount = 0;
	ctx->buf_len = 0;
}

static void sha256_update(struct sha256_ctx *ctx, const void *data, size_t len)
{
	const uint8_t *p = (const uint8_t *)data;
	ctx->bitcount += (uint64_t)len * 8u;

	if (ctx->buf_len > 0) {
		size_t fill = 64u - ctx->buf_len;
		if (len < fill) {
			memcpy(ctx->buffer + ctx->buf_len, p, len);
			ctx->buf_len += len;
			return;
		}
		memcpy(ctx->buffer + ctx->buf_len, p, fill);
		sha256_transform(ctx, ctx->buffer);
		p += fill;
		len -= fill;
		ctx->buf_len = 0;
	}

	while (len >= 64u) {
		sha256_transform(ctx, p);
		p += 64u;
		len -= 64u;
	}

	if (len > 0) {
		memcpy(ctx->buffer, p, len);
		ctx->buf_len = len;
	}
}

static void sha256_final(struct sha256_ctx *ctx, uint8_t out[32])
{
	ctx->buffer[ctx->buf_len++] = 0x80u;
	if (ctx->buf_len > 56u) {
		memset(ctx->buffer + ctx->buf_len, 0, 64u - ctx->buf_len);
		sha256_transform(ctx, ctx->buffer);
		ctx->buf_len = 0;
	}
	memset(ctx->buffer + ctx->buf_len, 0, 56u - ctx->buf_len);
	for (int i = 0; i < 8; i++) {
		ctx->buffer[56 + i] = (uint8_t)(ctx->bitcount >> (56 - i * 8));
	}
	sha256_transform(ctx, ctx->buffer);

	for (int i = 0; i < 8; i++) {
		out[i * 4 + 0] = (uint8_t)(ctx->state[i] >> 24);
		out[i * 4 + 1] = (uint8_t)(ctx->state[i] >> 16);
		out[i * 4 + 2] = (uint8_t)(ctx->state[i] >> 8);
		out[i * 4 + 3] = (uint8_t)(ctx->state[i]);
	}
}

static void sha256_update_u32_le(struct sha256_ctx *ctx, uint32_t v)
{
	uint8_t b[4] = {
		(uint8_t)(v & 0xffu),
		(uint8_t)((v >> 8) & 0xffu),
		(uint8_t)((v >> 16) & 0xffu),
		(uint8_t)((v >> 24) & 0xffu),
	};
	sha256_update(ctx, b, sizeof(b));
}

static void sha256_update_u64_le(struct sha256_ctx *ctx, uint64_t v)
{
	sha256_update_u32_le(ctx, (uint32_t)(v & 0xffffffffu));
	sha256_update_u32_le(ctx, (uint32_t)(v >> 32));
}

static void sha256_update_lstr(struct sha256_ctx *ctx, const char *s)
{
	if (!s) {
		sha256_update_u64_le(ctx, 0u);
		return;
	}
	size_t len = strlen(s);
	sha256_update_u64_le(ctx, (uint64_t)len);
	if (len > 0)
		sha256_update(ctx, s, len);
}

/* --------------------------------------------------------------------------
 * IEEE 802.3 CRC32 (slicing-by-4 table, matches zlib crc32() bit-for-bit
 * with zero external link dependencies for standalone test harnesses)
 * -------------------------------------------------------------------------- */

static uint32_t sc_crc32_tables[4][256];
static bool sc_crc32_tables_ready = false;

static void sc_crc32_init_tables(void)
{
	if (sc_crc32_tables_ready)
		return;
	for (uint32_t i = 0; i < 256u; i++) {
		uint32_t c = i;
		for (int bit = 0; bit < 8; bit++) {
			uint32_t mask = 0u - (c & 1u);
			c = (c >> 1) ^ (0xedb88320u & mask);
		}
		sc_crc32_tables[0][i] = c;
	}
	for (uint32_t i = 0; i < 256u; i++) {
		uint32_t c = sc_crc32_tables[0][i];
		for (int t = 1; t < 4; t++) {
			c = sc_crc32_tables[0][c & 0xffu] ^ (c >> 8);
			sc_crc32_tables[t][i] = c;
		}
	}
	sc_crc32_tables_ready = true;
}

static uint32_t sc_crc32(const uint8_t *data, size_t len)
{
	if (!sc_crc32_tables_ready)
		sc_crc32_init_tables();
	uint32_t crc = 0xffffffffu;
	size_t i = 0;
	while (i + 4u <= len) {
		uint32_t w = ((uint32_t)data[i])
		           | ((uint32_t)data[i + 1u] << 8)
		           | ((uint32_t)data[i + 2u] << 16)
		           | ((uint32_t)data[i + 3u] << 24);
		crc ^= w;
		crc = sc_crc32_tables[3][crc & 0xffu]
		    ^ sc_crc32_tables[2][(crc >> 8) & 0xffu]
		    ^ sc_crc32_tables[1][(crc >> 16) & 0xffu]
		    ^ sc_crc32_tables[0][(crc >> 24) & 0xffu];
		i += 4u;
	}
	while (i < len) {
		crc = sc_crc32_tables[0][(crc ^ data[i]) & 0xffu] ^ (crc >> 8);
		i++;
	}
	return ~crc;
}

/* --------------------------------------------------------------------------
 * Little-endian serialization helpers
 * -------------------------------------------------------------------------- */

static inline void put_u32_le(uint8_t *dst, uint32_t v)
{
	dst[0] = (uint8_t)(v & 0xffu);
	dst[1] = (uint8_t)((v >> 8) & 0xffu);
	dst[2] = (uint8_t)((v >> 16) & 0xffu);
	dst[3] = (uint8_t)((v >> 24) & 0xffu);
}

static inline void put_u64_le(uint8_t *dst, uint64_t v)
{
	put_u32_le(dst, (uint32_t)(v & 0xffffffffu));
	put_u32_le(dst + 4, (uint32_t)(v >> 32));
}

static inline uint32_t get_u32_le(const uint8_t *src)
{
	return ((uint32_t)src[0])
	     | ((uint32_t)src[1] << 8)
	     | ((uint32_t)src[2] << 16)
	     | ((uint32_t)src[3] << 24);
}

static inline uint64_t get_u64_le(const uint8_t *src)
{
	return (uint64_t)get_u32_le(src) | ((uint64_t)get_u32_le(src + 4) << 32);
}

/* --------------------------------------------------------------------------
 * Filesystem helpers (POSIX + Win32 UTF-8)
 * -------------------------------------------------------------------------- */

#ifdef _WIN32
static wchar_t *sc_utf8_to_wide(const char *utf8)
{
	if (!utf8)
		return NULL;
	int need = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, NULL, 0);
	if (need <= 0)
		return NULL;
	wchar_t *w = malloc((size_t)need * sizeof(wchar_t));
	if (!w)
		return NULL;
	if (MultiByteToWideChar(CP_UTF8, 0, utf8, -1, w, need) <= 0) {
		free(w);
		return NULL;
	}
	return w;
}

static bool sc_wide_to_utf8(const wchar_t *wide, char *out, size_t out_cap)
{
	if (!wide || !out || out_cap == 0)
		return false;
	int n = WideCharToMultiByte(CP_UTF8, 0, wide, -1, out, (int)out_cap, NULL, NULL);
	if (n <= 0 || (size_t)n > out_cap)
		return false;
	return true;
}
#endif

static FILE *sc_open_utf8(const char *path, const char *mode)
{
#ifdef _WIN32
	return file_open_utf8(path, mode);
#else
	return fopen(path, mode);
#endif
}

static int sc_remove_utf8(const char *path)
{
#ifdef _WIN32
	return remove_utf8(path);
#else
	return remove(path);
#endif
}

static bool sc_is_dir(const char *path)
{
#ifdef _WIN32
	wchar_t *wpath = sc_utf8_to_wide(path);
	if (!wpath)
		return false;
	DWORD attrs = GetFileAttributesW(wpath);
	free(wpath);
	return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
#else
	struct stat st;
	if (stat(path, &st) != 0)
		return false;
	return S_ISDIR(st.st_mode);
#endif
}

static bool sc_mkdir_single(const char *path)
{
	if (sc_is_dir(path))
		return true;
#ifdef _WIN32
	wchar_t *wpath = sc_utf8_to_wide(path);
	if (!wpath)
		return false;
	int rc = _wmkdir(wpath);
	int err = errno;
	free(wpath);
	if (rc == 0)
		return true;
	return err == EEXIST && sc_is_dir(path);
#else
	if (mkdir(path, 0700) == 0)
		return true;
	return errno == EEXIST && sc_is_dir(path);
#endif
}

static bool sc_mkdir_p(const char *dir)
{
	if (!dir || !*dir)
		return false;
	if (sc_is_dir(dir))
		return true;

	size_t len = strlen(dir);
	if (len >= PATH_MAX)
		return false;

	char buf[PATH_MAX];
	memcpy(buf, dir, len + 1);

	while (len > 1 && (buf[len - 1] == '/' || buf[len - 1] == '\\'))
		buf[--len] = '\0';

	for (size_t i = 1; i < len; i++) {
		if (buf[i] != '/' && buf[i] != '\\')
			continue;
		// Skip drive-letter root on Windows (e.g. "C:\") or "sdmc:/" on Switch.
		if (i > 0 && buf[i - 1] == ':')
			continue;
		char saved = buf[i];
		buf[i] = '\0';
		if (!sc_mkdir_single(buf))
			return false;
		buf[i] = saved;
	}
	return sc_mkdir_single(buf);
}

static bool sc_rename_replace(const char *tmp_path, const char *dst_path)
{
#ifdef _WIN32
	wchar_t *wtmp = sc_utf8_to_wide(tmp_path);
	wchar_t *wdst = sc_utf8_to_wide(dst_path);
	bool ok = false;
	if (wtmp && wdst)
		ok = MoveFileExW(wtmp, wdst, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
	free(wtmp);
	free(wdst);
	return ok;
#else
	return rename(tmp_path, dst_path) == 0;
#endif
}

static unsigned long sc_current_pid(void)
{
#ifdef _WIN32
	return (unsigned long)_getpid();
#else
	return (unsigned long)getpid();
#endif
}

static bool sc_ends_with(const char *str, const char *suffix)
{
	size_t slen = strlen(str);
	size_t flen = strlen(suffix);
	if (slen < flen)
		return false;
	return memcmp(str + slen - flen, suffix, flen) == 0;
}

static bool sc_is_valid_key_hex(const char *key)
{
	if (!key)
		return false;
	for (size_t i = 0; i < SC_KEY_HEX_LEN; i++) {
		unsigned char c = (unsigned char)key[i];
		if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
			return false;
	}
	return key[SC_KEY_HEX_LEN] == '\0';
}

static bool sc_parse_env_disabled(const char *val)
{
	if (!val || !*val)
		return false;
	char low[16];
	size_t n = 0;
	while (val[n] && n + 1 < sizeof(low)) {
		low[n] = (char)tolower((unsigned char)val[n]);
		n++;
	}
	low[n] = '\0';
	return !strcmp(low, "0") || !strcmp(low, "false") || !strcmp(low, "off") || !strcmp(low, "no");
}

static bool sc_parse_env_enabled(const char *val)
{
	if (!val || !*val)
		return false;
	char low[16];
	size_t n = 0;
	while (val[n] && n + 1 < sizeof(low)) {
		low[n] = (char)tolower((unsigned char)val[n]);
		n++;
	}
	low[n] = '\0';
	return !strcmp(low, "1") || !strcmp(low, "true") || !strcmp(low, "on") || !strcmp(low, "yes");
}

static size_t sc_parse_env_limit(const char *name, size_t fallback, size_t min_v, size_t max_v)
{
	const char *raw = SDL_getenv(name);
	if (!raw || !*raw)
		return fallback;
	char *end = NULL;
	unsigned long long v = strtoull(raw, &end, 10);
	if (!end || *end != '\0')
		return fallback;
	if (v < min_v)
		return min_v;
	if (v > max_v)
		return max_v;
	return (size_t)v;
}

static bool sc_write_file_atomic(const char *dst_path, const void *data, size_t size)
{
	char tmp_path[PATH_MAX];
	int n = snprintf(tmp_path, sizeof(tmp_path), "%s.tmp.%lu", dst_path, sc_current_pid());
	if (n <= 0 || (size_t)n >= sizeof(tmp_path))
		return false;

	FILE *f = sc_open_utf8(tmp_path, "wb");
	if (!f)
		return false;
	bool ok = true;
	if (size > 0 && fwrite(data, 1, size, f) != size)
		ok = false;
	if (fflush(f) != 0)
		ok = false;
	if (fclose(f) != 0)
		ok = false;

	if (!ok) {
		sc_remove_utf8(tmp_path);
		return false;
	}
	if (!sc_rename_replace(tmp_path, dst_path)) {
		sc_remove_utf8(tmp_path);
		return false;
	}
	return true;
}

static uint32_t sc_purge_cache_files(const char *dir)
{
	uint32_t removed = 0;
#ifdef _WIN32
	char pattern[PATH_MAX];
	int n = snprintf(pattern, sizeof(pattern), "%s\\*", dir);
	if (n <= 0 || (size_t)n >= sizeof(pattern))
		return 0;
	wchar_t *wpattern = sc_utf8_to_wide(pattern);
	if (!wpattern)
		return 0;
	WIN32_FIND_DATAW fd;
	HANDLE h = FindFirstFileW(wpattern, &fd);
	free(wpattern);
	if (h == INVALID_HANDLE_VALUE)
		return 0;
	do {
		if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
			continue;
		char fname[PATH_MAX];
		if (!sc_wide_to_utf8(fd.cFileName, fname, sizeof(fname)))
			continue;
		if (!sc_ends_with(fname, ".bin") && !strstr(fname, ".tmp."))
			continue;
		char full[PATH_MAX];
		int pn = snprintf(full, sizeof(full), "%s\\%s", dir, fname);
		if (pn > 0 && (size_t)pn < sizeof(full) && sc_remove_utf8(full) == 0)
			removed++;
	} while (FindNextFileW(h, &fd));
	FindClose(h);
#else
	DIR *d = opendir(dir);
	if (!d)
		return 0;
	// Collect entry names before mutating so Nintendo Switch fsdev never sees
	// remove() while a DIR * handle is open.
	char **names = NULL;
	size_t count = 0;
	size_t cap = 0;
	struct dirent *ent;
	while ((ent = readdir(d)) != NULL) {
		if (!strcmp(ent->d_name, ".") || !strcmp(ent->d_name, ".."))
			continue;
		if (!sc_ends_with(ent->d_name, ".bin") && !strstr(ent->d_name, ".tmp."))
			continue;
		if (count == cap) {
			size_t ncap = cap ? cap * 2 : 32;
			char **nptr = realloc(names, ncap * sizeof(*names));
			if (!nptr)
				break;
			names = nptr;
			cap = ncap;
		}
		size_t nlen = strlen(ent->d_name);
		char *copy = malloc(nlen + 1);
		if (!copy)
			break;
		memcpy(copy, ent->d_name, nlen + 1);
		names[count++] = copy;
	}
	closedir(d);

	for (size_t i = 0; i < count; i++) {
		char full[PATH_MAX];
		int pn = snprintf(full, sizeof(full), "%s/%s", dir, names[i]);
		if (pn > 0 && (size_t)pn < sizeof(full) && sc_remove_utf8(full) == 0)
			removed++;
		free(names[i]);
	}
	free(names);
#endif
	return removed;
}

struct sc_cache_entry {
	char name[64];
	size_t size;
	int64_t mtime;
};

static int sc_entry_cmp_oldest(const void *a, const void *b)
{
	const struct sc_cache_entry *ea = (const struct sc_cache_entry *)a;
	const struct sc_cache_entry *eb = (const struct sc_cache_entry *)b;
	if (ea->mtime < eb->mtime)
		return -1;
	if (ea->mtime > eb->mtime)
		return 1;
	return strcmp(ea->name, eb->name);
}

static void sc_prune_cache_budget(const char *keep_filename)
{
	if (!sc.cache_dir)
		return;

	struct sc_cache_entry *entries = NULL;
	size_t n_entries = 0;
	size_t cap = 0;
	size_t total_bytes = 0;
	bool scan_complete = true;

#ifdef _WIN32
	char pattern[PATH_MAX];
	int pn = snprintf(pattern, sizeof(pattern), "%s\\*.bin", sc.cache_dir);
	if (pn <= 0 || (size_t)pn >= sizeof(pattern))
		return;
	wchar_t *wpattern = sc_utf8_to_wide(pattern);
	if (!wpattern)
		return;
	WIN32_FIND_DATAW fd;
	HANDLE h = FindFirstFileW(wpattern, &fd);
	free(wpattern);
	if (h == INVALID_HANDLE_VALUE)
		return;
	do {
		if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
			continue;
		char fname[sizeof(entries[0].name)];
		if (!sc_wide_to_utf8(fd.cFileName, fname, sizeof(fname)))
			continue;
		size_t name_len = strlen(fname);
		uint64_t fsz = ((uint64_t)fd.nFileSizeHigh << 32) | (uint64_t)fd.nFileSizeLow;
		ULARGE_INTEGER ft;
		ft.LowPart = fd.ftLastWriteTime.dwLowDateTime;
		ft.HighPart = fd.ftLastWriteTime.dwHighDateTime;
		if (n_entries == cap) {
			size_t ncap = cap ? cap * 2 : 64;
			struct sc_cache_entry *nptr = realloc(entries, ncap * sizeof(*entries));
			if (!nptr) {
				scan_complete = false;
				break;
			}
			entries = nptr;
			cap = ncap;
		}
		memcpy(entries[n_entries].name, fname, name_len + 1);
		entries[n_entries].size = (size_t)fsz;
		entries[n_entries].mtime = (int64_t)ft.QuadPart;
		total_bytes += entries[n_entries].size;
		n_entries++;
	} while (FindNextFileW(h, &fd));
	FindClose(h);
#else
	DIR *d = opendir(sc.cache_dir);
	if (!d)
		return;
	struct dirent *ent;
	while ((ent = readdir(d)) != NULL) {
		if (!sc_ends_with(ent->d_name, ".bin"))
			continue;
		size_t name_len = strlen(ent->d_name);
		if (name_len >= sizeof(entries[0].name))
			continue;
		char full[PATH_MAX];
		int fn = snprintf(full, sizeof(full), "%s/%s", sc.cache_dir, ent->d_name);
		if (fn <= 0 || (size_t)fn >= sizeof(full))
			continue;
		struct stat st;
		if (stat(full, &st) != 0 || !S_ISREG(st.st_mode))
			continue;
		if (n_entries == cap) {
			size_t ncap = cap ? cap * 2 : 64;
			struct sc_cache_entry *nptr = realloc(entries, ncap * sizeof(*entries));
			if (!nptr) {
				scan_complete = false;
				break;
			}
			entries = nptr;
			cap = ncap;
		}
		memcpy(entries[n_entries].name, ent->d_name, name_len + 1);
		entries[n_entries].size = st.st_size > 0 ? (size_t)st.st_size : 0;
#if defined(__linux__) || defined(__ANDROID__)
		entries[n_entries].mtime = (int64_t)st.st_mtim.tv_sec * 1000000000LL + (int64_t)st.st_mtim.tv_nsec;
#elif defined(__APPLE__)
		entries[n_entries].mtime = (int64_t)st.st_mtimespec.tv_sec * 1000000000LL + (int64_t)st.st_mtimespec.tv_nsec;
#else
		entries[n_entries].mtime = (int64_t)st.st_mtime;
#endif
		total_bytes += entries[n_entries].size;
		n_entries++;
	}
	closedir(d);
#endif

	size_t live_files = n_entries;
	if (live_files <= sc.max_files && total_bytes <= sc.max_bytes) {
		if (scan_complete) {
			sc.budget_tracked = true;
			sc.tracked_files = live_files;
			sc.tracked_bytes = total_bytes;
		}
		free(entries);
		return;
	}

	qsort(entries, n_entries, sizeof(*entries), sc_entry_cmp_oldest);

	for (size_t i = 0; i < n_entries && (live_files > sc.max_files || total_bytes > sc.max_bytes); i++) {
		if (keep_filename && !strcmp(entries[i].name, keep_filename))
			continue;
		char full[PATH_MAX];
		int fn = snprintf(full, sizeof(full), "%s/%s", sc.cache_dir, entries[i].name);
		if (fn > 0 && (size_t)fn < sizeof(full) && sc_remove_utf8(full) == 0) {
			if (total_bytes >= entries[i].size)
				total_bytes -= entries[i].size;
			else
				total_bytes = 0;
			live_files--;
			sc.purged_files++;
		}
	}
	if (scan_complete) {
		sc.budget_tracked = true;
		sc.tracked_files = live_files;
		sc.tracked_bytes = total_bytes;
	}
	free(entries);
}

/* --------------------------------------------------------------------------
 * Driver fingerprint & format helpers
 * -------------------------------------------------------------------------- */

static int sc_cmp_glint(const void *a, const void *b)
{
	GLint va = *(const GLint *)a;
	GLint vb = *(const GLint *)b;
	return (va > vb) - (va < vb);
}

static bool sc_is_supported_format(GLenum fmt)
{
	for (GLint i = 0; i < sc.num_formats; i++) {
		if ((GLenum)sc.formats[i] == fmt)
			return true;
	}
	return false;
}

static uint64_t sc_compute_driver_fingerprint(const GLint *formats, GLint num_formats)
{
	const char *vendor = (const char *)glGetString(GL_VENDOR);
	const char *renderer = (const char *)glGetString(GL_RENDERER);
	const char *version = (const char *)glGetString(GL_VERSION);
	const char *glsl_ver = (const char *)glGetString(GL_SHADING_LANGUAGE_VERSION);

	GLint *sorted = NULL;
	if (num_formats > 0) {
		sorted = malloc((size_t)num_formats * sizeof(GLint));
		if (sorted) {
			memcpy(sorted, formats, (size_t)num_formats * sizeof(GLint));
			qsort(sorted, (size_t)num_formats, sizeof(GLint), sc_cmp_glint);
		}
	}

	struct sha256_ctx ctx;
	sha256_init(&ctx);
	sha256_update(&ctx, "AHSC-DRV-v1", 11);
	sha256_update_u32_le(&ctx, SC_FORMAT_VERSION);
	sha256_update_u32_le(&ctx, (uint32_t)sizeof(void *));
	sha256_update_u32_le(&ctx, 0x01020304u);
	sha256_update_lstr(&ctx, vendor);
	sha256_update_lstr(&ctx, renderer);
	sha256_update_lstr(&ctx, version);
	sha256_update_lstr(&ctx, glsl_ver);
	sha256_update_u32_le(&ctx, (uint32_t)num_formats);
	const GLint *fmt_src = sorted ? sorted : formats;
	for (GLint i = 0; i < num_formats; i++)
		sha256_update_u32_le(&ctx, (uint32_t)fmt_src[i]);

	free(sorted);

	uint8_t digest[32];
	sha256_final(&ctx, digest);
	return get_u64_le(digest);
}

static char *sc_resolve_cache_dir(void)
{
#ifdef _WIN32
	const wchar_t *wenv_dir = _wgetenv(L"ALICEHUB_SHADER_CACHE_DIR");
	if (wenv_dir && *wenv_dir) {
		char buf[PATH_MAX];
		if (sc_wide_to_utf8(wenv_dir, buf, sizeof(buf)) && buf[0]) {
			size_t len = strlen(buf);
			char *copy = malloc(len + 1);
			if (!copy)
				return NULL;
			memcpy(copy, buf, len + 1);
			while (len > 1 && (copy[len - 1] == '/' || copy[len - 1] == '\\'))
				copy[--len] = '\0';
			return copy;
		}
	}
#endif
	const char *env_dir = SDL_getenv("ALICEHUB_SHADER_CACHE_DIR");
	if (env_dir && *env_dir) {
		size_t len = strlen(env_dir);
		char *copy = malloc(len + 1);
		if (!copy)
			return NULL;
		memcpy(copy, env_dir, len + 1);
		while (len > 1 && (copy[len - 1] == '/' || copy[len - 1] == '\\'))
			copy[--len] = '\0';
		return copy;
	}
#ifdef __SWITCH__
	{
		const char *sw = "sdmc:/switch/alicehub/cache/shader_cache";
		char *copy = malloc(strlen(sw) + 1);
		if (copy)
			strcpy(copy, sw);
		return copy;
	}
#endif
	// Allow explicit opt-in via ALICEHUB_SHADER_CACHE=1 without manually setting a directory.
	if (sc_parse_env_enabled(SDL_getenv("ALICEHUB_SHADER_CACHE"))) {
		char *pref = SDL_GetPrefPath("AliceHub", "shader_cache");
		if (pref) {
			size_t len = strlen(pref);
			char *copy = malloc(len + 1);
			if (copy) {
				memcpy(copy, pref, len + 1);
				while (len > 1 && (copy[len - 1] == '/' || copy[len - 1] == '\\'))
					copy[--len] = '\0';
			}
			SDL_free(pref);
			return copy;
		}
	}
	return NULL;
}

static void sc_check_driver_signature(void)
{
	char sig_path[PATH_MAX];
	int n = snprintf(sig_path, sizeof(sig_path), "%s/driver.sig", sc.cache_dir);
	if (n <= 0 || (size_t)n >= sizeof(sig_path))
		return;

	char expected[32];
	snprintf(expected, sizeof(expected), "%016" PRIx64 "\n", sc.driver_fingerprint);

	bool matches = false;
	FILE *f = sc_open_utf8(sig_path, "rb");
	if (f) {
		char existing[64];
		size_t r = fread(existing, 1, sizeof(existing) - 1, f);
		fclose(f);
		existing[r] = '\0';
		if (!strcmp(existing, expected))
			matches = true;
	}

	if (!matches) {
		uint32_t purged = sc_purge_cache_files(sc.cache_dir);
		sc.purged_files += purged;
		sc.budget_tracked = true;
		sc.tracked_files = 0;
		sc.tracked_bytes = 0;
		if (purged > 0) {
			NOTICE("Shader binary cache: driver fingerprint changed (%016" PRIx64 "), purged %u stale entries",
				sc.driver_fingerprint, purged);
		}
		sc_write_file_atomic(sig_path, expected, strlen(expected));
	}
}

static void sc_drain_gl_errors(void)
{
	for (int i = 0; i < 16 && glGetError() != GL_NO_ERROR; i++) {}
}

static void sc_reset_runtime_handles(void)
{
	free(sc.cache_dir);
	sc.cache_dir = NULL;
	free(sc.formats);
	sc.formats = NULL;
	sc.num_formats = 0;
	sc.enabled = false;
	sc.driver_fingerprint = 0;
	sc.budget_tracked = false;
	sc.tracked_files = 0;
	sc.tracked_bytes = 0;
	sc.fn_program_parameteri = NULL;
	sc.fn_get_program_binary = NULL;
	sc.fn_program_binary = NULL;
}

/* --------------------------------------------------------------------------
 * Public API
 * -------------------------------------------------------------------------- */

void gfx_shader_cache_init(void)
{
	// Preserve cumulative stats across GL context recovery while refreshing
	// driver capabilities, entry points, and cache directory cleanly.
	sc_reset_runtime_handles();
	sc.initialized = true;
#if defined(__EMSCRIPTEN__) || defined(__vita__)
	// WebGL 2.0 does not expose GL program binary APIs; vitaGL manages its own .gxp cache.
	return;
#endif
	sc.max_files = (uint32_t)sc_parse_env_limit(
		"ALICEHUB_SHADER_CACHE_MAX_FILES", SC_DEFAULT_MAX_FILES, 1u, 4096u);
	sc.max_bytes = sc_parse_env_limit(
		"ALICEHUB_SHADER_CACHE_MAX_BYTES", SC_DEFAULT_MAX_BYTES, 1024u, 512u * 1024u * 1024u);

	if (sc_parse_env_disabled(SDL_getenv("ALICEHUB_SHADER_CACHE"))) {
		NOTICE("Shader binary cache: disabled via ALICEHUB_SHADER_CACHE");
		return;
	}

	char *dir = sc_resolve_cache_dir();
	if (!dir)
		return;

#if defined(USE_GLES) && !defined(ALICEHUB_SHADER_CACHE_USE_GETPROC) && !defined(__EMSCRIPTEN__) && !defined(__vita__)
	sc.fn_program_parameteri = glProgramParameteri;
	sc.fn_get_program_binary = glGetProgramBinary;
	sc.fn_program_binary = glProgramBinary;
#elif !defined(__EMSCRIPTEN__) && !defined(__vita__)
	sc.fn_program_parameteri = (pfn_glProgramParameteri_t)SDL_GL_GetProcAddress("glProgramParameteri");
	sc.fn_get_program_binary = (pfn_glGetProgramBinary_t)SDL_GL_GetProcAddress("glGetProgramBinary");
	sc.fn_program_binary = (pfn_glProgramBinary_t)SDL_GL_GetProcAddress("glProgramBinary");
#endif

	if (!sc.fn_program_parameteri || !sc.fn_get_program_binary || !sc.fn_program_binary) {
		NOTICE("Shader binary cache: GL program binary entry points unavailable");
		free(dir);
		return;
	}

	sc_drain_gl_errors();
	GLint num_formats = 0;
	glGetIntegerv(GL_NUM_PROGRAM_BINARY_FORMATS, &num_formats);
	if (glGetError() != GL_NO_ERROR || num_formats <= 0 || num_formats > SC_MAX_SUPPORTED_FORMATS) {
		NOTICE("Shader binary cache: unavailable (driver reports %d binary formats)", (int)num_formats);
		free(dir);
		return;
	}

	GLint *formats = calloc((size_t)num_formats, sizeof(GLint));
	if (!formats) {
		free(dir);
		return;
	}
	glGetIntegerv(GL_PROGRAM_BINARY_FORMATS, formats);
	if (glGetError() != GL_NO_ERROR) {
		WARNING("Shader binary cache: failed querying GL_PROGRAM_BINARY_FORMATS");
		free(formats);
		free(dir);
		return;
	}

	if (!sc_mkdir_p(dir)) {
		WARNING("Shader binary cache: failed creating cache directory '%s'", dir);
		free(formats);
		free(dir);
		return;
	}

	sc.cache_dir = dir;
	sc.formats = formats;
	sc.num_formats = num_formats;
	sc.driver_fingerprint = sc_compute_driver_fingerprint(formats, num_formats);
	sc.enabled = true;

	sc_check_driver_signature();

	NOTICE("Shader binary cache: enabled (%d format(s), driver=%016" PRIx64 ", dir=%s)",
		(int)sc.num_formats, sc.driver_fingerprint, sc.cache_dir);
}

void gfx_shader_cache_fini(void)
{
	if (sc.initialized && (sc.enabled || sc.hits || sc.misses || sc.stores || sc.load_failures)) {
		NOTICE("Shader binary cache summary: hits=%u misses=%u stores=%u load_fail=%u store_fail=%u purged=%u",
			sc.hits, sc.misses, sc.stores, sc.load_failures, sc.store_failures, sc.purged_files);
	}
	sc_reset_runtime_handles();
	memset(&sc, 0, sizeof(sc));
}

bool gfx_shader_cache_is_enabled(void)
{
	return sc.enabled;
}

void gfx_shader_cache_get_stats(struct gfx_shader_cache_stats *out)
{
	if (!out)
		return;
	out->enabled = sc.enabled;
	out->hits = sc.hits;
	out->misses = sc.misses;
	out->stores = sc.stores;
	out->load_failures = sc.load_failures;
	out->store_failures = sc.store_failures;
	out->purged_files = sc.purged_files;
	out->driver_fingerprint = sc.driver_fingerprint;
}

bool gfx_shader_cache_compute_key(
	const char *const *vs_parts, size_t nr_vs,
	const char *const *fs_parts, size_t nr_fs,
	const struct gfx_shader_attrib *attribs, size_t nr_attribs,
	char key_hex_out[33])
{
	if (!sc.enabled || !key_hex_out)
		return false;

	struct sha256_ctx ctx;
	sha256_init(&ctx);
	sha256_update(&ctx, "AHSC-PRG-v1", 11);
	sha256_update_u64_le(&ctx, sc.driver_fingerprint);

	sha256_update_u32_le(&ctx, (uint32_t)nr_vs);
	for (size_t i = 0; i < nr_vs; i++)
		sha256_update_lstr(&ctx, vs_parts ? vs_parts[i] : NULL);

	sha256_update_u32_le(&ctx, (uint32_t)nr_fs);
	for (size_t i = 0; i < nr_fs; i++)
		sha256_update_lstr(&ctx, fs_parts ? fs_parts[i] : NULL);

	sha256_update_u32_le(&ctx, (uint32_t)nr_attribs);
	for (size_t i = 0; i < nr_attribs; i++) {
		sha256_update_u32_le(&ctx, (uint32_t)attribs[i].index);
		sha256_update_lstr(&ctx, attribs[i].name);
	}

	uint8_t digest[32];
	sha256_final(&ctx, digest);

	static const char hex[] = "0123456789abcdef";
	for (size_t i = 0; i < 16; i++) {
		key_hex_out[i * 2 + 0] = hex[(digest[i] >> 4) & 0xf];
		key_hex_out[i * 2 + 1] = hex[digest[i] & 0xf];
	}
	key_hex_out[32] = '\0';
	return true;
}

GLuint gfx_shader_cache_load_program(const char *key_hex)
{
	if (!sc.enabled || !sc.fn_program_binary || !sc_is_valid_key_hex(key_hex))
		return 0;

	char path[PATH_MAX];
	int pn = snprintf(path, sizeof(path), "%s/%s.bin", sc.cache_dir, key_hex);
	if (pn <= 0 || (size_t)pn >= sizeof(path)) {
		sc.misses++;
		return 0;
	}

	FILE *f = sc_open_utf8(path, "rb");
	if (!f) {
		sc.misses++;
		return 0;
	}

	uint8_t hdr[SC_HEADER_SIZE];
	if (fread(hdr, 1, sizeof(hdr), f) != sizeof(hdr)) {
		fclose(f);
		sc_remove_utf8(path);
		sc.load_failures++;
		sc.misses++;
		return 0;
	}

	uint32_t version = get_u32_le(hdr + 4);
	uint64_t drv_fp = get_u64_le(hdr + 8);
	uint32_t bin_fmt = get_u32_le(hdr + 16);
	uint32_t bin_size = get_u32_le(hdr + 20);
	uint32_t expected_crc = get_u32_le(hdr + 24);

	if (hdr[0] != SC_MAGIC_0 || hdr[1] != SC_MAGIC_1 ||
	    hdr[2] != SC_MAGIC_2 || hdr[3] != SC_MAGIC_3 ||
	    version != SC_FORMAT_VERSION ||
	    drv_fp != sc.driver_fingerprint ||
	    bin_size == 0 || bin_size > SC_MAX_BINARY_SIZE ||
	    !sc_is_supported_format((GLenum)bin_fmt)) {
		fclose(f);
		sc_remove_utf8(path);
		sc.load_failures++;
		sc.misses++;
		return 0;
	}

	uint8_t *payload = malloc(bin_size);
	if (!payload) {
		fclose(f);
		sc.load_failures++;
		sc.misses++;
		return 0;
	}

	size_t nread = fread(payload, 1, bin_size, f);
	int trailing = fgetc(f);
	fclose(f);

	if (nread != bin_size || trailing != EOF ||
	    sc_crc32(payload, bin_size) != expected_crc) {
		free(payload);
		sc_remove_utf8(path);
		sc.load_failures++;
		sc.misses++;
		return 0;
	}

	sc_drain_gl_errors();
	GLuint program = glCreateProgram();
	if (!program) {
		free(payload);
		sc.load_failures++;
		sc.misses++;
		return 0;
	}

	sc.fn_program_binary(program, (GLenum)bin_fmt, payload, (GLsizei)bin_size);
	free(payload);

	GLenum gl_err = glGetError();
	GLint linked = GL_FALSE;
	glGetProgramiv(program, GL_LINK_STATUS, &linked);
	sc_drain_gl_errors();

	if (gl_err != GL_NO_ERROR || linked != GL_TRUE) {
		WARNING("Shader binary cache: driver rejected cached binary %s (err=0x%x linked=%d), recompiling",
			key_hex, (unsigned)gl_err, (int)linked);
		glDeleteProgram(program);
		sc_remove_utf8(path);
		sc.load_failures++;
		sc.misses++;
		return 0;
	}

	sc.hits++;
	return program;
}

void gfx_shader_cache_prepare_program(GLuint program)
{
	if (!sc.enabled || !sc.fn_program_parameteri || !program)
		return;
	sc.fn_program_parameteri(program, GL_PROGRAM_BINARY_RETRIEVABLE_HINT, GL_TRUE);
	sc_drain_gl_errors();
}

bool gfx_shader_cache_store_program(const char *key_hex, GLuint program)
{
	if (!sc.enabled || !sc.fn_get_program_binary || !program || !sc_is_valid_key_hex(key_hex))
		return false;

	sc_drain_gl_errors();
	GLint bin_len = 0;
	glGetProgramiv(program, GL_PROGRAM_BINARY_LENGTH, &bin_len);
	if (glGetError() != GL_NO_ERROR || bin_len <= 0 || (size_t)bin_len > SC_MAX_BINARY_SIZE) {
		sc.store_failures++;
		return false;
	}

	size_t total_size = SC_HEADER_SIZE + (size_t)bin_len;
	uint8_t *blob = malloc(total_size);
	if (!blob) {
		sc.store_failures++;
		return false;
	}

	GLsizei written = 0;
	GLenum bin_fmt = 0;
	sc.fn_get_program_binary(program, bin_len, &written, &bin_fmt, blob + SC_HEADER_SIZE);
	GLenum gl_err = glGetError();
	if (gl_err != GL_NO_ERROR || written <= 0 || written > bin_len ||
	    !sc_is_supported_format(bin_fmt)) {
		free(blob);
		sc.store_failures++;
		return false;
	}

	uint32_t crc = sc_crc32(blob + SC_HEADER_SIZE, (size_t)written);
	blob[0] = SC_MAGIC_0;
	blob[1] = SC_MAGIC_1;
	blob[2] = SC_MAGIC_2;
	blob[3] = SC_MAGIC_3;
	put_u32_le(blob + 4, SC_FORMAT_VERSION);
	put_u64_le(blob + 8, sc.driver_fingerprint);
	put_u32_le(blob + 16, (uint32_t)bin_fmt);
	put_u32_le(blob + 20, (uint32_t)written);
	put_u32_le(blob + 24, crc);

	char filename[64];
	snprintf(filename, sizeof(filename), "%s.bin", key_hex);
	char dst_path[PATH_MAX];
	int pn = snprintf(dst_path, sizeof(dst_path), "%s/%s", sc.cache_dir, filename);
	if (pn <= 0 || (size_t)pn >= sizeof(dst_path)) {
		free(blob);
		sc.store_failures++;
		return false;
	}

	size_t stored_bytes = SC_HEADER_SIZE + (size_t)written;
	bool ok = sc_write_file_atomic(dst_path, blob, stored_bytes);
	free(blob);
	if (!ok) {
		sc.store_failures++;
		return false;
	}

	sc.stores++;
	if (sc.budget_tracked) {
		sc.tracked_files++;
		if (stored_bytes <= SIZE_MAX - sc.tracked_bytes)
			sc.tracked_bytes += stored_bytes;
		else
			sc.tracked_bytes = SIZE_MAX;
		if (sc.tracked_files <= sc.max_files && sc.tracked_bytes <= sc.max_bytes)
			return true;
	}
	sc_prune_cache_budget(filename);
	return true;
}
