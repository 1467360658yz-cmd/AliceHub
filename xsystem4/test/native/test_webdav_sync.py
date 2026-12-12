#!/usr/bin/env python3
"""Host native C regression tests for Switch & Linux Hub WebDAV save sync.

Compiles cmake/switch/hub/webdav_sync.c + xsystem4/src/cJSON.c against real
libcurl and exercises end-to-end WebDAV operations against a local HTTP server.

Run: python3 xsystem4/test/native/test_webdav_sync.py
"""
import base64
import http.server
from pathlib import Path
import subprocess
import tempfile
import threading
import unittest
from urllib.parse import quote, unquote

REPO_ROOT = Path(__file__).resolve().parents[3]
HUB_DIR = REPO_ROOT / "cmake/switch/hub"
XS4_DIR = REPO_ROOT / "xsystem4"


class _MiniWebDavHandler(http.server.BaseHTTPRequestHandler):
    def log_message(self, fmt, *args):
        pass

    def _norm(self, raw_path: str) -> str:
        raw_path = raw_path.split("?", 1)[0].split("#", 1)[0]
        decoded = unquote(raw_path)
        parts = [p for p in decoded.split("/") if p]
        return "/" + "/".join(parts)

    def _encode_href(self, path: str, is_dir: bool) -> str:
        parts = [p for p in path.split("/") if p]
        joined = "/" + "/".join(quote(p, safe="-._~") for p in parts)
        if is_dir and not joined.endswith("/"):
            joined += "/"
        return joined

    def _check_auth(self) -> bool:
        expected = "Basic " + base64.b64encode(b"alice:s3cr3t").decode("ascii")
        if self.headers.get("Authorization") != expected:
            self.send_response(401)
            self.send_header("WWW-Authenticate", 'Basic realm="AliceHubTest"')
            self.send_header("Content-Length", "0")
            self.end_headers()
            return False
        return True

    def _read_body(self) -> bytes:
        length = int(self.headers.get("Content-Length", "0"))
        return self.rfile.read(length) if length > 0 else b""

    def do_OPTIONS(self):
        if not self._check_auth():
            return
        self.send_response(200)
        self.send_header("DAV", "1,2")
        self.send_header("Content-Length", "0")
        self.end_headers()

    def do_MKCOL(self):
        if not self._check_auth():
            return
        self._read_body()
        path = self._norm(self.path)
        st = self.server.state
        with st["lock"]:
            if path in st["dirs"]:
                self.send_response(405)
            else:
                st["dirs"].add(path)
                self.send_response(201)
        self.send_header("Content-Length", "0")
        self.end_headers()

    def do_PUT(self):
        if not self._check_auth():
            return
        body = self._read_body()
        path = self._norm(self.path)
        st = self.server.state
        if path.startswith("/cross/"):
            self.send_response(307)
            self.send_header("Location", "http://127.0.0.1:9/leak")
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        if path == "/alias" or path.startswith("/alias/"):
            canon = "/dav" + path[len("/alias"):]
            self.send_response(307)
            self.send_header("Location", self._encode_href(canon, self.path.endswith("/")))
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        with st["lock"]:
            if not self.headers.get("X-Test-Seed"):
                if path.endswith(("/RaceGame/slot.asd", "/RacePartial/slot.asd", "/RaceShort/slot.asd")) and path not in st["files"]:
                    st["force_412_once"] = True
                    st["concurrent_412_body"] = b"concurrent"
                if st.get("force_412_once"):
                    st["force_412_once"] = False
                    if st.get("concurrent_412_body") is not None:
                        st["etag_seq"] += 1
                        st["files"][path] = (st["concurrent_412_body"], f'"e-{st["etag_seq"]}"')
                    self.send_response(412)
                    self.send_header("Content-Length", "0")
                    self.end_headers()
                    return
                if_none = self.headers.get("If-None-Match")
                if_match = self.headers.get("If-Match")
                if if_none == "*" and path in st["files"]:
                    self.send_response(412)
                    self.send_header("Content-Length", "0")
                    self.end_headers()
                    return
                if if_match and (path not in st["files"] or st["files"][path][1] != if_match):
                    self.send_response(412)
                    self.send_header("Content-Length", "0")
                    self.end_headers()
                    return
                st["puts"] += 1
            cur = path.rsplit("/", 1)[0]
            while cur:
                st["dirs"].add(cur)
                cur = cur.rsplit("/", 1)[0] if "/" in cur else ""
            st["etag_seq"] += 1
            etag = f'"e-{st["etag_seq"]}"'
            st["files"][path] = (body, etag)
        self.send_response(201)
        self.send_header("ETag", etag)
        self.send_header("Content-Length", "0")
        self.end_headers()

    def do_GET(self):
        if not self._check_auth():
            return
        path = self._norm(self.path)
        if path == "/alias" or path.startswith("/alias/"):
            canon = "/dav" + path[len("/alias"):]
            self.send_response(307)
            self.send_header("Location", self._encode_href(canon, self.path.endswith("/")))
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        if path == "/dav/AliceHub/Saves/QueryGame/slot.asd" and "dl=1" not in self.path:
            self.send_response(307)
            self.send_header("Location", "?dl=1")
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        if path == "/dav/AliceHub/Saves/QueryGame":
            body = b"WRONG-PARENT-INDEX"
            self.send_response(200)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return
        st = self.server.state
        with st["lock"]:
            st["gets"] += 1
            if path.endswith(("/NewSlot/slot.asd", "/UpdatedSlot/slot.asd")):
                game = path.split("/")[-2]
                (st["root"] / "xsystem4/saves" / game / "slot.asd").write_bytes(b"newer")
            entry = st["files"].get(path)
            fault = st.get("get_faults", {}).pop(path, None)
        if entry is None:
            self.send_response(404)
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        body, etag = entry
        if fault in ("partial", "short"):
            body = body[:2]
        elif fault == "empty":
            body = b""
        elif fault == "changed":
            etag = '"changed"'
        self.send_response({"partial": 206, "empty": 204}.get(fault, 200))
        if fault in ("range", "partial"):
            self.send_header("Content-Range", f"bytes 0-{len(body)-1}/{len(entry[0])}")
        self.send_header("ETag", etag)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_PROPFIND(self):
        if not self._check_auth():
            return
        self._read_body()
        path = self._norm(self.path)
        if path == "/alias" or path.startswith("/alias/"):
            canon = "/dav" + path[len("/alias"):]
            self.send_response(307)
            self.send_header("Location", self._encode_href(canon, self.path.endswith("/")))
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        depth = self.headers.get("Depth", "1")
        st = self.server.state
        with st["lock"]:
            if path not in st["dirs"] and path not in st["files"]:
                self.send_response(404)
                self.send_header("Content-Length", "0")
                self.end_headers()
                return
            parts = ['<?xml version="1.0" encoding="utf-8"?><D:multistatus xmlns:D="DAV:">']
            if path in st["dirs"]:
                parts.append(
                    f"<D:response><D:href>{self._encode_href(path, True)}</D:href>"
                    "<D:propstat><D:prop><D:resourcetype><D:collection/></D:resourcetype></D:prop>"
                    "<D:status>HTTP/1.1 200 OK</D:status></D:propstat></D:response>"
                )
                if depth != "0":
                    prefix = "/" if path == "/" else path + "/"
                    for d in sorted(st["dirs"]):
                        if d != path and d.startswith(prefix) and "/" not in d[len(prefix):]:
                            parts.append(
                                f"<D:response><D:href>{self._encode_href(d, True)}</D:href>"
                                "<D:propstat><D:prop><D:resourcetype><D:collection/></D:resourcetype></D:prop>"
                                "<D:status>HTTP/1.1 200 OK</D:status></D:propstat></D:response>"
                            )
                    for f, (data, etag) in sorted(st["files"].items()):
                        if f.startswith(prefix) and "/" not in f[len(prefix):]:
                            size = "" if f.endswith("/Unknown/slot.asd") else str(len(data))
                            parts.append(
                                f"<D:response><D:href>{self._encode_href(f, False)}</D:href>"
                                f"<D:propstat><D:prop><D:resourcetype/><D:getcontentlength>{size}</D:getcontentlength>"
                                f"<D:getetag>{etag}</D:getetag></D:prop>"
                                "<D:status>HTTP/1.1 200 OK</D:status></D:propstat></D:response>"
                            )
            parts.append("</D:multistatus>")
            xml = "".join(parts).encode("utf-8")
        self.send_response(207)
        self.send_header("Content-Type", "application/xml; charset=utf-8")
        self.send_header("Content-Length", str(len(xml)))
        self.end_headers()
        self.wfile.write(xml)


