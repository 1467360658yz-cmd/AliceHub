/* AIN v12 sound channels, GPL-2.0-or-later. */
#include <ctype.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL.h>
#include "system4.h"
#include "system4/ain.h"
#include "system4/archive.h"
#include "system4/buffer.h"
#include "system4/ex.h"
#include "system4/file.h"
#include "system4/hashtable.h"
#include "system4/string.h"
#include "system4/utfsjis.h"
#include "asset_manager.h"
#include "audio.h"
#include "id_pool.h"
#include "kiwi.h"
#include "mixer.h"
#include "xsystem4.h"
#include "hll.h"

struct sound_meta {
	struct ex *ex;
	struct ex_table *info;
};

struct sound_row_entry {
	struct ex_value *row;
	unsigned nr_columns;
};

static struct id_pool sounds, sound_names, sound_file_names, effects;
static bool kiwi_v12_active = false;
static struct sound_meta *sound_metas;
static size_t nr_sound_metas;
static struct sound_row_entry *sound_row_entries;
static size_t nr_sound_row_entries;
static struct hash_table *sound_row_index;

static int parse_sound_num_prefix(const char *name)
{
	if (!name || !isdigit((unsigned char)name[0]))
		return -1;
	char *endp = NULL;
	long val = strtol(name, &endp, 10);
	if (endp == name || val < 0 || val > INT_MAX)
		return -1;
	if (*endp != '_' && *endp != '\0')
		return -1;
	return (int)val;
}

static void register_archive_sound_name(struct archive_data *data, void *user)
{
	(void)user;
	if (!data || !data->name)
		return;
	char *base = archive_basename(data->name);
	int num = parse_sound_num_prefix(base);
	if (num >= 0 && !id_pool_get(&sound_file_names, num))
		id_pool_set(&sound_file_names, num, cstr_to_string(base));
	free(base);
}

struct effect_voice { struct channel *channel; struct effect_voice *next; };
struct effect {
	int span;
	bool multi, started;
	uint32_t last_play;
	struct effect_voice *voices;
};

static struct effect system_effect = { .multi = true };

static void set_default_mixers(const char *const *names, const int *volumes, unsigned count)
{
	config.mixer_nr_channels = count;
	config.mixer_channels = xcalloc(count, sizeof(char *));
	config.mixer_volumes = xcalloc(count, sizeof(int));
	for (unsigned i = 0; i < count; i++) {
		config.mixer_channels[i] = strdup(names[i]);
		config.mixer_volumes[i] = volumes ? volumes[i] : 80;
	}
}

enum ex_internal_vol_kind {
	EX_INTERNAL_VOL_NONE = 0,
	EX_INTERNAL_VOL_BGM,
	EX_INTERNAL_VOL_SE,
	EX_INTERNAL_VOL_VOICE,
};

static bool bytes_contain(const char *hay, size_t hay_len, const char *needle, size_t needle_len)
{
	if (!needle_len || hay_len < needle_len)
		return false;
	for (size_t i = 0; i + needle_len <= hay_len; i++) {
		if (!memcmp(hay + i, needle, needle_len))
			return true;
	}
	return false;
}

static bool bytes_starts_with(const char *s, size_t len, const char *prefix, size_t prefix_len)
{
	return len >= prefix_len && !memcmp(s, prefix, prefix_len);
}

static bool bytes_ends_with(const char *s, size_t len, const char *suffix, size_t suffix_len)
{
	return len >= suffix_len && !memcmp(s + (len - suffix_len), suffix, suffix_len);
}

static bool bytes_ends_with_ascii_icase(const char *s, size_t len, const char *suffix)
{
	size_t suffix_len = strlen(suffix);
	if (len < suffix_len)
		return false;
	const char *p = s + (len - suffix_len);
	for (size_t i = 0; i < suffix_len; i++) {
		unsigned char a = (unsigned char)p[i];
		unsigned char b = (unsigned char)suffix[i];
		if (a >= 'A' && a <= 'Z') a = (unsigned char)(a - 'A' + 'a');
		if (b >= 'A' && b <= 'Z') b = (unsigned char)(b - 'A' + 'a');
		if (a != b)
			return false;
	}
	return true;
}

static bool is_ex_sound_group_table_name(const char *name, size_t len)
{
	static const struct { const char *bytes; size_t len; } table_names[] = {
		// SJIS: Ｅ＿サウンドグループ設定
		{ "\x82\x64\x81\x51\x83\x54\x83\x45\x83\x93\x83\x68\x83\x4f\x83\x8b\x81\x5b\x83\x76\x90\xdd\x92\xe8", 24 },
		// GBK: Ｅ＿サウンドグループ設定
		{ "\xa3\xc5\xa3\xdf\xa5\xb5\xa5\xa6\xa5\xf3\xa5\xc9\xa5\xb0\xa5\xeb\xa9\x60\xa5\xd7\xd4\x4f\xb6\xa8", 24 },
		// UTF-8: Ｅ＿サウンドグループ設定
		{ "\xef\xbc\xa5\xef\xbc\xbf\xe3\x82\xb5\xe3\x82\xa6\xe3\x83\xb3\xe3\x83\x89\xe3\x82\xb0\xe3\x83\xab\xe3\x83\xbc\xe3\x83\x97\xe8\xa8\xad\xe5\xae\x9a", 36 },
		// GBK CN (Dohna Dohna): Ｅ＿声音群组設定
		{ "\xa3\xc5\xa3\xdf\xc9\xf9\xd2\xf4\xc8\xba\xd7\xe9\xd4\x4f\xb6\xa8", 16 },
		// GBK CN: Ｅ＿声音群组设定
		{ "\xa3\xc5\xa3\xdf\xc9\xf9\xd2\xf4\xc8\xba\xd7\xe9\xc9\xe8\xb6\xa8", 16 },
		// GBK CN (Rance 10): Ｅ＿声音分组设定
		{ "\xa3\xc5\xa3\xdf\xc9\xf9\xd2\xf4\xb7\xd6\xd7\xe9\xc9\xe8\xb6\xa8", 16 },
		// GBK CN: Ｅ＿声音分组設定
		{ "\xa3\xc5\xa3\xdf\xc9\xf9\xd2\xf4\xb7\xd6\xd7\xe9\xd4\x4f\xb6\xa8", 16 },
	};
	for (size_t i = 0; i < sizeof(table_names) / sizeof(*table_names); i++) {
		if (len == table_names[i].len && !memcmp(name, table_names[i].bytes, len))
			return true;
	}
	return false;
}

