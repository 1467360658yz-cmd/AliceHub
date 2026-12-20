#!/usr/bin/env python3
"""Native C regression tests for EX internal volume multipliers and Dohna Dohna mixer hierarchy."""

import math
import struct
import tempfile
import unittest
import wave
from pathlib import Path

from test_rance03_volume_regressions import (
    LIBSYS4_CORE,
    ROOT,
    _ex_block,
    _ex_pstr,
    _ex_soundinfo_table,
    build_extf,
    compile_probe,
    run_probe_binary,
)


def _ex_float_block(name: bytes, value: float) -> bytes:
    return _ex_block(name, 2, struct.pack("<f", value))


def _ex_group_table(name: bytes, rows: list[tuple[int, int, float]]) -> bytes:
    fields = [(b"Group", 1), (b"Voice", 1), (b"Volume", 2)]
    data = bytearray(struct.pack("<I", len(fields)))
    for i, (fname, ftype) in enumerate(fields):
        data += struct.pack("<I", ftype) + _ex_pstr(fname)
        data += struct.pack("<II", 0, int(i == 0))
    data += struct.pack("<II", len(fields), len(rows))
    for grp, voice_ref, vol in rows:
        data += struct.pack("<IiIiIf", 1, grp, 1, voice_ref, 2, vol)
    return _ex_block(name, 4, bytes(data))


