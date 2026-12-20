#include "update_screen.h"
#include "platform.h"
#include "support_ui.h"
#include "update_check.h"

#ifndef ALICEHUB_LINUX
#include <archive.h>
#include <archive_entry.h>
#endif
#include <ctype.h>
#include <curl/curl.h>
#include <errno.h>
#include <inttypes.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define RELEASE_URL "https://github.com/TomorrowX6/AliceHub/releases/tag/"
#define MAX_RESPONSE (256 * 1024)
#ifndef ALICEHUB_GIT_TIMESTAMP
#define ALICEHUB_GIT_TIMESTAMP 0LL
#endif

typedef enum {
    JOB_NONE = 0,
    JOB_CHECK_AUTO,
    JOB_CHECK_MANUAL,
    JOB_INSTALL,
} UpdateJobKind;

typedef enum {
    STATE_IDLE = 0,
    STATE_CHECKING,
    STATE_AVAILABLE,
    STATE_UP_TO_DATE,
    STATE_DOWNLOADING,
    STATE_INSTALLED,
    STATE_FAILED,
} UpdateState;

static pthread_t worker;
static bool worker_running;
static bool auto_check_enabled;
static UpdateJobKind active_job = JOB_NONE;
static UpdateState ui_state = STATE_IDLE;

static atomic_bool worker_done;
static atomic_bool worker_stop;
static atomic_uint_least64_t progress_done;
static atomic_uint_least64_t progress_total;
static atomic_int progress_phase; /* 0 = downloading, 1 = verifying/installing */

static HubUpdateRelease pending_release;
static HubUpdateRelease available_release;
static bool worker_ok;
static bool worker_found_update;
static char worker_error[160];
static char status_error[160];

typedef struct {
    char data[MAX_RESPONSE];
    size_t length;
} Response;

typedef struct {
    FILE *fp;
    HubSha256 sha;
    uint64_t written;
    bool io_error;
} DownloadSink;

static bool ci_equals(const char *a, const char *b)
{
    if (!a || !b)
        return false;
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b))
            return false;
        ++a;
        ++b;
    }
    return *a == '\0' && *b == '\0';
}

static void sha256_to_hex(const uint8_t hash[32], char hex[65])
{
    static const char digits[] = "0123456789abcdef";
    for (int i = 0; i < 32; ++i) {
        hex[i * 2] = digits[hash[i] >> 4];
        hex[i * 2 + 1] = digits[hash[i] & 0x0f];
    }
    hex[64] = '\0';
}

static size_t receive_json(char *bytes, size_t size, size_t count, void *context)
{
    Response *body = context;
    size_t length = size * count;
    if (length >= sizeof(body->data) - body->length)
        return 0;
    memcpy(body->data + body->length, bytes, length);
    body->length += length;
    body->data[body->length] = 0;
    return length;
}

static uint64_t update_monotonic_ms(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0;
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)(ts.tv_nsec / 1000000);
}

static void notify_download_progress(void)
{
    static atomic_uint_fast64_t last_notify_ms;
    uint64_t now = update_monotonic_ms();
    uint64_t prev = atomic_load_explicit(&last_notify_ms, memory_order_relaxed);
    if (now >= prev + 100u &&
        atomic_compare_exchange_strong_explicit(&last_notify_ms, &prev, now,
                                                memory_order_acq_rel, memory_order_relaxed)) {
        hub_notify_redraw();
    }
}

static size_t write_download(char *bytes, size_t size, size_t count, void *context)
{
    DownloadSink *sink = context;
    size_t length = size * count;
    if (atomic_load(&worker_stop))
        return 0;
    if (fwrite(bytes, 1, length, sink->fp) != length) {
        sink->io_error = true;
        return 0;
    }
    hub_sha256_update(&sink->sha, bytes, length);
    sink->written += length;
    atomic_store(&progress_done, sink->written);
    notify_download_progress();
    return length;
}

static int transfer_progress(void *unused, curl_off_t dltotal, curl_off_t dlnow,
                             curl_off_t ultotal, curl_off_t ulnow)
{
    (void)unused;
    (void)ultotal;
    (void)ulnow;
    if (dltotal > 0)
        atomic_store(&progress_total, (uint64_t)dltotal);
    if (dlnow > 0) {
        atomic_store(&progress_done, (uint64_t)dlnow);
        notify_download_progress();
    }
    return atomic_load(&worker_stop) ? 1 : 0;
}

static void configure_https_curl(CURL *curl, long timeout_secs, bool follow_redirects)
{
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "AliceHub");
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
#if LIBCURL_VERSION_NUM >= 0x075500
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "https");
    curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "https");
#else
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS, (long)CURLPROTO_HTTPS);
    curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS, (long)CURLPROTO_HTTPS);
