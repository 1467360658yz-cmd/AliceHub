#!/usr/bin/env python3
"""Install/update a single canonical AliceHub app without touching game data."""
from pathlib import Path
import datetime, plistlib, subprocess, sys, uuid
source = Path(sys.argv[1]).resolve(strict=True)
destination = Path('/Applications/AliceHub.app')
identifier = 'io.github.tomorrowx6.alicehub.macos.native'
info = plistlib.load((source/'Contents/Info.plist').open('rb'))
if info.get('CFBundleIdentifier') != identifier:
    raise SystemExit('Refusing to install a different application identifier.')
for row in subprocess.check_output(['ps', '-axo', 'args='], text=True).splitlines():
    if row.startswith(str(destination/'Contents/MacOS/AliceHub')):
        raise SystemExit('請先退出 /Applications/AliceHub.app，再重新執行更新。')
register = '/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister'
stage = destination.parent/('.AliceHub-update-'+uuid.uuid4().hex+'.noindex')
subprocess.run(['ditto', source, stage], check=True)
subprocess.run(['codesign', '--verify', '--deep', '--strict', stage], check=True)
backup = None
if destination.exists():
    backup_root = Path.home()/'Library/Application Support/AliceHub/BuildBackups'
    backup_root.mkdir(parents=True, exist_ok=True)
    backup = backup_root/('AliceHub-'+datetime.datetime.now().strftime('%Y%m%d-%H%M%S')+'-'+uuid.uuid4().hex[:6]+'.noindex')
    subprocess.run([register, '-u', destination], capture_output=True)
    destination.rename(backup)
try:
    stage.rename(destination)
except BaseException:
    if backup is not None and not destination.exists(): backup.rename(destination)
    raise
subprocess.run([register, '-f', destination], check=True)
print('已更新 /Applications/AliceHub.app，版本 '+info['CFBundleShortVersionString'])
