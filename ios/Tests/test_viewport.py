"""Compile the runtime viewport functions against SDL/GL fixtures, without UIKit."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


def function(path, signature):
    source = (ROOT / path).read_text()
    start = source.index(signature)
    brace = source.index('{', start)
    depth, end = 1, brace + 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[start:end]


class ViewportChecks(unittest.TestCase):
    def test_window_info_failure(self):
        code = r'''
#include <assert.h>
#include <setjmp.h>
typedef void SDL_Window;
typedef struct { int version, subsystem; } SDL_SysWMinfo;
#define SDL_SYSWM_UIKIT 1
#define SDL_VERSION(version) (*(version) = 2)
#define ERROR(...) longjmp(failure, 1)
static jmp_buf failure;
static int available = 1, subsystem = SDL_SYSWM_UIKIT;
static int SDL_GetWindowWMInfo(SDL_Window *window, SDL_SysWMinfo *info) {
    (void)window; assert(info->version == 2);
    info->subsystem = subsystem; return available;
}
''' + function('ios/EnginePlatform.m', 'static SDL_SysWMinfo window_info(') + r'''
int main(void) {
    assert(window_info(0).subsystem == SDL_SYSWM_UIKIT);
    available = 0;
    if (setjmp(failure) == 0) { window_info(0); assert(0); }
    available = 1; subsystem = 99;
    if (setjmp(failure) == 0) { window_info(0); assert(0); }
}
'''
        self.compile_and_run(code)

    def test_points_pixels_framebuffer_and_invalid_sizes(self):
        code = r'''
#include <assert.h>
#define ALICEHUB_IOS
#define GL_FRAMEBUFFER 1
#define GL_RENDERBUFFER 2
typedef void SDL_Window;
typedef struct { int x, y, w, h; } SDL_Rect;
typedef struct { struct { struct { int framebuffer, colorbuffer; } uikit; } info; } SDL_SysWMinfo;
static SDL_SysWMinfo window_info(SDL_Window *window) {
    (void)window;
    return (SDL_SysWMinfo){ .info.uikit = { 7, 9 } };
}
static struct { SDL_Window *window; int w, h; SDL_Rect viewport; } sdl = {
    .w = 1280, .h = 720
};
static int points_w, points_h, pixels_w, pixels_h, calls;
static SDL_Rect actual;
static void SDL_GetWindowSize(SDL_Window *window, int *w, int *h) {
    (void)window; *w = points_w; *h = points_h;
}
static void SDL_GL_GetDrawableSize(SDL_Window *window, int *w, int *h) {
    (void)window; *w = pixels_w; *h = pixels_h;
}
static void glBindFramebuffer(int target, int name) {
    assert(target == GL_FRAMEBUFFER && name == 7);
}
static void glBindRenderbuffer(int target, int name) {
    assert(target == GL_RENDERBUFFER && name == 9);
}
static void glViewport(int x, int y, int w, int h) {
    actual = (SDL_Rect){ x, y, w, h }; calls++;
}
''' + function('xsystem4/src/video.c', 'void gfx_update_screen_scale(') + '\n' + function(
            'ios/EnginePlatform.m', 'void alicehub_ios_bind_drawable(') + r'''
int main(void) {
    for (int scale = 1; scale <= 3; scale++) {
        points_w = 1280; points_h = 720;
        pixels_w = points_w * scale; pixels_h = points_h * scale;
        gfx_update_screen_scale();
        assert(sdl.viewport.x == 0 && sdl.viewport.y == 0);
        assert(sdl.viewport.w == 1280 && sdl.viewport.h == 720);
        alicehub_ios_bind_drawable(NULL, &sdl.viewport);
        assert(actual.x == 0 && actual.y == 0);
        assert(actual.w == pixels_w && actual.h == pixels_h);
    }
    points_w = 874; points_h = 402; pixels_w = 2622; pixels_h = 1206;
    gfx_update_screen_scale();
    assert(sdl.viewport.x == 80 && sdl.viewport.y == 0);
    assert(sdl.viewport.w == 714 && sdl.viewport.h == 402);
    alicehub_ios_bind_drawable(NULL, &sdl.viewport);
    assert(actual.x == 240 && actual.y == 0 && actual.w == 2142 && actual.h == 1206);
    points_w = 720; points_h = 1280; pixels_w = 1440; pixels_h = 2560;
    gfx_update_screen_scale();
    assert(sdl.viewport.x == 0 && sdl.viewport.y == 437);
    assert(sdl.viewport.w == 720 && sdl.viewport.h == 405);
    alicehub_ios_bind_drawable(NULL, &sdl.viewport);
    assert(actual.x == 0 && actual.y == 874 && actual.w == 1440 && actual.h == 810);
    int previous_calls = calls;
    points_w = 0;
    gfx_update_screen_scale();
    alicehub_ios_bind_drawable(NULL, &sdl.viewport);
    assert(calls == previous_calls && sdl.viewport.h == 405);
    points_w = 720; points_h = 0;
    gfx_update_screen_scale();
    alicehub_ios_bind_drawable(NULL, &sdl.viewport);
    assert(calls == previous_calls && sdl.viewport.h == 405);
    points_h = 1280; sdl.w = 0;
    gfx_update_screen_scale();
    assert(sdl.viewport.h == 405);
    sdl.w = 1280; sdl.h = 0;
    gfx_update_screen_scale();
    assert(sdl.viewport.h == 405);
    /* Orientation mismatch defense-in-depth (e.g. stale portrait window size with landscape drawable) */
    sdl.w = 1024; sdl.h = 768;
    points_w = 390; points_h = 844; pixels_w = 2532; pixels_h = 1170;
    gfx_update_screen_scale();
    assert(sdl.viewport.x == 0 && sdl.viewport.y == 276 && sdl.viewport.w == 390 && sdl.viewport.h == 292);
    alicehub_ios_bind_drawable(NULL, &sdl.viewport);
    assert(actual.x == 485 && actual.y == 0 && actual.w == 1562 && actual.h == 1170);
    /* Reverse mismatch: landscape points with portrait drawable */
    sdl.w = 1280; sdl.h = 720;
    points_w = 844; points_h = 390; pixels_w = 1170; pixels_h = 2532;
    gfx_update_screen_scale();
    alicehub_ios_bind_drawable(NULL, &sdl.viewport);
    assert(actual.x == 0 && actual.y == 937 && actual.w == 1170 && actual.h == 658);
    /* Zero drawable size must not call glViewport */
    previous_calls = calls;
    pixels_w = 0;
    alicehub_ios_bind_drawable(NULL, &sdl.viewport);
    assert(calls == previous_calls);
}
'''
        self.compile_and_run(code)

    def test_uikit_resize_patch_apply_idempotent_and_strict(self):
        patch_script = ROOT / 'ios/patch-sdl-uikit-resize.cmake'
        video_rel = Path('src/video/SDL_video.c')
        uikit_rel = Path('src/video/uikit/SDL_uikitwindow.m')
        video_orig = (
            '                /* Generate a mode change event here */\n'
            '                if (resized) {\n'
            '                    if (SDL_strcmp(_this->name, "Android") != 0 && SDL_strcmp(_this->name, "windows") != 0) {\n'
            '                        SDL_SendWindowEvent(other, SDL_WINDOWEVENT_RESIZED,\n'
            '                                            fullscreen_mode.w, fullscreen_mode.h);\n'
            '                    }\n'
            '                }\n'
        )
        uikit_orig = (
            '    if (!UIKit_IsSystemVersionAtLeast(9.0)) {\n        self.frame = self.screen.bounds;\n    }\n'
            '    viewcontroller.view.frame = UIKit_ComputeViewFrame(window, data.uiwindow.screen);\n'
            '#ifdef SDL_IPHONE_KEYBOARD\n'
            '    [viewcontroller updateKeyboard];\n'
            '#endif\n'
            '\n'
            '    [viewcontroller.view setNeedsLayout];\n'
            '    [viewcontroller.view layoutIfNeeded];\n'
            '}\n'
        )
        with tempfile.TemporaryDirectory() as temporary:
            video_path = Path(temporary) / video_rel
            uikit_path = Path(temporary) / uikit_rel
            video_path.parent.mkdir(parents=True)
            uikit_path.parent.mkdir(parents=True)

            def run_patch():
                return subprocess.run(
                    ['cmake', '-DSOURCE_DIR=' + temporary, '-P', str(patch_script)],
                    capture_output=True, text=True,
                )

            video_path.write_text(video_orig)
            uikit_path.write_text(uikit_orig)
            modes = uikit_path.with_name('SDL_uikitmodes.m')
            modes.write_text('            CFRelease(SDL_GetDisplayDriverData(i));\n            SDL_DelVideoDisplay(i);')
            controller = uikit_path.with_name('SDL_uikitviewcontroller.m')
            controller.write_text("""- (void)viewDidLayoutSubviews
{
    const CGSize size = self.view.bounds.size;
    int w = (int) size.width;
    int h = (int) size.height;

    SDL_SendWindowEvent(window, SDL_WINDOWEVENT_RESIZED, w, h);
}

