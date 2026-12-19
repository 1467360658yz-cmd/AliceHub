/*
 * s39ain.c  System39.ain read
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
*/
/* $Id: s39ain.c,v 1.9 2003/07/21 23:06:47 chikama Exp $ */

#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "portab.h"
#include "system.h"
#include "LittleEndian.h"
#include "s39ain.h"
#include "xsystem35.h"
#include "modules.h"
#include "nact.h"
#include "filecheck.h"
#include "utfsjis.h"

static bool s39ain_msg_is_valid_utf8(const uint8_t *s, bool *has_non_ascii) {
	while (*s) {
		if (*s < 0x80) {
			s++;
		} else if ((s[0] & 0xe0) == 0xc0 && s[0] >= 0xc2 && (s[1] & 0xc0) == 0x80) {
			*has_non_ascii = true;
			s += 2;
		} else if ((s[0] & 0xf0) == 0xe0 && (s[1] & 0xc0) == 0x80 && (s[2] & 0xc0) == 0x80) {
			if ((s[0] == 0xe0 && s[1] < 0xa0) || (s[0] == 0xed && s[1] >= 0xa0))
				return false;
			*has_non_ascii = true;
			s += 3;
		} else if ((s[0] & 0xf8) == 0xf0 && s[0] <= 0xf4 && (s[1] & 0xc0) == 0x80 && (s[2] & 0xc0) == 0x80 && (s[3] & 0xc0) == 0x80) {
			if ((s[0] == 0xf0 && s[1] < 0x90) || (s[0] == 0xf4 && s[1] >= 0x90))
				return false;
			*has_non_ascii = true;
			s += 4;
		} else {
			return false;
		}
	}
	return true;
}

static bool s39ain_read_cstr(unsigned char **p, const unsigned char *end, char **out) {
	if (*p >= end)
		return false;
	size_t rem = (size_t)(end - *p);
	const unsigned char *nul = memchr(*p, '\0', rem);
	if (!nul)
		return false;
	*out = (char *)(*p);
	*p = (unsigned char *)(nul + 1);
	return true;
}

static bool s39ain_read_u32(unsigned char **p, const unsigned char *end, uint32_t *out) {
	if ((size_t)(end - *p) < 4)
		return false;
	*out = (uint32_t)LittleEndian_getDW(*p, 0);
	*p += 4;
	return true;
}

static bool s39ain_read_u16(unsigned char **p, const unsigned char *end, uint16_t *out) {
	if ((size_t)(end - *p) < 2)
		return false;
	*out = (uint16_t)LittleEndian_getW(*p, 0);
	*p += 2;
	return true;
}

void s39ain_fini(S39AIN *ain);

