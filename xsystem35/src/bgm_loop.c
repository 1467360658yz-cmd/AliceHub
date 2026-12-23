/*
 * bgm_loop.c: Inject BGI loop points into in-memory Ogg Vorbis / WAV BGM streams
 *
 * System 3.9 titles (e.g. MangaGamer's Rance 5D, which stores Ogg Vorbis in
 * *BA.ALD) keep their authoritative BGM loop points in the companion *.BGI
 * file rather than inside WAV "smpl" chunks or Vorbis LOOPSTART/LOOPEND tags.
 * Both SDL2_mixer (libvorbisfile / stb_vorbis / WAV) and SDL3_mixer natively
 * perform gapless, sample-accurate looping when those container metadata fields
 * are present and within stream bounds.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "config.h"
#include "bgm_loop.h"

#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static inline uint16_t read_le16(const uint8_t *p) {
	return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static inline uint32_t read_le32(const uint8_t *p) {
	return (uint32_t)p[0]
		| ((uint32_t)p[1] << 8)
		| ((uint32_t)p[2] << 16)
		| ((uint32_t)p[3] << 24);
}

static inline uint64_t read_le64(const uint8_t *p) {
	return (uint64_t)read_le32(p) | ((uint64_t)read_le32(p + 4) << 32);
}

static inline void write_le32(uint8_t *p, uint32_t v) {
	p[0] = (uint8_t)(v & 0xffu);
	p[1] = (uint8_t)((v >> 8) & 0xffu);
	p[2] = (uint8_t)((v >> 16) & 0xffu);
	p[3] = (uint8_t)((v >> 24) & 0xffu);
}

static inline void write_le64(uint8_t *p, uint64_t v) {
	write_le32(p, (uint32_t)(v & 0xffffffffu));
	write_le32(p + 4, (uint32_t)(v >> 32));
}

typedef struct {
	uint8_t *data;
	size_t len;
	size_t cap;
} byte_buf_t;

static void buf_free(byte_buf_t *b) {
	free(b->data);
	b->data = NULL;
	b->len = 0;
	b->cap = 0;
}

static bool buf_reserve(byte_buf_t *b, size_t extra) {
	if (extra > SIZE_MAX - b->len)
		return false;
	size_t need = b->len + extra;
	if (need <= b->cap)
		return true;
	size_t next = b->cap ? b->cap : 256;
	while (next < need) {
		if (next > SIZE_MAX / 2) {
			next = need;
			break;
		}
		next *= 2;
	}
	uint8_t *p = realloc(b->data, next);
	if (!p)
		return false;
	b->data = p;
	b->cap = next;
	return true;
}

static bool buf_append(byte_buf_t *b, const void *src, size_t n) {
	if (n == 0)
		return true;
	if (!buf_reserve(b, n))
		return false;
	memcpy(b->data + b->len, src, n);
	b->len += n;
	return true;
}

static bool buf_append_u8(byte_buf_t *b, uint8_t v) {
	return buf_append(b, &v, 1);
}

static bool buf_append_le32(byte_buf_t *b, uint32_t v) {
	uint8_t tmp[4];
	write_le32(tmp, v);
	return buf_append(b, tmp, 4);
}

/* --- Ogg CRC-32 (RFC 3533: unreflected polynomial 0x04C11DB7) --- */

static uint32_t ogg_crc32_byte(uint8_t b) {
	uint32_t r = (uint32_t)b << 24;
	for (int i = 0; i < 8; i++) {
		if (r & 0x80000000u)
			r = (r << 1) ^ 0x04c11db7u;
		else
			r <<= 1;
	}
	return r;
}

static uint32_t ogg_page_crc(const uint8_t *page, size_t len) {
	uint32_t crc = 0;
	for (size_t i = 0; i < len; i++) {
		uint8_t byte = (i >= 22 && i < 26) ? 0 : page[i];
		crc = (crc << 8) ^ ogg_crc32_byte((uint8_t)((crc >> 24) ^ byte));
	}
	return crc;
}

/* --- Ogg Vorbis loop comment injection --- */

typedef struct {
	size_t off;
	size_t total_len;
	size_t payload_off;
	size_t payload_len;
	uint8_t header_type;
	uint8_t nseg;
	uint32_t serial;
	uint32_t seq;
	int64_t granule;
} ogg_page_info_t;

