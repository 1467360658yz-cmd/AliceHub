#if defined(ALICEHUB_VITA) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#include "online_download.h"
#include "platform.h"

#include <curl/curl.h>
#include <errno.h>
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#ifdef ALICEHUB_VITA
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#endif

#define ONLINE_IO_BUFFER (256 * 1024)

static const uint64_t ONLINE_STALL_WINDOWS_MS[] = {
    UINT64_C(15000),
    UINT64_C(30000),
    UINT64_C(60000),
};
#define ONLINE_STALL_WINDOW_COUNT (sizeof(ONLINE_STALL_WINDOWS_MS) / sizeof(ONLINE_STALL_WINDOWS_MS[0]))

void online_stall_detector_init(OnlineStallDetector *d)
{
    memset(d, 0, sizeof(*d));
}

void online_stall_detector_start(OnlineStallDetector *d, uint64_t now_ms, bool enabled)
{
    d->connection_enabled = enabled && d->consecutive_unrecovered_stalls < ONLINE_STALL_WINDOW_COUNT;
    d->connection_start_ms = now_ms;
    d->connection_bytes = 0;
    d->last_connection_recovered = false;
    d->window_start_ms = now_ms;
    d->window_bytes = 0;
    d->in_low_speed = false;
    d->low_speed_since_ms = 0;
    d->low_speed_bytes = 0;
    d->consecutive_healthy_windows = 0;
    d->pending_recovery = false;
    d->last_sample_ms = now_ms;
    d->stall_fired_for_connection = false;
}

uint64_t online_stall_detector_window_ms(const OnlineStallDetector *d)
{
    if (!d->connection_enabled || d->consecutive_unrecovered_stalls >= ONLINE_STALL_WINDOW_COUNT)
        return UINT64_MAX;
    return ONLINE_STALL_WINDOWS_MS[d->consecutive_unrecovered_stalls];
}

bool online_stall_detector_sample(OnlineStallDetector *d, uint64_t bytes_read, uint64_t now_ms)
{
    uint64_t ts = now_ms >= d->last_sample_ms ? now_ms : d->last_sample_ms;
    d->last_sample_ms = ts;
    if (bytes_read > 0) {
        d->connection_bytes += bytes_read;
        d->window_bytes += bytes_read;
    }
    uint64_t window_elapsed = ts - d->window_start_ms;
    if (window_elapsed < ONLINE_LOW_SPEED_SAMPLE_WINDOW_MS)
        return false;

    uint64_t window_bps = (d->window_bytes * UINT64_C(1000)) / window_elapsed;
    bool window_qualifies_for_recovery = window_bps >= ONLINE_LOW_SPEED_RECOVERY_BPS &&
                                         d->connection_bytes >= ONLINE_LOW_SPEED_RECOVERY_MIN_BYTES;
    uint64_t grace_end_ms = d->connection_start_ms + ONLINE_LOW_SPEED_RAMP_UP_GRACE_MS;
    bool triggered = false;
    if (d->connection_enabled && !d->stall_fired_for_connection && ts > grace_end_ms) {
        if (!d->in_low_speed) {
            if (window_bps < ONLINE_LOW_SPEED_THRESHOLD_BPS) {
                d->in_low_speed = true;
                if (d->window_start_ms < grace_end_ms) {
                    d->low_speed_since_ms = grace_end_ms;
                    d->low_speed_bytes = (d->window_bytes * (ts - grace_end_ms)) / window_elapsed;
                } else {
                    d->low_speed_since_ms = d->window_start_ms;
                    d->low_speed_bytes = d->window_bytes;
                }
                d->consecutive_healthy_windows = 0;
                d->pending_recovery = false;
            }
        } else {
            d->low_speed_bytes += d->window_bytes;
            uint64_t low_duration_ms = ts - d->low_speed_since_ms;
            uint64_t sustained_bps = low_duration_ms ? (d->low_speed_bytes * UINT64_C(1000)) / low_duration_ms : 0;
            if (window_bps >= ONLINE_LOW_SPEED_THRESHOLD_BPS) {
                ++d->consecutive_healthy_windows;
                if (window_qualifies_for_recovery)
                    d->pending_recovery = true;
            } else {
                d->consecutive_healthy_windows = 0;
                d->pending_recovery = false;
            }

            if (sustained_bps >= ONLINE_LOW_SPEED_THRESHOLD_BPS || d->consecutive_healthy_windows >= 2) {
                d->in_low_speed = false;
                d->low_speed_since_ms = 0;
                d->low_speed_bytes = 0;
                d->consecutive_healthy_windows = 0;
            }
        }
    }

    if (!d->in_low_speed) {
        if (!d->last_connection_recovered && (d->pending_recovery || window_qualifies_for_recovery)) {
            d->last_connection_recovered = true;
            d->consecutive_unrecovered_stalls = 0;
        }
        d->pending_recovery = false;
    }

    if (d->connection_enabled && !d->stall_fired_for_connection && d->in_low_speed) {
        unsigned idx = d->consecutive_unrecovered_stalls;
        if (idx >= ONLINE_STALL_WINDOW_COUNT)
            idx = (unsigned)(ONLINE_STALL_WINDOW_COUNT - 1);
        if (ts - d->low_speed_since_ms >= ONLINE_STALL_WINDOWS_MS[idx]) {
            d->stall_fired_for_connection = true;
            ++d->consecutive_unrecovered_stalls;
            triggered = true;
        }
    }

    d->window_start_ms = ts;
    d->window_bytes = 0;
    return triggered;
}

