#!/usr/bin/env python3
"""Check reproducibility, required adapter markers and package dependency validation."""
from pathlib import Path
import importlib.util,subprocess,sys,unittest,re,plistlib
from unittest.mock import patch
root=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(root/'macos/Scripts'))
from checked_replace import replace_required
spec=importlib.util.spec_from_file_location('dependencies',root/'macos/Scripts/check-system-libraries.py')
deps=importlib.util.module_from_spec(spec);spec.loader.exec_module(deps)
class AdapterChecks(unittest.TestCase):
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
    def test_generation_is_reproducible(self):
        def snapshot():return {p.name:p.read_bytes() for p in (root/'macos/Shared').glob('*.swift')}
        before=snapshot();subprocess.run([sys.executable,str(root/'macos/Scripts/port-pages.py')],check=True)
        self.assertEqual(before,snapshot())
    def test_packaging_accepts_only_system_dependencies(self):
        for path in ['/opt/homebrew/lib/libarchive.dylib','@rpath/libarchive.dylib','/usr/lib/libhvf.dylib']:
            with patch.object(deps.subprocess,'check_output',return_value='binary:\n\t'+path+' (compatibility version 1)\n'):
                with self.assertRaises(ValueError):deps.check('binary')
        with patch.object(deps.subprocess,'check_output',return_value='binary:\n\t/usr/lib/libSystem.B.dylib (compatibility version 1)\n'):deps.check('binary')
if __name__=='__main__':unittest.main()