static bool parse_ogg_page(const uint8_t *data, size_t size, size_t off, ogg_page_info_t *info) {
	if (off > size || size - off < 27)
		return false;
	const uint8_t *p = data + off;
	if (memcmp(p, "OggS", 4) != 0 || p[4] != 0)
		return false;
	uint8_t nseg = p[26];
	if (size - off - 27 < nseg)
		return false;
	size_t payload_len = 0;
	for (uint8_t i = 0; i < nseg; i++)
		payload_len += p[27 + i];
	size_t header_len = 27u + nseg;
	if (size - off - header_len < payload_len)
		return false;

	info->off = off;
	info->total_len = header_len + payload_len;
	info->payload_off = off + header_len;
	info->payload_len = payload_len;
	info->header_type = p[5];
	info->nseg = nseg;
	info->serial = read_le32(p + 14);
	info->seq = read_le32(p + 18);
	info->granule = (int64_t)read_le64(p + 6);
	return true;
}

typedef enum {
	LOOP_TAG_NONE = 0,
	LOOP_TAG_START,
	LOOP_TAG_END,
	LOOP_TAG_LENGTH,
	LOOP_TAG_COUNT,
} ogg_loop_tag_t;

static bool ascii_ieq(const char *a, size_t alen, const char *b) {
	size_t blen = strlen(b);
	if (alen != blen)
		return false;
	for (size_t i = 0; i < alen; i++) {
		if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i]))
			return false;
	}
	return true;
}

/* Matches LOOPSTART / LOOP_START / LOOP-START (and END / LENGTH / COUNT). */
static ogg_loop_tag_t classify_ogg_loop_tag(const uint8_t *comment, size_t len, const char **val_out, size_t *vlen_out) {
	const uint8_t *eq = memchr(comment, '=', len);
	if (!eq)
		return LOOP_TAG_NONE;
	size_t klen = (size_t)(eq - comment);
	if (klen < 7 || klen > 12)
		return LOOP_TAG_NONE;

	char norm[16];
	size_t nlen = 0;
	for (size_t i = 0; i < klen; i++) {
		char c = (char)comment[i];
		if (i == 4 && (c == '_' || c == '-'))
			continue;
		norm[nlen++] = c;
	}
	norm[nlen] = '\0';

	ogg_loop_tag_t tag = LOOP_TAG_NONE;
	if (ascii_ieq(norm, nlen, "LOOPSTART"))
		tag = LOOP_TAG_START;
	else if (ascii_ieq(norm, nlen, "LOOPEND"))
		tag = LOOP_TAG_END;
	else if (ascii_ieq(norm, nlen, "LOOPLENGTH"))
		tag = LOOP_TAG_LENGTH;
	else if (ascii_ieq(norm, nlen, "LOOPCOUNT"))
		tag = LOOP_TAG_COUNT;

	if (tag != LOOP_TAG_NONE) {
		*val_out = (const char *)(eq + 1);
		*vlen_out = len - klen - 1;
	}
	return tag;
}

static bool parse_nonneg_i64(const char *s, size_t len, int64_t *out) {
	if (len == 0 || len > 20)
		return false;
	int64_t val = 0;
	for (size_t i = 0; i < len; i++) {
		if (s[i] < '0' || s[i] > '9')
			return false;
		int d = s[i] - '0';
		if (val > (INT64_MAX - d) / 10)
			return false;
		val = val * 10 + d;
	}
	*out = val;
	return true;
}

typedef struct {
	uint8_t lacing;
	bool ends_packet;
	const uint8_t *data;
} ogg_seg_t;

static bool collect_packet_segs(const uint8_t *pkt, size_t len, ogg_seg_t **segs, size_t *count, size_t *cap) {
	size_t full_segs = len / 255;
	uint8_t rem = (uint8_t)(len % 255);
	size_t add = full_segs + 1;
	if (add > SIZE_MAX - *count)
		return false;
	size_t need = *count + add;
	if (need > *cap) {
		size_t next = *cap ? *cap : 32;
		while (next < need) {
			if (next > SIZE_MAX / 2) {
				next = need;
				break;
			}
			next *= 2;
		}
		ogg_seg_t *p = realloc(*segs, next * sizeof(*p));
		if (!p)
			return false;
		*segs = p;
		*cap = next;
	}
	const uint8_t *cur = pkt;
	for (size_t i = 0; i < full_segs; i++) {
		(*segs)[(*count)++] = (ogg_seg_t){ .lacing = 255, .ends_packet = false, .data = cur };
		cur += 255;
	}
	(*segs)[(*count)++] = (ogg_seg_t){ .lacing = rem, .ends_packet = true, .data = cur };
	return true;
}

