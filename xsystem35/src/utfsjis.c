/*
 * utfsjis.c -- utf-8/sjis related function
 *
 * Copyright (C) 1997 Yutaka OIWA <oiwa@is.s.u-tokyo.ac.jp>
 *
 * written for Satoshi KURAMOCHI's "eplaymidi"
 *                                   <satoshi@ueda.info.waseda.ac.jp>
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
/* $Id: eucsjis.c,v 1.2 2000/09/20 10:33:16 chikama Exp $ */

#include "config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dirent.h>

#include "portab.h"
#include "utfsjis.h"
#include "s2utbl.h"
#include "gbk_table.h"

static uint16_t unicode_to_gbk_tbl[65536];
static uint16_t chs_remap_tbl[65536];
static bool chs_remap_loaded = false;

void chs_tbl_reset(void) {
	memset(chs_remap_tbl, 0, sizeof(chs_remap_tbl));
	chs_remap_loaded = false;
}

bool chs_tbl_is_loaded(void) {
	return chs_remap_loaded;
}

bool chs_tbl_load(const char *path) {
	if (!path || !*path)
		return false;
	FILE *fp = fopen(path, "rb");
	if (!fp)
		return false;
	if (fseek(fp, 0, SEEK_END) != 0) {
		fclose(fp);
		return false;
	}
	long size = ftell(fp);
	if (size <= 0 || size > (long)(65536 * 2) || (size & 1) != 0) {
		fclose(fp);
		return false;
	}
	rewind(fp);
	uint8_t *raw = malloc((size_t)size);
	if (!raw) {
		fclose(fp);
		return false;
	}
	size_t nread = fread(raw, 1, (size_t)size, fp);
	fclose(fp);
	if (nread != (size_t)size) {
		free(raw);
		return false;
	}
	chs_tbl_reset();
	size_t count = nread / 2;
	for (size_t i = 0; i < count; i++) {
		chs_remap_tbl[i] = (uint16_t)(raw[i * 2] | ((uint16_t)raw[i * 2 + 1] << 8));
	}
	free(raw);
	chs_remap_loaded = true;
	return true;
}

bool chs_tbl_load_from_dir(const char *dir_path) {
	chs_tbl_reset();
	DIR *dir = opendir(dir_path ? dir_path : ".");
	if (!dir)
		return false;
	struct dirent *d;
	bool loaded = false;
	while ((d = readdir(dir))) {
		if (strcasecmp(d->d_name, "CHS.TBL") == 0) {
			if (dir_path && strcmp(dir_path, ".") != 0) {
				size_t len = strlen(dir_path) + 1 + strlen(d->d_name) + 1;
				char *full = malloc(len);
				if (full) {
					snprintf(full, len, "%s/%s", dir_path, d->d_name);
					loaded = chs_tbl_load(full);
					free(full);
				}
			} else {
				loaded = chs_tbl_load(d->d_name);
			}
			break;
		}
	}
	closedir(dir);
	return loaded;
}

static uint8_t *append_utf8(uint8_t *dstp, int c) {
	if (c <= 0x7f) {
		*dstp++ = (uint8_t)c;
	} else if (c <= 0x7ff) {
		*dstp++ = (uint8_t)(0xc0 | (c >> 6));
		*dstp++ = (uint8_t)(0x80 | (c & 0x3f));
	} else {
		*dstp++ = (uint8_t)(0xe0 | (c >> 12));
		*dstp++ = (uint8_t)(0x80 | ((c >> 6) & 0x3f));
		*dstp++ = (uint8_t)(0x80 | (c & 0x3f));
	}
	return dstp;
}

static volatile int unicode_to_gbk_ready = 0;

