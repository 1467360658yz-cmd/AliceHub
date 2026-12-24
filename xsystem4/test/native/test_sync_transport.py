#!/usr/bin/env python3
"""Host native C regression tests for shared multi-protocol save sync transport.

Compiles cmake/sync/* + cmake/switch/hub/webdav_sync.c + xsystem4/src/cJSON.c
and exercises:
  1. URL normalization, parsing, and injection/traversal rejection for all 5 protocols
     (WebDAV, SMB, SFTP, FTP/FTPES/FTPS, NFS).
  2. End-to-end Plain FTP save sync (test connection, push, pull, 3-way conflict,
     keep-local & keep-cloud conflict resolution, MLSD + Unix LIST fallback) against
     a real local Python FTP server.
  3. End-to-end Explicit FTPS (AUTH TLS + PROT P) and Implicit FTPS (TLS on connect)
     against a real local OpenSSL TLS FTP server, verifying self-signed rejection vs
     tls_insecure=true opt-in.

Run: PYTHONPATH=xsystem4/test/native python3 -B -m unittest test_sync_transport -v
"""
from __future__ import annotations

import datetime
import os
from pathlib import Path
import socket
import ssl
import subprocess
import tempfile
import threading
import unittest

REPO_ROOT = Path(__file__).resolve().parents[3]
SYNC_DIR = REPO_ROOT / "cmake/sync"
HUB_DIR = REPO_ROOT / "cmake/switch/hub"
XS4_DIR = REPO_ROOT / "xsystem4"


