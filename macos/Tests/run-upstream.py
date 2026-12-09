#!/usr/bin/env python3
"""Run upstream local HTTP download/MOD fixtures against bundled archive libs."""
from pathlib import Path
import sys
root=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(root/'ios/Tests'))
(root/"build-macos-native/checks").mkdir(parents=True, exist_ok=True)

for name in sys.argv[1:] or ['test_online_games.py','test_mods.py']:
 p=root/'ios/Tests'/name
 if name == 'test_mods.py':
  check=(root/'ios/Tests/ModChecks.swift').read_text().replace('precondition(try ', 'throwingCheck(try ')
  check=check.replace('try write(amsOnlyDir.appendingPathComponent("Rance10.ain"), "ain")','try write(amsOnlyDir, "Rance10.ain", "ain")').replace('try write(amsOnlyDir.appendingPathComponent("Rance10AmsIcons.afa"), "afa")','try write(amsOnlyDir, "Rance10AmsIcons.afa", "afa")')
  start=check.index('        // Concurrent segmented Range')
  check=check[:start]+'        let segmentInstaller = ModInstaller()\n'+check[start:].replace('installer.downloadVerifiedFile', 'segmentInstaller.downloadVerifiedFile')
  check += '\nprivate func throwingCheck(_ value: Bool) { precondition(value) }\n'
  (root/'build-macos-native/checks/ModChecks.swift').write_text(check)
 source=p.read_text().replace('pathlib.Path(subprocess.check_output(["brew", "--prefix", "libarchive"], text=True).strip())','ROOT / "build-macos-deps/stage"')
 if name == 'test_mods.py':
  source=source.replace('sources = [', 'subprocess.run(["xcrun", "clang", "-I" + str(ARCHIVE / "include"), "-c", str(ROOT / "ios/App/ArchiveExtract.c"), "-o", str(work / "extract.o")], check=True)\n    sources = ["ios/App/ArchiveExtractor.swift", "ios/App/Iso9660Extractor.swift", "ios/App/GameLibrary.swift", "ios/App/LocalGameImport.swift", "ios/App/LocalImportCleanup.swift", "ios/App/GameDisplayScale.swift", "ios/App/GamepadProfile.swift", "ios/App/HubToolFiles.swift", ')
  source=source.replace('str(ROOT / "ios/App/ArchiveBridge.h")','str(ROOT / "macos/App/MacBridge.h")').replace('str(work / "bridge.o"), "-L"','str(work / "bridge.o"), str(work / "extract.o"), "-L"')
 source=source.replace('ios/Tests/ModChecks.swift' ,'build-macos-native/checks/ModChecks.swift')
 source=source.replace('"-larchive",','"-larchive", "-llzma", "-lz",')
 print('RUN',name,flush=True)
 exec(compile(source,str(p),'exec'),{'__file__':str(p),'__name__':'__main__'})