static bool has_internal_volume_suffix(const char *name, size_t len, const char *suffix, size_t suffix_len)
{
	if (!bytes_ends_with(name, len, suffix, suffix_len))
		return false;
	size_t sep_end = len - suffix_len;
	// Require full-width '＿' (SJIS/GBK/UTF-8) or ASCII '_' immediately before the category suffix.
	return (sep_end >= 2 && !memcmp(name + sep_end - 2, "\x81\x51", 2))
		|| (sep_end >= 2 && !memcmp(name + sep_end - 2, "\xa3\xdf", 2))
		|| (sep_end >= 3 && !memcmp(name + sep_end - 3, "\xef\xbc\xbf", 3))
		|| (sep_end >= 1 && name[sep_end - 1] == '_');
}

static bool has_internal_volume_ascii_suffix(const char *name, size_t len, const char *suffix)
{
	size_t suffix_len = strlen(suffix);
	if (!bytes_ends_with_ascii_icase(name, len, suffix))
		return false;
	size_t sep_end = len - suffix_len;
	return (sep_end >= 2 && !memcmp(name + sep_end - 2, "\x81\x51", 2))
		|| (sep_end >= 2 && !memcmp(name + sep_end - 2, "\xa3\xdf", 2))
		|| (sep_end >= 3 && !memcmp(name + sep_end - 3, "\xef\xbc\xbf", 3))
		|| (sep_end >= 1 && name[sep_end - 1] == '_');
}

static enum ex_internal_vol_kind classify_ex_internal_volume_name(const char *name, size_t len)
{
	// Match EX float blocks shaped like Ｅ＿サウンド＿内部ボリューム＿{ＢＧＭ|効果音|音声}
	// across SJIS, GBK, UTF-8, and Chinese localized variants (e.g. Dohna Dohna CN / Rance 10 CN).
	bool has_e_prefix = bytes_starts_with(name, len, "\x82\x64\x81\x51", 4)
		|| bytes_starts_with(name, len, "\xa3\xc5\xa3\xdf", 4)
		|| bytes_starts_with(name, len, "\xef\xbc\xa5\xef\xbc\xbf", 6);
	if (!has_e_prefix)
		return EX_INTERNAL_VOL_NONE;
	bool has_internal = bytes_contain(name, len, "\x93\xe0\x95\x94", 4)
		|| bytes_contain(name, len, "\xc4\xda\xb2\xbf", 4)
		|| bytes_contain(name, len, "\xe5\x86\x85\xe9\x83\xa8", 6);
	if (!has_internal)
		return EX_INTERNAL_VOL_NONE;

	if (has_internal_volume_suffix(name, len, "\x82\x61\x82\x66\x82\x6c", 6)          // SJIS ＢＧＭ
			|| has_internal_volume_suffix(name, len, "\xa3\xc2\xa3\xc7\xa3\xcd", 6)   // GBK ＢＧＭ
			|| has_internal_volume_suffix(name, len, "\xef\xbc\xa2\xef\xbc\xa7\xef\xbc\xad", 9) // UTF-8 ＢＧＭ
			|| has_internal_volume_ascii_suffix(name, len, "BGM"))
		return EX_INTERNAL_VOL_BGM;

	if (has_internal_volume_suffix(name, len, "\x8c\xf8\x89\xca\x89\xb9", 6)          // SJIS 効果音
			|| has_internal_volume_suffix(name, len, "\x84\xbf\xb9\xfb\xd2\xf4", 6)   // GBK 効果音
			|| has_internal_volume_suffix(name, len, "\xd0\xa7\xb9\xfb\xd2\xf4", 6)   // GBK 效果音
			|| has_internal_volume_suffix(name, len, "\xd2\xf4\xd0\xa7", 4)           // GBK 音效
			|| has_internal_volume_suffix(name, len, "\xe5\x8a\xb9\xe6\x9e\x9c\xe9\x9f\xb3", 9) // UTF-8 効果音
			|| has_internal_volume_suffix(name, len, "\xe6\x95\x88\xe6\x9e\x9c\xe9\x9f\xb3", 9) // UTF-8 效果音
			|| has_internal_volume_suffix(name, len, "\xe9\x9f\xb3\xe6\x95\x88", 6)   // UTF-8 音效
			|| has_internal_volume_suffix(name, len, "\x82\x72\x82\x64", 4)           // SJIS ＳＥ
			|| has_internal_volume_suffix(name, len, "\xa3\xd3\xa3\xc5", 4)           // GBK ＳＥ
			|| has_internal_volume_ascii_suffix(name, len, "SE"))
		return EX_INTERNAL_VOL_SE;

	if (has_internal_volume_suffix(name, len, "\x89\xb9\x90\xba", 4)                  // SJIS 音声
			|| has_internal_volume_suffix(name, len, "\xd2\xf4\xc9\xf9", 4)           // GBK 音声
			|| has_internal_volume_suffix(name, len, "\xd3\xef\xd2\xf4", 4)           // GBK 语音
			|| has_internal_volume_suffix(name, len, "\xd5\x5a\xd2\xf4", 4)           // GBK 語音
			|| has_internal_volume_suffix(name, len, "\xe9\x9f\xb3\xe5\xa3\xb0", 6)   // UTF-8 音声
			|| has_internal_volume_suffix(name, len, "\xe8\xaf\xad\xe9\x9f\xb3", 6)   // UTF-8 语音
			|| has_internal_volume_ascii_suffix(name, len, "Voice"))
		return EX_INTERNAL_VOL_VOICE;

	return EX_INTERNAL_VOL_NONE;
}

