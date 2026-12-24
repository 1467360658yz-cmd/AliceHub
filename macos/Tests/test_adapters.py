#!/usr/bin/env python3
"""Check reproducibility, required adapter markers and package dependency validation."""
from pathlib import Path
import importlib.util,json,subprocess,sys,unittest,re,plistlib,tempfile
from unittest.mock import patch
root=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(root/'macos/Scripts'))
from checked_replace import replace_required
spec=importlib.util.spec_from_file_location('dependencies',root/'macos/Scripts/check-system-libraries.py')
deps=importlib.util.module_from_spec(spec);spec.loader.exec_module(deps)
class AdapterChecks(unittest.TestCase):
    def test_xcode_target_includes_swift_sources(self):
        mac = root / 'macos'
        sources = json.loads((mac / 'project.yml').read_text())['targets']['AliceHub']['sources']
        expected = set()
        for item in sources:
            path = mac / (item if isinstance(item, str) else item['path'])
            if path.suffix == '.swift':
                expected.add(path.name)
            elif path.is_dir():
                expected.update(p.name for p in path.glob('*.swift'))
        project = (mac / 'AliceHub.xcodeproj/project.pbxproj').read_text()
        phase = project.split('/* Begin PBXSourcesBuildPhase section */')[1].split('/* End PBXSourcesBuildPhase section */')[0]
        actual = set(re.findall(r'/\* (\S+\.swift) in Sources \*/', phase))
        self.assertFalse(expected - actual, sorted(expected - actual))

    def test_native_language_tables_cover_call_sites(self):
        keys=set()
        for directory in ['App','Shared']:
            for source in (root/'macos'/directory).glob('*.swift'):
                keys.update(re.findall(r'mac(?:Localized|Text)\("([^"\n]*)"',source.read_text()))
        for language in ['en','ja','zh-Hans','zh-Hant']:
            table=root/'macos/Resources'/(language+'.lproj')/'MacOS.strings'
            values=plistlib.loads(subprocess.check_output(['plutil','-convert','xml1','-o','-',str(table)]))
            self.assertFalse(keys-values.keys(), (language,keys-values.keys()))
    def test_missing_or_duplicate_marker_fails(self):
        for source in ['unrelated', 'marker marker']:
            with self.assertRaises(ValueError):replace_required(source,'marker','replacement')
    @unittest.skipUnless(sys.platform == "darwin", "requires AppKit")
    def test_artwork_queue_cancels_only_unobserved_rows(self):
        store = (root / "macos/Shared/GameArtwork.swift").read_text().split("struct GameArtwork: View {")[0]
        checks = (root / "macos/Tests/ArtworkChecks.swift").read_text()
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / "ArtworkStore.swift"
            source.write_text(store + checks)
            binary = Path(tmp) / "ArtworkChecks"
            subprocess.run(["xcrun", "swiftc", "-parse-as-library", str(source),
                            str(root / "ios/App/GameExecutableIcon.swift"), "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True, timeout=20)

    def test_generation_is_reproducible(self):
        def snapshot():return {p.name:p.read_bytes() for p in (root/'macos/Shared').glob('*.swift')}
        before=snapshot();subprocess.run([sys.executable,str(root/'macos/Scripts/port-pages.py')],check=True)
        self.assertEqual(before,snapshot())
    def test_packaging_accepts_only_system_dependencies(self):
        for path in ['/opt/homebrew/lib/libarchive.dylib','@rpath/libarchive.dylib','/usr/lib/libhvf.dylib']:
            with patch.object(deps.subprocess,'check_output',return_value='binary:\n\t'+path+' (compatibility version 1)\n'):
                with self.assertRaises(ValueError):deps.check('binary')
        with patch.object(deps.subprocess,'check_output',return_value='binary:\n\t/usr/lib/libSystem.B.dylib (compatibility version 1)\n'):deps.check('binary')
    def test_game_detail_encoding_row_label_value_order(self):
        for rel in ('ios/App/GameDetailView.swift','macos/Shared/GameDetailView.swift'):
            src=(root/rel).read_text(encoding='utf-8')
            start=src.index('private func textEncodingPicker')
            end=src.index('private func upscalingActionRow',start)
            body=src[start:end]
            label='Label("文字编码", systemImage: "globe")'
            value='Text(localized(library.textEncoding(for: game).labelKey))'
            self.assertIn(label,body,rel)
            self.assertIn(value,body,rel)
            self.assertLess(body.index(label),body.index(value),rel)
            self.assertNotIn('Label(localized(library.textEncoding(for: game).labelKey), systemImage: "globe")',body,rel)

if __name__=='__main__':unittest.main()
