#!/usr/bin/env python3
"""Minimal OpenAI-compatible /v1/chat/completions server for translation screenshots (127.0.0.1 only)."""
import json, sys
from http.server import BaseHTTPRequestHandler, HTTPServer
T = {"ランス「がはははは！　俺様に不可能はない！」": "兰斯「哇哈哈哈！本大爷没有做不到的事！」",
     "シィル「ランス様、また無茶をして……」": "希露「兰斯大人，您又在乱来了……」",
     "魔人の気配が近づいている。急がなければ。": "魔人的气息正在逼近。必须抓紧时间。"}
class H(BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def do_GET(self):
        self.send_response(200); self.send_header("Content-Type", "application/json"); self.end_headers()
        self.wfile.write(b'{"data":[{"id":"demo-model"}]}')
    def do_POST(self):
        body = json.loads(self.rfile.read(int(self.headers.get("Content-Length", 0))) or b"{}")
        src = body.get("messages", [{}])[-1].get("content", "")
        out = next((v for k, v in T.items() if k in src), "（译文）" + src[-40:])
        data = json.dumps({"choices": [{"message": {"role": "assistant", "content": out}}]}, ensure_ascii=False).encode()
        self.send_response(200); self.send_header("Content-Type", "application/json"); self.send_header("Content-Length", str(len(data))); self.end_headers()
        self.wfile.write(data)
HTTPServer(("127.0.0.1", int(sys.argv[1]) if len(sys.argv) > 1 else 18089), H).serve_forever()