static bool match_ex_sound_config_block(const char *name, size_t name_len,
		enum ex_value_type type, void *user)
{
	(void)user;
	if (type == EX_TABLE)
		return is_ex_sound_group_table_name(name, name_len);
	if (type == EX_FLOAT)
		return classify_ex_internal_volume_name(name, name_len) != EX_INTERNAL_VOL_NONE;
	return false;
}

static void add_ex_mixers(void)
{
	// Match AliceSoft's CGroupTree::GetInternalVolume defaults (BGM=0.5, SE=0.5, Voice=1.0).
	config.mixer_has_internal_volumes = false;
	config.mixer_bgm_internal_volume = 0.5f;
	config.mixer_se_internal_volume = 0.5f;
	config.mixer_voice_internal_volume = 1.0f;

	if (config.ex_path) {
		struct ex *ex = ex_read_blocks_file(config.ex_path, match_ex_sound_config_block, NULL);
		if (ex) {
			struct ex_table *table = NULL;
			for (unsigned b = 0; b < ex->nr_blocks; b++) {
				struct ex_block *blk = &ex->blocks[b];
				if (!blk->name || blk->name->size <= 0)
					continue;
				if (blk->val.type == EX_TABLE && !table
						&& is_ex_sound_group_table_name(blk->name->text, (size_t)blk->name->size)) {
					table = blk->val.t;
				} else if (blk->val.type == EX_FLOAT && isfinite(blk->val.f)) {
					float clamped = fmaxf(0.0f, fminf(4.0f, blk->val.f));
					switch (classify_ex_internal_volume_name(blk->name->text, (size_t)blk->name->size)) {
					case EX_INTERNAL_VOL_BGM:
						config.mixer_bgm_internal_volume = clamped;
						break;
					case EX_INTERNAL_VOL_SE:
						config.mixer_se_internal_volume = clamped;
						break;
					case EX_INTERNAL_VOL_VOICE:
						config.mixer_voice_internal_volume = clamped;
						break;
					default:
						break;
					}
				}
			}
			if (table && table->nr_columns >= 3) {
				unsigned old_count = config.mixer_nr_channels;
				unsigned count = old_count;
				unsigned capacity = mixer_get_stream_capacity();
				for (unsigned r = 0; r < table->nr_rows; r++) {
					struct ex_value *row = table->rows[r];
					if (row[0].type != EX_INT || row[0].i < 0) {
						WARNING("Invalid EX sound group at row %u", r);
						continue;
					}
					if ((unsigned)row[0].i >= capacity) {
						WARNING("EX sound group %d exceeds maximum %u; skipping", row[0].i, capacity - 1);
						continue;
					}
					count = max(count, (unsigned)row[0].i + 1);
				}
				if (count > old_count) {
					config.mixer_channels = xrealloc_array(config.mixer_channels, old_count, count, sizeof(char *));
					config.mixer_volumes = xrealloc_array(config.mixer_volumes, old_count, count, sizeof(int));
					for (unsigned i = old_count; i < count; i++) {
						static const char *const names[] = { "Master", "BGM", "SE", "Voice", "Ambient", "BackVoice" };
						char name[32];
						snprintf(name, sizeof(name), "Group%u", i);
						config.mixer_channels[i] = strdup(i < 6 ? names[i] : name);
						config.mixer_volumes[i] = config.default_volume;
					}
					for (unsigned r = 0; r < table->nr_rows; r++) {
						struct ex_value *row = table->rows[r];
						if (row[0].type != EX_INT || row[0].i < (int)old_count || (unsigned)row[0].i >= count)
							continue;
						if (row[2].type == EX_FLOAT && isfinite(row[2].f))
							config.mixer_volumes[row[0].i] = lroundf(fminf(1.0f, fmaxf(0.0f, row[2].f)) * 100);
					}
					config.mixer_nr_channels = count;
				}
			}
			ex_free(ex);
		}
	}

	if (config.mixer_nr_channels > 0)
		config.mixer_has_internal_volumes = true;
}

static void set_game_default_mixers(void)
{
	if (config.mixer_nr_channels)
		return;
	if (game_rance10) {
		static const char *const names[] = { "Master", "BGM", "SE", "Voice", "Ambient", "BackVoice" };
		static const int vols[] = { 100, 100, 100, 100, 100, 100 };
		set_default_mixers(names, vols, 6);
	} else if (game_dohnadohna) {
		static const char *const names[] = {
			"Master", "BGM", "SE", "Voice", "Ambient", "BackVoice",
			"VoiceMale", "VoiceFemale", "VoiceOther"
		};
		static const int vols[] = { 80, 80, 80, 100, 80, 80, 80, 80, 80 };
		set_default_mixers(names, vols, 9);
	} else if (game_evenicle2) {
		static const char *const names[] = {
			"Master", "BGM", "SE", "Voice", "Movie", "BackVoice",
			"Group6", "Group7", "Group8", "Group9",
			"VoiceChara1", "VoiceChara2", "BackVoiceChara1", "BackVoiceChara2"
		};
		static const int vols[] = { 80, 80, 80, 100, 80, 80, 80, 80, 80, 80, 80, 80, 80, 80 };
		set_default_mixers(names, vols, 14);
	} else if (game_ixseal) {
		static const char *const names[] = {
			"Master", "BGM", "SE", "Voice", "Ambient", "BackVoice",
			"VoiceChara1", "VoiceChara2", "VoiceChara3", "VoiceChara4", "VoiceChara5", "VoiceChara6",
			"BackVoiceChara1", "BackVoiceChara2", "BackVoiceChara3", "BackVoiceChara4", "BackVoiceChara5", "BackVoiceChara6"
		};
		static const int vols[] = {
			80, 80, 80, 100, 80, 18,
			80, 80, 80, 80, 80, 80,
			80, 80, 80, 80, 80, 80
		};
		set_default_mixers(names, vols, 18);
	} else if (game_rance03) {
		static const char *const names[] = {
			"Master", "BGM", "SE", "Voice", "Ambient", "BackVoice",
			"VoiceMale", "VoiceFemale"
		};
		static const int vols[] = { 80, 80, 80, 100, 80, 80, 80, 80 };
		set_default_mixers(names, vols, 8);
	} else if (game_okusama || game_haharanman) {
		static const char *const names[] = {
			"Master", "BGM", "SE", "Voice", "Ambient", "BackVoice",
			"SystemVoice", "Extra"
		};
		static const int vols[] = { 80, 80, 80, 100, 80, 80, 100, 80 };
		set_default_mixers(names, vols, 8);
	} else if (game_night_remaster) {
		static const char *const names[] = {
			"Master", "BGM", "SE", "Voice", "Ambient", "BackVoice"
		};
		static const int vols[] = { 80, 80, 80, 80, 80, 80 };
		set_default_mixers(names, vols, 6);
	}
}

