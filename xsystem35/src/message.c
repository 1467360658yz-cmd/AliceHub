/*
 * message.c  文字列表示関係
 *
 * Copyright (C) 1997-1998 Masaki Chikama (Wren) <chikama@kasumi.ipl.mech.nagoya-u.ac.jp>
 *               1998-                           <masaki-c@is.aist-nara.ac.jp>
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
 *
*/
/* $Id: message.c,v 1.29 2003/01/25 01:34:50 chikama Exp $ */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "portab.h"
#include "windowframe.h"
#include "xsystem35.h"
#include "message.h"
#include "variable.h"
#include "input.h"
#include "msgskip.h"
#include "ags.h"
#include "font.h"
#include "nact.h"
#include "texthook.h"
#include "utfsjis.h"
#ifdef __ANDROID__
#include "event.h"
#include "gfx.h"
#include "gfx_video.h"
#include "scenario.h"
#include "hankaku.h"
#endif

/* Private Variables */
/* 現在使用中のメッセージWindow情報 */
// static Bcom_WindowInfo winInfo = {8,311,616,80,0};
/* Window枠の種類 */
static int frameType;
static int frameDot;
/* 現在の文字表示位置 */
static SDL_Point msgcur;
static bool nextLineIsAfterKaigyou = false;
#if ALICEHUB_S35_HAS_TRANSLATE
static bool s35_in_utf8_wrap_page = false;
#endif

/* Private Methods */
static void drawLineFrame(Bcom_WindowInfo *info);
static void copyMsgToStrVar(const char *m);
static void msgget_at_r();
static void msgget_at_a();

#ifdef __ANDROID__
static int s35_last_prefetch_page = -1;
static int s35_last_prefetch_addr = -1;
static Uint32 s35_last_prefetch_ticks = 0;
static int s35_paras_since_prefetch = 0;
static int s35_last_ain_prefetch_start = -1;
static Uint32 s35_last_ain_prefetch_ticks = 0;

static char *s35_normalize_to_utf8(const char *raw_src, CharacterEncoding token_enc, int hankaku_mode) {
	char *converted = NULL;
	const char *encoded_src = raw_src;
	if (token_enc != nact->encoding) {
		const char *conv_in = raw_src;
		uint8_t *zen_tmp = NULL;
		if (token_enc == SHIFT_JIS && hankaku_mode == 0) {
			zen_tmp = han2zen((const uint8_t *)raw_src, SHIFT_JIS);
			if (zen_tmp)
				conv_in = (const char *)zen_tmp;
		}
		converted = codeconv(nact->encoding, token_enc, conv_in);
		if (zen_tmp && (const char *)zen_tmp != raw_src)
			free(zen_tmp);
		if (converted)
			encoded_src = converted;
	}

	const char *norm_msg = encoded_src;
	uint8_t *norm_alloc = NULL;
	if (hankaku_mode == 0) {
		norm_alloc = han2zen((const uint8_t *)encoded_src, nact->encoding);
		if (norm_alloc)
			norm_msg = (const char *)norm_alloc;
	} else if (hankaku_mode == 1) {
		norm_alloc = zen2han((const uint8_t *)encoded_src, nact->encoding);
		if (norm_alloc)
			norm_msg = (const char *)norm_alloc;
	}

	char *utf = toUTF8(norm_msg);
	if (norm_alloc && (const char *)norm_alloc != encoded_src)
		free(norm_alloc);
	free(converted);
	return utf;
}

void msg_prefetchAinMessages(int start_idx) {
	if (!texthook_android_is_prefetch_enabled() || msgskip_isSkipping())
		return;
	if (!nact->ain.msg || start_idx < 0 || start_idx >= nact->ain.msgnum)
		return;

	Uint32 now_ticks = SDL_GetTicks();
	if (start_idx == s35_last_ain_prefetch_start &&
	    (Uint32)(now_ticks - s35_last_ain_prefetch_ticks) < 3000U) {
		return;
	}

	enum { S35_MAX_PREFETCH = 32 };
	char *utfs[S35_MAX_PREFETCH];
	size_t lens[S35_MAX_PREFETCH];
	int count = 0;
	size_t total = 0;
	int hankaku_mode = sys_getHankakuMode();

	for (int i = start_idx; i < nact->ain.msgnum && i < start_idx + 64 && count < S35_MAX_PREFETCH; i++) {
		const char *raw = nact->ain.msg[i];
		if (!raw || !raw[0])
			continue;
		char *utf = s35_normalize_to_utf8(raw, nact->encoding, hankaku_mode);
		if (!utf)
			continue;
		size_t ulen = strlen(utf);
		if (ulen == 0 || ulen > 1500) {
			free(utf);
			continue;
		}
		utfs[count] = utf;
		lens[count] = ulen;
		total += ulen + (count > 0 ? 1 : 0);
		count++;
	}

	if (count == 0 || total == 0) {
		for (int i = 0; i < count; i++)
			free(utfs[i]);
		return;
	}

	char *payload = (char *)malloc(total);
	if (payload) {
		size_t off = 0;
		for (int i = 0; i < count; i++) {
			if (i > 0)
				payload[off++] = (char)0x1e;
			memcpy(payload + off, utfs[i], lens[i]);
			off += lens[i];
		}
		s35_last_ain_prefetch_start = start_idx;
		s35_last_ain_prefetch_ticks = now_ticks;
		texthook_android_prefetch_batch(payload, off, false);
		free(payload);
	}
	for (int i = 0; i < count; i++)
		free(utfs[i]);
}

static bool s35_is_prefetch_boundary_byte(uint8_t b) {
	return b == 'A' || b == 'R' || b == 'F' || b == ':' || b == '}' || b == '{' ||
	       b == ']' || b == '\'' || b == '"' || b == ')' || b == ',' || b == ';' ||
	       b == '$' || b == 0x7f || b == 0x00 || b == '\n' || b == '\r';
}

static bool s35_is_valid_sjis_pair(uint8_t b1, uint8_t b2) {
	bool lead = (b1 >= 0x81 && b1 <= 0x9f) || (b1 >= 0xe0 && b1 <= 0xef);
	bool trail = (b2 >= 0x40 && b2 <= 0x7e) || (b2 >= 0x80 && b2 <= 0xfc);
	return lead && trail;
}

enum {
	S35_MAX_PREFETCH = 32,
	S35_PARA_MAX_LINES = 16,
	S35_PARA_MAX_UTF8_BYTES = 1500,
	S35_ASYNC_FAST_JOIN_MS = 75U,
	S35_ASYNC_SWAP_TIMEOUT_MS = 35000U
};