static void ensure_unicode_to_gbk(void) {
	if (__atomic_load_n(&unicode_to_gbk_ready, __ATOMIC_ACQUIRE))
		return;
	static uint16_t tmp[65536];
	static int building = 0;
	while (__atomic_exchange_n(&building, 1, __ATOMIC_ACQUIRE)) {
		if (__atomic_load_n(&unicode_to_gbk_ready, __ATOMIC_ACQUIRE))
			return;
	}
	if (!__atomic_load_n(&unicode_to_gbk_ready, __ATOMIC_RELAXED)) {
		memset(tmp, 0, sizeof(tmp));
		for (int lead = 0x81; lead <= 0xfe; lead++) {
			for (int trail = 0x40; trail <= 0xfe; trail++) {
				int code = gbk_to_unicode[lead - 0x81][trail - 0x40];
				if (code && code < 65536 && !tmp[code])
					tmp[code] = (uint16_t)((lead << 8) | trail);
			}
		}
		memcpy(unicode_to_gbk_tbl, tmp, sizeof(unicode_to_gbk_tbl));
		__atomic_store_n(&unicode_to_gbk_ready, 1, __ATOMIC_RELEASE);
	}
	__atomic_store_n(&building, 0, __ATOMIC_RELEASE);
}

char* codeconv(CharacterEncoding tocode,
			   CharacterEncoding fromcode,
			   const char *str) {
	if (tocode == fromcode)
		return strdup(str);
	if (tocode == UTF8 && fromcode == SHIFT_JIS)
		return (char *)sjis2utf((const uint8_t *)str);
	if (tocode == SHIFT_JIS && fromcode == UTF8)
		return (char *)utf2sjis((const uint8_t *)str);
	if (tocode == UTF8 && fromcode == GBK)
		return (char *)gbk2utf((const uint8_t *)str);
	if (tocode == GBK && fromcode == UTF8)
		return (char *)utf2gbk((const uint8_t *)str);
	if ((tocode == SHIFT_JIS || tocode == GBK) &&
	    (fromcode == SHIFT_JIS || fromcode == GBK)) {
		uint8_t *utf = fromcode == GBK ? gbk2utf((const uint8_t *)str) : sjis2utf((const uint8_t *)str);
		uint8_t *out = tocode == GBK ? utf2gbk(utf) : utf2sjis(utf);
		free(utf);
		return (char *)out;
	}
	return NULL;
}

uint8_t *sjis2utf(const uint8_t *src) {
	uint8_t* dst = malloc(strlen(src) * 3 + 1);
	uint8_t* dstp = dst;

	while (*src) {
		if (*src <= 0x7f) {
			*dstp++ = *src++;
			continue;
		}

		int c = 0;
		if (*src >= 0xa0 && *src <= 0xdf) {
			c = 0xff60 + *src - 0xa0;
			src++;
		} else {
			if (!src[1])
				break;
			if (chs_remap_loaded) {
				uint16_t mapped = chs_remap_tbl[((unsigned)src[0] << 8) | src[1]];
				if (mapped && mapped != 0x003f) {
					if (mapped <= 0x7f) {
						c = mapped;
					} else {
						uint8_t hi = (uint8_t)(mapped >> 8);
						uint8_t lo = (uint8_t)(mapped & 0xff);
						if (hi >= 0x81 && hi <= 0xfe && lo >= 0x40 && lo <= 0xfe)
							c = gbk_to_unicode[hi - 0x81][lo - 0x40];
					}
				}
			}
			if (!c) {
				if (src[1] >= 0x40)
					c = s2u[*src - 0x80][*(src+1) - 0x40];
				else
					c = '?';
			}
			src += 2;
		}

		dstp = append_utf8(dstp, c);
	}
	*dstp = '\0';
	return dst;
}

uint8_t *gbk2utf(const uint8_t *src) {
	uint8_t *dst = malloc(strlen((const char *)src) * 3 + 1);
	uint8_t *dstp = dst;

	while (*src) {
		if (*src <= 0x7f) {
			*dstp++ = *src++;
			continue;
		}
		if (*src == 0x80) {
			dstp = append_utf8(dstp, 0x20ac);
			src++;
			continue;
		}
		int c = '?';
		if (*src >= 0x81 && *src <= 0xfe && src[1] >= 0x40 && src[1] <= 0xfe) {
			c = gbk_to_unicode[*src - 0x81][src[1] - 0x40];
			if (!c)
				c = 0xfffd;
			src += 2;
		} else {
			src++;
		}
		dstp = append_utf8(dstp, c);
	}
	*dstp = '\0';
	return dst;
}

