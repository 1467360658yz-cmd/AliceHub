/* Copyright (C) 2019 Nunuhara Cabbage <nunuhara@haniwa.technology>
 *
 * Based on code from xsystem35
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
 * along with this program; if not, see <http://gnu.org/licenses/>.
 */

#include <stdbool.h>
#include <inttypes.h>
#include <limits.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#ifdef __APPLE__
#include <TargetConditionals.h>
#endif
#include "little_endian.h"
#include "system4.h"
#include "system4/ald.h"
#include "system4/file.h"

static bool ald_exists(struct archive *ar, int no);
static struct archive_data *ald_get(struct archive *ar, int no);
static struct archive_data *ald_get_by_name(struct archive *_ar, const char *name);
static unsigned ald_nr_files(struct archive *ar);
static bool ald_load_file(struct archive_data *data);
static struct archive_data *ald_copy_descriptor(struct archive_data *src);
static void ald_for_each(struct archive *_ar, void (*iter)(struct archive_data *data, void *user), void *user);
static void ald_free_data(struct archive_data *data);
static void ald_free(struct archive *ar);

struct archive_ops ald_archive_ops = {
	.exists = ald_exists,
	.get = ald_get,
	.get_by_name = ald_get_by_name,
	.get_by_basename = NULL,
	.nr_files = ald_nr_files,
	.load_file = ald_load_file,
	.release_file = NULL,
	.copy_descriptor = ald_copy_descriptor,
	.for_each = ald_for_each,
	.free_data = ald_free_data,
	.free = ald_free,
};

static inline int archive_fseek64(FILE *fp, int64_t off, int whence)
{
#ifdef _WIN32
	return _fseeki64(fp, (__int64)off, whence);
#else
	return fseeko(fp, (off_t)off, whence);
#endif
}

static inline int64_t archive_ftell64(FILE *fp)
{
#ifdef _WIN32
	return (int64_t)_ftelli64(fp);
#else
	return (int64_t)ftello(fp);
#endif
}

/* Get the size of a file in bytes. */
static int64_t get_file_size(FILE *fp)
{
	if (archive_fseek64(fp, 0, SEEK_END) != 0)
		return -1;
	return archive_ftell64(fp);
}

/* Get the size of the pointer table and the link table. */
static bool get_table_sizes(struct ald_archive *archive, bool detect_magic, FILE *fp, int *ptrsize_out, int *mapsize_out)
{
	uint8_t header[6];

	// read top 6 bytes
	archive_fseek64(fp, 0, SEEK_SET);
	if (fread(header, 1, 6, fp) != 6)
		return false;

	if (detect_magic && header[2] != 0) {
		// Find the boundary between the pointer table and the link table,
		// assuming that the pointer table is sorted in ascending order.
		int link_table_end = LittleEndian_get3B(header, 3) << 8;
		int prev = -1;
		uint8_t buf[4];
		for (int i = 6; i < link_table_end; i += 3) {
			if (fread(buf, 1, 3, fp) != 3)
				return false;
			int n = LittleEndian_get3B(buf, 0);
			if (prev < n) {
				prev = n;
				continue;
			}
			LittleEndian_putDW(buf, 0, (i + 0xff) >> 8);
			archive->magic[0] = header[0] - buf[0];
			archive->magic[1] = header[1] - buf[1];
			archive->magic[2] = header[2] - buf[2];
			break;
		}
		if (archive->magic[2] == 0)
			return false;
	}
	header[0] -= archive->magic[0];
	header[1] -= archive->magic[1];
	header[2] -= archive->magic[2];

	// get ptrsize and mapsize
	int ptrsize = LittleEndian_get3B(header, 0);
	if (ptrsize_out)
		*ptrsize_out = ptrsize;
	if (mapsize_out)
		*mapsize_out = LittleEndian_get3B(header, 3) - ptrsize;
	return true;
}