static bool s35_try_read_simple_cali_const(const uint8_t *sco, int pos, int limit,
                                           int *out_val, int *out_next_pos) {
	if (pos >= limit)
		return false;
	uint8_t c0 = sco[pos];
	if (c0 >= 0x40 && c0 <= 0x73) {
		if (pos + 1 < limit && sco[pos + 1] == 0x7f) {
			*out_val = (int)(c0 & 0x3f);
			*out_next_pos = pos + 2;
			return true;
		}
	} else if (c0 <= 0x3f) {
		if (pos + 2 < limit && sco[pos + 2] == 0x7f) {
			uint8_t c1 = sco[pos + 1];
			if (!(c0 == 0 && c1 <= 0x33)) {
				*out_val = ((int)(c0 & 0x3f) << 8) | (int)c1;
				*out_next_pos = pos + 3;
				return true;
			}
		}
	}
	return false;
}

static int s35_scan_sco_segment(int start_pos, int limit, int page_size, int min_mb_chars,
                                int hankaku_mode, char **out_utf, int *out_next_pos,
                                int *out_mb_chars) {
	CharacterEncoding token_enc = cjk_detect_sco_message_encoding(
		nact->encoding, sl_sco, start_pos, page_size);
	char raw_buf[1028];
	size_t raw_len = 0;
	int pos = start_pos;
	int multibyte_chars = 0;
	bool valid = true;

	while (pos < limit) {
		uint8_t b = sl_sco[pos];
		if (b == 'X' && token_enc == nact->encoding) {
			// Inline string-variable interpolation (e.g. hero name `X 1:` in Oudou Yuusha)
			// stays part of the surrounding dialogue paragraph at runtime; expand it here so
			// lookahead keys match the exact runtime string.
			int var_no = 0;
			int after_x = pos;
			if (s35_try_read_simple_cali_const(sl_sco, pos + 1, limit, &var_no, &after_x) &&
			    var_no >= 1 && var_no <= svar_maxindex()) {
				const char *sv = svar_get(var_no);
				size_t sv_len = sv ? strlen(sv) : 0;
				if (sv_len > 0 && raw_len + sv_len <= 1024) {
					memcpy(raw_buf + raw_len, sv, sv_len);
					raw_len += sv_len;
					multibyte_chars++;
					pos = after_x;
					continue;
				}
			}
			break;
		}
		if (!(b == 0x20 || b >= 0x80))
			break;
		if (b == 0x20) {
			if (raw_len + 1 > 1024) {
				valid = false;
				break;
			}
			raw_buf[raw_len++] = ' ';
			pos++;
			continue;
		}
		if (token_enc == UTF8) {
			size_t clen = 0;
			if ((b & 0xe0) == 0xc0 && pos + 1 < limit && (sl_sco[pos + 1] & 0xc0) == 0x80) {
				clen = 2;
			} else if ((b & 0xf0) == 0xe0 && pos + 2 < limit &&
			           (sl_sco[pos + 1] & 0xc0) == 0x80 && (sl_sco[pos + 2] & 0xc0) == 0x80) {
				clen = 3;
			} else if ((b & 0xf8) == 0xf0 && pos + 3 < limit &&
			           (sl_sco[pos + 1] & 0xc0) == 0x80 && (sl_sco[pos + 2] & 0xc0) == 0x80 &&
			           (sl_sco[pos + 3] & 0xc0) == 0x80) {
				clen = 4;
			} else {
				valid = false;
				pos++;
				break;
			}
			if (raw_len + clen > 1024) {
				valid = false;
				break;
			}
			memcpy(raw_buf + raw_len, sl_sco + pos, clen);
			raw_len += clen;
			pos += (int)clen;
			multibyte_chars++;
		} else if (token_enc == GBK) {
			if (b >= 0x81 && b <= 0xfe && pos + 1 < limit &&
			    sl_sco[pos + 1] >= 0x40 && sl_sco[pos + 1] <= 0xfe && sl_sco[pos + 1] != 0x7f) {
				if (raw_len + 2 > 1024) {
					valid = false;
					break;
				}
				raw_buf[raw_len++] = (char)b;
				raw_buf[raw_len++] = (char)sl_sco[pos + 1];
				pos += 2;
				multibyte_chars++;
			} else {
				valid = false;
				pos++;
				break;
			}
		} else {
			// Shift-JIS
			if (b >= 0xa1 && b <= 0xdf) {
				if (raw_len + 1 > 1024) {
					valid = false;
					break;
				}
				raw_buf[raw_len++] = (char)b;
				pos++;
				multibyte_chars++;
			} else if (pos + 1 < limit && s35_is_valid_sjis_pair(b, sl_sco[pos + 1])) {
				if (raw_len + 2 > 1024) {
					valid = false;
					break;
				}
				raw_buf[raw_len++] = (char)b;
				raw_buf[raw_len++] = (char)sl_sco[pos + 1];
				pos += 2;
				multibyte_chars++;
			} else {
				valid = false;
				pos++;
				break;
			}
		}
	}

	*out_next_pos = pos;
	if (out_mb_chars)
		*out_mb_chars = multibyte_chars;
	size_t min_bytes = (min_mb_chars <= 1) ? 2 : 4;
	if (!valid || raw_len < min_bytes || raw_len > 1024 || multibyte_chars < min_mb_chars)
		return 0;
	if (pos < page_size && sl_sco[pos] >= 0x80)
		return 0;

	raw_buf[raw_len] = '\0';

	char *utf = s35_normalize_to_utf8(raw_buf, token_enc, hankaku_mode);
	if (!utf)
		return 0;
	size_t ulen = strlen(utf);
	if (ulen == 0 || ulen > S35_PARA_MAX_UTF8_BYTES) {
		free(utf);
		return 0;
	}
	*out_utf = utf;
	return 1;
}