static void kiwi_prelink(void)
{
	set_game_default_mixers();
	add_ex_mixers();
}

static bool sound_file_names_loaded = false;

static char *sound_key_normalize(const char *src)
{
	size_t len = strlen(src);
	char *out = xmalloc(len + 1);
	size_t i = 0;
	while (src[i]) {
		unsigned char c = (unsigned char)src[i];
		if (SJIS_2BYTE(c) && src[i + 1]) {
			out[i] = src[i];
			out[i + 1] = src[i + 1];
			i += 2;
		} else {
			if (c == '\\')
				out[i] = '/';
			else if (c >= 'A' && c <= 'Z')
				out[i] = (char)(c - 'A' + 'a');
			else
				out[i] = (char)c;
			i++;
		}
	}
	out[i] = '\0';
	return out;
}

static void kiwi_clear_timemaps(void)
{
	if (sound_row_index) {
		ht_free(sound_row_index);
		sound_row_index = NULL;
	}
	free(sound_row_entries);
	sound_row_entries = NULL;
	nr_sound_row_entries = 0;
	for (size_t i = 0; i < nr_sound_metas; i++)
		ex_free(sound_metas[i].ex);
	free(sound_metas);
	sound_metas = NULL;
	nr_sound_metas = 0;
}

static void kiwi_add_timemap_data(struct archive_data *data)
{
	if (!data)
		return;
	if (!data->data || !data->size) {
		archive_free_data(data);
		return;
	}
	struct ex *ex = ex_read(data->data, data->size);
	archive_free_data(data);
	if (!ex)
		return;
	struct ex_table *info = ex_get_table(ex, "SoundInfo");
	if (!info) {
		ex_free(ex);
		return;
	}
	sound_metas = xrealloc_array(sound_metas, nr_sound_metas, nr_sound_metas + 1, sizeof(*sound_metas));
	sound_metas[nr_sound_metas].ex = ex;
	sound_metas[nr_sound_metas].info = info;
	nr_sound_metas++;
}

static bool ascii_starts_with_icase(const char *s, const char *prefix)
{
	while (*prefix) {
		unsigned char a = (unsigned char)*s++;
		unsigned char b = (unsigned char)*prefix++;
		if (!a)
			return false;
		if (a >= 'A' && a <= 'Z') a = (unsigned char)(a - 'A' + 'a');
		if (b >= 'A' && b <= 'Z') b = (unsigned char)(b - 'A' + 'a');
		if (a != b)
			return false;
	}
	return true;
}

static bool ascii_ends_with_icase(const char *s, const char *suffix)
{
	size_t slen = strlen(s);
	size_t flen = strlen(suffix);
	if (slen < flen)
		return false;
	return ascii_starts_with_icase(s + (slen - flen), suffix);
}

struct timemap_collect_ctx {
	enum asset_type type;
	struct hash_table *seen;
};

static void kiwi_collect_timemap_cb(struct archive_data *data, void *user)
{
	if (!data || !data->name)
		return;
	const char *base = data->name;
	for (const char *p = data->name; *p;) {
		if (SJIS_2BYTE((unsigned char)*p) && p[1]) {
			p += 2;
			continue;
		}
		if (*p == '/' || *p == '\\')
			base = p + 1;
		p++;
	}
	if (!ascii_starts_with_icase(base, "timemap_") || !ascii_ends_with_icase(base, ".ex"))
		return;
	struct timemap_collect_ctx *ctx = user;
	char *norm = sound_key_normalize(data->name);
	bool already_seen = ctx->seen && ht_get(ctx->seen, norm, NULL) != NULL;
	if (!already_seen) {
		if (ctx->seen)
			ht_put(ctx->seen, norm, (void *)1);
		kiwi_add_timemap_data(asset_get_by_name(ctx->type, data->name, NULL));
	}
	free(norm);
}

static void kiwi_build_sound_row_index(void)
{
	if (sound_row_index) {
		ht_free(sound_row_index);
		sound_row_index = NULL;
	}
	free(sound_row_entries);
	sound_row_entries = NULL;
	nr_sound_row_entries = 0;

	size_t total_rows = 0;
	for (size_t m = 0; m < nr_sound_metas; m++) {
		struct ex_table *info = sound_metas[m].info;
		if (info && info->nr_columns >= 1)
			total_rows += info->nr_rows;
	}
	if (!total_rows)
		return;

	sound_row_entries = xcalloc(total_rows, sizeof(*sound_row_entries));
	sound_row_index = ht_create(total_rows * 2);
	for (size_t m = 0; m < nr_sound_metas; m++) {
		struct ex_table *info = sound_metas[m].info;
		if (!info || info->nr_columns < 1)
			continue;
		for (unsigned r = 0; r < info->nr_rows; r++) {
			if (info->rows[r][0].type != EX_STRING || !info->rows[r][0].s)
				continue;
			struct sound_row_entry *entry = &sound_row_entries[nr_sound_row_entries++];
			entry->row = info->rows[r];
			entry->nr_columns = info->nr_columns;
			char *key = sound_key_normalize(info->rows[r][0].s->text);
			ht_put(sound_row_index, key, entry);
			free(key);
		}
	}
}

