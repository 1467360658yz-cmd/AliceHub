#!/usr/bin/env python3
"""Generate the Xcode project from the reviewable XcodeGen specification."""
from pathlib import Path
import os, shutil, subprocess
root = Path(__file__).resolve().parents[1]
tool = os.environ.get('XCODEGEN') or shutil.which('xcodegen')
if not tool:
    raise SystemExit('Install XcodeGen 2.49.0, or set XCODEGEN to its executable; see macos/README.md.')
subprocess.run([tool, 'generate', '--spec', str(root/'project.yml'), '--project', str(root)], check=True)