HARNESS_C = r"""
#include "webdav_sync.h"
#include "platform.h"
#include "save_store.h"

#include <assert.h>
#include <curl/curl.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <errno.h>

/* Inject a persistent I/O failure for one destination, including retries. */
static const char *fail_rename;
static int test_rename(const char *from, const char *to) {
    if (fail_rename && strstr(to, fail_rename)) {
        errno = EIO;
        return -1;
    }
    return rename(from, to);
}
#define rename test_rename
#ifdef TEST_SWITCH_STORAGE
#include "save_storage.c"
#endif
#include "webdav_sync.c"
#undef rename

/* Minimal platform & save_store stubs (SHA-256 uses real algorithm below) */
static const uint32_t k256[64] = {
    0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,
    0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
    0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
    0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
    0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,
    0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
    0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,
    0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u
};
static uint32_t ror32(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }
static void sha256_blk(HubSha256 *c, const uint8_t b[64]) {
    uint32_t w[64];
    for (int i = 0; i < 16; ++i)
        w[i] = ((uint32_t)b[i*4]<<24)|((uint32_t)b[i*4+1]<<16)|((uint32_t)b[i*4+2]<<8)|b[i*4+3];
    for (int i = 16; i < 64; ++i) {
        uint32_t s0 = ror32(w[i-15],7)^ror32(w[i-15],18)^(w[i-15]>>3);
        uint32_t s1 = ror32(w[i-2],17)^ror32(w[i-2],19)^(w[i-2]>>10);
        w[i] = w[i-16] + s0 + w[i-7] + s1;
    }
    uint32_t a=c->state[0],b2=c->state[1],cc=c->state[2],d=c->state[3],e=c->state[4],f=c->state[5],g=c->state[6],h=c->state[7];
    for (int i = 0; i < 64; ++i) {
        uint32_t S1 = ror32(e,6)^ror32(e,11)^ror32(e,25), ch = (e&f)^((~e)&g);
        uint32_t t1 = h + S1 + ch + k256[i] + w[i];
        uint32_t S0 = ror32(a,2)^ror32(a,13)^ror32(a,22), maj = (a&b2)^(a&cc)^(b2&cc);
        uint32_t t2 = S0 + maj;
        h=g; g=f; f=e; e=d+t1; d=cc; cc=b2; b2=a; a=t1+t2;
    }
    c->state[0]+=a; c->state[1]+=b2; c->state[2]+=cc; c->state[3]+=d;
    c->state[4]+=e; c->state[5]+=f; c->state[6]+=g; c->state[7]+=h;
}
void hub_sha256_init(HubSha256 *c) {
    static const uint32_t iv[8] = {0x6a09e667u,0xbb67ae85u,0x3c6ef372u,0xa54ff53au,0x510e527fu,0x9b05688cu,0x1f83d9abu,0x5be0cd19u};
    memcpy(c->state, iv, sizeof(iv)); c->count = 0;
}
void hub_sha256_update(HubSha256 *c, const void *data, size_t len) {
    const uint8_t *p = data; size_t idx = (size_t)(c->count & 63u); c->count += len;
    if (idx && idx + len >= 64) {
        memcpy(c->buf + idx, p, 64 - idx); sha256_blk(c, c->buf); p += 64 - idx; len -= 64 - idx; idx = 0;
    }
    while (len >= 64) { sha256_blk(c, p); p += 64; len -= 64; }
    if (len) memcpy(c->buf + idx, p, len);
}
void hub_sha256_final(HubSha256 *c, uint8_t hash[32]) {
    uint64_t bits = c->count * 8u; size_t idx = (size_t)(c->count & 63u);
    c->buf[idx++] = 0x80u;
    if (idx > 56) { memset(c->buf + idx, 0, 64 - idx); sha256_blk(c, c->buf); idx = 0; }
    memset(c->buf + idx, 0, 56 - idx);
    for (int i = 0; i < 8; ++i) c->buf[56 + i] = (uint8_t)(bits >> (56 - i * 8));
    sha256_blk(c, c->buf);
    for (int i = 0; i < 8; ++i) {
        hash[i*4]=(uint8_t)(c->state[i]>>24); hash[i*4+1]=(uint8_t)(c->state[i]>>16);
        hash[i*4+2]=(uint8_t)(c->state[i]>>8); hash[i*4+3]=(uint8_t)c->state[i];
    }
}

const HubEngineInfo hub_engines[HUB_ENGINE_COUNT] = {
    {"system3", "System 1-3", ""}, {"xsystem35", "System 3.5", ""}, {"xsystem4", "System 4", ""}
};
bool hub_socket_acquire(void) { return true; }
void hub_socket_release(void) {}
void hub_curl_apply_ca(void *curl_handle) { (void)curl_handle; }
bool hub_game_save_path(const char *root, const HubGame *game, char path[HUB_PATH_SIZE]) {
    return (size_t)snprintf(path, HUB_PATH_SIZE, "%s/%s/saves/%s", root, hub_engines[game->engine].id, game->name) < HUB_PATH_SIZE;
}
static int backup_calls = 0;
static bool fail_next_backup = false;
bool hub_save_run(const char *root, const HubGame *game, HubSaveOp op, const atomic_bool *c, HubSaveResult *r) {
    (void)root; (void)game; (void)c; if (r) memset(r, 0, sizeof(*r));
    if (op == HUB_SAVE_BACKUP) {
        backup_calls++;
        if (fail_next_backup) {
            fail_next_backup = false;
            return false;
        }
    }
    return true;
}

static void write_str(const char *path, const char *s) {
    FILE *fp = fopen(path, "wb"); assert(fp);
    fwrite(s, 1, strlen(s), fp); fclose(fp);
}
static void read_str(const char *path, char *buf, size_t cap) {
    FILE *fp = fopen(path, "rb"); assert(fp);
    size_t n = fread(buf, 1, cap - 1, fp); buf[n] = '\0'; fclose(fp);
}

static void seed_remote_file(const char *base_url, const char *enc_rel, const char *body) {
    char full[1024];
    snprintf(full, sizeof(full), "%s/%s", base_url, enc_rel);
    CURL *c = curl_easy_init();
    assert(c);
    struct curl_slist *hdrs = curl_slist_append(NULL, "X-Test-Seed: 1");
    curl_easy_setopt(c, CURLOPT_URL, full);
    curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, "PUT");
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, hdrs);
    curl_easy_setopt(c, CURLOPT_USERNAME, "alice");
    curl_easy_setopt(c, CURLOPT_PASSWORD, "s3cr3t");
    curl_easy_setopt(c, CURLOPT_POSTFIELDS, body);
    curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, (long)strlen(body));
    CURLcode rc = curl_easy_perform(c);
    long code = 0;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
    curl_slist_free_all(hdrs);
    curl_easy_cleanup(c);
    assert(rc == CURLE_OK && code >= 200 && code < 300);
}

static int count_conflict_files(const char *dir, char found_path[700]) {
    DIR *dp = opendir(dir);
    assert(dp);
    int n = 0;
    for (struct dirent *ent; (ent = readdir(dp));) {
        if (strstr(ent->d_name, ".conflict-")) {
            if (found_path)
                snprintf(found_path, 700, "%s/%s", dir, ent->d_name);
            n++;
        }
    }
    closedir(dp);
    return n;
}

static void test_path_indexes(void) {
    enum { N = 2048 };
    LocalFileList local = {.items = calloc(N, sizeof(*local.items)), .count = N};
    HubWebDavEntryList remote = {0};
    SyncRecordList records = {0};
    PathSlot *seen = NULL;
    assert(local.items);
    for (int i = N - 1; i >= 0; --i) {
        LocalFileEntry *entry = &local.items[N - 1 - i];
        snprintf(entry->rel_path, sizeof(entry->rel_path), "slot-%05d", i);
        SyncRecord *rec = sync_record_upsert(&records, entry->rel_path);
        assert(rec && rec->size == -1);
        rec->size = i;
        HubWebDavEntry other = {.size = i};
        snprintf(other.rel_path, sizeof(other.rel_path), "slot-%05d", i + N / 2);
        assert(entry_list_push(&remote, &other, &seen));
        other.size = -1;
        assert(entry_list_push(&remote, &other, &seen));
    }
    free(seen);
    assert(remote.count == N);
    size_t count = 0;
    SyncPath *paths = merge_sync_paths(&local, &remote, &count);
    assert(paths && count == N + N / 2);
    for (size_t i = 0; i < count; ++i) {
        if (i) assert(strcmp(paths[i-1].rel, paths[i].rel) < 0);
        assert((paths[i].local != NULL) == (i < N));
        assert((paths[i].remote != NULL) == (i >= N / 2));
        if (paths[i].remote) assert(paths[i].remote->size == (int64_t)i - N / 2);
        SyncRecord *record = sync_record_find(&records, paths[i].rel);
        if (i < N) {
            assert(record && record->size == (int64_t)i);
            assert(sync_record_upsert(&records, paths[i].rel) == record);
        } else {
            assert(!record);
        }
    }
    assert(records.count == N);
    free(paths);
    local_list_free(&local);
    hub_webdav_entry_list_free(&remote);
    sync_record_list_free(&records);
}

int main(int argc, char **argv) {
    test_path_indexes();
    assert(hub_webdav_should_ignore_name("save.asd.hub-old"));
    assert(hub_webdav_should_ignore_name("save.asd.hub-tmp"));
    assert(argc == 3);
    const char *root = argv[1];
    const char *url = argv[2];
    curl_global_init(CURL_GLOBAL_DEFAULT);

    /* 1. Config normalization + save/load/clear */
    HubWebDavConfig cfg;
    hub_webdav_config_defaults(&cfg);
    cfg.enabled = true; cfg.auto_sync = true;
    snprintf(cfg.server_url, sizeof(cfg.server_url), "%s/", url);
    snprintf(cfg.username, sizeof(cfg.username), "alice");
    snprintf(cfg.password, sizeof(cfg.password), "s3cr3t");
    snprintf(cfg.remote_path, sizeof(cfg.remote_path), "AliceHub//Saves/");
    assert(hub_webdav_config_save(root, &cfg));

    HubWebDavConfig loaded;
    assert(hub_webdav_config_load(root, &loaded));
    assert(loaded.enabled && loaded.auto_sync);
    assert(!strcmp(loaded.server_url, url));
    assert(!strcmp(loaded.username, "alice"));
    assert(!strcmp(loaded.password, "s3cr3t"));
    assert(!strcmp(loaded.remote_path, "/AliceHub/Saves"));

    /* 2. Ignore rules */
    assert(hub_webdav_should_ignore_name(".nomedia"));
    assert(hub_webdav_should_ignore_name("crash.log"));
    assert(hub_webdav_should_ignore_name("LocalSave1.asd.hub-edit.bak"));
    assert(hub_webdav_should_ignore_name("LocalSave1.conflict-20261210-120000.asd"));
    assert(!hub_webdav_should_ignore_name("LocalSave1.asd"));

    /* 3. PROPFIND XML parser with namespaces + CJK + entities */
    const char *xml =
        "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
        "<multistatus xmlns=\"DAV:\" xmlns:lp1=\"DAV:\">"
        "<response><href>/dav/AliceHub/Saves/</href>"
        "<propstat><prop><resourcetype><collection/></resourcetype></prop><status>HTTP/1.1 200 OK</status></propstat></response>"
        "<response><href>/dav/AliceHub/Saves/%E5%85%B0%E6%96%AF10/</href>"
        "<propstat><prop><lp1:resourcetype><lp1:collection/></lp1:resourcetype></prop><status>HTTP/1.1 200 OK</status></propstat></response>"
        "<response><href>http://example.com/dav/AliceHub/Saves/save%201%2B2.asd</href>"
        "<propstat><prop><resourcetype/><getcontentlength>55</getcontentlength><getetag>&quot;abc-1&quot;</getetag></prop>"
        "<status>HTTP/1.1 200 OK</status></propstat></response>"
        "</multistatus>";
    HubWebDavEntryList parsed;
    assert(hub_webdav_parse_propfind(xml, strlen(xml), "/dav/AliceHub/Saves/", "", &parsed));
    assert(parsed.count == 2);
    assert(parsed.items[0].is_dir && !strcmp(parsed.items[0].name, "\xe5\x85\xb0\xe6\x96\xaf""10"));
    assert(!parsed.items[1].is_dir && !strcmp(parsed.items[1].name, "save 1+2.asd"));
    assert(parsed.items[1].size == 55 && !strcmp(parsed.items[1].etag, "\"abc-1\""));
    hub_webdav_entry_list_free(&parsed);

    /* Oversized relative paths must never be synced under a truncated key. */
    char long_parent[512];
    memset(long_parent, 'p', sizeof(long_parent) - 1);
    long_parent[sizeof(long_parent) - 1] = 0;
    assert(!hub_webdav_parse_propfind(xml, strlen(xml), "/dav/AliceHub/Saves/", long_parent, &parsed));
    assert(!parsed.items && !parsed.count);

    /* 4. Live test_connection (valid + bad auth rejection) */
    char err[160] = {0};
    atomic_bool stop = false;
    assert(hub_webdav_test_connection(&loaded, &stop, err));
    HubWebDavConfig bad = loaded;
    snprintf(bad.password, sizeof(bad.password), "wrong");
    assert(!hub_webdav_test_connection(&bad, &stop, err));
    assert(strstr(err, "401") != NULL);

    /* 5. Two-way sync push + fast-path skip + upload-only + pull + conflict */
    char game_dir[512], savedata[600], slot1[700], ignored[600];
    snprintf(game_dir, sizeof(game_dir), "%s/xsystem4", root); mkdir(game_dir, 0777);
    snprintf(game_dir, sizeof(game_dir), "%s/xsystem4/saves", root); mkdir(game_dir, 0777);
    snprintf(game_dir, sizeof(game_dir), "%s/xsystem4/saves/\xe5\x85\xb0\xe6\x96\xaf""10", root); mkdir(game_dir, 0777);
    snprintf(savedata, sizeof(savedata), "%s/SaveData", game_dir); mkdir(savedata, 0777);
    snprintf(slot1, sizeof(slot1), "%s/LocalSave1.asd", savedata);
    write_str(slot1, "switch-v1");
    snprintf(ignored, sizeof(ignored), "%s/crash.log", game_dir);
    write_str(ignored, "ignore-me");

    HubGame game = { .engine = HUB_XSYSTEM4 };
    snprintf(game.name, sizeof(game.name), "\xe5\x85\xb0\xe6\x96\xaf""10");

    HubWebDavSummary s = {0};
    assert(hub_webdav_sync_dir(root, &loaded, game.name, game_dir, &game, HUB_WEBDAV_TWO_WAY, &stop, &s));
    assert(s.pulled == 0 && s.pushed == 1 && s.conflicts == 0);

    /* Fast-path skip */
    assert(hub_webdav_sync_dir(root, &loaded, game.name, game_dir, &game, HUB_WEBDAV_TWO_WAY, &stop, &s));
    assert(s.pulled == 0 && s.pushed == 0 && s.conflicts == 0);

    /* Remote update -> pull must call HUB_SAVE_BACKUP before overwriting local slot1 */
    seed_remote_file(url, "AliceHub/Saves/%E5%85%B0%E6%96%AF10/SaveData/LocalSave1.asd", "remote-v2");
    assert(backup_calls == 0);
    char content[64];
    fail_rename = "LocalSave1.asd";
    assert(!hub_webdav_sync_dir(root, &loaded, game.name, game_dir, &game, HUB_WEBDAV_TWO_WAY, &stop, &s));
    assert(s.pulled == 0 && s.error[0]);
    read_str(slot1, content, sizeof(content));
    assert(!strcmp(content, "switch-v1"));
    fail_rename = NULL;
    assert(hub_webdav_sync_dir(root, &loaded, game.name, game_dir, &game, HUB_WEBDAV_TWO_WAY, &stop, &s));
    assert(s.pulled == 1 && s.pushed == 0 && s.conflicts == 0);
    assert(backup_calls == 2);
    read_str(slot1, content, sizeof(content));
    assert(!strcmp(content, "remote-v2"));

    /* Both sides modify slot1 -> conflict keeps local untouched, saves conflict copy, and deduplicates on re-sync */
    write_str(slot1, "local-v3");
    seed_remote_file(url, "AliceHub/Saves/%E5%85%B0%E6%96%AF10/SaveData/LocalSave1.asd", "remote-v3");
    fail_rename = ".conflict-";
    assert(!hub_webdav_sync_dir(root, &loaded, game.name, game_dir, &game, HUB_WEBDAV_TWO_WAY, &stop, &s));
    assert(s.error[0] && s.conflicts == 0);
    assert(count_conflict_files(savedata, NULL) == 0);
    fail_rename = NULL;
    assert(hub_webdav_sync_dir(root, &loaded, game.name, game_dir, &game, HUB_WEBDAV_TWO_WAY, &stop, &s));
    assert(s.pulled == 0 && s.pushed == 0 && s.conflicts == 1);
    read_str(slot1, content, sizeof(content));
    assert(!strcmp(content, "local-v3"));
    char cpath[700] = {0};
    assert(count_conflict_files(savedata, cpath) == 1);
    read_str(cpath, content, sizeof(content));
    assert(!strcmp(content, "remote-v3"));

    /* Re-sync same conflict must not duplicate conflict copy */
    assert(hub_webdav_sync_dir(root, &loaded, game.name, game_dir, &game, HUB_WEBDAV_TWO_WAY, &stop, &s));
    assert(s.conflicts == 1);
    assert(count_conflict_files(savedata, NULL) == 1);

    /* Pull remote-only file from another platform (created by python harness) */
    char dohna_dir[512], dohna_file[600];
    snprintf(dohna_dir, sizeof(dohna_dir), "%s/xsystem4/saves/\xe5\xa4\x9a\xe5\xa8\x9c\xe5\xa4\x9a\xe5\xa8\x9c", root);
    mkdir(dohna_dir, 0777);
    snprintf(dohna_file, sizeof(dohna_file), "%s/SaveData/GlobalSave.asd", dohna_dir);

    /* Upload-only must NOT pull remote-only file */
    assert(hub_webdav_sync_dir(root, &loaded, "\xe5\xa4\x9a\xe5\xa8\x9c\xe5\xa4\x9a\xe5\xa8\x9c", dohna_dir, NULL, HUB_WEBDAV_UPLOAD_ONLY, &stop, &s));
    assert(s.pulled == 0 && s.pushed == 0);
    struct stat st;
    assert(stat(dohna_file, &st) != 0);

    /* Two-way pulls it cleanly */
    assert(hub_webdav_sync_dir(root, &loaded, "\xe5\xa4\x9a\xe5\xa8\x9c\xe5\xa4\x9a\xe5\xa8\x9c", dohna_dir, NULL, HUB_WEBDAV_TWO_WAY, &stop, &s));
    assert(s.pulled == 1 && s.pushed == 0);
    read_str(dohna_file, content, sizeof(content));
    assert(!strcmp(content, "from-android-device"));

    /* 6. Custom launch entry key derivation matches macOS <game>__<hash> (no collisions!) */
    char k1[HUB_WEBDAV_KEY_SIZE], k2[HUB_WEBDAV_KEY_SIZE], k3[HUB_WEBDAV_KEY_SIZE];
    assert(hub_webdav_derive_game_key("/root/xsystem4/saves/.launch-entries/GameA/0123456789abcdef", "GameA", k1));
    assert(hub_webdav_derive_game_key("/root/xsystem4/saves/.launch-entries/GameB/0123456789abcdef", "GameB", k2));
    assert(!strcmp(k1, "GameA__0123456789abcdef"));
    assert(!strcmp(k2, "GameB__0123456789abcdef"));
    assert(hub_webdav_derive_game_key("/root/xsystem4/saves/Rance10", "Rance10", k3));
    assert(!strcmp(k3, "Rance10"));

#ifdef TEST_SWITCH_STORAGE
    /* An interrupted replacement may leave the only local save under .hub-old. */
    char recovery_dir[512], recovery_file[600], old[640];
    snprintf(recovery_dir, sizeof(recovery_dir), "%s/Recovery", root); mkdir(recovery_dir, 0777);
    snprintf(recovery_file, sizeof(recovery_file), "%s/slot.asd", recovery_dir);
    snprintf(old, sizeof(old), "%s.hub-old", recovery_file);
    write_str(old, "only-local");
    seed_remote_file(url, "AliceHub/Saves/Recovery/slot.asd", "remote");
    assert(!hub_webdav_sync_dir(root, &loaded, "Recovery", recovery_dir, NULL, HUB_WEBDAV_TWO_WAY, &stop, &s));
    assert(!s.pulled && s.error[0]);
    read_str(recovery_file, content, sizeof(content));
    assert(!strcmp(content, "only-local"));
    assert(hub_webdav_sync_dir(root, &loaded, "Recovery", recovery_dir, NULL, HUB_WEBDAV_TWO_WAY, &stop, &s));
    assert(!s.pulled && s.conflicts == 1 && count_conflict_files(recovery_dir, NULL) == 1);
#else
    /* 7. Symlink escape protection: download into symlinked subdir MUST fail closed */
    char outside_dir[512], outside_victim[600], sym_game[512], sym_link[600];
    snprintf(outside_dir, sizeof(outside_dir), "%s/outside", root); mkdir(outside_dir, 0777);
    snprintf(outside_victim, sizeof(outside_victim), "%s/victim.asd", outside_dir);
    write_str(outside_victim, "do-not-overwrite");
    snprintf(sym_game, sizeof(sym_game), "%s/xsystem4/saves/SymGame", root); mkdir(sym_game, 0777);
    snprintf(sym_link, sizeof(sym_link), "%s/linked", sym_game);
    assert(symlink(outside_dir, sym_link) == 0);
    seed_remote_file(url, "AliceHub/Saves/SymGame/linked/victim.asd", "evil-payload");
    assert(!hub_webdav_sync_dir(root, &loaded, "SymGame", sym_game, NULL, HUB_WEBDAV_TWO_WAY, &stop, &s));
    read_str(outside_victim, content, sizeof(content));
    assert(!strcmp(content, "do-not-overwrite"));
#endif

    /* 8. Fail-closed backup: when HUB_SAVE_BACKUP fails, local save MUST NOT be overwritten */
    char bfail_dir[512], bfail_slot[600];
    snprintf(bfail_dir, sizeof(bfail_dir), "%s/xsystem4/saves/BackupFailGame", root); mkdir(bfail_dir, 0777);
    snprintf(bfail_slot, sizeof(bfail_slot), "%s/slot.asd", bfail_dir);
    write_str(bfail_slot, "orig-v1");
    HubGame bf_game = { .engine = HUB_XSYSTEM4 };
    snprintf(bf_game.name, sizeof(bf_game.name), "BackupFailGame");
    assert(hub_webdav_sync_dir(root, &loaded, "BackupFailGame", bfail_dir, &bf_game, HUB_WEBDAV_TWO_WAY, &stop, &s));
    assert(s.pushed == 1);
    seed_remote_file(url, "AliceHub/Saves/BackupFailGame/slot.asd", "remote-v2");
    fail_next_backup = true;
    assert(!hub_webdav_sync_dir(root, &loaded, "BackupFailGame", bfail_dir, &bf_game, HUB_WEBDAV_TWO_WAY, &stop, &s));
    read_str(bfail_slot, content, sizeof(content));
    assert(!strcmp(content, "orig-v1"));

    /* 9. Same-origin alias redirect (/alias -> /dav) discovers remote children properly */
    char alias_url[512];
    const char *dav_pos = strstr(url, "/dav");
    assert(dav_pos != NULL);
    snprintf(alias_url, sizeof(alias_url), "%.*s/alias", (int)(dav_pos - url), url);
    HubWebDavConfig alias_cfg = loaded;
    snprintf(alias_cfg.server_url, sizeof(alias_cfg.server_url), "%s", alias_url);
    seed_remote_file(url, "AliceHub/Saves/AliasGame/save.asd", "via-alias");
    char alias_dir[512], alias_file[600];
    snprintf(alias_dir, sizeof(alias_dir), "%s/xsystem4/saves/AliasGame", root); mkdir(alias_dir, 0777);
    snprintf(alias_file, sizeof(alias_file), "%s/save.asd", alias_dir);
    assert(hub_webdav_sync_dir(root, &alias_cfg, "AliasGame", alias_dir, NULL, HUB_WEBDAV_TWO_WAY, &stop, &s));
    assert(s.pulled == 1);
    read_str(alias_file, content, sizeof(content));
    assert(!strcmp(content, "via-alias"));

    /* 9b. Query-only redirect (?dl=1) preserves file path and does NOT download parent directory index */
    seed_remote_file(url, "AliceHub/Saves/QueryGame/slot.asd", "exact-query-save");
    char q_dir[512], q_file[600];
    snprintf(q_dir, sizeof(q_dir), "%s/xsystem4/saves/QueryGame", root); mkdir(q_dir, 0777);
    snprintf(q_file, sizeof(q_file), "%s/slot.asd", q_dir);
    fail_rename = "webdav_sync_state/";
    assert(!hub_webdav_sync_dir(root, &loaded, "QueryGame", q_dir, NULL, HUB_WEBDAV_TWO_WAY, &stop, &s));
    assert(s.pulled == 1 && s.error[0]);
    fail_rename = NULL;
    assert(hub_webdav_sync_dir(root, &loaded, "QueryGame", q_dir, NULL, HUB_WEBDAV_TWO_WAY, &stop, &s));
    assert(!s.pulled && !s.pushed && !s.conflicts);
    read_str(q_file, content, sizeof(content));
    assert(!strcmp(content, "exact-query-save"));

    /* 10. Per-game selection filter: sync_all syncs ONLY selected games */
    char ga_dir[512], gb_dir[512], ga_file[600], gb_file[600];
    snprintf(ga_dir, sizeof(ga_dir), "%s/xsystem4/saves/PickGameA", root); mkdir(ga_dir, 0777);
    snprintf(gb_dir, sizeof(gb_dir), "%s/xsystem4/saves/PickGameB", root); mkdir(gb_dir, 0777);
    snprintf(ga_file, sizeof(ga_file), "%s/a.asd", ga_dir); write_str(ga_file, "pick-a");
    snprintf(gb_file, sizeof(gb_file), "%s/b.asd", gb_dir); write_str(gb_file, "pick-b");
    HubWebDavConfig filtered = loaded;
    filtered.sync_all_games = false;
    filtered.selected_count = 0;
    assert(hub_webdav_toggle_selected_game(&filtered, "PickGameA"));
    assert(hub_webdav_config_save(root, &filtered));
    HubWebDavConfig reloaded = {0};
    assert(hub_webdav_config_load(root, &reloaded));
    assert(!reloaded.sync_all_games && reloaded.selected_count == 1);
    assert(hub_webdav_should_sync_game(&reloaded, "PickGameA"));
    assert(!hub_webdav_should_sync_game(&reloaded, "PickGameB"));
    assert(hub_webdav_sync_all(root, NULL, &reloaded, HUB_WEBDAV_TWO_WAY, &stop, &s));
    assert(s.pushed == 1);

    /* A PUT race (HTTP 412) must also retry a failed conflict copy. */
    char race_dir[512], race_file[600];
    snprintf(race_dir, sizeof(race_dir), "%s/xsystem4/saves/RaceGame", root); mkdir(race_dir, 0777);
    snprintf(race_file, sizeof(race_file), "%s/slot.asd", race_dir);
    write_str(race_file, "local");
    fail_rename = ".conflict-";
    assert(!hub_webdav_sync_dir(root, &loaded, "RaceGame", race_dir, NULL, HUB_WEBDAV_TWO_WAY, &stop, &s));
    assert(s.error[0] && s.conflicts == 0 && !count_conflict_files(race_dir, NULL));
    fail_rename = NULL;
    assert(hub_webdav_sync_dir(root, &loaded, "RaceGame", race_dir, NULL, HUB_WEBDAV_TWO_WAY, &stop, &s));
    assert(s.conflicts == 1 && count_conflict_files(race_dir, cpath) == 1);
    read_str(cpath, content, sizeof(content));
    assert(!strcmp(content, "concurrent"));
    read_str(race_file, content, sizeof(content));
    assert(!strcmp(content, "local"));

    /* A game can write a slot while the download is in progress. */
    for (int existing = 0; existing <= 1; ++existing) {
        const char *name = existing ? "UpdatedSlot" : "NewSlot";
        snprintf(race_dir, sizeof(race_dir), "%s/xsystem4/saves/%s", root, name); mkdir(race_dir, 0777);
        snprintf(race_file, sizeof(race_file), "%s/slot.asd", race_dir);
        if (existing) {
            write_str(race_file, "first");
            assert(hub_webdav_sync_dir(root, &loaded, name, race_dir, NULL, HUB_WEBDAV_TWO_WAY, &stop, &s));
            assert(s.pushed == 1);
        }
        char remote_path[128];
        snprintf(remote_path, sizeof(remote_path), "AliceHub/Saves/%s/slot.asd", name);
        seed_remote_file(url, remote_path, "remote");
        assert(!hub_webdav_sync_dir(root, &loaded, name, race_dir, NULL, HUB_WEBDAV_TWO_WAY, &stop, &s));
        assert(s.error[0] && !s.pulled);
        read_str(race_file, content, sizeof(content));
        assert(!strcmp(content, "newer"));
        assert(hub_webdav_sync_dir(root, &loaded, name, race_dir, NULL, HUB_WEBDAV_TWO_WAY, &stop, &s));
        assert(s.conflicts == 1 && count_conflict_files(race_dir, cpath) == 1);
        read_str(cpath, content, sizeof(content));
        assert(!strcmp(content, "remote"));
    }

    /* A bad response must not be published or cached, even on the 412 path. */
    const char *faults[] = {"Partial", "Empty", "Short", "Range", "Changed", "RacePartial", "RaceShort"};
    for (size_t i = 0; i < sizeof(faults) / sizeof(faults[0]); ++i) {
        const char *name = faults[i];
        bool race = !strncmp(name, "Race", 4);
        snprintf(race_dir, sizeof(race_dir), "%s/%s", root, name); mkdir(race_dir, 0777);
        snprintf(race_file, sizeof(race_file), "%s/slot.asd", race_dir);
        write_str(race_file, "original");
        if (!race) {
            assert(hub_webdav_sync_dir(root, &loaded, name, race_dir, NULL, HUB_WEBDAV_TWO_WAY, &stop, &s));
            assert(s.pushed == 1);
            char remote_path[128];
            snprintf(remote_path, sizeof(remote_path), "AliceHub/Saves/%s/slot.asd", name);
            seed_remote_file(url, remote_path, "updated-save");
        }
        assert(!hub_webdav_sync_dir(root, &loaded, name, race_dir, NULL, HUB_WEBDAV_TWO_WAY, &stop, &s));
        assert(s.error[0] && !s.pulled && !count_conflict_files(race_dir, NULL));
        read_str(race_file, content, sizeof(content));
        assert(!strcmp(content, "original"));
        assert(hub_webdav_sync_dir(root, &loaded, name, race_dir, NULL, HUB_WEBDAV_TWO_WAY, &stop, &s));
        assert(race ? s.conflicts == 1 : s.pulled == 1);
        read_str(race_file, content, sizeof(content));
        assert(!strcmp(content, race ? "original" : "updated-save"));
    }

    /* A valid zero-byte save and a missing listing length are both supported. */
    for (int empty = 0; empty < 2; ++empty) {
        const char *name = empty ? "Zero" : "Unknown";
        const char *body = empty ? "" : "nonempty";
        snprintf(race_dir, sizeof(race_dir), "%s/%s", root, name); mkdir(race_dir, 0777);
        snprintf(race_file, sizeof(race_file), "%s/slot.asd", race_dir);
        char remote_path[128];
        snprintf(remote_path, sizeof(remote_path), "AliceHub/Saves/%s/slot.asd", name);
        seed_remote_file(url, remote_path, body);
        assert(hub_webdav_sync_dir(root, &loaded, name, race_dir, NULL, HUB_WEBDAV_TWO_WAY, &stop, &s));
        assert(s.pulled == 1);
        read_str(race_file, content, sizeof(content));
        assert(!strcmp(content, body));
    }
    /* Old sync records may have pinned a truncated response under the correct ETag. */
    HubWebDavEntry listed = {.size = 10, .etag = "same"};
    SyncRecord stale = {.size = 2, .etag = "same"};
    assert(!remote_meta_matches(&listed, &stale));

    /* A later write failure must not create duplicate conflict copies on retry. */
    snprintf(race_dir, sizeof(race_dir), "%s/Multi", root); mkdir(race_dir, 0777);
    snprintf(race_file, sizeof(race_file), "%s/a.asd", race_dir);
    write_str(race_file, "local");
    seed_remote_file(url, "AliceHub/Saves/Multi/a.asd", "remote");
    seed_remote_file(url, "AliceHub/Saves/Multi/b.asd", "second");
    fail_rename = "b.asd";
    for (int i = 0; i < 2; ++i) {
        assert(!hub_webdav_sync_dir(root, &loaded, "Multi", race_dir, NULL, HUB_WEBDAV_TWO_WAY, &stop, &s));
        assert(s.conflicts == 1 && s.error[0] && count_conflict_files(race_dir, NULL) == 1);
    }
    fail_rename = NULL;

    /* Clear config */
    hub_webdav_config_clear(root);
    assert(!hub_webdav_config_load(root, &loaded));

    curl_global_cleanup();
    puts("WEBDAV_C_SYNC_OK");
    return 0;
}
"""


