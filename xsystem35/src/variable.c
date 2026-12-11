/*
 * variable.c  変数管理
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
/* $Id: variable.c,v 1.15 2002/09/18 13:16:22 chikama Exp $ */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "portab.h"
#include "system.h"
#include "utfsjis.h"
#include "variable.h"

// SYSVAR_MAX and SYSVARLONG_MAX are defined in variable.h
#define STRVAR_MAX 5000

#define PAGE_MAX 256

typedef struct {
	vmvar_t *pointvar;
	int page;
	int offset;
} VariableAttributes;

/* システム変数 */
vmvar_t sysVar[SYSVAR_MAX];
/* 配列変数の情報 */
static VariableAttributes attributes[SYSVAR_MAX];
static struct {
	int *vars;
	int count;
	int cap;
} page_bindings[PAGE_MAX];

static void page_binding_remove(int page, int datavar) {
	if (page <= 0 || page >= PAGE_MAX)
		return;
	int n = page_bindings[page].count;
	int *v = page_bindings[page].vars;
	for (int i = 0; i < n; i++) {
		if (v[i] == datavar) {
			v[i] = v[n - 1];
			page_bindings[page].count = n - 1;
			return;
		}
	}
}

static void page_binding_add(int page, int datavar) {
	if (page <= 0 || page >= PAGE_MAX)
		return;
	if (page_bindings[page].count >= page_bindings[page].cap) {
		int new_cap = page_bindings[page].cap ? page_bindings[page].cap * 2 : 16;
		int *nv = realloc(page_bindings[page].vars, (size_t)new_cap * sizeof(int));
		if (!nv)
			NOMEMERR();
		page_bindings[page].vars = nv;
		page_bindings[page].cap = new_cap;
	}
	page_bindings[page].vars[page_bindings[page].count++] = datavar;
}
/* 配列本体 */
struct VarPage varPage[PAGE_MAX];
/* 64bit変数 */
double longVar[SYSVARLONG_MAX];
/* 文字列変数 */
static char **strVar;
static int strvar_cnt;

// Encoding of string variables
static CharacterEncoding encoding = SHIFT_JIS;
// Variable name table (defined in System39.ain)
static int varname_cnt;
static char **varnames;

void v_set_encoding(CharacterEncoding e) {
	encoding = e;
}

void v_set_names(int count, char **names) {
	varname_cnt = count;
	varnames = names;
}

const char *v_name(int var) {
	if (var < varname_cnt)
		return varnames[var];
	static char buf[10];
	sprintf(buf, "VAR%d", var);
	return buf;
}

static char *advance(const char *s, int n) {
	while (*s && n > 0) {
		s = advance_char(s, encoding);
		n--;
	}
	return (char *)s;
}

vmvar_t *v_ref_indexed(int var, int index, struct VarRef *ref) {
	VariableAttributes *attr = &attributes[var];
	int page = attr->page;

	if (page == 0) {
		if (index < 0)
			index = 0;
		// If VAR_n is not an array variable, VAR_n[i] points to VAR_(n+i).
		index += var;
		if (ref) {
			ref->var = var;
			ref->page = page;
			ref->index = index;
		}
		if (index >= SYSVAR_MAX)
			return NULL;
		return sysVar + index;
	}

	if (index < 0)  // Implicit array access
		index = *attr->pointvar;

	index += attr->offset;
	if (ref) {
		ref->var = var;
		ref->page = page;
		ref->index = index;
	}
	if (index >= varPage[page].size)
		return NULL;
	return varPage[page].value + index;
}

int v_boundSliceSize(const struct VarRef *ref) {
	if (!ref || ref->page <= 0 || ref->page >= PAGE_MAX || !varPage[ref->page].value)
		return 0;
	int start = ref->index;
	int end = varPage[ref->page].size;
	if (start < 0 || start >= end)
		return 0;
	int count = page_bindings[ref->page].count;
	const int *vars = page_bindings[ref->page].vars;
	for (int j = 0; j < count; j++) {
		int off = attributes[vars[j]].offset;
		if (off > start && off < end)
			end = off;
	}
	return end - start;
}

// DC command
bool v_allocatePage(int page, int size, bool saveflag) {
	if (page <  0 || page >= PAGE_MAX) { return false; }
	if (size <= 0 || size > 65536)     { return false; }

	if (page != 0) {
		void *buf = varPage[page].value;
		if (buf != NULL)
			buf = realloc(buf, size * sizeof(vmvar_t));
		else
			buf = calloc(size, sizeof(vmvar_t));
		if (!buf)
			NOMEMERR();
		varPage[page].value = buf;
	}

	varPage[page].size     = size;
	varPage[page].saveflag = saveflag;
	
	return true;
}