static uint64_t monotonic_ms(void)
{
    return hub_monotonic_ns() / UINT64_C(1000000);
}

static bool stop(OnlineTransfer *transfer)
{
    return transfer->stopping(transfer->context);
}

static int progress(void *data, curl_off_t total, curl_off_t now,
                    curl_off_t upload_total, curl_off_t uploaded)
{
    (void)total;
    (void)now;
    (void)upload_total;
    (void)uploaded;
    return stop(data);
}

void online_transfer_cleanup(OnlineTransfer *transfer)
{
    if (transfer && transfer->curl_handle) {
        curl_easy_cleanup((CURL *)transfer->curl_handle);
        transfer->curl_handle = NULL;
    }
}

static CURL *acquire_curl(const char *url, OnlineTransfer *transfer)
{
    CURL *curl = NULL;
    if (transfer->reuse_connection && transfer->curl_handle) {
        curl = (CURL *)transfer->curl_handle;
        curl_easy_reset(curl);
    } else {
        curl = curl_easy_init();
        if (!curl) {
            snprintf(transfer->error, sizeof(transfer->error), "Could not initialize HTTPS");
            return NULL;
        }
        if (transfer->reuse_connection)
            transfer->curl_handle = curl;
    }
    curl_easy_setopt(curl, CURLOPT_URL, url);
#if LIBCURL_VERSION_NUM >= 0x075500
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "https");
#else
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS, (long)CURLPROTO_HTTPS);
#endif
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "AliceHub");
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    hub_curl_apply_ca(curl);
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "identity");
    curl_easy_setopt(curl, CURLOPT_HTTP_CONTENT_DECODING, 0L);
#ifdef ALICEHUB_VITA
    /* 2.4 GHz Wi-Fi + 444 MHz ARM TLS handshake + CA parsing need more headroom than desktop.
     * Pin HTTP/1.1 to avoid HTTP/2 multiplexing drops on embedded sceNet buffers. */
    curl_easy_setopt(curl, CURLOPT_HTTP_VERSION, (long)CURL_HTTP_VERSION_1_1);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 20L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 30L);
#else
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 8L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 12L);
#endif
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, progress);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, transfer);
    return curl;
}

static void release_curl(OnlineTransfer *transfer, CURL *curl, bool drop)
{
    if (!curl)
        return;
    if (transfer->reuse_connection && transfer->curl_handle == curl) {
        if (drop)
            online_transfer_cleanup(transfer);
        else
            curl_easy_reset(curl);
    } else {
        curl_easy_cleanup(curl);
    }
}

typedef struct {
    char *text;
    size_t length, capacity, limit;
} ManifestBody;

static size_t manifest_body(char *body, size_t size, size_t count, void *data)
{
    ManifestBody *buffer = data;
    size_t n = size * count;
    if (n > buffer->limit - buffer->length || memchr(body, 0, n))
        return 0;
    size_t required = buffer->length + n + 1;
    if (required > buffer->capacity) {
        size_t next = buffer->capacity ? buffer->capacity : 4096;
        while (next < required)
            next *= 2;
        char *text = realloc(buffer->text, next);
        if (!text)
            return 0;
        buffer->text = text;
        buffer->capacity = next;
    }
    memcpy(buffer->text + buffer->length, body, n);
    buffer->length += n;
    buffer->text[buffer->length] = 0;
    return n;
}

static void http_error(OnlineTransfer *transfer, const char *subject, long status, CURLcode result,
                       const char *curl_errbuf)
{
    if (status >= 300) {
        snprintf(transfer->error, sizeof(transfer->error), "%s: HTTP %ld", subject, status);
    } else if (curl_errbuf && *curl_errbuf) {
        snprintf(transfer->error, sizeof(transfer->error), "%s: %s (%s)",
                 subject, curl_easy_strerror(result), curl_errbuf);
    } else {
        snprintf(transfer->error, sizeof(transfer->error), "%s: %s",
                 subject, curl_easy_strerror(result));
    }
}

static bool wait_ms_cancellable(OnlineTransfer *transfer, unsigned wait);

static bool transient_code(CURLcode result, long status)
{
    if (status >= 300)
        return status == 408 || status == 425 || status == 429 || status >= 500;
    switch (result) {
    case CURLE_COULDNT_RESOLVE_HOST:
    case CURLE_COULDNT_CONNECT:
    case CURLE_PARTIAL_FILE:
    case CURLE_OPERATION_TIMEDOUT:
    case CURLE_GOT_NOTHING:
    case CURLE_SEND_ERROR:
    case CURLE_RECV_ERROR:
    case CURLE_SSL_CONNECT_ERROR:
#if LIBCURL_VERSION_NUM >= 0x072600
    case CURLE_HTTP2:
#endif
#if LIBCURL_VERSION_NUM >= 0x073100
    case CURLE_HTTP2_STREAM:
#endif
        return true;
    default:
        return false;
    }
}

