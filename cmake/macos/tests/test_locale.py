#!/usr/bin/env python3
"""Run after building alicehub_locale_probe. AppleLanguages overrides are process-local."""
from pathlib import Path
import os
import subprocess
import sys
exe = Path(sys.argv[1]).resolve() / 'alicehub_locale_probe'
for languages, expected in [('(zh-Hans, en)', 2), ('(zh-Hant, en)', 2), ('(ja, en)', 1),
                            ('(en, zh-Hans)', 0), ('(fr, zh-Hant, en)', 2)]:
    result = subprocess.run([str(exe), '-AppleLanguages', languages],
                            env=dict(os.environ, LC_ALL='C', LANG='en_US.UTF-8'),
                            capture_output=True, text=True, timeout=10, check=True)
    assert result.stdout.strip() == str(expected), (languages, result.stdout)
    print('PASS', languages, expected)