HARNESS = r'''
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL.h>
#include <sndfile.h>

#include "xsystem4.h"
#include "asset_manager.h"
#include "audio.h"
#include "id_pool.h"
#include "mixer.h"
#include "system4/archive.h"
#include "system4/ex.h"
#include "system4/file.h"
#include "system4/string.h"
#include "system4/utfsjis.h"
#include "hll/hll.h"

struct config config;
struct ain *ain;
bool game_rance10, game_dohnadohna, game_evenicle2, game_rance03, game_ixseal;
bool game_okusama, game_haharanman, game_night_remaster, game_tsumamigui3_jun, game_tsumamigui3_ntr;
bool game_escalayer_reboot, game_tsumamigui3, game_maman;
static const char *wave_path;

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
bool asset_exists_by_name(enum asset_type t, const char *name, int *id) { (void)t; (void)name; (void)id; return false; }
bool asset_supports_name(enum asset_type t) { (void)t; return false; }
struct archive_data *asset_get(enum asset_type t, int no) { (void)t; (void)no; return NULL; }
struct archive_data *asset_get_by_name(enum asset_type t, const char *name, int *id) { (void)t; (void)name; (void)id; return NULL; }
void asset_foreach_file(enum asset_type t, void (*cb)(struct archive_data*, void*), void *u) { (void)t; (void)cb; (void)u; }
const char *display_utf0(const char *s) { return s ? s : ""; }
const char *display_sjis0(const char *s) { return s ? s : ""; }
char *gamedir_path(const char *name) { (void)name; return strdup(wave_path); }
char *gamedir_path_icase(const char *name) { (void)name; return strdup(wave_path); }
void static_library_replace(struct static_library *l, const char *name, void *f) { (void)l; (void)name; (void)f; }

#include "audio_mixer.c"
#include "audio.c"
#include "hll/KiwiSoundEngine_v12.c"

static void teardown_all(void) {
    kiwi_fini();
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
    game_rance10 = game_dohnadohna = game_evenicle2 = game_rance03 = game_ixseal = false;
    game_okusama = game_haharanman = game_night_remaster = false;
    game_tsumamigui3_jun = game_tsumamigui3_ntr = false;
    game_escalayer_reboot = game_tsumamigui3 = game_maman = false;
}

static void load_timemap(const char *path) {
    kiwi_clear_timemaps();
    sound_metas = xcalloc(1, sizeof(*sound_metas));
    sound_metas[0].ex = ex_read_file(path);
    assert(sound_metas[0].ex);
    sound_metas[0].info = ex_get_table(sound_metas[0].ex, "SoundInfo");
    assert(sound_metas[0].info);
    nr_sound_metas = 1;
    kiwi_build_sound_row_index();
}

static float measure_steady_peak(int warmup_chunks, int measure_chunks) {
    float buf[CHUNK_SIZE * 2];
    for (int i = 0; i < warmup_chunks; i++)
        audio_callback(NULL, (Uint8 *)buf, sizeof(buf));
    float peak = 0.0f;
    for (int i = 0; i < measure_chunks; i++) {
        audio_callback(NULL, (Uint8 *)buf, sizeof(buf));
        for (int j = 0; j < CHUNK_SIZE * 2; j++)
            peak = fmaxf(peak, fabsf(buf[j]));
    }
    return peak;
}

static void play_named(int id, const char *name, int expected_group) {
    struct string *s = cstr_to_string(name);
    assert(kiwi_prepare_3(id, s, false));
    assert(kiwi_group(id) == expected_group);
    assert(kiwi_loop(id, 0));
    assert(kiwi_play(id));
    free_string(s);
}

static bool approx(float a, float b, float tol) {
    return fabsf(a - b) <= tol;
}

int main(int argc, char **argv) {
    assert(argc == 5);
    const char *mode = argv[1];
    const char *ex_path = argv[2];
    const char *timemap_path = argv[3];
    wave_path = argv[4];

    // Constant DC wave amplitude = 16384 / 32768 = 0.5f.
    const float raw_amp = 0.5f;

    if (!strcmp(mode, "dohnadohna")) {
        config.default_volume = 100;
        config.ex_path = (char *)ex_path;
        game_dohnadohna = true;
        kiwi_prelink();
        kiwi_init();
        load_timemap(timemap_path);

        assert(config.mixer_nr_channels == 9);
        assert(config.mixer_has_internal_volumes);
        assert(approx(config.mixer_bgm_internal_volume, 0.375837f, 1e-5f));
        assert(approx(config.mixer_se_internal_volume, 0.944061f, 1e-5f));
        assert(approx(config.mixer_voice_internal_volume, 1.0f, 1e-5f));

        // Player-facing slider volumes remain untouched (80, 80, 80, 100, 80...).
        int v = -1, def = -1;
        assert(mixer_get_volume(0, &v) && v == 80);
        assert(mixer_get_volume(1, &v) && v == 80);
        assert(mixer_get_volume(2, &v) && v == 80);
        assert(mixer_get_volume(3, &v) && v == 100);
        assert(mixer_get_volume(6, &v) && v == 80);
        assert(mixer_get_volume(7, &v) && v == 80);
        assert(mixer_get_volume(8, &v) && v == 80);
        assert(kiwi_mixer_default(1, &def) && def == 80);
        assert(kiwi_mixer_default(3, &def) && def == 100);

        // Verify Dohna Dohna CGroupTree::GetParentGroup hierarchy:
        // 1..5 -> Master (0); 6..8 (VoiceMale/VoiceFemale/VoiceOther) -> Voice (3).
        assert(master == &mixers[0]);
        for (int i = 1; i <= 5; i++)
            assert(mixers[i].parent == &mixers[0]);
        for (int i = 6; i <= 8; i++)
            assert(mixers[i].parent == &mixers[3]);
        assert(mixers[3].nr_children == 3);

        // BGM effective gain = Master(0.8) * BGM(0.8) * InternalBGM(0.375837)
        play_named(1, "bgm", 1);
        float bgm_peak = measure_steady_peak(4, 4);
        float expected_bgm = raw_amp * 0.8f * 0.8f * 0.375837f;
        assert(approx(bgm_peak, expected_bgm, 1e-3f));

        // BGM ducking fade (0.6x) + subsequent fade back to 1.0x must apply internal gain once.
        assert(kiwi_fade(1, 50, 0.6f, false, 5));
        float ducked_peak = measure_steady_peak(6, 4);
        assert(approx(ducked_peak, expected_bgm * 0.6f, 1e-3f));
        assert(kiwi_fade(1, 0, 1.0f, false, 0));
        float restored_peak = measure_steady_peak(4, 4);
        assert(approx(restored_peak, expected_bgm, 1e-3f));

        // StopFade snaps to end_volume * internal_gain.
        assert(kiwi_fade(1, 500, 0.5f, false, 0));
        assert(kiwi_stop_fade(1));
        float snapped_peak = measure_steady_peak(4, 4);
        assert(approx(snapped_peak, expected_bgm * 0.5f, 1e-3f));
        assert(kiwi_unprepare(1));

        // SE effective gain = Master(0.8) * SE(0.8) * InternalSE(0.944061)
        play_named(2, "se", 2);
        float se_peak = measure_steady_peak(4, 4);
        assert(approx(se_peak, raw_amp * 0.8f * 0.8f * 0.944061f, 1e-3f));
        assert(kiwi_unprepare(2));

        // Female voice (group 7 -> parent Voice [3] -> Master [0]):
        // effective gain = Master(0.8) * Voice(1.0) * Group7(0.8) * InternalVoice(1.0)
        play_named(12, "voice_f", 7);
        float voice_peak = measure_steady_peak(4, 4);
        float expected_voice = raw_amp * 0.8f * 1.0f * 0.8f * 1.0f;
        assert(approx(voice_peak, expected_voice, 1e-3f));
        // Ratio BGM/Voice must match 0.375837 (-8.5 dB)!
        assert(approx(bgm_peak / voice_peak, 0.375837f, 1e-3f));

        // Adjusting main Voice slider (group 3) must directly scale group 7 voices!
        assert(mixer_set_volume(3, 50));
        float half_voice = measure_steady_peak(4, 4);
        assert(approx(half_voice, expected_voice * 0.5f, 1e-3f));
        assert(mixer_set_volume(3, 0));
        float silent_voice = measure_steady_peak(4, 4);
        assert(silent_voice < 1e-6f);
        assert(mixer_set_volume(3, 100));
        assert(mixer_set_mute(3, 1));
        assert(measure_steady_peak(4, 4) < 1e-6f);
        assert(mixer_set_mute(3, 0));
        assert(approx(measure_steady_peak(4, 4), expected_voice, 1e-3f));
        assert(kiwi_unprepare(12));

        // BackVoice (group 5) must stay independent of Voice (group 3) mute/volume.
        play_named(13, "backvoice", 5);
        assert(mixer_set_volume(3, 0));
        float bgv_peak = measure_steady_peak(4, 4);
        assert(approx(bgv_peak, raw_amp * 0.8f * 0.8f * 1.0f, 1e-3f));
        assert(kiwi_unprepare(13));

        teardown_all();
        puts("dohnadohna OK");
        return 0;
    }

    if (!strcmp(mode, "rance10_cn")) {
        config.default_volume = 100;
        config.ex_path = (char *)ex_path;
        game_rance10 = true;
        kiwi_prelink();
        kiwi_init();
        load_timemap(timemap_path);

        assert(config.mixer_nr_channels == 6);
        assert(config.mixer_has_internal_volumes);
        assert(approx(config.mixer_bgm_internal_volume, 0.441570f, 1e-5f));
        assert(approx(config.mixer_se_internal_volume, 0.891251f, 1e-5f));
        assert(approx(config.mixer_voice_internal_volume, 1.0f, 1e-5f));

        play_named(1, "bgm", 1);
        float bgm_peak = measure_steady_peak(4, 4);
        assert(approx(bgm_peak, raw_amp * 1.0f * 1.0f * 0.441570f, 1e-3f));
        assert(kiwi_unprepare(1));

        teardown_all();
        puts("rance10_cn OK");
        return 0;
    }

    if (!strcmp(mode, "evenicle_sjis")) {
        config.default_volume = 80;
        config.ex_path = (char *)ex_path;
        kiwi_prelink();
        kiwi_init();
        load_timemap(timemap_path);

        assert(config.mixer_nr_channels == 14);
        assert(config.mixer_has_internal_volumes);
        assert(approx(config.mixer_bgm_internal_volume, 0.334965f, 1e-5f));
        assert(approx(config.mixer_se_internal_volume, 0.891251f, 1e-5f));
        assert(approx(config.mixer_voice_internal_volume, 0.707946f, 1e-5f));

        // Nested voice group (group 6 -> parent Voice [3] -> Master [0]) MUST apply
        // voice internal volume ONCE (0.707946), never squared (0.707946^2 = 0.501)!
        assert(mixers[6].parent == &mixers[3]);
        play_named(12, "voice_m", 6);
        float v_peak = measure_steady_peak(4, 4);
        assert(approx(v_peak, raw_amp * 0.8f * 1.0f * 0.8f * 0.707946f, 1e-3f));
        assert(kiwi_unprepare(12));

        teardown_all();
        puts("evenicle_sjis OK");
        return 0;
    }

    if (!strcmp(mode, "rance03_gbk")) {
        config.default_volume = 100;
        config.ex_path = (char *)ex_path;
        game_rance03 = true;
        kiwi_prelink();
        kiwi_init();
        load_timemap(timemap_path);

        assert(config.mixer_nr_channels == 8);
        assert(approx(config.mixer_bgm_internal_volume, 0.421697f, 1e-5f));
        assert(approx(config.mixer_se_internal_volume, 0.831764f, 1e-5f));
        assert(approx(config.mixer_voice_internal_volume, 0.870964f, 1e-5f));

        assert(mixers[6].parent == &mixers[3]);
        play_named(1, "bgm", 1);
        float bgm_peak = measure_steady_peak(4, 4);
        assert(approx(bgm_peak, raw_amp * 0.8f * 0.8f * 0.421697f, 1e-3f));
        assert(kiwi_unprepare(1));

        play_named(12, "voice_m", 6);
        float v_peak = measure_steady_peak(4, 4);
        assert(approx(v_peak, raw_amp * 0.8f * 1.0f * 0.8f * 0.870964f, 1e-3f));
        assert(kiwi_unprepare(12));

        teardown_all();
        puts("rance03_gbk OK");
        return 0;
    }

    if (!strcmp(mode, "utf8_and_cn_table")) {
        config.default_volume = 80;
        config.ex_path = (char *)ex_path;
        kiwi_prelink();
        kiwi_init();

        // EX CN group table created 9 channels automatically without game flag.
        assert(config.mixer_nr_channels == 9);
        assert(config.mixer_volumes[3] == 100);
        assert(config.mixer_volumes[6] == 75);
        assert(approx(config.mixer_bgm_internal_volume, 0.40f, 1e-5f));
        assert(approx(config.mixer_se_internal_volume, 0.85f, 1e-5f));
        assert(approx(config.mixer_voice_internal_volume, 0.95f, 1e-5f));

        teardown_all();
        puts("utf8_and_cn_table OK");
        return 0;
    }

    if (!strcmp(mode, "fallback_and_sanitization")) {
        // 1. KiwiSoundEngine_v12 without EX internal volume blocks defaults to BGM=0.5, SE=0.5, Voice=1.0.
        config.default_volume = 100;
        game_dohnadohna = true;
        kiwi_prelink();
        kiwi_init();
        load_timemap(timemap_path);
        assert(config.mixer_has_internal_volumes);
        assert(approx(config.mixer_bgm_internal_volume, 0.5f, 1e-5f));
        assert(approx(config.mixer_se_internal_volume, 0.5f, 1e-5f));
        assert(approx(config.mixer_voice_internal_volume, 1.0f, 1e-5f));
        play_named(1, "bgm", 1);
        assert(approx(measure_steady_peak(4, 4), raw_amp * 0.8f * 0.8f * 0.5f, 1e-3f));
        assert(kiwi_unprepare(1));
        teardown_all();

        // 2. Malformed NaN / negative / huge values in EX are sanitized.
        config.default_volume = 100;
        config.ex_path = (char *)ex_path;
        game_dohnadohna = true;
        kiwi_prelink();
        assert(approx(config.mixer_bgm_internal_volume, 0.5f, 1e-5f)); // NaN ignored -> default 0.5
        assert(approx(config.mixer_se_internal_volume, 0.0f, 1e-5f));  // -2.0 clamped to 0.0
        assert(approx(config.mixer_voice_internal_volume, 4.0f, 1e-5f)); // 99.0 clamped to 4.0
        teardown_all();

        // 3. Legacy games (no kiwi_prelink) keep 1.0f internal gain on all groups.
        config.default_volume = 100;
        mixer_init();
        assert(!config.mixer_has_internal_volumes);
        assert(nr_mixers == 3 && master == &mixers[2]);
        assert(approx(mixer_internal_gain(0), 1.0f, 1e-6f));
        assert(approx(mixer_internal_gain(1), 1.0f, 1e-6f));
        assert(approx(mixer_internal_gain(2), 1.0f, 1e-6f));
        teardown_all();

        puts("fallback_and_sanitization OK");
        return 0;
    }

    return 2;
}
'''