static void s35_prefetch_upcoming_messages_ex(bool force) {
	if (!texthook_android_is_prefetch_enabled() || msgskip_isSkipping() || !sl_sco)
		return;
	Uint32 now_ticks = SDL_GetTicks();
	// System 3.9 AIN games already prefetch exact upcoming messages via msg_prefetchAinMessages().
	if (nact->ain.msg && nact->ain.msgnum > 0 &&
	    s35_last_ain_prefetch_start >= 0 &&
	    (Uint32)(now_ticks - s35_last_ain_prefetch_ticks) < 250U) {
		return;
	}
	int cur_page = sl_getPage();
	int cur_idx = sl_getIndex();
	int page_size = sl_getPageSize();
	if (cur_idx < 0 || cur_idx >= page_size)
		return;

	if (cur_page == s35_last_prefetch_page) {
		if (cur_idx == s35_last_prefetch_addr &&
		    (Uint32)(now_ticks - s35_last_prefetch_ticks) < 3000U) {
			return;
		}
		// Skip redundant 12 KiB SCO scans on SDLThread for adjacent paragraphs when the
		// previous lookahead window already covers well ahead of the cursor.
		if (!force && cur_idx > s35_last_prefetch_addr &&
		    (cur_idx - s35_last_prefetch_addr) < 2048 &&
		    s35_paras_since_prefetch < 4 &&
		    (Uint32)(now_ticks - s35_last_prefetch_ticks) < 3000U) {
			return;
		}
	}

	char *utfs[S35_MAX_PREFETCH];
	size_t lens[S35_MAX_PREFETCH];
	int count = 0;
	size_t total = 0;

	int limit = cur_idx + 12288;
	if (limit > page_size)
		limit = page_size;
	int pos = cur_idx;
	int hankaku_mode = sys_getHankakuMode();
	bool coalesce_r = !(nact->ain.msg && nact->ain.msgnum > 0);

	while (pos < limit && count < S35_MAX_PREFETCH) {
		uint8_t c0 = sl_sco[pos];
		if (!(c0 == 0x20 || c0 >= 0x80 || c0 == 'X')) {
			pos++;
			continue;
		}
		if (pos > cur_idx && !s35_is_prefetch_boundary_byte(sl_sco[pos - 1])) {
			pos++;
			continue;
		}

		int seg_start = pos;
		char *para_utf = NULL;
		int next_pos = pos;
		int first_mb = 0;
		int open_min_mb = coalesce_r ? 1 : 2;
		if (!s35_scan_sco_segment(pos, limit, page_size, open_min_mb, hankaku_mode,
		                          &para_utf, &next_pos, &first_mb)) {
			pos = (next_pos > pos) ? next_pos : (pos + 1);
			continue;
		}
		// Never enqueue a trailing segment truncated by the 12 KiB lookahead byte limit.
		if (next_pos >= limit && limit < page_size) {
			free(para_utf);
			break;
		}
		pos = next_pos;
		size_t para_len = strlen(para_utf);
		int joined_lines = 1;
		bool truncated_by_window = false;

		// Coalesce consecutive SCO text lines separated by single 'R' newlines using the exact
		// same S35_PARA_MAX_LINES and S35_PARA_MAX_UTF8_BYTES limits as runtime buffering.
		if (coalesce_r) {
			while (joined_lines < S35_PARA_MAX_LINES && pos < limit && sl_sco[pos] == 'R') {
				if (pos + 1 >= limit) {
					if (limit < page_size)
						truncated_by_window = true;
					break;
				}
				if (!(sl_sco[pos + 1] == 0x20 || sl_sco[pos + 1] >= 0x80 || sl_sco[pos + 1] == 'X'))
					break;
				char *cont_utf = NULL;
				int cont_next = pos + 1;
				if (!s35_scan_sco_segment(pos + 1, limit, page_size, 1, hankaku_mode,
				                          &cont_utf, &cont_next, NULL))
					break;
				if (cont_next >= limit && limit < page_size) {
					free(cont_utf);
					truncated_by_window = true;
					break;
				}
				size_t cont_len = strlen(cont_utf);
				if (para_len + 1 + cont_len > S35_PARA_MAX_UTF8_BYTES) {
					free(cont_utf);
					break;
				}
				char *merged = (char *)realloc(para_utf, para_len + 1 + cont_len + 1);
				if (!merged) {
					free(cont_utf);
					break;
				}
				para_utf = merged;
				para_utf[para_len++] = '\n';
				memcpy(para_utf + para_len, cont_utf, cont_len);
				para_len += cont_len;
				para_utf[para_len] = '\0';
				free(cont_utf);
				pos = cont_next;
				joined_lines++;
			}
		}

		if (truncated_by_window) {
			free(para_utf);
			break;
		}
		// Require >= 2 multibyte chars for standalone segments (filters binary noise), while
		// still keeping genuine 1-char openings like "え" + R + "ほんとに？" that joined lines.
		if (first_mb < 2 && joined_lines == 1) {
			free(para_utf);
			pos = seg_start + 1;
			continue;
		}

		utfs[count] = para_utf;
		lens[count] = para_len;
		total += para_len + (count > 0 ? 1 : 0);
		count++;
	}

	if (count == 0 || total == 0) {
		for (int i = 0; i < count; i++)
			free(utfs[i]);
		return;
	}

	char *payload = (char *)malloc(total);
	if (payload) {
		size_t off = 0;
		for (int i = 0; i < count; i++) {
			if (i > 0)
				payload[off++] = (char)0x1e;
			memcpy(payload + off, utfs[i], lens[i]);
			off += lens[i];
		}
		s35_last_prefetch_page = cur_page;
		s35_last_prefetch_addr = cur_idx;
		s35_last_prefetch_ticks = now_ticks;
		s35_paras_since_prefetch = 0;
		texthook_android_prefetch_batch(payload, off, false);
		free(payload);
	}
	for (int i = 0; i < count; i++)
		free(utfs[i]);
}

static void s35_prefetch_upcoming_messages(void) {
	s35_prefetch_upcoming_messages_ex(false);
}

void msg_prefetchUpcoming(void) {
	s35_prefetch_upcoming_messages_ex(true);
}

typedef struct {
	bool active;
	char *source_utf;
	void *saved_win_region;
	int win_x;
	int win_y;
	int win_w;
	int win_h;
	int start_x;
	int start_y;
	Uint32 start_ticks;
} S35AsyncSwap;

static S35AsyncSwap s35_async_swap;

void msg_cancelAsyncInjectSwap(void) {
	if (s35_async_swap.saved_win_region) {
		ags_delRegion(s35_async_swap.saved_win_region);
		s35_async_swap.saved_win_region = NULL;
	}
	free(s35_async_swap.source_utf);
	s35_async_swap.source_utf = NULL;
	s35_async_swap.active = false;
}

bool msg_hasPendingAsyncInjectSwap(void) {
	return s35_async_swap.active;
}

typedef struct {
	char *raw_lines[S35_PARA_MAX_LINES];
	char *utf_lines[S35_PARA_MAX_LINES];
	int count;
	size_t utf_bytes;
	int script_cursor_y;
	bool trailing_newline;
	bool active;
} S35InjectParaBuf;

static S35InjectParaBuf s35_para_buf;

