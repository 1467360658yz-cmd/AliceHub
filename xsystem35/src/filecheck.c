/*
 * filecheck.c  save/load file existance and kanjicode check 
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
/* $Id: filecheck.c,v 1.5 2006/04/21 16:40:48 chikama Exp $ */

#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <dirent.h>
#include <unistd.h>
#ifdef _WIN32
#include <direct.h>
#include <windows.h>
#endif

#include "filecheck.h"

static char *saveDataPath;

#ifndef _WIN32
static void fc_dir_cache_clear_all(void);
static void fc_dir_cache_invalidate_path(const char *path);
#endif

static char *get_fullpath(const char* dir, const char *filename) {
	char *fn = malloc(strlen(filename) + strlen(dir) + 3);
	if (fn == NULL) {
		return NULL;
	}
	strcpy(fn, dir);
	strcat(fn, "/");
	strcat(fn, filename);
	return fn;
}

#ifdef _WIN32

static int make_dir(const char *path)
{
	wchar_t wpath[PATH_MAX + 1];
	if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, wpath, PATH_MAX + 1)) {
		errno = EILSEQ;
		return -1;
	}
	return _wmkdir(wpath);
}

#else
#define make_dir(path) mkdir(path, S_IRWXU)
#endif

// Adapted from http://stackoverflow.com/a/2336245/119527
int mkdir_p(const char *path_utf8)
{
	if (!path_utf8 || !*path_utf8) {
		errno = EINVAL;
		return -1;
	}
	const size_t len = strlen(path_utf8);
	char path[PATH_MAX];
	char *p;

	errno = 0;

	// Copy string so its mutable
	if (len > sizeof(path)-1) {
		errno = ENAMETOOLONG;
		return -1;
	}
	strcpy(path, path_utf8);

	// Iterate the string, skipping any devoptab/drive prefix such as "sdmc:/".
	char *sep = strstr(path, ":/");
	for (p = sep ? sep + 2 : path + 1; *p; p++) {
		if (*p == '/') {
			// Temporarily truncate
			*p = '\0';

			if (make_dir(path) != 0) {
				if (errno != EEXIST)
					return -1;
			}

			*p = '/';
		}
	}

	if (make_dir(path) != 0) {
		if (errno != EEXIST)
			return -1;
	}

	return 0;
}

/* list up file in current directory */
/*   name : save/load directory      */
void fc_init(const char *name) {
	mkdir_p(name);
	free(saveDataPath);
	saveDataPath = strdup(name);
#ifndef _WIN32
	fc_dir_cache_clear_all();
#endif
}

void fc_fini(void) {
	free(saveDataPath);
	saveDataPath = NULL;
#ifndef _WIN32
	fc_dir_cache_clear_all();
#endif
}

#ifdef _WIN32

char *fc_resolve_existing_path(const char *path) {
	if (!path || !*path)
		return NULL;
	wchar_t wpath[PATH_MAX + 1];
	if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, wpath, PATH_MAX + 1) &&
	    _waccess(wpath, F_OK) == 0) {
		return strdup(path);
	}
	return NULL;
}

int fc_remove_case_variants(const char *canonical_path, bool keep_canonical, const char *backup_first_to) {
	(void)backup_first_to;
	if (!canonical_path || !*canonical_path || keep_canonical)
		return 0;
	wchar_t wpath[PATH_MAX + 1];
	if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, canonical_path, -1, wpath, PATH_MAX + 1) &&
	    _wunlink(wpath) == 0) {
		return 1;
	}
	return 0;
}

FILE *fopen_utf8(const char *path_utf8, char type) {
	wchar_t wpath[PATH_MAX + 1];
	if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path_utf8, -1, wpath, PATH_MAX + 1))
		return NULL;
	return _wfopen(wpath, type == 'r' ? L"rb" : L"wb");
}

char *fc_get_path(const char *fname_utf8) {
	return get_fullpath(saveDataPath ? saveDataPath : ".", fname_utf8);
}

bool fc_exists(const char *fname_utf8)
{
	char *path = fc_get_path(fname_utf8);
	wchar_t wpath[PATH_MAX + 1];
	bool result = false;
	if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, wpath, PATH_MAX + 1)) {
		result = _waccess(wpath, F_OK) != -1;
	}
	free(path);
	return result;
}