// DS command
// SYSTEM35.EXE (0x423a53) stores the binding before it looks at the page, so a
// binding to a page that a later DC allocates still works. Pastel Chime binds
// var602 to page 20 before it allocates page 20. Indexes past the page size,
// including every index of a page not allocated yet, resolve to NULL.
bool v_bindArray(int datavar, vmvar_t *pointvar, int offset, int page) {
	if (datavar <  0 || datavar >= SYSVAR_MAX) { return false; }
	if (page    <= 0 || page    >= PAGE_MAX)   { return false; }
	if (offset  <  0)                          { return false; }

	int old_page = attributes[datavar].page;
	if (old_page != page) {
		if (old_page > 0)
			page_binding_remove(old_page, datavar);
		page_binding_add(page, datavar);
	}
	attributes[datavar].pointvar = pointvar;
	attributes[datavar].page     = page;
	attributes[datavar].offset   = offset;
	return true;
}

// DR command
bool v_unbindArray(int datavar) {
	if (datavar < 0 || datavar >= SYSVAR_MAX)
		return true;
	int old_page = attributes[datavar].page;
	if (old_page > 0)
		page_binding_remove(old_page, datavar);
	attributes[datavar].page = 0;
	return true;
}

int v_boundPage(int datavar) {
	if (datavar < 0 || datavar >= SYSVAR_MAX)
		return 0;
	int page = attributes[datavar].page;
	if (page <= 0 || page >= PAGE_MAX || !varPage[page].value)
		return 0;
	return page;
}

// DI command
void v_getPageStatus(int page, vmvar_t *in_use, vmvar_t *size) {
	if (page == 0) {
		*in_use = false;
		*size = 1;  // why...
	} else if (page >= PAGE_MAX) {
		*in_use = false;
		*size = 0;
	} else {
		*in_use = varPage[page].value != NULL;
		*size = varPage[page].size & 0xffff;
	}
}

/* 文字列変数の再初期化 */
void svar_init(int max_index) {
	for (int i = max_index + 1; i < strvar_cnt; i++) {
		if (strVar[i])
			free(strVar[i]);
	}
	strVar = realloc(strVar, (max_index + 1) * sizeof(char *));
	if (strVar == NULL) {
		NOMEMERR();
	}
	for (int i = strvar_cnt; i <= max_index; i++)
		strVar[i] = NULL;
	strvar_cnt = max_index + 1;
}

int svar_maxindex(void) {
	return strvar_cnt - 1;
}

/* 変数の初期化 */
void v_init(void) {
	varPage[0].value = sysVar;
	varPage[0].size = SYSVAR_MAX;
	varPage[0].saveflag = true;
	svar_init(STRVAR_MAX - 1);
}

void v_reset(void) {
	memset(sysVar, 0, sizeof(sysVar));
	memset(attributes, 0, sizeof(attributes));
	for (int p = 0; p < PAGE_MAX; p++)
		page_bindings[p].count = 0;
	memset(longVar, 0, sizeof(longVar));

	for (int i = 1; i < PAGE_MAX; i++) {
		if (varPage[i].value)
			free(varPage[i].value);
	}
	memset(varPage, 0, sizeof(varPage));

	for (int i = 0; i < strvar_cnt; i++) {
		if (strVar[i]) {
			free(strVar[i]);
			strVar[i] = NULL;
		}
	}
	v_init();
}

/* 文字変数への代入 */
void svar_set(int no, const char *str) {
	if ((unsigned)no >= strvar_cnt) {
		WARNING("string index out of range: %d", no);
		return;
	}
	char *copy = strdup(str);
	if (strVar[no])
		free(strVar[no]);
	strVar[no] = copy;
}

void svar_copy(int dstno, int dstpos, int srcno, int srcpos, int len) {
	if ((unsigned)dstno >= strvar_cnt) {
		WARNING("string index out of range: %d", dstno);
		return;
	}
	if (!strVar[dstno])
		strVar[dstno] = strdup("");

	char *buf = NULL;
	const char *src;
	if (srcno == dstno)
		src = buf = strdup(strVar[srcno]);
	else
		src = svar_get(srcno);

	dstpos = advance(strVar[dstno], dstpos) - strVar[dstno];  // #chars -> #bytes
	src = advance(src, srcpos);
	len = advance(src, len) - src;  // #chars -> #bytes

	strVar[dstno] = realloc(strVar[dstno], dstpos + len + 1);
	strncpy(strVar[dstno] + dstpos, src, len);
	strVar[dstno][dstpos + len] = '\0';

	if (buf)
		free(buf);
}

/* 文字変数への接続 */
void svar_append(int no, const char *str) {
	if ((unsigned)no >= strvar_cnt) {
		WARNING("string index out of range: %d", no);
		return;
	}
	if (!strVar[no]) {
		strVar[no] = strdup(str);
		return;
	}
	size_t len1 = strlen(strVar[no]);
	size_t len2 = strlen(str);
	char *buf = malloc(len1 + len2 + 1);
	if (!buf)
		return;
	memcpy(buf, strVar[no], len1);
	memcpy(buf + len1, str, len2);
	buf[len1 + len2] = '\0';
	free(strVar[no]);
	strVar[no] = buf;
}

/* 文字変数の長さ */
size_t svar_length(int no) {
	const char *s = svar_get(no);

	int c = 0;
	while (*s) {
		s = advance_char(s, encoding);
		c++;
	}
	return c;
}

