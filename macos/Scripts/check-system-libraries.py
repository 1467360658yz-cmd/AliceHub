#!/usr/bin/env python3
"""Reject distributable Mach-O files that depend on host or unresolved libraries."""
import subprocess
import sys

DISALLOWED_SYSTEM_LIBRARIES = {
    # Added in macOS 15.4 / Xcode 16.3 SDK; breaks launch on macOS 13-15.3 (including Intel Macs).
    "/usr/lib/libhvf.dylib",
}

def check(binary):
    output = subprocess.check_output(["otool", "-L", binary], text=True)
    dependencies = [line.strip().split(" (", 1)[0] for line in output.splitlines()[1:] if line.strip()]
    if not dependencies:
        raise ValueError(f"No Mach-O dependencies found: {binary}")
    unexpected = [
        path for path in dependencies
        if not path.startswith(("/usr/lib/", "/System/Library/"))
        or path in DISALLOWED_SYSTEM_LIBRARIES
    ]
    if unexpected:
        raise ValueError(f"Unexpected or incompatible dynamic dependencies in {binary}: {unexpected}")

if __name__ == "__main__":
    if len(sys.argv) < 2:
        raise SystemExit("Usage: check-system-libraries.py <binary> [...]")
    for binary in sys.argv[1:]:
        check(binary)