FILE *fc_open(const char *fname_utf8, char type) {
	char *path = fc_get_path(fname_utf8);
	if (type == 'w') {
		// Ensure the directory exists
		char *p = strrchr(path, '/');
		if (p) {
			*p = '\0';
			mkdir_p(path);
			*p = '/';
		}
	}
	FILE *fp = fopen_utf8(path, type);
	if (!fp && type == 'r') {
		fp = fopen_utf8(fname_utf8, type);
	}
	free(path);
	return fp;
}

#else // !_WIN32

#define FC_DIR_CACHE_MAX 16

typedef struct {
	char *name;
	uint32_t dir_order;
} fc_dir_entry;

typedef struct {
	char *dir_path;
	dev_t st_dev;
	ino_t st_ino;
	off_t st_size;
	nlink_t st_nlink;
	int64_t mtime_sec;
	int64_t mtime_nsec;
	int64_t ctime_sec;
	int64_t ctime_nsec;
	fc_dir_entry *entries;
	size_t nr_entries;
	uint64_t last_used;
} fc_dir_cache_entry;

static fc_dir_cache_entry fc_dir_cache[FC_DIR_CACHE_MAX];
static uint64_t fc_dir_cache_clock = 0;

static void fc_stat_stamp(const struct stat *st, int64_t *m_sec, int64_t *m_nsec,
		int64_t *c_sec, int64_t *c_nsec) {
#if defined(__APPLE__)
	*m_sec = (int64_t)st->st_mtimespec.tv_sec;
	*m_nsec = (int64_t)st->st_mtimespec.tv_nsec;
	*c_sec = (int64_t)st->st_ctimespec.tv_sec;
	*c_nsec = (int64_t)st->st_ctimespec.tv_nsec;
#elif !defined(__vita__) && ((defined(_POSIX_C_SOURCE) && _POSIX_C_SOURCE >= 200809L) || defined(_GNU_SOURCE) || defined(_DEFAULT_SOURCE))
	*m_sec = (int64_t)st->st_mtim.tv_sec;
	*m_nsec = (int64_t)st->st_mtim.tv_nsec;
	*c_sec = (int64_t)st->st_ctim.tv_sec;
	*c_nsec = (int64_t)st->st_ctim.tv_nsec;
#else
	*m_sec = (int64_t)st->st_mtime;
	*m_nsec = 0;
	*c_sec = (int64_t)st->st_ctime;
	*c_nsec = 0;
#endif
}

static void fc_dir_cache_clear_slot(fc_dir_cache_entry *e) {
	free(e->dir_path);
	for (size_t i = 0; i < e->nr_entries; i++)
		free(e->entries[i].name);
	free(e->entries);
	memset(e, 0, sizeof(*e));
}

static void fc_dir_cache_clear_all(void) {
	for (size_t i = 0; i < FC_DIR_CACHE_MAX; i++)
		fc_dir_cache_clear_slot(&fc_dir_cache[i]);
	fc_dir_cache_clock = 0;
}

static int fc_cmp_name_icase(const void *a, const void *b) {
	const fc_dir_entry *ea = (const fc_dir_entry *)a;
	const fc_dir_entry *eb = (const fc_dir_entry *)b;
	int cmp = strcasecmp(ea->name, eb->name);
	if (cmp != 0)
		return cmp;
	if (ea->dir_order < eb->dir_order)
		return -1;
	return ea->dir_order > eb->dir_order ? 1 : 0;
}

static const char *fc_dir_cache_bsearch(const fc_dir_cache_entry *e, const char *name) {
	size_t lo = 0, hi = e->nr_entries;
	while (lo < hi) {
		size_t mid = lo + (hi - lo) / 2;
		int cmp = strcasecmp(name, e->entries[mid].name);
		if (cmp == 0) {
			size_t start = mid;
			while (start > 0 && strcasecmp(name, e->entries[start - 1].name) == 0)
				start--;
			size_t end = mid + 1;
			while (end < e->nr_entries && strcasecmp(name, e->entries[end].name) == 0)
				end++;
			// Prefer an exact case match if present; otherwise preserve original readdir order
			// (entries within an equal strcasecmp range are sorted by ascending dir_order).
			for (size_t i = start; i < end; i++) {
				if (strcmp(name, e->entries[i].name) == 0)
					return e->entries[i].name;
			}
			return e->entries[start].name;
		}
		if (cmp < 0)
			hi = mid;
		else
			lo = mid + 1;
	}
	return NULL;
}