/* Width of a string (2 for full-width characters, 1 for half-width) */
int svar_width(int no) {
	return cjk_display_width(svar_get(no), encoding);
}

/* 文字変数そのもの */
const char *svar_get(int no) {
	if ((unsigned)no >= strvar_cnt) {
		WARNING("string index out of range: %d", no);
		return "";
	}
	return strVar[no] ? strVar[no] : "";
}

static const char *find_substring_cjk(const char *haystack, const char *needle, size_t needle_len) {
	if (!haystack || !needle || needle_len == 0)
		return haystack;
	for (const char *p = haystack; *p; p = advance_char(p, encoding)) {
		if (strncmp(p, needle, needle_len) == 0)
			return p;
	}
	return NULL;
}

int svar_find(int no, int start, const char *str) {
	if ((unsigned)no >= strvar_cnt) {
		WARNING("string index out of range: %d", no);
		return -1;
	}
	if (!*str)
		return 0;
	if (!strVar[no])
		return -1;
	const char *p = advance(strVar[no], start);
	const char *found = find_substring_cjk(p, str, strlen(str));
	if (!found)
		return -1;
	int n = 0;
	while (p < found) {
		p = advance_char(p, encoding);
		n++;
	}
	return n;
}

void svar_fromVars(int no, const vmvar_t *vars) {
	if ((unsigned)no >= strvar_cnt) {
		WARNING("string index out of range: %d", no);
		return;
	}
	if (encoding == UTF8) {
		size_t len = 0;
		for (const vmvar_t *c = vars; *c; c++) {
			uint16_t cp = (uint16_t)*c;
			if (cp <= 0x7f)
				len += 1;
			else if (cp <= 0x7ff)
				len += 2;
			else
				len += 3;
		}
		if (strVar[no])
			free(strVar[no]);
		uint8_t *p = malloc(len + 1);
		strVar[no] = (char *)p;
		for (const vmvar_t *v = vars; *v; v++) {
			uint16_t cp = (uint16_t)*v;
			if (cp <= 0x7f) {
				*p++ = (uint8_t)cp;
			} else if (cp <= 0x7ff) {
				*p++ = (uint8_t)(0xc0 | (cp >> 6));
				*p++ = (uint8_t)(0x80 | (cp & 0x3f));
			} else {
				*p++ = (uint8_t)(0xe0 | (cp >> 12));
				*p++ = (uint8_t)(0x80 | ((cp >> 6) & 0x3f));
				*p++ = (uint8_t)(0x80 | (cp & 0x3f));
			}
		}
		*p = '\0';
		return;
	}
	int len = 0;
	for (const vmvar_t *c = vars; *c; c++)
		len += (*c < 256) ? 1 : 2;

	if (strVar[no])
		free(strVar[no]);
	char *p = strVar[no] = malloc(len + 1);

	for (const vmvar_t *v = vars; *v; v++) {
		if (*v < 256) {
			*p++ = *v;
		} else {
			*p++ = *v & 0xff;
			*p++ = *v >> 8;
		}
	}
	*p = '\0';
}

int svar_toVars(int no, vmvar_t *vars) {
	if ((unsigned)no >= strvar_cnt) {
		WARNING("string index out of range: %d", no);
		return 0;
	}
	if (!strVar[no]) {
		*vars = 0;
		return 1;
	}

	int count = 0;
	if (encoding == UTF8) {
		const char *p = strVar[no];
		while (*p) {
			int cp = utf8_next_codepoint(&p);
			if (cp <= 0 || cp > 0xffff)
				cp = 0xfffd;
			vars[count++] = (vmvar_t)cp;
		}
		vars[count++] = 0;
		return count;
	}

	for (const char *p = strVar[no]; *p; p++, count++) {
		vars[count] = *p & 0xff;
		if (CHECKCJK1BYTE(*p, encoding) && *(p + 1))
			vars[count] |= (*++p & 0xff) << 8;
	}
	vars[count++] = 0;
	return count;
}

int svar_getCharType(int no, int pos) {
	const char *p = svar_get(no);
	for (; *p && pos > 0; pos--)
		p = advance_char(p, encoding);
	if (!*p)
		return 0;
	return advance_char(p, encoding) - p > 1 ? 2 : 1;
}

void svar_replaceAll(int no, int pattern, int replacement) {
	const char *pat_orig = svar_get(pattern);
	if (!*pat_orig)
		return;
	if ((unsigned)no >= strvar_cnt) {
		WARNING("string index out of range: %d", no);
		return;
	}
	if (!strVar[no])
		return;
	char *pat = strdup(pat_orig);
	char *repl = strdup(svar_get(replacement));
	size_t pat_len = strlen(pat);
	char *src = strVar[no];
	strVar[no] = NULL;

	char *start = src;
	const char *found;
	while ((found = find_substring_cjk(start, pat, pat_len))) {
		char *f = (char *)found;
		char bak = *f;
		*f = '\0';
		svar_append(no, start);
		*f = bak;
		svar_append(no, repl);
		start = f + pat_len;
	}
	svar_append(no, start);
	free(src);
	free(pat);
	free(repl);
}