bool online_fetch_json(const char *id, const char *key, size_t limit, char **json, OnlineTransfer *transfer)
{
    char url[ONLINE_URL_SIZE];
    if (!limit || limit > ONLINE_MANIFEST_LIMIT || !online_payload_url(id, key, url))
        return false;
    for (unsigned attempt = 1; attempt <= 3; ++attempt) {
        if (stop(transfer))
            return false;
        CURL *curl = acquire_curl(url, transfer);
        if (!curl)
            return false;
        if (attempt > 1) {
            curl_easy_setopt(curl, CURLOPT_FRESH_CONNECT, 1L);
            curl_easy_setopt(curl, CURLOPT_FORBID_REUSE, 1L);
        }
        char errbuf[CURL_ERROR_SIZE] = {0};
        ManifestBody body = {.limit = limit};
        curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, errbuf);
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, manifest_body);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body);
        CURLcode result = curl_easy_perform(curl);
        long status = 0;
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
        release_curl(transfer, curl, result != CURLE_OK);
        if (result == CURLE_OK && status == 200) {
            *json = body.text;
            return true;
        }
        free(body.text);
        http_error(transfer, "Manifest", status, result, errbuf);
        if (stop(transfer) || attempt >= 3 || !transient_code(result, status))
            return false;
        if (!wait_ms_cancellable(transfer, 500u << (attempt - 1)))
            return false;
    }
    return false;
}

bool online_fetch_manifest(const char *id, OnlineManifest *manifest, OnlineTransfer *transfer)
{
    char *json;
    if (!online_fetch_json(id, NULL, ONLINE_MANIFEST_LIMIT, &json, transfer))
        return false;
    bool okay = json && online_manifest_parse(json, manifest);
    if (!okay)
        snprintf(transfer->error, sizeof(transfer->error), "Invalid manifest or file exceeds FAT32 limit");
    free(json);
    return okay;
}

static bool cache_paths(const char *cache, const OnlineEntry *entry,
                        char path[HUB_PATH_SIZE], char meta[HUB_PATH_SIZE])
{
    return (size_t)snprintf(path, HUB_PATH_SIZE, "%s/%s.part", cache, entry->sha256) < HUB_PATH_SIZE &&
           (size_t)snprintf(meta, HUB_PATH_SIZE, "%s/%s.resume", cache, entry->sha256) < HUB_PATH_SIZE;
}

static bool read_line(FILE *file, char *line, size_t cap)
{
    if (!fgets(line, cap, file))
        return false;
    size_t n = strlen(line);
    if (!n || line[n - 1] != '\n')
        return false;
    line[n - 1] = 0;
    return true;
}

static bool read_resume(const char *meta, const char *url, const OnlineEntry *entry,
                        char tag[ONLINE_ETAG_SIZE])
{
    char line[ONLINE_URL_SIZE + 1], size[32];
    snprintf(size, sizeof(size), "%" PRIu64, entry->size);
    FILE *file = fopen(meta, "rb");
    if (!file)
        return false;
    bool okay = read_line(file, line, sizeof(line)) && !strcmp(line, url) &&
                read_line(file, line, sizeof(line)) && !strcmp(line, size) &&
                read_line(file, line, sizeof(line)) && online_strong_etag(line) && fgetc(file) == EOF;
    if (okay)
        strcpy(tag, line);
    fclose(file);
    return okay;
}

static bool can_resume_by_hash(const OnlineEntry *entry)
{
#ifdef ALICEHUB_VITA
    /* After an interrupted write the .part can outlive its .resume file.
     * Only game payloads keyed by the manifest SHA-256 can use a bare Range.
     * The combined file still has to match that digest before staging. */
    return strlen(entry->sha256) == ONLINE_SHA_SIZE - 1 &&
           strspn(entry->sha256, "0123456789abcdef") == ONLINE_SHA_SIZE - 1;
#else
    (void)entry;
    return false;
#endif
}

static bool resume_candidate(const char *meta, const char *url, const OnlineEntry *entry,
                             char tag[ONLINE_ETAG_SIZE])
{
    tag[0] = 0;
    return read_resume(meta, url, entry, tag) || can_resume_by_hash(entry);
}

static bool write_resume(const char *meta, const char *url, const OnlineEntry *entry, const char *tag)
{
    bool removed = !unlink(meta) || errno == ENOENT;
    if (!removed || !online_strong_etag(tag))
        return removed;
    FILE *file = fopen(meta, "wb");
    if (!file)
        return false;
    bool okay = fprintf(file, "%s\n%" PRIu64 "\n%s\n", url, entry->size, tag) >= 0 &&
                !fflush(file);
    return !fclose(file) && okay;
}