/* Check validity of file. */
static bool file_check(struct ald_archive *archive, int volume, FILE *fp)
{
	int mapsize, ptrsize;
	int64_t raw_size = get_file_size(fp);
	if (raw_size < 0)
		return false;
	int64_t filesize = (raw_size + 255) >> 8;

	// get ptrsize and mapsize
	if (!get_table_sizes(archive, volume == 0, fp, &ptrsize, &mapsize))
		return false;

	// check that sizes are valid
	if (ptrsize < 0 || mapsize < 0)
		return false;
	if (ptrsize > filesize || mapsize > filesize)
		return false;
	return true;
}

/* Read the file map of an ALD file into a `struct ald_archive`. */
static bool get_filemap(struct ald_archive *archive, FILE *fp)
{
	uint8_t *b;
	int mapsize, ptrsize;

	// get ptrsize and mapsize
	get_table_sizes(archive, false, fp, &ptrsize, &mapsize);

	// allocate read buffer
	b = malloc(mapsize * 256);

	// read filemap
	archive_fseek64(fp, (int64_t)ptrsize * 256, SEEK_SET);
	if (fread(b, 256 * mapsize, 1, fp) != 1) {
		WARNING("fread failed: %s", strerror(errno));
		free(b);
		return false;
	}

	// get max file number from mapdata
	archive->maxfile = (mapsize * 256) / 3;

	// map of disk
	archive->map_disk = malloc(sizeof(*archive->map_disk) * archive->maxfile);
	archive->map_ptr = malloc(sizeof(short) * archive->maxfile);

	for (int i = 0; i < archive->maxfile; i++) {
		archive->map_disk[i] = (int16_t)b[i * 3] - 1;
		archive->map_ptr[i] = LittleEndian_getW(b, i * 3 + 1) - 1;
	}

	free(b);
	return true;
}

/* Read the pointer map of an ALD file into a `struct ald_archive`. */
static bool get_ptrmap(struct ald_archive *archive, FILE *fp, int disk)
{
	uint8_t *b;
	int ptrsize, filecnt;

	// get ptrmap size
	get_table_sizes(archive, false, fp, &ptrsize, NULL);

	// estimate number of entries in ptrmap
	filecnt = (ptrsize * 256) / 3;

	// allocate read buffer
	b = malloc(ptrsize * 256);

	// read pointers
	archive_fseek64(fp, 0, SEEK_SET);
	if (fread(b, 256 * ptrsize, 1, fp) != 1) {
		WARNING("fread failed: %s", strerror(errno));
		free(b);
		return false;
	}

	if (filecnt <= 0) {
		free(b);
		return false;
	}
	// allocate pointers buffer
	archive->fileptr[disk] = calloc(filecnt, sizeof(int));
	archive->filecnt[disk] = filecnt;

	// store pointers
	for (int i = 0; i < filecnt - 1; i++) {
		*(archive->fileptr[disk] + i) = (int)((uint32_t)LittleEndian_get3B(b, i * 3 + 3) << 8);
	}

	free(b);
	return true;
}

// FIXME: This function does not work correctly at high optimization levels.
//        the incorrect behavior can be reproduced in xsystem4 by starting a
//        new game in Rance VI and using Sill's healing skill in the initial
//        battle.
//
//        The game will check if a file exists in Rance6WA.ald with index 3132
//        (3131), and `_ald_get` reports that it does. Then when the game tries
//        to load the sound effect, `_ald_get` correctly reports that it does
//        not exist, at which point the game calls `system.Error`.
static int __attribute__((optimize("O0"))) _ald_get(struct ald_archive *ar, int no,
		int *disk_out, int *dataptr_out)
{
	int disk, ptr, dataptr, dataptr2;

	// check that index is within range of file map
	if (no < 0 || no >= ar->maxfile)
		return 0;

	// look up data in file map
	disk = ar->map_disk[no];
	ptr  = ar->map_ptr[no];
	if (disk < 0 || disk >= ALD_FILEMAX || ptr < 0)
		return 0;

	// no file registered or out of pointer table range
	if (ar->fileptr[disk] == NULL || ptr + 1 >= ar->filecnt[disk])
		return 0;

	// get pointer in file and size
	dataptr = *(ar->fileptr[disk] + ptr);
	dataptr2 = *(ar->fileptr[disk] + ptr + 1);
	if (!dataptr || !dataptr2)
		return 0;

	*dataptr_out = dataptr;
	*disk_out = disk;
	return ((uint32_t)dataptr2 > (uint32_t)dataptr) ? 1 : 0;
}

