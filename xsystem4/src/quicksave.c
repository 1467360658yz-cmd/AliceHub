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

#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include <SDL.h>
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

#include "system4.h"
#include "system4/ain.h"
#include "system4/buffer.h"
#include "system4/cg.h"
#include "system4/file.h"
#include "system4/little_endian.h"
#include "system4/savefile.h"
#include "system4/string.h"
#include "system4/utfsjis.h"
#include "system4/zlib.h"

#include "audio.h"
#include "cJSON.h"
#include "gfx/gfx.h"
#include "hll/CharSpriteManager.h"
#include "input.h"
#include "parts.h"
#include "quicksave.h"
#include "sact.h"
#include "savedata.h"
#include "scene.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef NOGDI
#define NOGDI
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif
#include "vm.h"
#include "vm/heap.h"
#include "vm/page.h"
#include "xsystem4.h"

#define AHQS_MAGIC_0 'A'
#define AHQS_MAGIC_1 'H'
#define AHQS_MAGIC_2 'Q'
#define AHQS_MAGIC_3 'S'
#define AHQS_HEADER_SIZE 32
#define AHQS_CHUNK_HEADER_SIZE 12
#define AHQS_MAX_CHUNKS 32
#define AHQS_MAX_RAW_CHUNK_SIZE (256u * 1024u * 1024u)

#define AHQS_FLAG_PARTS     (1u << 0)
#define AHQS_FLAG_BACKSCENE (1u << 1)
#define AHQS_FLAG_SACT      (1u << 2)
#define AHQS_FLAG_CSM       (1u << 3)
#define AHQS_FLAG_MST       (1u << 4)
#define AHQS_FLAG_BGM       (1u << 5)
#define AHQS_FLAG_KIWI      (1u << 6)
#define AHQS_FLAG_WP        (1u << 7)
#define AHQS_FLAG_WAV       (1u << 8)

enum quicksave_op {
	QS_OP_NONE = 0,
	QS_OP_SAVE = 1,
	QS_OP_LOAD = 2,
};

static SDL_SpinLock qs_init_spin = 0;
static atomic_int qs_sync_state = 0;
static SDL_mutex *qs_mutex = NULL;
static SDL_cond *qs_cond = NULL;

#if defined(__ELF__) && (defined(__GNUC__) || defined(__clang__))
// Weak fallback so standalone tests compiling quicksave.c without vm.c still link;
// vm.c provides the strong definition in full builds.
__attribute__((weak)) atomic_uint vm_interrupt_flags = 0;
#endif

static atomic_int qs_pending_op = QS_OP_NONE;
static bool qs_busy = false;
static uint64_t qs_next_req_id = 0;
static uint64_t qs_active_req_id = 0;
static bool qs_req_abandoned = false;
static bool qs_req_async = false;
static bool qs_req_done = false;
static bool qs_req_ok = false;
static int qs_req_slot = 0;
static uint64_t qs_req_timestamp = 0;
static char qs_req_err[128] = {0};

static bool qs_last_async_ready = false;
static bool qs_last_async_ok = false;
static bool qs_last_async_is_load = false;
static int qs_last_async_slot = 0;
static char qs_last_async_err[128] = {0};

static void qs_ensure_sync(void)
{
	if (atomic_load_explicit(&qs_sync_state, memory_order_acquire) != 0)
		return;
	SDL_AtomicLock(&qs_init_spin);
	if (atomic_load_explicit(&qs_sync_state, memory_order_relaxed) == 0) {
		if (!qs_mutex)
			qs_mutex = SDL_CreateMutex();
		if (!qs_cond)
			qs_cond = SDL_CreateCond();
		if (qs_mutex && qs_cond)
			atomic_store_explicit(&qs_sync_state, 1, memory_order_release);
	}
	SDL_AtomicUnlock(&qs_init_spin);
}

static inline void qs_lock(void)
{
	if (qs_mutex)
		SDL_LockMutex(qs_mutex);
}

static inline void qs_unlock(void)
{
	if (qs_mutex)
		SDL_UnlockMutex(qs_mutex);
}

static inline void qs_broadcast(void)
{
	if (qs_cond)
		SDL_CondBroadcast(qs_cond);
}

static uint64_t qs_now_ms(void)
{
#ifdef _WIN32
	return (uint64_t)time(NULL) * 1000ULL;
#else
	struct timespec ts;
	if (clock_gettime(CLOCK_REALTIME, &ts) == 0)
		return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000L);
	return (uint64_t)time(NULL) * 1000ULL;
#endif
}

static void qs_set_err(char *err_buf, size_t err_size, const char *msg)
{
	if (err_buf && err_size > 0) {
		snprintf(err_buf, err_size, "%s", msg ? msg : "unknown_error");
	}
}

static uint64_t fnv1a_update(uint64_t h, const void *data, size_t len)
{
	const uint8_t *p = (const uint8_t *)data;
	for (size_t i = 0; i < len; i++) {
		h ^= (uint64_t)p[i];
		h *= 1099511628211ULL;
	}
	return h;
}

static uint64_t fnv1a_u32(uint64_t h, uint32_t v)
{
	uint8_t b[4] = {
		(uint8_t)(v & 0xffu),
		(uint8_t)((v >> 8) & 0xffu),
		(uint8_t)((v >> 16) & 0xffu),
		(uint8_t)((v >> 24) & 0xffu),
	};
	return fnv1a_update(h, b, 4);
}

uint64_t quicksave_compute_ain_signature(void)
{
	if (!ain)
		return 0;
	uint64_t h = 14695981039346656037ULL;
	h = fnv1a_u32(h, (uint32_t)ain->version);
	h = fnv1a_u32(h, (uint32_t)ain->minor_version);
	h = fnv1a_u32(h, (uint32_t)ain->nr_functions);
	h = fnv1a_u32(h, (uint32_t)ain->nr_globals);
	h = fnv1a_u32(h, (uint32_t)ain->code_size);
	h = fnv1a_u32(h, (uint32_t)ain->main);
	h = fnv1a_u32(h, (uint32_t)ain->nr_structures);
	h = fnv1a_u32(h, (uint32_t)ain->nr_delegates);
	if (ain->code && ain->code_size > 0) {
		size_t head_len = ain->code_size < 64 ? ain->code_size : 64;
		h = fnv1a_update(h, ain->code, head_len);
		if (ain->code_size > 64) {
			size_t tail_len = ain->code_size < 128 ? ain->code_size - 64 : 64;
			h = fnv1a_update(h, ain->code + (ain->code_size - tail_len), tail_len);
		}
	}
	return h;
}

static char *qs_dir_path(void)
{
	if (!config.save_dir || !config.save_dir[0])
		return NULL;
	size_t base_len = strlen(config.save_dir);
	while (base_len > 1 && (config.save_dir[base_len - 1] == '/' || config.save_dir[base_len - 1] == '\\'))
		base_len--;
	const char *sub = "/.alicehub_quicksave";
	size_t out_len = base_len + strlen(sub) + 1;
	char *out = xmalloc(out_len);
	memcpy(out, config.save_dir, base_len);
	memcpy(out + base_len, sub, strlen(sub) + 1);
	return out;
}