#endif
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, follow_redirects ? 1L : 0L);
    if (follow_redirects)
        curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 6L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, transfer_progress);
#ifdef ALICEHUB_VITA
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 20L);
    if (timeout_secs > 0) {
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, timeout_secs);
    } else {
        curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1L);
        curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 30L);
    }
#else
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 8L);
    if (timeout_secs > 0) {
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, timeout_secs);
    } else {
        curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1L);
        curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 20L);
    }
#endif
    hub_curl_apply_ca(curl);
}

static bool fetch_json(CURL *curl, Response *body, const char *url, char errbuf[CURL_ERROR_SIZE])
{
    if (atomic_load(&worker_stop))
        return false;
    body->length = 0;
    body->data[0] = 0;
    if (errbuf)
        errbuf[0] = '\0';
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, errbuf);
    curl_easy_setopt(curl, CURLOPT_URL, url);
    long status = 0;
    CURLcode rc = curl_easy_perform(curl);
    if (rc != CURLE_OK) {
        if (errbuf && !errbuf[0])
            snprintf(errbuf, CURL_ERROR_SIZE, "%s", curl_easy_strerror(rc));
        return false;
    }
    return curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status) == CURLE_OK &&
           status == 200;
}

static void run_check_worker(void)
{
    worker_ok = false;
    worker_found_update = false;
    memset(&pending_release, 0, sizeof(pending_release));
    worker_error[0] = '\0';

    if (!hub_update_valid_commit(ALICEHUB_GIT_COMMIT)) {
        worker_ok = true;
        return;
    }

    CURL *curl = curl_easy_init();
    Response *body = calloc(1, sizeof(*body));
    if (!curl || !body) {
        snprintf(worker_error, sizeof(worker_error), "Out of memory");
        if (curl)
            curl_easy_cleanup(curl);
        free(body);
        return;
    }

#ifdef ALICEHUB_VITA
    configure_https_curl(curl, 20L, true);
#else
    configure_https_curl(curl, 6L, true);
#endif
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, receive_json);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, body);

#ifdef ALICEHUB_WINDOWS
    const char *asset_suffix = "windows-x86_64.zip";
    const char *mirror_url = NULL;
#elif defined(ALICEHUB_VITA)
    const char *asset_suffix = "psvita.vpk";
    const char *mirror_url = NULL;
#elif defined(ALICEHUB_LINUX)
    const char *asset_suffix = HUB_STEAMDECK_ASSET_SUFFIX;   /* falls back to legacy *.AppImage */
    const char *mirror_url = HUB_STORE_STEAMDECK_URL;
#else
    const char *asset_suffix = "switch.zip";
    const char *mirror_url = HUB_STORE_HBAS_REPO_URL;
#endif
    (void)asset_suffix;

    HubUpdateRelease gh_rel;
    char cmp_url[HUB_UPDATE_COMPARE_URL_SIZE];
    char errbuf[CURL_ERROR_SIZE] = {0};
    if (fetch_json(curl, body, HUB_UPDATE_API "/releases/latest", errbuf) &&
#if defined(ALICEHUB_LINUX) && !defined(ALICEHUB_VITA) && !defined(ALICEHUB_WINDOWS)
        hub_update_parse_steamdeck_release(body->data, &gh_rel) &&
#else
        hub_update_parse_github_release(body->data, asset_suffix, &gh_rel) &&
#endif
        hub_update_compare_url(ALICEHUB_GIT_COMMIT, gh_rel.tag, cmp_url) &&
        fetch_json(curl, body, cmp_url, errbuf)) {
        worker_ok = true;
        if (hub_update_is_behind(body->data)) {
            pending_release = gh_rel;
            /* Enrich with store.000.moe fast mirror + SHA-256 when synced to the same tag. */
            if (mirror_url && fetch_json(curl, body, mirror_url, NULL)) {
                HubUpdateRelease mirror;
#ifdef ALICEHUB_LINUX
                bool parsed = hub_update_parse_linux_mirror(body->data, &mirror);
#else
                bool parsed = hub_update_parse_hbas_mirror(body->data, &mirror);
#endif
                if (parsed && ci_equals(mirror.tag, gh_rel.tag)) {
                    if (gh_rel.primary_url[0]) {
                        snprintf(pending_release.fallback_url, sizeof(pending_release.fallback_url),
                                 "%s", gh_rel.primary_url);
                    }
                    snprintf(pending_release.primary_url, sizeof(pending_release.primary_url),
                             "%s", mirror.primary_url);
                    if (mirror.sha256[0])
                        strcpy(pending_release.sha256, mirror.sha256);
                    if (pending_release.size == 0 && mirror.size > 0)
                        pending_release.size = mirror.size;
                }
            }
            worker_found_update = true;
        }
    } else if (!atomic_load(&worker_stop) && mirror_url && fetch_json(curl, body, mirror_url, errbuf)) {
        /* Fallback to self-hosted mirror when GitHub API is unreachable. */
        HubUpdateRelease mirror;
#ifdef ALICEHUB_LINUX
        bool parsed = hub_update_parse_linux_mirror(body->data, &mirror);
#else
        bool parsed = hub_update_parse_hbas_mirror(body->data, &mirror);
#endif
        if (parsed) {
            worker_ok = true;
            if (hub_update_mirror_is_newer(&mirror, ALICEHUB_GIT_COMMIT, (int64_t)ALICEHUB_GIT_TIMESTAMP)) {
                pending_release = mirror;
                worker_found_update = true;
            }
        }
    }

    if (!worker_ok && !atomic_load(&worker_stop)) {
        const char *base_err = support_tr("无法连接更新服务器", "更新サーバーに接続できません", "Could not reach update server");
        if (errbuf[0])
            snprintf(worker_error, sizeof(worker_error), "%.96s (%.140s)", base_err, errbuf);
        else
            snprintf(worker_error, sizeof(worker_error), "%s", base_err);
    }

    curl_easy_cleanup(curl);
    free(body);
}

