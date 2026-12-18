#!/usr/bin/env python3
"""Generate PlayStation Vita LiveArea assets (8-bit paletted PNGs + template.xml).

PS Vita LiveArea strictly requires 8-bit indexed-color (color type 3) PNGs:
  - sce_sys/icon0.png                      (128x128)
  - sce_sys/livearea/contents/bg.png       (840x500)
  - sce_sys/livearea/contents/startup.png  (280x158)
  - sce_sys/livearea/contents/template.xml

Uses Pillow when available for crisp downsampling and median-cut quantization,
and falls back to a zero-dependency pure-Python 8-bit indexed PNG generator so
builds work even in minimal container environments.
"""

from __future__ import annotations

import argparse
import os
import struct
import zlib
from pathlib import Path

TEMPLATE_XML = """<?xml version="1.0" encoding="utf-8"?>
<livearea style="a1" format-ver="01.00" content-rev="1">
\t<livearea-background>
\t\t<image>bg.png</image>
\t</livearea-background>
\t<gate>
\t\t<startup-image>startup.png</startup-image>
\t</gate>
</livearea>
"""


def _png_chunk(tag: bytes, payload: bytes) -> bytes:
    crc = zlib.crc32(tag + payload) & 0xFFFFFFFF
    return struct.pack(">I", len(payload)) + tag + payload + struct.pack(">I", crc)


def _write_indexed_png(path: Path, width: int, height: int,
                       palette_rgb: list[tuple[int, int, int]],
                       rows: list[bytes],
                       palette_alpha: list[int] | None = None) -> None:
    ihdr = struct.pack(">IIBBBBB", width, height, 8, 3, 0, 0, 0)
    plte = b"".join(struct.pack("BBB", r, g, b) for (r, g, b) in palette_rgb)
    raw = b"".join(b"\x00" + row for row in rows)
    idat = zlib.compress(raw, 9)
    parts = [b"\x89PNG\r\n\x1a\n", _png_chunk(b"IHDR", ihdr), _png_chunk(b"PLTE", plte)]
    if palette_alpha is not None:
        parts.append(_png_chunk(b"tRNS", bytes(palette_alpha)))
    parts.append(_png_chunk(b"IDAT", idat))
    parts.append(_png_chunk(b"IEND", b""))
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(b"".join(parts))


def _generate_fallback_pngs(out_dir: Path) -> None:
    # Build a 256-entry dark indigo -> rose/cyan AliceHub palette.
    palette: list[tuple[int, int, int]] = []
    for i in range(192):
        t = i / 191.0
        r = int(16 + t * 24)
        g = int(20 + t * 28)
        b = int(38 + t * 52)
        palette.append((r, g, b))
    # Rose accent ramp (192..223)
    for i in range(32):
        t = i / 31.0
        palette.append((int(90 + t * 135), int(32 + t * 43), int(76 + t * 58)))
    # Cyan/periwinkle accent ramp (224..255)
    for i in range(32):
        t = i / 31.0
        palette.append((int(56 + t * 186), int(120 + t * 124), int(185 + t * 65)))

    def make_gradient(w: int, h: int, stripe: bool = False) -> list[bytes]:
        rows = []
        for y in range(h):
            idx = int((1.0 - y / max(1, h - 1)) * 191)
            if stripe and h - 10 <= y < h - 4:
                row = bytes([192 + min(31, int(x * 32 / max(1, w))) for x in range(w)])
            else:
                row = bytes([idx]) * w
            rows.append(row)
        return rows

    _write_indexed_png(out_dir / "icon0.png", 128, 128, palette, make_gradient(128, 128, stripe=True))
    _write_indexed_png(out_dir / "livearea" / "contents" / "bg.png", 840, 500, palette, make_gradient(840, 500, stripe=True))
    _write_indexed_png(out_dir / "livearea" / "contents" / "startup.png", 280, 158, palette, make_gradient(280, 158, stripe=True))


def _save_vita_png(img, path: Path) -> None:
    from PIL import Image

    path.parent.mkdir(parents=True, exist_ok=True)
    if img.mode != "RGBA":
        img = img.convert("RGBA")
    # Quantize to 8-bit indexed PNG (color type 3) for PS Vita LiveArea compatibility.
    pal = img.quantize(colors=256, method=Image.Quantize.FASTOCTREE, dither=Image.Dither.FLOYDSTEINBERG)
    pal.save(path, format="PNG", optimize=True)


def _generate_with_pillow(icon_path: Path, out_dir: Path) -> None:
    from PIL import Image, ImageDraw

    src_icon = Image.open(icon_path).convert("RGBA")

    # 1. icon0.png (128x128)
    icon128 = src_icon.resize((128, 128), Image.Resampling.LANCZOS)
    _save_vita_png(icon128, out_dir / "icon0.png")

    # 2. bg.png (840x500): Deep dark-indigo gradient with rose/cyan ambient glow & subtle watermark
    bg = Image.new("RGBA", (840, 500), (14, 18, 34, 255))
    draw = ImageDraw.Draw(bg)
    for y in range(500):
        t = y / 499.0
        r = int(20 * (1 - t) + 10 * t)
        g = int(24 * (1 - t) + 12 * t)
        b = int(46 * (1 - t) + 22 * t)
        draw.line([(0, y), (839, y)], fill=(r, g, b, 255))
    # Subtle accent bar along top edge
    for x in range(840):
        t = x / 839.0
        r = int(225 * (1 - t) + 56 * t)
        g = int(75 * (1 - t) + 189 * t)
        b = int(134 * (1 - t) + 248 * t)
        draw.line([(x, 0), (x, 4)], fill=(r, g, b, 255))
    # Centered translucent emblem on upper half
    emblem = src_icon.resize((144, 144), Image.Resampling.LANCZOS)
    bg.alpha_composite(emblem, dest=(840 - 196, 48))
    _save_vita_png(bg, out_dir / "livearea" / "contents" / "bg.png")

    # 3. startup.png (280x158): Rounded launch button badge with icon
    startup = Image.new("RGBA", (280, 158), (0, 0, 0, 0))
    sd = ImageDraw.Draw(startup)
    sd.rounded_rectangle([8, 8, 271, 149], radius=24, fill=(24, 30, 54, 240), outline=(142, 164, 255, 220), width=3)
    sd.rounded_rectangle([16, 16, 263, 141], radius=18, outline=(225, 75, 134, 120), width=1)
    badge_icon = src_icon.resize((88, 88), Image.Resampling.LANCZOS)
    startup.alpha_composite(badge_icon, dest=(96, 35))
    _save_vita_png(startup, out_dir / "livearea" / "contents" / "startup.png")


def main() -> int:
    parser = argparse.ArgumentParser(description="Generate PS Vita LiveArea assets")
    parser.add_argument("--icon", required=True, help="Source PNG app icon")
    parser.add_argument("--out-dir", required=True, help="Output sce_sys directory")
    args = parser.parse_args()

    out_dir = Path(args.out_dir)
    icon_path = Path(args.icon)
    (out_dir / "livearea" / "contents").mkdir(parents=True, exist_ok=True)
    (out_dir / "livearea" / "contents" / "template.xml").write_text(TEMPLATE_XML, encoding="utf-8")

    try:
        if icon_path.is_file():
            _generate_with_pillow(icon_path, out_dir)
        else:
            _generate_fallback_pngs(out_dir)
    except ImportError:
        _generate_fallback_pngs(out_dir)

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