static int unicode_to_sjis(int u) {
	// U+30FB (KATAKANA MIDDLE DOT) is used as replacement character in
	// s2utbl.h, so needs special treatment.
	if (u == 0x30fb)
		return 0x8145;

	for (int b1 = 0x80; b1 <= 0xff; b1++) {
		if (b1 >= 0xa0 && b1 <= 0xdf)
			continue;
		for (int b2 = 0x40; b2 <= 0xff; b2++) {
			if (u == s2u[b1 - 0x80][b2 - 0x40])
				return b1 << 8 | b2;
		}
	}
	return 0;
}

uint8_t *utf2sjis(const uint8_t *src) {
	uint8_t* dst = malloc(strlen(src) + 1);
	uint8_t* dstp = dst;

	while (*src) {
		if (*src <= 0x7f) {
			*dstp++ = *src++;
			continue;
		}

		int u;
		if (*src <= 0xdf) {
			if ((src[1] & 0xc0) != 0x80) {
				*dstp++ = '?';
				src++;
				continue;
			}
			u = (src[0] & 0x1f) << 6 | (src[1] & 0x3f);
			src += 2;
		} else if (*src <= 0xef) {
			if ((src[1] & 0xc0) != 0x80 || (src[2] & 0xc0) != 0x80) {
				*dstp++ = '?';
				src++;
				continue;
			}
			u = (src[0] & 0xf) << 12 | (src[1] & 0x3f) << 6 | (src[2] & 0x3f);
			src += 3;
		} else {
			*dstp++ = '?';
			do src++; while ((*src & 0xc0) == 0x80);
			continue;
		}

		if (u > 0xff60 && u <= 0xff9f) {
			*dstp++ = u - 0xff60 + 0xa0;
		} else {
			int c = unicode_to_sjis(u);
			if (c) {
				*dstp++ = c >> 8;
				*dstp++ = c & 0xff;
			} else {
				*dstp++ = '?';
			}
		}
	}
	*dstp = '\0';
	return dst;
}

uint8_t *utf2gbk(const uint8_t *src) {
	ensure_unicode_to_gbk();
	const char *input = (const char *)src;
	uint8_t *dst = malloc(strlen(input) + 1);
	uint8_t *dstp = dst;

	while (*input) {
		if ((unsigned char)*input <= 0x7f) {
			*dstp++ = *input++;
			continue;
		}
		int u = utf8_next_codepoint(&input);
		uint16_t gbk = (u > 0 && u < 65536) ? unicode_to_gbk_tbl[u] : 0;
		if (gbk) {
			*dstp++ = (uint8_t)(gbk >> 8);
			*dstp++ = (uint8_t)(gbk & 0xff);
		} else {
			*dstp++ = '?';
		}
	}
	*dstp = '\0';
	return dst;
}

void cjk_score_sample(const uint8_t *src, int *sjis_err, int *gbk_err, int *gbk_valid) {
	if (!src)
		return;
	const uint8_t *p = src;
	while (*p) {
		if (*p < 0x80) {
			p++;
		} else if ((*p >= 0x81 && *p <= 0x9f) || (*p >= 0xe0 && *p <= 0xfc)) {
			uint8_t b2 = p[1];
			if (b2 < 0x40 || b2 > 0xfc || b2 == 0x7f) {
				(*sjis_err)++;
			} else {
				uint16_t u = s2u[*p - 0x80][b2 - 0x40];
				bool is_sjis_gaiji = (*p >= 0xeb && *p <= 0xfc) && (b2 <= 0xa0);
				if (u == 0x30fb && !(*p == 0x81 && b2 == 0x45) && !is_sjis_gaiji)
					(*sjis_err)++;
			}
			p += b2 ? 2 : 1;
		} else if (*p >= 0xa1 && *p <= 0xdf) {
			p++;
		} else {
			(*sjis_err)++;
			p++;
		}
	}

	p = src;
	while (*p) {
		if (*p < 0x80) {
			p++;
		} else if (*p >= 0x81 && *p <= 0xfe) {
			uint8_t b2 = p[1];
			if (b2 < 0x40 || b2 > 0xfe || b2 == 0x7f || gbk_to_unicode[*p - 0x81][b2 - 0x40] == 0) {
				(*gbk_err)++;
				p++;
			} else {
				(*gbk_valid)++;
				p += 2;
			}
		} else {
			(*gbk_err)++;
			p++;
		}
	}
}