static char *qs_slot_path(int slot, const char *ext)
{
	char *dir = qs_dir_path();
	if (!dir)
		return NULL;
	size_t need = strlen(dir) + 32 + strlen(ext);
	char *out = xmalloc(need);
	snprintf(out, need, "%s/slot_%d%s", dir, slot, ext);
	free(dir);
	return out;
}

static uint8_t *qs_page_to_bytes_and_free(struct page *page, size_t *len_out)
{
	*len_out = 0;
	if (!page)
		return NULL;
	int nr = page->nr_vars;
	if (nr <= 0 || nr > (int)(AHQS_MAX_RAW_CHUNK_SIZE / 4)) {
		delete_page_vars(page);
		free_page(page);
		return NULL;
	}
	size_t bytes = (size_t)nr * 4;
	uint8_t *buf = malloc(bytes);
	if (!buf) {
		delete_page_vars(page);
		free_page(page);
		return NULL;
	}
	for (int i = 0; i < nr; i++) {
		LittleEndian_putDW(buf, (size_t)i * 4, (uint32_t)page->values[i].i);
	}
	delete_page_vars(page);
	free_page(page);
	*len_out = bytes;
	return buf;
}

static struct page *qs_bytes_to_page(const uint8_t *data, size_t len)
{
	if (!data || len == 0 || (len % 4) != 0)
		return NULL;
	int nr = (int)(len / 4);
	union vm_value dim = { .i = nr };
	struct page *page = alloc_array(1, &dim, AIN_ARRAY_INT, 0, false);
	for (int i = 0; i < nr; i++) {
		page->values[i].i = (int32_t)LittleEndian_getDW(data, (size_t)i * 4);
	}
	return page;
}

static void qs_free_temp_page(struct page *page)
{
	if (!page)
		return;
	delete_page_vars(page);
	free_page(page);
}

struct qs_chunk {
	char tag[4];
	uint8_t *raw;
	size_t raw_size;
	uint8_t *comp;
	size_t comp_size;
};

static bool qs_add_chunk(struct qs_chunk *chunks, int *nr_chunks, const char tag[4],
			 uint8_t *raw, size_t raw_size)
{
	if (!raw || raw_size == 0) {
		free(raw);
		return true;
	}
	if (*nr_chunks >= AHQS_MAX_CHUNKS || raw_size > AHQS_MAX_RAW_CHUNK_SIZE) {
		free(raw);
		return false;
	}
	size_t dest_bound = zlib_compress_bound(raw_size);
	uint8_t *comp = malloc(dest_bound);
	if (!comp) {
		free(raw);
		return false;
	}
	size_t comp_len = zlib_compress(comp, dest_bound, raw, raw_size, ZLIB_BEST_SPEED);
	free(raw);
	if (comp_len == 0) {
		free(comp);
		return false;
	}
	struct qs_chunk *c = &chunks[(*nr_chunks)++];
	memcpy(c->tag, tag, 4);
	c->raw = NULL;
	c->raw_size = raw_size;
	c->comp = comp;
	c->comp_size = comp_len;
	return true;
}

static void qs_put_u64(uint8_t *dst, size_t off, uint64_t v)
{
	LittleEndian_putDW(dst, off, (uint32_t)(v & 0xffffffffULL));
	LittleEndian_putDW(dst, off + 4, (uint32_t)((v >> 32) & 0xffffffffULL));
}

static uint64_t qs_get_u64(const uint8_t *src, size_t off)
{
	uint64_t lo = (uint64_t)(uint32_t)LittleEndian_getDW(src, off);
	uint64_t hi = (uint64_t)(uint32_t)LittleEndian_getDW(src, off + 4);
	return lo | (hi << 32);
}

static bool qs_rename_replace(const char *src, const char *dst)
{
#ifdef _WIN32
	wchar_t *wsrc = utf8_to_wchar(src);
	wchar_t *wdst = utf8_to_wchar(dst);
	bool ok = false;
	if (wsrc && wdst) {
		DWORD flags = MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH;
		for (int attempt = 0; attempt < 5; attempt++) {
			if (MoveFileExW(wsrc, wdst, flags)) {
				ok = true;
				break;
			}
			DWORD win_err = GetLastError();
			if (win_err != ERROR_ACCESS_DENIED && win_err != ERROR_SHARING_VIOLATION)
				break;
			Sleep((DWORD)(10u * (unsigned)(attempt + 1)));
		}
	}
	free(wsrc);
	free(wdst);
	if (ok)
		file_note_fs_mutation();
	return ok;
#elif defined(__SWITCH__) || defined(__vita__) || defined(ALICEHUB_VITA)
	struct stat st;
	bool dst_exists = (stat(dst, &st) == 0);
#if defined(__vita__) || defined(ALICEHUB_VITA)
	/* VitaSDK newlib _rename_r() unlinks dst before renaming src -> dst;
	 * move any existing file aside to .switch-old first so a failure never leaves no file. */
	if (!dst_exists) {
		if (rename(src, dst) == 0) {
			file_note_fs_mutation();
			return true;
		}
		return false;
	}
	if (!S_ISREG(st.st_mode))
		return false;
#else
	if (rename(src, dst) == 0) {
		file_note_fs_mutation();
		return true;
	}
	if (!dst_exists || !S_ISREG(st.st_mode))
		return false;
#endif
	size_t rcap = strlen(dst) + sizeof(".switch-old");
	char *recovery = malloc(rcap);
	if (!recovery)
		return false;
	snprintf(recovery, rcap, "%s.switch-old", dst);
	if ((unlink(recovery) != 0 && errno != ENOENT) || rename(dst, recovery) != 0) {
		free(recovery);
		return false;
	}
	if (rename(src, dst) == 0) {
		unlink(recovery);
		free(recovery);
		file_note_fs_mutation();
		return true;
	}
	rename(recovery, dst);
	free(recovery);
	return false;
#else
	if (rename(src, dst) == 0) {
		file_note_fs_mutation();
		return true;
	}
	return false;
#endif
}

static char *qs_game_name_to_utf8(const char *name)
{
	if (!name || !name[0])
		return NULL;
	size_t len = strlen(name);
	bool has_bom = (len >= 3 &&
			(uint8_t)name[0] == 0xef &&
			(uint8_t)name[1] == 0xbb &&
			(uint8_t)name[2] == 0xbf);
	if (!has_bom && sys4_bytes_look_utf8((const uint8_t *)name, len))
		return xstrdup(name);
	return sjis_filename2utf(name, len);
}

static bool qs_remove_if_exists(const char *path)
{
	if (!path || !file_exists(path))
		return true;
	if (remove_utf8(path) == 0)
		return true;
	return errno == ENOENT || !file_exists(path);
}