static bool ald_exists(struct archive *ar, int no)
{
	int disk, dataptr;
	return ar && !!_ald_get((struct ald_archive*)ar, no, &disk, &dataptr);
}

/* Get a descriptor for a file in an ALD archive. */
struct archive_data *ald_get_descriptor(struct archive *_ar, int no)
{
	if (!_ar)
		return NULL;

	struct ald_archive *ar = (struct ald_archive*)_ar;
	struct ald_archive_data *dfile = calloc(1, sizeof(struct ald_archive_data));

	if (!_ald_get(ar, no, &dfile->disk, &dfile->dataptr)) {
		free(dfile);
		return NULL;
	}

	// read header
	uint64_t fsize = (uint64_t)ar->files[dfile->disk].size;
	uint64_t dataptr = (uint64_t)(uint32_t)dfile->dataptr;
	if (dataptr > fsize || fsize - dataptr < 16) {
		free(dfile);
		return NULL;
	}
	if (ar->ar.mmapped) {
		uint8_t *hdr = ar->files[dfile->disk].data + dataptr;
		uint32_t hdr_size = (uint32_t)LittleEndian_getDW(hdr, 0);
		uint32_t data_size = (uint32_t)LittleEndian_getDW(hdr, 4);
		if (hdr_size < 16 || hdr_size > (uint32_t)INT_MAX || (uint64_t)hdr_size > fsize - dataptr) {
			WARNING("Invalid ALD header size: %u", hdr_size);
			free(dfile);
			return NULL;
		}
		if ((uint64_t)data_size > fsize - dataptr - (uint64_t)hdr_size) {
			WARNING("Invalid ALD entry size: %u (remaining %" PRIu64 ")", data_size, fsize - dataptr - (uint64_t)hdr_size);
			free(dfile);
			return NULL;
		}
		dfile->hdr_size = (int)hdr_size;
		dfile->data.size = (size_t)data_size;
		size_t name_len = (size_t)(hdr_size - 16);
		if (name_len == 0) {
			dfile->data.name = ar->conv("");
		} else {
			char *tmp_name = xcalloc(name_len + 1, 1);
			memcpy(tmp_name, hdr + 16, name_len);
			dfile->data.name = ar->conv(tmp_name);
			free(tmp_name);
		}
	} else {
		uint8_t hdr[16];
		FILE *fp = ar->files[dfile->disk].fp;
		if (!fp) {
			free(dfile);
			return NULL;
		}

		// read header size, file size
		if (archive_fseek64(fp, (int64_t)dataptr, SEEK_SET) != 0 || fread(hdr, 16, 1, fp) != 1) {
			WARNING("fread failed: %s", strerror(errno));
			free(dfile);
			return NULL;
		}
		uint32_t hdr_size = (uint32_t)LittleEndian_getDW(hdr, 0);
		uint32_t data_size = (uint32_t)LittleEndian_getDW(hdr, 4);
		if (hdr_size < 16 || hdr_size > (uint32_t)INT_MAX || (uint64_t)hdr_size > fsize - dataptr) {
			WARNING("Invalid ALD header size: %u", hdr_size);
			free(dfile);
			return NULL;
		}
		if ((uint64_t)data_size > fsize - dataptr - (uint64_t)hdr_size) {
			WARNING("Invalid ALD entry size: %u (remaining %" PRIu64 ")", data_size, fsize - dataptr - (uint64_t)hdr_size);
			free(dfile);
			return NULL;
		}
		dfile->hdr_size = (int)hdr_size;
		dfile->data.size = (size_t)data_size;

		// read name
		size_t name_len = (size_t)(hdr_size - 16);
		if (name_len == 0) {
			dfile->data.name = ar->conv("");
		} else {
			char *tmp_name = xcalloc(name_len + 1, 1);
			if (fread(tmp_name, name_len, 1, fp) != 1) {
				WARNING("fread failed: %s", strerror(errno));
				free(tmp_name);
				free(dfile);
				return NULL;
			}
			dfile->data.name = ar->conv(tmp_name);
			free(tmp_name);
		}
	}