static void ensure_sound_file_names(void)
{
	if (sound_file_names_loaded)
		return;
	sound_file_names_loaded = true;
	for (size_t m = 0; m < nr_sound_metas; m++) {
		struct ex_table *info = sound_metas[m].info;
		if (!info || info->nr_columns < 1)
			continue;
		for (unsigned r = 0; r < info->nr_rows; r++) {
			if (info->rows[r][0].type != EX_STRING)
				continue;
			struct string *s = info->rows[r][0].s;
			int num = parse_sound_num_prefix(s->text);
			if (num >= 0 && !id_pool_get(&sound_file_names, num))
				id_pool_set(&sound_file_names, num, string_dup(s));
		}
	}
	asset_foreach_file(ASSET_SOUND, register_archive_sound_name, NULL);
	asset_foreach_file(ASSET_BGM, register_archive_sound_name, NULL);
	asset_foreach_file(ASSET_VOICE, register_archive_sound_name, NULL);
}

static void kiwi_init(void)
{
	id_pool_init(&sounds, 0);
	id_pool_init(&sound_names, 0);
	id_pool_init(&sound_file_names, 0);
	id_pool_init(&effects, 0);
	kiwi_v12_active = true;
	sound_file_names_loaded = false;
	kiwi_clear_timemaps();
	SDL_InitSubSystem(SDL_INIT_AUDIO);
	audio_init();

	const enum asset_type types[] = { ASSET_SOUND, ASSET_BGM, ASSET_VOICE };
	for (unsigned i = 0; i < sizeof(types) / sizeof(*types); i++) {
		struct timemap_collect_ctx ctx = {
			.type = types[i],
			.seen = ht_create(16),
		};
		asset_foreach_file(types[i], kiwi_collect_timemap_cb, &ctx);
		ht_free(ctx.seen);
	}
	if (!nr_sound_metas) {
		kiwi_add_timemap_data(asset_get_by_name(ASSET_SOUND, "timemap_sound.ex", NULL));
	}
	kiwi_build_sound_row_index();
}

static void stop_effect(struct effect *effect)
{
	while (effect->voices) {
		struct effect_voice *voice = effect->voices;
		effect->voices = voice->next;
		channel_close(voice->channel);
		free(voice);
	}
}

static void kiwi_fini(void)
{
	stop_effect(&system_effect);
	system_effect = (struct effect){ .multi = true };
	for (int i = id_pool_get_first(&sounds); i >= 0; i = id_pool_get_next(&sounds, i))
		channel_close(id_pool_get(&sounds, i));
	for (int i = id_pool_get_first(&sound_names); i >= 0; i = id_pool_get_next(&sound_names, i))
		free_string(id_pool_get(&sound_names, i));
	for (int i = id_pool_get_first(&sound_file_names); i >= 0; i = id_pool_get_next(&sound_file_names, i))
		free_string(id_pool_get(&sound_file_names, i));
	for (int i = id_pool_get_first(&effects); i >= 0; i = id_pool_get_next(&effects, i)) {
		struct effect *effect = id_pool_get(&effects, i);
		stop_effect(effect);
		free(effect);
	}
	id_pool_delete(&sounds);
	id_pool_delete(&sound_names);
	id_pool_delete(&sound_file_names);
	id_pool_delete(&effects);
	kiwi_v12_active = false;
	sound_file_names_loaded = false;
	kiwi_clear_timemaps();
}

static struct ex_value *sound_row(const char *name, unsigned *nr_columns_out)
{
	if (!name || !nr_sound_metas)
		return NULL;
	char *base = archive_basename(name);
	if (sound_row_index) {
		char *key = sound_key_normalize(base);
		struct sound_row_entry *entry = ht_get(sound_row_index, key, NULL);
		free(key);
		if (entry) {
			free(base);
			if (nr_columns_out)
				*nr_columns_out = entry->nr_columns;
			return entry->row;
		}
	}
	for (size_t m = 0; m < nr_sound_metas; m++) {
		struct ex_table *info = sound_metas[m].info;
		if (!info)
			continue;
		int row = ex_row_at_string_key(info, base);
		if (row >= 0) {
			free(base);
			if (nr_columns_out)
				*nr_columns_out = info->nr_columns;
			return info->rows[row];
		}
	}
	free(base);
	return NULL;
}

static int sound_group(struct string *name)
{
	if (!name) return 0;
	unsigned nr_columns = 0;
	struct ex_value *row = sound_row(name->text, &nr_columns);
	return row && nr_columns >= 2 && row[1].type == EX_INT ? row[1].i : 0;
}

static struct channel *open_sound(struct string *name)
{
	if (!name) return NULL;
	struct channel *channel = NULL;
	const enum asset_type types[] = { ASSET_SOUND, ASSET_BGM, ASSET_VOICE };
	for (unsigned i = 0; i < sizeof(types) / sizeof(*types); i++) {
		struct archive_data *data = asset_get_by_name(types[i], name->text, NULL);
		if (!data) continue;
		channel = channel_open_archive_data(data, types[i], AUDIO_NO_METADATA);
		break;
	}
	if (!channel) {
		char *path = gamedir_path_icase(name->text);
		if (path && file_exists(path)) channel = channel_open_file(path);
		free(path);
	}
	if (!channel) return NULL;
	unsigned nr_columns = 0;
	struct ex_value *row = sound_row(name->text, &nr_columns);
	if (row && nr_columns >= 2) {
		if (row[1].type == EX_INT && !channel_set_group(channel, row[1].i)) {
			WARNING("Failed to assign sound '%s' to group %d", display_sjis0(name->text), row[1].i);
			channel_close(channel);
			return NULL;
		}
		if (nr_columns >= 4 && row[2].type == EX_INT && row[3].type == EX_INT &&
				row[2].i >= 0 && row[3].i > row[2].i &&
				row[3].i <= channel_get_sample_length(channel)) {
			channel_set_loop_start_pos(channel, row[2].i);
			channel_set_loop_end_pos(channel, row[3].i);
		}
	}
	return channel;
}

static int free_id(struct id_pool *pool, int low, int high)
{
	if (low < 0 || high < low) return -1;
	for (int id = low; ; id++) {
		if (!id_pool_get(pool, id)) return id;
		if (id == high) return -1;
	}
}

static int kiwi_free(int low, int high) { return free_id(&sounds, low, high); }
static int kiwi_free_se(int low, int high) { return free_id(&effects, low, high); }
static bool kiwi_exists(int id) { return id_pool_get(&sounds, id); }
static bool kiwi_exists_se(int id) { return id_pool_get(&effects, id); }

