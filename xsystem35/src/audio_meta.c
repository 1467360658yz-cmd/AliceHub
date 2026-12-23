/*
 * audio_meta.c: BGI (BGM information) / WAI (wave information) parser
 *
 * Copyright (C) 1997-1998 Masaki Chikama (Wren) <chikama@kasumi.ipl.mech.nagoya-u.ac.jp>
 *               1998-                           <masaki-c@is.aist-nara.ac.jp>
 *               2021 kichikuou <KichikuouChrome@gmail.com>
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
#include "config.h"

#include <stdio.h>
#include <stdlib.h>

#include "portab.h"
#include "system.h"
#include "audio_meta.h"
#include "LittleEndian.h"

static int bgi_nfile;
static int bgi_cap;
static bgi_t *bgi_data;

static bool bgi_push(const bgi_t *entry) {
	if (bgi_nfile >= bgi_cap) {
		int next_cap = bgi_cap ? bgi_cap * 2 : 128;
		bgi_t *next = realloc(bgi_data, (size_t)next_cap * sizeof(*next));
		if (!next)
			return false;
		bgi_data = next;
		bgi_cap = next_cap;
	}
	bgi_data[bgi_nfile++] = *entry;
	return true;
}

static char *bgi_gets(char *buf, int n, FILE *fp, bool decrypt) {
	char *s = buf;
	int c = EOF;
	while (--n > 0 && (c = fgetc(fp)) != EOF) {
		if (decrypt)
			c = (c >> 4) | ((c & 0xf) << 4);
		*s++ = (char)c;
		if (c == '\n')
			break;
	}
	if (s == buf && c == EOF)
		return NULL;
	*s = '\0';
	return buf;
}

void bgi_clear(void) {
	free(bgi_data);
	bgi_data = NULL;
	bgi_nfile = 0;
	bgi_cap = 0;
}

static void bgi_parse_stream(FILE *fp, bool decrypt) {
	char buf[256];
	bool use_six_col = false;
	while (bgi_gets(buf, (int)sizeof(buf), fp, decrypt)) {
		bgi_t entry;
		int col5 = 0;
		if (sscanf(buf, " %d, %d, %d, %d, %d",
		           &entry.no, &entry.loopno, &entry.looptop, &entry.len, &col5) != 5) {
			continue;
		}
		if (col5 != -1) {
			use_six_col = true;
			break;
		}
		if (!bgi_push(&entry))
			return;
	}
	if (!use_six_col)
		return;

	bgi_nfile = 0;
	rewind(fp);
	while (bgi_gets(buf, (int)sizeof(buf), fp, decrypt)) {
		bgi_t entry;
		int channel = 0;
		int volume = 100;
		if (sscanf(buf, " %d, %d, %d, %d, %d, %d",
		           &entry.no, &entry.loopno, &entry.looptop, &entry.len,
		           &channel, &volume) != 6) {
			continue;
		}
		if (!bgi_push(&entry))
			return;
	}
}

bool bgi_read(const char *path) {
	bgi_clear();
	if (!path)
		return false;

	FILE *fp = fopen(path, "rb");
	if (!fp) {
		WARNING("Could not open %s", path);
		return false;
	}

	bgi_parse_stream(fp, true);
	if (bgi_nfile == 0) {
		rewind(fp);
		bgi_parse_stream(fp, false);
	}
	fclose(fp);
	return true;
}

bgi_t *bgi_find(int no) {
	for (int i = 0; i < bgi_nfile; i++) {
		if (bgi_data[i].no == no)
			return &bgi_data[i];
	}
	return NULL;
}

static int *wai_channels;
static int wai_count;

void wai_unload(void) {
	free(wai_channels);
	wai_channels = NULL;
	wai_count = 0;
}

void audio_meta_fini(void) {
	bgi_clear();
	wai_unload();
}

bool wai_load(const char *path) {
	wai_unload();
	if (!path)
		return false;

	FILE *fp = fopen(path, "rb");
	if (!fp)
		return false;

	uint8_t header[24];
	if (fread(header, 1, sizeof(header), fp) != sizeof(header) ||
		header[0] != 'X' || header[1] != 'I' || header[2] != '2' || header[3] != '\0')
	{
		WARNING("not WAI file");
		fclose(fp);
		return false;
	}

	int count = LittleEndian_getDW(header, 8);
	if (count <= 0) {
		WARNING("invalid WAI record count: %d", count);
		fclose(fp);
		return false;
	}

	int version = LittleEndian_getDW(header, 12);
	if (version != 3) {
		WARNING("unsupported WAI version: %d", version);
		fclose(fp);
		return false;
	}

	int *channels = calloc(count, sizeof(*channels));
	if (!channels) {
		fclose(fp);
		return false;
	}

	uint8_t record[12];
	for (int i = 0; i < count; i++) {
		if (fread(record, 1, sizeof(record), fp) != sizeof(record)) {
			WARNING("truncated WAI file");
			free(channels);
			fclose(fp);
			return false;
		}
		channels[i] = LittleEndian_getDW(record, 8);
	}

	fclose(fp);
	wai_channels = channels;
	wai_count = count;
	return true;
}

bool wai_loaded(void) {
	return wai_channels != NULL;
}

int wai_mixch(int no) {
	if (!wai_channels || no < 0 || no >= wai_count)
		return -1;
	return wai_channels[no];
}