	dfile->data.no = no;
	dfile->data.archive = &ar->ar;
	return &dfile->data;
}

/* Get a file from an ALD archive. */
struct archive_data *ald_get(struct archive *ar, int no)
{
	if (!ar)
		return NULL;

	struct archive_data *data = ald_get_descriptor(ar, no);
	if (!data)
		return NULL;

	if (!ald_load_file(data)) {
		ald_free_data(data);
		return NULL;
	}

	return data;
}

static struct archive_data *ald_get_by_name(struct archive *_ar, const char *name)
{
	struct ald_archive *ar = (struct ald_archive*)_ar;
	for (int i = 0; i < ar->maxfile; i++) {
		struct archive_data *data = ald_get_descriptor(_ar, i);
		if (!data)
			continue;
		if (!strcmp(data->name, name)) {
			if (!ald_load_file(data)) {
				ald_free_data(data);
				return NULL;
			}
			return data;
		}
		ald_free_data(data);
	}
	return NULL;
}

static unsigned ald_nr_files(struct archive *_ar)
{
	struct ald_archive *ar = (struct ald_archive*)_ar;
	unsigned count = 0;
	for (int i = 0; i < ar->maxfile; i++) {
		int disk, dataptr;
		if (_ald_get(ar, i, &disk, &dataptr))
			count++;
	}
	return count;
}

static bool ald_load_file(struct archive_data *data)
{
	struct ald_archive *ar = (struct ald_archive*)data->archive;
	struct ald_archive_data *dfile = (struct ald_archive_data*)data;
	uint64_t fsize = (uint64_t)ar->files[dfile->disk].size;
	uint64_t dataptr = (uint64_t)(uint32_t)dfile->dataptr;
	uint64_t hdr_size = (dfile->hdr_size >= 0) ? (uint64_t)(uint32_t)dfile->hdr_size : 0;
	if (dfile->hdr_size < 16 || dataptr > fsize || hdr_size > fsize - dataptr ||
	    (uint64_t)data->size > fsize - dataptr - hdr_size) {
		WARNING("ALD entry out of bounds: off=%" PRIu64 " size=%zu fsize=%" PRIu64,
			dataptr + hdr_size, data->size, fsize);
		return false;
	}
	uint64_t data_off = dataptr + hdr_size;
	if (data->archive->mmapped) {
		data->data = ar->files[dfile->disk].data + data_off;
	} else {
		FILE *fp = ar->files[dfile->disk].fp;
		if (!fp)
			return false;
		data->data = xmalloc(data->size ? data->size : 1);

		if (data->size > 0) {
			if (archive_fseek64(fp, (int64_t)data_off, SEEK_SET) != 0 ||
			    fread(data->data, data->size, 1, fp) != 1) {
				WARNING("fread failed: %s", strerror(errno));
				free(data->data);
				data->data = NULL;
				return false;
			}
		}
	}
	return true;
}

static struct archive_data *ald_copy_descriptor(struct archive_data *_src)
{
	struct ald_archive_data *src = (struct ald_archive_data*)_src;
	struct ald_archive_data *dst = xmalloc(sizeof(struct ald_archive_data));
	_archive_copy_descriptor_ip(&dst->data, &src->data);
	dst->disk = src->disk;
	dst->dataptr = src->dataptr;
	dst->hdr_size = src->hdr_size;
	return &dst->data;
}

static void ald_for_each(struct archive *_ar, void (*iter)(struct archive_data *data, void *user), void *user)
{
	struct ald_archive *ar = (struct ald_archive*)_ar;
	for (int i = 0; i < ar->maxfile; i++) {
		struct archive_data *data = ald_get_descriptor(_ar, i);
		if (!data)
			continue;
		iter(data, user);
		ald_free_data(data);
	}
}

/* Free an ald_data strcture returned by `ald_get`. */
static void ald_free_data(struct archive_data *data)
{
	if (!data)
		return;
	if (!data->archive->mmapped && data->data)
		free(data->data);
	free(data->name);
	free(data);
}