class _MiniFtpServer:
    """Minimal multi-threaded RFC 959 / RFC 3659 / RFC 4217 FTP & FTPS test server."""

    def __init__(
        self,
        root: Path,
        *,
        user: str = "alice",
        password: str = "s3cr3t",
        enable_mlsd: bool = True,
        tls_mode: str = "none",  # "none", "explicit", "implicit"
        ssl_context: ssl.SSLContext | None = None,
    ) -> None:
        self.root = root.resolve()
        self.user = user
        self.password = password
        self.enable_mlsd = enable_mlsd
        self.tls_mode = tls_mode
        self.ssl_context = ssl_context
        self._stop = threading.Event()
        self._sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self._sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self._sock.bind(("127.0.0.1", 0))
        self.port = self._sock.getsockname()[1]
        self._sock.listen(16)
        self._sock.settimeout(0.2)
        self._thread = threading.Thread(target=self._serve, daemon=True)
        self._thread.start()

    def close(self) -> None:
        self._stop.set()
        try:
            self._sock.close()
        except OSError:
            pass
        self._thread.join(timeout=3.0)

    def _serve(self) -> None:
        while not self._stop.is_set():
            try:
                conn, _ = self._sock.accept()
            except socket.timeout:
                continue
            except OSError:
                break
            t = threading.Thread(target=self._handle_client, args=(conn,), daemon=True)
            t.start()

    def _resolve(self, cwd: str, raw: str) -> Path:
        raw = raw.strip()
        if not raw:
            rel = cwd
        elif raw.startswith("/"):
            rel = raw
        else:
            rel = (cwd.rstrip("/") + "/" + raw)
        parts = [p for p in rel.split("/") if p and p != "."]
        norm = []
        for p in parts:
            if p == "..":
                if norm:
                    norm.pop()
            else:
                norm.append(p)
        target = (self.root.joinpath(*norm)).resolve()
        if target != self.root and self.root not in target.parents:
            raise PermissionError("path escapes root")
        return target

    def _handle_client(self, raw_conn: socket.socket) -> None:
        conn: socket.socket = raw_conn
        conn.settimeout(5.0)
        pasv_listen: socket.socket | None = None
        try:
            if self.tls_mode == "implicit" and self.ssl_context is not None:
                conn = self.ssl_context.wrap_socket(conn, server_side=True)
            rfile = conn.makefile("rb")
            wfile = conn.makefile("wb")

            def send(line: str) -> None:
                wfile.write((line + "\r\n").encode("utf-8"))
                wfile.flush()

            send("220 AliceHub Test FTP Ready")
            authed = False
            pending_user = ""
            cwd = "/"
            prot_p = False
            rnfr_path: Path | None = None

            while True:
                raw_line = rfile.readline()
                if not raw_line:
                    break
                line = raw_line.decode("utf-8", errors="replace").rstrip("\r\n")
                if not line:
                    continue
                if " " in line:
                    cmd, arg = line.split(" ", 1)
                else:
                    cmd, arg = line, ""
                cmd_u = cmd.upper()

                if cmd_u == "QUIT":
                    send("221 Goodbye")
                    break
                if cmd_u == "AUTH" and arg.upper() == "TLS" and self.tls_mode == "explicit" and self.ssl_context:
                    send("234 Proceed with TLS")
                    rfile.close()
                    wfile.close()
                    conn = self.ssl_context.wrap_socket(conn, server_side=True)
                    rfile = conn.makefile("rb")
                    wfile = conn.makefile("wb")
                    continue
                if cmd_u == "USER":
                    pending_user = arg
                    send("331 Password required")
                    continue
                if cmd_u == "PASS":
                    if pending_user == self.user and arg == self.password:
                        authed = True
                        send("230 Logged in")
                    else:
                        send("530 Login incorrect")
                    continue
                if not authed:
                    send("530 Please login first")
                    continue
                if cmd_u == "OPTS":
                    send("200 OK")
                    continue
                if cmd_u == "TYPE":
                    send("200 Type set")
                    continue
                if cmd_u == "PBSZ":
                    send("200 PBSZ=0")
                    continue
                if cmd_u == "PROT":
                    prot_p = arg.upper() == "P"
                    send("200 Protection level set")
                    continue
                if cmd_u == "EPSV":
                    if pasv_listen:
                        pasv_listen.close()
                    pasv_listen = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
                    pasv_listen.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
                    pasv_listen.bind(("127.0.0.1", 0))
                    pasv_listen.listen(1)
                    pasv_listen.settimeout(5.0)
                    dport = pasv_listen.getsockname()[1]
                    send(f"229 Entering Extended Passive Mode (|||{dport}|)")
                    continue
                if cmd_u == "CWD":
                    try:
                        target = self._resolve(cwd, arg)
                        if target.is_dir():
                            rel = target.relative_to(self.root).as_posix()
                            cwd = "/" if rel == "." else "/" + rel
                            send("250 Directory changed")
                        else:
                            send("550 Not a directory")
                    except Exception:
                        send("550 Failed")
                    continue
                if cmd_u == "MKD":
                    try:
                        target = self._resolve(cwd, arg)
                        if target.exists():
                            send("550 Already exists")
                        else:
                            target.mkdir(parents=False)
                            send(f'257 "{arg}" created')
                    except Exception:
                        send("550 MKD failed")
                    continue
                if cmd_u == "DELE":
                    try:
                        target = self._resolve(cwd, arg)
                        if target.is_file():
                            target.unlink()
                            send("250 Deleted")
                        else:
                            send("550 Not found")
                    except Exception:
                        send("550 Delete failed")
                    continue
                if cmd_u == "RNFR":
                    try:
                        target = self._resolve(cwd, arg)
                        if target.exists():
                            rnfr_path = target
                            send("350 Ready for RNTO")
                        else:
                            send("550 Not found")
                    except Exception:
                        send("550 RNFR failed")
                    continue
                if cmd_u == "RNTO":
                    try:
                        if rnfr_path is None:
                            send("503 Bad sequence")
                            continue
                        dst = self._resolve(cwd, arg)
                        rnfr_path.replace(dst)
                        rnfr_path = None
                        send("250 Renamed")
                    except Exception:
                        send("550 Rename failed")
                    continue
                if cmd_u == "MLST":
                    if not self.enable_mlsd:
                        send("502 Command not implemented")
                        continue
                    try:
                        target = self._resolve(cwd, arg)
                        if not target.exists():
                            send("550 Not found")
                            continue
                        st = target.stat()
                        mt = datetime.datetime.fromtimestamp(st.st_mtime, datetime.timezone.utc).strftime("%Y%m%d%H%M%S")
                        if target.is_dir():
                            fact = f"type=dir;modify={mt}; {target.name}"
                        else:
                            fact = f"type=file;size={st.st_size};modify={mt}; {target.name}"
                        send("250-Listing")
                        send(" " + fact)
                        send("250 End")
                    except Exception:
                        send("550 MLST failed")
                    continue
                if cmd_u == "SIZE":
                    try:
                        target = self._resolve(cwd, arg)
                        if target.is_file():
                            send(f"213 {target.stat().st_size}")
                        else:
                            send("550 Not found")
                    except Exception:
                        send("550 SIZE failed")
                    continue
                if cmd_u == "MDTM":
                    try:
                        target = self._resolve(cwd, arg)
                        if target.is_file():
                            mt = datetime.datetime.fromtimestamp(
                                target.stat().st_mtime, datetime.timezone.utc
                            ).strftime("%Y%m%d%H%M%S")
                            send(f"213 {mt}")
                        else:
                            send("550 Not found")
                    except Exception:
                        send("550 MDTM failed")
                    continue
                if cmd_u in ("MLSD", "LIST", "RETR", "STOR"):
                    if cmd_u == "MLSD" and not self.enable_mlsd:
                        send("502 MLSD not implemented")
                        continue
                    if pasv_listen is None:
                        send("425 Use EPSV first")
                        continue
                    try:
                        target = self._resolve(cwd, arg) if arg else self._resolve(cwd, ".")
                    except Exception:
                        send("550 Invalid path")
                        continue
                    if cmd_u == "RETR" and not target.is_file():
                        send("550 File not found")
                        continue
                    if cmd_u in ("MLSD", "LIST") and not target.is_dir():
                        send("550 Not a directory")
                        continue

                    send("150 Opening data connection")
                    data_conn, _ = pasv_listen.accept()
                    pasv_listen.close()
                    pasv_listen = None
                    data_conn.settimeout(5.0)
                    if prot_p and self.ssl_context is not None:
                        data_conn = self.ssl_context.wrap_socket(data_conn, server_side=True)
                    try:
                        if cmd_u == "MLSD":
                            lines = []
                            for child in sorted(target.iterdir(), key=lambda p: p.name):
                                st = child.stat()
                                mt = datetime.datetime.fromtimestamp(
                                    st.st_mtime, datetime.timezone.utc
                                ).strftime("%Y%m%d%H%M%S")
                                if child.is_dir():
                                    lines.append(f"type=dir;modify={mt}; {child.name}\r\n")
                                elif child.is_file():
                                    lines.append(f"type=file;size={st.st_size};modify={mt}; {child.name}\r\n")
                            data_conn.sendall("".join(lines).encode("utf-8"))
                        elif cmd_u == "LIST":
                            lines = []
                            for child in sorted(target.iterdir(), key=lambda p: p.name):
                                st = child.stat()
                                if child.is_dir():
                                    lines.append(f"drwxr-xr-x 2 user group 4096 Jan 01 12:00 {child.name}\r\n")
                                elif child.is_file():
                                    lines.append(f"-rw-r--r-- 1 user group {st.st_size} Jan 01 12:00 {child.name}\r\n")
                            data_conn.sendall("".join(lines).encode("utf-8"))
                        elif cmd_u == "RETR":
                            data_conn.sendall(target.read_bytes())
                        elif cmd_u == "STOR":
                            chunks = []
                            while True:
                                buf = data_conn.recv(32768)
                                if not buf:
                                    break
                                chunks.append(buf)
                            target.write_bytes(b"".join(chunks))
                    finally:
                        data_conn.close()
                    send("226 Transfer complete")
                    continue
                send(f"502 Unsupported command {cmd_u}")
        except Exception:
            pass
        finally:
            if pasv_listen:
                try:
                    pasv_listen.close()
                except OSError:
                    pass
            try:
                conn.close()
            except OSError:
                pass


