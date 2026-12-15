#!/usr/bin/env python3
"""Generate artwork_index.json for the desktop client from the upstream alias rules.

Reuses cmake/switch/generate_artwork.py:artwork_index() unchanged so cover lookup matches the
Switch / AppImage hub exactly. Pillow is only needed by the upstream renderer, not by the index,
so a stub is injected when it is missing.
"""
import importlib.util
import json
import sys
import types
from pathlib import Path


def main(repo: Path, out: Path) -> int:
    try:
        import PIL  # noqa: F401
    except ImportError:
        pil = types.ModuleType("PIL")
        pil.Image = types.SimpleNamespace()
        sys.modules["PIL"] = pil
    spec = importlib.util.spec_from_file_location("generate_artwork", repo / "cmake/switch/generate_artwork.py")
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    android = repo / "project/app/src/main"
    drawable = android / "res/drawable-nodpi"
    icons = {}
    for pattern in ("ic_game_*.png", "ic_game_*.webp"):
        for path in sorted(drawable.glob(pattern)):
            icons[path.stem.removeprefix("ic_game_")] = path
    index = mod.artwork_index(android, icons)
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(dict(sorted(index.items())), ensure_ascii=False, indent=0), encoding="utf-8")
    print(f"artwork index: {len(index)} aliases, {len(icons)} icons")
    return 0


if __name__ == "__main__":
    sys.exit(main(Path(sys.argv[1]), Path(sys.argv[2])))