static void s35_para_buf_clear(S35InjectParaBuf *buf) {
	if (!buf)
		return;
	for (int i = 0; i < buf->count; i++) {
		free(buf->raw_lines[i]);
		free(buf->utf_lines[i]);
		buf->raw_lines[i] = NULL;
		buf->utf_lines[i] = NULL;
	}
	buf->count = 0;
	buf->utf_bytes = 0;
	buf->script_cursor_y = 0;
	buf->trailing_newline = false;
	buf->active = false;
}

static char *s35_append_str(char *dst, const char *src) {
	if (!src)
		return dst;
	size_t dlen = dst ? strlen(dst) : 0;
	size_t slen = strlen(src);
	char *next = (char *)realloc(dst, dlen + slen + 1);
	if (!next)
		return dst;
	memcpy(next + dlen, src, slen + 1);
	return next;
}

bool msg_hasPendingInjectParagraph(void) {
	return s35_para_buf.active;
}

static bool s35_is_ain_game(void) {
	return nact->ain.msg != NULL && nact->ain.msgnum > 0;
}
#endif


/* ショートカット */
#define msg nact->msg

void msg_init() {
	/* メッセージフォントの大きさ */
	msg.MsgFontSize = 16;
	
	/* 各種色 */
	msg.MsgFontColor             = 255;
	msg.WinFrameColor            = 255;
	msg.WinBackgroundColor       = 0;
	msg.HitAnyKeyMsgColor        = 255;
	msg.WinBackgroundTransparent = 255;
	
	msg.AutoPageChange = true;  /* 自動改ページ */
	msg.LineIncrement  = 2;     /* 改行幅 */
	msg.WinBackgroundTransparentColor = -1; /* Window背景の透過色 -1:指定無し*/
	
	/* MG コマンドによるメッセージの文字列変数への取り込み */
	msg.mg_getString     = false;
	msg.mg_dspMsg        = true;
	msg.mg_startStrVarNo = 1;
	msg.mg_curStrVarNo   = 1;
	msg.mg_policyR       = 0;
	msg.mg_policyA       = 0;

	for (int i = 0; i < MSGWINMAX; i++) {
		if (msg.wininfo[i].savedimg)
			ags_delRegion(msg.wininfo[i].savedimg);
	}
	memset(msg.wininfo, 0, sizeof(msg.wininfo));

	for (int i = 0; i < MSGWINMAX; i++) {
		msg.wininfo[i].x = 100;
		msg.wininfo[i].y = 300;
		msg.wininfo[i].width = 400;
		msg.wininfo[i].height = 90;
	}
	msg.winno = 1;
	msg.win = &msg.wininfo[1];
	msg.wininfo[1].save = true;

	// Private variables
	msgcur.x = 0;
	msgcur.y = 0;
	nextLineIsAfterKaigyou = false;
#ifdef __ANDROID__
	msg_cancelAsyncInjectSwap();
	s35_para_buf_clear(&s35_para_buf);
	s35_in_utf8_wrap_page = false;
	s35_last_prefetch_page = -1;
	s35_last_prefetch_addr = -1;
	s35_paras_since_prefetch = 0;
	s35_last_ain_prefetch_start = -1;
#endif
}

static int s35_effective_msg_font_size(void) {
	return font_scale_size(msg.MsgFontSize);
}

static int s35_effective_line_increment(void) {
	int pct = font_get_user_scale();
	if (pct == FONT_USER_SCALE_DEFAULT)
		return msg.LineIncrement;
	int inc = (msg.LineIncrement * pct + 50) / 100;
	if (pct > FONT_USER_SCALE_DEFAULT && inc < 2)
		inc = 2;
	return inc;
}

// Height actually occupied by one line: the scaled request size or the font's
// deepest glyph extent if that is larger. Scaling only the font size while using
// the requested size as the line height made the next line overlap the previous
// glyphs with fonts whose ascent + descent exceed the nominal size.
static int s35_effective_line_height(void) {
	FontSpec spec = { nact->ags.font_type, nact->ags.font_weight, s35_effective_msg_font_size() };
	return font_line_height(spec);
}

// Distance between consecutive line tops: the real line height plus the scaled line
// increment, multiplied by the user's line-spacing percentage (100 = default).
static int s35_effective_line_advance(void) {
	int base = s35_effective_line_height() + s35_effective_line_increment();
	int pct = font_get_user_line_spacing();
	if (pct == 100)
		return base;
	long long v = ((long long)base * pct + 50) / 100;
	return v < 1 ? 1 : (int)v;
}

static void s35_advance_cursor_line(void) {
	int fs = s35_effective_line_height();
	msgcur.x  = msg.win->x;
	msgcur.y += s35_effective_line_advance();

	if ((msgcur.y + fs) > (msg.win->y + msg.win->height)) {
		nextLineIsAfterKaigyou = true;
	}
}

static void s35_draw_raw_chunk(const char *m, int fs, bool allow_wait) {
	if (!m || !*m)
		return;
	SDL_Rect drawn;
	msgcur.x += ags_drawString(msgcur.x, msgcur.y, m, msg.MsgFontColor, fs, &drawn);

	if (allow_wait && nact->messagewait_enable && nact->messagewait_time > 0 &&
		!nact->messagewait_cancelled && !msgskip_isSkipping()) {
		int x;
		for (x = 0; x < drawn.w; x += 16) {
			ags_updateArea(drawn.x + x, drawn.y, 16, drawn.h);
			int key = sys_getInputInfo();
			if (nact->messagewait_cancel && key) {
				nact->messagewait_cancelled = true;
				ags_updateArea(drawn.x, drawn.y, drawn.w, drawn.h);
				break;
			}
			sys_sleep(nact->messagewait_time * 10);
			nact->callback();
		}
	} else {
		ags_updateArea(drawn.x, drawn.y, drawn.w, drawn.h);
	}
}

