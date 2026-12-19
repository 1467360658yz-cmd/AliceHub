#!/usr/bin/env python3
"""Generate a PS Vita linker script with guaranteed SCE metadata headroom.

vita-elf-create appends Sony SCE import/export/module_info metadata (~4-8 KiB)
immediately after ELF PT_LOAD segment 0 (.text/.rodata). Because binutils'
default arm-vita-eabi linker script aligns segment 1 (.data/.bss) to a 64 KiB
page boundary via DATA_SEGMENT_ALIGN, roughly 8% of code sizes land too close
to that boundary and fail with:

    vita-elf-create: Cannot allocate N bytes for SCE data at end of segment 0;
    segment 1 overlaps

Advancing `.` by one 64 KiB page immediately before DATA_SEGMENT_ALIGN leaves
segment 0's file/memory size completely unchanged while guaranteeing >= 64 KiB
of virtual-address slack before segment 1 for every build.
"""

from __future__ import annotations

import argparse
import re
import subprocess
import sys
from pathlib import Path

DELIMITER_RE = re.compile(r"^={20,}\s*$", re.MULTILINE)
ANCHOR_PATTERNS = (
    re.compile(r"^\s*\.\s*=\s*DATA_SEGMENT_ALIGN\b"),
    re.compile(r"^\s*\.\s*=\s*ALIGN\s*\(\s*CONSTANT\s*\(\s*MAXPAGESIZE\s*\)\s*\)"),
    re.compile(r'^\s*\.\s*=\s*SEGMENT_START\s*\(\s*"ldata-segment"'),
)


def extract_default_script(verbose_output: str) -> str:
    parts = DELIMITER_RE.split(verbose_output)
    if len(parts) < 3:
        raise RuntimeError("Could not locate default linker script in `ld --verbose` output")
    return parts[1]


def inject_sce_headroom(script: str, headroom_bytes: int = 0x10000) -> str:
    lines = script.splitlines()
    for pat in ANCHOR_PATTERNS:
        for idx, line in enumerate(lines):
            if pat.search(line):
                gap_line = (
                    f"  /* Guaranteed SCE metadata headroom for vita-elf-create */\n"
                    f"  . = . + 0x{headroom_bytes:x};"
                )
                lines.insert(idx, gap_line)
                return "\n".join(lines) + "\n"
    raise RuntimeError("Could not find DATA_SEGMENT_ALIGN anchor in default linker script")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--ld", required=True, help="Path to arm-vita-eabi-ld")
    ap.add_argument("--out", required=True, help="Output linker script path")
    ap.add_argument("--headroom", default="0x10000", help="Headroom in bytes (default: 0x10000)")
    args = ap.parse_args()

    headroom = int(args.headroom, 0)
    if headroom < 0x4000:
        raise SystemExit(f"headroom too small: {headroom}")

    proc = subprocess.run([args.ld, "--verbose"], capture_output=True, text=True, check=True)
    script = extract_default_script(proc.stdout)
    patched = inject_sce_headroom(script, headroom)

    out_path = Path(args.out)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    if not out_path.exists() or out_path.read_text(encoding="utf-8") != patched:
        out_path.write_text(patched, encoding="utf-8")
    return 0


if __name__ == "__main__":
    sys.exit(main())
