#!/usr/bin/env python3
"""Stand-in game engine for UI screenshots and manual testing (no game data, no SDL).

It speaks the same protocols as the real Linux engines:
  * runtime-control mailbox in $ALICEHUB_RUNTIME_IPC_DIR (modifier-request.json / modifier-response.json)
  * perf telemetry JSON in $ALICEHUB_PERF_TELEMETRY_FILE
  * translation socket $ALICEHUB_TRANSLATION_PIPE (u32le length + kind byte + UTF-8 text)
The modifier game id is chosen from the instance name (Rance X -> rance10, Rance VI -> rance06, ...).
"""
import json, os, random, socket, struct, sys, time

engine = os.path.basename(sys.argv[0])
instance = os.environ.get("ALICEHUB_INSTANCE_ID", "")
name = instance.split(":", 2)[-1].lower()
GAMES = {"rance x": "rance10", "rance10": "rance10", "rance vi": "rance06", "kichikuou rance": "kichikuou", "evenicle": "evenicle"}
game = next((v for k, v in GAMES.items() if k in name), "")
ipc = os.environ.get("ALICEHUB_RUNTIME_IPC_DIR")
perf_file = os.environ.get("ALICEHUB_PERF_TELEMETRY_FILE")
pipe = os.environ.get("ALICEHUB_TRANSLATION_PIPE")
speed = int(os.environ.get("ALICEHUB_GAME_SPEED", "100") or 100)
skip = os.environ.get("ALICEHUB_CTRL_SKIP") == "1"
locks = int(os.environ.get("ALICEHUB_S35_LOCK_MASK", "0") or 0)
hidden = False
state = {"gold": 128450, "luck": 37, "exCharacters": [
    {"index": 0, "name": "ランス", "lv": 48, "lvMax": 99, "hp": 1820, "hpMax": 2400, "ap": 6, "apMax": 6, "atk": 412, "def": 268},
    {"index": 1, "name": "シィル", "lv": 41, "lvMax": 70, "hp": 960, "hpMax": 1210, "ap": 5, "apMax": 5, "atk": 188, "def": 150},
    {"index": 4, "name": "パットン", "lv": 39, "lvMax": 65, "hp": 2210, "hpMax": 2210, "ap": 4, "apMax": 4, "atk": 365, "def": 330}]}
LINES = ["ランス「がはははは！　俺様に不可能はない！」", "シィル「ランス様、また無茶をして……」", "魔人の気配が近づいている。急がなければ。"]

def write_json(path, obj):
    tmp = path + ".tmp"
    with open(tmp, "w", encoding="utf-8") as f:
        json.dump(obj, f, ensure_ascii=False)
    os.replace(tmp, path)

def handle(q):
    global speed, skip, locks, hidden
    op = q.get("op")
    if op == "state":
        return {"engine": engine, "game": game, "state": json.dumps(state, ensure_ascii=False), "speed": speed,
                "skip": skip, "movieActive": False, "movieSeq": 0, "locks": locks}
    if op == "speed": speed = int(q.get("speed", 100)); return {"value": speed}
    if op == "skip": skip = bool(q.get("enabled")); return {"value": skip}
    if op in ("setGameLocks", "setLocks"): locks = int(q.get("mask", 0)); return {"value": locks}
    if op in ("hide", "show"): hidden = op == "hide"; return {"value": True}
    if op == "visibility": return {"value": not hidden}
    if op == "screenshot":
        path = q.get("path", "")
        if not path: return {"error": "Missing path"}
        return {"json": json.dumps({"ok": True, "path": path}, ensure_ascii=False)}
    if op in ("skipMovie", "restart", "action", "action35", "scale"): return {"value": True}
    return {"error": "unknown op"}

def send_subtitle(text):
    if not pipe or os.environ.get("ALICEHUB_TRANSLATION_MODE") != "subtitles": return
    try:
        s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM); s.settimeout(1)
        s.connect(pipe)
        data = b"S" + text.encode()
        s.sendall(struct.pack("<I", len(data)) + data); s.close()
    except OSError:
        pass

last_id, frames, t0, line = "", 0, time.time(), 0
recent = []
send_subtitle(LINES[0])
while True:
    time.sleep(0.05)
    if ipc:
        try:
            with open(os.path.join(ipc, "modifier-request.json"), encoding="utf-8") as f:
                q = json.load(f)
            if q.get("id") and q["id"] != last_id:
                last_id = q["id"]
                r = {"error": "expired"} if q.get("expires", 0) < time.time() else handle(q)
                r["id"] = last_id
                write_json(os.path.join(ipc, "modifier-response.json"), r)
        except (OSError, ValueError):
            pass
    frames += 3
    recent = (recent + [16.4 + random.uniform(-0.6, 0.9) + (6 if random.random() < 0.03 else 0) for _ in range(3)])[-120:]
    if perf_file and frames % 9 == 0:
        avg = sum(recent) / len(recent)
        write_json(perf_file, {"engine": engine, "renderer": "opengl (Mesa llvmpipe)", "fps": round(1000 / avg, 1), "avg_frame_ms": round(avg, 2),
                               "one_percent_low_fps": round(1000 / max(recent), 1), "p95_frame_ms": round(sorted(recent)[int(len(recent) * .95) - 1], 2),
                               "max_frame_ms": round(max(recent), 2), "total_frames": frames, "recent_frame_times_ms": [round(x, 2) for x in recent]})
    if time.time() - t0 > 4 * (line + 1):
        line += 1; send_subtitle(LINES[line % len(LINES)])