static void s35_draw_raw_message_ex(const char *m, bool allow_wait) {
	if (!m || !*m)
		return;
	int pct = font_get_user_scale();
	int ls_pct = font_get_user_letter_spacing();
	int fs = s35_effective_msg_font_size();
	bool wrap_in_win = font_overflow_guard_enabled()
		&& (pct > FONT_USER_SCALE_DEFAULT || ls_pct > FONT_USER_LETTER_SPACING_DEFAULT)
		&& msg.win &&
		msg.win->width > fs && msg.win->height >= fs &&
		msgcur.x >= msg.win->x && msgcur.x < msg.win->x + msg.win->width &&
		msgcur.y >= msg.win->y && msgcur.y < msg.win->y + msg.win->height;
	if (!wrap_in_win) {
		s35_draw_raw_chunk(m, fs, allow_wait);
		return;
	}

	int max_x = msg.win->x + msg.win->width;
	char linebuf[1024];
	size_t linelen = 0;
	int est_cur_x = msgcur.x;
	const char *p = m;

	while (*p) {
		const char *next = advance_char(p, nact->encoding);
		if (next <= p)
			next = p + 1;
		size_t clen = (size_t)(next - p);
		unsigned char b = (unsigned char)*p;
		bool half_width = (b < 0x80) || (nact->encoding == SHIFT_JIS && b >= 0xa1 && b <= 0xdf);
		int est_w = half_width ? max(1, (fs + 1) / 2) : fs;
		if (ls_pct != FONT_USER_LETTER_SPACING_DEFAULT) {
			est_w = (est_w * ls_pct + 50) / 100;
			if (est_w < 1)
				est_w = 1;
		}
		if (est_cur_x > msg.win->x && est_cur_x + est_w > max_x) {
			if (linelen > 0) {
				linebuf[linelen] = '\0';
				s35_draw_raw_chunk(linebuf, fs, allow_wait);
				linelen = 0;
			}
			s35_advance_cursor_line();
			if (nextLineIsAfterKaigyou) {
				sys_hit_any_key();
#if ALICEHUB_S35_HAS_TRANSLATE
				s35_in_utf8_wrap_page = true;
				msg_nextPage(true);
				s35_in_utf8_wrap_page = false;
#else
				msg_nextPage(true);
#endif
			}
			est_cur_x = msgcur.x;
		}
		if (linelen + clen >= sizeof(linebuf) - 1) {
			linebuf[linelen] = '\0';
			s35_draw_raw_chunk(linebuf, fs, allow_wait);
			linelen = 0;
			est_cur_x = msgcur.x;
		}
		memcpy(linebuf + linelen, p, clen);
		linelen += clen;
		est_cur_x += est_w;
		p = next;
	}
	if (linelen > 0) {
		linebuf[linelen] = '\0';
		s35_draw_raw_chunk(linebuf, fs, allow_wait);
	}
}

static void s35_draw_raw_message(const char *m) {
	s35_draw_raw_message_ex(m, true);
}

#if ALICEHUB_S35_HAS_TRANSLATE
static void s35_draw_utf8_message(const char *tr_utf) {
	if (!tr_utf || !*tr_utf)
		return;
	const char *p = tr_utf;
	int fs = s35_effective_msg_font_size();
	int max_x = msg.win->x + msg.win->width;
	char linebuf[1024];
	size_t linelen = 0;
	int est_cur_x = msgcur.x;

	while (*p) {
		if (*p == '\r') {
			p++;
			continue;
		}
		if (*p == '\n') {
			if (linelen > 0) {
				linebuf[linelen] = '\0';
				SDL_Rect drawn;
				msgcur.x += ags_drawStringUtf8(msgcur.x, msgcur.y, linebuf, msg.MsgFontColor, fs, &drawn);
				ags_updateArea(drawn.x, drawn.y, drawn.w, drawn.h);
				linelen = 0;
			}
			p++;
			s35_advance_cursor_line();
			if (nextLineIsAfterKaigyou) {
				sys_hit_any_key();
				s35_in_utf8_wrap_page = true;
				msg_nextPage(true);
				s35_in_utf8_wrap_page = false;
			}
			est_cur_x = msgcur.x;
			continue;
		}
		unsigned char b = (unsigned char)*p;
		size_t clen = 1;
		if ((b & 0xe0) == 0xc0 && p[1]) clen = 2;
		else if ((b & 0xf0) == 0xe0 && p[1] && p[2]) clen = 3;
		else if ((b & 0xf8) == 0xf0 && p[1] && p[2] && p[3]) clen = 4;
		int est_w = (b < 0x80) ? max(1, (fs + 1) / 2) : fs;
		int ls_pct = font_get_user_letter_spacing();
		if (ls_pct != FONT_USER_LETTER_SPACING_DEFAULT) {
			est_w = (est_w * ls_pct + 50) / 100;
			if (est_w < 1)
				est_w = 1;
		}
		if (est_cur_x > msg.win->x && est_cur_x + est_w > max_x) {
			if (linelen > 0) {
				linebuf[linelen] = '\0';
				SDL_Rect drawn;
				msgcur.x += ags_drawStringUtf8(msgcur.x, msgcur.y, linebuf, msg.MsgFontColor, fs, &drawn);
				ags_updateArea(drawn.x, drawn.y, drawn.w, drawn.h);
				linelen = 0;
			}
			s35_advance_cursor_line();
			if (nextLineIsAfterKaigyou) {
				sys_hit_any_key();
				s35_in_utf8_wrap_page = true;
				msg_nextPage(true);
				s35_in_utf8_wrap_page = false;
			}
			est_cur_x = msgcur.x;
		}
		if (linelen + clen >= sizeof(linebuf) - 1) {
			linebuf[linelen] = '\0';
			SDL_Rect drawn;
			msgcur.x += ags_drawStringUtf8(msgcur.x, msgcur.y, linebuf, msg.MsgFontColor, fs, &drawn);
			ags_updateArea(drawn.x, drawn.y, drawn.w, drawn.h);
			linelen = 0;
			est_cur_x = msgcur.x;
		}
		memcpy(linebuf + linelen, p, clen);
		linelen += clen;
		est_cur_x += est_w;
		p += clen;
	}
	if (linelen > 0) {
		linebuf[linelen] = '\0';
		SDL_Rect drawn;
		msgcur.x += ags_drawStringUtf8(msgcur.x, msgcur.y, linebuf, msg.MsgFontColor, fs, &drawn);
		ags_updateArea(drawn.x, drawn.y, drawn.w, drawn.h);
	}
}
#endif

#ifdef __ANDROID__
bool msg_pollAsyncInjectSwap(void) {
	if (!s35_async_swap.active)
		return false;
	if (!texthook_android_is_inject_enabled() ||
	    (Uint32)(SDL_GetTicks() - s35_async_swap.start_ticks) >= S35_ASYNC_SWAP_TIMEOUT_MS) {
		msg_cancelAsyncInjectSwap();
		return false;
	}
	bool still_running = false;
	char *tr_utf = texthook_android_poll_inject(s35_async_swap.source_utf, &still_running);
	if (tr_utf && tr_utf[0] != '\0') {
		S35AsyncSwap swap = s35_async_swap;
		memset(&s35_async_swap, 0, sizeof(s35_async_swap));
		if (swap.saved_win_region) {
			ags_putRegion(swap.saved_win_region, swap.win_x, swap.win_y);
			ags_delRegion(swap.saved_win_region);
		}
		msgcur.x = swap.start_x;
		msgcur.y = swap.start_y;
		nextLineIsAfterKaigyou = false;
		s35_draw_utf8_message(tr_utf);
		msg_hitAnyKey();
		ags_updateArea(swap.win_x, swap.win_y, swap.win_w, swap.win_h);
		gfx_updateScreen();
		free(tr_utf);
		free(swap.source_utf);
		return true;
	}
	free(tr_utf);
	if (!still_running) {
		msg_cancelAsyncInjectSwap();
	}
	return false;
}