static bool qs_capture_thumbnail(int slot)
{
	Texture *ms = gfx_main_surface();
	if (!ms || !ms->handle || ms->w <= 0 || ms->h <= 0)
		return false;
	if (scene_is_dirty) {
		scene_render();
		scene_is_dirty = false;
	}
	int tw = 320;
	int th = (int)(((int64_t)tw * ms->h + ms->w / 2) / ms->w);
	if (th < 1) th = 1;
	if (th > 240) {
		th = 240;
		tw = (int)(((int64_t)th * ms->w + ms->h / 2) / ms->h);
		if (tw < 1) tw = 1;
	}

	char *dst_png = qs_slot_path(slot, ".png");
	char *tmp_png = qs_slot_path(slot, ".png.tmp");
	char *dir = qs_dir_path();
	if (!dst_png || !tmp_png || !dir) {
		free(dst_png);
		free(tmp_png);
		free(dir);
		return false;
	}
	mkdir_p(dir);
	free(dir);

	Texture thumb = {0};
	gfx_init_texture_rgb(&thumb, tw, th, (SDL_Color){ 0, 0, 0, 255 });
	gfx_copy_stretch(&thumb, 0, 0, tw, th, ms, 0, 0, ms->w, ms->h);
	int saved = gfx_save_texture(&thumb, tmp_png, ALCG_PNG_FAST);
	gfx_delete_texture(&thumb);

	bool ok = false;
	if (saved)
		ok = qs_rename_replace(tmp_png, dst_png);
	if (!ok)
		remove_utf8(tmp_png);
	free(dst_png);
	free(tmp_png);
	return ok;
}

static bool qs_write_meta_json(int slot, uint64_t ain_sig, uint64_t timestamp_ms, bool has_thumb)
{
	char *meta_path = qs_slot_path(slot, ".meta.json");
	if (!meta_path)
		return false;

	cJSON *root = cJSON_CreateObject();
	cJSON_AddNumberToObject(root, "slot", slot);
	cJSON_AddNumberToObject(root, "version", QUICKSAVE_FORMAT_VERSION);
	cJSON_AddNumberToObject(root, "timestampMs", (double)timestamp_ms);
	char sig_hex[32];
	snprintf(sig_hex, sizeof(sig_hex), "%016" PRIx64, ain_sig);
	cJSON_AddStringToObject(root, "ainSig", sig_hex);
	cJSON_AddBoolToObject(root, "hasThumbnail", has_thumb);
	char *game_name_utf8 = qs_game_name_to_utf8(config.game_name);
	if (game_name_utf8 && game_name_utf8[0])
		cJSON_AddStringToObject(root, "gameName", game_name_utf8);
	free(game_name_utf8);

	char *printed = cJSON_PrintUnformatted(root);
	cJSON_Delete(root);
	if (!printed) {
		free(meta_path);
		return false;
	}

	char *tmp_path = NULL;
	FILE *fp = atomic_save_open(meta_path, "wb", &tmp_path);
	bool ok = false;
	if (fp) {
		size_t plen = strlen(printed);
		if (fwrite(printed, 1, plen, fp) == plen) {
			ok = atomic_save_commit(fp, meta_path, tmp_path, false);
		} else {
			atomic_save_abort(fp, tmp_path);
		}
	}
	free(printed);
	free(meta_path);
	return ok;
}