static bool download_file(const char *url, const char *dst_path, uint64_t expected_size,
                          char sha256_out[65], uint64_t *written_out)
{
    if (!url || !*url)
        return false;
    unlink(dst_path);
    FILE *fp = fopen(dst_path, "wb");
    if (!fp)
        return false;

    CURL *curl = curl_easy_init();
    if (!curl) {
        fclose(fp);
        unlink(dst_path);
        return false;
    }

    DownloadSink sink = {.fp = fp, .written = 0, .io_error = false};
    hub_sha256_init(&sink.sha);
    atomic_store(&progress_done, 0);
    atomic_store(&progress_total, expected_size);

    configure_https_curl(curl, 0L, true);
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "identity");
    curl_easy_setopt(curl, CURLOPT_HTTP_CONTENT_DECODING, 0L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_download);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &sink);

    CURLcode res = curl_easy_perform(curl);
    long status = 0;
    bool ok = res == CURLE_OK && !sink.io_error && !atomic_load(&worker_stop) &&
              curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status) == CURLE_OK &&
              status == 200 && sink.written > 0;
    curl_easy_cleanup(curl);

    if (fflush(fp) != 0)
        ok = false;
    if (fclose(fp) != 0)
        ok = false;

    if (!ok) {
        unlink(dst_path);
        return false;
    }

    uint8_t digest[32];
    hub_sha256_final(&sink.sha, digest);
    sha256_to_hex(digest, sha256_out);
    if (written_out)
        *written_out = sink.written;
    return true;
}

#ifdef ALICEHUB_LINUX
static bool linux_self_update_target(char out[HUB_PATH_SIZE])
{
    const char *appimage = getenv("APPIMAGE");
    if (!appimage || appimage[0] != '/')
        return false;
    struct stat st;
    if (stat(appimage, &st) != 0 || !S_ISREG(st.st_mode))
        return false;
    int n = snprintf(out, HUB_PATH_SIZE, "%s", appimage);
    return n > 0 && (size_t)n < HUB_PATH_SIZE;
}

