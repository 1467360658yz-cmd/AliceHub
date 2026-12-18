#!/usr/bin/env python3
"""Assemble an ad-hoc-signed standalone .app from the static macOS build."""
from pathlib import Path
import plistlib
import shutil
import subprocess
import sys
from PIL import Image

root = Path(__file__).resolve().parents[2]
build = Path(sys.argv[1]).resolve()
app = build / 'AliceHub-engine-assets'
contents = app / 'Contents'
macos = contents / 'MacOS'
resources = contents / 'Resources'
macos.mkdir(parents=True, exist_ok=True)
resources.mkdir(parents=True, exist_ok=True)
hub_bin = build / 'hub/AliceHub'
has_hub = hub_bin.is_file()
binaries = [('xsystem4', 'xsystem4/xsystem4'),
            ('xsystem35', 'xsystem35/src/xsystem35'), ('system3', 'system3/system3')]
if has_hub:
    binaries.insert(0, ('AliceHub', 'hub/AliceHub'))
else:
    (macos / 'AliceHub').unlink(missing_ok=True)
    (contents / 'Info.plist').unlink(missing_ok=True)
    shutil.rmtree(contents / '_CodeSignature', ignore_errors=True)
for name, source in binaries:
    dest = macos / name
    shutil.copy2(build / source, dest)
    subprocess.run(['strip', '-x', str(dest)], check=True)
shutil.rmtree(resources / 'artwork', ignore_errors=True)
shutil.copytree(build / 'assets', resources,
                ignore=shutil.ignore_patterns('artwork', 'mincho.ttf'),
                dirs_exist_ok=True)
(resources / 'fonts' / 'mincho.ttf').unlink(missing_ok=True)
shutil.copytree(root / 'xsystem4/shaders', resources / 'xsystem4/shaders', dirs_exist_ok=True)
shutil.copytree(build / '_deps/system3_source-src/resources/mda', resources / 'system3/mda', dirs_exist_ok=True)
system3_fonts = resources / 'system3/fonts'
shutil.rmtree(system3_fonts, ignore_errors=True)
system3_fonts.mkdir(parents=True, exist_ok=True)
(system3_fonts / 'MTLc3m.ttf').symlink_to('../../fonts/MTLc3m.ttf')
shutil.copy2(root / 'LICENSE', resources / 'LICENSE')
(resources / 'support').mkdir(parents=True, exist_ok=True)
for license_file in (build / 'system3/licenses').iterdir():
    if license_file.is_file():
        shutil.copy2(license_file, resources / 'support' / (license_file.name + '.txt'))
iconset = build / 'AliceHub.iconset'
iconset.mkdir(exist_ok=True)
image = Image.open(root / 'project/app/src/main/res/mipmap-xxxhdpi/ic_launcher.png').convert('RGBA')
for size in (16, 32, 128, 256, 512):
    for scale in (1, 2):
        image.resize((size * scale, size * scale), Image.Resampling.LANCZOS).save(iconset / f'icon_{size}x{size}{"@2x" if scale == 2 else ""}.png')
subprocess.run(['iconutil', '-c', 'icns', str(iconset), '-o', str(resources / 'AliceHub.icns')], check=True)
if has_hub:
    info = dict(CFBundleName='AliceHub', CFBundleDisplayName='AliceHub',
                CFBundleExecutable='AliceHub', CFBundleIdentifier='io.github.tomorrowx6.alicehub.macos.experimental',
                CFBundlePackageType='APPL', CFBundleShortVersionString='0.1.1', CFBundleVersion='2',
                CFBundleDevelopmentRegion='en', CFBundleLocalizations=['en', 'zh-Hans', 'zh-Hant', 'ja'],
                CFBundleIconFile='AliceHub.icns', LSMinimumSystemVersion='13.0', NSHighResolutionCapable=True,
                NSHumanReadableCopyright='AliceHub contributors — GPL-2.0; experimental macOS port')
    with (contents / 'Info.plist').open('wb') as f:
        plistlib.dump(info, f)
# Sign helper executables before the main CFBundleExecutable ('AliceHub'):
# on x86_64 ld64 does not ad-hoc sign executables at link time, and signing the
# main bundle executable seals Contents/MacOS/* subcomponents.
for binary in sorted(macos.iterdir(), key=lambda p: (p.name == 'AliceHub', p.name)):
    subprocess.run(['codesign', '--force', '--sign', '-', str(binary)], check=True)
if has_hub:
    subprocess.run(['codesign', '--force', '--sign', '-', str(app)], check=True)
    subprocess.run(['codesign', '--verify', '--deep', '--strict', str(app)], check=True)
print(app)