static bool emit_ogg_header_pages(
	byte_buf_t *out,
	uint32_t serial,
	uint32_t *seq_inout,
	const uint8_t *pkt1,
	size_t pkt1_len,
	const uint8_t *pkt2,
	size_t pkt2_len)
{
	ogg_seg_t *segs = NULL;
	size_t seg_count = 0;
	size_t seg_cap = 0;
	if (!collect_packet_segs(pkt1, pkt1_len, &segs, &seg_count, &seg_cap) ||
	    !collect_packet_segs(pkt2, pkt2_len, &segs, &seg_count, &seg_cap)) {
		free(segs);
		return false;
	}

	bool ok = true;
	bool prev_continued = false;
	size_t idx = 0;
	while (idx < seg_count) {
		size_t chunk = seg_count - idx;
		if (chunk > 255)
			chunk = 255;

		bool ended_any = false;
		size_t payload_len = 0;
		for (size_t i = 0; i < chunk; i++) {
			payload_len += segs[idx + i].lacing;
			if (segs[idx + i].ends_packet)
				ended_any = true;
		}

		size_t page_start = out->len;
		uint8_t header[27];
		memcpy(header, "OggS", 4);
		header[4] = 0;
		header[5] = prev_continued ? 0x01 : 0x00;
		write_le64(header + 6, ended_any ? 0ULL : UINT64_MAX);
		write_le32(header + 14, serial);
		write_le32(header + 18, (*seq_inout)++);
		write_le32(header + 22, 0);
		header[26] = (uint8_t)chunk;

		if (!buf_reserve(out, 27 + chunk + payload_len) ||
		    !buf_append(out, header, 27)) {
			ok = false;
			break;
		}
		for (size_t i = 0; i < chunk; i++) {
			if (!buf_append_u8(out, segs[idx + i].lacing)) {
				ok = false;
				break;
			}
		}
		if (!ok)
			break;
		for (size_t i = 0; i < chunk; i++) {
			if (segs[idx + i].lacing > 0 &&
			    !buf_append(out, segs[idx + i].data, segs[idx + i].lacing)) {
				ok = false;
				break;
			}
		}
		if (!ok)
			break;

		uint32_t crc = ogg_page_crc(out->data + page_start, out->len - page_start);
		write_le32(out->data + page_start + 22, crc);

		prev_continued = !segs[idx + chunk - 1].ends_packet;
		idx += chunk;
	}

	free(segs);
	return ok;
}