class TestAudioInternalVolumeRegressions(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls._build_dir = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls._build_dir.cleanup)
        cls.binary = compile_probe(
            Path(cls._build_dir.name),
            HARNESS,
            [*LIBSYS4_CORE, ROOT / "src/id_pool.c", ROOT / "src/audio_meta.c"],
            ["-lz", "-lm", "-lsndfile"],
        )

    def _make_common_assets(self, directory: Path) -> tuple[Path, Path]:
        timemap = directory / "timemap.ex"
        timemap.write_bytes(build_extf([_ex_soundinfo_table(
            [
                (b"bgm", 1),
                (b"se", 2),
                (b"backvoice", 5),
                (b"voice_m", 6),
                (b"voice_f", 7),
                (b"voice_o", 8),
            ],
            [(b"Name", 3), (b"Group", 1)],
        )]))
        wav = directory / "dc.wav"
        with wave.open(str(wav), "wb") as stream:
            stream.setparams((1, 2, 44100, 44100, "NONE", "not compressed"))
            stream.writeframes(struct.pack("<h", 16384) * 44100)
        return timemap, wav

    def test_dohnadohna_internal_volume_and_voice_hierarchy(self):
        with tempfile.TemporaryDirectory() as tmp:
            d = Path(tmp)
            timemap, wav = self._make_common_assets(d)
            ex_path = d / "dohnadohnaEx.ex"
            # Exact block names and values from Dohna Dohna CN dohnadohnaEx.ex
            ex_path.write_bytes(build_extf([
                _ex_group_table(
                    b"\xa3\xc5\xa3\xdf\xc9\xf9\xd2\xf4\xc8\xba\xd7\xe9\xd4\x4f\xb6\xa8",
                    [(i, -1, 1.0 if i == 3 else 0.8) for i in range(9)],
                ),
                _ex_float_block("Ｅ＿声音＿内部ボリューム＿ムービー".encode("gbk"), 0.595662),
                _ex_float_block("Ｅ＿声音＿内部ボリューム＿ＢＧＭ".encode("gbk"), 0.375837),
                _ex_float_block("Ｅ＿声音＿内部ボリューム＿音效".encode("gbk"), 0.944061),
                _ex_float_block("Ｅ＿声音＿内部ボリューム＿语音".encode("gbk"), 1.0),
            ]))
            out = run_probe_binary(self.binary, ["dohnadohna", str(ex_path), str(timemap), str(wav)])
            self.assertIn("dohnadohna OK", out)

    def test_rance10_cn_internal_volumes(self):
        with tempfile.TemporaryDirectory() as tmp:
            d = Path(tmp)
            timemap, wav = self._make_common_assets(d)
            ex_path = d / "Rance10EX.ex"
            ex_path.write_bytes(build_extf([
                _ex_group_table(
                    "Ｅ＿声音分组设定".encode("gbk"),
                    [(0, -1, 0.8), (1, -1, 0.8), (2, -1, 0.8), (3, -1, 1.0), (4, -1, 0.8), (5, -1, 0.1778)],
                ),
                _ex_float_block("Ｅ＿声音＿内部响度＿ＢＧＭ".encode("gbk"), 0.441570),
                _ex_float_block("Ｅ＿声音＿内部响度＿效果音".encode("gbk"), 0.891251),
                _ex_float_block("Ｅ＿声音＿内部响度＿音声".encode("gbk"), 1.0),
            ]))
            out = run_probe_binary(self.binary, ["rance10_cn", str(ex_path), str(timemap), str(wav)])
            self.assertIn("rance10_cn OK", out)

    def test_evenicle_sjis_single_application_on_nested_voice_group(self):
        with tempfile.TemporaryDirectory() as tmp:
            d = Path(tmp)
            timemap, wav = self._make_common_assets(d)
            ex_path = d / "Evenicle.ex"
            ex_path.write_bytes(build_extf([
                _ex_group_table(
                    "Ｅ＿サウンドグループ設定".encode("cp932"),
                    [(i, -1, 1.0 if i == 3 else 0.8) for i in range(14)],
                ),
                _ex_float_block("Ｅ＿サウンド＿内部ボリューム＿ムービー".encode("cp932"), 0.794328),
                _ex_float_block("Ｅ＿サウンド＿内部ボリューム＿ＢＧＭ".encode("cp932"), 0.334965),
                _ex_float_block("Ｅ＿サウンド＿内部ボリューム＿効果音".encode("cp932"), 0.891251),
                _ex_float_block("Ｅ＿サウンド＿内部ボリューム＿音声".encode("cp932"), 0.707946),
            ]))
            out = run_probe_binary(self.binary, ["evenicle_sjis", str(ex_path), str(timemap), str(wav)])
            self.assertIn("evenicle_sjis OK", out)

    def test_rance03_gbk_internal_volumes_and_hierarchy(self):
        with tempfile.TemporaryDirectory() as tmp:
            d = Path(tmp)
            timemap, wav = self._make_common_assets(d)
            ex_path = d / "Rance03.ex"
            ex_path.write_bytes(build_extf([
                _ex_group_table(
                    "Ｅ＿サウンドグループ設定".encode("gbk"),
                    [(i, -1, 1.0 if i == 3 else 0.8) for i in range(8)],
                ),
                _ex_float_block("Ｅ＿サウンド＿内部ボリューム＿ムービー".encode("gbk"), 1.0),
                _ex_float_block("Ｅ＿サウンド＿内部ボリューム＿ＢＧＭ".encode("gbk"), 0.421697),
                _ex_float_block("Ｅ＿サウンド＿内部ボリューム＿効果音".encode("gbk"), 0.831764),
                _ex_float_block("Ｅ＿サウンド＿内部ボリューム＿音声".encode("gbk"), 0.870964),
            ]))
            out = run_probe_binary(self.binary, ["rance03_gbk", str(ex_path), str(timemap), str(wav)])
            self.assertIn("rance03_gbk OK", out)

    def test_utf8_internal_volumes_and_cn_group_table_discovery(self):
        with tempfile.TemporaryDirectory() as tmp:
            d = Path(tmp)
            timemap, wav = self._make_common_assets(d)
            ex_path = d / "utf8.ex"
            rows = [(i, -1, 1.0 if i == 3 else (0.75 if i == 6 else 0.8)) for i in range(9)]
            ex_path.write_bytes(build_extf([
                _ex_group_table("Ｅ＿声音群组设定".encode("gbk"), rows),
                _ex_float_block("Ｅ＿サウンド＿内部ボリューム＿ＢＧＭ".encode("utf-8"), 0.40),
                _ex_float_block("Ｅ＿サウンド＿内部ボリューム＿効果音".encode("utf-8"), 0.85),
                _ex_float_block("Ｅ＿サウンド＿内部ボリューム＿音声".encode("utf-8"), 0.95),
            ]))
            out = run_probe_binary(self.binary, ["utf8_and_cn_table", str(ex_path), str(timemap), str(wav)])
            self.assertIn("utf8_and_cn_table OK", out)

    def test_fallbacks_sanitization_and_legacy_untouched(self):
        with tempfile.TemporaryDirectory() as tmp:
            d = Path(tmp)
            timemap, wav = self._make_common_assets(d)
            ex_path = d / "malformed.ex"
            ex_path.write_bytes(build_extf([
                _ex_float_block("Ｅ＿サウンド＿内部ボリューム＿ＢＧＭ".encode("cp932"), math.nan),
                _ex_float_block("Ｅ＿サウンド＿内部ボリューム＿効果音".encode("cp932"), -2.0),
                _ex_float_block("Ｅ＿サウンド＿内部ボリューム＿音声".encode("cp932"), 99.0),
            ]))
            out = run_probe_binary(
                self.binary, ["fallback_and_sanitization", str(ex_path), str(timemap), str(wav)]
            )
            self.assertIn("fallback_and_sanitization OK", out)


if __name__ == "__main__":
    unittest.main()
