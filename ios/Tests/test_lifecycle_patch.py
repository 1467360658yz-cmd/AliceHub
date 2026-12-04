"""Validate the SDL pause boundary without requiring a running simulator."""
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
PATCH = ROOT / 'ios/patch-sdl-lifecycle.cmake'
RELATIVE = Path('src/video/uikit/SDL_uikitevents.m')


class LifecycleChecks(unittest.TestCase):
    def test_patch_and_idempotence_and_unknown_source(self):
        sources = list((ROOT / 'ios/build').glob('*/SDL2-prefix/src/SDL2/' + str(RELATIVE)))
        self.assertTrue(sources, 'Build native dependencies first')
        recipe = PATCH.read_text()
        old = re.search(r'set\(old \[=\[(.*?)\]=\]\)', recipe, re.S)[1]
        new = re.search(r'set\(new \[=\[(.*?)\]=\]\)', recipe, re.S)[1]
        original = sources[0].read_text().replace(new, old)
        with tempfile.TemporaryDirectory() as temporary:
            source = Path(temporary) / RELATIVE
            source.parent.mkdir(parents=True)

            def patch():
                return subprocess.run(['cmake', '-DSOURCE_DIR=' + temporary, '-P', str(PATCH)],
                                      capture_output=True, text=True)

            source.write_text(original)
            self.assertEqual(patch().returncode, 0)
            patched = source.read_text()
            self.assertIn(new, patched)
            self.assertEqual(patch().returncode, 0)
            self.assertEqual(source.read_text(), patched)
            for invalid in ('', 'unexpected SDL version'):
                source.write_text(invalid)
                result = patch()
                self.assertNotEqual(result.returncode, 0)
                self.assertIn('Unexpected SDL UIKit event pump source', result.stderr)
                self.assertEqual(source.read_text(), invalid)

    def test_waits_for_active_before_restoring_context(self):
        recipe = PATCH.read_text()
        new = re.search(r'set\(new \[=\[(.*?)\]=\]\)', recipe, re.S)[1]
        body = new.replace('UIApplication.sharedApplication.applicationState', 'state')
        body = body.replace('#if defined(SDL_VIDEO_OPENGL_ES) || defined(SDL_VIDEO_OPENGL_ES2)', '')
        code = r'''
#include <assert.h>
enum { UIApplicationStateActive, inactive, background, kCFRunLoopDefaultMode, TRUE };
static int state, pumps, restores;
static void CFRunLoopRunInMode(int mode, double delay, int once) {
    assert(mode == kCFRunLoopDefaultMode && delay == 0.05 && once == TRUE);
    assert(restores == 0);
    if (++pumps == 4) state = UIApplicationStateActive;
}
static void UIKit_GL_RestoreCurrentContext(void) {
    assert(state == UIApplicationStateActive); restores++;
}
static void pump(void) {
''' + body + r'''
}
int main(void) {
    pump(); assert(pumps == 0 && restores == 1);
    for (int start = inactive; start <= background; start++) {
        pumps = restores = 0; state = start;
        pump(); assert(pumps == 4 && restores == 1);
    }
}
'''
        with tempfile.TemporaryDirectory() as temporary:
            source, binary = Path(temporary) / 'pause.c', Path(temporary) / 'pause'
            source.write_text(code)
            subprocess.run(['cc', '-Wall', '-Wextra', '-Werror', str(source), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

    def test_finishes_gpu_and_flushes_saves_before_suspension(self):
        source = (ROOT / 'ios/EnginePlatform.m').read_text()
        start = source.index('object:native.windowScene queue:nil usingBlock:')
        body = source[source.index('{', start) + 1:source.index('}];', start)]
        code = r'''
#include <assert.h>
#include <stdbool.h>
static int context, step;
typedef int SDL_bool;
#define SDL_TRUE 1
static void (*background_hook)(SDL_bool);
static int hook_calls;
static void hook(SDL_bool paused) { assert(paused); hook_calls++; }
static int SDL_GL_GetCurrentContext(void) { return context; }
static void glFinish(void) { assert(step++ == 0); }
static void mixer_set_app_backgrounded(bool paused) { assert(paused); assert(step++ == context); }
static void savedata_flush_on_background(void) { assert(step++ == context + 1); }
static void resign(void) {
''' + body + r'''
}
int main(void) {
    resign(); assert(step == 2);
    context = 1; step = 0; resign(); assert(step == 3);
    background_hook = hook; context = 0; step = 0; resign();
    assert(step == 0 && hook_calls == 1);
}
'''
        with tempfile.TemporaryDirectory() as temporary:
            source, binary = Path(temporary) / 'resign.c', Path(temporary) / 'resign'
            source.write_text(code)
            subprocess.run(['cc', '-Wall', '-Wextra', '-Werror', str(source), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

    def test_audio_retry_hook_dispatch_and_xsystem35_background_resume(self):
        platform_src = (ROOT / 'ios/EnginePlatform.m').read_text()
        self.assertIn('void alicehub_ios_set_audio_retry_hook(void (*hook)(void))',
                      (ROOT / 'ios/EnginePlatform.h').read_text())
        self.assertIn('audio_retry_hook = NULL;', platform_src)
        self.assertIn('-Wl,-exported_symbol,_alicehub_ios_set_audio_retry_hook',
                      (ROOT / 'ios/CMakeLists.txt').read_text())

        def extract_block(text, marker):
            pos = text.index(marker)
            start = text.index('usingBlock:', pos)
            return text[text.index('{', start) + 1:text.index('}];', start)]

        interrupt_body = extract_block(platform_src, 'AVAudioSessionInterruptionNotification')
        interrupt_body = interrupt_body.replace(
            'NSNumber *type = notification.userInfo[AVAudioSessionInterruptionTypeKey];',
            'int type_val = notification_type;'
        ).replace(
            'type && type.unsignedIntegerValue == AVAudioSessionInterruptionTypeEnded',
            'type_val == AVAudioSessionInterruptionTypeEnded'
        )
        route_body = extract_block(platform_src, 'AVAudioSessionRouteChangeNotification')

        gfx_src = (ROOT / 'xsystem35/src/gfx_video.c').read_text()
        self.assertIn('alicehub_ios_set_audio_retry_hook(mixer_retry_audio_device);', gfx_src)
        self.assertIn('alicehub_ios_set_audio_retry_hook(NULL);', gfx_src)
        bg_func = re.search(
            r'static void ios_background_changed\(SDL_bool backgrounded\) \{.*?^\}',
            gfx_src, re.M | re.S
        ).group(0)

        code = r'''
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
typedef int SDL_bool;
#define SDL_TRUE 1
#define SDL_FALSE 0
#define AVAudioSessionInterruptionTypeBegan 1
#define AVAudioSessionInterruptionTypeEnded 0
static void (*background_hook)(SDL_bool);
static void (*audio_retry_hook)(void);
static int xsys4_retries, xsys35_retries, pause_calls, last_paused, flush_calls, sync_calls;
static int *gfx_renderer;
static void mixer_retry_audio_device(void) { xsys4_retries++; }
static void xsys35_mixer_retry_audio_device(void) { assert(!last_paused); xsys35_retries++; }
static void SDL_RenderFlush(void *r) { (void)r; flush_calls++; }
static void msgskip_syncFile(void) { sync_calls++; }
static void mixer_pause_all(bool paused) { pause_calls++; last_paused = paused ? 1 : 0; }
static void dummy_bg_hook(SDL_bool b) { (void)b; }

static void on_interrupt(int notification_type) {
''' + interrupt_body + r'''
}

static void on_route_change(void) {
    int notification = 0;
''' + route_body + r'''
}

#define mixer_retry_audio_device xsys35_mixer_retry_audio_device
''' + bg_func + r'''
#undef mixer_retry_audio_device

int main(void) {
    // 1. xsystem4 (neither hook set): interruption ended & route change retry xsystem4 mixer.
    on_interrupt(AVAudioSessionInterruptionTypeBegan);
    assert(xsys4_retries == 0 && xsys35_retries == 0);
    on_interrupt(AVAudioSessionInterruptionTypeEnded);
    on_route_change();
    assert(xsys4_retries == 2 && xsys35_retries == 0);

    // 2. xsystem35 (both hooks set): interruption ended, route change, and foreground resume retry xsystem35 mixer.
    background_hook = ios_background_changed;
    audio_retry_hook = xsys35_mixer_retry_audio_device;
    on_interrupt(AVAudioSessionInterruptionTypeEnded);
    on_route_change();
    assert(xsys4_retries == 2 && xsys35_retries == 2);
    ios_background_changed(SDL_TRUE);
    assert(flush_calls == 1 && sync_calls == 1 && pause_calls == 1 && last_paused == 1 && xsys35_retries == 2);
    ios_background_changed(SDL_FALSE);
    assert(pause_calls == 2 && last_paused == 0 && xsys35_retries == 3);

    // 3. system3 (background_hook set without audio_retry_hook): neither retry path runs.
    background_hook = dummy_bg_hook;
    audio_retry_hook = NULL;
    on_interrupt(AVAudioSessionInterruptionTypeEnded);
    on_route_change();
    assert(xsys4_retries == 2 && xsys35_retries == 3);
    return 0;
}
'''
        with tempfile.TemporaryDirectory() as temporary:
            source, binary = Path(temporary) / 'audio_retry.c', Path(temporary) / 'audio_retry'
            source.write_text(code)
            subprocess.run(['cc', '-Wall', '-Wextra', '-Werror', str(source), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True)


if __name__ == '__main__':
    unittest.main()
