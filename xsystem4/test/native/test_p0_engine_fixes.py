#!/usr/bin/env python3
"""Targeted native C & source-invariant regression tests for Batch 2 P0 engine
and Switch/PS Vita runtime fixes."""

import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
import wave
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[3]
XS4 = REPO_ROOT / "xsystem4"
XS35 = REPO_ROOT / "xsystem35"
LIBSYS4_SRC = XS4 / "subprojects/libsys4/src"
LIBSYS4_INC = XS4 / "subprojects/libsys4/include"
SWITCH_DIR = REPO_ROOT / "cmake/switch"
SWITCH_HUB = SWITCH_DIR / "hub"
VITA_DIR = REPO_ROOT / "cmake/vita"
SYS3_DIR = REPO_ROOT / "cmake/system3"


def pkg_flags(pkg: str) -> list[str]:
    out = subprocess.check_output(["pkg-config", "--cflags", "--libs", pkg], text=True)
    return out.split()


def pkg_cflags(pkg: str) -> list[str]:
    out = subprocess.check_output(["pkg-config", "--cflags", pkg], text=True)
    return out.split()


def write_constant_wav(path: Path, sample_val: float, frames: int = 8192) -> None:
    s16 = max(-32767, min(32767, int(round(sample_val * 32767.0))))
    data = struct.pack("<hh", s16, s16) * frames
    with wave.open(str(path), "wb") as wf:
        wf.setnchannels(2)
        wf.setsampwidth(2)
        wf.setframerate(44100)
        wf.writeframes(data)


def compile_and_run_c(
    tmp: Path,
    name: str,
    src: str,
    extra_sources: list[Path] | None = None,
    extra_flags: list[str] | None = None,
    args: list[str] | None = None,
    env: dict[str, str] | None = None,
) -> str:
    cc = shutil.which("cc") or shutil.which("gcc")
    assert cc, "C compiler required"
    c_path = tmp / f"{name}.c"
    exe_path = tmp / name
    c_path.write_text(src, encoding="utf-8")
    cmd = [
        cc,
        "-std=gnu11",
        "-O2",
        "-Wall",
        "-Wextra",
        "-Werror=implicit-function-declaration",
        "-Wno-unused-parameter",
        "-Wno-unused-function",
        "-Wno-sign-compare",
        str(c_path),
        *[str(p) for p in (extra_sources or [])],
        *(extra_flags or []),
        "-o",
        str(exe_path),
    ]
    res = subprocess.run(cmd, capture_output=True, text=True)
    if res.returncode != 0:
        raise AssertionError(f"Compile failed for {name}:\nCMD: {' '.join(cmd)}\nSTDERR:\n{res.stderr}")
    run_env = os.environ.copy()
    if env:
        run_env.update(env)
    run = subprocess.run([str(exe_path), *(args or [])], capture_output=True, text=True, env=run_env)
    if run.returncode != 0:
        raise AssertionError(
            f"Run failed for {name} (rc={run.returncode}):\nSTDOUT:\n{run.stdout}\nSTDERR:\n{run.stderr}"
        )
    return run.stdout