void msg_flushInjectParagraph(bool next_is_a) {
	if (!s35_para_buf.active)
		return;
	msg_cancelAsyncInjectSwap();
	S35InjectParaBuf para = s35_para_buf;
	memset(&s35_para_buf, 0, sizeof(s35_para_buf));
	s35_paras_since_prefetch++;

	size_t merged_len = 0;
	for (int i = 0; i < para.count; i++) {
		if (para.utf_lines[i] && para.utf_lines[i][0]) {
			if (merged_len > 0) merged_len++;
			merged_len += strlen(para.utf_lines[i]);
		}
	}

	bool drew_translated = false;
	bool armed_async_swap = false;
	S35AsyncSwap pending_swap;
	memset(&pending_swap, 0, sizeof(pending_swap));
	if (merged_len > 0 && texthook_android_is_inject_enabled()) {
		char *merged_utf = (char *)malloc(merged_len + 1);
		if (merged_utf) {
			size_t off = 0;
			for (int i = 0; i < para.count; i++) {
				if (para.utf_lines[i] && para.utf_lines[i][0]) {
					if (off > 0) merged_utf[off++] = '\n';
					size_t l = strlen(para.utf_lines[i]);
					memcpy(merged_utf + off, para.utf_lines[i], l);
					off += l;
				}
			}
			merged_utf[off] = '\0';
			bool skipping = msgskip_isSkipping();
			bool pending = false;
			char *tr_utf = texthook_android_begin_inject(merged_utf, skipping, &pending);
			// Start the current request first, then scan once even on a cold miss.
			s35_prefetch_upcoming_messages_ex(!tr_utf && pending);
			if (!tr_utf && pending && !skipping) {
				// Fast-join brief in-flight prefetch completions (<= 75ms) to avoid a 2-frame
				// JP->CN flicker; beyond 75ms, hand off to true non-blocking async live-swap!
				Uint32 join_start = SDL_GetTicks();
				bool still_running = true;
				while (texthook_android_is_inject_enabled() &&
				       !sys_is_quit_requested() &&
				       (Uint32)(SDL_GetTicks() - join_start) < S35_ASYNC_FAST_JOIN_MS) {
					SDL_PumpEvents();
					if (nact && nact->callback)
						nact->callback();
					gfx_android_wait_translating(16);
					tr_utf = texthook_android_poll_inject(merged_utf, &still_running);
					if (tr_utf || !still_running)
						break;
				}
				if ((Uint32)(SDL_GetTicks() - join_start) >= 20U) {
					event_drain_stale_input_after_wait();
				}
				int eff_fs = s35_effective_line_height();
				bool fits_single_page = !nextLineIsAfterKaigyou && msg.win &&
				    msg.win->width > 0 && msg.win->height > 0 &&
				    (msgcur.y + eff_fs) <= (msg.win->y + msg.win->height) &&
				    (para.script_cursor_y + eff_fs) <= (msg.win->y + msg.win->height);
				if (fits_single_page) {
					int sim_y = msgcur.y;
					for (int i = 0; i + 1 < para.count; i++) {
						sim_y += s35_effective_line_advance();
						if ((sim_y + eff_fs) > (msg.win->y + msg.win->height)) {
							fits_single_page = false;
							break;
						}
					}
				}
				if (!tr_utf && still_running && next_is_a && !s35_in_utf8_wrap_page && fits_single_page) {
					void *snap = ags_saveRegion(msg.win->x, msg.win->y, msg.win->width, msg.win->height);
					if (snap) {
						char *src_copy = strdup(merged_utf);
						if (src_copy) {
							pending_swap.active = true;
							pending_swap.source_utf = src_copy;
							pending_swap.saved_win_region = snap;
							pending_swap.win_x = msg.win->x;
							pending_swap.win_y = msg.win->y;
							pending_swap.win_w = msg.win->width;
							pending_swap.win_h = msg.win->height;
							pending_swap.start_x = msgcur.x;
							pending_swap.start_y = msgcur.y;
							pending_swap.start_ticks = SDL_GetTicks();
							armed_async_swap = true;
						} else {
							ags_delRegion(snap);
						}
					}
				}
				if (!tr_utf && still_running && !armed_async_swap) {
					// Non-'A' mid-page fragment or multi-page paragraph: wait cleanly with
					// callback pumping and drain any buffered taps so waiting never causes
					// accidental multi-skip.
					Uint32 wait_start = SDL_GetTicks();
					while (texthook_android_is_inject_enabled() &&
					       !sys_is_quit_requested() &&
					       (Uint32)(SDL_GetTicks() - wait_start) < 65000U) {
						SDL_PumpEvents();
						if (nact && nact->callback)
							nact->callback();
						gfx_android_wait_translating(16);
						tr_utf = texthook_android_poll_inject(merged_utf, &still_running);
						if (tr_utf || !still_running)
							break;
					}
					event_drain_stale_input_after_wait();
				}
			}
			free(merged_utf);
			if (tr_utf && tr_utf[0] != '\0') {
				s35_draw_utf8_message(tr_utf);
				drew_translated = true;
			}
			free(tr_utf);
		}
	}

	if (drew_translated) {
		if (para.trailing_newline && !next_is_a) {
			s35_advance_cursor_line();
		}
		s35_para_buf_clear(&para);
		return;
	}

	bool auto_page_broke = false;
	for (int i = 0; i < para.count; i++) {
		if (nextLineIsAfterKaigyou) {
			auto_page_broke = true;
			sys_hit_any_key();
			s35_in_utf8_wrap_page = true;
			msg_nextPage(true);
			s35_in_utf8_wrap_page = false;
		}
		if (para.raw_lines[i]) {
			s35_draw_raw_message_ex(para.raw_lines[i], !armed_async_swap);
		}
		bool emit_nl = (i + 1 < para.count) || (para.trailing_newline && !next_is_a);
		if (emit_nl) {
			s35_advance_cursor_line();
		}
	}
	if (armed_async_swap) {
		if (!auto_page_broke) {
			s35_async_swap = pending_swap;
		} else {
			if (pending_swap.saved_win_region)
				ags_delRegion(pending_swap.saved_win_region);
			free(pending_swap.source_utf);
		}
	}
	s35_para_buf_clear(&para);
}
#endif

