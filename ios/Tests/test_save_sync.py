"""Standalone Foundation checks for the save sync folder (no Xcode project needed)."""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from threading import Thread
import subprocess
import tempfile
import unittest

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


if __name__ == '__main__':
    unittest.main()