static bool file_regular_size(const char *path, uint64_t *out_size)
{
#ifdef ALICEHUB_VITA
    /* VitaSDK newlib struct stat.st_size is 32-bit signed off_t (overflows >= 2 GiB).
     * Query 64-bit SceOff st_size directly via sceIoGetstat(). */
    SceIoStat io_st;
    if (sceIoGetstat(path, &io_st) < 0 || !SCE_S_ISREG(io_st.st_mode) || io_st.st_size < 0)
        return false;
    *out_size = (uint64_t)io_st.st_size;
    return true;
#else
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 0)
        return false;
    *out_size = (uint64_t)st.st_size;
    return true;
#endif
}

static uint64_t present_bytes(const char *path, uint64_t max)
{
    uint64_t size = 0;
    if (!file_regular_size(path, &size) || size > max)
        return 0;
    return size;
}

uint64_t online_cached_bytes(const char *id, const OnlineEntry *entry, const char *cache)
{
    char path[HUB_PATH_SIZE], meta[HUB_PATH_SIZE], url[ONLINE_URL_SIZE], tag[ONLINE_ETAG_SIZE];
    if (!cache_paths(cache, entry, path, meta) || !online_payload_url(id, entry->key, url))
        return 0;
    uint64_t size = present_bytes(path, entry->size);
    return size == entry->size || (size && resume_candidate(meta, url, entry, tag)) ? size : 0;
}

bool online_verified_file(const char *path, const OnlineEntry *entry, OnlineTransfer *transfer)
{
    uint64_t file_size = 0;
    if (!file_regular_size(path, &file_size) || file_size != entry->size || stop(transfer))
        return false;
    FILE *file = fopen(path, "rb");
    if (!file)
        return false;
    HubSha256 sha;
    hub_sha256_init(&sha);
    unsigned char *block = malloc(ONLINE_IO_BUFFER);
    unsigned char hash[32];
    if (!block) {
        fclose(file);
        return false;
    }
    uint64_t read = 0;
    for (size_t n; !stop(transfer) && (n = fread(block, 1, ONLINE_IO_BUFFER, file));) {
#ifdef ALICEHUB_VITA
        hub_vita_keep_awake();
#endif
        hub_sha256_update(&sha, block, n);
        read += n;
    }
    free(block);
    bool complete = !ferror(file) && read == entry->size && !stop(transfer);
    fclose(file);
    if (!complete)
        return false;
    hub_sha256_final(&sha, hash);
    char actual[ONLINE_SHA_SIZE];
    for (size_t i = 0; i < sizeof(hash); ++i)
        snprintf(actual + i * 2, 3, "%02x", hash[i]);
    return !strcmp(actual, entry->sha256);
}

typedef struct {
    HubSha256 ctx;
    uint64_t hashed_bytes;
    bool active;
} StreamSha;

static bool hash_file_prefix(const char *path, uint64_t prefix_len, StreamSha *sha,
                             OnlineTransfer *transfer)
{
    sha->active = false;
    sha->hashed_bytes = 0;
    if (stop(transfer))
        return false;
    FILE *file = fopen(path, "rb");
    if (!file)
        return false;
    unsigned char *block = malloc(ONLINE_IO_BUFFER);
    if (!block) {
        fclose(file);
        return false;
    }
    hub_sha256_init(&sha->ctx);
    uint64_t remaining = prefix_len;
    bool ok = true;
    while (remaining > 0) {
#ifdef ALICEHUB_VITA
        hub_vita_keep_awake();
#endif
        if (stop(transfer)) {
            ok = false;
            break;
        }
        size_t want = remaining > ONLINE_IO_BUFFER ? ONLINE_IO_BUFFER : (size_t)remaining;
        size_t n = fread(block, 1, want, file);
        if (n > 0) {
            hub_sha256_update(&sha->ctx, block, n);
            remaining -= n;
        }
        if (n < want) {
            ok = false;
            break;
        }
    }
    free(block);
    fclose(file);
    if (ok) {
        sha->hashed_bytes = prefix_len;
        sha->active = true;
    }
    return ok;
}

static bool finish_stream_sha(const char *path, const OnlineEntry *entry,
                              StreamSha *sha, OnlineTransfer *transfer)
{
    if (stop(transfer))
        return false;
    uint64_t file_size = 0;
    if (sha->active && sha->hashed_bytes == entry->size &&
        file_regular_size(path, &file_size) && file_size == entry->size &&
        present_bytes(path, entry->size) == entry->size) {
        unsigned char hash[32];
        char actual[ONLINE_SHA_SIZE];
        hub_sha256_final(&sha->ctx, hash);
        sha->active = false;
        for (size_t i = 0; i < sizeof(hash); ++i)
            snprintf(actual + i * 2, 3, "%02x", hash[i]);
        return !strcmp(actual, entry->sha256);
    }
    return online_verified_file(path, entry, transfer);
}