bool quicksave_write_slot_now(int slot, uint64_t *timestamp_out, char *err_buf, size_t err_size)
{
	if (slot < 1 || slot > QUICKSAVE_MAX_SLOTS) {
		qs_set_err(err_buf, err_size, "invalid_slot");
		return false;
	}
	if (!ain) {
		qs_set_err(err_buf, err_size, "not_ready");
		return false;
	}
	if (!config.save_dir || !config.save_dir[0]) {
		qs_set_err(err_buf, err_size, "no_save_dir");
		return false;
	}
	if (input_is_movie_playing()) {
		qs_set_err(err_buf, err_size, "movie_playing");
		return false;
	}

	struct qs_chunk chunks[AHQS_MAX_CHUNKS];
	memset(chunks, 0, sizeof(chunks));
	int nr_chunks = 0;
	uint32_t flags = 0;

	// 1. VM state (required)
	size_t vm_len = 0;
	uint8_t *vm_buf = vm_quicksave_serialize(&vm_len);
	if (!vm_buf || vm_len == 0) {
		free(vm_buf);
		qs_set_err(err_buf, err_size, "vm_serialize_failed");
		return false;
	}
	if (!qs_add_chunk(chunks, &nr_chunks, "VM  ", vm_buf, vm_len)) {
		qs_set_err(err_buf, err_size, "vm_compress_failed");
		goto fail;
	}

	// 2. PartsEngine + optional BackScene
	if (parts_is_initialized()) {
		struct page *pe_page = NULL;
		if (PE_Save(&pe_page) && pe_page) {
			size_t pe_len = 0;
			uint8_t *pe_buf = qs_page_to_bytes_and_free(pe_page, &pe_len);
			if (pe_buf && pe_len > 0) {
				if (!qs_add_chunk(chunks, &nr_chunks, "PART", pe_buf, pe_len)) {
					qs_set_err(err_buf, err_size, "parts_compress_failed");
					goto fail;
				}
				flags |= AHQS_FLAG_PARTS;
			}
		} else if (pe_page) {
			qs_free_temp_page(pe_page);
		}
		if (parts_has_back_scene()) {
			struct page *back_page = NULL;
			if (PE_SaveBackScene(&back_page) && back_page) {
				size_t back_len = 0;
				uint8_t *back_buf = qs_page_to_bytes_and_free(back_page, &back_len);
				if (back_buf && back_len > 0) {
					if (!qs_add_chunk(chunks, &nr_chunks, "BACK", back_buf, back_len)) {
						qs_set_err(err_buf, err_size, "backscene_compress_failed");
						goto fail;
					}
					flags |= AHQS_FLAG_BACKSCENE;
				}
			} else if (back_page) {
				qs_free_temp_page(back_page);
			}
		}
	}

	// 3. CharSpriteManager
	if (CharSpriteManager_HasActive()) {
		struct page *csm_page = NULL;
		if (CharSpriteManager_Save(&csm_page) && csm_page) {
			size_t csm_len = 0;
			uint8_t *csm_buf = qs_page_to_bytes_and_free(csm_page, &csm_len);
			if (csm_buf && csm_len > 0) {
				if (!qs_add_chunk(chunks, &nr_chunks, "CSM ", csm_buf, csm_len)) {
					qs_set_err(err_buf, err_size, "csm_compress_failed");
					goto fail;
				}
				flags |= AHQS_FLAG_CSM;
			}
		} else if (csm_page) {
			qs_free_temp_page(csm_page);
		}
	}

	// 4. StoatSpriteEngine MultiSprites
	if (stoat_multisprite_has_active()) {
		struct page *mst_page = stoat_multisprite_quicksave_page();
		if (mst_page) {
			size_t mst_len = 0;
			uint8_t *mst_buf = qs_page_to_bytes_and_free(mst_page, &mst_len);
			if (mst_buf && mst_len > 0) {
				if (!qs_add_chunk(chunks, &nr_chunks, "MST ", mst_buf, mst_len)) {
					qs_set_err(err_buf, err_size, "mst_compress_failed");
					goto fail;
				}
				flags |= AHQS_FLAG_MST;
			}
		}
	}

	// 5. SACT2 / ChipmunkSpriteEngine sprites
	{
		size_t sact_len = 0;
		uint8_t *sact_buf = sact_quicksave_write(&sact_len);
		if (sact_buf && sact_len > 0) {
			if (!qs_add_chunk(chunks, &nr_chunks, "SACT", sact_buf, sact_len)) {
				qs_set_err(err_buf, err_size, "sact_compress_failed");
				goto fail;
			}
			flags |= AHQS_FLAG_SACT;
		} else {
			free(sact_buf);
		}
	}

	// 6. Scene wallpaper
	{
		size_t wp_len = 0;
		uint8_t *wp_buf = scene_quicksave_wp(&wp_len);
		if (wp_buf && wp_len > 0) {
			if (!qs_add_chunk(chunks, &nr_chunks, "WP  ", wp_buf, wp_len)) {
				qs_set_err(err_buf, err_size, "wp_compress_failed");
				goto fail;
			}
			flags |= AHQS_FLAG_WP;
		} else {
			free(wp_buf);
		}
	}

	// 7. BGM, WAV & KiwiSoundEngine v12 channels
	{
		size_t bgm_len = 0;
		uint8_t *bgm_buf = audio_quicksave_bgm(&bgm_len);
		if (bgm_buf && bgm_len > 0) {
			if (!qs_add_chunk(chunks, &nr_chunks, "BGM ", bgm_buf, bgm_len)) {
				qs_set_err(err_buf, err_size, "bgm_compress_failed");
				goto fail;
			}
			flags |= AHQS_FLAG_BGM;
		} else {
			free(bgm_buf);
		}
	}
	{
		size_t wav_len = 0;
		uint8_t *wav_buf = audio_quicksave_wav(&wav_len);
		if (wav_buf && wav_len > 0) {
			if (!qs_add_chunk(chunks, &nr_chunks, "WAV ", wav_buf, wav_len)) {
				qs_set_err(err_buf, err_size, "wav_compress_failed");
				goto fail;
			}
			flags |= AHQS_FLAG_WAV;
		} else {
			free(wav_buf);
		}
	}
	{
		size_t kiwi_len = 0;
		uint8_t *kiwi_buf = kiwi_v12_quicksave_sounds(&kiwi_len);
		if (kiwi_buf && kiwi_len > 0) {
			if (!qs_add_chunk(chunks, &nr_chunks, "KIWI", kiwi_buf, kiwi_len)) {
				qs_set_err(err_buf, err_size, "kiwi_compress_failed");
				goto fail;
			}
			flags |= AHQS_FLAG_KIWI;
		} else {
			free(kiwi_buf);
		}
	}

	uint64_t ain_sig = quicksave_compute_ain_signature();
	uint64_t timestamp_ms = qs_now_ms();
	uint8_t header[AHQS_HEADER_SIZE];
	header[0] = AHQS_MAGIC_0;
	header[1] = AHQS_MAGIC_1;
	header[2] = AHQS_MAGIC_2;
	header[3] = AHQS_MAGIC_3;
	LittleEndian_putDW(header, 4, QUICKSAVE_FORMAT_VERSION);
	qs_put_u64(header, 8, ain_sig);
	qs_put_u64(header, 16, timestamp_ms);
	LittleEndian_putDW(header, 24, flags);
	LittleEndian_putDW(header, 28, (uint32_t)nr_chunks);

	char *state_path = qs_slot_path(slot, ".ahqs");
	if (!state_path) {
		qs_set_err(err_buf, err_size, "no_save_dir");
		goto fail;
	}
	char *tmp_path = NULL;
	FILE *fp = atomic_save_open(state_path, "wb", &tmp_path);
	if (!fp) {
		WARNING("quicksave: failed to open %s: %s", state_path, strerror(errno));
		free(state_path);
		qs_set_err(err_buf, err_size, "io_open_failed");
		goto fail;
	}

	bool write_ok = (fwrite(header, 1, sizeof(header), fp) == sizeof(header));
	for (int i = 0; write_ok && i < nr_chunks; i++) {
		uint8_t chdr[AHQS_CHUNK_HEADER_SIZE];
		memcpy(chdr, chunks[i].tag, 4);
		LittleEndian_putDW(chdr, 4, (uint32_t)chunks[i].raw_size);
		LittleEndian_putDW(chdr, 8, (uint32_t)chunks[i].comp_size);
		if (fwrite(chdr, 1, sizeof(chdr), fp) != sizeof(chdr) ||
		    fwrite(chunks[i].comp, 1, chunks[i].comp_size, fp) != chunks[i].comp_size) {
			write_ok = false;
		}
	}

	if (!write_ok) {
		atomic_save_abort(fp, tmp_path);
		free(state_path);
		qs_set_err(err_buf, err_size, "io_write_failed");
		goto fail;
	}
	if (!atomic_save_commit(fp, state_path, tmp_path, false)) {
		free(state_path);
		qs_set_err(err_buf, err_size, "io_commit_failed");
		goto fail;
	}
	free(state_path);

	bool has_thumb = qs_capture_thumbnail(slot);
	if (!has_thumb) {
		char *stale_thumb = qs_slot_path(slot, ".png");
		if (stale_thumb) {
			qs_remove_if_exists(stale_thumb);
			free(stale_thumb);
		}
	}
	qs_write_meta_json(slot, ain_sig, timestamp_ms, has_thumb);
#ifdef __EMSCRIPTEN__
	EM_ASM(if (globalThis.alicehubSyncFS) globalThis.alicehubSyncFS(););
#endif

	if (timestamp_out)
		*timestamp_out = timestamp_ms;
	for (int i = 0; i < nr_chunks; i++)
		free(chunks[i].comp);
	return true;

fail:
	for (int i = 0; i < nr_chunks; i++)
		free(chunks[i].comp);
	return false;
}

struct qs_parsed_state {
	uint8_t *vm;    size_t vm_len;
	uint8_t *parts; size_t parts_len;
	uint8_t *back;  size_t back_len;
	uint8_t *csm;   size_t csm_len;
	uint8_t *mst;   size_t mst_len;
	uint8_t *sact;  size_t sact_len;
	uint8_t *wp;    size_t wp_len;
	uint8_t *bgm;   size_t bgm_len;
	uint8_t *wav;   size_t wav_len;
	uint8_t *kiwi;  size_t kiwi_len;
};

/*
 * Legacy quicksaves written before AHQS_FLAG_WAV lack a "WAV " chunk, so
 * audio_quickload_bgm()'s audio_reset() unprepares every cached SACT2 SE
 * channel even though VM memory (CSactSoundData) still holds those channel
 * IDs as prepared. Reconstruct prepared WAV channels from live CSactSoundData
 * heap structs so legacy Rance 06 / Sengoku Rance quicksaves recover real SE
 * playback instead of tripping "!SACT.Sound_Play(%d)".
 */