void msg_setFontSize(int size) {
#ifdef __ANDROID__
	if (s35_para_buf.active)
		msg_flushInjectParagraph(false);
#endif
	msg.MsgFontSize = size;
}

void msg_putMessage(const char *m) {
	if (nextLineIsAfterKaigyou) {
#ifdef __ANDROID__
		if (s35_para_buf.active)
			msg_flushInjectParagraph(true);
#endif
		sys_hit_any_key();
		msg_nextPage(true);
	}
	
	texthook_message(m);

	/* 表示文字列を文字列変数にコピーする */
	if (msg.mg_getString) {
		copyMsgToStrVar(m);
	}
	
	// fprintf(stdout, "x=%d, y = %d, msg=%s\n", msgcur.x,msgcur.y,msg);
	if (!msg.mg_dspMsg) return;

#ifdef __ANDROID__
	if (texthook_android_is_inject_enabled() && m && *m) {
		if (!s35_is_ain_game()) {
			// Coalesce consecutive System 3.5 SCO lines separated by single 'R' newlines
			// into a single paragraph using the exact same limits as s35_prefetch_upcoming_messages().
			char *src_utf = toUTF8(m);
			size_t add_len = src_utf ? strlen(src_utf) : 0;
			if (s35_para_buf.active && s35_para_buf.trailing_newline &&
			    (s35_para_buf.count >= S35_PARA_MAX_LINES ||
			     (s35_para_buf.utf_bytes > 0 && s35_para_buf.utf_bytes + 1 + add_len > S35_PARA_MAX_UTF8_BYTES))) {
				msg_flushInjectParagraph(false);
			}
			if (s35_para_buf.active && !s35_para_buf.trailing_newline && s35_para_buf.count > 0) {
				int idx = s35_para_buf.count - 1;
				s35_para_buf.raw_lines[idx] = s35_append_str(s35_para_buf.raw_lines[idx], m);
				if (src_utf) {
					s35_para_buf.utf_lines[idx] = s35_append_str(s35_para_buf.utf_lines[idx], src_utf);
					s35_para_buf.utf_bytes += add_len;
					free(src_utf);
				}
			} else if (s35_para_buf.count < S35_PARA_MAX_LINES) {
				if (!s35_para_buf.active) {
					s35_para_buf.script_cursor_y = msgcur.y;
					s35_para_buf.utf_bytes = 0;
				}
				int idx = s35_para_buf.count++;
				s35_para_buf.raw_lines[idx] = strdup(m);
				s35_para_buf.utf_lines[idx] = src_utf ? src_utf : strdup("");
				if (idx > 0 && s35_para_buf.utf_bytes > 0 && add_len > 0)
					s35_para_buf.utf_bytes++;
				s35_para_buf.utf_bytes += add_len;
				s35_para_buf.active = true;
				s35_para_buf.trailing_newline = false;
			} else {
				free(src_utf);
			}
			return;
		}
		// System 3.9 AIN messages are already keyed individually via msg_prefetchAinMessages().
		s35_prefetch_upcoming_messages();
		char *src_utf = toUTF8(m);
		char *tr_utf = src_utf ? texthook_android_translate_for_inject(src_utf, msgskip_isSkipping()) : NULL;
		free(src_utf);
		if (tr_utf) {
			s35_draw_utf8_message(tr_utf);
			free(tr_utf);
			return;
		}
	}
#elif defined(ALICEHUB_WINDOWS) || defined(ALICEHUB_DESKTOP_POSIX) || ALICEHUB_S35_CALLBACK_AI
	if (m && *m) {
		char *translated = NULL;
#if defined(ALICEHUB_WINDOWS) || defined(ALICEHUB_DESKTOP_POSIX)
		if (texthook_windows_is_inject_enabled()) {
			char *source = toUTF8(m);
			translated = texthook_windows_translate_for_inject(source, msgskip_isSkipping());
			free(source);
		}
#endif
#if ALICEHUB_S35_CALLBACK_AI
		if (!translated && texthook_alicehub_is_inject_enabled()) {
			char *source = toUTF8(m);
			translated = texthook_alicehub_translate_for_inject(source, msgskip_isSkipping());
			free(source);
		}
#endif
		if (translated) {
			s35_draw_utf8_message(translated);
			free(translated);
			return;
		}
	}
#endif
	
	s35_draw_raw_message(m);
}

void msg_nextLine() {
	texthook_newline();

	// puts("next Line");
	if (msg.mg_getString) {
		msgget_at_r();
		// Capturing a backlog and displaying it are independent. Keep the
		// visible cursor in sync with R even when MG also captures the text.
		if (!msg.mg_dspMsg)
			return;
	}
#ifdef __ANDROID__
	bool script_overflow = false;
	if (s35_para_buf.active) {
		int eff_fs = s35_effective_line_height();
		int next_y = s35_para_buf.script_cursor_y + s35_effective_line_advance();
		bool overflows = (next_y + eff_fs) > (msg.win->y + msg.win->height);
		if (!s35_para_buf.trailing_newline) {
			if (!overflows) {
				s35_para_buf.script_cursor_y = next_y;
				s35_para_buf.trailing_newline = true;
				return;
			}
			// Preserve script-side page-overflow timing (including visible MG backlog resets)
			// independently of translated UTF-8 wrapping.
			script_overflow = true;
			msg_flushInjectParagraph(false);
		} else {
			if (overflows)
				script_overflow = true;
			msg_flushInjectParagraph(false);
		}
	}
#endif
	s35_advance_cursor_line();
#ifdef __ANDROID__
	if (script_overflow)
		nextLineIsAfterKaigyou = true;
#endif
}

void msg_nextPage(bool innerclear) {
#ifdef __ANDROID__
	msg_cancelAsyncInjectSwap();
	if (s35_para_buf.active)
		msg_flushInjectParagraph(false);
#endif
	texthook_nextpage();

	// puts("next Page");
	if (innerclear) {
		if (msg.WinBackgroundTransparent == 255) {
			ags_fillRectangle(msg.win->x,     msg.win->y,
					  msg.win->width, msg.win->height,
					  msg.WinBackgroundColor);
		} else {
			if (msg.win->savedimg != NULL) {
				if (frameType != WINDOW_FRAME_LINE) {
					ags_putRegion(msg.win->savedimg, msg.win->x, msg.win->y);
				} else {
					ags_putRegion(msg.win->savedimg, msg.win->x-8, msg.win->y-8);
				}
			}	
			ags_wrapColor(msg.win->x,     msg.win->y,
				      msg.win->width, msg.win->height,
				      msg.WinBackgroundColor, msg.WinBackgroundTransparent);
		}
	}
	if (frameType == WINDOW_FRAME_LINE) {
		drawLineFrame(msg.win);
	} else if (innerclear) {
		ags_updateArea(msg.win->x, msg.win->y,
			       msg.win->width, msg.win->height);
	}
	
	msgcur.x = msg.win->x;
	msgcur.y = msg.win->y + s35_effective_line_increment();
	
	if (nextLineIsAfterKaigyou) {
#if ALICEHUB_S35_HAS_TRANSLATE
		if (msg.mg_getString && !s35_in_utf8_wrap_page) msgget_at_a();
#else
		if (msg.mg_getString) msgget_at_a();
#endif
	}
	
	nextLineIsAfterKaigyou = false;
}