/* Free an ald_archive structure returned by `ald_open`. */
static void ald_free(struct archive *_ar)
{
	if (!_ar)
		return;

	struct ald_archive *ar = (struct ald_archive*)_ar;

	// unmap mmap files/close file descriptors
	for (int i = 0; i < ALD_FILEMAX; i++) {
		if (ar->ar.mmapped && ar->files[i].data) {
			munmap(ar->files[i].data, ar->files[i].size);
		} else if (ar->files[i].fp) {
			fclose(ar->files[i].fp);
		}
		free(ar->files[i].name);
		free(ar->fileptr[i]);
	}

	free(ar->map_disk);
	free(ar->map_ptr);
	free(ar);
}

/* Open an ALD archive, optionally memory-mapping it. */
struct archive *ald_open_conv(char **files, int count, int flags, int *error, char*(*conv)(const char*))
{
	FILE *fp;
	int64_t filesize;
	bool gotmap = false;
	struct ald_archive *ar = calloc(1, sizeof(struct ald_archive));
	ar->conv = conv;

#if defined(_WIN32) || defined(__SWITCH__) || defined(__EMSCRIPTEN__) || (defined(__APPLE__) && defined(TARGET_OS_IPHONE) && TARGET_OS_IPHONE)
	flags &= ~ARCHIVE_MMAP;
#endif
	ar->ar.mmapped = flags & ARCHIVE_MMAP;

	if (count < 0 || count > ALD_FILEMAX) {
		*error = ARCHIVE_BAD_ARCHIVE_ERROR;
		goto exit_err;
	}

	for (int i = 0; i < count; i++) {
		if (!files[i])
			continue;
		if (!(fp = file_open_utf8(files[i], "rb"))) {
			*error = ARCHIVE_FILE_ERROR;
			goto exit_err;
		}
		// check if it's a valid archive
		if (!file_check(ar, i, fp)) {
			*error = ARCHIVE_BAD_ARCHIVE_ERROR;
			fclose(fp);
			goto exit_err;
		}
		// get file map, if we haven't already
		if (!gotmap) {
			if (!get_filemap(ar, fp)) {
				*error = ARCHIVE_FILE_ERROR;
				fclose(fp);
				goto exit_err;
			}
			gotmap = true;
		}
		// get pointer map
		if (!get_ptrmap(ar, fp, i)) {
			*error = ARCHIVE_FILE_ERROR;
			fclose(fp);
			goto exit_err;
		}
		// get file size
		filesize = get_file_size(fp);
		if (filesize < 0 || (uint64_t)filesize > (uint64_t)SIZE_MAX) {
			*error = ARCHIVE_FILE_ERROR;
			fclose(fp);
			goto exit_err;
		}
		ar->files[i].size = (size_t)filesize;
		// copy filename
		ar->files[i].name = strdup(files[i]);
		// close
		fclose(fp);
		if (flags & ARCHIVE_MMAP) {
			if (filesize == 0) {
				*error = ARCHIVE_BAD_ARCHIVE_ERROR;
				goto exit_err;
			}
			int fd;
			if (0 > (fd = open(files[i], O_RDONLY))) {
				*error = ARCHIVE_FILE_ERROR;
				goto exit_err;
			}
			ar->files[i].data = mmap(0, (size_t)filesize, PROT_READ, MAP_SHARED, fd, 0);
			close(fd);
			if (ar->files[i].data == MAP_FAILED) {
				ar->files[i].data = NULL;
				*error = ARCHIVE_FILE_ERROR;
				goto exit_err;
			}
		} else {
			// get a file descriptor for each file
			if (!(ar->files[i].fp = file_open_utf8(files[i], "rb"))) {
				*error = ARCHIVE_FILE_ERROR;
				goto exit_err;
			}
		}
	}
	for (int i = 0; i < ar->maxfile; i++) {
		if (ar->map_disk[i] < 0 || ar->map_ptr[i] < 0)
			continue;
	}
	ar->ar.mmapped = flags & ARCHIVE_MMAP;
	ar->nr_files = count;
	ar->ar.ops = &ald_archive_ops;
	return &ar->ar;
exit_err:
	ald_free(&ar->ar);
	return NULL;
}

struct archive *ald_open(char **files, int count, int flags, int *error)
{
	return ald_open_conv(files, count, flags, error, strdup);
}
