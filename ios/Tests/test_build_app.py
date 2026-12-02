"""Exercise the app driver with native/Xcode fixtures, including existing archives."""
from pathlib import Path
import os
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class BuildAppChecks(unittest.TestCase):
    def test_native_is_rebuilt_with_or_without_staging(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary) / 'ios'
            root.mkdir()
            shutil.copyfile(ROOT / 'ios/build-app.sh', root / 'build-app.sh')
            calls = root / 'calls'
            native = root / 'build-native.sh'
            native.write_text('#!/bin/bash\nset -eu\necho "native:$1" >> "$CALLS"\n'
                              'mkdir -p "$(dirname "$0")/build/$1/stage/lib"\n'
                              'touch "$(dirname "$0")/build/$1/stage/lib/libxsystem4.a"\n'
                              'ft="$(dirname "$0")/build/$1/stage/include/freetype2/freetype/config"\n'
                              'mkdir -p "$ft"\ntouch "$ft/ftoption.h"\n'
                              'mkdir -p "$(dirname "$0")/build/$1/stage/share/system3/mda"\n'
                              'touch "$(dirname "$0")/build/$1/stage/share/system3/mda/AMUS.DAT"\n'
                              'mkdir -p "$(dirname "$0")/build/$1/stage/share/system3/fonts"\n'
                              'touch "$(dirname "$0")/build/$1/stage/share/system3/fonts/MTLc3m.ttf"\n'
                              'mkdir -p "$(dirname "$0")/build/$1/stage/share/system3/licenses"\n'
                              'touch "$(dirname "$0")/build/$1/stage/share/system3/licenses/system3-sdl2"\n')
            native.chmod(0o755)
            collect = root.parent / 'collect-licenses.sh'
            collect.write_text('#!/bin/bash\nset -eu\ntest -d "$1/stage/lib"\n'
                               'mkdir -p "$2"\ntouch "$2/xsystem4"\n')
            collect.chmod(0o755)
            for name in ('xcodegen', 'xcodebuild', 'ditto', 'xcrun'):
                tool = root / name
                if name == 'ditto':
                    tool.write_text('#!/bin/bash\ncp -R "$@"\n')
                elif name == 'xcrun':
                    tool.write_text('#!/bin/bash\necho "xcrun:$*" >> "$CALLS"\n')
                else:
                    args = 'printf "%s\\n" "$@" > "$CALLS.args"\n' if name == 'xcodebuild' else ''
                    tool.write_text('#!/bin/bash\necho "' + name + '" >> "$CALLS"\n' + args)
                tool.chmod(0o755)
            subprocess.run(['git', 'init', '-q', str(root)], check=True)
            subprocess.run(['git', '-C', str(root), '-c', 'user.name=Fixture', '-c',
                            'user.email=fixture@example.invalid', 'commit', '-q',
                            '--allow-empty', '-m', 'fixture'], check=True)
            sha = subprocess.check_output(['git', '-C', str(root), 'rev-parse', 'HEAD'], text=True).strip()
            env = dict(os.environ, PATH=str(root) + os.pathsep + os.environ['PATH'], CALLS=str(calls))
            for _ in range(2):
                subprocess.run(['bash', str(root / 'build-app.sh'), 'sim'], env=env, check=True)
            self.assertEqual(calls.read_text().splitlines(),
                             ['native:iphonesimulator', 'xcodegen', 'xcodebuild'] * 2)
            self.assertIn('ALICEHUB_GIT_COMMIT=' + sha, Path(str(calls) + '.args').read_text().splitlines())
            self.assertTrue((root / 'build/system3/mda/AMUS.DAT').is_file())
            self.assertFalse((root / 'build/system3/fonts').exists())
            self.assertFalse((root / 'build/system3/licenses').exists())
            self.assertTrue((root / 'build/licenses/xsystem4').is_file())
            product = root / 'build/app-iphoneos/Build/Products/Release-iphoneos/AliceHub.app'
            product.mkdir(parents=True)
            (product / 'AliceHub').write_text('binary')
            subprocess.run(['bash', str(root / 'build-app.sh'), 'ipa'], env=env, check=True,
                           capture_output=True, text=True)
            self.assertEqual(calls.read_text().splitlines()[-4:-1], ['native:iphoneos', 'xcodegen', 'xcodebuild'])
            self.assertIn('xcrun:strip -x ', calls.read_text().splitlines()[-1])
            self.assertTrue((root / 'build/AliceHub.ipa').is_file())
            before = calls.read_text()
            invalid = subprocess.run(['bash', str(root / 'build-app.sh'), 'invalid'], env=env,
                                     capture_output=True, text=True)
            self.assertEqual(invalid.returncode, 2)
            self.assertIn('Usage:', invalid.stderr)
            self.assertEqual(calls.read_text(), before)


if __name__ == '__main__':
    unittest.main()