typedef struct {
    const OnlineEntry *entry;
    const char *path, *meta, *url;
    OnlineTransfer *transfer;
    OnlineStallDetector *stall_detector;
    StreamSha *stream_sha;
    FILE *output;
#ifdef ALICEHUB_VITA
    SceUID resume_fd;
#endif
    char *output_buf;
    uint64_t offset, present, received;
    long status;
    CURLcode result;
    bool rejected, malformed, encoding, storage_error;
    bool force_fresh, allow_stall_abort, initial_range_unsupported, validated_partial;
    bool resumable, low_speed_stalled, range_ignored;
    char previous_tag[ONLINE_ETAG_SIZE], tag[ONLINE_ETAG_SIZE], range[96], length[32], accept_ranges[32];
} Payload;

static bool accept_ranges_has_token(const char *header, const char *token)
{
    if (!header || !*header)
        return false;
    size_t tok_len = strlen(token);
    const char *p = header;
    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == ',')
            ++p;
        if (!*p)
            break;
        const char *start = p;
        while (*p && *p != ',')
            ++p;
        const char *end = p;
        while (end > start && (end[-1] == ' ' || end[-1] == '\t'))
            --end;
        if ((size_t)(end - start) == tok_len && !strncasecmp(start, token, tok_len))
            return true;
    }
    return false;
}

static void optional_header_value(const char *line, const char *name, char *out, size_t cap)
{
    size_t key = strlen(name);
    if (*out || strncasecmp(line, name, key) || line[key] != ':')
        return;
    line += key + 1;
    while (*line == ' ' || *line == '\t')
        ++line;
    size_t length = strlen(line);
    while (length && (line[length - 1] == ' ' || line[length - 1] == '\t'))
        --length;
    if (!length || length >= cap)
        return;
    memcpy(out, line, length);
    out[length] = 0;
}

static bool header_value(const char *line, const char *name, char *out, size_t cap)
{
    size_t key = strlen(name);
    if (strncasecmp(line, name, key) || line[key] != ':')
        return false;
    line += key + 1;
    while (*line == ' ' || *line == '\t')
        ++line;
    size_t length = strlen(line);
    while (length && (line[length - 1] == ' ' || line[length - 1] == '\t'))
        --length;
    if (!length || length >= cap || *out) {
        *out = 0;
        return true;
    }
    memcpy(out, line, length);
    out[length] = 0;
    return false;
}

#ifdef ALICEHUB_VITA
static ssize_t vita_resume_write(void *cookie, const char *buf, size_t len)
{
    SceUID fd = *(SceUID *)cookie;
    size_t done = 0;
    while (done < len) {
        int n = sceIoWrite(fd, buf + done, (SceSize)(len - done));
        if (n <= 0) {
            errno = EIO;
            return -1;
        }
        done += (size_t)n;
    }
    return (ssize_t)done;
}

static int vita_resume_close(void *cookie)
{
    return sceIoClose(*(SceUID *)cookie) < 0 ? EOF : 0;
}

static FILE *vita_resume_output(Payload *p)
{
    /* VitaSDK newlib uses sceIoLseek32 for stdio append. Seek once with
     * SceOff, checking that the cached prefix still ends at the requested byte. */
    p->resume_fd = sceIoOpen(p->path, SCE_O_WRONLY, 0);
    if (p->resume_fd < 0)
        return NULL;
    FILE *file = NULL;
    if (sceIoLseek(p->resume_fd, 0, SCE_SEEK_END) == (SceOff)p->offset) {
        cookie_io_functions_t ops = {.write = vita_resume_write, .close = vita_resume_close};
        file = fopencookie(&p->resume_fd, "w", ops);
    }
    if (!file)
        sceIoClose(p->resume_fd);
    return file;
}
#endif

