#!/usr/bin/env python3
from pathlib import Path
import os
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[3]
build = Path(sys.argv[1]).resolve()
app = build / 'AliceHub-engine-assets'
def run(args, **kwargs):
    result = subprocess.run(list(map(str, args)), capture_output=True, text=True, timeout=60, **kwargs)
    if result.returncode:
        raise RuntimeError(result.stdout + result.stderr)
    return result.stdout + result.stderr
print(run([build/'alicehub_gl_smoke', *sorted((root/'xsystem4/shaders').rglob('*.glsl'))]))
with tempfile.TemporaryDirectory(prefix='alicehub-check-') as scratch:
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', ALICEHUB_DATA_DIR=scratch)
    result = run([app/'Contents/MacOS/xsystem35', '-M0', '-renderer', 'software', '-texthook', 'print',
                  '-ttfont_gothic', root/'xsystem35/fonts/MTLc3m.ttf',
                  '-ttfont_mincho', root/'xsystem35/fonts/mincho.ttf', '-savedir', scratch],
                 cwd=root/'xsystem35/test', env=env)
    print(result)
    assert '261 tests passed' in result and '0 tests failed' in result
print(run([app/'Contents/MacOS/xsystem4', '--version']))
print(run([app/'Contents/MacOS/system3', '-version']))
print(run(['codesign', '--verify', '--deep', '--strict', app]))
expected_arch = os.environ.get('ALICEHUB_MAC_ARCH', '').strip() or run(['lipo', '-archs', app/'Contents/MacOS/xsystem4']).strip()
assert expected_arch in ('arm64', 'x86_64'), expected_arch
for binary in (app/'Contents/MacOS').iterdir():
    assert run(['lipo', '-archs', binary]).strip() == expected_arch
    for line in run(['otool', '-L', binary]).splitlines()[1:]:
        dep = line.strip().split(' (', 1)[0]
        assert dep.startswith(('/usr/lib/', '/System/Library/')), (binary.name, dep)
print(f'PASS: signatures, {expected_arch} architecture, system-only dynamic dependencies')