static bool kiwi_prepare(int id, struct string *name, struct string *filter, bool streaming)
{
	if (id < 0 || !name) return false;
	if (filter && filter->size) WARNING("Unimplemented sound filter: %s", display_sjis0(filter->text));
	// libsndfile streams both archive and filesystem data on demand.
	(void)streaming;
	struct channel *channel = open_sound(name);
	if (!channel) return false;
	struct channel *old = id_pool_set(&sounds, id, channel);
	if (old) channel_close(old);
	struct string *old_name = id_pool_set(&sound_names, id, string_dup(name));
	if (old_name) free_string(old_name);
	return true;
}

static bool kiwi_prepare_3(int id, struct string *name, bool streaming)
{
	return kiwi_prepare(id, name, NULL, streaming);
}

static void *kiwi_resolve_prepare(const struct ain_hll_function *f)
{
	return f->nr_arguments == 3 ? (void *)kiwi_prepare_3 : (void *)kiwi_prepare;
}

static int kiwi_get_sound_file_name(int id, struct string **out)
{
	if (id < 0)
		return 0;
	ensure_sound_file_names();
	struct string *s = id_pool_get(&sound_file_names, id);
	if (!s)
		s = id_pool_get(&sound_names, id);
	if (!s)
		return 0;
	if (out) {
		if (*out)
			free_string(*out);
		*out = string_dup(s);
	}
	return 1;
}

static bool kiwi_unprepare(int id)
{
	struct string *old_name = id_pool_release(&sound_names, id);
	if (old_name) free_string(old_name);
	struct channel *channel = id_pool_release(&sounds, id);
	if (!channel) return false;
	channel_close(channel);
	return true;
}

#define CHANNEL_CALL(name, result, function) \
	static result name(int id) { \
		struct channel *channel = id_pool_get(&sounds, id); \
		return channel ? function(channel) : 0; \
	}
CHANNEL_CALL(kiwi_play, bool, channel_play)
CHANNEL_CALL(kiwi_stop, bool, channel_stop)
CHANNEL_CALL(kiwi_get_loop, int, channel_get_loop_count)
CHANNEL_CALL(kiwi_pause, bool, channel_pause)
CHANNEL_CALL(kiwi_restart, bool, channel_restart)
CHANNEL_CALL(kiwi_paused, bool, channel_is_paused)
CHANNEL_CALL(kiwi_stop_fade, bool, channel_stop_fade)
CHANNEL_CALL(kiwi_length, int, channel_get_length)
CHANNEL_CALL(kiwi_group, int, channel_get_group)
#undef CHANNEL_CALL

static bool kiwi_playing(int id)
{
	struct channel *channel = id_pool_get(&sounds, id);
	if (!channel || !channel_is_playing(channel))
		return false;
#if defined(__EMSCRIPTEN__) || defined(ALICEHUB_TEST_EMSCRIPTEN_AUDIO_YIELD)
	if (mixer_yield_on_audio_poll()) {
		channel = id_pool_get(&sounds, id);
		return channel && channel_is_playing(channel);
	}
#endif
	return true;
}

static bool kiwi_fading(int id)
{
	struct channel *channel = id_pool_get(&sounds, id);
	if (!channel || !channel_is_fading(channel))
		return false;
#if defined(__EMSCRIPTEN__) || defined(ALICEHUB_TEST_EMSCRIPTEN_AUDIO_YIELD)
	if (mixer_yield_on_audio_poll()) {
		channel = id_pool_get(&sounds, id);
		return channel && channel_is_fading(channel);
	}
#endif
	return true;
}

static int kiwi_position(int id)
{
	struct channel *channel = id_pool_get(&sounds, id);
	if (!channel)
		return 0;
#if defined(__EMSCRIPTEN__) || defined(ALICEHUB_TEST_EMSCRIPTEN_AUDIO_YIELD)
	if (channel_is_playing(channel) && mixer_yield_on_audio_poll()) {
		channel = id_pool_get(&sounds, id);
		if (!channel)
			return 0;
	}
#endif
	return channel_get_pos(channel);
}

static bool kiwi_loop(int id, int count)
{
	struct channel *channel = id_pool_get(&sounds, id);
	return channel && channel_set_loop_count(channel, count);
}

static bool kiwi_seek(int id, int milliseconds)
{
	struct channel *channel = id_pool_get(&sounds, id);
	return channel && channel_seek(channel, milliseconds);
}

static void memory_archive_free_data(struct archive_data *data)
{
	free(data->data);
	free(data);
}

static struct archive_ops memory_archive_ops = {
	.free_data = memory_archive_free_data,
};

static struct archive memory_archive = {
	.ops = &memory_archive_ops,
};

bool kiwi_prepare_from_memory(int id, uint8_t *buf, size_t size, int group)
{
	if (id < 0 || !buf || !size) {
		free(buf);
		return false;
	}
	SDL_InitSubSystem(SDL_INIT_AUDIO);
	audio_init();
	struct archive_data *dfile = xcalloc(1, sizeof(*dfile));
	dfile->data = buf;
	dfile->size = size;
	dfile->archive = &memory_archive;
	struct channel *channel = channel_open_archive_data(dfile, ASSET_SOUND, AUDIO_NO_METADATA);
	if (!channel) return false;
	if (group >= 0) channel_set_group(channel, group);
	struct string *old_name = id_pool_release(&sound_names, id);
	if (old_name) free_string(old_name);
	struct channel *old = id_pool_set(&sounds, id, channel);
	if (old) channel_close(old);
	return true;
}

bool kiwi_play_sound(int id) { return kiwi_play(id); }
bool kiwi_stop_sound(int id) { return kiwi_stop(id); }
bool kiwi_unprepare_sound(int id) { return kiwi_unprepare(id); }
bool kiwi_is_playing_sound(int id) { return kiwi_playing(id); }
int kiwi_get_sound_pos(int id) { return kiwi_position(id); }
bool kiwi_seek_sound(int id, int milliseconds) { return kiwi_seek(id, milliseconds); }