static bool install_linux_update(const HubUpdateRelease *rel)
{
    char target[HUB_PATH_SIZE];
    if (!linux_self_update_target(target)) {
        snprintf(worker_error, sizeof(worker_error), "%s",
                 support_tr("当前非 AppImage 运行环境", "AppImage 環境ではありません",
                            "Not running from a writable AppImage"));
        return false;
    }
    char tmp_path[HUB_PATH_SIZE];
    int n = snprintf(tmp_path, sizeof(tmp_path), "%s.update.tmp", target);
    if (n <= 0 || (size_t)n >= sizeof(tmp_path)) {
        snprintf(worker_error, sizeof(worker_error), "Path too long");
        return false;
    }

    const char *urls[2] = {rel->primary_url, rel->fallback_url};
    bool verified = false;
    const char *last_err = support_tr("下载更新失败", "ダウンロードに失敗しました", "Update download failed");

    for (int i = 0; i < 2; ++i) {
        if (!urls[i][0] || atomic_load(&worker_stop))
            continue;
        atomic_store(&progress_phase, 0);
        hub_notify_redraw();
        char sha_hex[65] = {0};
        uint64_t written = 0;
        if (!download_file(urls[i], tmp_path, rel->size, sha_hex, &written)) {
            last_err = support_tr("下载更新失败", "ダウンロードに失敗しました", "Update download failed");
            continue;
        }

        atomic_store(&progress_phase, 1);
        hub_notify_redraw();
        if (rel->size > 0 && written != rel->size) {
            unlink(tmp_path);
            last_err = support_tr("文件大小校验失败", "ファイルサイズ検証に失敗", "File size mismatch");
            continue;
        }
        if (rel->sha256[0] && !ci_equals(sha_hex, rel->sha256)) {
            unlink(tmp_path);
            last_err = support_tr("SHA-256 校验失败", "SHA-256 検証に失敗", "SHA-256 checksum mismatch");
            continue;
        }

        uint8_t header[16];
        FILE *verify_fp = fopen(tmp_path, "rb");
        size_t got = verify_fp ? fread(header, 1, sizeof(header), verify_fp) : 0;
        if (verify_fp)
            fclose(verify_fp);
        if (!hub_update_valid_elf_header(header, got)) {
            unlink(tmp_path);
            last_err = support_tr("安装包格式无效", "無効な AppImage です", "Invalid AppImage binary");
            continue;
        }

        verified = true;
        break;
    }
    if (!verified) {
        unlink(tmp_path);
        snprintf(worker_error, sizeof(worker_error), "%s", last_err);
        return false;
    }

    if (chmod(tmp_path, 0755) != 0 || rename(tmp_path, target) != 0) {
        unlink(tmp_path);
        snprintf(worker_error, sizeof(worker_error), "%s",
                 support_tr("替换 AppImage 失败，请检查文件权限",
                            "AppImage の置き換えに失敗しました",
                            "Failed to replace AppImage (check permissions)"));
        return false;
    }
    return true;
}
#else
static bool atomic_swap_switch_file(const char *tmp_path, const char *dst_path, const char *old_path)
{
    unlink(old_path);
    bool had_old = rename(dst_path, old_path) == 0;
    if (rename(tmp_path, dst_path) == 0)
        return true;
    if (had_old)
        (void)rename(old_path, dst_path);
    return false;
}