class TestP0EngineFixes(unittest.TestCase):
    def test_1_vita_font_optarg_xstrdup_and_draw_shaders(self) -> None:
        """Items 1 & 2: PS Vita xstrdup guards on font CLI flags + box_blur / glyph_batch vita_tex_size."""
        sys4_src = (XS4 / "src/system4.c").read_text(encoding="utf-8")
        for var in ("font_mincho", "font_gothic", "font_fnl"):
            m = re.search(rf"if\s*\(\s*{var}\s*\)\s*\{{.*?\n\t\}}", sys4_src, re.S)
            self.assertIsNotNone(m, f"Missing if ({var}) block in system4.c")
            block = m.group(0)
            self.assertIn("defined(ALICEHUB_VITA)", block, f"if ({var}) must include defined(ALICEHUB_VITA)")
            self.assertIn(f"xstrdup({var})", block, f"if ({var}) must xstrdup({var}) on Vita")

        draw_src = (XS4 / "src/draw.c").read_text(encoding="utf-8")
        m_blur = re.search(r"static void load_box_blur_shader\(void\)\s*\{.*?\n\}", draw_src, re.S)
        self.assertIsNotNone(m_blur)
        blur_body = m_blur.group(0)
        self.assertIn("#ifdef __vita__", blur_body)
        self.assertIn('box_blur_shader.s.vita_tex_size = glGetUniformLocation(program, "vita_tex_size");', blur_body)
        self.assertIn("box_blur_shader.s.vita_dst_size = -1;", blur_body)

        self.assertIn("glyph_batch.tex_w = tex->w;", draw_src)
        self.assertIn("glyph_batch.tex_h = tex->h;", draw_src)
        self.assertIn("GLfloat tw = (GLfloat)(glyph_batch.tex_w > 0 ? glyph_batch.tex_w : GLYPH_ATLAS_SIZE);", draw_src)
        self.assertIn("GLfloat th = (GLfloat)(glyph_batch.tex_h > 0 ? glyph_batch.tex_h : GLYPH_ATLAS_SIZE);", draw_src)

    def test_3_vita_glsl_translator_and_tex_cache_real_c(self) -> None:
        """Item 3: Compile real vita_glsl.c with -D__vita__ and test bone index 23-byte match,
        line-scoped frag_color parsing, multi-unit glActiveTexture cache, and linear-probe delete."""
        vita_gl_h = (XS4 / "include/gfx/vita_gl.h").read_text(encoding="utf-8")
        self.assertIn("void vita_glActiveTexture(GLenum texture);", vita_gl_h)
        self.assertIn("#define glActiveTexture vita_glActiveTexture", vita_gl_h)

        with tempfile.TemporaryDirectory() as tmp:
            t = Path(tmp)
            inc = t / "inc"
            (inc / "psp2/io").mkdir(parents=True)
            (inc / "vitaGL.h").write_text(
                r"""
#pragma once
#include <stdint.h>
typedef unsigned int GLenum;
typedef unsigned char GLboolean;
typedef int GLint;
typedef int GLsizei;
typedef unsigned int GLuint;
typedef float GLfloat;
#define GL_TRUE 1
#define GL_FALSE 0
#define GL_RGBA 0x1908
#define GL_TEXTURE_2D 0x0DE1
#define GL_TEXTURE0 0x84C0
#define GL_TEXTURE1 0x84C1
#define GL_TEXTURE2 0x84C2
#define GL_TEXTURE_MAG_FILTER 0x2800
#define GL_TEXTURE_MIN_FILTER 0x2801
#define GL_TEXTURE_WRAP_S 0x2802
#define GL_TEXTURE_WRAP_T 0x2803
#define GL_NEAREST 0x2600
#define GL_LINEAR 0x2601
#define GL_REPEAT 0x2901
#define GL_CLAMP_TO_EDGE 0x812F
#define VGL_MODE_POSTPONED 1
void glActiveTexture(GLenum texture);
void glBindTexture(GLenum target, GLuint texture);
void glTexParameteri(GLenum target, GLenum pname, GLint param);
void glDeleteTextures(GLsizei n, const GLuint *textures);
void vglUseCachedMem(GLboolean use);
void vglSetSemanticBindingMode(int mode);
void vglSetShaderCachePath(const char *path);
""",
                encoding="utf-8",
            )
            (inc / "psp2/io/stat.h").write_text(
                r"""
#pragma once
typedef struct { int st_mode; } SceIoStat;
static inline int sceIoGetstat(const char *p, SceIoStat *st) { (void)p; (void)st; return -1; }
static inline int sceIoMkdir(const char *p, int m) { (void)p; (void)m; return 0; }
""",
                encoding="utf-8",
            )

            mock_vgl = t / "mock_vgl.c"
            mock_vgl.write_text(
                r"""
#include "vitaGL.h"
GLenum g_last_active_tex = 0;
void glActiveTexture(GLenum texture) { g_last_active_tex = texture; }
void glBindTexture(GLenum target, GLuint texture) { (void)target; (void)texture; }
void glTexParameteri(GLenum target, GLenum pname, GLint param) { (void)target; (void)pname; (void)param; }
void glDeleteTextures(GLsizei n, const GLuint *textures) { (void)n; (void)textures; }
void vglUseCachedMem(GLboolean use) { (void)use; }
void vglSetSemanticBindingMode(int mode) { (void)mode; }
void vglSetShaderCachePath(const char *path) { (void)path; }
""",
                encoding="utf-8",
            )

            harness = r"""
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gfx/vita_gl.h"

extern GLenum g_last_active_tex;

int main(void) {
    /* 1. 23-byte "ivec4 vertex_bone_index" check with boundary guard */
    {
        const char *vs =
            "#version 300 es\n"
            "in ivec4 vertex_bone_index;\n"
            "in ivec4 vertex_bone_index_extra;\n"
            "void main() { gl_Position = vec4(0.0); }\n";
        char *out = vita_glsl_translate("vs", 0x8B31u, NULL, vs);
        assert(out != NULL);
        assert(strstr(out, "attribute vec4 vertex_bone_index;") != NULL);
        /* Must NOT rewrite a longer identifier sharing the 23-byte prefix */
        assert(strstr(out, "attribute vec4 vertex_bone_index_extra;") == NULL);
        free(out);
    }

    /* 2. Line-scoped frag_color detection in multi-line fragment shader */
    {
        const char *fs =
            "#version 300 es\n"
            "precision mediump float;\n"
            "out vec4 custom_aux;\n"
            "out vec4 frag_color;\n"
            "void main() {\n"
            "    frag_color = vec4(1.0);\n"
            "}\n";
        char *out = vita_glsl_translate("fs1", 0x8B30u, NULL, fs);
        assert(out != NULL);
        /* Earlier out declaration MUST NOT be swallowed because frag_color appears on a later line */
        assert(strstr(out, "varying vec4 custom_aux;") != NULL);
        /* frag_color declaration mapped to gl_FragColor via macro */
        assert(strstr(out, "out vec4 frag_color;") == NULL);
        assert(strstr(out, "#define frag_color gl_FragColor") != NULL);
        free(out);
    }

    /* 3. Trailing line comment mentioning frag_color must NOT drop an unrelated out decl */
    {
        const char *fs =
            "#version 300 es\n"
            "precision mediump float;\n"
            "out vec4 aux_only; // not frag_color\n"
            "void main() { gl_FragColor = vec4(0.5); }\n";
        char *out = vita_glsl_translate("fs2", 0x8B30u, NULL, fs);
        assert(out != NULL);
        assert(strstr(out, "varying vec4 aux_only;") != NULL);
        assert(strstr(out, "#define frag_color gl_FragColor") == NULL);
        free(out);
    }

    /* 4. Multi-texture unit isolation via vita_glActiveTexture */
    {
        glActiveTexture(GL_TEXTURE0);
        assert(g_last_active_tex == GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, 10);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);

        glActiveTexture(GL_TEXTURE1);
        assert(g_last_active_tex == GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, 20);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);

        GLint val = 0;
        glActiveTexture(GL_TEXTURE0);
        glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, &val);
        assert(val == GL_NEAREST);

        glActiveTexture(GL_TEXTURE1);
        glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, &val);
        assert(val == GL_LINEAR);

        /* Delete texture 10: unit 0 cleared, unit 1 unaffected */
        GLuint del10 = 10;
        glDeleteTextures(1, &del10);
        glActiveTexture(GL_TEXTURE0);
        glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, &val);
        assert(val == GL_LINEAR); /* default since unbound */
        glActiveTexture(GL_TEXTURE1);
        glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, &val);
        assert(val == GL_LINEAR);
    }

    /* 5. Linear probing duplicate prevention after delete (hash collisions mod 2048) */
    {
        GLuint id1 = 100, id2 = 100 + 2048, id3 = 100 + 4096;
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, id1);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glBindTexture(GL_TEXTURE_2D, id2);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glBindTexture(GL_TEXTURE_2D, id3);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);

        /* Delete id1 (creates free slot at probe 0 before id2 & id3) */
        glDeleteTextures(1, &id1);

        /* Mutate id3: must update existing slot 2, NOT create duplicate at slot 0 */
        glBindTexture(GL_TEXTURE_2D, id3);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);

        GLint wrap = 0, filt = 0;
        glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, &wrap);
        glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, &filt);
        assert(wrap == GL_CLAMP_TO_EDGE);
        assert(filt == GL_NEAREST);

        /* Now delete id3 once — if a duplicate existed, the stale duplicate would remain! */
        glDeleteTextures(1, &id3);
        glBindTexture(GL_TEXTURE_2D, id3);
        glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, &filt);
        assert(filt == GL_LINEAR); /* must be gone (default), NOT GL_NEAREST */

        /* id2 must still retain its cached value */
        glBindTexture(GL_TEXTURE_2D, id2);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, &filt);
        assert(filt == GL_NEAREST);
    }

    printf("VITA_GLSL_AND_CACHE_OK\n");
    return 0;
}
"""
            out = compile_and_run_c(
                t,
                "test_vita_glsl",
                harness,
                extra_sources=[XS4 / "src/vita_glsl.c", mock_vgl],
                extra_flags=["-D__vita__", f"-I{inc}", f"-I{XS4 / 'include'}"],
            )
            self.assertIn("VITA_GLSL_AND_CACHE_OK", out)

    def test_4_xsystem4_mixer_unclamped_softclip_and_set_name_real_c(self) -> None:
        """Item 4: sts_mixer_mix_audio_unclamped preserves >1.0f peaks into mixer_soft_clip(),
        and mixer_set_name() locks audio, reclassifies role, and refreshes mixer_has_voice_channel."""
        with tempfile.TemporaryDirectory() as tmp:
            t = Path(tmp)
            wav_loud = t / "loud_065.wav"
            write_constant_wav(wav_loud, 0.65)

            harness = r"""
#define _GNU_SOURCE
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL.h>
#include <sndfile.h>

#include "system4.h"
#include "system4/archive.h"
#include "system4/file.h"
#include "system4/string.h"
#include "system4/utfsjis.h"
#include "asset_manager.h"
#include "audio.h"
#include "mixer.h"
#include "xsystem4.h"

struct config config;
struct ain *ain;
bool game_rance10, game_dohnadohna, game_evenicle2, game_rance03, game_ixseal;
bool game_okusama, game_haharanman, game_night_remaster, game_tsumamigui3_jun, game_tsumamigui3_ntr;
bool game_escalayer_reboot, game_tsumamigui3, game_maman;

static int g_lock_depth = 0;
static int g_lock_calls = 0;

int SDL_InitSubSystem(Uint32 flags) { (void)flags; return 0; }
SDL_AudioDeviceID SDL_OpenAudioDevice(const char *dev, int cap, const SDL_AudioSpec *want,
                                      SDL_AudioSpec *have, int allowed) {
    (void)dev; (void)cap; (void)allowed;
    if (have) *have = *want;
    return 2;
}
void SDL_PauseAudioDevice(SDL_AudioDeviceID dev, int pause) { (void)dev; (void)pause; }
void SDL_CloseAudioDevice(SDL_AudioDeviceID dev) { (void)dev; }
void SDL_LockAudioDevice(SDL_AudioDeviceID dev) { (void)dev; g_lock_depth++; g_lock_calls++; }
void SDL_UnlockAudioDevice(SDL_AudioDeviceID dev) { (void)dev; assert(g_lock_depth > 0); g_lock_depth--; }
const char *SDL_GetError(void) { return ""; }
Uint32 SDL_GetTicks(void) { return 0; }

bool asset_exists(enum asset_type t, int no) { (void)t; (void)no; return false; }
struct archive_data *asset_get(enum asset_type t, int no) { (void)t; (void)no; return NULL; }
void bgi_read(const char *path) { (void)path; }
struct bgi *bgi_get(int no) { (void)no; return NULL; }
void wai_load(const char *path) { (void)path; }
struct wai *wai_get(int no) { (void)no; return NULL; }
const char *display_utf0(const char *s) { return s ? s : ""; }
const char *display_sjis0(const char *s) { return s ? s : ""; }

#include "audio_mixer.c"

static float measure_level(void) {
    float buf[CHUNK_SIZE * 2];
    for (int pass = 0; pass < 4; pass++) {
        memset(buf, 0, sizeof(buf));
        audio_callback(NULL, (Uint8 *)buf, (int)sizeof(buf));
    }
    double sum = 0.0;
    for (int i = 0; i < CHUNK_SIZE * 2; i++) {
        assert(isfinite(buf[i]));
        assert(buf[i] <= 1.0f && buf[i] >= -1.0f);
        sum += fabs((double)buf[i]);
    }
    return (float)(sum / (CHUNK_SIZE * 2));
}

int main(int argc, char **argv) {
    assert(argc == 2);

    /* 1. Direct sts_mixer_mix_audio vs sts_mixer_mix_audio_unclamped check */
    {
        sts_mixer_t mx;
        sts_mixer_init(&mx, 44100, STS_MIXER_SAMPLE_FORMAT_FLOAT);
        float data[16];
        for (int i = 0; i < 16; i++) data[i] = 0.8f;
        sts_mixer_sample_t s = {
            .frequency = 44100,
            .audio_format = STS_MIXER_SAMPLE_FORMAT_FLOAT,
            .length = 16,
            .data = data,
        };
        sts_mixer_play_sample(&mx, &s, 2.0f, 1.0f, -1.0f);
        float clamped[16] = {0};
        sts_mixer_mix_audio(&mx, clamped, 8);
        assert(fabsf(clamped[0] - 1.0f) < 1e-5f);
        sts_mixer_stop_sample(&mx, &s);

        sts_mixer_play_sample(&mx, &s, 2.0f, 1.0f, -1.0f);
        float unclamped[16] = {0};
        sts_mixer_mix_audio_unclamped(&mx, unclamped, 8);
        assert(fabsf(unclamped[0] - 1.6f) < 1e-5f);
    }

    /* 2. End-to-end 4-bus mixer >100% boost reaches mixer_soft_clip (tanhf) without pre-hard-clip */
    {
        config.default_volume = 100;
        const char *names[] = { "Master", "BGM", "SE" };
        config.mixer_nr_channels = 3;
        config.mixer_channels = xcalloc(3, sizeof(char *));
        config.mixer_volumes = xcalloc(3, sizeof(int));
        for (int i = 0; i < 3; i++) {
            config.mixer_channels[i] = strdup(names[i]);
            config.mixer_volumes[i] = 100;
        }
        mixer_init();

        struct mixer_user_state st;
        mixer_get_user_volumes(&st);
        assert(!st.has_voice);

        /* mixer_set_name must lock audio, update name, reclassify role, and refresh has_voice */
        int before_locks = g_lock_calls;
        assert(mixer_set_name(2, "Voice") == 1);
        assert(g_lock_calls > before_locks);
        assert(g_lock_depth == 0);
        assert(mixers[2].user_role == MIXER_ROLE_VOICE);
        mixer_get_user_volumes(&st);
        assert(st.has_voice);

        /* Rename back to SE -> has_voice clears */
        assert(mixer_set_name(2, "SE") == 1);
        assert(mixers[2].user_role == MIXER_ROLE_SE);
        mixer_get_user_volumes(&st);
        assert(!st.has_voice);

        /* Play 0.65f on BGM (index 1) at 100% vs 200% with Master=100%:
         * At 100%: 0.65f -> tanhf(0.65) = ~0.5717 (or <= 0.65 if soft_clip activates above threshold).
         * At 200%: 0.65f * 2.0 = 1.30f -> MUST NOT hard-clip at 1.0f inside master->mixer!
         * With unclamped mixing into mixer_soft_clip:
         *   if master->mixer had hard-clipped at 1.0f, output would be <= mixer_soft_clip(1.0f).
         *   unclamped 1.30f gives mixer_soft_clip(1.30f) > mixer_soft_clip(1.0f)! */
        struct channel *ch = channel_open_file(argv[1]);
        assert(ch != NULL);
        assert(channel_set_group(ch, 1));
        channel_set_loop_count(ch, 0);
        assert(channel_play(ch));

        mixer_set_user_volumes(100, 100, 100, 100, 0);
        float lvl_100 = measure_level();

        mixer_set_user_volumes(100, 200, 100, 100, 0);
        float lvl_200 = measure_level();

        float expected_clipped_100 = mixer_soft_clip(1.0f);
        float expected_unclamped_130 = mixer_soft_clip(1.30f);
        assert(lvl_200 > lvl_100 + 0.30f);
        assert(lvl_200 > expected_clipped_100 + 0.015f);
        assert(fabsf(lvl_200 - expected_unclamped_130) < 0.005f);

        channel_close(ch);
    }

    printf("XS4_MIXER_P0_OK\n");
    return 0;
}
"""
            out = compile_and_run_c(
                t,
                "test_xs4_mixer_p0",
                harness,
                extra_sources=[
                    LIBSYS4_SRC / "file.c",
                    LIBSYS4_SRC / "string.c",
                    LIBSYS4_SRC / "system.c",
                    LIBSYS4_SRC / "utfsjis.c",
                ],
                extra_flags=[
                    f"-I{XS4 / 'include'}",
                    f"-I{XS4 / 'src'}",
                    f"-I{LIBSYS4_INC}",
                    *pkg_flags("sdl2"),
                    *pkg_flags("sndfile"),
                    "-lm",
                    "-lpthread",
                ],
                args=[str(wav_loud)],
            )
            self.assertIn("XS4_MIXER_P0_OK", out)

    def test_5_xsystem35_sdl2mixer_boost_and_midi_real_c(self) -> None:
        """Item 5: Compile real xsystem35/src/mixer.sdl2mixer.c with mock SDL2_mixer
        and verify S16LSB/S16MSB/F32LSB/F32MSB >100% soft-clipped boost, MIX_CHANNEL_POST
        music boost + PCM compensation, re-registration on play, and midi.tsf.c 300% clamp."""
        midi_src = (XS35 / "src/midi.tsf.c").read_text(encoding="utf-8")
        self.assertIn("clamp_balance_pct(prv.volval[BGM_VOLVAL_CH])", midi_src)
        self.assertIn("midi_soft_clip", midi_src)
        self.assertIn("tanhf", midi_src)

        with tempfile.TemporaryDirectory() as tmp:
            t = Path(tmp)
            inc = t / "inc"
            inc.mkdir()

            (inc / "config.h").write_text(
                r"""
#pragma once
#define ENABLE_SDL 1
#define HAVE_SDL2_MIXER 1
""",
                encoding="utf-8",
            )
            (inc / "SDL_mixer.h").write_text(
                r"""
#pragma once
#include <SDL.h>
#define SDL_MIXER_MAJOR_VERSION 2
#define SDL_MIXER_MINOR_VERSION 6
#define SDL_MIXER_PATCHLEVEL 0
#define SDL_MIXER_VERSION_ATLEAST(X, Y, Z) \
    ((SDL_MIXER_MAJOR_VERSION > (X)) || \
     (SDL_MIXER_MAJOR_VERSION == (X) && SDL_MIXER_MINOR_VERSION > (Y)) || \
     (SDL_MIXER_MAJOR_VERSION == (X) && SDL_MIXER_MINOR_VERSION == (Y) && SDL_MIXER_PATCHLEVEL >= (Z)))
#define MIX_MAX_VOLUME 128
#define MIX_CHANNEL_POST -2
#define MIX_INIT_OGG 1
#define MIX_INIT_MP3 2
#define MIX_INIT_MID 4
typedef enum { MUS_MID = 1 } Mix_MusicType;
typedef struct { uint8_t *abuf; uint32_t alen; uint8_t volume; int allocated; } Mix_Chunk;
typedef struct { int dummy; } Mix_Music;
typedef void (*Mix_EffectFunc_t)(int chan, void *stream, int len, void *udata);
typedef void (*Mix_EffectDone_t)(int chan, void *udata);

int Mix_Init(int flags);
void Mix_Quit(void);
int Mix_OpenAudio(int freq, Uint16 fmt, int ch, int chunksize);
int Mix_OpenAudioDevice(int freq, Uint16 fmt, int ch, int chunksize, const char *dev, int allowed);
void Mix_CloseAudio(void);
int Mix_QuerySpec(int *freq, Uint16 *fmt, int *ch);
int Mix_AllocateChannels(int numchans);
int Mix_Volume(int channel, int volume);
int Mix_VolumeMusic(int volume);
int Mix_RegisterEffect(int chan, Mix_EffectFunc_t f, Mix_EffectDone_t d, void *arg);
int Mix_UnregisterEffect(int channel, Mix_EffectFunc_t f);
int Mix_PlayChannel(int channel, Mix_Chunk *chunk, int loops);
int Mix_PlayChannelTimed(int channel, Mix_Chunk *chunk, int loops, int ticks);
int Mix_FadeInChannel(int channel, Mix_Chunk *chunk, int loops, int ms);
int Mix_HaltChannel(int channel);
int Mix_FadeOutChannel(int which, int ms);
void Mix_Pause(int channel);
void Mix_Resume(int channel);
int Mix_Playing(int channel);
Mix_Chunk *Mix_LoadWAV_RW(SDL_RWops *src, int freesrc);
Mix_Chunk *Mix_QuickLoad_RAW(Uint8 *mem, Uint32 len);
void Mix_FreeChunk(Mix_Chunk *chunk);
Mix_Music *Mix_LoadMUS_RW(SDL_RWops *src, int freesrc);
Mix_Music *Mix_LoadMUSType_RW(SDL_RWops *src, Mix_MusicType type, int freesrc);
Mix_Music *Mix_LoadMUS(const char *file);
void Mix_FreeMusic(Mix_Music *music);
int Mix_PlayMusic(Mix_Music *music, int loops);
int Mix_FadeInMusic(Mix_Music *music, int loops, int ms);
int Mix_HaltMusic(void);
int Mix_FadeOutMusic(int ms);
void Mix_PauseMusic(void);
void Mix_ResumeMusic(void);
int Mix_PlayingMusic(void);
int Mix_PausedMusic(void);
int Mix_SetMusicPosition(double pos);
const char *Mix_GetError(void);
""",
                encoding="utf-8",
            )

            harness = r"""
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sdl_compat.h"
#include "SDL_mixer.h"
#include "mixer.h"

int SDL_InitSubSystem(Uint32 f) { (void)f; return 0; }
void SDL_QuitSubSystem(Uint32 f) { (void)f; }
void SDL_LockAudio(void) {}
void SDL_UnlockAudio(void) {}
const char *SDL_GetError(void) { return ""; }
Uint64 SDL_GetTicks64(void) { static Uint64 t = 1000; t += 1000; return t; }
Uint32 SDL_GetTicks(void) { static Uint32 t = 1000; t += 1000; return t; }
SDL_RWops *SDL_RWFromConstMem(const void *mem, int size) { (void)mem; (void)size; return NULL; }

/* Stateful mock SDL2_mixer */
static Uint16 g_mock_format = AUDIO_S16LSB;
static int g_chan_vol[256];
static int g_mus_vol = 128;
static Mix_EffectFunc_t g_chan_fx[256];
static Mix_EffectDone_t g_chan_done[256];
static void *g_chan_udata[256];
static Mix_EffectFunc_t g_post_fx = NULL;
static Mix_EffectDone_t g_post_done = NULL;
static void *g_post_udata = NULL;
static int g_mus_playing = 0;
static int g_mus_paused = 0;

int Mix_Init(int flags) { return flags; }
void Mix_Quit(void) {}
int Mix_OpenAudio(int freq, Uint16 fmt, int ch, int chunksize) {
    (void)freq; (void)fmt; (void)ch; (void)chunksize;
    return 0;
}
int Mix_OpenAudioDevice(int freq, Uint16 fmt, int ch, int chunksize, const char *dev, int allowed) {
    (void)freq; (void)fmt; (void)ch; (void)chunksize; (void)dev; (void)allowed;
    return 0;
}
void Mix_CloseAudio(void) {}
int Mix_QuerySpec(int *freq, Uint16 *fmt, int *ch) {
    if (freq) *freq = 44100;
    if (fmt) *fmt = g_mock_format;
    if (ch) *ch = 2;
    return 1;
}
int Mix_AllocateChannels(int numchans) { return numchans; }
int Mix_Volume(int channel, int volume) {
    if (channel == -1) return MIX_MAX_VOLUME;
    assert(channel >= 0 && channel < 256);
    if (volume >= 0)
        g_chan_vol[channel] = volume > MIX_MAX_VOLUME ? MIX_MAX_VOLUME : volume;
    return g_chan_vol[channel];
}
int Mix_VolumeMusic(int volume) {
    if (volume >= 0)
        g_mus_vol = volume > MIX_MAX_VOLUME ? MIX_MAX_VOLUME : volume;
    return g_mus_vol;
}
int Mix_RegisterEffect(int chan, Mix_EffectFunc_t f, Mix_EffectDone_t d, void *arg) {
    if (chan == MIX_CHANNEL_POST) {
        g_post_fx = f;
        g_post_done = d;
        g_post_udata = arg;
        return 1;
    }
    assert(chan >= 0 && chan < 256);
    g_chan_fx[chan] = f;
    g_chan_done[chan] = d;
    g_chan_udata[chan] = arg;
    return 1;
}
int Mix_UnregisterEffect(int channel, Mix_EffectFunc_t f) {
    if (channel == MIX_CHANNEL_POST) {
        if (g_post_fx == f) {
            Mix_EffectDone_t done = g_post_done;
            void *u = g_post_udata;
            g_post_fx = NULL; g_post_done = NULL; g_post_udata = NULL;
            if (done) done(channel, u);
            return 1;
        }
        return 0;
    }
    assert(channel >= 0 && channel < 256);
    if (g_chan_fx[channel] == f) {
        Mix_EffectDone_t done = g_chan_done[channel];
        void *u = g_chan_udata[channel];
        g_chan_fx[channel] = NULL; g_chan_done[channel] = NULL; g_chan_udata[channel] = NULL;
        if (done) done(channel, u);
        return 1;
    }
    return 0;
}
int Mix_PlayChannel(int channel, Mix_Chunk *chunk, int loops) { (void)channel; (void)chunk; (void)loops; return channel; }
int Mix_PlayChannelTimed(int channel, Mix_Chunk *chunk, int loops, int ticks) { (void)chunk; (void)loops; (void)ticks; return channel; }
int Mix_FadeInChannel(int channel, Mix_Chunk *chunk, int loops, int ms) { (void)chunk; (void)loops; (void)ms; return channel; }
int Mix_HaltChannel(int channel) {
    if (channel >= 0 && channel < 256 && g_chan_fx[channel]) {
        Mix_EffectDone_t done = g_chan_done[channel];
        void *u = g_chan_udata[channel];
        g_chan_fx[channel] = NULL; g_chan_done[channel] = NULL; g_chan_udata[channel] = NULL;
        if (done) done(channel, u);
    }
    return 0;
}
int Mix_FadeOutChannel(int which, int ms) { (void)which; (void)ms; return 1; }
void Mix_Pause(int channel) { (void)channel; }
void Mix_Resume(int channel) { (void)channel; }
int Mix_Playing(int channel) { (void)channel; return 1; }
Mix_Chunk *Mix_LoadWAV_RW(SDL_RWops *src, int freesrc) { (void)src; (void)freesrc; return NULL; }
Mix_Chunk *Mix_QuickLoad_RAW(Uint8 *mem, Uint32 len) {
    Mix_Chunk *c = calloc(1, sizeof(*c));
    c->abuf = mem; c->alen = len; c->volume = 128;
    return c;
}
void Mix_FreeChunk(Mix_Chunk *chunk) { free(chunk); }
Mix_Music *Mix_LoadMUS_RW(SDL_RWops *src, int freesrc) { (void)src; (void)freesrc; return calloc(1, sizeof(Mix_Music)); }
Mix_Music *Mix_LoadMUSType_RW(SDL_RWops *src, Mix_MusicType type, int freesrc) { (void)src; (void)type; (void)freesrc; return calloc(1, sizeof(Mix_Music)); }
Mix_Music *Mix_LoadMUS(const char *file) { (void)file; return calloc(1, sizeof(Mix_Music)); }
void Mix_FreeMusic(Mix_Music *music) { free(music); }
int Mix_PlayMusic(Mix_Music *music, int loops) { (void)music; (void)loops; g_mus_playing = 1; g_mus_paused = 0; return 0; }
int Mix_FadeInMusic(Mix_Music *music, int loops, int ms) { (void)music; (void)loops; (void)ms; g_mus_playing = 1; g_mus_paused = 0; return 0; }
int Mix_HaltMusic(void) { g_mus_playing = 0; g_mus_paused = 0; return 0; }
int Mix_FadeOutMusic(int ms) { (void)ms; g_mus_playing = 0; return 1; }
void Mix_PauseMusic(void) { g_mus_paused = 1; }
void Mix_ResumeMusic(void) { g_mus_paused = 0; }
int Mix_PlayingMusic(void) { return g_mus_playing; }
int Mix_PausedMusic(void) { return g_mus_paused; }
int Mix_SetMusicPosition(double pos) { (void)pos; return 0; }
const char *Mix_GetError(void) { return ""; }

/* Helper to simulate SDL_mixer finishing a chunk (clears per-channel effects) */
static void mock_finish_channel(int ch) {
    if (g_chan_fx[ch]) {
        Mix_EffectDone_t done = g_chan_done[ch];
        void *u = g_chan_udata[ch];
        g_chan_fx[ch] = NULL; g_chan_done[ch] = NULL; g_chan_udata[ch] = NULL;
        if (done) done(ch, u);
    }
}

static void trigger_reopen_with_format(Uint16 fmt) {
    g_mock_format = fmt;
    mixer_handle_device_removed();
    mixer_retry_audio_device();
}

static uint32_t swap32(uint32_t v) {
    return ((v & 0xffu) << 24) | ((v & 0xff00u) << 8) | ((v & 0xff0000u) >> 8) | ((v >> 24) & 0xffu);
}

int main(void) {
    for (int i = 0; i < 256; i++) g_chan_vol[i] = 128;

    assert(mixer_init(16, 2048));

    /* 1. Negative / NaN gain must clamp to 0 (never -1 query sentinel) */
    mixer_channel_set_gain(0, -0.5f);
    assert(g_chan_vol[0] == 0);
    mixer_channel_set_gain(0, NAN);
    assert(g_chan_vol[0] == 0);
    assert(g_chan_fx[0] == NULL);

    /* 2. 100% channel gain: no effect registered */
    mixer_channel_set_gain(0, 1.0f);
    assert(g_chan_vol[0] == 128);
    assert(g_chan_fx[0] == NULL);

    /* 3. 200% channel boost on AUDIO_S16LSB: linear below 0.9 knee, tanhf soft-clip above 0.9 */
    mixer_channel_set_gain(0, 2.0f);
    assert(g_chan_vol[0] == 128);
    assert(g_chan_fx[0] != NULL);
    {
        int16_t pcm[4] = { 12000, -12000, 20000, -32768 };
        g_chan_fx[0](0, pcm, (int)sizeof(pcm), g_chan_udata[0]);
        /* 12000/32768 * 2.0 = 0.7324 < 0.9 knee -> linear 2x (~24000) */
        assert(pcm[0] > 23900 && pcm[0] < 24100);
        assert(pcm[1] < -23900 && pcm[1] > -24100);
        /* 20000/32768 * 2.0 = 1.2207 > 0.9 knee -> 0.9 + 0.1*tanhf(3.207) = ~0.9997 -> ~32756 */
        assert(pcm[2] > 32500 && pcm[2] < 32767);
        assert(pcm[3] < -32700 && pcm[3] >= -32767);
    }

    /* 4. AUDIO_S16MSB (big-endian int16) boost round-trip */
    trigger_reopen_with_format(AUDIO_S16MSB);
    assert(g_chan_fx[0] != NULL);
    {
        uint16_t raw = (uint16_t)12000;
        uint8_t be[2] = { (uint8_t)(raw >> 8), (uint8_t)(raw & 0xff) };
        g_chan_fx[0](0, be, 2, g_chan_udata[0]);
        int16_t out = (int16_t)(((uint16_t)be[0] << 8) | be[1]);
        assert(out > 23900 && out < 24100);
    }

    /* 5. AUDIO_F32LSB and AUDIO_F32MSB float boost */
    trigger_reopen_with_format(AUDIO_F32LSB);
    {
        float f[2] = { 0.5f, -0.5f };
        g_chan_fx[0](0, f, (int)sizeof(f), g_chan_udata[0]);
        float exp = 0.9f + 0.1f * tanhf((1.0f - 0.9f) / 0.1f);
        assert(fabsf(f[0] - exp) < 1e-4f);
        assert(fabsf(f[1] + exp) < 1e-4f);
    }
    trigger_reopen_with_format(AUDIO_F32MSB);
    {
        float in_f = 0.5f;
        uint32_t bits;
        memcpy(&bits, &in_f, 4);
        uint32_t be_bits = swap32(bits);
        g_chan_fx[0](0, &be_bits, 4, g_chan_udata[0]);
        uint32_t out_bits = swap32(be_bits);
        float out_f;
        memcpy(&out_f, &out_bits, 4);
        float exp = 0.9f + 0.1f * tanhf((1.0f - 0.9f) / 0.1f);
        assert(fabsf(out_f - exp) < 1e-4f);
    }

    /* 6. Channel replay re-registers boost effect after SDL_mixer auto-clears it */
    trigger_reopen_with_format(AUDIO_S16LSB);
    mock_finish_channel(0);
    assert(g_chan_fx[0] == NULL);
    int16_t *dummy_pcm = calloc(8, sizeof(int16_t));
    struct mixer_sound *snd = mixer_sound_from_samples(dummy_pcm, 4);
    assert(snd != NULL);
    assert(mixer_channel_play(0, snd, 0));
    assert(g_chan_fx[0] != NULL);
    mixer_sound_free(snd);

    /* 7. Dropping channel gain back to <= 1.0f unregisters effect cleanly */
    mixer_channel_set_gain(0, 1.0f);
    assert(g_chan_fx[0] == NULL);

    /* 8. Music boost > 1.0f uses MIX_CHANNEL_POST AND compensates PCM channels */
    mixer_channel_set_gain(1, 1.0f);
    assert(g_chan_vol[1] == 128);
    struct mixer_music *mus = mixer_music_load("dummy", 5);
    assert(mus != NULL);
    mixer_music_set_gain(mus, 2.0f);
    assert(mixer_music_play(mus, 0, 0));
    assert(g_mus_vol == 128);
    assert(g_post_fx != NULL);
    /* Channel 1 (desired 1.0f) must be compensated to 1.0/2.0 = 0.5 -> Mix_Volume = 64 */
    assert(g_chan_vol[1] == 64);
    assert(g_chan_fx[1] == NULL);
    /* Post-mix effect applies 2.0x soft-clipped boost to music buffer */
    {
        int16_t mixbuf[2] = { 12000, -20000 };
        g_post_fx(MIX_CHANNEL_POST, mixbuf, (int)sizeof(mixbuf), g_post_udata);
        assert(mixbuf[0] > 23900 && mixbuf[0] < 24100);
        assert(mixbuf[1] < -32500 && mixbuf[1] > -32767);
    }

    /* Pausing music removes MIX_CHANNEL_POST boost and restores PCM channel volume to 128 */
    mixer_music_pause(mus);
    assert(g_post_fx == NULL);
    assert(g_chan_vol[1] == 128);

    /* Resuming music re-enables MIX_CHANNEL_POST and compensation */
    mixer_music_resume(mus);
    assert(g_post_fx != NULL);
    assert(g_chan_vol[1] == 64);

    /* Freeing music clears MIX_CHANNEL_POST and restores channel 1 */
    mixer_music_free(mus);
    assert(g_post_fx == NULL);
    assert(g_chan_vol[1] == 128);

    mixer_quit();
    printf("XS35_SDL2MIXER_BOOST_OK\n");
    return 0;
}
"""
            out = compile_and_run_c(
                t,
                "test_xs35_sdl2mixer_boost",
                harness,
                extra_sources=[XS35 / "src/mixer.sdl2mixer.c"],
                extra_flags=[
                    "-DXSYSTEM35_SDL_VERSION=2",
                    f"-I{inc}",
                    f"-I{XS35 / 'src'}",
                    *pkg_cflags("sdl2"),
                    "-lm",
                ],
            )
            self.assertIn("XS35_SDL2MIXER_BOOST_OK", out)

    def test_6_cross_thread_sync_timeout_handoff_and_quicksave_hardening(self) -> None:
        """Item 6: Real multithreaded timeout + abandonment handoff in xsystem4/src/screenshot.c,
        plus atomic sync init, request-ID handoff, stale thumb unlink, and malloc OOM handling."""
        with tempfile.TemporaryDirectory() as tmp:
            t = Path(tmp)
            inc = t / "inc"
            (inc / "system4").mkdir(parents=True)
            (inc / "SDL.h").write_text(
                r"""
#pragma once
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <time.h>
#define SDL_MUTEX_TIMEDOUT 1
typedef struct SDL_mutex { pthread_mutex_t m; } SDL_mutex;
typedef struct SDL_cond { pthread_cond_t c; } SDL_cond;
typedef uint32_t Uint32;
typedef uint64_t Uint64;
typedef void *SDL_GLContext;
typedef atomic_int SDL_SpinLock;

extern atomic_int g_force_timeout_mode;
extern atomic_ullong g_mock_ticks;

static inline void SDL_AtomicLock(SDL_SpinLock *lock) {
    while (atomic_exchange_explicit(lock, 1, memory_order_acquire) != 0) {}
}
static inline void SDL_AtomicUnlock(SDL_SpinLock *lock) {
    atomic_store_explicit(lock, 0, memory_order_release);
}
static inline SDL_GLContext SDL_GL_GetCurrentContext(void) { return NULL; }
static inline Uint64 SDL_GetTicks64(void) { return (Uint64)atomic_load(&g_mock_ticks); }
static inline SDL_mutex *SDL_CreateMutex(void) {
    SDL_mutex *m = calloc(1, sizeof(*m));
    pthread_mutex_init(&m->m, NULL);
    return m;
}
static inline SDL_cond *SDL_CreateCond(void) {
    SDL_cond *c = calloc(1, sizeof(*c));
    pthread_cond_init(&c->c, NULL);
    return c;
}
static inline void SDL_DestroyMutex(SDL_mutex *m) { if (m) { pthread_mutex_destroy(&m->m); free(m); } }
static inline void SDL_DestroyCond(SDL_cond *c) { if (c) { pthread_cond_destroy(&c->c); free(c); } }
static inline int SDL_LockMutex(SDL_mutex *m) { return pthread_mutex_lock(&m->m); }
static inline int SDL_UnlockMutex(SDL_mutex *m) { return pthread_mutex_unlock(&m->m); }
static inline int SDL_CondSignal(SDL_cond *c) { return pthread_cond_signal(&c->c); }
static inline int SDL_CondBroadcast(SDL_cond *c) { return pthread_cond_broadcast(&c->c); }
static inline int SDL_CondWaitTimeout(SDL_cond *c, SDL_mutex *m, Uint32 ms) {
    (void)ms;
    if (atomic_load(&g_force_timeout_mode)) {
        atomic_fetch_add(&g_mock_ticks, 6000ULL);
        return SDL_MUTEX_TIMEDOUT;
    }
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_nsec += 5000000L; /* 5 ms poll so timeout mode change wakes promptly */
    if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; }
    int rc = pthread_cond_timedwait(&c->c, &m->m, &ts);
    return rc == 0 ? 0 : SDL_MUTEX_TIMEDOUT;
}
static inline void SDL_Delay(Uint32 ms) { (void)ms; }
static inline char *SDL_GetPrefPath(const char *org, const char *app) { (void)org; (void)app; return NULL; }
static inline void SDL_free(void *p) { free(p); }
""",
                encoding="utf-8",
            )
            (inc / "system4.h").write_text(
                r"""
#pragma once
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#define WARNING(...) ((void)0)
#define NOTICE(...) ((void)0)
static inline void *xmalloc(size_t n) { return malloc(n ? n : 1); }
static inline char *xstrdup(const char *s) { return strdup(s ? s : ""); }
""",
                encoding="utf-8",
            )
            (inc / "system4/cg.h").write_text('#pragma once\n', encoding="utf-8")
            (inc / "system4/file.h").write_text(
                r"""
#pragma once
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
static inline bool is_directory(const char *p) { struct stat st; return stat(p, &st) == 0 && S_ISDIR(st.st_mode); }
static inline bool file_exists(const char *p) { struct stat st; return stat(p, &st) == 0; }
static inline int mkdir_p(const char *p) { return mkdir(p, 0777); }
static inline void file_note_fs_mutation(void) {}
static inline char *path_dirname(const char *p) {
    const char *sl = strrchr(p, '/');
    if (!sl) return strdup(".");
    size_t n = (size_t)(sl - p);
    char *r = malloc(n + 1);
    memcpy(r, p, n);
    r[n] = '\0';
    return r;
}
""",
                encoding="utf-8",
            )
            (inc / "system4/utfsjis.h").write_text(
                r"""
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
static inline char *sjis2utf(const char *s, size_t n) { (void)n; return strdup(s ? s : ""); }
static inline char *sjis_filename2utf(const char *s, size_t n) { (void)n; return strdup(s ? s : ""); }
static inline bool sys4_bytes_look_utf8(const uint8_t *b, size_t n) { (void)b; (void)n; return true; }
""",
                encoding="utf-8",
            )
            (inc / "vm.h").write_text(
                r"""
#pragma once
#define VM_IRQ_SCREENSHOT 1
static inline void vm_irq_set(unsigned f) { (void)f; }
static inline void vm_irq_clear(unsigned f) { (void)f; }
""",
                encoding="utf-8",
            )
            (inc / "xsystem4.h").write_text(
                r"""
#pragma once
#include <stdbool.h>
struct config { const char *save_dir; const char *home_dir; const char *game_name; const char *ain_basename_utf8; };
extern struct config config;
bool gfx_save_clean_screenshot(const char *path);
char *screenshot_request_clean_json(const char *path);
void screenshot_service_pending(void);
void screenshot_cancel_pending(void);
""",
                encoding="utf-8",
            )

            harness = r"""
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "SDL.h"
#include "xsystem4.h"

struct config config = { .save_dir = NULL, .game_name = "test", .ain_basename_utf8 = "test.ain" };
atomic_int g_force_timeout_mode = 0;
atomic_ullong g_mock_ticks = 1000ULL;

static pthread_mutex_t g_test_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_test_cv = PTHREAD_COND_INITIALIZER;
static int g_vm_in_capture = 0;
static int g_release_capture = 0;
static int g_capture_calls = 0;
static char g_captured_path[256] = {0};

bool gfx_save_clean_screenshot(const char *path) {
    pthread_mutex_lock(&g_test_mu);
    g_capture_calls++;
    snprintf(g_captured_path, sizeof(g_captured_path), "%s", path);
    int call_no = g_capture_calls;
    if (call_no == 1) {
        g_vm_in_capture = 1;
        pthread_cond_broadcast(&g_test_cv);
        while (!g_release_capture)
            pthread_cond_wait(&g_test_cv, &g_test_mu);
    }
    pthread_mutex_unlock(&g_test_mu);
    FILE *fp = fopen(path, "wb");
    if (fp) { fwrite("PNG", 1, 3, fp); fclose(fp); }
    return true;
}

static char *g_t1_res = NULL;
static char g_path1[256];
static char g_path2[256];
static char g_path3[256];

static void *caller1_fn(void *arg) {
    (void)arg;
    g_t1_res = screenshot_request_clean_json(g_path1);
    return NULL;
}

static void *vm_service_fn(void *arg) {
    (void)arg;
    for (int i = 0; i < 400; i++) {
        screenshot_service_pending();
        if (g_capture_calls >= 1)
            break;
        usleep(1000);
    }
    return NULL;
}

int main(int argc, char **argv) {
    assert(argc == 2);
    snprintf(g_path1, sizeof(g_path1), "%s/shot1.png", argv[1]);
    snprintf(g_path2, sizeof(g_path2), "%s/shot2.png", argv[1]);
    snprintf(g_path3, sizeof(g_path3), "%s/shot3.png", argv[1]);

    /* 1. Start caller 1 + VM thread; VM picks up request 1 and blocks inside capture */
    pthread_t t_caller1, t_vm;
    assert(pthread_create(&t_caller1, NULL, caller1_fn, NULL) == 0);
    assert(pthread_create(&t_vm, NULL, vm_service_fn, NULL) == 0);

    pthread_mutex_lock(&g_test_mu);
    while (!g_vm_in_capture)
        pthread_cond_wait(&g_test_cv, &g_test_mu);
    pthread_mutex_unlock(&g_test_mu);

    /* 2. Now force caller 1 to time out while VM STILL owns request 1's shared path buffer */
    atomic_store(&g_force_timeout_mode, 1);
    assert(pthread_join(t_caller1, NULL) == 0);
    assert(g_t1_res != NULL && strstr(g_t1_res, "\"timeout\"") != NULL);
    free(g_t1_res);

    /* 3. Caller 2 arrives while VM is still running abandoned req 1 -> MUST get "busy"! */
    char *r2 = screenshot_request_clean_json(g_path2);
    assert(r2 != NULL && strstr(r2, "\"busy\"") != NULL);
    free(r2);

    /* 4. Release VM: finishes req 1, sees sc_req_abandoned, discards stale result & clears sc_busy */
    pthread_mutex_lock(&g_test_mu);
    g_release_capture = 1;
    pthread_cond_broadcast(&g_test_cv);
    pthread_mutex_unlock(&g_test_mu);
    assert(pthread_join(t_vm, NULL) == 0);
    assert(strcmp(g_captured_path, g_path1) == 0);

    /* 5. Caller 3 now succeeds cleanly without stale state corruption */
    atomic_store(&g_force_timeout_mode, 0);
    g_t1_res = NULL;
    snprintf(g_path1, sizeof(g_path1), "%s", g_path3);
    pthread_t t_c3;
    assert(pthread_create(&t_c3, NULL, caller1_fn, NULL) == 0);
    for (int i = 0; i < 400 && g_capture_calls < 2; i++) {
        screenshot_service_pending();
        usleep(1000);
    }
    assert(pthread_join(t_c3, NULL) == 0);
    assert(g_t1_res != NULL && strstr(g_t1_res, "\"ok\":true") != NULL);
    free(g_t1_res);

    printf("SCREENSHOT_TIMEOUT_HANDOFF_OK\n");
    return 0;
}
"""
            out = compile_and_run_c(
                t,
                "test_screenshot_handoff",
                harness,
                extra_sources=[XS4 / "src/screenshot.c"],
                extra_flags=[f"-I{inc}", *pkg_flags("libcjson"), "-lpthread"],
                args=[str(t)],
            )
            self.assertIn("SCREENSHOT_TIMEOUT_HANDOFF_OK", out)

        # Verify sync hardening across quicksave.c, gfx_video.c, system3_modifier.cpp
        qs_src = (XS4 / "src/quicksave.c").read_text(encoding="utf-8")
        self.assertIn("static atomic_int qs_sync_state", qs_src)
        self.assertIn("memory_order_acquire", qs_src)
        self.assertIn("memory_order_release", qs_src)
        self.assertIn("qs_next_req_id", qs_src)
        self.assertIn("qs_req_abandoned", qs_src)
        self.assertIn("qs_remove_if_exists(thumb_path)", qs_src)
        self.assertIn("uint8_t *raw = malloc(raw_size);", qs_src)
        self.assertNotIn("uint8_t *raw = xmalloc(raw_size);", qs_src)

        gv_src = (XS35 / "src/gfx_video.c").read_text(encoding="utf-8")
        self.assertIn("static atomic_int s35_sc_sync_state", gv_src)
        self.assertIn("s35_sc_next_req_id", gv_src)
        self.assertIn("s35_sc_abandoned", gv_src)

        s3_src = (SYS3_DIR / "system3_modifier.cpp").read_text(encoding="utf-8")
        self.assertIn("g_screenshot_next_req_id", s3_src)
        self.assertIn("g_screenshot_abandoned", s3_src)

    def test_7_no_runtime_setenv_glyph_weights_and_data_races(self) -> None:
        """Item 7: Zero runtime setenv/unsetenv/_putenv_s in gfx_draw.c & runtime_menu*.c,
        atomic session lang in runtime_menu.c, per-weight struct glyph::rect[NR_FONT_WEIGHTS],
        _Atomic font scale & gfx_dirty, wrap-safe modifier seq wait, escalayer guard, video.c FBO/fini."""
        for rel in (
            XS35 / "src/gfx_draw.c",
            SWITCH_HUB / "runtime_menu.c",
            SWITCH_HUB / "runtime_menu_system4.c",
            SWITCH_HUB / "runtime_menu_system35.c",
        ):
            src = rel.read_text(encoding="utf-8")
            self.assertIsNone(
                re.search(r"\b(setenv|unsetenv|_putenv_s)\s*\(", src),
                f"{rel.name} must not call setenv/unsetenv/_putenv_s at runtime",
            )

        # Real C test: runtime_menu.c atomic session language without mutating environ,
        # plus struct glyph::rect[NR_FONT_WEIGHTS] layout & isolation.
        with tempfile.TemporaryDirectory() as tmp:
            t = Path(tmp)
            harness = r"""
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "runtime_menu.c"

bool hub_asset_path(char out[HUB_PATH_SIZE], const char *rel) {
    (void)out; (void)rel; return false;
}
const char *hub_root(void) { return "/tmp"; }
void switch_controls_release_touch(void) {}
bool switch_capture_write(const char *dir, const char *ext, time_t now,
                          bool (*cb)(void *, const char *),
                          void *ctx, char *out, size_t cap) {
    (void)dir; (void)ext; (void)now; (void)cb; (void)ctx; (void)out; (void)cap; return false;
}

int main(void) {
    unsetenv("ALICEHUB_LANG");
    unsetenv("ALICEHUB_RUNTIME_MENU_SESSION_LANG");
    unsetenv("ALICEHUB_RUNTIME_MENU_SYS_LANG");

    /* Simulate cached system language = JA without touching environ */
    menu_atomic_store(&g_menu_cached_sys_lang, SWITCH_MENU_LANG_JA);
    assert(switch_menu_get_cached_sys_lang() == SWITCH_MENU_LANG_JA);
    assert(getenv("ALICEHUB_RUNTIME_MENU_SYS_LANG") == NULL);

    SwitchMenuLang lang = begin_menu_lang_session();
    assert(lang == SWITCH_MENU_LANG_JA);
    assert(switch_menu_get_session_lang_override() == SWITCH_MENU_LANG_JA);
    assert(getenv("ALICEHUB_RUNTIME_MENU_SESSION_LANG") == NULL);

    end_menu_lang_session();
    assert(switch_menu_get_session_lang_override() == -1);
    assert(getenv("ALICEHUB_RUNTIME_MENU_SESSION_LANG") == NULL);

    printf("RUNTIME_MENU_ATOMIC_LANG_OK\n");
    return 0;
}
"""
            out = compile_and_run_c(
                t,
                "test_menu_atomic_lang",
                harness,
                extra_flags=[
                    "-DALICEHUB_LINUX",
                    '-DALICEHUB_ENGINE="xsystem4"',
                    f"-I{SWITCH_DIR}",
                    f"-I{SWITCH_HUB}",
                    *pkg_flags("sdl2"),
                    *pkg_flags("freetype2"),
                    "-lm",
                ],
            )
            self.assertIn("RUNTIME_MENU_ATOMIC_LANG_OK", out)

            glyph_harness = r"""
#include <assert.h>
#include <stdio.h>
#include "gfx/font.h"

int main(void) {
    struct glyph g;
    memset(&g, 0, sizeof(g));
    assert(sizeof(g.rect) == NR_FONT_WEIGHTS * sizeof(Rectangle));
    g.rect[FONT_WEIGHT_NORMAL] = (Rectangle){ 1, 2, 10, 12 };
    g.rect[FONT_WEIGHT_BOLD]   = (Rectangle){ 20, 2, 11, 12 };
    g.rect[FONT_WEIGHT_HEAVY]  = (Rectangle){ 40, 2, 12, 12 };
    assert(g.rect[FONT_WEIGHT_NORMAL].x == 1 && g.rect[FONT_WEIGHT_NORMAL].w == 10);
    assert(g.rect[FONT_WEIGHT_BOLD].x == 20 && g.rect[FONT_WEIGHT_BOLD].w == 11);
    assert(g.rect[FONT_WEIGHT_HEAVY].x == 40 && g.rect[FONT_WEIGHT_HEAVY].w == 12);
    printf("GLYPH_PER_WEIGHT_RECT_OK\n");
    return 0;
}
"""
            out_g = compile_and_run_c(
                t,
                "test_glyph_weights",
                glyph_harness,
                extra_flags=[
                    f"-I{XS4 / 'include'}",
                    f"-I{LIBSYS4_INC}",
                    *pkg_cflags("sdl2"),
                    *pkg_cflags("cglm"),
                    *pkg_cflags("glew"),
                ],
            )
            self.assertIn("GLYPH_PER_WEIGHT_RECT_OK", out_g)

        # Verify source invariants across text.c, font_freetype.c, font_fnl.c, modifier.c,
        # escalayer_modifier.c, gfx_draw.c, video.c
        text_src = (XS4 / "src/text.c").read_text(encoding="utf-8")
        self.assertIn("static _Atomic int s_modifier_font_scale_pct = 100;", text_src)
        self.assertNotRegex(text_src, r"glyph->rect\s*[^\[\s]|glyph->rect\.(x|y|w|h)")

        ft_src = (XS4 / "src/font_freetype.c").read_text(encoding="utf-8")
        self.assertIn("glyph->rect[weight]", ft_src)
        fnl_src = (XS4 / "src/font_fnl.c").read_text(encoding="utf-8")
        self.assertIn("glyph->rect[weight]", fnl_src)

        mod_src = (XS4 / "src/modifier.c").read_text(encoding="utf-8")
        self.assertIn("(int32_t)(g_live_state_built_seq - target_seq) < 0", mod_src)

        esc_src = (XS35 / "src/escalayer_modifier.c").read_text(encoding="utf-8")
        self.assertIn("atomic_int session_state", esc_src)
        self.assertIn("if (st < 0 || !nact)", esc_src)

        gd_src = (XS35 / "src/gfx_draw.c").read_text(encoding="utf-8")
        self.assertIn("static _Atomic bool gfx_dirty", gd_src)

        vid_src = (XS4 / "src/video.c").read_text(encoding="utf-8")
        self.assertIn("GLuint temp_draw_fbo = 0, temp_read_fbo = 0;", vid_src)
        self.assertIn("glGenFramebuffers(1, &temp_draw_fbo);", vid_src)
        self.assertIn("bool has_ctx = (sdl.gl.context != NULL && SDL_GL_GetCurrentContext() == sdl.gl.context);", vid_src)
        self.assertIn("if (has_ctx && default_shader.program)", vid_src)

    def test_8_switch_and_vita_hub_runtime_fixes(self) -> None:
        """Item 8: Switch launcher dirty_frames=2 & HUB_ROOT, Vita app.c WebDAV guard,
        vita_engine_entry.c fflush(NULL), webdav_sync.c & allcg_saves.c ALICEHUB_VITA guards."""
        launcher_src = (SWITCH_DIR / "launcher.c").read_text(encoding="utf-8")
        self.assertIn("int dirty_frames = 2;", launcher_src)
        self.assertIn("if (dirty_frames > 0) {", launcher_src)
        self.assertIn("--dirty_frames;", launcher_src)
        self.assertIn("hub_settings_load(HUB_ROOT, &hub_cfg)", launcher_src)
        self.assertIn("hub_shader_cache_dir(HUB_ROOT, shader_cache_dir)", launcher_src)
        self.assertNotIn("hub_settings_load(ROOT, &hub_cfg)", launcher_src)
        self.assertNotIn("hub_shader_cache_dir(ROOT, shader_cache_dir)", launcher_src)

        app_src = (SWITCH_HUB / "app.c").read_text(encoding="utf-8")
        self.assertIn("#if defined(ALICEHUB_LINUX) && !defined(ALICEHUB_VITA)", app_src)

        vita_entry_src = (VITA_DIR / "vita_engine_entry.c").read_text(encoding="utf-8")
        idx_fflush = vita_entry_src.find("fflush(NULL);")
        idx_loadexec = vita_entry_src.find('sceAppMgrLoadExec("app0:/eboot.bin"')
        self.assertGreater(idx_fflush, 0)
        self.assertGreater(idx_loadexec, idx_fflush)

        for path in (SWITCH_HUB / "webdav_sync.c", SWITCH_HUB / "allcg_saves.c"):
            src = path.read_text(encoding="utf-8")
            # No bare #ifdef __SWITCH__ or #ifndef __SWITCH__ without ALICEHUB_VITA
            bare = re.findall(r"^\s*#\s*ifn?def\s+__SWITCH__\b", src, re.M)
            self.assertEqual(bare, [], f"{path.name} still has bare __SWITCH__ guard(s): {bare}")
            self.assertIn("ALICEHUB_VITA", src)


if __name__ == "__main__":
    unittest.main()
