"""Standalone Foundation checks for the save sync folder (no Xcode project needed)."""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from threading import Thread
from urllib.parse import quote, unquote
import subprocess
import tempfile
import unittest
import zipfile

ROOT = Path(__file__).resolve().parents[2]


class SaveSyncChecks(unittest.TestCase):
    def test_two_way_sync(self):
        with tempfile.TemporaryDirectory() as temporary:
            binary = Path(temporary) / 'checks'
            subprocess.run([
                'swiftc', '-import-objc-header', str(ROOT / 'ios/Tests/SaveChecks-Bridging-Header.h'),
                str(ROOT / 'ios/App/HubLanguage.swift'),
                str(ROOT / 'ios/App/SaveZip.swift'), str(ROOT / 'ios/App/SaveManager.swift'),
                str(ROOT / 'ios/App/GlobalSaveEditor.swift'),
                str(ROOT / 'ios/App/SaveSync.swift'), str(ROOT / 'ios/Tests/SaveSyncChecks.swift'),
                '-lz', '-o', str(binary),
            ], check=True)
            subprocess.run([str(binary), temporary], check=True)

            self.check_webdav(binary, Path(temporary) / "webdav")
            self.check_webdav_conflict_resolution(binary, Path(temporary) / "webdav-conflicts")

    def check_webdav(self, binary, root):
        slot = root / 'Documents/Saves/Test/slot.asd'
        body, etag, size = b'original', '"v1"', 8
        status, extra_headers, concurrent_save = 200, {}, None
        later_failure = False

        class Server(BaseHTTPRequestHandler):
            def log_message(self, *args):
                pass

            def do_PROPFIND(self):
                self.rfile.read(int(self.headers['Content-Length']))
                length = '' if size is None else f'<D:getcontentlength>{size}</D:getcontentlength>'
                files = ['slot.asd', 'z.asd'] if later_failure else ['slot.asd']
                entries = ''.join(
                    f'<D:response><D:href>{self.path}{name}</D:href>'
                    f'<D:propstat><D:prop><D:resourcetype/>{length}<D:getetag>{etag}</D:getetag></D:prop>'
                    '<D:status>HTTP/1.1 200 OK</D:status></D:propstat></D:response>'
                    for name in files)
                xml = f'<D:multistatus xmlns:D="DAV:">{entries}</D:multistatus>'
                self.send_response(207)
                self.end_headers()
                self.wfile.write(xml.encode())

            def do_MKCOL(self):
                self.send_response(405)
                self.end_headers()

            def do_PUT(self):
                nonlocal body, size, etag
                self.rfile.read(int(self.headers['Content-Length']))
                body, size, etag = b'changed', 7, '"concurrent"'
                self.send_response(412)
                self.end_headers()

            def do_GET(self):
                if self.path.endswith('/z.asd'):
                    self.send_error(500)
                    return
                if concurrent_save is not None:
                    slot.write_bytes(concurrent_save)
                self.send_response(status)
                for header, value in extra_headers.items():
                    self.send_header(header, value)
                self.end_headers()
                self.wfile.write(body)

        with ThreadingHTTPServer(('127.0.0.1', 0), Server) as server:
            Thread(target=server.serve_forever, daemon=True).start()

            def sync(success=True):
                run = subprocess.run([str(binary), str(root), f'http://127.0.0.1:{server.server_port}'],
                                     capture_output=True, text=True, timeout=30)
                self.assertEqual(run.returncode, 0 if success else 1, run.stdout + run.stderr)

            try:
                sync()
                self.assertEqual(slot.read_bytes(), body)
                etag = '"v2"'
                for status, body, extra_headers in [
                    (206, b'incoming', {}), (204, b'', {}), (200, b'in', {}),
                    (200, b'incoming', {'Content-Range': 'bytes 0-7/8'}),
                    (200, b'incoming', {'ETag': '"v3"'}),
                ]:
                    sync(success=False)
                    self.assertEqual(slot.read_bytes(), b'original')

                # A formerly unknown size must be rechecked once the server advertises it.
                extra_headers, size, body = {}, None, b'in'
                sync()
                self.assertEqual(slot.read_bytes(), body)
                size, body = 8, b'incoming'
                sync()
                self.assertEqual(slot.read_bytes(), body)
                body, size, etag = b'', 0, '"empty"'
                sync()
                self.assertEqual(slot.read_bytes(), body)
                body, size, etag = b'new', 3, '"v4"'
                concurrent_save = b'game'
                sync(success=False)
                self.assertEqual(slot.read_bytes(), b'game')
                slot.unlink()
                sync(success=False)
                self.assertEqual(slot.read_bytes(), b'game')

                # The remote version still matches the listing when PUT starts. A concurrent
                # update makes that listing stale, then a different file fails during GET.
                concurrent_save = None
                slot.unlink()
                sync()
                slot.write_bytes(b'local')
                later_failure = True
                for _ in range(2):
                    sync(success=False)
                    copies = list(slot.parent.glob('slot.conflict-*.asd'))
                    self.assertEqual([p.read_bytes() for p in copies], [b'changed'])
                    self.assertEqual(slot.read_bytes(), b'local')

                later_failure = False
                slot.unlink()
                state = root / 'Support/webdav_sync_state'
                state.rename(root / 'old-state')
                state.touch()
                sync(success=False)
            finally:
                server.shutdown()

    def check_webdav_conflict_resolution(self, binary, root):
        local_game = root / 'Documents/Saves/Test'
        local_game.mkdir(parents=True, exist_ok=True)
        root_slot = local_game / 'GlobalSave.asd'
        nested_slot = local_game / 'SaveData/LocalSave1.asd'
        nested_slot.parent.mkdir(parents=True, exist_ok=True)
        root_slot.write_bytes(b'global-v1')
        nested_slot.write_bytes(b'slot-v1')

        dirs = {'/', '/AliceHub', '/AliceHub/Saves', '/AliceHub/Saves/Test'}
        files = {}
        etags = {}
        seq = [0]
        counters = {'get': 0, 'put': 0}

        def norm(raw):
            parts = [p for p in unquote(raw).split('/') if p]
            return '/' + '/'.join(parts) if parts else '/'

        def put_remote(path, data):
            n = norm(path)
            cur = n.rsplit('/', 1)[0]
            while cur:
                dirs.add(cur)
                cur = cur.rsplit('/', 1)[0] if '/' in cur else ''
            seq[0] += 1
            files[n] = data
            etags[n] = f'"e-{seq[0]}"'

        def encode_href(path, is_dir):
            parts = [quote(p, safe="-._~") for p in path.split('/') if p]
            href = '/' + '/'.join(parts)
            if is_dir and not href.endswith('/'):
                href += '/'
            return href

        class StatefulDav(BaseHTTPRequestHandler):
            def log_message(self, *args):
                pass

            def do_MKCOL(self):
                p = norm(self.path)
                if p in dirs:
                    self.send_response(405)
                else:
                    dirs.add(p)
                    self.send_response(201)
                self.end_headers()

            def do_PROPFIND(self):
                length = int(self.headers.get('Content-Length', '0'))
                if length:
                    self.rfile.read(length)
                p = norm(self.path)
                if p not in dirs and p not in files:
                    self.send_response(404)
                    self.end_headers()
                    return
                depth = self.headers.get('Depth', '1')
                chunks = ['<?xml version="1.0" encoding="utf-8"?><D:multistatus xmlns:D="DAV:">']
                if p in dirs:
                    chunks.append(
                        f'<D:response><D:href>{encode_href(p, True)}</D:href>'
                        '<D:propstat><D:prop><D:resourcetype><D:collection/></D:resourcetype></D:prop>'
                        '<D:status>HTTP/1.1 200 OK</D:status></D:propstat></D:response>'
                    )
                    if depth != '0':
                        prefix = '/' if p == '/' else p + '/'
                        for d in sorted(dirs):
                            if d != p and d.startswith(prefix) and '/' not in d[len(prefix):]:
                                chunks.append(
                                    f'<D:response><D:href>{encode_href(d, True)}</D:href>'
                                    '<D:propstat><D:prop><D:resourcetype><D:collection/></D:resourcetype></D:prop>'
                                    '<D:status>HTTP/1.1 200 OK</D:status></D:propstat></D:response>'
                                )
                        for fpath, data in sorted(files.items()):
                            if fpath.startswith(prefix) and '/' not in fpath[len(prefix):]:
                                chunks.append(
                                    f'<D:response><D:href>{encode_href(fpath, False)}</D:href>'
                                    f'<D:propstat><D:prop><D:resourcetype/><D:getcontentlength>{len(data)}</D:getcontentlength>'
                                    f'<D:getetag>{etags[fpath]}</D:getetag></D:prop>'
                                    '<D:status>HTTP/1.1 200 OK</D:status></D:propstat></D:response>'
                                )
                chunks.append('</D:multistatus>')
                body = ''.join(chunks).encode()
                self.send_response(207)
                self.send_header('Content-Type', 'application/xml; charset=utf-8')
                self.send_header('Content-Length', str(len(body)))
                self.end_headers()
                self.wfile.write(body)

            def do_GET(self):
                counters['get'] += 1
                p = norm(self.path)
                if p not in files:
                    self.send_response(404)
                    self.end_headers()
                    return
                data = files[p]
                self.send_response(200)
                self.send_header('ETag', etags[p])
                self.send_header('Content-Length', str(len(data)))
                self.end_headers()
                self.wfile.write(data)

            def do_PUT(self):
                length = int(self.headers.get('Content-Length', '0'))
                data = self.rfile.read(length) if length else b''
                p = norm(self.path)
                if self.headers.get('If-None-Match') == '*' and p in files:
                    self.send_response(412)
                    self.end_headers()
                    return
                if_match = self.headers.get('If-Match')
                if if_match and if_match != etags.get(p):
                    self.send_response(412)
                    self.end_headers()
                    return
                counters['put'] += 1
                put_remote(p, data)
                self.send_response(201)
                self.send_header('ETag', etags[p])
                self.end_headers()

        with ThreadingHTTPServer(('127.0.0.1', 0), StatefulDav) as server:
            Thread(target=server.serve_forever, daemon=True).start()
            url = f'http://127.0.0.1:{server.server_port}'

            def run_cmd(*args):
                res = subprocess.run([str(binary), str(root), url, *args],
                                     capture_output=True, text=True, timeout=30)
                self.assertEqual(res.returncode, 0, res.stdout + res.stderr)
                return res.stdout.strip()

            try:
                # 1. Initial sync pushes both files cleanly
                self.assertEqual(run_cmd('sync'), 'SYNC 0 2 0 0')
                self.assertEqual(run_cmd('list-conflicts'), '')

                # 2. Diverge both locally and remotely -> 2 conflicts + 2 sidecars
                root_slot.write_bytes(b'global-local-v2')
                nested_slot.write_bytes(b'slot-local-v2')
                put_remote('/AliceHub/Saves/Test/GlobalSave.asd', b'global-cloud-v2')
                put_remote('/AliceHub/Saves/Test/SaveData/LocalSave1.asd', b'slot-cloud-v2')
                self.assertEqual(run_cmd('sync'), 'SYNC 0 0 2 0')

                listed = [line.split('|') for line in run_cmd('list-conflicts').splitlines() if line]
                self.assertEqual([item[0] for item in listed], ['GlobalSave.asd', 'SaveData/LocalSave1.asd'])
                self.assertTrue(all('.conflict-' in item[1] for item in listed))

                # 3. Keep Local on GlobalSave.asd -> overwrites cloud, removes sidecar, clears record
                run_cmd('keep-local', 'GlobalSave.asd')
                self.assertEqual(files['/AliceHub/Saves/Test/GlobalSave.asd'], b'global-local-v2')
                self.assertEqual(list(local_game.glob('GlobalSave.conflict-*.asd')), [])
                remaining = [line.split('|')[0] for line in run_cmd('list-conflicts').splitlines() if line]
                self.assertEqual(remaining, ['SaveData/LocalSave1.asd'])

                # 4. Keep Cloud on SaveData/LocalSave1.asd -> backs up local, overwrites local, removes sidecar
                run_cmd('keep-cloud', 'SaveData/LocalSave1.asd')
                self.assertEqual(nested_slot.read_bytes(), b'slot-cloud-v2')
                self.assertEqual(list(nested_slot.parent.glob('LocalSave1.conflict-*.asd')), [])
                self.assertEqual(run_cmd('list-conflicts'), '')

                backups = sorted((root / 'Support/save_backups/Test').glob('*.zip'))
                self.assertTrue(backups)
                with zipfile.ZipFile(backups[-1]) as zf:
                    self.assertEqual(zf.read('SaveData/SaveData/LocalSave1.asd'), b'slot-local-v2')

                # 5. Next sync fast-path skips cleanly (0 GETs, 0 PUTs, 0 conflicts)
                gets_before, puts_before = counters['get'], counters['put']
                self.assertEqual(run_cmd('sync'), 'SYNC 0 0 0 0')
                self.assertEqual((counters['get'], counters['put']), (gets_before, puts_before))
            finally:
                server.shutdown()


if __name__ == '__main__':
    unittest.main()