class WebDavCSyncTests(unittest.TestCase):
    def test_c_webdav_sync_end_to_end(self):
        self._run_sync(switch=False)

    def test_switch_webdav_sync_end_to_end(self):
        self._run_sync(switch=True)

    def _run_sync(self, switch):
        srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), _MiniWebDavHandler)
        srv.state = {
            "lock": threading.Lock(),
            "dirs": {"/", "/dav", "/dav/AliceHub", "/dav/AliceHub/Saves",
                     "/dav/AliceHub/Saves/多娜多娜", "/dav/AliceHub/Saves/多娜多娜/SaveData"},
            "files": {
                "/dav/AliceHub/Saves/多娜多娜/SaveData/GlobalSave.asd": (b"from-android-device", '"e-init"')
            },
            "get_faults": {
                f"/dav/AliceHub/Saves/{game}/slot.asd": game.removeprefix("Race").lower()
                for game in ("Partial", "Empty", "Short", "Range", "Changed", "RacePartial", "RaceShort")
            },
            "etag_seq": 10,
            "gets": 0,
            "puts": 0,
        }
        port = srv.server_address[1]
        t = threading.Thread(target=srv.serve_forever, daemon=True)
        t.start()
        try:
            curl_cflags = subprocess.check_output(["pkg-config", "--cflags", "libcurl"], text=True).split()
            curl_libs = subprocess.check_output(["pkg-config", "--libs", "libcurl"], text=True).split()
            with tempfile.TemporaryDirectory() as tmp:
                tmp_path = Path(tmp)
                driver = tmp_path / "driver.c"
                exe = tmp_path / "webdav_test"
                root_dir = tmp_path / "hub_root"
                root_dir.mkdir()
                srv.state["root"] = root_dir
                driver.write_text(HARNESS_C, encoding="utf-8")
                flags = ["-DALICEHUB_LINUX"]
                if switch:
                    (tmp_path / "switch.h").write_text(
                        "typedef struct { uint32_t state[8]; uint64_t count; uint8_t buf[64]; } Sha256Context;\n"
                        "typedef struct { int unused; } AppletHookCookie;\n"
                    )
                    flags = ["-D__SWITCH__", "-DTEST_SWITCH_STORAGE", f"-I{tmp_path}",
                             f"-I{XS4_DIR / 'subprojects/libsys4/include'}"]
                subprocess.run(
                    [
                        "cc", "-std=gnu11", "-D_DEFAULT_SOURCE", *flags,
                        "-Wall", "-Wextra", "-Werror",
                        *curl_cflags,
                        f"-I{HUB_DIR}",
                        f"-I{XS4_DIR / 'include'}",
                        str(driver),
                        str(XS4_DIR / "src/cJSON.c"),
                        *curl_libs, "-lpthread", "-o", str(exe),
                    ],
                    check=True,
                )
                res = subprocess.run(
                    [str(exe), str(root_dir), f"http://127.0.0.1:{port}/dav"],
                    check=False, capture_output=True, text=True,
                )
                self.assertEqual(res.returncode, 0, res.stderr)
                self.assertIn("WEBDAV_C_SYNC_OK", res.stdout)
                with srv.state["lock"]:
                    self.assertIn("/dav/AliceHub/Saves/兰斯10/SaveData/LocalSave1.asd", srv.state["files"])
                    self.assertNotIn("/dav/AliceHub/Saves/兰斯10/crash.log", srv.state["files"])
                    self.assertIn("/dav/AliceHub/Saves/PickGameA/a.asd", srv.state["files"])
                    self.assertNotIn("/dav/AliceHub/Saves/PickGameB/b.asd", srv.state["files"])
                    # Four initial uploads and five slots before the injected faults.
                    self.assertEqual(srv.state["puts"], 4 + 5)
                    # Existing cases, fault + retry, two valid downloads, multi-file failures, recovery.
                    self.assertEqual(srv.state["gets"], 16 + 14 + 2 + 4 + (2 if switch else 0))
        finally:
            srv.shutdown()
            srv.server_close()


if __name__ == "__main__":
    unittest.main()