static bool cjk_is_valid_utf8_multibyte(const uint8_t *src) {
	bool has_3plus = false;
	int two_byte_non_gb2312 = 0, two_byte_cyrillic_greek = 0;
	for (const uint8_t *p = src; *p;) {
		uint8_t b = *p;
		if (b < 0x80) {
			p++;
			continue;
		}
		if (b >= 0xc2 && b <= 0xdf) {
			if ((p[1] & 0xc0) != 0x80)
				return false;
			uint32_t cp = ((uint32_t)(b & 0x1f) << 6) | (uint32_t)(p[1] & 0x3f);
			if (p[1] <= 0xa0 && ((cp >= 0x00c0 && cp <= 0x024f) || (cp >= 0x0370 && cp <= 0x04ff)))
				two_byte_non_gb2312++;
			if (cp >= 0x0370 && cp <= 0x04ff)
				two_byte_cyrillic_greek++;
			p += 2;
		} else if (b >= 0xe0 && b <= 0xef) {
			if ((p[1] & 0xc0) != 0x80 || (p[2] & 0xc0) != 0x80)
				return false;
			if ((b == 0xe0 && p[1] < 0xa0) || (b == 0xed && p[1] >= 0xa0))
				return false;
			has_3plus = true;
			p += 3;
		} else if (b >= 0xf0 && b <= 0xf4) {
			if ((p[1] & 0xc0) != 0x80 || (p[2] & 0xc0) != 0x80 || (p[3] & 0xc0) != 0x80)
				return false;
			if ((b == 0xf0 && p[1] < 0x90) || (b == 0xf4 && p[1] > 0x8f))
				return false;
			has_3plus = true;
			p += 4;
		} else {
			return false;
		}
	}
	return has_3plus || two_byte_non_gb2312 > 0 || two_byte_cyrillic_greek >= 2;
}

bool cjk_looks_like_gbk(const uint8_t *src) {
	if (!src || cjk_is_valid_utf8_multibyte(src))
		return false;
	int sjis_err = 0, gbk_err = 0, gbk_valid = 0;
	cjk_score_sample(src, &sjis_err, &gbk_err, &gbk_valid);
	if (gbk_valid <= 0)
		return false;

	int sjis_kana = 0, gb2312_valid = 0, gbk_low_trail = 0;
	int hankaku_voiced = 0, hankaku_kata_marks = 0, gb2312_punct = 0;
	const uint8_t *p = src;
	uint8_t prev = 0;
	while (*p) {
		if (*p < 0x80) {
			prev = *p++;
		} else if ((*p >= 0x81 && *p <= 0x9f) || (*p >= 0xe0 && *p <= 0xfc)) {
			uint8_t b2 = p[1];
			if ((p[0] == 0x82 && b2 >= 0x9f && b2 <= 0xf1) ||
				(p[0] == 0x83 && b2 >= 0x40 && b2 <= 0x96)) {
				sjis_kana++;
			}
			prev = 0;
			p += b2 ? 2 : 1;
		} else {
			uint8_t b = *p;
			if (b == 0xb0 && prev >= 0xb1 && prev <= 0xdf) {
				hankaku_kata_marks++;
			} else if (b == 0xde && (prev == 0xb3 || (prev >= 0xb6 && prev <= 0xc4) || (prev >= 0xca && prev <= 0xce))) {
				hankaku_voiced++;
				hankaku_kata_marks++;
			} else if (b == 0xdf && prev >= 0xca && prev <= 0xce) {
				hankaku_voiced++;
				hankaku_kata_marks++;
			} else if (b == 0xaf && prev >= 0xb1 && prev <= 0xdd && p[1] >= 0xb1 && p[1] <= 0xdd) {
				hankaku_kata_marks++;
			}
			prev = b;
			p++;
		}
	}
	p = src;
	while (*p) {
		if (*p < 0x80) {
			p++;
		} else if (*p >= 0x81 && *p <= 0xfe) {
			uint8_t b2 = p[1];
			if (b2 < 0x40 || b2 > 0xfe || b2 == 0x7f || gbk_to_unicode[*p - 0x81][b2 - 0x40] == 0) {
				p++;
			} else {
				if (*p >= 0xa1 && *p <= 0xf7 && b2 >= 0xa1 && b2 <= 0xfe) {
					gb2312_valid++;
					if ((*p == 0xa1 && (b2 == 0xa2 || b2 == 0xa3 || b2 == 0xb0 || b2 == 0xb1 || b2 == 0xb6 || b2 == 0xb7)) ||
						(*p == 0xa3 && (b2 == 0xa1 || b2 == 0xac || b2 == 0xba || b2 == 0xbf))) {
						gb2312_punct++;
					}
				} else if (*p >= 0xa1 && b2 >= 0x40 && b2 <= 0x7e) {
					gbk_low_trail++;
				}
				p += 2;
			}
		} else {
			p++;
		}
	}
	if (gbk_low_trail > gb2312_valid)
		return false;
	if (sjis_err <= gbk_err) {
		// Pure GB2312 sentences whose bytes fall in 0xA1..0xDF parse as 1-byte halfwidth katakana in SJIS
		// with sjis_err == 0; accept on a tie when GB2312 punctuation is present, no voiced halfwidth
		// katakana (ﾞ/ﾟ) appear, and isolated apparent marks (e.g. '冒' = C3 B0) stay rare.
		return gbk_err == 0 && sjis_kana == 0 && gb2312_valid >= 4 &&
			gb2312_punct > 0 && hankaku_voiced == 0 && hankaku_kata_marks < gb2312_valid / 2;
	}
	if (gbk_err > 0 && (gb2312_valid < 4 || sjis_err <= gbk_err * 2))
		return false;
	return gb2312_valid >= 2 && gb2312_valid > sjis_kana;
}