static bool kiwi_fade(int id, int milliseconds, float volume, bool stop, int type)
{
	struct channel *channel = id_pool_get(&sounds, id);
	if (!channel) return false;
	// Out-of-range types use linear interpolation in the reference engine.
	if (type < 0 || type >= 8) type = 0;
	return channel_fade_with_curve(channel, max(0, milliseconds), lroundf(volume * 100), stop, type);
}

static bool kiwi_set_se(int id, int span, bool multi)
{
	if (id < 0 || span < 0) return false;
	struct effect *effect = id_pool_get(&effects, id);
	if (!effect) {
		effect = xcalloc(1, sizeof(*effect));
		id_pool_set(&effects, id, effect);
	}
	effect->span = span;
	effect->multi = multi;
	return true;
}

static bool play_effect(struct effect *effect, struct string *name)
{
	if (!effect || !name) return false;
	uint32_t now = SDL_GetTicks();
	if (effect->started && now - effect->last_play < (uint32_t)effect->span) return true;
	for (struct effect_voice **p = &effect->voices; *p;) {
		struct effect_voice *voice = *p;
		if (!channel_is_playing(voice->channel)) {
			*p = voice->next;
			channel_close(voice->channel);
			free(voice);
		} else p = &voice->next;
	}
	struct channel *channel = open_sound(name);
	if (!channel) return false;
	if (!effect->multi) stop_effect(effect);
	struct effect_voice *voice = xcalloc(1, sizeof(*voice));
	voice->channel = channel;
	voice->next = effect->voices;
	effect->voices = voice;
	effect->started = true;
	effect->last_play = now;
	return channel_play(channel);
}

static bool kiwi_play_se(int id, struct string *name)
{
	if (id < 0) return false;
	if (!kiwi_exists_se(id)) kiwi_set_se(id, 0, true);
	return play_effect(id_pool_get(&effects, id), name);
}

static bool kiwi_play_se_v14(int id, struct string *name, struct string *filter)
{
	if (filter && filter->size)
		WARNING("Unimplemented SE filter: %s", display_sjis0(filter->text));
	return kiwi_play_se(id, name);
}

static void *kiwi_resolve_play_se(const struct ain_hll_function *f)
{
	if (f->nr_arguments == 3)
		return kiwi_play_se_v14;
	return kiwi_play_se;
}

bool kiwi_play_system_sound(struct string *name)
{
	return !name || !name->size || play_effect(&system_effect, name);
}

void kiwi_stop_non_system_sound(void)
{
	for (int i = id_pool_get_first(&sounds); i >= 0; i = id_pool_get_next(&sounds, i))
		channel_stop(id_pool_get(&sounds, i));
	for (int i = id_pool_get_first(&effects); i >= 0; i = id_pool_get_next(&effects, i))
		stop_effect(id_pool_get(&effects, i));
}

static bool kiwi_stop_se(int id)
{
	struct effect *effect = id_pool_get(&effects, id);
	if (!effect) return false;
	stop_effect(effect);
	return true;
}

static bool kiwi_playing_se(int id)
{
	struct effect *effect = id_pool_get(&effects, id);
	if (!effect) return false;
	bool playing = false;
	for (struct effect_voice *v = effect->voices; v; v = v->next) {
		if (channel_is_playing(v->channel)) {
			playing = true;
			break;
		}
	}
#if defined(__EMSCRIPTEN__) || defined(ALICEHUB_TEST_EMSCRIPTEN_AUDIO_YIELD)
	if (playing && mixer_yield_on_audio_poll()) {
		effect = id_pool_get(&effects, id);
		if (!effect) return false;
		for (struct effect_voice *v = effect->voices; v; v = v->next) {
			if (channel_is_playing(v->channel))
				return true;
		}
		return false;
	}
#endif
	return playing;
}

static bool kiwi_file_exists(struct string *name)
{
	if (!name) return false;
	if (asset_exists_by_name(ASSET_SOUND, name->text, NULL)
			|| asset_exists_by_name(ASSET_BGM, name->text, NULL)
			|| asset_exists_by_name(ASSET_VOICE, name->text, NULL)) return true;
	char *path = gamedir_path_icase(name->text);
	bool exists = path && file_exists(path);
	free(path);
	return exists;
}

static int kiwi_file_length(struct string *name)
{
	struct channel *channel = open_sound(name);
	if (!channel) return 0;
	int length = channel_get_length(channel);
	channel_close(channel);
	return length;
}

static float kiwi_group_volume(int group)
{
	int volume = 0;
	mixer_get_volume(group, &volume);
	return volume / 100.0f;
}

static int kiwi_samples(int time, int rate) { return (int64_t)time * rate / 1000; }

static bool kiwi_mixer_name(int index, struct string **out)
{
	if (!out) return false;
	const char *name = mixer_get_name(index);
	if (!name) return false;
	if (*out)
		free_string(*out);
	*out = cstr_to_string(name);
	return true;
}

static bool kiwi_mixer_set_name(int index, struct string *name) { return name && mixer_set_name(index, name->text); }
static bool kiwi_mixer_default(int index, int *volume)
{
	if (!volume || index < 0 || (unsigned)index >= config.mixer_nr_channels) return false;
	*volume = config.mixer_volumes[index];
	return true;
}