static void qs_recover_legacy_sact_wav_channels(void)
{
	if (!ain)
		return;
	int struct_no = -1;
	for (int i = 0; i < ain->nr_structures; i++) {
		if (ain->structures[i].name && !strcmp(ain->structures[i].name, "CSactSoundData")) {
			struct_no = i;
			break;
		}
	}
	if (struct_no < 0)
		return;

	struct ain_struct *s = &ain->structures[struct_no];
	int idx_channel = -1;
	int idx_link = -1;
	int idx_file = -1;
	int idx_reverse = -1;
	int idx_volume = -1;
	for (int m = 0; m < s->nr_members; m++) {
		const char *name = s->members[m].name;
		enum ain_data_type dt = s->members[m].type.data;
		if (!name)
			continue;
		if (!strcmp(name, "m_nChannel") && dt == AIN_INT)
			idx_channel = m;
		else if (!strcmp(name, "m_nLinkNum") && dt == AIN_INT)
			idx_link = m;
		else if (!strcmp(name, "m_sFileName") && dt == AIN_STRING)
			idx_file = m;
		else if (!strcmp(name, "m_bReverseLR") && (dt == AIN_BOOL || dt == AIN_INT))
			idx_reverse = m;
		else if (!strcmp(name, "m_nVolume") && dt == AIN_INT)
			idx_volume = m;
	}
	if (idx_channel < 0 || (idx_link < 0 && idx_file < 0))
		return;

	uint8_t seen[512];
	memset(seen, 0, sizeof(seen));
	const int max_ch = (int)(sizeof(seen) * 8);

	for (size_t i = 0; i < heap_size; i++) {
		if (!page_index_valid((int)i))
			continue;
		struct page *page = heap[i].page;
		if (!page || page->type != STRUCT_PAGE || page->index != struct_no)
			continue;
		if (idx_channel >= page->nr_vars)
			continue;
		int ch = page->values[idx_channel].i;
		if (ch < 0 || ch >= max_ch)
			continue;
		if (seen[ch >> 3] & (uint8_t)(1u << (ch & 7)))
			continue;

		bool prepared = false;
		if (idx_link >= 0 && idx_link < page->nr_vars) {
			int link_num = page->values[idx_link].i;
			if (link_num > 0 && wav_exists(link_num))
				prepared = wav_prepare(ch, link_num) != 0;
		}
		if (!prepared && idx_file >= 0 && idx_file < page->nr_vars) {
			int str_slot = page->values[idx_file].i;
			if (string_index_valid(str_slot) && heap[str_slot].s &&
					heap[str_slot].s->size > 0 && heap[str_slot].s->text[0]) {
				char *path = gamedir_path(heap[str_slot].s->text);
				if (path) {
					prepared = wav_prepare_from_file(ch, path) != 0;
					free(path);
				}
			}
		}
		if (!prepared)
			continue;

		seen[ch >> 3] |= (uint8_t)(1u << (ch & 7));
		if (idx_reverse >= 0 && idx_reverse < page->nr_vars && page->values[idx_reverse].i)
			wav_reverse_LR(ch);
		if (idx_volume >= 0 && idx_volume < page->nr_vars) {
			int vol = page->values[idx_volume].i;
			if (vol < 0) vol = 0;
			if (vol > 100) vol = 100;
			wav_fade(ch, 0, vol, false);
		}
	}
}

static void qs_parsed_free(struct qs_parsed_state *st)
{
	free(st->vm);
	free(st->parts);
	free(st->back);
	free(st->csm);
	free(st->mst);
	free(st->sact);
	free(st->wp);
	free(st->bgm);
	free(st->wav);
	free(st->kiwi);
	memset(st, 0, sizeof(*st));
}

static bool qs_assign_chunk(uint8_t **dst, size_t *dst_len, uint8_t *raw, size_t raw_size)
{
	if (*dst) {
		free(raw);
		return false; // duplicate chunk
	}
	*dst = raw;
	*dst_len = raw_size;
	return true;
}