static bool patch_ogg_vorbis(
	const uint8_t *data,
	size_t size,
	bool has_bgi,
	int64_t bgi_looptop,
	int64_t bgi_len,
	int loop_count,
	bgm_patched_t *out)
{
	if (loop_count == 1)
		return false;

	// Page 0: Vorbis identification header ("\x01vorbis").
	ogg_page_info_t page0;
	if (!parse_ogg_page(data, size, 0, &page0))
		return false;
	if ((page0.header_type & 0x02) == 0 || (page0.header_type & 0x01) != 0)
		return false;
	if (page0.payload_len < 30 || memcmp(data + page0.payload_off, "\x01vorbis", 7) != 0)
		return false;

	uint32_t serial = page0.serial;
	size_t off = page0.total_len;

	// Reassemble packet #1 (VorbisComment) and packet #2 (VorbisSetup).
	byte_buf_t pkt[2] = { {0}, {0} };
	int cur_pkt = 0;
	size_t audio_start_off = 0;
	uint32_t first_audio_seq = 0;
	bool header_ok = false;

	while (off < size && cur_pkt < 2) {
		ogg_page_info_t pg;
		if (!parse_ogg_page(data, size, off, &pg))
			break;
		if (pg.serial != serial || (pg.header_type & 0x02) != 0)
			break;

		size_t p_off = pg.payload_off;
		bool clean_boundary = true;
		for (uint8_t s = 0; s < pg.nseg; s++) {
			uint8_t lacing = data[pg.off + 27 + s];
			if (cur_pkt >= 2) {
				// Non-standard stream mixed audio onto the setup header page.
				clean_boundary = false;
				break;
			}
			if (lacing > 0 && !buf_append(&pkt[cur_pkt], data + p_off, lacing)) {
				clean_boundary = false;
				break;
			}
			p_off += lacing;
			if (lacing < 255)
				cur_pkt++;
		}
		off += pg.total_len;
		if (!clean_boundary)
			break;
		if (cur_pkt == 2) {
			audio_start_off = off;
			header_ok = true;
			break;
		}
	}

	if (!header_ok ||
	    pkt[0].len < 7 || memcmp(pkt[0].data, "\x03vorbis", 7) != 0 ||
	    pkt[1].len < 7 || memcmp(pkt[1].data, "\x05vorbis", 7) != 0) {
		buf_free(&pkt[0]);
		buf_free(&pkt[1]);
		return false;
	}

	// Walk remaining audio pages to determine full PCM length (last granule_pos)
	// and ensure single logical bitstream (no chained Ogg streams).
	int64_t full_length = -1;
	size_t eos_end = audio_start_off;
	bool saw_audio_page = false;
	bool stream_valid = true;
	size_t scan = audio_start_off;
	while (scan < size) {
		ogg_page_info_t pg;
		if (!parse_ogg_page(data, size, scan, &pg)) {
			// Allow trailing zero/ALD padding after EOS page.
			if (eos_end > audio_start_off)
				break;
			stream_valid = false;
			break;
		}
		if (pg.serial != serial || (pg.header_type & 0x02) != 0) {
			// Chained multi-stream Ogg: leave untouched.
			stream_valid = false;
			break;
		}
		if (!saw_audio_page) {
			first_audio_seq = pg.seq;
			saw_audio_page = true;
		}
		if (pg.granule > 0)
			full_length = pg.granule;
		scan += pg.total_len;
		eos_end = scan;
		if (pg.header_type & 0x04) {
			// Check there is no chained OggS immediately following EOS.
			if (size - scan >= 4 && memcmp(data + scan, "OggS", 4) == 0)
				stream_valid = false;
			break;
		}
	}

	if (!stream_valid || !saw_audio_page || full_length <= 0) {
		buf_free(&pkt[0]);
		buf_free(&pkt[1]);
		return false;
	}

	// Parse existing VorbisComment packet.
	const uint8_t *c = pkt[0].data;
	size_t clen = pkt[0].len;
	size_t pos = 7;
	if (clen - pos < 4) {
		buf_free(&pkt[0]);
		buf_free(&pkt[1]);
		return false;
	}
	uint32_t vendor_len = read_le32(c + pos);
	pos += 4;
	if (vendor_len > clen - pos) {
		buf_free(&pkt[0]);
		buf_free(&pkt[1]);
		return false;
	}
	const uint8_t *vendor_ptr = c + pos;
	pos += vendor_len;
	if (clen - pos < 4) {
		buf_free(&pkt[0]);
		buf_free(&pkt[1]);
		return false;
	}
	uint32_t num_comments = read_le32(c + pos);
	pos += 4;
	if (num_comments > (clen - pos) / 4) {
		buf_free(&pkt[0]);
		buf_free(&pkt[1]);
		return false;
	}

	size_t comments_start = pos;
	bool existing_has_any_loop = false;
	bool existing_has_unparsed_loop = false;
	bool existing_has_start = false;
	bool existing_has_end = false;
	bool existing_has_len = false;
	bool existing_last_is_len = false;
	int64_t existing_start = 0;
	int64_t existing_end = 0;
	int64_t existing_len = 0;
	uint32_t kept_comments = 0;

	for (uint32_t i = 0; i < num_comments; i++) {
		if (clen - pos < 4) {
			buf_free(&pkt[0]);
			buf_free(&pkt[1]);
			return false;
		}
		uint32_t item_len = read_le32(c + pos);
		pos += 4;
		if (item_len > clen - pos) {
			buf_free(&pkt[0]);
			buf_free(&pkt[1]);
			return false;
		}
		const char *val = NULL;
		size_t vlen = 0;
		ogg_loop_tag_t tag = classify_ogg_loop_tag(c + pos, item_len, &val, &vlen);
		if (tag != LOOP_TAG_NONE) {
			existing_has_any_loop = true;
			int64_t parsed = 0;
			if (parse_nonneg_i64(val, vlen, &parsed)) {
				if (tag == LOOP_TAG_START) {
					existing_has_start = true;
					existing_start = parsed;
				} else if (tag == LOOP_TAG_END) {
					existing_has_end = true;
					existing_end = parsed;
					existing_last_is_len = false;
				} else if (tag == LOOP_TAG_LENGTH) {
					existing_has_len = true;
					existing_len = parsed;
					existing_last_is_len = true;
				}
			} else if (tag != LOOP_TAG_COUNT) {
				existing_has_unparsed_loop = true;
			}
		} else {
			kept_comments++;
		}
		pos += item_len;
	}

	// Vorbis comment framing bit must be set.
	if (pos >= clen || (c[pos] & 1) == 0) {
		buf_free(&pkt[0]);
		buf_free(&pkt[1]);
		return false;
	}
	size_t trailing_off = pos;
	size_t trailing_len = clen - pos;

	// Resolve target (loop_start, loop_end).
	bool should_patch = false;
	int64_t loop_start = 0;
	int64_t loop_end = 0;

	if (has_bgi) {
		if (bgi_looptop >= 0 && bgi_looptop < full_length) {
			if (bgi_len > bgi_looptop) {
				loop_start = bgi_looptop;
				loop_end = (bgi_len <= full_length) ? bgi_len : full_length;
				should_patch = true;
			} else if (bgi_len <= 0 && bgi_looptop > 0) {
				loop_start = bgi_looptop;
				loop_end = full_length;
				should_patch = true;
			}
		}
		// If BGI requests a full-file loop (0..full_length) and no conflicting
		// embedded loop tags exist, SDL_mixer already loops 0..EOF natively.
		if (should_patch && loop_start == 0 && loop_end == full_length && !existing_has_any_loop)
			should_patch = false;
	}

	if (!should_patch && !existing_has_unparsed_loop &&
	    existing_has_start && existing_start >= 0 && existing_start < full_length) {
		int64_t resolved_end = 0;
		if (existing_last_is_len && existing_has_len) {
			resolved_end = (existing_len <= INT64_MAX - existing_start)
				? (existing_start + existing_len) : (full_length + 1);
		} else if (existing_has_end) {
			resolved_end = existing_end;
		}
		// Repair missing or past-EOF LOOPEND/LOOPLENGTH that SDL_mixer would reject.
		if (resolved_end <= existing_start || resolved_end > full_length) {
			loop_start = existing_start;
			loop_end = full_length;
			should_patch = true;
		}
	}

	if (!should_patch || loop_start < 0 || loop_end <= loop_start || loop_end > full_length) {
		buf_free(&pkt[0]);
		buf_free(&pkt[1]);
		return false;
	}

	// Build rewritten VorbisComment packet #1.
	char tag_start[48];
	char tag_end[48];
	char tag_count[48];
	int tag_start_len = snprintf(tag_start, sizeof(tag_start), "LOOPSTART=%lld", (long long)loop_start);
	int tag_end_len = snprintf(tag_end, sizeof(tag_end), "LOOPEND=%lld", (long long)loop_end);
	bool emit_loop_count = false;
	int tag_count_len = 0;
#if defined(XSYSTEM35_SDL_VERSION) && XSYSTEM35_SDL_VERSION == 3
	if (loop_count > 1) {
		tag_count_len = snprintf(tag_count, sizeof(tag_count), "LOOPCOUNT=%d", loop_count);
		emit_loop_count = (tag_count_len > 0);
	}
#endif
	if (tag_start_len <= 0 || tag_end_len <= 0) {
		buf_free(&pkt[0]);
		buf_free(&pkt[1]);
		return false;
	}

	byte_buf_t new_pkt1 = {0};
	uint32_t new_comment_count = kept_comments + 2u + (emit_loop_count ? 1u : 0u);
	bool ok = buf_append(&new_pkt1, "\x03vorbis", 7)
		&& buf_append_le32(&new_pkt1, vendor_len)
		&& buf_append(&new_pkt1, vendor_ptr, vendor_len)
		&& buf_append_le32(&new_pkt1, new_comment_count);

	pos = comments_start;
	for (uint32_t i = 0; ok && i < num_comments; i++) {
		uint32_t item_len = read_le32(c + pos);
		pos += 4;
		const char *val = NULL;
		size_t vlen = 0;
		if (classify_ogg_loop_tag(c + pos, item_len, &val, &vlen) == LOOP_TAG_NONE) {
			ok = buf_append_le32(&new_pkt1, item_len)
				&& buf_append(&new_pkt1, c + pos, item_len);
		}
		pos += item_len;
	}

	ok = ok
		&& buf_append_le32(&new_pkt1, (uint32_t)tag_start_len)
		&& buf_append(&new_pkt1, tag_start, (size_t)tag_start_len)
		&& buf_append_le32(&new_pkt1, (uint32_t)tag_end_len)
		&& buf_append(&new_pkt1, tag_end, (size_t)tag_end_len);
	if (ok && emit_loop_count) {
		ok = buf_append_le32(&new_pkt1, (uint32_t)tag_count_len)
			&& buf_append(&new_pkt1, tag_count, (size_t)tag_count_len);
	}
	ok = ok && buf_append(&new_pkt1, c + trailing_off, trailing_len);

	if (!ok) {
		buf_free(&new_pkt1);
		buf_free(&pkt[0]);
		buf_free(&pkt[1]);
		return false;
	}

	// Reassemble complete Ogg stream: Page 0 + rewritten header pages + audio pages.
	byte_buf_t result = {0};
	uint32_t next_seq = page0.seq + 1;
	ok = buf_reserve(&result, size + 128)
		&& buf_append(&result, data, page0.total_len)
		&& emit_ogg_header_pages(&result, serial, &next_seq, new_pkt1.data, new_pkt1.len, pkt[1].data, pkt[1].len);

	buf_free(&new_pkt1);
	buf_free(&pkt[0]);
	buf_free(&pkt[1]);

	if (!ok) {
		buf_free(&result);
		return false;
	}

	if (next_seq == first_audio_seq) {
		// Header page count unchanged: audio tail can be copied verbatim!
		ok = buf_append(&result, data + audio_start_off, size - audio_start_off);
	} else {
		// Header page count changed: renumber audio pages and update Ogg CRCs.
		size_t cur = audio_start_off;
		while (ok && cur < eos_end) {
			ogg_page_info_t pg;
			if (!parse_ogg_page(data, eos_end, cur, &pg)) {
				ok = false;
				break;
			}
			size_t dst_off = result.len;
			ok = buf_append(&result, data + cur, pg.total_len);
			if (!ok)
				break;
			write_le32(result.data + dst_off + 18, next_seq++);
			write_le32(result.data + dst_off + 22, 0);
			uint32_t crc = ogg_page_crc(result.data + dst_off, pg.total_len);
			write_le32(result.data + dst_off + 22, crc);
			cur += pg.total_len;
		}
		if (ok && eos_end < size)
			ok = buf_append(&result, data + eos_end, size - eos_end);
	}

	if (!ok) {
		buf_free(&result);
		return false;
	}

	out->data = result.data;
	out->size = result.len;
	out->loop_embedded = emit_loop_count;
	return true;
}