uint8_t *kiwi_v12_quicksave_sounds(size_t *len_out)
{
	if (!len_out)
		return NULL;
	*len_out = 0;
	if (!kiwi_v12_active)
		return NULL;

	struct buffer w;
	buffer_init(&w, NULL, 0);
	buffer_write_int32(&w, 1); // version
	size_t count_pos = w.index;
	buffer_write_int32(&w, 0);

	int count = 0;
	for (int id = id_pool_get_first(&sounds); id >= 0; id = id_pool_get_next(&sounds, id)) {
		struct channel *ch = id_pool_get(&sounds, id);
		struct string *name = id_pool_get(&sound_names, id);
		if (!ch || !name || name->size <= 0)
			continue;
		buffer_write_int32(&w, id);
		buffer_write_int32(&w, (uint32_t)name->size);
		buffer_write_bytes(&w, (const uint8_t *)name->text, (size_t)name->size);
		buffer_write_int32(&w, channel_get_group(ch));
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

bool kiwi_v12_quickload_sounds(const uint8_t *data, size_t len)
{
	if (!kiwi_v12_active)
		return true;

	// Validate before mutating live sound channels
	if (data && len > 0) {
		struct buffer vr;
		buffer_init(&vr, (uint8_t *)data, len);
		if (buffer_remaining(&vr) < 8)
			return false;
		int32_t ver = buffer_read_int32(&vr);
		int32_t count = buffer_read_int32(&vr);
		if (ver != 1 || count < 0 || count > 4096)
			return false;
		for (int i = 0; i < count; i++) {
			if (buffer_remaining(&vr) < 8)
				return false;
			(void)buffer_read_int32(&vr);
			int32_t nlen = buffer_read_int32(&vr);
			if (nlen <= 0 || nlen > 4096 || buffer_remaining(&vr) < (size_t)nlen + 32)
				return false;
			buffer_skip(&vr, (size_t)nlen + 32);
		}
		if (buffer_remaining(&vr) != 0)
			return false;
	}

	// Stop all active SE effects and clear existing prepared sounds
	stop_effect(&system_effect);
	for (int i = id_pool_get_first(&effects); i >= 0; i = id_pool_get_next(&effects, i)) {
		struct effect *effect = id_pool_get(&effects, i);
		if (effect)
			stop_effect(effect);
	}
	for (int id = id_pool_get_first(&sounds); id >= 0; id = id_pool_get_next(&sounds, id)) {
		struct channel *ch = id_pool_release(&sounds, id);
		if (ch)
			channel_close(ch);
		struct string *old_name = id_pool_release(&sound_names, id);
		if (old_name)
			free_string(old_name);
	}

	if (!data || len == 0)
		return true;

	struct buffer r;
	buffer_init(&r, (uint8_t *)data, len);
	(void)buffer_read_int32(&r);
	int32_t count = buffer_read_int32(&r);
	for (int i = 0; i < count; i++) {
		int32_t id = buffer_read_int32(&r);
		int32_t nlen = buffer_read_int32(&r);
		struct string *name = make_string((const char *)buffer_data(&r), (size_t)nlen);
		buffer_skip(&r, (size_t)nlen);
		int32_t group = buffer_read_int32(&r);
		int32_t playing = buffer_read_int32(&r);
		int32_t paused = buffer_read_int32(&r);
		int32_t volume = buffer_read_int32(&r);
		int32_t loop_count = buffer_read_int32(&r);
		int32_t loop_start = buffer_read_int32(&r);
		int32_t loop_end = buffer_read_int32(&r);
		int32_t sample_pos = buffer_read_int32(&r);

		if (id >= 0 && kiwi_prepare(id, name, NULL, true)) {
			struct channel *ch = id_pool_get(&sounds, id);
			if (ch) {
				if (group >= 0)
					channel_set_group(ch, group);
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
		free_string(name);
	}
	return true;
}

struct static_library lib_KiwiSoundEngine_v12 = {
	.name = "KiwiSoundEngine",
	.functions = {
		HLL_EXPORT(_PreLink, kiwi_prelink), HLL_EXPORT(_ModuleInit, kiwi_init), HLL_EXPORT(_ModuleFini, kiwi_fini),
		HLL_EXPORT(SetGlobalFocus, mixer_set_global_focus),
		HLL_EXPORT(GetFreeSeID, kiwi_free_se), HLL_EXPORT(IsExistSeID, kiwi_exists_se),
		HLL_EXPORT(SetSeParam, kiwi_set_se), HLL_OVERLOAD(PlaySe, kiwi_resolve_play_se),
		HLL_EXPORT(StopSe, kiwi_stop_se), HLL_EXPORT(IsPlaySe, kiwi_playing_se),
		HLL_EXPORT(GetFreeID, kiwi_free), HLL_EXPORT(IsExistID, kiwi_exists),
		HLL_OVERLOAD(Prepare, kiwi_resolve_prepare), HLL_EXPORT(Unprepare, kiwi_unprepare),
		HLL_EXPORT(GetSoundFileName, kiwi_get_sound_file_name),
		HLL_EXPORT(Play, kiwi_play), HLL_EXPORT(Stop, kiwi_stop), HLL_EXPORT(IsPlay, kiwi_playing),
		HLL_EXPORT(SetLoopCount, kiwi_loop), HLL_EXPORT(GetLoopCount, kiwi_get_loop),
		HLL_EXPORT(Pause, kiwi_pause), HLL_EXPORT(Restart, kiwi_restart), HLL_EXPORT(IsPause, kiwi_paused),
		HLL_EXPORT(Fade, kiwi_fade), HLL_EXPORT(StopFade, kiwi_stop_fade), HLL_EXPORT(IsFade, kiwi_fading),
		HLL_EXPORT(Seek, kiwi_seek), HLL_EXPORT(GetPos, kiwi_position), HLL_EXPORT(GetLength, kiwi_length),
		HLL_EXPORT(GetGroupNum, kiwi_group), HLL_EXPORT(IsExistFile, kiwi_file_exists),
		HLL_EXPORT(GetLengthFromFile, kiwi_file_length), HLL_EXPORT(GetGroupNumFromFile, sound_group),
		HLL_EXPORT(GetGroupVolume, kiwi_group_volume), HLL_EXPORT(MillisecondsToSamples, kiwi_samples),
		HLL_EXPORT(GetMixerNumof, mixer_get_numof), HLL_EXPORT(GetMixerName, kiwi_mixer_name),
		HLL_EXPORT(GetMixerVolume, mixer_get_volume), HLL_EXPORT(GetMixerDefaultVolume, kiwi_mixer_default),
		HLL_EXPORT(GetMixerMute, mixer_get_mute), HLL_EXPORT(SetMixerName, kiwi_mixer_set_name),
		HLL_EXPORT(SetMixerVolume, mixer_set_volume), HLL_EXPORT(SetMixerMute, mixer_set_mute),
		{0}
	}
};