- (void)viewWillTransitionToSize:(CGSize)size withTransitionCoordinator:(id<UIViewControllerTransitionCoordinator>)coordinator
{
    [super viewWillTransitionToSize:size withTransitionCoordinator:coordinator];
    rotatingOrientation = YES;
    [coordinator animateAlongsideTransition:^(id<UIViewControllerTransitionCoordinatorContext> context) {}
                                 completion:^(id<UIViewControllerTransitionCoordinatorContext> context) {
        self->rotatingOrientation = NO;
    }];
}

    BOOL shouldStartTextInput = NO;

    if (!SDL_IsTextInputActive() && !hidingKeyboard && !rotatingOrientation) {
        shouldStartTextInput = YES;
    }
    if (shouldStartTextInput) {
        SDL_StartTextInput();
    }""")
            first = run_patch()
            self.assertEqual(first.returncode, 0, first.stderr)
            self.assertIn('SDL_GetDisplay(i)->driverdata = NULL;', modes.read_text())
            self.assertNotIn("SDL_StartTextInput();", controller.read_text())
            controller_patched = controller.read_text()
            self.assertIn('if (rotatingOrientation && uiwindow &&', controller_patched)
            self.assertIn('self.view.frame = bounds;', controller_patched)
            self.assertIn('(int)bounds.size.width, (int)bounds.size.height);', controller_patched)
            video_patched = video_path.read_text()
            uikit_patched = uikit_path.read_text()
            self.assertIn('SDL_strcmp(_this->name, "uikit") != 0', video_patched)
            self.assertIn('SDL_SendWindowEvent(window, SDL_WINDOWEVENT_RESIZED, w, h);', uikit_patched)

            expected = controller.read_text()
            guard = '!SDL_IsTextInputActive() || !textField.isFirstResponder'
            self.assertIn(guard, expected)
            controller.write_text(expected.replace(guard, '!keyboardVisible || !textField.isFirstResponder'))
            migrated = run_patch()
            self.assertEqual(migrated.returncode, 0, migrated.stderr)
            self.assertEqual(controller.read_text(), expected)

            second = run_patch()
            self.assertEqual(second.returncode, 0, second.stderr)
            self.assertEqual(controller.read_text(), expected)
            self.assertEqual(video_path.read_text(), video_patched)
            self.assertEqual(uikit_path.read_text(), uikit_patched)

            video_path.write_text('unexpected video source')
            uikit_path.write_text(uikit_orig)
            bad_video = run_patch()
            self.assertNotEqual(bad_video.returncode, 0)
            self.assertIn('Unexpected SDL video fullscreen resize source', bad_video.stderr)

            video_path.write_text(video_orig)
            uikit_path.write_text('unexpected uikit source')
            bad_uikit = run_patch()
            self.assertNotEqual(bad_uikit.returncode, 0)
            self.assertIn('Unexpected SDL scene window frame source', bad_uikit.stderr)

    def compile_and_run(self, code):
        with tempfile.TemporaryDirectory() as temporary:
            source, binary = Path(temporary) / 'viewport.c', Path(temporary) / 'viewport'
            source.write_text(code)
            subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-include',
                            'stddef.h', str(source), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True)


if __name__ == '__main__':
    unittest.main()