static bool sco_byte_in_set(uint8_t b, const char *set) {
	return b != 0 && strchr(set, (int)b) != NULL;
}

static bool sco_is_valid_cmd_at(const uint8_t *sco, int pos, int page_size) {
	if (pos >= page_size)
		return true;
	uint8_t c0 = sco[pos];
	if (c0 == 0x20 || c0 >= 0x80)
		return true;
	bool has_c1 = (pos + 1 < page_size);
	uint8_t c1 = has_c1 ? sco[pos + 1] : 0;

	switch (c0) {
	case 0x00:
	case 0x0f: // BREAKPOINT
	case 0x10:
	case 0x11:
	case 0x12:
	case 0x13:
	case 0x14:
	case 0x15:
	case 0x16:
	case 0x17:
	case '!':
	case '#':
	case '$':
	case '%':
	case '&':
	case '@':
	case '>':
	case 'A':
	case 'F':
	case 'H':
	case 'O':
	case 'R':
	case 'T':
	case 'X':
	case 'Y':
	case '\\':
	case ']':
	case '{':
	case '~':
		return true;
	case '<':
		return !has_c1 || c1 == 0 || c1 == 1;
	case '/':
		return !has_c1 || c1 <= 0x8c;
	case 'B':
		if (!has_c1) return true;
		return (c1 <= 4) || (c1 >= 10 && c1 <= 14) || (c1 >= 21 && c1 <= 24) || (c1 >= 31 && c1 <= 34);
	case 'C':
		return !has_c1 || sco_byte_in_set(c1, "BCDEFKLMPSTUVXYZ");
	case 'D':
		return !has_c1 || sco_byte_in_set(c1, "CISRF");
	case 'E':
		return !has_c1 || sco_byte_in_set(c1, "SCGMN");
	case 'G':
		if (!has_c1) return true;
		return c1 == 0 || c1 == 1 || c1 == 'S' || c1 == 'X';
	case 'I':
		return !has_c1 || sco_byte_in_set(c1, "KMCZXYGE");
	case 'J':
		if (!has_c1) return true;
		return c1 <= 4;
	case 'K':
		return !has_c1 || sco_byte_in_set(c1, "IKNPQRW");
	case 'L':
		return !has_c1 || sco_byte_in_set(c1, "CDPTELHX");
	case 'M':
		return !has_c1 || sco_byte_in_set(c1, "ACDEFGHIJLMNPSTVZ");
	case 'N':
		return !has_c1 || sco_byte_in_set(c1, "+-*/><=\\&|^~BCIPROTD");
	case 'P':
		return !has_c1 || sco_byte_in_set(c1, "CDFGNPWST");
	case 'Q':
		return !has_c1 || sco_byte_in_set(c1, "CDEP");
	case 'S':
		return !has_c1 || sco_byte_in_set(c1, "CGLMOPQRSTUVWXI");
	case 'U':
		return !has_c1 || sco_byte_in_set(c1, "CDRSGP");
	case 'V':
		return !has_c1 || sco_byte_in_set(c1, "CPSGHFVRWEZXTBIAJ");
	case 'W':
		return !has_c1 || sco_byte_in_set(c1, "WVXZ");
	case 'Z':
		return !has_c1 || sco_byte_in_set(c1, "CMSBHWLEFDTUZGIAKR");
	default:
		return false;
	}
}