static bool install_switch_update(const HubUpdateRelease *rel)
{
    static const char *const kAllowedNros[4] = {
        "system3.nro",
        "xsystem35.nro",
        "xsystem4.nro",
        "AliceHub.nro",
    };

    char zip_path[HUB_PATH_SIZE];
    int n = snprintf(zip_path, sizeof(zip_path), "%s/update.zip.tmp", hub_root());
    if (n <= 0 || (size_t)n >= sizeof(zip_path)) {
        snprintf(worker_error, sizeof(worker_error), "Path too long");
        return false;
    }

    const char *urls[2] = {rel->primary_url, rel->fallback_url};
    bool extracted[4] = {false, false, false, false};
    char tmp_paths[4][HUB_PATH_SIZE];
    char dst_paths[4][HUB_PATH_SIZE];
    char old_paths[4][HUB_PATH_SIZE];
    for (int i = 0; i < 4; ++i) {
        snprintf(tmp_paths[i], sizeof(tmp_paths[i]), "sdmc:/switch/%s.update.tmp", kAllowedNros[i]);
        snprintf(dst_paths[i], sizeof(dst_paths[i]), "sdmc:/switch/%s", kAllowedNros[i]);
        snprintf(old_paths[i], sizeof(old_paths[i]), "sdmc:/switch/%s.update.old", kAllowedNros[i]);
        unlink(tmp_paths[i]);
    }

    bool verified = false;
    const char *last_err = support_tr("下载更新包失败", "更新パッケージのダウンロードに失敗", "Update download failed");
    unsigned char *buf = malloc(64 * 1024);
    if (!buf) {
        snprintf(worker_error, sizeof(worker_error), "Out of memory");
        return false;
    }

    for (int src_idx = 0; src_idx < 2; ++src_idx) {
        if (!urls[src_idx][0] || atomic_load(&worker_stop))
            continue;
        atomic_store(&progress_phase, 0);
        hub_notify_redraw();
        char sha_hex[65] = {0};
        uint64_t written = 0;
        if (!download_file(urls[src_idx], zip_path, rel->size, sha_hex, &written)) {
            last_err = support_tr("下载更新包失败", "更新パッケージのダウンロードに失敗", "Update download failed");
            continue;
        }

        atomic_store(&progress_phase, 1);
        hub_notify_redraw();
        for (int i = 0; i < 4; ++i) {
            extracted[i] = false;
            unlink(tmp_paths[i]);
        }

        struct archive *a = archive_read_new();
        bool extract_ok = a != NULL;
        if (extract_ok) {
            archive_read_support_format_zip(a);
            archive_read_support_filter_all(a);
            if (archive_read_open_filename(a, zip_path, 32 * 1024) != ARCHIVE_OK)
                extract_ok = false;
        }

        struct archive_entry *entry = NULL;
        while (extract_ok && !atomic_load(&worker_stop)) {
            int r = archive_read_next_header(a, &entry);
            if (r == ARCHIVE_EOF)
                break;
            if (r != ARCHIVE_OK) {
                extract_ok = false;
                break;
            }
            if (archive_entry_filetype(entry) != AE_IFREG)
                continue;
            const char *pathname = archive_entry_pathname(entry);
            if (!pathname)
                continue;
            const char *base = strrchr(pathname, '/');
            base = base ? base + 1 : pathname;
            const char *bslash = strrchr(base, '\\');
            if (bslash)
                base = bslash + 1;

            int slot = -1;
            for (int i = 0; i < 4; ++i) {
                if (ci_equals(base, kAllowedNros[i])) {
                    slot = i;
                    break;
                }
            }
            if (slot < 0)
                continue;

            FILE *out = fopen(tmp_paths[slot], "wb");
            if (!out) {
                extract_ok = false;
                break;
            }
            uint8_t header[0x20];
            size_t header_len = 0;
            size_t total = 0;
            for (;;) {
                if (atomic_load(&worker_stop)) {
                    extract_ok = false;
                    break;
                }
                la_ssize_t got = archive_read_data(a, buf, 64 * 1024);
                if (got < 0) {
                    extract_ok = false;
                    break;
                }
                if (got == 0)
                    break;
                if (header_len < sizeof(header)) {
                    size_t take = sizeof(header) - header_len;
                    if ((size_t)got < take)
                        take = (size_t)got;
                    memcpy(header + header_len, buf, take);
                    header_len += take;
                }
                if (fwrite(buf, 1, (size_t)got, out) != (size_t)got) {
                    extract_ok = false;
                    break;
                }
                total += (size_t)got;
            }
            int flush_rc = fflush(out);
            int close_rc = fclose(out);
            if (flush_rc != 0 || close_rc != 0)
                extract_ok = false;
            if (extract_ok && total >= 4096 && hub_update_valid_nro_header(header, header_len)) {
                extracted[slot] = true;
            } else {
                unlink(tmp_paths[slot]);
                extract_ok = false;
            }
        }

        if (a)
            archive_read_free(a);
        unlink(zip_path);

        if (extract_ok && extracted[3]) {
            verified = true;
            break;
        }
        for (int i = 0; i < 4; ++i) {
            extracted[i] = false;
            unlink(tmp_paths[i]);
        }
        last_err = support_tr("更新包校验失败", "更新パッケージの検証に失敗", "Update archive verification failed");
    }

    free(buf);
    if (!verified) {
        for (int i = 0; i < 4; ++i)
            unlink(tmp_paths[i]);
        snprintf(worker_error, sizeof(worker_error), "%s", last_err);
        return false;
    }

    hub_exit_lock();
    bool swapped[4] = {false, false, false, false};
    bool swap_ok = true;
    for (int i = 0; i < 4; ++i) {
        if (!extracted[i])
            continue;
        if (!atomic_swap_switch_file(tmp_paths[i], dst_paths[i], old_paths[i])) {
            swap_ok = false;
            break;
        }
        swapped[i] = true;
    }
    if (!swap_ok) {
        for (int i = 3; i >= 0; --i) {
            if (swapped[i]) {
                unlink(dst_paths[i]);
                (void)rename(old_paths[i], dst_paths[i]);
            }
            unlink(tmp_paths[i]);
        }
        hub_exit_unlock();
        snprintf(worker_error, sizeof(worker_error), "%s",
                 support_tr("写入 NRO 文件失败", "NRO ファイルの書き込みに失敗", "Failed to replace NRO files"));
        return false;
    }
    for (int i = 0; i < 4; ++i) {
        if (swapped[i])
            unlink(old_paths[i]);
    }
    hub_exit_unlock();
    return true;
}
#endif

static void *worker_main(void *arg)
{
    UpdateJobKind job = (UpdateJobKind)(intptr_t)arg;
    if (hub_socket_acquire()) {
        if (job == JOB_CHECK_AUTO || job == JOB_CHECK_MANUAL) {
            run_check_worker();
        } else if (job == JOB_INSTALL) {
            worker_error[0] = '\0';
            atomic_store(&progress_phase, 0);
#ifdef ALICEHUB_LINUX
            worker_ok = install_linux_update(&available_release);
#else
            worker_ok = install_switch_update(&available_release);
#endif
        }
        hub_socket_release();
    } else {
        worker_ok = false;
        snprintf(worker_error, sizeof(worker_error), "%s",
                 support_tr("网络初始化失败", "ネットワーク初期化に失敗", "Network unavailable"));
    }
    atomic_store(&worker_done, true);
    hub_notify_redraw();
    return NULL;
}