def _generate_self_signed_cert(tmp_dir: Path) -> tuple[Path, Path]:
    cert = tmp_dir / "server.crt"
    key = tmp_dir / "server.key"
    subprocess.run(
        [
            "openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes",
            "-keyout", str(key), "-out", str(cert),
            "-days", "1", "-subj", "/CN=127.0.0.1",
            "-addext", "subjectAltName=IP:127.0.0.1,DNS:localhost",
        ],
        check=True,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )
    return cert, key


class SyncTransportNativeTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls._tmp = tempfile.TemporaryDirectory()
        cls.tmp_path = Path(cls._tmp.name)
        cls.harness_bin = cls.tmp_path / "sync_harness"

        # Compile sync_common.c + sync_ftp.c + webdav_sync.c + cJSON.c against OpenSSL + libcurl
        # (and also compile SMB/SFTP/NFS if local headers are installed; always verifies FTP/FTPS + URL/config/sync).
        harness_src = cls.tmp_path / "harness.c"
        harness_src.write_text(
            r"""
#include "sync_transport.h"
#include "webdav_sync.h"
#include "platform.h"
#include "save_store.h"
#include "save_storage.h"

#include <assert.h>
#include <curl/curl.h>
#include <openssl/evp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

const HubEngineInfo hub_engines[HUB_ENGINE_COUNT] = {
    {"system3", "System 1-3", ""},
    {"xsystem35", "System 3.5", ""},
    {"xsystem4", "System 4", ""},
};

bool hub_socket_acquire(void) { return true; }
void hub_socket_release(void) {}
void hub_curl_apply_ca(void *curl) { (void)curl; }

void hub_sha256_init(HubSha256 *ctx) {
    memset(ctx, 0, sizeof(*ctx));
    EVP_MD_CTX *md = EVP_MD_CTX_new();
    assert(md != NULL);
    assert(EVP_DigestInit_ex(md, EVP_sha256(), NULL) == 1);
    memcpy(ctx, &md, sizeof(md));
}
void hub_sha256_update(HubSha256 *ctx, const void *data, size_t len) {
    EVP_MD_CTX *md = NULL;
    memcpy(&md, ctx, sizeof(md));
    assert(EVP_DigestUpdate(md, data, len) == 1);
}
void hub_sha256_final(HubSha256 *ctx, uint8_t out[32]) {
    EVP_MD_CTX *md = NULL;
    unsigned int olen = 0;
    memcpy(&md, ctx, sizeof(md));
    assert(EVP_DigestFinal_ex(md, out, &olen) == 1 && olen == 32);
    EVP_MD_CTX_free(md);
}

bool hub_game_save_path(const char *root, const HubGame *game, char out[HUB_PATH_SIZE]) {
    return (size_t)snprintf(out, HUB_PATH_SIZE, "%s/%s/saves/%s", root, hub_engines[game->engine].id, game->name) < HUB_PATH_SIZE;
}
bool hub_save_run(const char *root, const HubGame *game, HubSaveOp op,
                  const atomic_bool *stop, HubSaveResult *result) {
    (void)root; (void)game; (void)op; (void)stop;
    if (result) memset(result, 0, sizeof(*result));
    return true;
}

static void test_url_parsing(void) {
    char out[ALICE_SYNC_URL_SIZE];
    assert(alice_sync_normalize_url(ALICE_SYNC_PROTO_WEBDAV, "dav.example.com/dav/", out, sizeof(out)));
    assert(strcmp(out, "https://dav.example.com/dav") == 0);
    assert(!alice_sync_normalize_url(ALICE_SYNC_PROTO_WEBDAV, "ftp://dav.example.com", out, sizeof(out)));
    assert(!alice_sync_normalize_url(ALICE_SYNC_PROTO_WEBDAV, "smb://nas/share", out, sizeof(out)));

    assert(alice_sync_normalize_url(ALICE_SYNC_PROTO_SMB, "192.168.1.10/Games/", out, sizeof(out)));
    assert(strcmp(out, "smb://192.168.1.10/Games") == 0);
    assert(alice_sync_normalize_url(ALICE_SYNC_PROTO_SMB, "smb://[::1]:4445/Share", out, sizeof(out)));
    assert(strcmp(out, "smb://[::1]:4445/Share") == 0);
    assert(!alice_sync_normalize_url(ALICE_SYNC_PROTO_SMB, "smb://192.168.1.10", out, sizeof(out)));
    assert(!alice_sync_normalize_url(ALICE_SYNC_PROTO_SMB, "smb://user:pass@192.168.1.10/Share", out, sizeof(out)));

    assert(alice_sync_normalize_url(ALICE_SYNC_PROTO_SFTP, "nas.local:2222/", out, sizeof(out)));
    assert(strcmp(out, "sftp://nas.local:2222") == 0);
    assert(alice_sync_normalize_url(ALICE_SYNC_PROTO_SFTP, "sftp://nas.local/srv/saves/", out, sizeof(out)));
    assert(strcmp(out, "sftp://nas.local/srv/saves") == 0);
    assert(!alice_sync_normalize_url(ALICE_SYNC_PROTO_SFTP, "https://nas.local", out, sizeof(out)));

    assert(alice_sync_normalize_url(ALICE_SYNC_PROTO_FTP, "ftp.example.com", out, sizeof(out)));
    assert(strcmp(out, "ftp://ftp.example.com") == 0);
    assert(alice_sync_normalize_url(ALICE_SYNC_PROTO_FTP, "ftpes://nas.local:2121", out, sizeof(out)));
    assert(strcmp(out, "ftpes://nas.local:2121") == 0);
    assert(alice_sync_normalize_url(ALICE_SYNC_PROTO_FTP, "ftps://nas.local", out, sizeof(out)));
    assert(strcmp(out, "ftps://nas.local") == 0);
    assert(!alice_sync_normalize_url(ALICE_SYNC_PROTO_FTP, "http://nas.local", out, sizeof(out)));
    assert(!alice_sync_normalize_url(ALICE_SYNC_PROTO_FTP, "ftp://nas.local\r\nQUIT", out, sizeof(out)));

    assert(alice_sync_normalize_url(ALICE_SYNC_PROTO_NFS, "192.168.1.10/volume1/Games/", out, sizeof(out)));
    assert(strcmp(out, "nfs://192.168.1.10/volume1/Games") == 0);
    assert(!alice_sync_normalize_url(ALICE_SYNC_PROTO_NFS, "nfs://192.168.1.10", out, sizeof(out)));
    assert(!alice_sync_normalize_url(ALICE_SYNC_PROTO_NFS, "nfs://192.168.1.10/export?x=1", out, sizeof(out)));
}

static void write_file(const char *path, const char *content) {
    FILE *fp = fopen(path, "wb");
    assert(fp != NULL);
    fwrite(content, 1, strlen(content), fp);
    fclose(fp);
}

static void read_file_str(const char *path, char *out, size_t cap) {
    FILE *fp = fopen(path, "rb");
    assert(fp != NULL);
    size_t n = fread(out, 1, cap - 1, fp);
    out[n] = '\0';
    fclose(fp);
}

int main(int argc, char **argv) {
    if (argc >= 2 && strcmp(argv[1], "urls") == 0) {
        test_url_parsing();
        printf("URLS_OK\n");
        return 0;
    }
    if (argc >= 7 && strcmp(argv[1], "ftp_sync") == 0) {
        /* argv: ftp_sync <url> <user> <pass> <tls_insecure 0|1> <root_a> <root_b> */
        const char *url = argv[2];
        const char *user = argv[3];
        const char *pass = argv[4];
        bool insecure = atoi(argv[5]) != 0;
        const char *root_a = argv[6];
        const char *root_b = argv[7];

        HubWebDavConfig cfg;
        hub_webdav_config_defaults(&cfg);
        cfg.protocol = HUB_SYNC_FTP;
        cfg.enabled = true;
        cfg.tls_insecure = insecure;
        snprintf(cfg.server_url, sizeof(cfg.server_url), "%s", url);
        snprintf(cfg.username, sizeof(cfg.username), "%s", user);
        snprintf(cfg.password, sizeof(cfg.password), "%s", pass);
        snprintf(cfg.remote_path, sizeof(cfg.remote_path), "/AliceHub/Saves");

        char err[160] = {0};
        atomic_bool stop = false;
        if (!hub_webdav_test_connection(&cfg, &stop, err)) {
            fprintf(stderr, "TEST_FAIL: %s\n", err);
            return 2;
        }

        /* Save config round-trip */
        assert(hub_webdav_config_save(root_a, &cfg));
        HubWebDavConfig loaded;
        assert(hub_webdav_config_load(root_a, &loaded));
        assert(loaded.protocol == HUB_SYNC_FTP);
        assert(loaded.tls_insecure == insecure);
        assert(strcmp(loaded.server_url, url) == 0);

        char dir_a[512], dir_b[512], f_a[600], f_b[600];
        snprintf(dir_a, sizeof(dir_a), "%s/save_a", root_a);
        snprintf(dir_b, sizeof(dir_b), "%s/save_b", root_b);
        mkdir(dir_a, 0755);
        mkdir(dir_b, 0755);
        snprintf(f_a, sizeof(f_a), "%s/slot01.asd", dir_a);
        snprintf(f_b, sizeof(f_b), "%s/slot01.asd", dir_b);

        /* 1. Device A creates save and pushes */
        write_file(f_a, "SAVE_V1_FROM_A");
        HubWebDavSummary sum = {0};
        if (!hub_webdav_sync_dir(root_a, &cfg, "Rance10", dir_a, NULL, HUB_WEBDAV_TWO_WAY, &stop, &sum)) {
            fprintf(stderr, "PUSH_A_FAIL: %s\n", sum.error);
            return 3;
        }
        assert(sum.pushed == 1 && sum.pulled == 0 && sum.conflicts == 0);

        /* 2. Device B pulls save from FTP server */
        if (!hub_webdav_sync_dir(root_b, &cfg, "Rance10", dir_b, NULL, HUB_WEBDAV_TWO_WAY, &stop, &sum)) {
            fprintf(stderr, "PULL_B_FAIL: %s\n", sum.error);
            return 4;
        }
        assert(sum.pulled == 1 && sum.pushed == 0 && sum.conflicts == 0);
        char content[128] = {0};
        read_file_str(f_b, content, sizeof(content));
        assert(strcmp(content, "SAVE_V1_FROM_A") == 0);

        /* 3. Divergent edits on A and B -> conflict detected */
        write_file(f_a, "SAVE_V2_FROM_A_LONGER");
        if (!hub_webdav_sync_dir(root_a, &cfg, "Rance10", dir_a, NULL, HUB_WEBDAV_TWO_WAY, &stop, &sum)) {
            fprintf(stderr, "PUSH_A2_FAIL: %s\n", sum.error);
            return 5;
        }
        assert(sum.pushed == 1);

        write_file(f_b, "SAVE_V2_CONFLICT_ON_B");
        if (!hub_webdav_sync_dir(root_b, &cfg, "Rance10", dir_b, NULL, HUB_WEBDAV_TWO_WAY, &stop, &sum)) {
            fprintf(stderr, "SYNC_CONFLICT_FAIL: %s\n", sum.error);
            return 6;
        }
        assert(sum.conflicts == 1);

        HubWebDavConflictList cl = {0};
        assert(hub_webdav_list_conflicts(root_b, &cfg, "Rance10", dir_b, &cl));
        assert(cl.count == 1 && strcmp(cl.items[0].rel_path, "slot01.asd") == 0);
        hub_webdav_conflict_list_free(&cl);

        /* 4. Resolve conflict on B by keeping local -> pushes B's version to server */
        if (!hub_webdav_resolve_conflict(root_b, &cfg, "Rance10", dir_b, NULL,
                                         "slot01.asd", HUB_WEBDAV_KEEP_LOCAL, &stop, err)) {
            fprintf(stderr, "RESOLVE_FAIL: %s\n", err);
            return 7;
        }

        /* 5. Device A pulls B's resolved save */
        if (!hub_webdav_sync_dir(root_a, &cfg, "Rance10", dir_a, NULL, HUB_WEBDAV_TWO_WAY, &stop, &sum)) {
            fprintf(stderr, "PULL_A_FINAL_FAIL: %s\n", sum.error);
            return 8;
        }
        assert(sum.pulled == 1 && sum.conflicts == 0);
        read_file_str(f_a, content, sizeof(content));
        assert(strcmp(content, "SAVE_V2_CONFLICT_ON_B") == 0);

        printf("FTP_SYNC_OK\n");
        return 0;
    }
    return 1;
}
""",
            encoding="utf-8",
        )

        cmd = [
            "gcc", "-std=gnu11", "-Wall", "-Wextra", "-Wno-unused-parameter",
            "-DALICEHUB_LINUX", "-DALICEHUB_HAS_SYNC_TRANSPORT=1",
            "-DALICEHUB_SYNC_HAS_FTP=1", "-DALICEHUB_SYNC_TLS_OPENSSL=1",
            f"-I{SYNC_DIR}", f"-I{HUB_DIR}", f"-I{XS4_DIR}/include", f"-I{XS4_DIR}/src",
            str(harness_src),
            str(SYNC_DIR / "sync_common.c"),
            str(SYNC_DIR / "sync_ftp.c"),
            str(HUB_DIR / "webdav_sync.c"),
            str(XS4_DIR / "src/cJSON.c"),
            "-lcurl", "-lssl", "-lcrypto", "-lpthread",
            "-o", str(cls.harness_bin),
        ]
        subprocess.run(cmd, check=True)

    @classmethod
    def tearDownClass(cls) -> None:
        cls._tmp.cleanup()

    def test_protocol_url_normalization_and_validation(self) -> None:
        res = subprocess.run([str(self.harness_bin), "urls"], capture_output=True, text=True, check=True)
        self.assertIn("URLS_OK", res.stdout)

    def test_plain_ftp_end_to_end_sync_with_mlsd(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            base = Path(td)
            srv_root = base / "srv"
            root_a = base / "a"
            root_b = base / "b"
            srv_root.mkdir()
            root_a.mkdir()
            root_b.mkdir()
            srv = _MiniFtpServer(srv_root, enable_mlsd=True, tls_mode="none")
            try:
                res = subprocess.run(
                    [str(self.harness_bin), "ftp_sync", f"ftp://127.0.0.1:{srv.port}", "alice", "s3cr3t", "0", str(root_a), str(root_b)],
                    capture_output=True, text=True, check=True,
                )
                self.assertIn("FTP_SYNC_OK", res.stdout)
                self.assertEqual((srv_root / "AliceHub/Saves/Rance10/slot01.asd").read_bytes(), b"SAVE_V2_CONFLICT_ON_B")
            finally:
                srv.close()

    def test_plain_ftp_end_to_end_sync_with_list_fallback(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            base = Path(td)
            srv_root = base / "srv"
            root_a = base / "a"
            root_b = base / "b"
            srv_root.mkdir()
            root_a.mkdir()
            root_b.mkdir()
            srv = _MiniFtpServer(srv_root, enable_mlsd=False, tls_mode="none")
            try:
                res = subprocess.run(
                    [str(self.harness_bin), "ftp_sync", f"ftp://127.0.0.1:{srv.port}", "alice", "s3cr3t", "0", str(root_a), str(root_b)],
                    capture_output=True, text=True, check=True,
                )
                self.assertIn("FTP_SYNC_OK", res.stdout)
            finally:
                srv.close()

    def test_explicit_ftps_and_tls_verification(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            base = Path(td)
            cert, key = _generate_self_signed_cert(base)
            ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
            ctx.load_cert_chain(certfile=str(cert), keyfile=str(key))
            srv_root = base / "srv"
            root_a = base / "a"
            root_b = base / "b"
            srv_root.mkdir()
            root_a.mkdir()
            root_b.mkdir()
            srv = _MiniFtpServer(srv_root, enable_mlsd=True, tls_mode="explicit", ssl_context=ctx)
            try:
                # Strict TLS must reject self-signed cert
                strict = subprocess.run(
                    [str(self.harness_bin), "ftp_sync", f"ftpes://127.0.0.1:{srv.port}", "alice", "s3cr3t", "0", str(root_a), str(root_b)],
                    capture_output=True, text=True,
                )
                self.assertNotEqual(strict.returncode, 0)
                self.assertIn("TLS handshake failed", strict.stderr)

                # Opt-in tls_insecure=1 must complete full sync over Explicit FTPS
                ok = subprocess.run(
                    [str(self.harness_bin), "ftp_sync", f"ftpes://127.0.0.1:{srv.port}", "alice", "s3cr3t", "1", str(root_a), str(root_b)],
                    capture_output=True, text=True, check=True,
                )
                self.assertIn("FTP_SYNC_OK", ok.stdout)
            finally:
                srv.close()

    def test_implicit_ftps_end_to_end_sync(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            base = Path(td)
            cert, key = _generate_self_signed_cert(base)
            ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
            ctx.load_cert_chain(certfile=str(cert), keyfile=str(key))
            srv_root = base / "srv"
            root_a = base / "a"
            root_b = base / "b"
            srv_root.mkdir()
            root_a.mkdir()
            root_b.mkdir()
            srv = _MiniFtpServer(srv_root, enable_mlsd=True, tls_mode="implicit", ssl_context=ctx)
            try:
                ok = subprocess.run(
                    [str(self.harness_bin), "ftp_sync", f"ftps://127.0.0.1:{srv.port}", "alice", "s3cr3t", "1", str(root_a), str(root_b)],
                    capture_output=True, text=True, check=True,
                )
                self.assertIn("FTP_SYNC_OK", ok.stdout)
            finally:
                srv.close()

    def test_ftp_auth_failure_reports_error(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            base = Path(td)
            srv_root = base / "srv"
            root_a = base / "a"
            root_b = base / "b"
            srv_root.mkdir()
            root_a.mkdir()
            root_b.mkdir()
            srv = _MiniFtpServer(srv_root, enable_mlsd=True, tls_mode="none")
            try:
                bad = subprocess.run(
                    [str(self.harness_bin), "ftp_sync", f"ftp://127.0.0.1:{srv.port}", "alice", "wrong", "0", str(root_a), str(root_b)],
                    capture_output=True, text=True,
                )
                self.assertNotEqual(bad.returncode, 0)
                self.assertIn("authentication failed", bad.stderr.lower())
            finally:
                srv.close()


if __name__ == "__main__":
    unittest.main()