/* --- WAV "smpl" chunk injection & repair --- */

static bool wav_encoding_is_sample_indexed(uint16_t encoding, uint16_t bits) {
	switch (encoding) {
	case 1: // PCM
		return bits == 8 || bits == 16 || bits == 24 || bits == 32;
	case 3: // IEEE float
		return bits == 32 || bits == 64;
	case 6: // A-law
	case 7: // mu-law
		return bits == 8;
	default:
		return false;
	}
}

static bool patch_wav_smpl(
	const uint8_t *data,
	size_t size,
	bool has_bgi,
	int64_t bgi_looptop,
	int64_t bgi_len,
	int loop_count,
	bgm_patched_t *out)
{
	if (loop_count == 1)
		return false;
	if (size < 44 || memcmp(data, "RIFF", 4) != 0 || memcmp(data + 8, "WAVE", 4) != 0)
		return false;

	bool found_fmt = false;
	bool found_data = false;
	uint32_t bytes_per_frame = 0;
	int64_t total_frames = 0;

	bool has_smpl = false;
	bool smpl_has_forward = false;
	uint32_t smpl_loop_count_field = 0;
	uint32_t smpl_start = 0;
	uint32_t smpl_end = 0;
	uint32_t smpl_play_count = 0;

	uint32_t riff_len = read_le32(data + 4);
	size_t parse_limit = (riff_len >= 4 && (size_t)riff_len <= size - 8)
		? (8u + (size_t)riff_len) : size;

	size_t off = 12;
	size_t valid_end = 12;
	while (parse_limit - off >= 8) {
		uint32_t chunk_len = read_le32(data + off + 4);
		if (chunk_len == 0 && memcmp(data + off, "\0\0\0\0", 4) == 0)
			break;
		if (chunk_len > parse_limit - off - 8)
			return false;

		const uint8_t *payload = data + off + 8;
		if (memcmp(data + off, "fmt ", 4) == 0 && chunk_len >= 16) {
			uint16_t encoding = read_le16(payload + 0);
			uint16_t channels = read_le16(payload + 2);
			uint16_t bits = read_le16(payload + 14);
			if (encoding == 0xfffe && chunk_len >= 40)
				encoding = (uint16_t)read_le32(payload + 24);
			if (channels > 0 && wav_encoding_is_sample_indexed(encoding, bits)) {
				bytes_per_frame = (uint32_t)channels * (uint32_t)(bits / 8);
				found_fmt = (bytes_per_frame > 0);
			}
		} else if (memcmp(data + off, "data", 4) == 0) {
			found_data = true;
			if (found_fmt && bytes_per_frame > 0)
				total_frames = (int64_t)(chunk_len / bytes_per_frame);
		} else if (memcmp(data + off, "smpl", 4) == 0) {
			has_smpl = true;
			if (chunk_len >= 60) {
				uint32_t nloops = read_le32(payload + 28);
				smpl_loop_count_field = nloops;
				for (uint32_t i = 0; i < nloops; i++) {
					size_t loff = 36u + (size_t)i * 24u;
					if (loff + 24u > chunk_len)
						break;
					if (read_le32(payload + loff + 4) == 0) { // LOOP_TYPE_FORWARD
						smpl_has_forward = true;
						smpl_start = read_le32(payload + loff + 8);
						smpl_end = read_le32(payload + loff + 12);
						smpl_play_count = read_le32(payload + loff + 20);
						break;
					}
				}
			}
		}

		size_t step = 8u + (size_t)chunk_len;
		if ((chunk_len & 1u) != 0 && parse_limit - off > step)
			step += 1;
		off += step;
		valid_end = off;
	}

	// Recompute total_frames if "data" appeared before "fmt ".
	if (found_fmt && found_data && total_frames == 0 && bytes_per_frame > 0) {
		size_t scan = 12;
		while (valid_end - scan >= 8) {
			uint32_t chunk_len = read_le32(data + scan + 4);
			if (chunk_len == 0 && memcmp(data + scan, "\0\0\0\0", 4) == 0)
				break;
			if (chunk_len > valid_end - scan - 8)
				break;
			if (memcmp(data + scan, "data", 4) == 0) {
				total_frames = (int64_t)(chunk_len / bytes_per_frame);
				break;
			}
			size_t step = 8u + (size_t)chunk_len;
			if ((chunk_len & 1u) != 0 && valid_end - scan > step)
				step += 1;
			scan += step;
		}
	}

	if (!found_fmt || !found_data || total_frames <= 1 || total_frames > (int64_t)UINT32_MAX)
		return false;

	bool should_patch = false;
	uint32_t target_start = 0;
	uint32_t target_end_inclusive = 0;
	uint32_t target_play_count = (loop_count <= 0) ? 0u : (uint32_t)loop_count;

	if (has_bgi) {
		int64_t loop_start = bgi_looptop;
		int64_t loop_end = 0;
		if (loop_start >= 0 && loop_start < total_frames) {
			if (bgi_len > loop_start) {
				loop_end = (bgi_len <= total_frames) ? bgi_len : total_frames;
			} else if (bgi_len <= 0 && loop_start > 0) {
				loop_end = total_frames;
			}
		}
		if (loop_end > loop_start && loop_end <= total_frames) {
			target_start = (uint32_t)loop_start;
			target_end_inclusive = (uint32_t)(loop_end - 1);
			// If no smpl exists and BGI specifies full-file loop 0..EOF, SDL_mixer already loops 0..EOF.
			if (!has_smpl && target_start == 0 && target_end_inclusive == (uint32_t)(total_frames - 1)) {
				should_patch = false;
			} else if (has_smpl && smpl_has_forward && smpl_loop_count_field == 1 &&
			           smpl_start == target_start && smpl_end == target_end_inclusive &&
			           smpl_play_count == target_play_count) {
				out->loop_embedded = (target_play_count > 0);
				should_patch = false;
			} else {
				should_patch = true;
			}
		}
	} else if (has_smpl && smpl_has_forward &&
	           (int64_t)smpl_end >= total_frames &&
	           (int64_t)smpl_start < total_frames - 1) {
		// Repair out-of-bounds smpl end that makes SDL2_mixer miss the loop point,
		// while preserving the caller-requested repeat count.
		target_start = smpl_start;
		target_end_inclusive = (uint32_t)(total_frames - 1);
		should_patch = true;
	}

	if (!should_patch)
		return false;

	byte_buf_t result = {0};
	if (!buf_reserve(&result, valid_end + 68) || !buf_append(&result, data, 12)) {
		buf_free(&result);
		return false;
	}

	size_t scan = 12;
	while (valid_end - scan >= 8) {
		uint32_t chunk_len = read_le32(data + scan + 4);
		if (chunk_len == 0 && memcmp(data + scan, "\0\0\0\0", 4) == 0)
			break;
		if (chunk_len > valid_end - scan - 8)
			break;
		size_t copy_len = 8u + (size_t)chunk_len;
		bool has_pad = (chunk_len & 1u) != 0;
		size_t step = copy_len + (has_pad && valid_end - scan > copy_len ? 1u : 0u);

		// Skip existing "smpl" chunks (replaced below) and zero-length ancillary chunks
		// (SDL_mixer treats chunk_length == 0 as end-of-chunks).
		if (chunk_len > 0 && memcmp(data + scan, "smpl", 4) != 0) {
			if (!buf_append(&result, data + scan, copy_len) ||
			    (has_pad && !buf_append_u8(&result, 0))) {
				buf_free(&result);
				return false;
			}
		}
		scan += step;
	}

	// Append canonical 68-byte "smpl" chunk (36-byte header + 24-byte loop entry).
	uint8_t smpl[68];
	memset(smpl, 0, sizeof(smpl));
	memcpy(smpl + 0, "smpl", 4);
	write_le32(smpl + 4, 60);
	write_le32(smpl + 36, 1); // sample_loops = 1
	write_le32(smpl + 48, 0); // LOOP_TYPE_FORWARD
	write_le32(smpl + 52, target_start);
	write_le32(smpl + 56, target_end_inclusive);
	write_le32(smpl + 64, target_play_count);

	if (!buf_append(&result, smpl, sizeof(smpl)) || result.len - 8 > UINT32_MAX) {
		buf_free(&result);
		return false;
	}

	write_le32(result.data + 4, (uint32_t)(result.len - 8));
	out->data = result.data;
	out->size = result.len;
	out->loop_embedded = (target_play_count > 0);
	return true;
}

bool bgm_apply_loop_points(
	const uint8_t *data,
	size_t size,
	bool has_bgi,
	int64_t bgi_looptop,
	int64_t bgi_len,
	int loop_count,
	bgm_patched_t *out)
{
	if (!out)
		return false;
	out->data = NULL;
	out->size = 0;
	out->loop_embedded = false;

	if (!data || size < 27)
		return false;

	if (memcmp(data, "OggS", 4) == 0)
		return patch_ogg_vorbis(data, size, has_bgi, bgi_looptop, bgi_len, loop_count, out);

	if (memcmp(data, "RIFF", 4) == 0)
		return patch_wav_smpl(data, size, has_bgi, bgi_looptop, bgi_len, loop_count, out);

	return false;
}