static bool start_worker(UpdateJobKind job)
{
    if (worker_running)
        return false;
    atomic_store(&worker_done, false);
    atomic_store(&worker_stop, false);
    atomic_store(&progress_done, 0);
    atomic_store(&progress_total, 0);
    atomic_store(&progress_phase, 0);
    active_job = job;

    pthread_attr_t attr;
    if (pthread_attr_init(&attr) != 0) {
        active_job = JOB_NONE;
        return false;
    }
    bool ok = pthread_attr_setstacksize(&attr, 256 * 1024) == 0 &&
              pthread_create(&worker, &attr, worker_main, (void *)(intptr_t)job) == 0;
    pthread_attr_destroy(&attr);
    if (ok) {
        worker_running = true;
    } else {
        active_job = JOB_NONE;
    }
    return ok;
}

void hub_start_update_check(void)
{
#ifdef ALICEHUB_MACOS
    return;
#endif
    auto_check_enabled = hub_update_enabled(hub_root());
    if (!auto_check_enabled || !hub_https_ready() || !hub_update_valid_commit(ALICEHUB_GIT_COMMIT))
        return;
    if (start_worker(JOB_CHECK_AUTO))
        ui_state = STATE_CHECKING;
}

void hub_stop_update_check(void)
{
    if (!worker_running)
        return;
    atomic_store(&worker_stop, true);
    pthread_join(worker, NULL);
    worker_running = false;
    active_job = JOB_NONE;
}

static const char *title(void)
{
    return support_tr("检查更新", "アップデートを確認", "Check for updates");
}

void hub_poll_update_check(HubApp *app)
{
    if (!worker_running || !atomic_load(&worker_done))
        return;
    UpdateJobKind finished_job = active_job;
    bool canceled = atomic_load(&worker_stop);
    hub_stop_update_check();
    hub_notify_redraw();

    if (finished_job == JOB_CHECK_AUTO || finished_job == JOB_CHECK_MANUAL) {
        if (canceled) {
            ui_state = available_release.tag[0] ? STATE_AVAILABLE : STATE_IDLE;
            return;
        }
        if (finished_job == JOB_CHECK_AUTO && !auto_check_enabled) {
            ui_state = STATE_IDLE;
            return;
        }
        if (worker_ok && worker_found_update) {
            available_release = pending_release;
            ui_state = STATE_AVAILABLE;
            if (finished_job == JOB_CHECK_AUTO) {
                hub_toast(app, support_tr("AliceHub 有可用更新：请查看设置",
                                          "AliceHub の更新は設定から確認できます",
                                          "AliceHub update available in Settings"));
            }
        } else if (worker_ok) {
            memset(&available_release, 0, sizeof(available_release));
            ui_state = STATE_UP_TO_DATE;
            if (finished_job == JOB_CHECK_MANUAL) {
                hub_toast(app, support_tr("当前已是最新版本", "最新バージョンです", "Already up to date"));
            }
        } else {
            snprintf(status_error, sizeof(status_error), "%s", worker_error);
            ui_state = finished_job == JOB_CHECK_MANUAL ? STATE_FAILED : STATE_IDLE;
        }
    } else if (finished_job == JOB_INSTALL) {
        if (canceled) {
            ui_state = STATE_AVAILABLE;
            hub_toast(app, support_tr("已取消更新", "アップデートをキャンセルしました", "Update cancelled"));
        } else if (worker_ok) {
            ui_state = STATE_INSTALLED;
            char detail[192];
            snprintf(detail, sizeof(detail),
                     support_tr("已成功更新至 %s，请重启 AliceHub 以使用新版本。",
                                "%s へ更新しました。反映するには AliceHub を再起動してください。",
                                "Updated to %s. Restart AliceHub to use the new version."),
                     available_release.tag);
            hub_dialog(app, title(), detail);
        } else {
            snprintf(status_error, sizeof(status_error), "%s", worker_error);
            ui_state = STATE_FAILED;
            hub_dialog(app, title(), status_error[0] ? status_error :
                       support_tr("更新失败", "更新に失敗しました", "Update failed"));
        }
    }
}

static void release_url(char url[sizeof(RELEASE_URL) + HUB_UPDATE_TAG_SIZE])
{
    snprintf(url, sizeof(RELEASE_URL) + HUB_UPDATE_TAG_SIZE, "%s%s", RELEASE_URL, available_release.tag);
}

static bool can_self_install(void)
{
    if (!available_release.tag[0] || !available_release.primary_url[0])
        return false;
#if defined(ALICEHUB_WINDOWS) || defined(ALICEHUB_VITA)
    return false;
#elif defined(ALICEHUB_LINUX)
    char target[HUB_PATH_SIZE];
    return linux_self_update_target(target);
#else
    return true;
#endif
}

