"""Exercise the shared System 1–3.9 upscaler through SDL2 software rendering."""

import os
from pathlib import Path
import shlex
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[3]
HARNESS = r"""
#include <assert.h>
#include <string.h>
#include "sdl_upscaler.h"

enum { SIZE = 8, OUTPUT = 2 * SIZE };
typedef Uint32 Frame[OUTPUT * OUTPUT];

static void capture(SdlUpscaler *filter, SDL_Renderer *renderer, SDL_Texture *native,
                    SDL_Surface *source, Frame frame)
{
    SDL_Texture *texture = sdl_upscaler_texture(filter, renderer, native, source, NULL);
    assert(texture && SDL_RenderCopy(renderer, texture, NULL, NULL) == 0);
    assert(SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_XRGB8888,
                               frame, OUTPUT * sizeof(Uint32)) == 0);
}

static Uint32 rgb(const Frame frame, int x, int y)
{
    return frame[y * OUTPUT + x] & 0xffffff;
}

int main(void)
{
    assert(SDL_Init(SDL_INIT_VIDEO) == 0);
    SDL_Surface *target = SDL_CreateRGBSurfaceWithFormat(0, OUTPUT, OUTPUT, 32, SDL_PIXELFORMAT_XRGB8888);
    SDL_Surface *source = SDL_CreateRGBSurfaceWithFormat(0, SIZE, SIZE, 32, SDL_PIXELFORMAT_XRGB8888);
    SDL_Surface *indexed = SDL_CreateRGBSurfaceWithFormat(0, SIZE, SIZE, 8, SDL_PIXELFORMAT_INDEX8);
    assert(target && source && indexed);
    SDL_Renderer *renderer = SDL_CreateSoftwareRenderer(target);
    assert(renderer && SDL_RenderSetLogicalSize(renderer, SIZE, SIZE) == 0);
    SDL_Texture *native = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_XRGB8888,
                                           SDL_TEXTUREACCESS_STREAMING, SIZE, SIZE);
    assert(native);
    SdlUpscaler filter = {0};
    Frame nearest, smooth, updated, rebuilt;
    const SDL_Rect right = {SIZE / 2, 0, SIZE / 2, SIZE};
    const SDL_Color palette[] = {{31, 57, 101, 255}, {209, 181, 123, 255}};
    assert(SDL_SetPaletteColors(indexed->format->palette, palette, 0, 2) == 0);
    assert(SDL_FillRect(indexed, NULL, 0) == 0 && SDL_FillRect(indexed, &right, 1) == 0);

    assert(SDL_setenv("ALICEHUB_UPSCALER", "default", 1) == 0);
    sdl_upscaler_reset(&filter, native);
    assert(sdl_upscaler_texture(&filter, renderer, native, source, NULL) == native);

    const char *modes[] = {"lanczos", "cas", "anime4k"};
    for (unsigned mode = 0; mode < sizeof(modes) / sizeof(modes[0]); mode++) {
        SDL_setenv("ALICEHUB_UPSCALER_STRENGTH", "", 1);
        SDL_setenv("ALICEHUB_UPSCALER_DEBLUR", "", 1);
        SDL_setenv("ALICEHUB_UPSCALER_ANTI_RING", "", 1);
        SDL_setenv("ALICEHUB_UPSCALER_MIN_SCALE", "", 1);
        assert(SDL_FillRect(source, NULL, 0x202020) == 0);
        assert(SDL_FillRect(source, &right, 0xe0e0e0) == 0);
        assert(SDL_UpdateTexture(native, NULL, source->pixels, source->pitch) == 0);

        assert(SDL_setenv("ALICEHUB_UPSCALER", "nearest", 1) == 0);
        sdl_upscaler_reset(&filter, native);
        SDL_ScaleMode scale;
        assert(SDL_GetTextureScaleMode(native, &scale) == 0 && scale == SDL_ScaleModeNearest);
        capture(&filter, renderer, native, source, nearest);
        assert(rgb(nearest, SIZE - 1, 3) == 0x202020 && rgb(nearest, SIZE, 3) == 0xe0e0e0);

        assert(SDL_setenv("ALICEHUB_UPSCALER", modes[mode], 1) == 0);
        sdl_upscaler_reset(&filter, native);
        SDL_Rect crop = {1, 2, 5, 4};
        SDL_Texture *enhanced = sdl_upscaler_texture(&filter, renderer, native, source, &crop);
        assert(enhanced && enhanced != native);
        assert(crop.x == 2 && crop.y == 4 && crop.w == 10 && crop.h == 8);
        int w, h;
        assert(SDL_QueryTexture(enhanced, NULL, NULL, &w, &h) == 0 && w == OUTPUT && h == OUTPUT);
        capture(&filter, renderer, native, source, smooth);
        Uint32 low = rgb(smooth, SIZE - 1, 3), high = rgb(smooth, SIZE, 3);
        assert(0x202020 < low && low < high && high < 0xe0e0e0);

        const SDL_Rect patch = {2, 2, 2, 2};
        assert(SDL_FillRect(source, &patch, 0xbe5427) == 0);
        sdl_upscaler_dirty(&filter, &patch);
        capture(&filter, renderer, native, source, updated);
        assert(memcmp(smooth, updated, sizeof(updated)) != 0);
        assert(rgb(smooth, OUTPUT - 1, OUTPUT - 1) == rgb(updated, OUTPUT - 1, OUTPUT - 1));
        sdl_upscaler_reset(&filter, native);
        capture(&filter, renderer, native, source, rebuilt);
        assert(memcmp(updated, rebuilt, sizeof(rebuilt)) == 0);

        sdl_upscaler_reset(&filter, native);
        capture(&filter, renderer, native, indexed, rebuilt);
        assert(rgb(rebuilt, 0, 0) == 0x1f3965 && rgb(rebuilt, OUTPUT - 1, 0) == 0xd1b57b);
        assert(SDL_FillRect(indexed, &patch, 1) == 0);
        sdl_upscaler_dirty(&filter, &patch);
        capture(&filter, renderer, native, indexed, updated);
        assert(memcmp(updated, rebuilt, sizeof(rebuilt)) != 0);
        sdl_upscaler_reset(&filter, native);
        capture(&filter, renderer, native, indexed, rebuilt);
        assert(memcmp(updated, rebuilt, sizeof(rebuilt)) == 0);
        assert(SDL_FillRect(indexed, &patch, 0) == 0);

        assert(SDL_RenderSetLogicalSize(renderer, OUTPUT, OUTPUT) == 0);
        crop = (SDL_Rect){1, 2, 5, 4};
        assert(sdl_upscaler_texture(&filter, renderer, native, source, &crop) == native);
        assert(crop.x == 1 && crop.y == 2 && crop.w == 5 && crop.h == 4);
        assert(SDL_RenderSetLogicalSize(renderer, SIZE, SIZE) == 0);
    }

    // Exercise custom detailed parameters (strength, deblur, anti-ringing, min-scale threshold).
    assert(SDL_FillRect(source, NULL, 0x202020) == 0);
    assert(SDL_FillRect(source, &right, 0xe0e0e0) == 0);
    assert(SDL_setenv("ALICEHUB_UPSCALER", "anime4k", 1) == 0);
    assert(SDL_setenv("ALICEHUB_UPSCALER_STRENGTH", "150", 1) == 0);
    assert(SDL_setenv("ALICEHUB_UPSCALER_DEBLUR", "60", 1) == 0);
    assert(SDL_setenv("ALICEHUB_UPSCALER_ANTI_RING", "0", 1) == 0);
    assert(SDL_setenv("ALICEHUB_UPSCALER_MIN_SCALE", "200", 1) == 0);
    sdl_upscaler_reset(&filter, native);
    assert(filter.strength == 150 && filter.deblur == 60 && !filter.anti_ring && filter.min_scale_pct == 200);
    // At 2.0x logical scale, min_scale=200 (<= 2.0x) bypasses upscaling.
    assert(sdl_upscaler_texture(&filter, renderer, native, source, NULL) == native);
    assert(SDL_setenv("ALICEHUB_UPSCALER_MIN_SCALE", "150", 1) == 0);
    sdl_upscaler_reset(&filter, native);
    assert(sdl_upscaler_texture(&filter, renderer, native, source, NULL) != native);

    sdl_upscaler_reset(&filter, NULL);
    SDL_DestroyTexture(native);
    SDL_DestroyRenderer(renderer);
    SDL_FreeSurface(indexed);
    SDL_FreeSurface(source);
    SDL_FreeSurface(target);
    SDL_Quit();
    return 0;
}
"""


class SdlUpscalerTests(unittest.TestCase):
    def test_filters_dirty_redraw_and_indexed_source(self):
        cmake = ROOT / "cmake"
        flags = shlex.split(subprocess.check_output(
            ["pkg-config", "--cflags", "--libs", "sdl2"], text=True))
        with tempfile.TemporaryDirectory() as directory:
            fixture = Path(directory) / "fixture.c"
            executable = Path(directory) / "fixture"
            fixture.write_text(HARNESS, encoding="utf-8")
            subprocess.run(
                ["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", f"-I{cmake}",
                 str(fixture), str(cmake / "sdl_upscaler.c"), *flags, "-lm", "-o", str(executable)],
                check=True,
            )
            subprocess.run([str(executable)], env={**os.environ, "SDL_VIDEODRIVER": "dummy"}, check=True)


if __name__ == "__main__":
    unittest.main()