static bool prepare_payload(Payload *p)
{
    bool append = p->status == 206 &&
                  online_resume_matches(p->range, p->tag, p->previous_tag, p->offset, p->entry->size);
#ifdef ALICEHUB_VITA
    /* A 206 to If-Range can omit the original ETag. Never accept a
     * conflicting validator or a partial response at a different offset. */
    if (p->status == 206 && p->meta && p->offset && can_resume_by_hash(p->entry) &&
        (!*p->previous_tag || !*p->tag))
        append = online_content_range(p->range, p->offset, p->entry->size);
#endif
    p->present = append ? p->offset : 0;
    char length[32];
    snprintf(length, sizeof(length), "%" PRIu64, p->entry->size - p->present);
    if (p->malformed || p->encoding || (!append && p->status != 200) ||
        (*p->length && strcmp(p->length, length)) || (!append && *p->range)) {
        p->rejected = true;
        return false;
    }
#ifdef ALICEHUB_VITA
    p->output = append ? vita_resume_output(p) : fopen(p->path, "wb");
#else
    p->output = fopen(p->path, append ? "ab" : "wb");
#endif
    if (p->output) {
        char *buf = malloc(ONLINE_IO_BUFFER);
        if (buf) {
            if (setvbuf(p->output, buf, _IOFBF, ONLINE_IO_BUFFER) == 0)
                p->output_buf = buf;
            else
                free(buf);
        }
    }
    if (!p->output || (!append && p->meta && !write_resume(p->meta, p->url, p->entry, p->tag))) {
        p->storage_error = true;
        if (p->stream_sha)
            p->stream_sha->active = false;
        return false;
    }
    if (p->stream_sha) {
        if (!append) {
            hub_sha256_init(&p->stream_sha->ctx);
            p->stream_sha->hashed_bytes = 0;
            p->stream_sha->active = true;
        } else if (!p->stream_sha->active || p->stream_sha->hashed_bytes != p->offset) {
            p->stream_sha->active = false;
        }
    }
    if (append) {
        p->validated_partial = true;
        p->resumable = p->meta != NULL;
    } else {
        if (p->offset && p->status == 200) {
            bool if_range_mismatch = *p->previous_tag &&
                                     online_strong_etag(p->tag) &&
                                     strcmp(p->tag, p->previous_tag) != 0;
            if (!if_range_mismatch)
                p->range_ignored = true;
        }
        bool accept_ranges_none = accept_ranges_has_token(p->accept_ranges, "none");
        p->resumable = p->meta != NULL &&
                       !p->initial_range_unsupported &&
                       !accept_ranges_none &&
                       !p->range_ignored &&
                       (online_strong_etag(p->tag) || can_resume_by_hash(p->entry));
    }
    if (p->stall_detector) {
        bool enable = p->allow_stall_abort && p->resumable && p->present < p->entry->size;
        online_stall_detector_start(p->stall_detector, monotonic_ms(), enable);
    }
    return true;
}

static size_t payload_header(char *header, size_t size, size_t count, void *data)
{
    Payload *p = data;
    size_t n = size * count;
    if (p->output)
        return n;
    if (n >= 4096 || memchr(header, 0, n))
        return 0;
    char line[4096];
    memcpy(line, header, n);
    line[n] = 0;
    line[strcspn(line, "\r\n")] = 0;
    if (!strncmp(line, "HTTP/", 5)) {
        p->status = 0;
        sscanf(line, "HTTP/%*s %ld", &p->status);
        *p->tag = *p->range = *p->length = *p->accept_ranges = 0;
        p->malformed = p->encoding = false;
    } else if (!*line && p->status >= 200) {
        if (!prepare_payload(p))
            return 0;
    } else if (*line) {
        char encoding[24] = {0};
        p->malformed |= header_value(line, "ETag", p->tag, sizeof(p->tag));
        p->malformed |= header_value(line, "Content-Range", p->range, sizeof(p->range));
        p->malformed |= header_value(line, "Content-Length", p->length, sizeof(p->length));
        p->malformed |= header_value(line, "Content-Encoding", encoding, sizeof(encoding));
        p->encoding |= *encoding && strcasecmp(encoding, "identity");
        optional_header_value(line, "Accept-Ranges", p->accept_ranges, sizeof(p->accept_ranges));
    }
    return n;
}

static int payload_progress(void *data, curl_off_t total, curl_off_t now,
                            curl_off_t upload_total, curl_off_t uploaded)
{
    (void)total;
    (void)now;
    (void)upload_total;
    (void)uploaded;
    Payload *p = data;
    if (stop(p->transfer))
        return 1;
#ifdef ALICEHUB_VITA
    hub_vita_keep_awake();
#endif
    if (p->output && p->stall_detector && p->present < p->entry->size) {
        if (online_stall_detector_sample(p->stall_detector, 0, monotonic_ms())) {
            p->low_speed_stalled = true;
            return 1;
        }
    }
    return 0;
}

static size_t payload_body(char *body, size_t size, size_t count, void *data)
{
    Payload *p = data;
    size_t n = size * count;
    if (!p->output || stop(p->transfer) || n > p->entry->size - p->present)
        return 0;
    size_t written = fwrite(body, 1, n, p->output);
    p->present += written;
    p->received += written;
    if (written > 0 && p->stream_sha && p->stream_sha->active) {
        hub_sha256_update(&p->stream_sha->ctx, body, written);
        p->stream_sha->hashed_bytes += written;
    }
    if (written != n) {
        p->storage_error = true;
        if (p->stream_sha)
            p->stream_sha->active = false;
        p->transfer->report(p->transfer->context, p->present, p->received);
        return written;
    }
    p->transfer->report(p->transfer->context, p->present, p->received);
    if (written > 0 && p->stall_detector && p->present < p->entry->size) {
        if (online_stall_detector_sample(p->stall_detector, (uint64_t)written, monotonic_ms())) {
            p->low_speed_stalled = true;
            return 0;
        }
    }
    return written;
}

#define ONLINE_FETCH_ATTEMPTS 5

static bool transient_failure(const Payload *p)
{
    if (p->storage_error)
        return false;
    if (p->status >= 300)
        return transient_code(p->result, p->status);
    if (p->rejected || p->result == CURLE_OK)
        return false;
    return transient_code(p->result, p->status);
}