/*
  system39.ain の読み込み
*/
bool s39ain_init(const char *path_to_ain, S39AIN *ain) {
	FILE *fp;
	long len;
	char *buf = NULL;
	unsigned char *p, *end;
	bool has_vari = false;
	int i;

	if (!path_to_ain || !ain)
		return false;
	memset(ain, 0, sizeof(*ain));

	char *resolved_ain = fc_resolve_existing_path(path_to_ain);
	fp = fopen(resolved_ain ? resolved_ain : path_to_ain, "rb");
	free(resolved_ain);
	if (NULL == fp) {
		WARNING("fail to open %s", path_to_ain);
		return false;
	}

	if (fseek(fp, 0, SEEK_END) != 0) {
		fclose(fp);
		return false;
	}
	len = ftell(fp);
	if (len < 20 || len > 256L * 1024 * 1024) {
		WARNING("%s: invalid ain file size (%ld bytes)", path_to_ain, len);
		fclose(fp);
		return false;
	}
	if (fseek(fp, 0, SEEK_SET) != 0) {
		fclose(fp);
		return false;
	}
	buf = malloc((size_t)len + 4); /* +4 : VARI/MSGI... 拡張のため */
	if (!buf) {
		fclose(fp);
		return false;
	}
	if (fread(buf, (size_t)len, 1, fp) != 1) {
		WARNING("%s: %s", path_to_ain, strerror(errno));
		free(buf);
		fclose(fp);
		return false;
	}
	memset(buf + len, 0, 4);
	fclose(fp);

	p = (unsigned char *)buf;
	end = (unsigned char *)buf + (size_t)len;
	/* first check */
	if (0 != memcmp(p, "AIN", 3)) {
		WARNING("%s is not ain file", path_to_ain);
		free(buf);
		return false;
	}

	/* decode .ain file (thanx to Tajiri) */
	for (size_t k = 4; k < (size_t)len; k++) {
		unsigned char b = ((unsigned char)buf[k]) >> 6;
		unsigned char c = (unsigned char)(((unsigned char)buf[k]) << 2);
		buf[k] = (char)(b | c);
	}

	p = (unsigned char *)buf + 8;
	if ((size_t)(end - p) < 12 || 0 != memcmp(p, "HEL0", 4)) {
		WARNING("%s is illigal ain file", path_to_ain);
		free(buf);
		return false;
	}
	p += 8;
	uint32_t dllnum_u32 = 0;
	if (!s39ain_read_u32(&p, end, &dllnum_u32) ||
	    dllnum_u32 > (uint32_t)INT_MAX ||
	    (size_t)dllnum_u32 > (size_t)(end - p) / 5) {
		WARNING("%s: invalid DLL count (%u)", path_to_ain, dllnum_u32);
		goto err;
	}
	if (dllnum_u32 > 0) {
		ain->dll = calloc(dllnum_u32, sizeof(S39AIN_DLLINF));
		if (!ain->dll)
			goto err;
		ain->dllnum = (int)dllnum_u32;
	}

	for (i = 0; i < ain->dllnum; i++) {
		uint32_t fn_u32 = 0;
		if (!s39ain_read_cstr(&p, end, &ain->dll[i].name))
			goto err;
		if (!s39ain_read_u32(&p, end, &fn_u32) ||
		    fn_u32 > (uint32_t)INT_MAX ||
		    (size_t)fn_u32 > (size_t)(end - p) / 5)
			goto err;

		if (fn_u32 > 0) {
			ain->dll[i].function = calloc(fn_u32, sizeof(S39AIN_DLLFN));
			if (!ain->dll[i].function)
				goto err;
			ain->dll[i].function_num = (int)fn_u32;
		}
		for (int j = 0; j < ain->dll[i].function_num; j++) {
			uint32_t argc_u32 = 0;
			if (!s39ain_read_cstr(&p, end, &ain->dll[i].function[j].name))
				goto err;
			if (!s39ain_read_u32(&p, end, &argc_u32) ||
			    argc_u32 > (uint32_t)INT_MAX ||
			    (size_t)argc_u32 > (size_t)(end - p) / 4)
				goto err;

			if (argc_u32 > 0) {
				ain->dll[i].function[j].argv = malloc(sizeof(int) * (size_t)argc_u32);
				if (!ain->dll[i].function[j].argv)
					goto err;
				ain->dll[i].function[j].argc = (int)argc_u32;
			}
			for (int k = 0; k < ain->dll[i].function[j].argc; k++) {
				uint32_t arg_type = 0;
				if (!s39ain_read_u32(&p, end, &arg_type))
					goto err;
				ain->dll[i].function[j].argv[k] = (int)arg_type;
			}
			ain->dll[i].function[j].entrypoint = NULL;
		}
	}

	/* check FUNC */
	if ((size_t)(end - p) >= 4 && 0 == memcmp(p, "FUNC", 4)) {
		if ((size_t)(end - p) < 12)
			goto err;
		uint32_t fncnum_u32 = (uint32_t)LittleEndian_getDW(p, 8);
		p += 12;
		if (fncnum_u32 > (uint32_t)INT_MAX || (size_t)fncnum_u32 > (size_t)(end - p) / 7)
			goto err;
		if (fncnum_u32 > 0) {
			ain->fnc = calloc(fncnum_u32, sizeof(S39AIN_FUNCNAME));
			if (!ain->fnc)
				goto err;
			ain->fncnum = (int)fncnum_u32;
		}
		for (i = 0; i < ain->fncnum; i++) {
			uint16_t page = 0;
			uint32_t index = 0;
			if (!s39ain_read_cstr(&p, end, &ain->fnc[i].name) ||
			    !s39ain_read_u16(&p, end, &page) ||
			    !s39ain_read_u32(&p, end, &index))
				goto err;
			ain->fnc[i].page  = (int)page;
			ain->fnc[i].index = (int)index;
		}
	}

	/* check VARI */
	if ((size_t)(end - p) >= 4 && 0 == memcmp(p, "VARI", 4)) {
		if ((size_t)(end - p) < 12)
			goto err;
		uint32_t varnum_u32 = (uint32_t)LittleEndian_getDW(p, 8);
		p += 12;
		if (varnum_u32 > (uint32_t)INT_MAX || (size_t)varnum_u32 > (size_t)(end - p))
			goto err;
		if (varnum_u32 > 0) {
			ain->var = calloc(varnum_u32, sizeof(char *));
			if (!ain->var)
				goto err;
			ain->varnum = (int)varnum_u32;
		}
		for (i = 0; i < ain->varnum; i++) {
			if (!s39ain_read_cstr(&p, end, &ain->var[i]))
				goto err;
		}
		has_vari = true;
	}

	/* check MSGI */
	if ((size_t)(end - p) >= 4 && 0 == memcmp(p, "MSGI", 4)) {
		if ((size_t)(end - p) < 12)
			goto err;
		uint32_t msgnum_u32 = (uint32_t)LittleEndian_getDW(p, 8);
		p += 12;
		if (msgnum_u32 > (uint32_t)INT_MAX || (size_t)msgnum_u32 > (size_t)(end - p))
			goto err;
		if (msgnum_u32 > 0) {
			ain->msg = calloc(msgnum_u32, sizeof(char *));
			if (!ain->msg)
				goto err;
			ain->msgnum = (int)msgnum_u32;
		}
		for (i = 0; i < ain->msgnum; i++) {
			if (!s39ain_read_cstr(&p, end, &ain->msg[i]))
				goto err;
		}
	}

	if (has_vari)
		v_set_names(ain->varnum, ain->var);

	if (!sys_isCharacterEncodingLocked() && ain->msgnum > 0) {
		int sjis_err = 0, gbk_err = 0, gbk_valid = 0, gb2312_valid = 0;
		int utf8_non_ascii = 0, utf8_err = 0;
		int step = ain->msgnum > 2000 ? ain->msgnum / 2000 : 1;
		for (int m = 0; m < ain->msgnum; m += step) {
			const uint8_t *msg = (const uint8_t *)ain->msg[m];
			bool has_non_ascii = false;
			if (s39ain_msg_is_valid_utf8(msg, &has_non_ascii)) {
				if (has_non_ascii) utf8_non_ascii++;
			} else {
				utf8_err++;
			}
			cjk_score_sample(msg, &sjis_err, &gbk_err, &gbk_valid);
			for (const uint8_t *q = msg; *q;) {
				if (*q < 0x80) {
					q++;
				} else if (*q >= 0xa1 && *q <= 0xf7 && q[1] >= 0xa1 && q[1] <= 0xfe) {
					gb2312_valid++;
					q += 2;
				} else if (*q >= 0x81 && *q <= 0xfe && q[1] >= 0x40 && q[1] <= 0xfe && q[1] != 0x7f) {
					q += 2;
				} else {
					q++;
				}
			}
		}
		if (utf8_non_ascii > 0 && (utf8_err == 0 || (utf8_non_ascii >= 8 && utf8_non_ascii > utf8_err * 4)))
			sys_setDefaultCharacterEncoding(UTF8, false);
		else if (gb2312_valid >= 16 && gbk_valid > 0 && sjis_err > gbk_err)
			sys_setDefaultCharacterEncoding(GBK, false);
	}

	for (i = 0; i < ain->dllnum; i++)
		resolve_module(&ain->dll[i]);

#if defined(ALICEHUB_IOS) || defined(ALICEHUB_OHOS)
	ain->file_data = buf;
#endif
	return true;

err:
	WARNING("%s: corrupt or truncated ain file", path_to_ain);
#if defined(ALICEHUB_IOS) || defined(ALICEHUB_OHOS)
	ain->file_data = buf;
	s39ain_fini(ain);
#else
	s39ain_fini(ain);
	free(buf);
#endif
	return false;
}

void s39ain_fini(S39AIN *ain) {
	if (!ain)
		return;
	s39ain_reset(ain);
	if (ain->dll) {
		for (int i = 0; i < ain->dllnum; i++) {
			if (ain->dll[i].function) {
				for (int j = 0; j < ain->dll[i].function_num; j++)
					free(ain->dll[i].function[j].argv);
				free(ain->dll[i].function);
			}
		}
		free(ain->dll);
	}
	free(ain->fnc);
	free(ain->var);
	free(ain->msg);
#if defined(ALICEHUB_IOS) || defined(ALICEHUB_OHOS)
	free(ain->file_data);
#endif
	memset(ain, 0, sizeof(*ain));
}

void s39ain_reset(S39AIN *ain) {
	if (!ain || !ain->dll)
		return;
	for (int i = 0; i < ain->dllnum; i++) {
		if (ain->dll[i].reset)
			ain->dll[i].reset();
	}
}
