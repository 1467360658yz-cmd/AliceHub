#!/usr/bin/env python3
"""Reject distributable Mach-O files that depend on host or unresolved libraries."""
import subprocess
import sys

def check(binary):
    output = subprocess.check_output(["otool", "-L", binary], text=True)
    dependencies = [line.strip().split(" (", 1)[0] for line in output.splitlines()[1:] if line.strip()]
    if not dependencies:
        raise ValueError(f"No Mach-O dependencies found: {binary}")
    unexpected = [path for path in dependencies if not path.startswith(("/usr/lib/", "/System/Library/"))]
    if unexpected:
        raise ValueError(f"Non-system dependencies in {binary}: {unexpected}")

if __name__ == "__main__":
    if len(sys.argv) < 2:
        raise SystemExit("Usage: check-system-libraries.py <binary> [...]")
    for binary in sys.argv[1:]:
        check(binary)
