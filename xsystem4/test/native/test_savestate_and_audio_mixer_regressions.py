#!/usr/bin/env python3
"""Native C regression tests for live independent audio mixer (xsystem4 & xsystem35)
and instant savestate (AHQS v1 container, exact VM IP, safety guards)."""

import json
import os
import subprocess
import sys
import tempfile
import unittest
import wave
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
XS4 = ROOT / "xsystem4"
XS35 = ROOT / "xsystem35"
LIBSYS4_SRC = XS4 / "subprojects/libsys4/src"
LIBSYS4_INC = XS4 / "subprojects/libsys4/include"


def pkg_flags(pkg: str) -> list[str]:
    out = subprocess.check_output(["pkg-config", "--cflags", "--libs", pkg], text=True)
    return out.split()


def write_constant_wav(path: Path, sample_val: float = 0.25, frames: int = 8192) -> None:
    import struct
    s16 = max(-32767, min(32767, int(round(sample_val * 32767.0))))
    data = struct.pack("<hh", s16, s16) * frames
    with wave.open(str(path), "wb") as wf:
        wf.setnchannels(2)
        wf.setsampwidth(2)
        wf.setframerate(44100)
        wf.writeframes(data)


class TestSavestateAndAudioMixerRegressions(unittest.TestCase):
    def test_xsystem4_live_audio_mixer_roles_scaling_mute_and_soft_clip(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            wav_normal = tmp_path / "tone_025.wav"
            wav_loud = tmp_path / "tone_060.wav"
            write_constant_wav(wav_normal, 0.25)
            write_constant_wav(wav_loud, 0.60)
            src_path = tmp_path / "test_xs4_mixer.c"
            exe_path = tmp_path / "test_xs4_mixer"

            src = r'''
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

int SDL_InitSubSystem(Uint32 flags) { (void)flags; return 0; }
SDL_AudioDeviceID SDL_OpenAudioDevice(const char *dev, int cap, const SDL_AudioSpec *want,
                                      SDL_AudioSpec *have, int allowed) {
    (void)dev; (void)cap; (void)allowed;
    if (have) *have = *want;
    return 2;
}
void SDL_PauseAudioDevice(SDL_AudioDeviceID dev, int pause) { (void)dev; (void)pause; }
void SDL_CloseAudioDevice(SDL_AudioDeviceID dev) { (void)dev; }
void SDL_LockAudioDevice(SDL_AudioDeviceID dev) { (void)dev; }
void SDL_UnlockAudioDevice(SDL_AudioDeviceID dev) { (void)dev; }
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

static void teardown_mixers(void) {
    for (int i = 0; i < nr_mixers; i++) {
        free(mixers[i].name);
        free(mixers[i].children);
    }
    free(mixers);
    mixers = master = NULL;
    nr_mixers = 0;
    audio_device = 0;
    for (size_t i = 0; i < config.mixer_nr_channels; i++)
        free(config.mixer_channels[i]);
    free(config.mixer_channels);
    free(config.mixer_volumes);
    free(mixer_state_save_dir);
    mixer_state_save_dir = NULL;
    memset(&config, 0, sizeof(config));
    mixer_reset_user_volumes();
    atomic_store(&mixer_is_initialized, false);
    atomic_store(&mixer_has_voice_channel, false);
    game_rance10 = game_dohnadohna = game_evenicle2 = game_rance03 = game_ixseal = false;
    game_okusama = game_haharanman = game_night_remaster = false;
    game_tsumamigui3_jun = game_tsumamigui3_ntr = false;
    game_escalayer_reboot = game_tsumamigui3 = game_maman = false;
}

static float measure_avg_abs(void) {
    float buf[CHUNK_SIZE * 2];
    for (int pass = 0; pass < 4; pass++) {
        memset(buf, 0, sizeof(buf));
        audio_callback(NULL, (Uint8 *)buf, (int)sizeof(buf));
    }
    double sum = 0.0;
    for (int i = 0; i < CHUNK_SIZE * 2; i++) {
        assert(isfinite(buf[i]));
        sum += fabs((double)buf[i]);
    }
    return (float)(sum / (CHUNK_SIZE * 2));
}

int main(int argc, char **argv) {
    assert(argc == 3);
    const char *wav_normal = argv[1];
    const char *wav_loud = argv[2];

    // 1. Nested Dohna Dohna hierarchy: Voice sub-mixers must NOT double-scale!
    {
        game_dohnadohna = true;
        config.default_volume = 100;
        const char *names[] = {
            "Master", "BGM", "SE", "Voice", "Ambient", "BackVoice",
            "MaleVoice", "FemaleVoice", "MaleOther"
        };
        config.mixer_nr_channels = 9;
        config.mixer_channels = xcalloc(9, sizeof(char *));
        config.mixer_volumes = xcalloc(9, sizeof(int));
        for (int i = 0; i < 9; i++) {
            config.mixer_channels[i] = strdup(names[i]);
            config.mixer_volumes[i] = 100;
        }
        mixer_init();

        assert(mixers[0].user_role == MIXER_ROLE_MASTER);
        assert(mixers[1].user_role == MIXER_ROLE_BGM);
        assert(mixers[2].user_role == MIXER_ROLE_SE);
        assert(mixers[3].user_role == MIXER_ROLE_VOICE);
        assert(mixers[4].user_role == MIXER_ROLE_SE);
        assert(mixers[5].user_role == MIXER_ROLE_VOICE);
        assert(mixers[6].parent == &mixers[3] && mixers[6].user_role == MIXER_ROLE_INHERIT);
        assert(mixers[7].parent == &mixers[3] && mixers[7].user_role == MIXER_ROLE_INHERIT);
        assert(mixers[8].parent == &mixers[3] && mixers[8].user_role == MIXER_ROLE_INHERIT);

        struct mixer_user_state st;
        mixer_get_user_volumes(&st);
        assert(st.initialized);
        assert(st.has_voice);
        assert(st.master_pct == 100 && st.bgm_pct == 100 && st.se_pct == 100 && st.voice_pct == 100);
        assert(st.mute_mask == 0);

        // Play 0.25f tone in FemaleVoice (child of Voice)
        struct channel *vch = channel_open_file(wav_normal);
        assert(vch != NULL);
        assert(channel_set_group(vch, 7));
        channel_set_loop_count(vch, 0);
        assert(channel_play(vch));

        float base = measure_avg_abs();
        assert(fabsf(base - 0.25f) < 0.01f);

        // Boost Voice to 150%: must be ~0.375f, NOT 0.25 * 1.5 * 1.5 = 0.5625f!
        mixer_set_user_volumes(100, 100, 100, 150, 0);
        float boosted = measure_avg_abs();
        assert(fabsf(boosted - 0.375f) < 0.015f);

        // Mute BGM: Voice must remain unaffected (~0.375f)
        mixer_set_user_volumes(100, 100, 100, 150, MIXER_USER_MUTE_BGM);
        float still_voice = measure_avg_abs();
        assert(fabsf(still_voice - 0.375f) < 0.015f);

        // Verify game-visible mixer volume/mute are completely untouched!
        int game_vol = -1, game_mute = -1;
        assert(mixer_get_volume(1, &game_vol) && game_vol == 100);
        assert(mixer_get_mute(1, &game_mute) && game_mute == 0);
        assert(mixer_get_volume(3, &game_vol) && game_vol == 100);

        // Mute Voice: output drops to exact silence
        mixer_set_user_volumes(100, 100, 100, 150, MIXER_USER_MUTE_VOICE);
        assert(measure_avg_abs() == 0.0f);

        // Mute Master: silence even when Voice is unmuted
        mixer_set_user_volumes(100, 100, 100, 150, MIXER_USER_MUTE_MASTER);
        assert(measure_avg_abs() == 0.0f);

        channel_close(vch);

        // Soft-clipping check: 0.60f * 200% voice * 150% master = 1.80f -> soft clipped inside (0.9, 1.0]
        struct channel *lch = channel_open_file(wav_loud);
        assert(lch != NULL);
        assert(channel_set_group(lch, 3));
        channel_set_loop_count(lch, 0);
        assert(channel_play(lch));
        mixer_set_user_volumes(150, 100, 100, 200, 0);
        float buf[CHUNK_SIZE * 2];
        for (int pass = 0; pass < 4; pass++) {
            memset(buf, 0, sizeof(buf));
            audio_callback(NULL, (Uint8 *)buf, (int)sizeof(buf));
        }
        for (int i = 0; i < CHUNK_SIZE * 2; i++) {
            assert(isfinite(buf[i]));
            assert(buf[i] <= 1.0f && buf[i] >= -1.0f);
            assert(buf[i] > 0.90f);
        }
        channel_close(lch);

        // Clamping check
        mixer_set_user_volumes(999, -50, 500, 300, 0xffu);
        mixer_get_user_volumes(&st);
        assert(st.master_pct == 150);
        assert(st.bgm_pct == 0);
        assert(st.se_pct == 200);
        assert(st.voice_pct == 200);
        assert(st.mute_mask == 0x0fu);

        mixer_reset_user_volumes();
        mixer_get_user_volumes(&st);
        assert(st.master_pct == 100 && st.bgm_pct == 100 && st.se_pct == 100 && st.voice_pct == 100 && st.mute_mask == 0);
        teardown_mixers();
    }

    // 2. Legacy SACT2 3-mixer setup (no System40.ini mixer channels)
    {
        config.default_volume = 100;
        config.mixer_nr_channels = 0;
        mixer_init();
        assert(nr_mixers == 3);
        assert(mixers[0].user_role == MIXER_ROLE_BGM);
        assert(mixers[1].user_role == MIXER_ROLE_SE);
        assert(mixers[2].user_role == MIXER_ROLE_MASTER);
        struct mixer_user_state st;
        mixer_get_user_volumes(&st);
        assert(st.initialized);
        assert(!st.has_voice);
        teardown_mixers();
    }

    // 3. Flat-under-master Rance 10 / GBK Chinese localized mixer names
    {
        game_rance10 = true;
        config.default_volume = 100;
        const char *gbk_names[] = {
            "\xd6\xf7\xd2\xf4\xc1\xbf", /* 主音量 */
            "\xd2\xf4\xc0\xd6",         /* 音乐 */
            "\xd2\xf4\xd0\xa7",         /* 音效 */
            "\xd3\xef\xd2\xf4",         /* 语音 */
            "\xbb\xb7\xbe\xb3",         /* 环境 */
            "SystemVoice",
            "Extra"
        };
        config.mixer_nr_channels = 7;
        config.mixer_channels = xcalloc(7, sizeof(char *));
        config.mixer_volumes = xcalloc(7, sizeof(int));
        for (int i = 0; i < 7; i++) {
            config.mixer_channels[i] = strdup(gbk_names[i]);
            config.mixer_volumes[i] = 100;
        }
        mixer_init();
        assert(mixers[0].user_role == MIXER_ROLE_MASTER);
        assert(mixers[1].user_role == MIXER_ROLE_BGM);
        assert(mixers[2].user_role == MIXER_ROLE_SE);
        assert(mixers[3].user_role == MIXER_ROLE_VOICE);
        assert(mixers[4].user_role == MIXER_ROLE_SE);
        assert(mixers[5].user_role == MIXER_ROLE_VOICE);
        assert(mixers[6].user_role == MIXER_ROLE_SE);
        struct mixer_user_state st;
        mixer_get_user_volumes(&st);
        assert(st.has_voice);
        teardown_mixers();
    }

    printf("ALL_XS4_MIXER_TESTS_PASSED\n");
    return 0;
}
'''
            src_path.write_text(src)
            cmd = [
                "cc", "-std=gnu11", "-O2", "-Wall", "-Wextra",
                f"-I{XS4 / 'include'}", f"-I{XS4 / 'src'}", f"-I{LIBSYS4_INC}",
                str(src_path),
                str(LIBSYS4_SRC / "file.c"),
                str(LIBSYS4_SRC / "string.c"),
                str(LIBSYS4_SRC / "system.c"),
                str(LIBSYS4_SRC / "utfsjis.c"),
                *pkg_flags("sdl2"),
                *pkg_flags("sndfile"),
                "-lm", "-lpthread",
                "-o", str(exe_path),
            ]
            subprocess.run(cmd, check=True)
            res = subprocess.run([str(exe_path), str(wav_normal), str(wav_loud)],
                                 capture_output=True, text=True)
            self.assertEqual(res.returncode, 0, f"stdout={res.stdout}\nstderr={res.stderr}")
            self.assertIn("ALL_XS4_MIXER_TESTS_PASSED", res.stdout)

    def test_xsystem35_volume_live_overrides(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            save_dir = tmp_path / "save"
            save_dir.mkdir()
            ini_path = tmp_path / "System39.ini"
            ini_path.write_text(
                'VolumeValancer[0] = "BGM"\n'
                'VolumeValancer[1] = "SE"\n'
                'VolumeValancer[2] = "Voice"\n',
                encoding="utf-8",
            )
            src_path = tmp_path / "test_xs35_vol.c"
            exe_path = tmp_path / "test_xs35_vol"

            src = r'''
#define _GNU_SOURCE
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "portab.h"
#include "system.h"
#include "nact.h"
#include "volume.h"
#include "utfsjis.h"
#include "music.h"
#include "modal.h"

static NACTINFO nact_storage;
NACTINFO *nact = &nact_storage;

static int last_vols[16];
static int valance_calls = 0;

bool mus_vol_set_valance(int *vols, int num) {
    valance_calls++;
    for (int i = 0; i < num && i < 16; i++)
        last_vols[i] = vols[i];
    return true;
}

bool sys_isCharacterEncodingLocked(void) { return true; }
void sys_setDefaultCharacterEncoding(CharacterEncoding e, bool locked) { (void)e; (void)locked; }
bool cjk_looks_like_gbk(const uint8_t *s) { (void)s; return false; }
void cjk_score_sample(const uint8_t *s, int *a, int *b, int *c) { (void)s; *a = 0; *b = 0; *c = 0; }
char *codeconv(CharacterEncoding dst, CharacterEncoding src, const char *str) {
    (void)dst; (void)src; return strdup(str ? str : "");
}
mu_Rect mu_rect(int x, int y, int w, int h) { return (mu_Rect){ x, y, w, h }; }
const char *builtin_gettext(const char *s) { return s; }
void sys_message(int lv, char *fmt, ...) { (void)lv; (void)fmt; }
bool modal_default_handler(const union SDL_Event *e, modal *m) { (void)e; (void)m; return false; }
void modal_run(modal *m) { (void)m; }
void modal_open(modal *m) { (void)m; }
mu_Rect modal_centered_rect(int w, int h) { return mu_rect(0, 0, w, h); }
void mu_push_id(mu_Context *ctx, const void *data, int size) { (void)ctx; (void)data; (void)size; }
void mu_pop_id(mu_Context *ctx) { (void)ctx; }
void mu_layout_row(mu_Context *ctx, int items, const int *widths, int height) { (void)ctx; (void)items; (void)widths; (void)height; }
mu_Rect mu_layout_next(mu_Context *ctx) { (void)ctx; return mu_rect(0, 0, 0, 0); }
void mu_label(mu_Context *ctx, const char *text) { (void)ctx; (void)text; }
int mu_slider_ex(mu_Context *ctx, mu_Real *value, mu_Real low, mu_Real high, mu_Real step, const char *fmt, int opt) {
    (void)ctx; (void)value; (void)low; (void)high; (void)step; (void)fmt; (void)opt; return 0;
}
int mu_checkbox(mu_Context *ctx, const char *label, int *state) { (void)ctx; (void)label; (void)state; return 0; }
int mu_button_ex(mu_Context *ctx, const char *label, int icon, int opt) { (void)ctx; (void)label; (void)icon; (void)opt; return 0; }
int mu_begin_window_ex(mu_Context *ctx, const char *title, mu_Rect rect, int opt) { (void)ctx; (void)title; (void)rect; (void)opt; return 0; }
void mu_end_window(mu_Context *ctx) { (void)ctx; }
void sys_warning(char *fmt, ...) { (void)fmt; }

#include "volume.c"

int main(int argc, char **argv) {
    assert(argc == 3);
    nact->files.save_path = argv[1];
    nact->files.init = NULL;
    nact->encoding = SHIFT_JIS;

    // 1. Default 2-channel mode (no System39.ini): BGM + SE, has_voice == false
    volume_init();
    struct volume_user_state st;
    volume_get_user_overrides(&st);
    assert(st.initialized);
    assert(!st.has_voice);
    assert(last_vols[0] == 100 && last_vols[1] == 100);

    // Override BGM 50%, SE 80%, Master 50%
    volume_set_user_overrides(50, 50, 80, 100, 0);
    int calls_before = valance_calls;
    volume_poll_user_overrides();
    assert(valance_calls == calls_before + 1);
    assert(last_vols[0] == 25); // 100 * 50 * 50 / 10000
    assert(last_vols[1] == 40); // 100 * 50 * 80 / 10000
    // Non-destructive: vval[].vol stays 100!
    assert(vval[0].vol == 100 && vval[1].vol == 100);
    // Second poll without change does nothing
    volume_poll_user_overrides();
    assert(valance_calls == calls_before + 1);

    // Mute BGM only
    volume_set_user_overrides(100, 100, 100, 100, VOLUME_USER_MUTE_BGM);
    volume_poll_user_overrides();
    assert(last_vols[0] == 0);
    assert(last_vols[1] == 100);

    volume_fini();
    volume_get_user_overrides(&st);
    assert(!st.initialized && !st.has_voice && st.master_pct == 100 && st.mute_mask == 0);

    // 2. System39.ini with BGM + SE + Voice
    nact->files.init = argv[2];
    // Pre-set override BEFORE volume_init() (simulating Android launch sync)
    volume_set_user_overrides(100, 60, 80, 150, 0);
    volume_init();
    volume_get_user_overrides(&st);
    assert(st.initialized && st.has_voice);
    assert(last_vols[0] == 60);
    assert(last_vols[1] == 80);
    assert(last_vols[2] == 150);

    // Mute Master zeroes all channels
    volume_set_user_overrides(100, 60, 80, 150, VOLUME_USER_MUTE_MASTER);
    volume_apply_user_overrides();
    assert(last_vols[0] == 0 && last_vols[1] == 0 && last_vols[2] == 0);

    volume_fini();
    printf("ALL_XS35_VOLUME_TESTS_PASSED\n");
    return 0;
}
'''
            src_path.write_text(src)
            (tmp_path / "config.h").write_text("#pragma once\n#define XSYSTEM35_SDL_VERSION 2\n")
            cmd = [
                "cc", "-std=gnu11", "-O2", "-Wall",
                f"-I{tmp_path}",
                f"-I{XS35 / 'src'}",
                f"-I{XS35 / 'src/microui'}",
                str(src_path),
                *pkg_flags("sdl2"),
                "-o", str(exe_path),
            ]
            subprocess.run(cmd, check=True)
            res = subprocess.run([str(exe_path), str(save_dir), str(ini_path)],
                                 capture_output=True, text=True, check=True)
            self.assertIn("ALL_XS35_VOLUME_TESTS_PASSED", res.stdout)

    def test_xsystem4_quicksave_container_exact_ip_and_safety_guards(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            save_dir = tmp_path / "SaveData"
            save_dir.mkdir()
            src_path = tmp_path / "test_xs4_quicksave.c"
            exe_path = tmp_path / "test_xs4_quicksave"

            src = r'''
#define _GNU_SOURCE
#define VM_PRIVATE
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL.h>
#include <zlib.h>

#include "system4.h"
#include "system4/ain.h"
#include "system4/buffer.h"
#include "system4/cg.h"
#include "system4/file.h"
#include "system4/instructions.h"
#include "system4/little_endian.h"
#include "system4/savefile.h"
#include "system4/string.h"
#include "system4/utfsjis.h"

#include "audio.h"
#include "cJSON.h"
#include "gfx/gfx.h"
#include "hll/CharSpriteManager.h"
#include "input.h"
#include "modifier.h"
#include "parts.h"
#include "quicksave.h"
#include "sact.h"
#include "savedata.h"
#include "scene.h"
#include "vm.h"
#include "vm/heap.h"
#include "vm/page.h"
#include "xsystem4.h"

// Minimal VM globals expected by resume.c and quicksave.c
struct config config;
struct ain *ain;
union vm_value *stack = NULL;
int32_t stack_ptr = 0;
struct function_call call_stack[4096];
int32_t call_stack_ptr = 0;
size_t instr_ptr = 0;
bool dg_callbegin_pending = false;
bool game_evenicle_rance_cn = false;
bool scene_is_dirty = false;

static bool stub_movie_playing = false;
static bool stub_parts_init = false;
static bool stub_sact_loaded = false;
static bool stub_bgm_loaded = false;
static bool stub_wav_emit = true;
static bool stub_wav_loaded = false;
static bool stub_wav_null_called = false;
static int stub_wav_recovered_count = 0;
static int stub_wav_recovered_ch[8];
static int stub_wav_recovered_link[8];
static char stub_wav_recovered_file[8][64];
static int stub_wav_recovered_rev[8];
static int stub_wav_recovered_vol[8];
static int stub_modifier_globals_loaded = 0;
static int stub_key_cleared = 0;
static bool stub_ctrl_skip = true;
static Texture stub_main_surface = { .handle = 0, .w = 0, .h = 0 };

void _vm_error(const char *fmt, ...) {
    fprintf(stderr, "UNEXPECTED VM_ERROR: %s\n", fmt);
    abort();
}
void vm_stack_ensure(size_t needed) {
    static size_t cap = 0;
    if (needed <= cap) return;
    size_t ncap = needed < 256 ? 256 : needed * 2;
    stack = xrealloc(stack, ncap * sizeof(union vm_value));
    cap = ncap;
}
void vm_delegate_reset_call_stack(void) {}
void vm_delegate_on_remove(struct page *page, int index) { (void)page; (void)index; }
int vm_delegate_collect_native_cursors(struct vm_native_dg_cursor *out, int max_count) {
    (void)out; (void)max_count; return 0;
}
void vm_delegate_analyze_resumed_frames(uint32_t top_ip) { (void)top_ip; }
void vm_call(int fno, int struct_page) { (void)fno; (void)struct_page; }
union vm_value stack_pop(void) { return stack_ptr > 0 ? stack[--stack_ptr] : vm_int(0); }
union vm_value vm_copy(union vm_value v, enum ain_data_type type) { (void)type; return v; }
int vm_capture_environment(int function) { (void)function; return -1; }
struct page *v12_array_new(const struct ain_type *element, int count, bool construct) {
    (void)element; (void)count; (void)construct; return NULL;
}
int save_find_struct(const char *name) { return ain_get_struct(ain, (char *)name); }
int save_find_functype(const char *name) { return ain_get_functype(ain, (char *)name); }
int save_find_delegate(const char *name) { return ain_get_delegate(ain, (char *)name); }
int save_find_enum(const char *name) { (void)name; return -1; }
int save_symbol_similarity(const char *a, const char *b) { return (a && b && strcmp(a, b) == 0) ? 100 : 0; }
int save_text_gbk_bias(const char *s) { (void)s; return 0; }
bool save_text_looks_like_utf8_cjk(const char *s, size_t len) { (void)s; (void)len; return false; }
void modifier_on_config_loaded(void) {}
void modifier_on_globals_loaded(void) { stub_modifier_globals_loaded++; }
char *savedir_path(const char *path) {
    size_t n = strlen(config.save_dir) + strlen(path) + 2;
    char *out = xmalloc(n);
    snprintf(out, n, "%s/%s", config.save_dir, path);
    return out;
}
char *gamedir_path(const char *path) {
    size_t n = strlen(config.save_dir) + strlen(path) + 2;
    char *out = xmalloc(n);
    snprintf(out, n, "%s/%s", config.save_dir, path);
    return out;
}
const char *display_utf0(const char *s) { return s ? s : ""; }
const char *display_sjis0(const char *s) { return s ? s : ""; }
int save_json(const char *filename, cJSON *json) { (void)filename; (void)json; return 0; }
bool save_names_equal(const char *a, const char *b) { return a && b && strcmp(a, b) == 0; }
bool save_symbols_equal(const char *a, const char *b) { return a && b && strcmp(a, b) == 0; }
bool save_is_strict_utf8(const char *s, size_t len) { (void)s; (void)len; return true; }
struct string *save_decode_utf8_vm_string(const char *s, size_t len) { return make_string(s, len); }
struct string *save_decode_vm_string(const char *s, size_t len, bool gbk) { (void)gbk; return make_string(s, len); }
bool save_symbol_prefix_equal(const char *a, const char *b, size_t n) { (void)a; (void)b; (void)n; return false; }

FILE *atomic_save_open(const char *path, const char *mode, char **tmp_path_out) {
    char *slash = strrchr(path, '/');
    if (slash) {
        size_t dlen = (size_t)(slash - path);
        char *dir = xmalloc(dlen + 1);
        memcpy(dir, path, dlen);
        dir[dlen] = '\0';
        mkdir_p(dir);
        free(dir);
    }
    size_t n = strlen(path) + 16;
    char *tmp = xmalloc(n);
    snprintf(tmp, n, "%s.tmp", path);
    FILE *fp = fopen(tmp, mode);
    if (!fp) { free(tmp); return NULL; }
    *tmp_path_out = tmp;
    return fp;
}
bool atomic_save_commit(FILE *fp, const char *path, char *tmp_path, bool keep_backup) {
    (void)keep_backup;
    if (fclose(fp) != 0) { remove(tmp_path); free(tmp_path); return false; }
    bool ok = (rename(tmp_path, path) == 0);
    if (!ok) remove(tmp_path);
    free(tmp_path);
    return ok;
}
void atomic_save_abort(FILE *fp, char *tmp_path) {
    if (fp) fclose(fp);
    if (tmp_path) { remove(tmp_path); free(tmp_path); }
}

bool input_is_movie_playing(void) { return stub_movie_playing; }
void input_set_touch_ctrl_skip(bool enabled) { stub_ctrl_skip = enabled; }
void key_clear_flag(bool no_ctrl) { (void)no_ctrl; stub_key_cleared++; }

bool parts_is_initialized(void) { return stub_parts_init; }
bool parts_has_back_scene(void) { return false; }
bool PE_Save(struct page **buffer) { (void)buffer; return false; }
bool PE_Load(struct page **buffer) { (void)buffer; return true; }
bool PE_SaveBackScene(struct page **buffer) { (void)buffer; return false; }
bool PE_LoadBackScene(struct page **buffer) { (void)buffer; return true; }
void PE_ClearBackScene(void) {}
void PE_UpdateComponent(int t) { (void)t; }
void parts_engine_dirty(void) {}

bool CharSpriteManager_HasActive(void) { return false; }
bool CharSpriteManager_Save(struct page **iarray) { (void)iarray; return false; }
bool CharSpriteManager_Load(struct page **iarray) { (void)iarray; return true; }
void CharSpriteManager_Rebuild(void) {}
void CharSpriteManager_Clear(void) {}

bool stoat_multisprite_has_active(void) { return false; }
struct page *stoat_multisprite_quicksave_page(void) { return NULL; }
bool stoat_multisprite_quickload_page(struct page *p) { (void)p; return true; }

uint8_t *sact_quicksave_write(size_t *len_out) {
    uint8_t *buf = xmalloc(8);
    memcpy(buf, "SACTDATA", 8);
    *len_out = 8;
    return buf;
}
bool sact_quickload_read(const uint8_t *data, size_t len) {
    stub_sact_loaded = (data && len == 8 && memcmp(data, "SACTDATA", 8) == 0);
    return stub_sact_loaded;
}

uint8_t *scene_quicksave_wp(size_t *len_out) { *len_out = 0; return NULL; }
bool scene_quickload_wp(const uint8_t *data, size_t len) { (void)data; (void)len; return true; }
void scene_render(void) {}

uint8_t *audio_quicksave_bgm(size_t *len_out) {
    uint8_t *buf = xmalloc(8);
    memcpy(buf, "BGMDATA1", 8);
    *len_out = 8;
    return buf;
}
bool audio_quickload_bgm(const uint8_t *data, size_t len) {
    stub_bgm_loaded = (data && len == 8 && memcmp(data, "BGMDATA1", 8) == 0);
    return stub_bgm_loaded;
}
uint8_t *audio_quicksave_wav(size_t *len_out) {
    if (!stub_wav_emit) {
        *len_out = 0;
        return NULL;
    }
    uint8_t *buf = xmalloc(8);
    memcpy(buf, "WAVDATA1", 8);
    *len_out = 8;
    return buf;
}
bool audio_quickload_wav(const uint8_t *data, size_t len) {
    if (!data && len == 0) {
        stub_wav_null_called = true;
        return true;
    }
    stub_wav_loaded = (data && len == 8 && memcmp(data, "WAVDATA1", 8) == 0);
    return stub_wav_loaded;
}
bool wav_exists(int no) { return no == 42; }
int wav_prepare(int id, int no) {
    if (no != 42 || stub_wav_recovered_count >= 8) return 0;
    int k = stub_wav_recovered_count++;
    stub_wav_recovered_ch[k] = id;
    stub_wav_recovered_link[k] = no;
    stub_wav_recovered_file[k][0] = '\0';
    stub_wav_recovered_rev[k] = 0;
    stub_wav_recovered_vol[k] = 100;
    return 1;
}
int wav_prepare_from_file(int id, char *filename) {
    if (!filename || !filename[0] || stub_wav_recovered_count >= 8) return 0;
    int k = stub_wav_recovered_count++;
    stub_wav_recovered_ch[k] = id;
    stub_wav_recovered_link[k] = 0;
    snprintf(stub_wav_recovered_file[k], sizeof(stub_wav_recovered_file[k]), "%s", filename);
    stub_wav_recovered_rev[k] = 0;
    stub_wav_recovered_vol[k] = 100;
    return 1;
}
int wav_reverse_LR(int id) {
    for (int k = 0; k < stub_wav_recovered_count; k++) {
        if (stub_wav_recovered_ch[k] == id) { stub_wav_recovered_rev[k] = 1; return 1; }
    }
    return 0;
}
int wav_fade(int id, int time, int volume, bool stop) {
    (void)time; (void)stop;
    for (int k = 0; k < stub_wav_recovered_count; k++) {
        if (stub_wav_recovered_ch[k] == id) { stub_wav_recovered_vol[k] = volume; return 1; }
    }
    return 0;
}
uint8_t *kiwi_v12_quicksave_sounds(size_t *len_out) { *len_out = 0; return NULL; }
bool kiwi_v12_quickload_sounds(const uint8_t *data, size_t len) { (void)data; (void)len; return true; }

Texture *gfx_main_surface(void) { return &stub_main_surface; }
void gfx_init_texture_rgb(struct texture *t, int w, int h, SDL_Color c) { (void)t; (void)w; (void)h; (void)c; }
void gfx_copy_stretch(struct texture *d, int dx, int dy, int dw, int dh, struct texture *s, int sx, int sy, int sw, int sh) {
    (void)d; (void)dx; (void)dy; (void)dw; (void)dh; (void)s; (void)sx; (void)sy; (void)sw; (void)sh;
}
int gfx_save_texture(Texture *t, const char *path, enum cg_type fmt) { (void)t; (void)path; (void)fmt; return 0; }
void gfx_delete_texture(struct texture *t) { (void)t; }

// Minimal SDL sync stubs
SDL_mutex *SDL_CreateMutex(void) { return (SDL_mutex *)1; }
SDL_cond *SDL_CreateCond(void) { return (SDL_cond *)1; }
int SDL_LockMutex(SDL_mutex *m) { (void)m; return 0; }
int SDL_UnlockMutex(SDL_mutex *m) { (void)m; return 0; }
int SDL_CondBroadcast(SDL_cond *c) { (void)c; return 0; }
int SDL_CondWaitTimeout(SDL_cond *c, SDL_mutex *m, Uint32 ms) { (void)c; (void)m; (void)ms; return 0; }
void SDL_AtomicLock(SDL_SpinLock *l) { (void)l; }
void SDL_AtomicUnlock(SDL_SpinLock *l) { (void)l; }
Uint64 SDL_GetTicks64(void) { return 1000; }

// Include real heap/page/resume/quicksave
#include "heap.c"
#include "page.c"
#include "resume.c"
#include "quicksave.c"

static void build_test_ain(void) {
    ain = ain_new(12, 0);
    ain->nr_globals = 4;
    ain->globals = xcalloc(4, sizeof(struct ain_variable));
    ain->globals[0].name = strdup("g_gold");
    ain->globals[0].type.data = AIN_INT;
    ain->globals[1].name = strdup("g_hero");
    ain->globals[1].type.data = AIN_STRING;
    ain->globals[2].name = strdup("g_snd_arc");
    ain->globals[2].type.data = AIN_STRUCT;
    ain->globals[2].type.struc = 0;
    ain->globals[3].name = strdup("g_snd_file");
    ain->globals[3].type.data = AIN_STRUCT;
    ain->globals[3].type.struc = 0;

    ain->nr_structures = 1;
    ain->structures = xcalloc(1, sizeof(struct ain_struct));
    ain->structures[0].name = strdup("CSactSoundData");
    ain->structures[0].nr_members = 6;
    ain->structures[0].members = xcalloc(6, sizeof(struct ain_variable));
    ain->structures[0].members[0].name = strdup("m_nLinkNum");
    ain->structures[0].members[0].type.data = AIN_INT;
    ain->structures[0].members[1].name = strdup("m_bReverseLR");
    ain->structures[0].members[1].type.data = AIN_BOOL;
    ain->structures[0].members[2].name = strdup("m_nVolume");
    ain->structures[0].members[2].type.data = AIN_INT;
    ain->structures[0].members[3].name = strdup("m_sFileName");
    ain->structures[0].members[3].type.data = AIN_STRING;
    ain->structures[0].members[4].name = strdup("m_nUnprepareMark");
    ain->structures[0].members[4].type.data = AIN_INT;
    ain->structures[0].members[5].name = strdup("m_nChannel");
    ain->structures[0].members[5].type.data = AIN_INT;

    // 1 function "main" with:
    //   0: FUNC (6 bytes)
    //   6: PUSH 10 (6 bytes)   <-- exact save IP!
    //  12: PUSH 20 (6 bytes)
    //  18: ADD (2 bytes)
    //  20: ENDFUNC (6 bytes)
    ain->code_size = 26;
    ain->code = xcalloc(1, ain->code_size);
    LittleEndian_putW(ain->code, 0, FUNC);
    LittleEndian_putDW(ain->code, 2, 0);
    LittleEndian_putW(ain->code, 6, PUSH);
    LittleEndian_putDW(ain->code, 8, 10);
    LittleEndian_putW(ain->code, 12, PUSH);
    LittleEndian_putDW(ain->code, 14, 20);
    LittleEndian_putW(ain->code, 18, ADD);
    LittleEndian_putW(ain->code, 20, ENDFUNC);
    LittleEndian_putDW(ain->code, 22, 0);

    int main_fno = ain_add_function(ain, "main");
    ain->functions[main_fno].address = 6;
    ain->functions[main_fno].crc = 0x12345678;
    ain->functions[main_fno].nr_vars = 1;
    ain->functions[main_fno].vars = xcalloc(1, sizeof(struct ain_variable));
    ain->functions[main_fno].vars[0].name = strdup("local_hp");
    ain->functions[main_fno].vars[0].type.data = AIN_INT;
    ain->main = main_fno;
    ain->alloc = -1;
}

int main(int argc, char **argv) {
    assert(argc == 2);
    config.save_dir = strdup(argv[1]);
    config.game_name = strdup("TestGame");
    build_test_ain();
    initialize_instructions(ain->version);
    heap_init();
    vm_stack_ensure(64);

    // Initialize globals at slot 0 (just like vm_init_globals) and main local frame
    struct page *globals = alloc_page(GLOBAL_PAGE, 0, 4);
    heap[0].ref = 1;
    heap[0].type = VM_PAGE;
    heap[0].page = globals;
    globals->values[0].i = 12345;
    int str_slot = heap_alloc_string(make_string("Rance", 5));
    globals->values[1].i = str_slot;

    // Live CSactSoundData structs mirroring Rance 06 cached SE channels (ch 14 archive, ch 15 file)
    struct page *snd_arc = alloc_page(STRUCT_PAGE, 0, 6);
    snd_arc->values[0].i = 42;
    snd_arc->values[1].i = 1;
    snd_arc->values[2].i = 75;
    snd_arc->values[3].i = heap_alloc_string(make_string("", 0));
    snd_arc->values[4].i = 0;
    snd_arc->values[5].i = 14;
    globals->values[2].i = heap_alloc_page(snd_arc);

    struct page *snd_file = alloc_page(STRUCT_PAGE, 0, 6);
    snd_file->values[0].i = -1;
    snd_file->values[1].i = 0;
    snd_file->values[2].i = 60;
    snd_file->values[3].i = heap_alloc_string(make_string("se/hit.wav", 10));
    snd_file->values[4].i = 0;
    snd_file->values[5].i = 15;
    globals->values[3].i = heap_alloc_page(snd_file);

    struct page *locals = alloc_page(LOCAL_PAGE, ain->main, 1);
    locals->values[0].i = 888;
    int local_slot = heap_alloc_page(locals);

    call_stack_ptr = 1;
    call_stack[0] = (struct function_call) {
        .fno = ain->main,
        .call_address = 0,
        .return_address = -1,
        .page_slot = local_slot,
        .struct_page = -1,
        .has_struct_page = true,
    };

    stack_ptr = 0;
    stack_push_value(vm_int(42));
    stack_push_value(vm_int(99));

    // Position instr_ptr right at the 6-byte PUSH instruction at offset 6
    instr_ptr = 6;

    // 1. Save slot 1
    uint64_t ts = 0;
    char err[128] = {0};
    assert(quicksave_write_slot_now(1, &ts, err, sizeof(err)));
    assert(ts > 0);

    // Verify list JSON reports slot 1 present and compatible
    char *list1 = quicksave_list_json();
    cJSON *lj1 = cJSON_Parse(list1);
    assert(lj1 != NULL);
    assert(cJSON_IsTrue(cJSON_GetObjectItem(lj1, "supported")));
    cJSON *slots = cJSON_GetObjectItem(lj1, "slots");
    assert(cJSON_GetArraySize(slots) == QUICKSAVE_MAX_SLOTS);
    cJSON *s0 = cJSON_GetArrayItem(slots, 0);
    assert(cJSON_IsTrue(cJSON_GetObjectItem(s0, "exists")));
    assert(cJSON_IsTrue(cJSON_GetObjectItem(s0, "compatible")));
    cJSON *s1 = cJSON_GetArrayItem(slots, 1);
    assert(cJSON_IsFalse(cJSON_GetObjectItem(s1, "exists")));
    cJSON_Delete(lj1);
    free(list1);

    // 2. Mutate live VM state & advance instr_ptr to a different instruction
    heap[0].page->values[0].i = 99999;
    heap_string_assign(heap[0].page->values[1].i, make_string("Mutated", 7));
    heap[call_stack[0].page_slot].page->values[0].i = 1;
    stack_ptr = 0;
    instr_ptr = 12; // PUSH 20 (6-byte opcode!)

    // 3. Quickload slot 1: MUST restore exact instr_ptr == 6 (NOT 6-6=0 or 6+6=12!)
    stub_sact_loaded = false;
    stub_bgm_loaded = false;
    stub_wav_loaded = false;
    stub_wav_null_called = false;
    stub_ctrl_skip = true;
    stub_key_cleared = 0;
    stub_modifier_globals_loaded = 0;
    if (!quicksave_load_slot_now(1, err, sizeof(err))) {
        fprintf(stderr, "quicksave_load_slot_now(1) failed: %s\n", err);
        abort();
    }

    assert(instr_ptr == 6);
    assert(heap[0].page->values[0].i == 12345);
    assert(strcmp(heap_get_string(heap[0].page->values[1].i)->text, "Rance") == 0);
    assert(call_stack_ptr == 1);
    assert(heap[call_stack[0].page_slot].page->values[0].i == 888);
    assert(stack_ptr == 2);
    assert(stack[0].i == 42 && stack[1].i == 99);
    assert(stub_sact_loaded);
    assert(stub_bgm_loaded);
    assert(stub_wav_loaded);
    assert(!stub_wav_null_called);
    assert(!stub_ctrl_skip);
    assert(stub_key_cleared == 1);
    assert(stub_modifier_globals_loaded == 1);

    // 3b. Legacy .ahqs slot without optional "WAV " chunk still loads cleanly AND
    //     recovers live SACT2 CSactSoundData channels (ch 14 archive + ch 15 file)
    stub_wav_emit = false;
    assert(quicksave_write_slot_now(4, &ts, err, sizeof(err)));
    stub_wav_emit = true;
    stub_wav_loaded = false;
    stub_wav_null_called = false;
    stub_wav_recovered_count = 0;
    assert(quicksave_load_slot_now(4, err, sizeof(err)));
    assert(!stub_wav_loaded);
    assert(stub_wav_null_called);
    assert(stub_wav_recovered_count == 2);
    bool saw_ch14 = false, saw_ch15 = false;
    for (int k = 0; k < stub_wav_recovered_count; k++) {
        if (stub_wav_recovered_ch[k] == 14) {
            assert(stub_wav_recovered_link[k] == 42);
            assert(stub_wav_recovered_rev[k] == 1);
            assert(stub_wav_recovered_vol[k] == 75);
            saw_ch14 = true;
        } else if (stub_wav_recovered_ch[k] == 15) {
            assert(stub_wav_recovered_link[k] == 0);
            assert(strstr(stub_wav_recovered_file[k], "se/hit.wav") != NULL);
            assert(stub_wav_recovered_rev[k] == 0);
            assert(stub_wav_recovered_vol[k] == 60);
            saw_ch15 = true;
        }
    }
    assert(saw_ch14 && saw_ch15);

    // Modern slot WITH "WAV " chunk must NOT double-run legacy CSactSoundData recovery
    stub_wav_recovered_count = 0;
    assert(quicksave_load_slot_now(1, err, sizeof(err)));
    assert(stub_wav_loaded);
    assert(stub_wav_recovered_count == 0);
    assert(stub_wav_null_called);

    // 4. Safety Guard: Movie playback blocks save & load cleanly
    stub_movie_playing = true;
    assert(!quicksave_write_slot_now(2, NULL, err, sizeof(err)));
    assert(strcmp(err, "movie_playing") == 0);
    assert(!quicksave_load_slot_now(1, err, sizeof(err)));
    assert(strcmp(err, "movie_playing") == 0);
    stub_movie_playing = false;

    // 5. Safety Guard: AIN signature mismatch rejects load WITHOUT mutating live state!
    heap[0].page->values[0].i = 77777;
    ain->nr_globals = 3; // change signature
    assert(!quicksave_load_slot_now(1, err, sizeof(err)));
    assert(strcmp(err, "ain_mismatch") == 0);
    assert(heap[0].page->values[0].i == 77777); // live state untouched!

    char *list_mismatch = quicksave_list_json();
    cJSON *ljm = cJSON_Parse(list_mismatch);
    cJSON *sm0 = cJSON_GetArrayItem(cJSON_GetObjectItem(ljm, "slots"), 0);
    assert(cJSON_IsTrue(cJSON_GetObjectItem(sm0, "exists")));
    assert(cJSON_IsFalse(cJSON_GetObjectItem(sm0, "compatible")));
    cJSON_Delete(ljm);
    free(list_mismatch);
    ain->nr_globals = 2; // restore signature

    // 6. Safety Guard: Corrupt / truncated files fail cleanly without crash or mutation
    {
        char *p2 = qs_slot_path(2, ".ahqs");
        FILE *fp = fopen(p2, "wb");
        assert(fp != NULL);
        fwrite("AHQS\x01\x00\x00\x00trunc", 1, 13, fp);
        fclose(fp);
        free(p2);
        assert(!quicksave_load_slot_now(2, err, sizeof(err)));
        assert(heap[0].page->values[0].i == 77777);

        // Save valid slot 3 then flip a byte inside its compressed chunk
        assert(quicksave_write_slot_now(3, NULL, err, sizeof(err)));
        char *p3 = qs_slot_path(3, ".ahqs");
        size_t sz = 0;
        uint8_t *raw = file_read(p3, &sz);
        assert(raw && sz > 48);
        raw[sz - 5] ^= 0xff;
        fp = fopen(p3, "wb");
        assert(fp != NULL);
        fwrite(raw, 1, sz, fp);
        fclose(fp);
        free(raw);
        free(p3);
        assert(!quicksave_load_slot_now(3, err, sizeof(err)));
        assert(strcmp(err, "decompress_failed") == 0);
        assert(heap[0].page->values[0].i == 77777);
    }

    // 7. Delete slot 1 removes state + meta
    char *del_json = quicksave_delete_json(1);
    cJSON *dj = cJSON_Parse(del_json);
    assert(cJSON_IsTrue(cJSON_GetObjectItem(dj, "ok")));
    cJSON_Delete(dj);
    free(del_json);

    assert(!quicksave_load_slot_now(1, err, sizeof(err)));
    assert(strcmp(err, "slot_empty") == 0);

    // 8. Verify 10-slot capacity (slot 10 valid, slot 11 rejected)
    assert(QUICKSAVE_MAX_SLOTS == 10);
    assert(quicksave_write_slot_now(10, &ts, err, sizeof(err)));
    assert(quicksave_load_slot_now(10, err, sizeof(err)));
    char *del10 = quicksave_delete_json(10);
    cJSON *dj10 = cJSON_Parse(del10);
    assert(dj10 && cJSON_IsTrue(cJSON_GetObjectItem(dj10, "ok")));
    cJSON_Delete(dj10);
    free(del10);
    assert(!quicksave_write_slot_now(11, NULL, err, sizeof(err)));
    assert(strcmp(err, "invalid_slot") == 0);

    printf("ALL_XS4_QUICKSAVE_TESTS_PASSED\n");
    return 0;
}
'''
            src_path.write_text(src)
            cmd = [
                "cc", "-std=gnu11", "-O2", "-Wall",
                f"-I{XS4 / 'include'}", f"-I{XS4 / 'src'}", f"-I{LIBSYS4_INC}",
                str(src_path),
                str(XS4 / "src/cJSON.c"),
                str(LIBSYS4_SRC / "ain.c"),
                str(LIBSYS4_SRC / "buffer.c"),
                str(LIBSYS4_SRC / "file.c"),
                str(LIBSYS4_SRC / "hashtable.c"),
                str(LIBSYS4_SRC / "instructions.c"),
                str(LIBSYS4_SRC / "mt19937int.c"),
                str(LIBSYS4_SRC / "savefile.c"),
                str(LIBSYS4_SRC / "string.c"),
                str(LIBSYS4_SRC / "system.c"),
                str(LIBSYS4_SRC / "utfsjis.c"),
                str(LIBSYS4_SRC / "zlib.c"),
                *pkg_flags("sdl2"),
                "-lz", "-lm", "-lpthread",
                "-o", str(exe_path),
            ]
            subprocess.run(cmd, check=True)
            res = subprocess.run([str(exe_path), str(save_dir)],
                                 capture_output=True, text=True)
            self.assertEqual(res.returncode, 0, f"stdout={res.stdout}\nstderr={res.stderr}")
            self.assertIn("ALL_XS4_QUICKSAVE_TESTS_PASSED", res.stdout)

    def test_sact_sound_stop_and_wav_quicksave_roundtrip(self):
        """Regression test for Rance 06 '!SACT.Sound_Stop(9)' crash:
        1. wav_stop / bgm_stop / wav_stop_fade / bgm_stop_fade are idempotent (return 1)
           on unprepared valid channels (id >= 0) while rejecting negative IDs (return 0).
        2. audio_quicksave_wav / audio_quickload_wav preserve prepared & playing WAV channels
           (archive-numbered, Rance 9 named '%05d', and loose-file channels) across quickload's
           audio_reset(), without re-playing or seeking stopped cached SEs.
        """
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            wav_path = tmp_path / "se_sample.wav"
            wav_collide_path = tmp_path / "se_collide.wav"
            write_constant_wav(wav_path, 0.25, frames=16384)
            write_constant_wav(wav_collide_path, 0.25, frames=8192)
            src_path = tmp_path / "test_xs4_wav_qs.c"
            exe_path = tmp_path / "test_xs4_wav_qs"

            src = r'''
#define _GNU_SOURCE
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL.h>
#include <sndfile.h>

#include "system4.h"
#include "system4/archive.h"
#include "system4/buffer.h"
#include "system4/file.h"
#include "system4/string.h"
#include "system4/utfsjis.h"
#include "asset_manager.h"
#include "audio.h"
#include "id_pool.h"
#include "mixer.h"
#include "xsystem4.h"

struct config config;
struct ain *ain;
bool game_rance10, game_dohnadohna, game_evenicle2, game_rance03, game_ixseal;
bool game_okusama, game_haharanman, game_night_remaster, game_tsumamigui3_jun, game_tsumamigui3_ntr;
bool game_escalayer_reboot, game_tsumamigui3, game_maman;

static uint8_t *g_wav_bytes = NULL;
static size_t g_wav_len = 0;
static uint8_t *g_collide_bytes = NULL;
static size_t g_collide_len = 0;
static bool g_supports_name = true;
static bool g_fail_numeric_lookup = false;
static int g_colliding_id_lookups = 0;
static bool g_fail_audio_open = false;
static int g_audio_open_calls = 0;

int SDL_InitSubSystem(Uint32 flags) { (void)flags; return 0; }
SDL_AudioDeviceID SDL_OpenAudioDevice(const char *dev, int cap, const SDL_AudioSpec *want,
                                      SDL_AudioSpec *have, int allowed) {
    (void)dev; (void)cap; (void)allowed;
    g_audio_open_calls++;
    if (g_fail_audio_open)
        return 0;
    if (have) *have = *want;
    return 2;
}
void SDL_PauseAudioDevice(SDL_AudioDeviceID dev, int pause) { (void)dev; (void)pause; }
void SDL_CloseAudioDevice(SDL_AudioDeviceID dev) { (void)dev; }
void SDL_LockAudioDevice(SDL_AudioDeviceID dev) { (void)dev; }
void SDL_UnlockAudioDevice(SDL_AudioDeviceID dev) { (void)dev; }
const char *SDL_GetError(void) { return ""; }
Uint32 SDL_GetTicks(void) { return 0; }

void bgi_read(const char *path) { (void)path; }
struct bgi *bgi_get(int no) { (void)no; return NULL; }
void wai_load(const char *path) { (void)path; }
struct wai *wai_get(int no) { (void)no; return NULL; }
const char *display_utf0(const char *s) { return s ? s : ""; }
const char *display_sjis0(const char *s) { return s ? s : ""; }

static void mem_free_data(struct archive_data *d) {
    free(d->data);
    free(d);
}
static struct archive_ops mem_ar_ops = { .free_data = mem_free_data };
static struct archive mem_ar = { .ops = &mem_ar_ops };

static struct archive_data *make_mem_asset_buf(int no, const uint8_t *buf, size_t len) {
    struct archive_data *d = xcalloc(1, sizeof(*d));
    d->archive = &mem_ar;
    d->no = no;
    d->size = len;
    d->data = xmalloc(len);
    memcpy(d->data, buf, len);
    return d;
}

bool asset_exists(enum asset_type t, int no) {
    if (g_fail_numeric_lookup)
        return false;
    if (t == ASSET_SOUND)
        return no == 42 || no == 108 || no == 777;
    if (t == ASSET_BGM)
        return no == 11 || no == 888;
    return false;
}

bool asset_supports_name(enum asset_type t) {
    (void)t;
    return g_supports_name;
}

struct archive_data *asset_get(enum asset_type t, int no) {
    if (!asset_exists(t, no))
        return NULL;
    // Simulate AFA index collision: numeric lookup for 777/888 succeeds with a DIFFERENT
    // 8192-frame asset, whereas named lookup "00777"/"00888" returns the 16384-frame asset!
    if ((t == ASSET_SOUND && no == 777) || (t == ASSET_BGM && no == 888)) {
        g_colliding_id_lookups++;
        return make_mem_asset_buf(no, g_collide_bytes, g_collide_len);
    }
    return make_mem_asset_buf(no, g_wav_bytes, g_wav_len);
}

struct archive_data *asset_get_by_name(enum asset_type t, const char *name, int *id) {
    (void)id;
    if (!g_supports_name) {
        // Mirror asset_manager.c ERROR("get_by_name not supported on this archive type")
        fprintf(stderr, "FATAL: asset_get_by_name called on ALD archive without name support!\n");
        abort();
    }
    if (t == ASSET_SOUND && name && strcmp(name, "00777") == 0)
        return make_mem_asset_buf(-1, g_wav_bytes, g_wav_len);
    if (t == ASSET_BGM && name && strcmp(name, "00888") == 0)
        return make_mem_asset_buf(-1, g_wav_bytes, g_wav_len);
    return NULL;
}

#include "audio_mixer.c"
#include "audio.c"

int main(int argc, char **argv) {
    assert(argc == 3);
    const char *loose_wav = argv[1];
    g_wav_bytes = file_read(loose_wav, &g_wav_len);
    g_collide_bytes = file_read(argv[2], &g_collide_len);
    assert(g_wav_bytes && g_wav_len > 44);
    assert(g_collide_bytes && g_collide_len > 44);

    config.default_volume = 100;
    audio_init();

    // 1. SACT2 idempotent stop semantics: unprepared valid channels return 1; negative IDs return 0
    assert(wav_stop(9) == 1);
    assert(wav_stop(0) == 1);
    assert(bgm_stop(2) == 1);
    assert(wav_stop_fade(9) == 1);
    assert(bgm_stop_fade(2) == 1);
    assert(wav_stop(-1) == 0);
    assert(bgm_stop(-1) == 0);
    assert(wav_stop_fade(-1) == 0);
    assert(bgm_stop_fade(-1) == 0);

    // 2. ALD archive test (no get_by_name support):
    //    - Numeric BGM emits v1 format (backward-compatible 36-byte records).
    //    - Missing/unreadable numeric BGM & WAV during quickload skip cleanly without
    //      ever invoking asset_get_by_name (which would fatally ERROR on ALD archives!).
    g_supports_name = false;
    assert(bgm_prepare(0, 11) == 1);
    assert(bgm_play(0) == 1);
    assert(wav_prepare(9, 42) == 1);
    size_t ald_bgm_len = 0, ald_wav_len = 0;
    uint8_t *ald_bgm_blob = audio_quicksave_bgm(&ald_bgm_len);
    uint8_t *ald_wav_blob = audio_quicksave_wav(&ald_wav_len);
    assert(ald_bgm_blob && ald_bgm_len == 8 + 36); // v1 format preserved!
    assert(ald_bgm_blob[0] == 1);                  // version == 1
    assert(ald_wav_blob && ald_wav_len > 8);

    g_fail_numeric_lookup = true;
    assert(audio_quickload_bgm(ald_bgm_blob, ald_bgm_len));
    assert(id_pool_get(&bgm, 0) == NULL);
    assert(audio_quickload_wav(ald_wav_blob, ald_wav_len));
    assert(id_pool_get(&wav, 9) == NULL);
    g_fail_numeric_lookup = false;
    free(ald_bgm_blob);
    free(ald_wav_blob);

    // 3. Prepare diverse WAV & BGM channels matching Rance 06 / Sengoku Rance / Rance 9 usage:
    g_supports_name = true;
    g_colliding_id_lookups = 0;

    // ch 9: prepared-but-stopped cached SE (exact Rance 06 crash scenario!)
    assert(wav_prepare(9, 42) == 1);
    assert(channel_get_source(id_pool_get(&wav, 9)) == CHANNEL_SOURCE_ARCHIVE_ID);
    assert(wav_fade(9, 0, 75, false) == 1);
    assert(wav_reverse_LR(9) == 1);
    assert(channel_seek_sample(id_pool_get(&wav, 9), 2000) == 1);
    assert(!wav_is_playing(9));

    // ch 3: actively playing looping SE
    assert(wav_prepare(3, 108) == 1);
    assert(wav_set_loop_count(3, 0) == 1);
    assert(channel_set_loop_start_pos(id_pool_get(&wav, 3), 100) == 1);
    assert(channel_set_loop_end_pos(id_pool_get(&wav, 3), 4000) == 1);
    assert(wav_fade(3, 0, 60, false) == 1);
    assert(channel_seek_sample(id_pool_get(&wav, 3), 1024) == 1);
    assert(wav_play(3) == 1);
    assert(wav_is_playing(3));

    // ch 4: actively playing + paused SE
    assert(wav_prepare(4, 108) == 1);
    assert(wav_play(4) == 1);
    assert(wav_pause(4) == 1);
    assert(wav_is_playing(4) && wav_is_paused(4));

    // ch 5: loose-file SE prepared via wav_prepare_from_file
    assert(wav_prepare_from_file(5, (char *)loose_wav) == 1);
    assert(channel_get_source(id_pool_get(&wav, 5)) == CHANNEL_SOURCE_FILE);
    assert(wav_fade(5, 0, 50, false) == 1);

    // ch 6: named Rance 9 SE prepared via wav_prepare_by_name (collides with numeric ID 777!)
    assert(wav_prepare_by_name(6, 777, "00777") == 1);
    assert(channel_get_source(id_pool_get(&wav, 6)) == CHANNEL_SOURCE_ARCHIVE_NAME);
    assert(channel_get_data_no(id_pool_get(&wav, 6)) == 777);
    assert(channel_get_sample_length(id_pool_get(&wav, 6)) == 16384);

    // ch 7: external custom-archive SE prepared via wav_prepare_from_archive_data (must NOT be mis-saved!)
    {
        struct archive_data *ext = make_mem_asset_buf(42, g_collide_bytes, g_collide_len);
        assert(wav_prepare_from_archive_data(7, AUDIO_NO_METADATA, ext) == 1);
        assert(channel_get_source(id_pool_get(&wav, 7)) == CHANNEL_SOURCE_NONE);
    }

    // BGM ch 0: named Rance 9 BGM prepared via bgm_prepare_by_name (collides with numeric ID 888!)
    assert(bgm_prepare_by_name(0, 888, "00888") == 1);
    assert(channel_get_source(id_pool_get(&bgm, 0)) == CHANNEL_SOURCE_ARCHIVE_NAME);
    assert(channel_get_sample_length(id_pool_get(&bgm, 0)) == 16384);
    assert(bgm_play(0) == 1);
    assert(g_colliding_id_lookups == 0);

    // 4. Quicksave both BGM (v2 because named channel present) and WAV chunks
    size_t bgm_len = 0, wav_len = 0;
    uint8_t *bgm_blob = audio_quicksave_bgm(&bgm_len);
    uint8_t *wav_blob = audio_quicksave_wav(&wav_len);
    assert(bgm_blob && bgm_len > 8 && bgm_blob[0] == 2);
    assert(wav_blob && wav_len > 8 && wav_blob[0] == 1);

    // 5. Simulate Quickload: audio_quickload_bgm() calls audio_reset() (wiping &wav!),
    //    followed immediately by audio_quickload_wav().
    assert(audio_quickload_bgm(bgm_blob, bgm_len));
    assert(id_pool_get(&wav, 9) == NULL); // audio_reset wiped &wav
    assert(bgm_is_playing(0));
    // Must have restored the 16384-frame NAMED BGM, NOT the colliding 8192-frame numeric ID 888!
    assert(channel_get_source(id_pool_get(&bgm, 0)) == CHANNEL_SOURCE_ARCHIVE_NAME);
    assert(channel_get_data_no(id_pool_get(&bgm, 0)) == 888);
    assert(strcmp(channel_get_asset_name(id_pool_get(&bgm, 0)), "00888") == 0);
    assert(channel_get_sample_length(id_pool_get(&bgm, 0)) == 16384);

    assert(audio_quickload_wav(wav_blob, wav_len));
    assert(g_colliding_id_lookups == 0); // NEVER fell into wrong numeric lookup!

    // Verify ch 9: re-prepared, NOT auto-played, rewound to 0, volume & reverse_LR preserved
    struct channel *ch9 = id_pool_get(&wav, 9);
    assert(ch9 != NULL);
    assert(channel_get_source(ch9) == CHANNEL_SOURCE_ARCHIVE_ID);
    assert(channel_get_data_no(ch9) == 42);
    assert(!wav_is_playing(9));
    assert(wav_get_volume(9) == 75);
    assert(channel_is_reversed_LR(ch9));
    assert(wav_get_sample_pos(9) == 0);
    assert(wav_stop(9) == 1);
    assert(wav_play(9) == 1);
    assert(wav_stop(9) == 1);

    // Verify ch 3: actively playing looping SE restored with loop bounds & sample position
    struct channel *ch3 = id_pool_get(&wav, 3);
    assert(ch3 != NULL);
    assert(wav_is_playing(3) && !wav_is_paused(3));
    assert(wav_get_volume(3) == 60);
    assert(wav_get_loop_count(3) == 0);
    assert(channel_get_loop_start_pos(ch3) == 100);
    assert(channel_get_loop_end_pos(ch3) == 4000);
    assert(wav_get_sample_pos(3) >= 1024);

    // Verify ch 4: playing + paused restored
    assert(wav_is_playing(4) && wav_is_paused(4));

    // Verify ch 5: loose-file SE restored
    struct channel *ch5 = id_pool_get(&wav, 5);
    assert(ch5 != NULL);
    assert(channel_get_source(ch5) == CHANNEL_SOURCE_FILE);
    assert(channel_get_file_path(ch5) != NULL);
    assert(strcmp(channel_get_file_path(ch5), loose_wav) == 0);
    assert(wav_get_volume(5) == 50);
    assert(wav_play(5) == 1);
    assert(wav_stop(5) == 1);

    // Verify ch 6: Rance 9 named SE restored with exact 16384-frame named asset (not 8192-frame collision!)
    struct channel *ch6 = id_pool_get(&wav, 6);
    assert(ch6 != NULL);
    assert(channel_get_source(ch6) == CHANNEL_SOURCE_ARCHIVE_NAME);
    assert(channel_get_data_no(ch6) == 777);
    assert(strcmp(channel_get_asset_name(ch6), "00777") == 0);
    assert(channel_get_sample_length(ch6) == 16384);
    assert(wav_play(6) == 1);
    assert(wav_stop(6) == 1);

    // Verify ch 7 (external custom archive) was skipped rather than mis-restored as ASSET_SOUND #42
    assert(id_pool_get(&wav, 7) == NULL);

    // Verify a SECOND quicksave/quickload round-trip preserves named lookup semantics
    size_t wav_len2 = 0;
    uint8_t *wav_blob2 = audio_quicksave_wav(&wav_len2);
    assert(wav_blob2 && wav_len2 > 8);
    assert(audio_quickload_wav(wav_blob2, wav_len2));
    assert(g_colliding_id_lookups == 0);
    assert(channel_get_sample_length(id_pool_get(&wav, 6)) == 16384);
    free(wav_blob2);

    // Verify loading a named-source chunk when archive lacks name support skips safely without abort()!
    g_supports_name = false;
    assert(audio_quickload_bgm(bgm_blob, bgm_len));
    assert(id_pool_get(&bgm, 0) == NULL);
    assert(audio_quickload_wav(wav_blob, wav_len));
    assert(id_pool_get(&wav, 6) == NULL);  // named channel skipped safely
    assert(id_pool_get(&wav, 9) != NULL);  // numeric channel still restored!
    g_supports_name = true;
    assert(audio_quickload_wav(wav_blob, wav_len));

    // 6. Corrupt / invalid WAV chunks MUST fail cleanly WITHOUT clearing existing live channels
    // 6a. Truncated chunk
    assert(!audio_quickload_wav(wav_blob, 5));
    assert(id_pool_get(&wav, 9) != NULL && wav_is_playing(3));

    // 6b. Bad version
    {
        uint8_t *bad_ver = xmalloc(wav_len);
        memcpy(bad_ver, wav_blob, wav_len);
        bad_ver[0] = 99;
        assert(!audio_quickload_wav(bad_ver, wav_len));
        assert(id_pool_get(&wav, 9) != NULL);
        free(bad_ver);
    }

    // 6c. Out-of-range channel id (prevents OOM in id_pool_set)
    {
        struct buffer b;
        buffer_init(&b, NULL, 0);
        buffer_write_int32(&b, 1);
        buffer_write_int32(&b, 1);
        buffer_write_int32(&b, 0x10000000); // huge id
        buffer_write_int32(&b, CHANNEL_SOURCE_ARCHIVE_ID);
        buffer_write_int32(&b, 42);
        buffer_write_int32(&b, 0);
        for (int k = 0; k < 8; k++) buffer_write_int32(&b, 0);
        assert(!audio_quickload_wav(b.buf, b.index));
        assert(id_pool_get(&wav, 9) != NULL);
        free(b.buf);
    }

    // 6d. Embedded NUL in loose file path
    {
        struct buffer b;
        buffer_init(&b, NULL, 0);
        buffer_write_int32(&b, 1);
        buffer_write_int32(&b, 1);
        buffer_write_int32(&b, 5);
        buffer_write_int32(&b, CHANNEL_SOURCE_FILE);
        buffer_write_int32(&b, 0);
        buffer_write_int32(&b, 4);
        buffer_write_bytes(&b, (const uint8_t *)"a\0bc", 4);
        for (int k = 0; k < 8; k++) buffer_write_int32(&b, 0);
        assert(!audio_quickload_wav(b.buf, b.index));
        assert(id_pool_get(&wav, 9) != NULL);
        free(b.buf);
    }

    // 6e. Unknown source kind
    {
        struct buffer b;
        buffer_init(&b, NULL, 0);
        buffer_write_int32(&b, 1);
        buffer_write_int32(&b, 1);
        buffer_write_int32(&b, 5);
        buffer_write_int32(&b, 99);
        buffer_write_int32(&b, 42);
        buffer_write_int32(&b, 0);
        for (int k = 0; k < 8; k++) buffer_write_int32(&b, 0);
        assert(!audio_quickload_wav(b.buf, b.index));
        assert(id_pool_get(&wav, 9) != NULL);
        free(b.buf);
    }

    // 7. Legacy save without WAV chunk: audio_quickload_wav(NULL, 0) clears &wav cleanly,
    //    and subsequent SACT2 Sound_Stop(9) / Sound_Play(14) degrade cleanly without script errors!
    assert(audio_quickload_wav(NULL, 0));
    assert(id_pool_get(&wav, 9) == NULL);
    assert(wav_stop(9) == 1);
    assert(wav_stop_fade(9) == 1);
    assert(wav_play(14) == 1);
    assert(bgm_play(2) == 1);
    assert(wav_play(-1) == 0);
    assert(bgm_play(-1) == 0);

    // 8. Natural-EOF replay rewinds to 0 before starting playback (SACT2 TryRecycle).
    assert(wav_prepare(14, 42) == 1);
    struct channel *ch14 = id_pool_get(&wav, 14);
    assert(ch14 != NULL);
    int ch14_len = channel_get_sample_length(ch14);
    assert(ch14_len > 0);
    assert(channel_seek_sample(ch14, ch14_len) == 1);
    assert(wav_get_sample_pos(14) == ch14_len);
    assert(wav_play(14) == 1);
    assert(wav_is_playing(14));
    assert(wav_get_sample_pos(14) == 0);
    assert(wav_stop(14) == 1);

    // 9. Transient Android audio device removal (SDL_AUDIODEVICEREMOVED -> audio_device == 0):
    //    - While output stays unavailable, wav_play(14) degrades silently (returns 1) WITHOUT
    //      stranding a voice (wav_is_playing(14) remains false so wait loops never hang).
    //    - Once the output device becomes available again, wav_play(14) recovers and plays!
    g_fail_audio_open = true;
    mixer_handle_device_removed(2);
    assert(!mixer_has_audio_clock());
    int opens_before = g_audio_open_calls;
    assert(wav_play(14) == 1);
    assert(!wav_is_playing(14));
    assert(g_audio_open_calls == opens_before + 1); // attempted recovery once
    assert(wav_play(14) == 1);
    assert(g_audio_open_calls == opens_before + 1); // rate-limited within cooldown window

    g_fail_audio_open = false;
    mixer_play_retry_last_ms = 0; // simulate cooldown elapsed
    assert(wav_play(14) == 1);
    assert(mixer_has_audio_clock());
    assert(wav_is_playing(14));
    assert(wav_stop(14) == 1);

    free(bgm_blob);
    free(wav_blob);
    audio_reset();
    free(g_wav_bytes);
    free(g_collide_bytes);
    printf("ALL_SACT_WAV_QUICKSAVE_TESTS_PASSED\n");
    return 0;
}
'''
            src_path.write_text(src)
            cmd = [
                "cc", "-std=gnu11", "-O2", "-Wall", "-Wextra",
                f"-I{XS4 / 'include'}", f"-I{XS4 / 'src'}", f"-I{LIBSYS4_INC}",
                str(src_path),
                str(XS4 / "src/id_pool.c"),
                str(LIBSYS4_SRC / "buffer.c"),
                str(LIBSYS4_SRC / "file.c"),
                str(LIBSYS4_SRC / "string.c"),
                str(LIBSYS4_SRC / "system.c"),
                str(LIBSYS4_SRC / "utfsjis.c"),
                *pkg_flags("sdl2"),
                *pkg_flags("sndfile"),
                "-lm", "-lpthread",
                "-o", str(exe_path),
            ]
            subprocess.run(cmd, check=True)
            res = subprocess.run([str(exe_path), str(wav_path), str(wav_collide_path)],
                                 capture_output=True, text=True)
            self.assertEqual(res.returncode, 0, f"stdout={res.stdout}\nstderr={res.stderr}")
            self.assertIn("ALL_SACT_WAV_QUICKSAVE_TESTS_PASSED", res.stdout)


if __name__ == "__main__":
    unittest.main()