static bool wait_ms_cancellable(OnlineTransfer *transfer, unsigned wait)
{
    while (wait && !stop(transfer)) {
        unsigned slice = wait > 100 ? 100 : wait;
#ifdef __SWITCH__
        svcSleepThread((s64)slice * 1000000);
#else
        struct timespec ts = {0, (long)slice * 1000000L};
        nanosleep(&ts, NULL);
#endif
        wait -= slice;
    }
    return !stop(transfer);
}

static bool wait_before_retry(OnlineTransfer *transfer, unsigned attempt)
{
    unsigned wait = attempt < 4 ? 500u << (attempt - 1) : 4000;
    return wait_ms_cancellable(transfer, wait);
}

static bool fetch_payload(Payload *p)
{
    p->transfer->error[0] = 0;
    CURL *curl = acquire_curl(p->url, p->transfer);
    if (!curl)
        return false;
    if (p->force_fresh) {
        curl_easy_setopt(curl, CURLOPT_FRESH_CONNECT, 1L);
        curl_easy_setopt(curl, CURLOPT_FORBID_REUSE, 1L);
    }
    if (p->stall_detector) {
        /* Let OnlineStallDetector handle adaptive low-speed stalls; keep 1 B/s timeout for pure dead sockets. */
        curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1L);
#ifdef ALICEHUB_VITA
        curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 30L);
#else
        curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 20L);
#endif
        curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, payload_progress);
        curl_easy_setopt(curl, CURLOPT_XFERINFODATA, p);
    }
    struct curl_slist *headers = NULL;
    if (p->offset) {
        char range[32], if_range[ONLINE_ETAG_SIZE + 16];
        snprintf(range, sizeof(range), "%" PRIu64 "-", p->offset);
        if (*p->previous_tag) {
            snprintf(if_range, sizeof(if_range), "If-Range: %s", p->previous_tag);
            headers = curl_slist_append(NULL, if_range);
            if (!headers) {
                release_curl(p->transfer, curl, false);
                return false;
            }
            curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
        }
        curl_easy_setopt(curl, CURLOPT_RANGE, range);
    }
    char errbuf[CURL_ERROR_SIZE] = {0};
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, errbuf);
    curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, payload_header);
    curl_easy_setopt(curl, CURLOPT_HEADERDATA, p);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, payload_body);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, p);
    CURLcode result = curl_easy_perform(curl);
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    p->result = result;
    if (!p->status)
        p->status = status;
    bool had_output = p->output != NULL;
    if (p->output) {
        if (fflush(p->output))
            p->storage_error = true;
#if defined(ALICEHUB_VITA)
        /* Vita ux0:/SD2Vita sceIoSyncByFd can return EINVAL/ENOSYS; commit_device()
         * syncs ux0: after transaction commit. */
#elif defined(__SWITCH__) || !defined(__linux__)
        if (!p->storage_error && fsync(fileno(p->output)) != 0 && errno != EINVAL && errno != ENOSYS)
            p->storage_error = true;
#else
        /* Cached multi-file installs (p->meta != NULL) rely on the single syncfs()
         * durability barrier before commit in online_install.c; standalone downloads
         * (online_fetch_verified_to, p->meta == NULL) still flush directly. */
        if (!p->storage_error && !p->meta && fsync(fileno(p->output)) != 0 && errno != EINVAL && errno != ENOSYS)
            p->storage_error = true;
#endif
        if (fclose(p->output))
            p->storage_error = true;
        p->output = NULL;
    }
    free(p->output_buf);
    p->output_buf = NULL;
    if (p->stream_sha && p->stream_sha->active) {
        if (p->storage_error || (had_output && p->present != p->stream_sha->hashed_bytes))
            p->stream_sha->active = false;
    }
    release_curl(p->transfer, curl, p->low_speed_stalled || result != CURLE_OK);
    curl_slist_free_all(headers);
    if (p->storage_error)
        snprintf(p->transfer->error, sizeof(p->transfer->error), "Could not write download to SD");
    else if (p->low_speed_stalled)
        snprintf(p->transfer->error, sizeof(p->transfer->error), "Download stalled; reconnecting");
    else if (p->rejected && status < 300)
        snprintf(p->transfer->error, sizeof(p->transfer->error), "Server sent an invalid download range or length");
    else if (result != CURLE_OK)
        http_error(p->transfer, "Download", status, result, errbuf);
    else if (p->present != p->entry->size)
        snprintf(p->transfer->error, sizeof(p->transfer->error), "Incomplete response");
    else
        return true;
    return false;
}