static bool fc_dir_cache_populate(fc_dir_cache_entry *slot, const char *dir, const struct stat *st) {
	DIR *d = opendir(dir);
	if (!d) {
		fc_dir_cache_clear_slot(slot);
		return false;
	}

	fc_dir_entry *entries = NULL;
	size_t cnt = 0;
	size_t cap = 0;
	struct dirent *entry;
	while ((entry = readdir(d)) != NULL) {
		if (entry->d_name[0] == '.' &&
		    (entry->d_name[1] == '\0' || (entry->d_name[1] == '.' && entry->d_name[2] == '\0')))
			continue;
		char *copy = strdup(entry->d_name);
		if (!copy)
			break;
		if (cnt == cap) {
			size_t new_cap = cap ? cap * 2 : 32;
			fc_dir_entry *tmp = realloc(entries, new_cap * sizeof(*entries));
			if (!tmp) {
				free(copy);
				break;
			}
			entries = tmp;
			cap = new_cap;
		}
		entries[cnt].name = copy;
		entries[cnt].dir_order = (uint32_t)cnt;
		cnt++;
	}
	closedir(d);

	if (cnt > 1)
		qsort(entries, cnt, sizeof(*entries), fc_cmp_name_icase);

	char *dir_copy = strdup(dir);
	if (!dir_copy) {
		for (size_t i = 0; i < cnt; i++)
			free(entries[i].name);
		free(entries);
		return false;
	}

	fc_dir_cache_clear_slot(slot);
	slot->dir_path = dir_copy;
	slot->st_dev = st->st_dev;
	slot->st_ino = st->st_ino;
	slot->st_size = st->st_size;
	slot->st_nlink = st->st_nlink;
	fc_stat_stamp(st, &slot->mtime_sec, &slot->mtime_nsec, &slot->ctime_sec, &slot->ctime_nsec);
	slot->entries = entries;
	slot->nr_entries = cnt;
	slot->last_used = ++fc_dir_cache_clock;
	return true;
}

static fc_dir_cache_entry *fc_dir_cache_get(const char *dir, bool force_refresh) {
	struct stat st;
	if (stat(dir, &st) != 0) {
		for (size_t i = 0; i < FC_DIR_CACHE_MAX; i++) {
			if (fc_dir_cache[i].dir_path && strcmp(fc_dir_cache[i].dir_path, dir) == 0)
				fc_dir_cache_clear_slot(&fc_dir_cache[i]);
		}
		return NULL;
	}

	int64_t m_sec, m_nsec, c_sec, c_nsec;
	fc_stat_stamp(&st, &m_sec, &m_nsec, &c_sec, &c_nsec);

	fc_dir_cache_entry *match = NULL;
	fc_dir_cache_entry *victim = &fc_dir_cache[0];
	for (size_t i = 0; i < FC_DIR_CACHE_MAX; i++) {
		fc_dir_cache_entry *e = &fc_dir_cache[i];
		if (e->dir_path && strcmp(e->dir_path, dir) == 0) {
			match = e;
			break;
		}
		if (!e->dir_path) {
			victim = e;
		} else if (victim->dir_path && e->last_used < victim->last_used) {
			victim = e;
		}
	}

	if (match && !force_refresh &&
	    match->st_dev == st.st_dev && match->st_ino == st.st_ino &&
	    match->st_size == st.st_size && match->st_nlink == st.st_nlink &&
	    match->mtime_sec == m_sec && match->mtime_nsec == m_nsec &&
	    match->ctime_sec == c_sec && match->ctime_nsec == c_nsec) {
		match->last_used = ++fc_dir_cache_clock;
		return match;
	}

	fc_dir_cache_entry *target = match ? match : victim;
	if (!fc_dir_cache_populate(target, dir, &st))
		return NULL;
	return target;
}

static bool fc_split_dir_base(const char *path, const char **dir_out, char **dir_alloc_out, const char **base_out, bool *has_slash_out) {
	const char *slash = strrchr(path, '/');
	const char *base = slash ? slash + 1 : path;
	if (!*base)
		return false;

	char *dir_alloc = NULL;
	const char *dir = ".";
	if (slash) {
		if (slash == path) {
			dir = "/";
		} else {
			size_t dlen = (size_t)(slash - path);
			dir_alloc = malloc(dlen + 1);
			if (!dir_alloc)
				return false;
			memcpy(dir_alloc, path, dlen);
			dir_alloc[dlen] = '\0';
			dir = dir_alloc;
		}
	}
	*dir_out = dir;
	*dir_alloc_out = dir_alloc;
	*base_out = base;
	*has_slash_out = (slash != NULL);
	return true;
}