bool quicksave_load_slot_now(int slot, char *err_buf, size_t err_size)
{
	if (slot < 1 || slot > QUICKSAVE_MAX_SLOTS) {
		qs_set_err(err_buf, err_size, "invalid_slot");
		return false;
	}
	if (!ain) {
		qs_set_err(err_buf, err_size, "not_ready");
		return false;
	}
	if (!config.save_dir || !config.save_dir[0]) {
		qs_set_err(err_buf, err_size, "no_save_dir");
		return false;
	}
	if (input_is_movie_playing()) {
		qs_set_err(err_buf, err_size, "movie_playing");
		return false;
	}

	char *state_path = qs_slot_path(slot, ".ahqs");
	if (!state_path) {
		qs_set_err(err_buf, err_size, "no_save_dir");
		return false;
	}
	size_t file_size = 0;
	uint8_t *file_buf = file_read(state_path, &file_size);
	free(state_path);
	if (!file_buf) {
		qs_set_err(err_buf, err_size, "slot_empty");
		return false;
	}

	struct qs_parsed_state parsed;
	memset(&parsed, 0, sizeof(parsed));
	struct rsave *rsave = NULL;

	// Stage 1: full container + chunk + VM validation BEFORE mutating any live state
	if (file_size < AHQS_HEADER_SIZE ||
	    file_buf[0] != AHQS_MAGIC_0 || file_buf[1] != AHQS_MAGIC_1 ||
	    file_buf[2] != AHQS_MAGIC_2 || file_buf[3] != AHQS_MAGIC_3) {
		qs_set_err(err_buf, err_size, "invalid_header");
		goto fail;
	}
	uint32_t version = LittleEndian_getDW(file_buf, 4);
	if (version != QUICKSAVE_FORMAT_VERSION) {
		qs_set_err(err_buf, err_size, "unsupported_version");
		goto fail;
	}
	uint64_t file_ain_sig = qs_get_u64(file_buf, 8);
	uint64_t live_ain_sig = quicksave_compute_ain_signature();
	if (file_ain_sig != live_ain_sig) {
		qs_set_err(err_buf, err_size, "ain_mismatch");
		goto fail;
	}
	uint32_t nr_chunks = LittleEndian_getDW(file_buf, 28);
	if (nr_chunks == 0 || nr_chunks > AHQS_MAX_CHUNKS) {
		qs_set_err(err_buf, err_size, "corrupt_chunks");
		goto fail;
	}

	size_t pos = AHQS_HEADER_SIZE;
	for (uint32_t i = 0; i < nr_chunks; i++) {
		if (file_size - pos < AHQS_CHUNK_HEADER_SIZE) {
			qs_set_err(err_buf, err_size, "truncated_chunk");
			goto fail;
		}
		const char *tag = (const char *)(file_buf + pos);
		uint32_t raw_size = LittleEndian_getDW(file_buf, pos + 4);
		uint32_t comp_size = LittleEndian_getDW(file_buf, pos + 8);
		pos += AHQS_CHUNK_HEADER_SIZE;

		if (raw_size == 0 || raw_size > AHQS_MAX_RAW_CHUNK_SIZE ||
		    comp_size == 0 || comp_size > file_size - pos) {
			qs_set_err(err_buf, err_size, "corrupt_chunk_size");
			goto fail;
		}

		uint8_t *raw = malloc(raw_size);
		if (!raw) {
			qs_set_err(err_buf, err_size, "oom");
			goto fail;
		}
		bool dec_ok = zlib_decompress_exact(raw, raw_size, file_buf + pos, comp_size);
		pos += comp_size;
		if (!dec_ok) {
			free(raw);
			qs_set_err(err_buf, err_size, "decompress_failed");
			goto fail;
		}

		bool assigned = true;
		if (!memcmp(tag, "VM  ", 4))      assigned = qs_assign_chunk(&parsed.vm, &parsed.vm_len, raw, raw_size);
		else if (!memcmp(tag, "PART", 4)) assigned = qs_assign_chunk(&parsed.parts, &parsed.parts_len, raw, raw_size);
		else if (!memcmp(tag, "BACK", 4)) assigned = qs_assign_chunk(&parsed.back, &parsed.back_len, raw, raw_size);
		else if (!memcmp(tag, "CSM ", 4)) assigned = qs_assign_chunk(&parsed.csm, &parsed.csm_len, raw, raw_size);
		else if (!memcmp(tag, "MST ", 4)) assigned = qs_assign_chunk(&parsed.mst, &parsed.mst_len, raw, raw_size);
		else if (!memcmp(tag, "SACT", 4)) assigned = qs_assign_chunk(&parsed.sact, &parsed.sact_len, raw, raw_size);
		else if (!memcmp(tag, "WP  ", 4)) assigned = qs_assign_chunk(&parsed.wp, &parsed.wp_len, raw, raw_size);
		else if (!memcmp(tag, "BGM ", 4)) assigned = qs_assign_chunk(&parsed.bgm, &parsed.bgm_len, raw, raw_size);
		else if (!memcmp(tag, "WAV ", 4)) assigned = qs_assign_chunk(&parsed.wav, &parsed.wav_len, raw, raw_size);
		else if (!memcmp(tag, "KIWI", 4)) assigned = qs_assign_chunk(&parsed.kiwi, &parsed.kiwi_len, raw, raw_size);
		else free(raw); // forward-compatible skip of unknown optional chunks

		if (!assigned) {
			qs_set_err(err_buf, err_size, "duplicate_chunk");
			goto fail;
		}
	}
	if (pos != file_size) {
		qs_set_err(err_buf, err_size, "trailing_data");
		goto fail;
	}
	if (!parsed.vm || parsed.vm_len == 0) {
		qs_set_err(err_buf, err_size, "missing_vm_chunk");
		goto fail;
	}
	if ((parsed.parts && (parsed.parts_len % 4) != 0) ||
	    (parsed.back && (parsed.back_len % 4) != 0) ||
	    (parsed.csm && (parsed.csm_len % 4) != 0) ||
	    (parsed.mst && (parsed.mst_len % 4) != 0)) {
		qs_set_err(err_buf, err_size, "corrupt_chunk_align");
		goto fail;
	}
	if (!vm_quicksave_validate(parsed.vm, parsed.vm_len, &rsave)) {
		qs_set_err(err_buf, err_size, "invalid_vm_state");
		goto fail;
	}

	free(file_buf);
	file_buf = NULL;

	// Stage 2: commit full restore (VM + visuals + audio + input cleanup)
	if (!vm_quicksave_restore(rsave)) {
		rsave = NULL;
		qs_set_err(err_buf, err_size, "vm_restore_failed");
		goto fail;
	}
	rsave = NULL;

	if (parts_is_initialized()) {
		if (parsed.parts) {
			struct page *pe_page = qs_bytes_to_page(parsed.parts, parsed.parts_len);
			if (pe_page) {
				struct page *tmp = pe_page;
				if (!PE_Load(&tmp))
					WARNING("quicksave: PE_Load failed");
				qs_free_temp_page(pe_page);
			}
		}
		if (parsed.back) {
			struct page *back_page = qs_bytes_to_page(parsed.back, parsed.back_len);
			if (back_page) {
				struct page *tmp = back_page;
				if (!PE_LoadBackScene(&tmp))
					WARNING("quicksave: PE_LoadBackScene failed");
				qs_free_temp_page(back_page);
			}
		} else {
			PE_ClearBackScene();
		}
		PE_UpdateComponent(0);
		parts_engine_dirty();
	}

	if (parsed.csm) {
		struct page *csm_page = qs_bytes_to_page(parsed.csm, parsed.csm_len);
		if (csm_page) {
			struct page *tmp = csm_page;
			if (CharSpriteManager_Load(&tmp))
				CharSpriteManager_Rebuild();
			qs_free_temp_page(csm_page);
		}
	} else if (CharSpriteManager_HasActive()) {
		CharSpriteManager_Clear();
	}

	if (parsed.mst) {
		struct page *mst_page = qs_bytes_to_page(parsed.mst, parsed.mst_len);
		if (mst_page) {
			stoat_multisprite_quickload_page(mst_page);
			qs_free_temp_page(mst_page);
		}
	} else {
		stoat_multisprite_quickload_page(NULL);
	}

	if (!sact_quickload_read(parsed.sact, parsed.sact_len))
		WARNING("quicksave: sact_quickload_read failed");
	if (!scene_quickload_wp(parsed.wp, parsed.wp_len))
		WARNING("quicksave: scene_quickload_wp failed");
	if (!audio_quickload_bgm(parsed.bgm, parsed.bgm_len))
		WARNING("quicksave: audio_quickload_bgm failed");
	if (!audio_quickload_wav(parsed.wav, parsed.wav_len))
		WARNING("quicksave: audio_quickload_wav failed");
	if (!parsed.wav)
		qs_recover_legacy_sact_wav_channels();
	if (!kiwi_v12_quickload_sounds(parsed.kiwi, parsed.kiwi_len))
		WARNING("quicksave: kiwi_v12_quickload_sounds failed");

	input_set_touch_ctrl_skip(false);
	key_clear_flag(false);
	scene_dirty();

	qs_parsed_free(&parsed);
	return true;

fail:
	if (rsave)
		rsave_free(rsave);
	free(file_buf);
	qs_parsed_free(&parsed);
	return false;
}

bool quicksave_has_pending_request(void)
{
	return atomic_load_explicit(&qs_pending_op, memory_order_relaxed) != QS_OP_NONE;
}

bool quicksave_service_vm_boundary(void)
{
	int op = atomic_load_explicit(&qs_pending_op, memory_order_acquire);
	if (op == QS_OP_NONE)
		return false;

	qs_ensure_sync();
	qs_lock();
	op = atomic_exchange_explicit(&qs_pending_op, QS_OP_NONE, memory_order_acq_rel);
	vm_irq_clear(VM_IRQ_QUICKSAVE);
	int slot = qs_req_slot;
	uint64_t req_id = qs_active_req_id;
	qs_unlock();

	if (op == QS_OP_NONE)
		return false;

	char err[128] = {0};
	uint64_t ts = 0;
	bool ok = false;
	if (op == QS_OP_SAVE) {
		ok = quicksave_write_slot_now(slot, &ts, err, sizeof(err));
	} else if (op == QS_OP_LOAD) {
		ok = quicksave_load_slot_now(slot, err, sizeof(err));
	}

	qs_lock();
	if (qs_active_req_id == req_id) {
		if (qs_req_abandoned) {
			/* Timed-out sync caller handed ownership here; discard stale result and release slot. */
			qs_req_abandoned = false;
			qs_busy = false;
		} else if (qs_req_async) {
			qs_req_ok = ok;
			qs_req_timestamp = ts;
			snprintf(qs_req_err, sizeof(qs_req_err), "%s", err);
			qs_req_done = true;
			qs_last_async_ready = true;
			qs_last_async_ok = ok;
			qs_last_async_is_load = (op == QS_OP_LOAD);
			qs_last_async_slot = slot;
			snprintf(qs_last_async_err, sizeof(qs_last_async_err), "%s", err);
			qs_req_async = false;
			qs_busy = false;
		} else {
			qs_req_ok = ok;
			qs_req_timestamp = ts;
			snprintf(qs_req_err, sizeof(qs_req_err), "%s", err);
			qs_req_done = true;
		}
		qs_broadcast();
	}
	qs_unlock();

	return (op == QS_OP_LOAD && ok);
}