static void draw(HubApp *app, size_t *focus, const HubGame *unused)
{
    (void)focus;
    (void)unused;
    char subtitle[128];
    const char *auto_label = auto_check_enabled
        ? support_tr("自动检查：开", "自動確認：オン", "Auto-check: On")
        : support_tr("自动检查：关", "自動確認：オフ", "Auto-check: Off");
    if (strlen(ALICEHUB_GIT_COMMIT) >= 7) {
        snprintf(subtitle, sizeof(subtitle), "%s · %.7s", auto_label, ALICEHUB_GIT_COMMIT);
    } else if (ALICEHUB_GIT_COMMIT[0]) {
        snprintf(subtitle, sizeof(subtitle), "%s · %s", auto_label, ALICEHUB_GIT_COMMIT);
    } else {
        snprintf(subtitle, sizeof(subtitle), "%s", auto_label);
    }
    hub_heading(app, title(), subtitle);

    if (ui_state == STATE_CHECKING) {
        hub_empty(app, support_tr("正在检查新版本…", "アップデートを確認中…", "Checking for updates…"),
                  support_tr("正在连接 GitHub 与自建更新源。",
                             "GitHub および更新ミラーへ接続しています。",
                             "Contacting GitHub and update mirror."));
        hub_hints(app, NULL, support_tr("取消", "キャンセル", "Cancel"), NULL);
    } else if (ui_state == STATE_DOWNLOADING) {
        uint64_t done = atomic_load(&progress_done);
        uint64_t total = atomic_load(&progress_total);
        int phase = atomic_load(&progress_phase);
        char heading[96], detail[160];
        if (phase == 1) {
            snprintf(heading, sizeof(heading), "%s",
                     support_tr("正在校验并安装更新…", "検証・インストール中…", "Verifying & installing…"));
            snprintf(detail, sizeof(detail), "%s",
                     support_tr("请勿断电或强行退出。", "電源を切ったり強制終了しないでください。",
                                "Please do not power off or exit."));
        } else if (total > 0) {
            unsigned pct = (unsigned)((done * 100ULL) / total);
            if (pct > 100)
                pct = 100;
            snprintf(heading, sizeof(heading),
                     support_tr("正在下载 %s… %u%%", "%s をダウンロード中… %u%%", "Downloading %s… %u%%"),
                     available_release.tag, pct);
            snprintf(detail, sizeof(detail), "%.1f MB / %.1f MB",
                     (double)done / (1024.0 * 1024.0), (double)total / (1024.0 * 1024.0));
        } else {
            snprintf(heading, sizeof(heading),
                     support_tr("正在下载 %s…", "%s をダウンロード中…", "Downloading %s…"),
                     available_release.tag);
            snprintf(detail, sizeof(detail), "%.1f MB", (double)done / (1024.0 * 1024.0));
        }
        hub_empty(app, heading, detail);
        hub_hints(app, NULL, phase == 0 ? support_tr("取消", "キャンセル", "Cancel") : NULL, NULL);
    } else if (ui_state == STATE_INSTALLED) {
        char heading[96];
        snprintf(heading, sizeof(heading),
                 support_tr("更新已安装（%s）", "更新をインストールしました（%s）", "Update installed (%s)"),
                 available_release.tag);
        hub_empty(app, heading,
                  support_tr("重启 AliceHub 即可生效。", "AliceHub を再起動すると反映されます。",
                             "Restart AliceHub to run the new version."));
        hub_hints(app, NULL, support_back(), NULL);
    } else if (ui_state == STATE_AVAILABLE && available_release.tag[0]) {
        char url[sizeof(RELEASE_URL) + HUB_UPDATE_TAG_SIZE];
        char card_title[128];
        release_url(url);
        if (available_release.size > 0) {
            snprintf(card_title, sizeof(card_title),
                     support_tr("发现新版本 %s（%.1f MB）", "新バージョン %s（%.1f MB）", "Update available: %s (%.1f MB)"),
                     available_release.tag, (double)available_release.size / (1024.0 * 1024.0));
        } else {
            snprintf(card_title, sizeof(card_title),
                     support_tr("发现新版本 %s", "新バージョン %s", "Update available: %s"),
                     available_release.tag);
        }
        hub_link_card(app, card_title, url);
        hub_hints_extra(app,
                        can_self_install()
                            ? support_tr("立即更新", "今すぐ更新", "Update now")
                            : support_tr("查看发布页", "リリースを表示", "View release"),
                        support_back(),
                        can_self_install() ? support_tr("查看发布页", "リリースを表示", "View release") : NULL,
                        auto_check_enabled ? support_tr("关闭自动检查", "自動確認オフ", "Auto: Off")
                                           : support_tr("开启自动检查", "自動確認オン", "Auto: On"),
                        false);
    } else if (ui_state == STATE_UP_TO_DATE) {
        hub_empty(app, support_tr("当前已是最新版本", "最新バージョンです", "Already up to date"),
                  support_tr("启动时自动检查 GitHub 与镜像上的最新版本。",
                             "起動時に最新リリースを確認します。",
                             "Checks GitHub and mirror for the latest release on startup."));
        hub_hints_extra(app,
                        support_tr("重新检查", "再確認", "Check again"),
                        support_back(),
                        NULL,
                        auto_check_enabled ? support_tr("关闭自动检查", "自動確認オフ", "Auto: Off")
                                           : support_tr("开启自动检查", "自動確認オン", "Auto: On"),
                        false);
    } else if (ui_state == STATE_FAILED) {
        hub_empty(app, support_tr("更新操作失败", "更新に失敗しました", "Update failed"),
                  status_error[0] ? status_error :
                  support_tr("请检查网络后重试。", "ネットワークを確認して再試行してください。",
                             "Check your network connection and retry."));
        hub_hints_extra(app,
                        support_tr("重试", "再試行", "Retry"),
                        support_back(),
                        available_release.tag[0] ? support_tr("查看发布页", "リリースを表示", "View release") : NULL,
                        auto_check_enabled ? support_tr("关闭自动检查", "自動確認オフ", "Auto: Off")
                                           : support_tr("开启自动检查", "自動確認オン", "Auto: On"),
                        false);
    } else {
        hub_empty(app, title(),
                  support_tr("可应用内检查并下载最新版本的 AliceHub。",
                             "アプリ内で AliceHub の最新バージョンを確認・更新できます。",
                             "Check for and install the latest AliceHub update in-app."));
        hub_hints_extra(app,
                        support_tr("立即检查更新", "今すぐ確認", "Check now"),
                        support_back(),
                        NULL,
                        auto_check_enabled ? support_tr("关闭自动检查", "自動確認オフ", "Auto: Off")
                                           : support_tr("开启自动检查", "自動確認オン", "Auto: On"),
                        false);
    }
}