static void fc_dir_cache_invalidate_dir(const char *dir) {
	if (!dir || !*dir)
		return;
	struct stat st;
	bool has_st = (stat(dir, &st) == 0);
	for (size_t i = 0; i < FC_DIR_CACHE_MAX; i++) {
		fc_dir_cache_entry *e = &fc_dir_cache[i];
		if (!e->dir_path)
			continue;
		if (strcmp(e->dir_path, dir) == 0 ||
		    (has_st && e->st_dev == st.st_dev && e->st_ino == st.st_ino)) {
			fc_dir_cache_clear_slot(e);
		}
	}
}

static void fc_dir_cache_invalidate_path(const char *path) {
	if (!path || !*path)
		return;
	const char *dir = NULL;
	char *dir_alloc = NULL;
	const char *base = NULL;
	bool has_slash = false;
	if (!fc_split_dir_base(path, &dir, &dir_alloc, &base, &has_slash))
		return;
	fc_dir_cache_invalidate_dir(dir);
	free(dir_alloc);
}

static char *fc_join_dir_entry(const char *dir, bool has_slash, const char *name) {
	if (!has_slash)
		return strdup(name);
	if (strcmp(dir, "/") == 0) {
		char *p = malloc(strlen(name) + 2);
		if (p)
			sprintf(p, "/%s", name);
		return p;
	}
	return get_fullpath(dir, name);
}

static char *fc_dir_cache_find(const char *dir, const char *base, bool has_slash, bool use_fullpath) {
	fc_dir_cache_entry *ce = fc_dir_cache_get(dir, false);
	if (!ce)
		return NULL;
	const char *hit = fc_dir_cache_bsearch(ce, base);
	if (hit) {
		char *full = use_fullpath ? get_fullpath(dir, hit) : fc_join_dir_entry(dir, has_slash, hit);
		if (full && access(full, F_OK) == 0)
			return full;
		free(full);
		// Entry vanished or was renamed externally within the same stat timestamp tick.
		ce = fc_dir_cache_get(dir, true);
		if (!ce)
			return NULL;
		hit = fc_dir_cache_bsearch(ce, base);
		if (hit) {
			full = use_fullpath ? get_fullpath(dir, hit) : fc_join_dir_entry(dir, has_slash, hit);
			if (full && access(full, F_OK) == 0)
				return full;
			free(full);
		}
	}
	return NULL;
}

char *fc_resolve_existing_path(const char *path) {
	if (!path || !*path)
		return NULL;
	if (access(path, F_OK) == 0)
		return strdup(path);

	const char *dir = NULL;
	char *dir_alloc = NULL;
	const char *base = NULL;
	bool has_slash = false;
	if (!fc_split_dir_base(path, &dir, &dir_alloc, &base, &has_slash))
		return NULL;

	char *found = fc_dir_cache_find(dir, base, has_slash, false);
	free(dir_alloc);
	return found;
}

int fc_remove_case_variants(const char *canonical_path, bool keep_canonical, const char *backup_first_to) {
	if (!canonical_path || !*canonical_path)
		return 0;

	int removed = 0;
	if (!keep_canonical) {
		if (unlink(canonical_path) == 0)
			removed++;
	}

	const char *dir = NULL;
	char *dir_alloc = NULL;
	const char *base = NULL;
	bool has_slash = false;
	if (!fc_split_dir_base(canonical_path, &dir, &dir_alloc, &base, &has_slash))
		return removed;

	struct stat canon_st;
	bool has_canon = keep_canonical && (stat(canonical_path, &canon_st) == 0);

	DIR *d = opendir(dir);
	if (!d) {
		free(dir_alloc);
		return removed;
	}

	char **matches = NULL;
	size_t match_cnt = 0;
	size_t match_cap = 0;
	struct dirent *entry;
	while ((entry = readdir(d)) != NULL) {
		if (strcasecmp(base, entry->d_name) != 0)
			continue;
		if (keep_canonical && strcmp(base, entry->d_name) == 0)
			continue;
		char *full = fc_join_dir_entry(dir, has_slash, entry->d_name);
		if (!full)
			continue;
		if (match_cnt == match_cap) {
			size_t new_cap = match_cap ? match_cap * 2 : 4;
			char **tmp = realloc(matches, new_cap * sizeof(*matches));
			if (!tmp) {
				free(full);
				break;
			}
			matches = tmp;
			match_cap = new_cap;
		}
		matches[match_cnt++] = full;
	}
	closedir(d);

	bool backed_up = false;
	for (size_t i = 0; i < match_cnt; i++) {
		if (has_canon) {
			struct stat var_st;
			if (stat(matches[i], &var_st) == 0 &&
			    var_st.st_dev == canon_st.st_dev &&
			    var_st.st_ino == canon_st.st_ino) {
				free(matches[i]);
				continue;
			}
		}
		if (keep_canonical && backup_first_to && !backed_up) {
			if (rename(matches[i], backup_first_to) == 0) {
				backed_up = true;
				removed++;
				free(matches[i]);
				continue;
			}
		}
		if (unlink(matches[i]) == 0)
			removed++;
		free(matches[i]);
	}
	free(matches);
	fc_dir_cache_invalidate_dir(dir);
	if (backup_first_to)
		fc_dir_cache_invalidate_path(backup_first_to);
	free(dir_alloc);
	return removed;
}