bool quicksave_enqueue_async(bool is_load, int slot, char *err_buf, size_t err_size)
{
	if (slot < 1 || slot > QUICKSAVE_MAX_SLOTS) {
		qs_set_err(err_buf, err_size, "invalid_slot");
		return false;
	}
	if (!ain) {
		qs_set_err(err_buf, err_size, "not_ready");
		return false;
	}
	if (!config.save_dir || !config.save_dir[0]) {
		qs_set_err(err_buf, err_size, "no_save_dir");
		return false;
	}
	if (input_is_movie_playing()) {
		qs_set_err(err_buf, err_size, "movie_playing");
		return false;
	}
	qs_ensure_sync();
#ifndef __EMSCRIPTEN__
	/* Single-threaded Emscripten builds compile SDL2 with SDL_THREADS_DISABLED, where
	 * SDL_CreateCond() returns NULL; async enqueue/poll runs strictly on the main thread. */
	if (atomic_load_explicit(&qs_sync_state, memory_order_acquire) == 0) {
		qs_set_err(err_buf, err_size, "sync_init_failed");
		return false;
	}
#endif
	qs_lock();
	if (qs_busy) {
		qs_unlock();
		qs_set_err(err_buf, err_size, "busy");
		return false;
	}
	qs_busy = true;
	qs_active_req_id = ++qs_next_req_id;
	qs_req_abandoned = false;
	qs_req_async = true;
	qs_req_done = false;
	qs_req_ok = false;
	qs_req_slot = slot;
	qs_req_timestamp = 0;
	qs_req_err[0] = '\0';
	atomic_store_explicit(&qs_pending_op, is_load ? QS_OP_LOAD : QS_OP_SAVE, memory_order_release);
	vm_irq_set(VM_IRQ_QUICKSAVE);
	qs_unlock();
	return true;
}

bool quicksave_take_async_result(bool *ok_out, bool *is_load_out, int *slot_out, char *err_buf, size_t err_size)
{
#ifndef __EMSCRIPTEN__
	if (atomic_load_explicit(&qs_sync_state, memory_order_acquire) == 0)
		return false;
#endif
	qs_lock();
	bool ready = qs_last_async_ready;
	if (ready) {
		if (ok_out) *ok_out = qs_last_async_ok;
		if (is_load_out) *is_load_out = qs_last_async_is_load;
		if (slot_out) *slot_out = qs_last_async_slot;
		if (err_buf && err_size > 0)
			snprintf(err_buf, err_size, "%s", qs_last_async_err);
		qs_last_async_ready = false;
	}
	qs_unlock();
	return ready;
}

void quicksave_cancel_pending(void)
{
#ifndef __EMSCRIPTEN__
	if (atomic_load_explicit(&qs_sync_state, memory_order_acquire) == 0) {
		atomic_store_explicit(&qs_pending_op, QS_OP_NONE, memory_order_release);
		vm_irq_clear(VM_IRQ_QUICKSAVE);
		return;
	}
#endif
	qs_lock();
	atomic_store_explicit(&qs_pending_op, QS_OP_NONE, memory_order_release);
	vm_irq_clear(VM_IRQ_QUICKSAVE);
	if (qs_busy && !qs_req_done) {
		if (qs_req_abandoned) {
			qs_req_abandoned = false;
			qs_busy = false;
		} else {
			qs_req_ok = false;
			snprintf(qs_req_err, sizeof(qs_req_err), "%s", "vm_stopped");
			qs_req_done = true;
			if (qs_req_async) {
				qs_last_async_ready = true;
				qs_last_async_ok = false;
				qs_last_async_is_load = false;
				qs_last_async_slot = qs_req_slot;
				snprintf(qs_last_async_err, sizeof(qs_last_async_err), "%s", "vm_stopped");
				qs_req_async = false;
				qs_busy = false;
			}
		}
		qs_broadcast();
	}
	qs_unlock();
}

static char *qs_make_result_json(bool ok, int slot, uint64_t timestamp_ms, const char *err)
{
	cJSON *root = cJSON_CreateObject();
	cJSON_AddBoolToObject(root, "ok", ok);
	cJSON_AddNumberToObject(root, "slot", slot);
	if (ok && timestamp_ms > 0)
		cJSON_AddNumberToObject(root, "timestampMs", (double)timestamp_ms);
	if (ok) {
		char *thumb = qs_slot_path(slot, ".png");
		if (thumb && file_exists(thumb))
			cJSON_AddStringToObject(root, "thumbnailPath", thumb);
		free(thumb);
	}
	if (!ok && err && err[0])
		cJSON_AddStringToObject(root, "error", err);
	char *out = cJSON_PrintUnformatted(root);
	cJSON_Delete(root);
	return out ? out : xstrdup("{\"ok\":false,\"error\":\"oom\"}");
}

static char *qs_request_op_json(enum quicksave_op op, int slot)
{
	if (slot < 1 || slot > QUICKSAVE_MAX_SLOTS)
		return qs_make_result_json(false, slot, 0, "invalid_slot");
	if (!ain)
		return qs_make_result_json(false, slot, 0, "not_ready");
	if (!config.save_dir || !config.save_dir[0])
		return qs_make_result_json(false, slot, 0, "no_save_dir");
	if (input_is_movie_playing())
		return qs_make_result_json(false, slot, 0, "movie_playing");

	qs_ensure_sync();
	if (atomic_load_explicit(&qs_sync_state, memory_order_acquire) == 0)
		return qs_make_result_json(false, slot, 0, "sync_init_failed");

	SDL_LockMutex(qs_mutex);
	if (qs_busy) {
		SDL_UnlockMutex(qs_mutex);
		return qs_make_result_json(false, slot, 0, "busy");
	}
	uint64_t my_req_id = ++qs_next_req_id;
	qs_busy = true;
	qs_active_req_id = my_req_id;
	qs_req_abandoned = false;
	qs_req_async = false;
	qs_req_done = false;
	qs_req_ok = false;
	qs_req_slot = slot;
	qs_req_timestamp = 0;
	qs_req_err[0] = '\0';
	atomic_store_explicit(&qs_pending_op, (int)op, memory_order_release);
	vm_irq_set(VM_IRQ_QUICKSAVE);

	Uint64 deadline = SDL_GetTicks64() + 5000ULL;
	while (!qs_req_done) {
		Uint64 now = SDL_GetTicks64();
		if (now >= deadline) {
			int prev = atomic_exchange_explicit(&qs_pending_op, QS_OP_NONE, memory_order_acq_rel);
			if (prev != QS_OP_NONE) {
				vm_irq_clear(VM_IRQ_QUICKSAVE);
				// VM had not started servicing the request; abort cleanly.
				qs_busy = false;
				SDL_UnlockMutex(qs_mutex);
				return qs_make_result_json(false, slot, 0, "timeout");
			}
			// VM already picked up the request; extend wait once so we never race with disk IO.
			deadline = now + 5000ULL;
			while (!qs_req_done) {
				Uint64 n2 = SDL_GetTicks64();
				if (n2 >= deadline)
					break;
				SDL_CondWaitTimeout(qs_cond, qs_mutex, (Uint32)(deadline - n2));
			}
			break;
		}
		SDL_CondWaitTimeout(qs_cond, qs_mutex, (Uint32)(deadline - now));
	}

	if (!qs_req_done || qs_active_req_id != my_req_id) {
		// VM is still servicing this request; keep qs_busy=true and let the VM thread release it.
		if (qs_active_req_id == my_req_id)
			qs_req_abandoned = true;
		SDL_UnlockMutex(qs_mutex);
		return qs_make_result_json(false, slot, 0, "timeout");
	}

	bool ok = qs_req_ok;
	uint64_t ts = qs_req_timestamp;
	char err[128];
	snprintf(err, sizeof(err), "%s", qs_req_err);
	qs_busy = false;
	SDL_UnlockMutex(qs_mutex);

	return qs_make_result_json(ok, slot, ts, err);
}

