#!/usr/bin/env python3
"""Stage and replace on the destination volume, keeping rollback until registration succeeds."""
from pathlib import Path
import datetime, plistlib, shutil, subprocess, sys, uuid
source = Path(sys.argv[1]).resolve(strict=True)
destination = Path('/Applications/AliceHub.app')
info = plistlib.load((source/'Contents/Info.plist').open('rb'))
if info.get('CFBundleIdentifier') != 'io.github.alicehub.macos':
    raise SystemExit('Refusing to install a different application identifier.')
for row in subprocess.check_output(['ps', '-axo', 'args='], text=True).splitlines():
    if row.startswith(str(destination/'Contents/MacOS/AliceHub')):
        raise SystemExit('请先退出 /Applications/AliceHub.app，再执行更新。')
register = '/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister'
token = uuid.uuid4().hex
stage = destination.parent/('.AliceHub-update-'+token+'.noindex')
rollback = destination.parent/('.AliceHub-rollback-'+token+'.noindex')
installed = False
try:
    subprocess.run(['ditto', source, stage], check=True)
    subprocess.run(['codesign', '--verify', '--deep', '--strict', stage], check=True)
    if destination.exists():
        backup_root = Path.home()/'Library/Application Support/AliceHub/BuildBackups'
        backup_root.mkdir(parents=True, exist_ok=True)
        backup = backup_root/('AliceHub-'+datetime.datetime.now().strftime('%Y%m%d-%H%M%S')+'-'+token+'.noindex')
        try:
            subprocess.run(['ditto', destination, backup], check=True)
        except BaseException:
            shutil.rmtree(backup, ignore_errors=True)
            raise
        destination.rename(rollback)
    stage.rename(destination)
    installed = True
    subprocess.run([register, '-f', destination], check=True)
except BaseException:
    if installed: shutil.rmtree(destination)
    if rollback.exists(): rollback.rename(destination)
    raise
finally:
    shutil.rmtree(stage, ignore_errors=True)
shutil.rmtree(rollback, ignore_errors=True)
print('已更新 /Applications/AliceHub.app，版本 '+info['CFBundleShortVersionString'])