void msg_openWindow(int W, int C1, int C2, int N, int M) {
#ifdef __ANDROID__
	msg_cancelAsyncInjectSwap();
	if (s35_para_buf.active)
		msg_flushInjectParagraph(false);
#endif
	// winInfo    = *info;
	frameType  = W;
	
	switch(W) {
	case WINDOW_FRAME_EMPTY:
		if (M == 0) {
			/* show window */
			if (msg.win->savedimg != NULL) {
				ags_delRegion(msg.win->savedimg);
			}
			if (msg.win->save) {
				msg.win->savedimg = ags_saveRegion(msg.win->x, msg.win->y, msg.win->width, msg.win->height);
			} else {
				msg.win->savedimg = NULL;
			}
		} else {
			/* restore window */
			if (msg.win->savedimg != NULL) {
				ags_putRegion(msg.win->savedimg, msg.win->x, msg.win->y);
				ags_updateArea(msg.win->x, msg.win->y, msg.win->width, msg.win->height);
			}
		}
		frameDot = 0;
		break;
	case WINDOW_FRAME_LINE:
		if (M == 0) {
			/* show window*/
			if (msg.win->savedimg != NULL) {
				ags_delRegion(msg.win->savedimg);
			}
			if (msg.win->save) {
				msg.win->savedimg = ags_saveRegion(msg.win->x -8, msg.win->y -8, msg.win->width +16, msg.win->height +16);
			} else {
				msg.win->savedimg = NULL;
			}
		} else {
			/* restore window */
			if (msg.win->savedimg != NULL) {
				ags_putRegion(msg.win->savedimg, msg.win->x -8, msg.win->y -8);
				ags_updateArea(msg.win->x -8, msg.win->y -8, msg.win->width +16, msg.win->height +16);
			}
		}
		frameDot = 8;
		break;
	case WINDOW_FRAME_CG:
		frameDot     = M;
		break;
	default:
		break;
	}
	if (M == 0) msg_nextPage(N == 0);
}

void msg_setMessageLocation(int x, int y) {
#ifdef __ANDROID__
	msg_cancelAsyncInjectSwap();
	if (s35_para_buf.active)
		msg_flushInjectParagraph(false);
#endif
	texthook_newline();
	msgcur.x = x;
	msgcur.y = y;
	nextLineIsAfterKaigyou = false;
}

void sl_restoreTextColor(uint8_t type, uint8_t color) {
	if (type)
		nact->sel.MsgFontColor = color;
	else
		msg.MsgFontColor = color;
}

void sl_restoreTextSize(uint8_t type, int size) {
	if (type)
		nact->sel.MsgFontSize = size;
	else
		msg.MsgFontSize = size;
}

void msg_getMessageLocation(SDL_Point *loc) {
	loc->x = msgcur.x;
	loc->y = msgcur.y;
}

void msg_hitAnyKey() {
	const char *prompt[CHARACTER_ENCODING_MAX + 1] = {
		[SHIFT_JIS] = "\x81\xa5",
		[UTF8] = "▼",
		[GBK] = "\xa8\x8b",
	};
	
	SDL_Rect r;
	int fs = s35_effective_msg_font_size();
	if (msg.win->width > 0 && fs > msg.win->width)
		fs = msg.win->width;
	if (msg.win->height > 0 && fs > msg.win->height)
		fs = msg.win->height;
	int x = msg.win->x + msg.win->width - fs;
	int y = msg.win->y + msg.win->height - fs;
	ags_drawString(x, y, prompt[nact->encoding], msg.HitAnyKeyMsgColor, fs, &r);
	ags_updateArea(r.x, r.y, r.w, r.h);
}

static void drawLineFrame(Bcom_WindowInfo *i) {
	ags_drawRectangle(i->x -8, i->y -8, i->width +16, i->height +16, msg.WinFrameColor);
	ags_drawRectangle(i->x -7, i->y -7, i->width +14, i->height +14, msg.WinFrameColor);
	ags_drawRectangle(i->x -6, i->y -6, i->width +12, i->height +12, msg.WinFrameColor);
	ags_drawRectangle(i->x -5, i->y -5, i->width +10, i->height +10, msg.WinBackgroundColor);
	ags_drawRectangle(i->x -4, i->y -4, i->width  +8, i->height  +8, msg.WinBackgroundColor);
	ags_drawRectangle(i->x -3, i->y -3, i->width  +6, i->height  +6, msg.WinFrameColor);
	ags_drawRectangle(i->x -2, i->y -2, i->width  +4, i->height  +4, msg.WinBackgroundColor);
	ags_drawRectangle(i->x -1, i->y -1, i->width  +2, i->height  +2, msg.WinBackgroundColor);
	ags_updateArea(i->x -8, i->y -8, i->width +16, i->height +16);
}

static void copyMsgToStrVar(const char *m) {
	if (svar_length(msg.mg_curStrVarNo) == 0) {
		svar_set(msg.mg_curStrVarNo, m);
	} else {
		svar_append(msg.mg_curStrVarNo, m);
	}
}

static void msgget_at_r() {
	if (msg.mg_policyR == 1) return;
	msg.mg_curStrVarNo++;
	// svar_set(msg.mg_curStrVarNo, NULL);
}

static void msgget_at_a() {
	switch(msg.mg_policyA) {
	case 0:
		msg.mg_curStrVarNo = msg.mg_startStrVarNo;
		break;
	case 1:
		msg.mg_curStrVarNo++;
		svar_set(msg.mg_curStrVarNo, "");
		break;
	case 2:
		svar_set(msg.mg_curStrVarNo, "");
		msg.mg_curStrVarNo++;
		break;
	case 3:
		break;
	default:
		break;
	}
}

void msg_mg6_command(int sw) {
	switch(sw) {
	case 0:
		msg.mg_curStrVarNo--;
		break;
	case 1:
		msg.mg_curStrVarNo++;
		break;
	case 2:
		/* まだ */
		break;
	default:
		break;
	}
}