char *quicksave_request_save_json(int slot)
{
	return qs_request_op_json(QS_OP_SAVE, slot);
}

char *quicksave_request_load_json(int slot)
{
	return qs_request_op_json(QS_OP_LOAD, slot);
}

static bool qs_inspect_slot_file(const char *path, bool *exists_out, uint64_t *ain_sig_out,
                                 uint64_t *ts_out, int64_t *size_out)
{
	if (exists_out) *exists_out = false;
	if (ain_sig_out) *ain_sig_out = 0;
	if (ts_out) *ts_out = 0;
	if (size_out) *size_out = -1;
	if (!path)
		return false;

	FILE *fp = file_open_utf8(path, "rb");
	if (!fp)
		return false;
	if (exists_out) *exists_out = true;

	uint8_t hdr[AHQS_HEADER_SIZE];
	bool ok = (fread(hdr, 1, sizeof(hdr), fp) == sizeof(hdr)) &&
	          hdr[0] == AHQS_MAGIC_0 && hdr[1] == AHQS_MAGIC_1 &&
	          hdr[2] == AHQS_MAGIC_2 && hdr[3] == AHQS_MAGIC_3 &&
	          LittleEndian_getDW(hdr, 4) == QUICKSAVE_FORMAT_VERSION;
	if (ok) {
		if (ain_sig_out) *ain_sig_out = qs_get_u64(hdr, 8);
		if (ts_out) *ts_out = qs_get_u64(hdr, 16);
	}

	if (size_out) {
		int64_t sz = -1;
#ifdef _WIN32
		struct __stat64 st;
		if (_fstat64(_fileno(fp), &st) == 0 && st.st_size >= 0)
			sz = (int64_t)st.st_size;
#else
		struct stat st;
		if (fstat(fileno(fp), &st) == 0 && st.st_size >= 0)
			sz = (int64_t)st.st_size;
#endif
		if (sz < 0 && fseek(fp, 0, SEEK_END) == 0)
			sz = (int64_t)ftell(fp);
		*size_out = sz;
	}

	fclose(fp);
	return ok;
}

char *quicksave_list_json(void)
{
	uint64_t live_sig = quicksave_compute_ain_signature();
	char live_sig_hex[32];
	snprintf(live_sig_hex, sizeof(live_sig_hex), "%016" PRIx64, live_sig);

	cJSON *root = cJSON_CreateObject();
	cJSON_AddBoolToObject(root, "supported", true);
	cJSON_AddNumberToObject(root, "maxSlots", QUICKSAVE_MAX_SLOTS);
	cJSON_AddStringToObject(root, "ainSig", live_sig_hex);
	cJSON *slots = cJSON_AddArrayToObject(root, "slots");

	for (int slot = 1; slot <= QUICKSAVE_MAX_SLOTS; slot++) {
		cJSON *item = cJSON_CreateObject();
		cJSON_AddNumberToObject(item, "slot", slot);

		char *state_path = qs_slot_path(slot, ".ahqs");
		char *thumb_path = qs_slot_path(slot, ".png");
		bool exists = false;
		uint64_t file_sig = 0;
		uint64_t ts = 0;
		int64_t sz = -1;
		bool hdr_ok = qs_inspect_slot_file(state_path, &exists, &file_sig, &ts, &sz);
		cJSON_AddBoolToObject(item, "exists", exists);

		if (exists) {
			bool compatible = hdr_ok && (live_sig == 0 || file_sig == live_sig);
			cJSON_AddBoolToObject(item, "compatible", compatible);
			cJSON_AddNumberToObject(item, "timestampMs", (double)ts);
			if (sz >= 0)
				cJSON_AddNumberToObject(item, "sizeBytes", (double)sz);
			if (thumb_path && file_exists(thumb_path))
				cJSON_AddStringToObject(item, "thumbnailPath", thumb_path);
		} else {
			cJSON_AddBoolToObject(item, "compatible", false);
			cJSON_AddNumberToObject(item, "timestampMs", 0);
		}

		free(state_path);
		free(thumb_path);
		cJSON_AddItemToArray(slots, item);
	}

	char *out = cJSON_PrintUnformatted(root);
	cJSON_Delete(root);
	return out ? out : xstrdup("{\"supported\":true,\"maxSlots\":10,\"slots\":[]}");
}

char *quicksave_delete_json(int slot)
{
	if (slot < 1 || slot > QUICKSAVE_MAX_SLOTS)
		return qs_make_result_json(false, slot, 0, "invalid_slot");
	if (!config.save_dir || !config.save_dir[0])
		return qs_make_result_json(false, slot, 0, "no_save_dir");

	qs_ensure_sync();
	qs_lock();
	if (qs_busy) {
		qs_unlock();
		return qs_make_result_json(false, slot, 0, "busy");
	}
	qs_busy = true;
	qs_unlock();

	char *state_path = qs_slot_path(slot, ".ahqs");
	char *thumb_path = qs_slot_path(slot, ".png");
	char *meta_path = qs_slot_path(slot, ".meta.json");
	bool ok = true;
	if (!state_path || !thumb_path || !meta_path) {
		ok = false;
	} else {
		if (!qs_remove_if_exists(state_path))
			ok = false;
		if (ok) {
			if (!qs_remove_if_exists(thumb_path))
				ok = false;
			if (!qs_remove_if_exists(meta_path))
				ok = false;
		}
	}
	free(state_path);
	free(thumb_path);
	free(meta_path);

	qs_lock();
	qs_busy = false;
	qs_unlock();

#ifdef __EMSCRIPTEN__
	if (ok) {
		EM_ASM(if (globalThis.alicehubSyncFS) globalThis.alicehubSyncFS(););
	}
#endif

	return qs_make_result_json(ok, slot, 0, ok ? NULL : "delete_failed");
}