static int sco_scan_message_end(const uint8_t *sco, int start, int page_size,
								CharacterEncoding enc, uint8_t *probe, size_t probe_cap) {
	int p = start;
	size_t n = 0;
	bool probe_full = false;
	while (p < page_size) {
		uint8_t b = sco[p];
		if (b != 0x20 && b < 0x80)
			break;
		int step = 1;
		if (b != 0x20) {
			if (enc == GBK) {
				if (CHECKGBK1BYTE(b) && p + 1 < page_size)
					step = 2;
			} else if (enc == SHIFT_JIS) {
				if ((b >= 0xe0 || b < 0xa0) && p + 1 < page_size)
					step = 2;
			}
		}
		if (probe && !probe_full) {
			if (n + (size_t)step < probe_cap) {
				for (int i = 0; i < step; i++)
					probe[n++] = sco[p + i];
			} else {
				probe_full = true;
			}
		}
		p += step;
	}
	if (probe && probe_cap > 0)
		probe[n] = '\0';
	return p;
}

static bool sco_scan_valid_utf8(const uint8_t *sco, int start, int page_size, int *out_end) {
	int p = start;
	while (p < page_size) {
		uint8_t b = sco[p];
		if (b == 0x20) {
			p++;
			continue;
		}
		if (b < 0x80)
			break;
		if (b >= 0xc2 && b <= 0xdf) {
			if (p + 1 >= page_size || (sco[p + 1] & 0xc0) != 0x80)
				return false;
			p += 2;
		} else if (b >= 0xe0 && b <= 0xef) {
			if (p + 2 >= page_size ||
			    (sco[p + 1] & 0xc0) != 0x80 || (sco[p + 2] & 0xc0) != 0x80)
				return false;
			if ((b == 0xe0 && sco[p + 1] < 0xa0) || (b == 0xed && sco[p + 1] >= 0xa0))
				return false;
			p += 3;
		} else if (b >= 0xf0 && b <= 0xf4) {
			if (p + 3 >= page_size ||
			    (sco[p + 1] & 0xc0) != 0x80 || (sco[p + 2] & 0xc0) != 0x80 ||
			    (sco[p + 3] & 0xc0) != 0x80)
				return false;
			if ((b == 0xf0 && sco[p + 1] < 0x90) || (b == 0xf4 && sco[p + 1] > 0x8f))
				return false;
			p += 4;
		} else {
			return false;
		}
	}
	if (out_end)
		*out_end = p;
	return true;
}

// True when the run [start, end) ends on a GB2312 character (lead 0xa1-0xf7, trail 0xa1-0xfe)
// rather than on a GBK extension pair.
static bool sco_run_ends_with_gb2312(const uint8_t *sco, int start, int end) {
	return end - start >= 2 &&
	       sco[end - 2] >= 0xa1 && sco[end - 2] <= 0xf7 &&
	       sco[end - 1] >= 0xa1 && sco[end - 1] <= 0xfe;
}

