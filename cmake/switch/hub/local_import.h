#ifndef ALICEHUB_LOCAL_IMPORT_H
#define ALICEHUB_LOCAL_IMPORT_H

#include "hub.h"

#include <stdint.h>

#define IMPORT_DEPTH 24

typedef struct {
    void *data;
    bool (*update)(void *, const char *, uint64_t, uint64_t);
} ImportCallbacks;

bool hub_local_import(const char *root, const char *source, const ImportCallbacks *callbacks,
                      HubGame *game, char error[160]);

typedef struct {
#ifdef ALICEHUB_VITA
    int fd;
    uint64_t size;
    uint64_t pos;
    uint64_t buf_off;
    size_t buf_len;
    unsigned char *buf;
    bool seek_dirty;
#else
    FILE *file;
    uint64_t size;
#endif
} ImportReader;

bool import_path(char out[HUB_PATH_SIZE], const char *dir, const char *leaf);
bool import_leaf(const char *name);
bool import_skip(const char *name, bool directory);
bool import_suffix(const char *name, const char *suffix);
bool import_mkdir(const char *path);
bool import_update(const ImportCallbacks *, const char *, uint64_t, uint64_t);
bool import_seek(FILE *file, uint64_t offset);
bool import_file_size(const char *path, uint64_t *out_size);
bool import_reader_open(ImportReader *reader, const char *path);
void import_reader_close(ImportReader *reader);
bool import_reader_seek(ImportReader *reader, uint64_t offset);
bool import_reader_skip(ImportReader *reader, uint64_t delta);
bool import_reader_read(ImportReader *reader, void *buf, size_t n);
uint16_t import_le16(const unsigned char *);
uint32_t import_le32(const unsigned char *);

bool import_zip(const char *source, const char *dest, const ImportCallbacks *);
bool import_archive(const char *source, const char *dest, const ImportCallbacks *);
bool import_decode_archive_name(const char *raw, size_t len, bool utf8_flag, char out[HUB_PATH_SIZE]);
bool import_iso(const char *source, const char *dest, const ImportCallbacks *);
bool import_fdi(const char *source, const char *dest, const ImportCallbacks *);
bool import_is_pc98_image(const char *name);
void hub_register_local_import(HubApp *);

#endif
