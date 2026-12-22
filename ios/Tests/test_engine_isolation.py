"""Audit staged Mach-O engines after building both iOS SDKs."""
from pathlib import Path
from fnmatch import fnmatchcase
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[2]
EXPORTS = {
    'xsystem4': {'_xsystem4_main', '_alicehub_ios_prepare_window',
                 '_alicehub_ios_bind_drawable', '_alicehub_ios_set_background_hook',
                 '_alicehub_ios_set_audio_retry_hook', '_alicehub_ios_set_quit_hook'},
    'xsystem35': {'_xsystem35_main', '_xsystem35_modifier_live_state',
                  '_xsystem35_modifier_get_locks', '_xsystem35_modifier_set_locks',
                  '_xsystem35_modifier_apply_action',
                  '_xsystem35_set_gamepad_config_json',
                  '_xsystem35_clear_virtual_inputs', '_xsystem35_set_virtual_button',
                  '_xsystem35_set_virtual_dpad', '_xsystem35_set_virtual_stick',
                  '_xsystem35_save_screenshot',
                  '_xsystem35_set_game_speed', '_xsystem35_get_game_speed',
                  '_xsystem35_set_ctrl_skip', '_xsystem35_get_ctrl_skip',
                  '_xsystem35_set_audio_mixer', '_xsystem35_get_audio_mixer_json',
                  '_xsystem35_set_font_scale', '_xsystem35_get_font_scale',
                  '_xsystem35_set_letter_spacing', '_xsystem35_get_letter_spacing',
                  '_xsystem35_set_line_spacing', '_xsystem35_get_line_spacing',
                  '_xsystem35_set_overflow_guard', '_xsystem35_get_overflow_guard',
                  '_xsystem35_reload_upscaler'},

    'system3': {'_system3_main', '_alicehub_s3_current_game',
                '_alicehub_s3_live_state_json', '_alicehub_s3_set_game_locks',
                '_alicehub_s3_get_game_locks', '_alicehub_s3_apply_action',
                '_alicehub_s3_request_restart', '_alicehub_s3_save_screenshot'},
}
for engine, prefix in (('xsystem4', '_alicehub_xsystem4_'),
                       ('xsystem35', '_xsystem35_'), ('system3', '_alicehub_s3_')):
    EXPORTS[engine].update(prefix + symbol for symbol in (
        'set_ai_callback', 'set_ai_enabled', 'set_text_capture_enabled',
        'submit_ai_translation', 'poll_captured_text'))


class EngineIsolationChecks(unittest.TestCase):
    def test_exports_and_shared_dependencies(self):
        for sdk in ('iphonesimulator', 'iphoneos'):
            lib = ROOT / 'ios/build' / sdk / 'stage/lib'
            for engine, expected in EXPORTS.items():
                with self.subTest(sdk=sdk, engine=engine):
                    obj = lib / (engine + '_engine.o')
                    self.assertTrue(obj.is_file(), 'Build native libraries first')
                    output = subprocess.check_output(['nm', '-gU', str(obj)], text=True)
                    actual = {line.split()[-1] for line in output.splitlines()}
                    allowed = expected.copy()
                    if engine == 'xsystem4':
                        allowed.update({'_alicehub_ios_set_gamepad_callbacks',
                                        '_alicehub_ios_gamepad_command', '_alicehub_ios_gamepad_frame'})
                        allowed.update((ROOT / 'ios/engine-exports.txt').read_text().splitlines())
                    self.assertTrue(expected <= actual)
                    self.assertTrue(all(any(fnmatchcase(symbol, pattern) for pattern in allowed)
                                        for symbol in actual), actual - allowed)
                    undefined = subprocess.check_output(['nm', '-u', str(obj)], text=True)
                    self.assertIn('_SDL_Init', undefined)
                    self.assertIn('_FT_Init_FreeType', undefined)
                    self.assertNotIn('_sys_exit\n', undefined)
                    if engine == 'xsystem35':
                        self.assertIn('_Mix_OpenAudioDevice', undefined)
                    archive = lib / ('lib' + engine + '_engine.a')
                    members = subprocess.check_output(['ar', '-t', str(archive)], text=True)
                    objects = [name for name in members.splitlines()
                               if not name.startswith('__.SYMDEF')]
                    self.assertEqual(objects, [obj.name])


if __name__ == '__main__':
    unittest.main()