CharacterEncoding cjk_detect_sco_message_encoding(CharacterEncoding active_enc,
												  const uint8_t *sco,
												  int start,
												  int page_size) {
	if (!sco || start < 0 || start >= page_size || active_enc == SHIFT_JIS)
		return active_enc;

	if (active_enc == UTF8) {
		int utf8_end = start;
		if (sco_scan_valid_utf8(sco, start, page_size, &utf8_end) &&
		    sco_is_valid_cmd_at(sco, utf8_end, page_size)) {
			return UTF8;
		}
		uint8_t sjis_probe[512];
		uint8_t gbk_probe[512];
		int sjis_end = sco_scan_message_end(sco, start, page_size, SHIFT_JIS, sjis_probe, sizeof(sjis_probe));
		int gbk_end = sco_scan_message_end(sco, start, page_size, GBK, gbk_probe, sizeof(gbk_probe));
		bool sjis_ok = sco_is_valid_cmd_at(sco, sjis_end, page_size);
		bool gbk_ok = sco_is_valid_cmd_at(sco, gbk_end, page_size);
		if (gbk_ok && !sjis_ok)
			return GBK;
		if (sjis_ok && !gbk_ok)
			return SHIFT_JIS;
		return cjk_looks_like_gbk(gbk_probe) ? GBK : SHIFT_JIS;
	}

	if (active_enc == GBK) {
		uint8_t gbk_probe[512];
		int gbk_end = sco_scan_message_end(sco, start, page_size, GBK, gbk_probe, sizeof(gbk_probe));
		int sjis_end = sco_scan_message_end(sco, start, page_size, SHIFT_JIS, NULL, 0);
		if (gbk_end == sjis_end)
			return GBK;

		bool gbk_ok = sco_is_valid_cmd_at(sco, gbk_end, page_size);
		bool sjis_ok = sco_is_valid_cmd_at(sco, sjis_end, page_size);
		if (!gbk_ok && sjis_ok)
			return SHIFT_JIS;

		// If GBK stops early inside a longer Shift-JIS run on a single-byte command
		// ('R'/'A' — e.g. trail byte 0x52 of Shift-JIS 'コ' or 0x41 of Shift-JIS '、'
		// after odd halfwidth katakana), only keep GBK when the current run is strong GBK
		// ending on a real GB2312 character; otherwise if GBK continuation immediately
		// hits an invalid command inside the same Shift-JIS run, recover as Shift-JIS.
		if (gbk_ok && sjis_ok && gbk_end < sjis_end &&
		    (sco[gbk_end] == 'R' || sco[gbk_end] == 'A') &&
		    gbk_end + 1 < sjis_end &&
		    (sco[gbk_end + 1] == 0x20 || sco[gbk_end + 1] >= 0x80)) {
			if (!(sco_run_ends_with_gb2312(sco, start, gbk_end) && cjk_looks_like_gbk(gbk_probe))) {
				int next_gbk_end = sco_scan_message_end(sco, gbk_end + 1, page_size, GBK, NULL, 0);
				if (!sco_is_valid_cmd_at(sco, next_gbk_end, page_size))
					return SHIFT_JIS;
			}
		}
	}

	return active_enc;
}

bool cjk_sco_probe_is_gbk(const uint8_t *sco, int start, int page_size) {
	if (!sco || start < 0 || start >= page_size)
		return false;
	uint8_t gbk_probe[512];
	int gbk_end = sco_scan_message_end(sco, start, page_size, GBK, gbk_probe, sizeof(gbk_probe));
	if (!sco_is_valid_cmd_at(sco, gbk_end, page_size))
		return false;
	if (cjk_detect_sco_message_encoding(GBK, sco, start, page_size) != GBK)
		return false;
	// The probe stops where the GBK run stops. When GBK ends on an extension pair (trail byte
	// below 0xA1) whose trail byte Shift-JIS reads as a lead (e.g. 0xb6 0x81 then '？' 0x81 0x48),
	// that Shift-JIS character is cut in half and its lone lead scores as an error the text does
	// not have. Add the next byte, which completes it; nothing further is scored. A GBK run
	// always stops on a byte below 0x80, so both scorings ignore that byte unless it follows a
	// Shift-JIS lead. A run ending on a GB2312 character keeps the probe as is, as in
	// cjk_detect_sco_message_encoding().
	size_t n = strlen((const char *)gbk_probe);
	if ((int)n == gbk_end - start && gbk_end < page_size && n + 1 < sizeof(gbk_probe) &&
	    !sco_run_ends_with_gb2312(sco, start, gbk_end)) {
		gbk_probe[n] = sco[gbk_end];
		gbk_probe[n + 1] = '\0';
	}
	return cjk_looks_like_gbk(gbk_probe);
}

/* src 内に半角カナもしくはASCII文字があるかどうか */
bool sjis_has_hankaku(const uint8_t *src) {
	while(*src) {
		if (CHECKSJIS1BYTE(*src)) {
			src++;
		} else {
			return true;
		}
		src++;
	}
	return false;
}

/* src 内に 全角文字があるかどうか */
bool sjis_has_zenkaku(const uint8_t *src) {
	while(*src) {
		if (CHECKSJIS1BYTE(*src)) {
			return true;
		}
		src++;
	}
	return false;
}