static bool input(HubApp *app, size_t *focus, const HubGame *unused, HubInput event)
{
    (void)focus;
    (void)unused;

    if (ui_state == STATE_CHECKING || ui_state == STATE_DOWNLOADING) {
        if (event == HUB_BACK && atomic_load(&progress_phase) == 0) {
            atomic_store(&worker_stop, true);
            return true;
        }
        return true;
    }

    if (event == HUB_SECONDARY && ui_state != STATE_INSTALLED) {
        if (hub_update_set_enabled(hub_root(), !auto_check_enabled)) {
            auto_check_enabled = !auto_check_enabled;
        } else {
            hub_toast(app, support_tr("无法保存设置", "設定を保存できません", "Could not save settings"));
        }
        return true;
    }

    if (event == HUB_CONFIRM) {
        if ((ui_state == STATE_AVAILABLE || ui_state == STATE_FAILED) && available_release.tag[0]) {
            if (can_self_install()) {
                if (!hub_https_ready()) {
                    hub_toast(app, support_tr("网络不可用", "ネットワークを利用できません", "Network unavailable"));
                    return true;
                }
                if (start_worker(JOB_INSTALL))
                    ui_state = STATE_DOWNLOADING;
                return true;
            }
            char url[sizeof(RELEASE_URL) + HUB_UPDATE_TAG_SIZE];
            release_url(url);
            bool ok = hub_open_url(url);
            hub_wait_for_release(app);
            if (!ok)
                hub_dialog(app, title(), url);
            return true;
        }
        if (ui_state != STATE_INSTALLED) {
            if (!hub_https_ready()) {
                hub_toast(app, support_tr("网络不可用", "ネットワークを利用できません", "Network unavailable"));
                return true;
            }
            if (start_worker(JOB_CHECK_MANUAL))
                ui_state = STATE_CHECKING;
            return true;
        }
    }

    if (event == HUB_ACTION && available_release.tag[0]) {
        char url[sizeof(RELEASE_URL) + HUB_UPDATE_TAG_SIZE];
        release_url(url);
        bool ok = hub_open_url(url);
        hub_wait_for_release(app);
        if (!ok)
            hub_dialog(app, title(), url);
        return true;
    }

    return false;
}

void hub_register_update_check(HubApp *app)
{
#ifdef ALICEHUB_MACOS
    (void)app;
    return;
#endif
    auto_check_enabled = hub_update_enabled(hub_root());
    static const HubScreen screen = {"update-check", draw, input};
    static const HubActionEntry entry = {.screen_id = "update-check", .label_fn = title};
    hub_register_screen(app, &screen);
    hub_register_action(app, HUB_SETTING_ENTRY, &entry);
}