static char *fc_search(const char *fname_utf8, const char *dir) {
	if (!dir)
		dir = ".";
	char *exact = get_fullpath(dir, fname_utf8);
	if (exact && access(exact, F_OK) == 0)
		return exact;
	free(exact);

	// Walk path segments case-insensitively from dir.
	char *cur = strdup(dir);
	if (!cur)
		return NULL;
	const char *p = fname_utf8;
	while (*p) {
		while (*p == '/')
			p++;
		if (!*p)
			break;
		const char *slash = strchr(p, '/');
		size_t seglen = slash ? (size_t)(slash - p) : strlen(p);
		char *seg = malloc(seglen + 1);
		if (!seg) {
			free(cur);
			return NULL;
		}
		memcpy(seg, p, seglen);
		seg[seglen] = '\0';

		char *cand = get_fullpath(cur, seg);
		if (cand && access(cand, F_OK) == 0) {
			free(cur);
			cur = cand;
		} else {
			free(cand);
			char *found = fc_dir_cache_find(cur, seg, true, true);
			free(cur);
			cur = found;
			if (!cur) {
				free(seg);
				return NULL;
			}
		}
		free(seg);
		p = slash ? slash + 1 : p + seglen;
	}
	return cur;
}

char *fc_get_path(const char *fname_utf8) {
	const char *dir = saveDataPath ? saveDataPath : ".";
	char *path = fc_search(fname_utf8, dir);
	if (path)
		return path;
	return get_fullpath(dir, fname_utf8);
}

bool fc_exists(const char *fname_utf8)
{
	const char *dir = saveDataPath ? saveDataPath : ".";
	char *path = fc_search(fname_utf8, dir);
	if (!path)
		return false;
	free(path);
	return true;
}

FILE *fc_open(const char *fname_utf8, char type) {
	const char *dir = saveDataPath ? saveDataPath : ".";
	char *fullpath = fc_search(fname_utf8, dir);
	if (!fullpath) {
		if (type == 'r') {
			fullpath = fc_search(fname_utf8, ".");
			if (!fullpath)
				return NULL;
		} else {
			fullpath = get_fullpath(dir, fname_utf8);
		}
	}

	FILE *fp;
	if (type == 'w') {
		// Ensure the directory exists
		char *p = strrchr(fullpath, '/');
		if (p) {
			*p = '\0';
			mkdir_p(fullpath);
			*p = '/';
		}
		fp = fopen(fullpath, "wb");
		if (fp)
			fc_dir_cache_clear_all();
	} else {
		fp = fopen(fullpath, "rb");
	}
	free(fullpath);
	return fp;
}
#endif // _WIN32

void fc_backup_oldfile(const char *filename) {
#ifndef __EMSCRIPTEN__
	char *newname;
	
	if (!filename) return;
#if defined(__SWITCH__) || defined(_WIN32)
	newname = malloc(strlen(filename) + 5);
	if (!newname) return;
	strcpy(newname, filename);
	strcat(newname, ".bak");
#ifdef _WIN32
	wchar_t wsrc[PATH_MAX + 1];
	wchar_t wdst[PATH_MAX + 1];
	if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, filename, -1, wsrc, PATH_MAX + 1) &&
	    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, newname, -1, wdst, PATH_MAX + 1)) {
		MoveFileExW(wsrc, wdst, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
	}
#else
	remove(newname);
	rename(filename, newname);
#endif
#else
	newname = malloc(strlen(filename) + 3);
	if (!newname) return;
	strcpy(newname, filename);
	strcat(newname, ".");
	rename(filename, newname);
	fc_dir_cache_invalidate_path(filename);
#endif
	
	free(newname);
#endif
}