static bool unicode_is_halfwidth(int cp) {
	if (cp <= 0x7f)
		return true;
	if (cp >= 0x00c0 && cp <= 0x024f && cp != 0x00d7 && cp != 0x00f7)
		return true;
	if (cp >= 0x0370 && cp <= 0x04ff)
		return true;
	if (cp >= 0xff61 && cp <= 0xff9f)
		return true;
	return false;
}

bool cjk_has_hankaku(const uint8_t *src, CharacterEncoding enc) {
	if (enc == UTF8) {
		const char *s = (const char *)src;
		while (*s) {
			int cp = utf8_next_codepoint(&s);
			if (unicode_is_halfwidth(cp))
				return true;
		}
		return false;
	}
	while (*src) {
		if (CHECKCJK1BYTE(*src, enc)) {
			if (!src[1])
				return false;
			src += 2;
		} else {
			return true;
		}
	}
	return false;
}

bool cjk_has_zenkaku(const uint8_t *src, CharacterEncoding enc) {
	if (enc == UTF8) {
		const char *s = (const char *)src;
		while (*s) {
			int cp = utf8_next_codepoint(&s);
			if (!unicode_is_halfwidth(cp))
				return true;
		}
		return false;
	}
	while (*src) {
		if (CHECKCJK1BYTE(*src, enc))
			return true;
		src++;
	}
	return false;
}

int utf8_next_codepoint(const char **msg) {
	int code;
	const unsigned char *s = (const unsigned char *)*msg;

	if (*s <= 0x7f) {
		code = *s++;
	} else if (*s <= 0xbf) {
		// Invalid UTF-8 sequence
		code = '?';
		s++;
	} else if (*s <= 0xdf) {
		if ((s[1] & 0xc0) != 0x80) {
			code = 0xfffd;
			s++;
		} else {
			code = (s[0] & 0x1f) << 6 | (s[1] & 0x3f);
			s += 2;
		}
	} else if (*s <= 0xef) {
		if ((s[1] & 0xc0) != 0x80 || (s[2] & 0xc0) != 0x80) {
			code = 0xfffd;
			s++;
		} else {
			code = (s[0] & 0xf) << 12 | (s[1] & 0x3f) << 6 | (s[2] & 0x3f);
			s += 3;
		}
	} else if (*s <= 0xf7) {
		if ((s[1] & 0xc0) != 0x80 || (s[2] & 0xc0) != 0x80 || (s[3] & 0xc0) != 0x80) {
			code = 0xfffd;
			s++;
		} else {
			code = (s[0] & 0x7) << 18 | (s[1] & 0x3f) << 12 | (s[2] & 0x3f) << 6 | (s[3] & 0x3f);
			s += 4;
		}
	} else {
		code = 0xfffd;  // REPLACEMENT CHARACTER
		s++;
		while (0x80 <= *s && *s <= 0xbf)
			s++;
	}
	*msg = (const char *)s;
	return code;
}

// strGetCharType should use the same display columns as strGetLengthASCII.
int cjk_char_width(const char *s, CharacterEncoding enc) {
	if (!s || !*s)
		return 0;
	if (enc == UTF8)
		return unicode_is_halfwidth(utf8_next_codepoint(&s)) ? 1 : 2;
	return advance_char(s, enc) - s;
}

int cjk_display_width(const char *s, CharacterEncoding enc) {
	if (!s)
		return 0;
	if (enc != UTF8)
		return (int)strlen(s);
	int width = 0;
	while (*s) {
		int cp = utf8_next_codepoint(&s);
		if (unicode_is_halfwidth(cp))
			width += 1;
		else
			width += 2;
	}
	return width;
}

char *advance_char(const char *s, CharacterEncoding e) {
	switch (e) {
	case SHIFT_JIS:
		return (char *)s + ((CHECKSJIS1BYTE(*s) && *(s + 1)) ? 2 : 1);
	case GBK:
		return (char *)s + ((CHECKGBK1BYTE(*s) && (unsigned char)s[1] >= 0x40) ? 2 : 1);
	case UTF8:
		while (UTF8_TRAIL_BYTE(*++s))
			;
		return (char *)s;
	}
	return NULL;
}
