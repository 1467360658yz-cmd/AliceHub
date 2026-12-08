#!/usr/bin/env python3
from pathlib import Path
import subprocess,shutil,sys
root=Path(__file__).resolve().parents[2];dest=Path(sys.argv[1]).resolve()
files=set(subprocess.check_output(['git','-C',root,'ls-files','-z']).decode().split('\0'))
for folder in ['macos','cmake/macos']:
 files.update(str(p.relative_to(root)) for p in (root/folder).rglob('*') if p.is_file() and not {'xcuserdata','__pycache__'}.intersection(p.parts))
for rel in files:
 if rel and (root/rel).is_file():
  target=dest/rel;target.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(root/rel,target)
(dest/'UPSTREAM_COMMIT.txt').write_text(subprocess.check_output(['git','-C',root,'rev-parse','HEAD']).decode())
for directory in ['build-macos/AliceHub-engine-assets/Contents/Resources','build-macos-deps/stage/include']:
 shutil.copytree(root/directory,dest/directory,dirs_exist_ok=True)
for rel in ['build-macos/AliceHub-engine-assets/Contents/MacOS/'+n for n in ['system3','xsystem35','xsystem4']]+['build-macos-deps/stage/lib/'+n for n in ['libarchive.a','liblzma.a']]:
 target=dest/rel;target.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(root/rel,target)
print('Exported',dest)