bool online_fetch_file(const char *id, const OnlineEntry *entry, const char *cache,
                       char path[HUB_PATH_SIZE], OnlineTransfer *transfer)
{
    char meta[HUB_PATH_SIZE], url[ONLINE_URL_SIZE];
    if (!cache_paths(cache, entry, path, meta) || !online_payload_url(id, entry->key, url))
        return false;
    OnlineStallDetector detector;
    online_stall_detector_init(&detector);
    StreamSha stream_sha = {0};
    uint64_t received = 0;
    unsigned attempt = 1;
    unsigned stall_reconnects = 0;
    bool force_fresh = false;
    bool range_unsupported = false;
    bool retry_full = false;
    for (;;) {
        uint64_t offset = retry_full ? 0 : present_bytes(path, entry->size);
#ifdef ALICEHUB_VITA
        if (offset && !received && transfer->report)
            transfer->report(transfer->context, offset, 0);
#endif
        if (offset == entry->size && online_verified_file(path, entry, transfer)) {
            transfer->error[0] = 0;
            return true;
        }
        if (stop(transfer))
            return false;
        Payload p = {
            .entry = entry, .path = path, .meta = meta, .url = url,
            .transfer = transfer, .stall_detector = &detector, .stream_sha = &stream_sha,
            .received = received,
            .force_fresh = force_fresh,
            .allow_stall_abort = stall_reconnects < ONLINE_MAX_STALL_RECONNECTS,
            .initial_range_unsupported = range_unsupported
        };
        if (offset && offset < entry->size && resume_candidate(meta, url, entry, p.previous_tag))
            p.offset = offset;
        if (p.offset > 0 && (!stream_sha.active || stream_sha.hashed_bytes != p.offset)) {
            hash_file_prefix(path, p.offset, &stream_sha, transfer);
            if (stop(transfer))
                return false;
        }
        if (fetch_payload(&p))
            break;
        received = p.received;
        if (stop(transfer))
            return false;
        if (p.present)
            retry_full = false;
        if (p.validated_partial && !p.rejected && p.present > p.offset)
            range_unsupported = false;
        else if (p.range_ignored)
            range_unsupported = true;
        if (p.storage_error) {
            stream_sha.active = false;
            return false;
        }
        if (p.low_speed_stalled) {
            uint64_t new_offset = present_bytes(path, entry->size);
            uint64_t advanced = new_offset > offset ? new_offset - offset : 0;
            if (detector.last_connection_recovered && advanced >= ONLINE_PROGRESS_RESET_BYTES) {
                attempt = 1;
                stall_reconnects = 0;
            }
            ++stall_reconnects;
            force_fresh = true;
            if (!wait_ms_cancellable(transfer, ONLINE_STALL_RECONNECT_WAIT_MS))
                return false;
            continue;
        }
        bool resume_rejected = p.offset && (p.status == 416 || (p.status == 206 && p.rejected));
        if (!resume_rejected && !transient_failure(&p))
            return false;
        if (resume_rejected) {
            if (attempt >= ONLINE_FETCH_ATTEMPTS)
                return false;
            /* Leave the prefix intact if the full retry also fails to connect.
             * A validated 200 response will truncate it in prepare_payload. */
            retry_full = true;
            stream_sha.active = false;
            ++attempt;
            force_fresh = false;
            continue;
        }
        uint64_t new_offset = present_bytes(path, entry->size);
        char tag_check[ONLINE_ETAG_SIZE];
        bool can_resume_next = !range_unsupported &&
                               p.resumable &&
                               new_offset > offset &&
                               new_offset < entry->size &&
                               resume_candidate(meta, url, entry, tag_check);
        uint64_t advanced = can_resume_next ? (new_offset - offset) : 0;
        if (advanced >= ONLINE_PROGRESS_RESET_BYTES) {
            attempt = 1;
            force_fresh = false;
            if (!wait_before_retry(transfer, 1))
                return false;
            continue;
        }
        if (attempt >= ONLINE_FETCH_ATTEMPTS)
            return false;
        if (!wait_before_retry(transfer, attempt))
            return false;
        ++attempt;
        force_fresh = false;
    }
    if (finish_stream_sha(path, entry, &stream_sha, transfer))
        return true;
    if (!stop(transfer)) {
        unlink(path);
        unlink(meta);
        snprintf(transfer->error, sizeof(transfer->error), "SHA-256 mismatch: %.128s", entry->path);
    }
    return false;
}

bool online_fetch_verified_to(const char *id, const OnlineEntry *entry, const char *path,
                              OnlineTransfer *transfer)
{
    char url[ONLINE_URL_SIZE];
    if (!entry->size || entry->size > ONLINE_FILE_LIMIT ||
        !online_payload_url(id, entry->key, url) || stop(transfer))
        return false;
    StreamSha stream_sha = {0};
    for (unsigned attempt = 1;; ++attempt) {
        Payload p = {
            .entry = entry, .path = path, .url = url, .transfer = transfer,
            .stream_sha = &stream_sha
        };
        if (fetch_payload(&p))
            break;
        if (stop(transfer) || !transient_failure(&p) || attempt >= ONLINE_FETCH_ATTEMPTS)
            return false;
        if (!wait_before_retry(transfer, attempt))
            return false;
    }
    if (finish_stream_sha(path, entry, &stream_sha, transfer))
        return true;
    if (!stop(transfer))
        snprintf(transfer->error, sizeof(transfer->error), "SHA-256 mismatch: %.128s", entry->path);
    return false;
}
