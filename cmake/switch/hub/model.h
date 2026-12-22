#ifndef ALICEHUB_HUB_MODEL_H
#define ALICEHUB_HUB_MODEL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#ifdef _WIN32
#include "hub_win32_compat.h"
#endif

#ifdef __cplusplus
extern "C" {
#endif

#ifndef HUB_ROOT
#ifdef ALICEHUB_LINUX
const char *hub_root(void);
#define HUB_ROOT (hub_root())
#else
#define HUB_ROOT "sdmc:/switch/alicehub"
#endif
#endif
#define HUB_NRO "sdmc:/switch/AliceHub.nro"
#define HUB_REQUEST_ARG "--alicehub-play"
#define HUB_RETURN_ARG "--alicehub-return"
#define HUB_NAME_SIZE 512
#define HUB_ID_SIZE 544
#define HUB_PATH_SIZE 512
#define HUB_BOOT_SETTING ".alicehub-launch-entry"
#define HUB_ENCODING_SETTING ".alicehub-text-encoding"
#define HUB_UPSCALER_SETTING ".alicehub-upscaler"
#define HUB_FONT_SCALE_SETTING ".alicehub_font_scale"
#define HUB_FONT_ADJ_SETTING ".alicehub_font_adj"
#define HUB_AUDIO_MIXER_SETTING ".alicehub_audio_mixer"
#define HUB_FONT_SCALE_MIN 75
#define HUB_FONT_SCALE_MAX 160
#define HUB_FONT_SCALE_DEFAULT 100
#define HUB_FONT_SPACING_MIN 50
#define HUB_FONT_SPACING_MAX 200
#define HUB_FONT_SPACING_DEFAULT 100
#define HUB_ENTRY_SAVES ".launch-entries"
#define HUB_DSR_SUFFIX "__SaveDataDSR"

typedef enum { HUB_SYSTEM3, HUB_XSYSTEM35, HUB_XSYSTEM4, HUB_ENGINE_COUNT } HubEngine;

typedef struct {
    const char *id;
    const char *label;
    const char *nro;
} HubEngineInfo;

extern const HubEngineInfo hub_engines[HUB_ENGINE_COUNT];

typedef struct {
    HubEngine engine;
    char name[HUB_NAME_SIZE];
    char game_id[HUB_ID_SIZE];
    char instance_id[HUB_ID_SIZE];
} HubGame;

typedef struct {
    HubGame *games;
    size_t count;
} HubLibrary;

typedef struct {
    char **names;
    size_t count;
} HubBootEntries;

typedef enum { HUB_SORT_NAME, HUB_SORT_ENGINE, HUB_SORT_COUNT } HubSort;
typedef enum {
    HUB_LANG_AUTO,
    HUB_LANG_ZH,
    HUB_LANG_JA,
    HUB_LANG_EN,
    HUB_LANG_COUNT
} HubLanguage;
typedef enum {
    HUB_VSYNC_AUTO,
    HUB_VSYNC_ON,
    HUB_VSYNC_OFF,
    HUB_VSYNC_COUNT
} HubVsyncMode;
typedef struct {
    HubSort sort;
    HubLanguage language;
    int target_fps; /* 0 = Auto, or 30 / 60 / 90 / 120 / 144 */
    int vsync_mode; /* 0 = Auto, 1 = On, 2 = Off */
    bool shader_cache_disabled;
} HubSettings;

typedef enum {
    HUB_ENCODING_AUTO,
    HUB_ENCODING_SJIS,
    HUB_ENCODING_GBK,
    HUB_ENCODING_UTF8,
    HUB_ENCODING_COUNT
} HubTextEncoding;
typedef enum {
    HUB_UPSCALER_DEFAULT,
    HUB_UPSCALER_ANIME4K,
    HUB_UPSCALER_FSR,
    HUB_UPSCALER_CAS,
    HUB_UPSCALER_LANCZOS,
    HUB_UPSCALER_CATMULL_ROM,
    HUB_UPSCALER_XBRZ,
    HUB_UPSCALER_SHARP_BILINEAR,
    HUB_UPSCALER_NEAREST,
    HUB_UPSCALER_COUNT
} HubUpscaler;

typedef struct {
    HubUpscaler mode;
    int strength;
    int deblur;
    int edge_threshold;
    int softness;
    bool anti_ring;
    int vibrance;
    int gamma_pct;
    int min_scale_pct;
} HubUpscalingConfig;

typedef struct {
    int master_pct;
    int bgm_pct;
    int se_pct;
    int voice_pct;
    unsigned mute_mask;
} HubAudioMixerConfig;

typedef struct {
    int font_scale_pct;
    int letter_spacing_pct;
    int line_spacing_pct;
    bool overflow_guard;
} HubFontAdjustmentConfig;

typedef struct {
    HubGame game;
    char error[512];
} HubHandoff;

bool hub_game_init(HubGame *game, HubEngine engine, const char *name);
bool hub_game_path(const char *root, const HubGame *game, char path[HUB_PATH_SIZE]);
bool hub_game_uses_daisengoku_save_folder(const char *game_dir);
bool hub_system4_standard_ini(const char *name);
bool hub_system4_configured_script(const char *dir, const char *ini, char script[HUB_PATH_SIZE]);
bool hub_system4_boot_entries(const char *dir, HubBootEntries *entries);
void hub_boot_entries_free(HubBootEntries *entries);
bool hub_game_boot_get(const char *dir, char entry[HUB_NAME_SIZE]);
bool hub_game_boot_set(const char *dir, const char *entry);
HubTextEncoding hub_game_encoding_get(const char *dir);
bool hub_game_encoding_set(const char *dir, HubTextEncoding encoding);
const char *hub_text_encoding_cli(HubTextEncoding encoding);
const char *hub_text_encoding_label(HubTextEncoding encoding);
HubUpscaler hub_game_upscaler_get(const char *dir);
bool hub_game_upscaler_set(const char *dir, HubUpscaler upscaler);
const char *hub_upscaler_value(HubUpscaler upscaler);
HubUpscalingConfig hub_upscaler_defaults(HubUpscaler mode);
void hub_upscaler_normalize(HubUpscalingConfig *cfg);
bool hub_upscaler_supports_strength(HubUpscaler mode);
bool hub_upscaler_supports_deblur(HubUpscaler mode);
bool hub_upscaler_supports_edge_threshold(HubUpscaler mode);
bool hub_upscaler_supports_softness(HubUpscaler mode);
bool hub_upscaler_supports_anti_ring(HubUpscaler mode);
HubUpscalingConfig hub_game_upscaler_config_get(const char *dir);
bool hub_game_upscaler_config_set(const char *dir, const HubUpscalingConfig *cfg);
int hub_game_font_scale_get(const char *dir);
bool hub_game_font_scale_set(const char *dir, int pct);
HubFontAdjustmentConfig hub_font_adj_defaults(void);
void hub_font_adj_normalize(HubFontAdjustmentConfig *cfg);
bool hub_font_adj_is_default(const HubFontAdjustmentConfig *cfg);
bool hub_compute_file_md5_hex(const char *path, char out[33]);
HubFontAdjustmentConfig hub_game_font_adj_get(const char *dir, const char *font_id);
bool hub_game_font_adj_set(const char *dir, const char *font_id, const HubFontAdjustmentConfig *cfg);
HubAudioMixerConfig hub_audio_mixer_defaults(void);
void hub_audio_mixer_normalize(HubAudioMixerConfig *cfg);
bool hub_audio_mixer_is_default(const HubAudioMixerConfig *cfg);
HubAudioMixerConfig hub_game_audio_mixer_get(const char *dir);
bool hub_game_audio_mixer_set(const char *dir, const HubAudioMixerConfig *cfg);
bool hub_system4_resolve(const char *dir, char target[HUB_PATH_SIZE], bool *uses_dsr);
bool hub_system4_has_daisengoku_entry(const char *dir, bool *has_dsr);
bool hub_system4_save_key(const char *name, const char *dir, const char *target,
                          char key[HUB_PATH_SIZE]);
bool hub_system4_save_folder(const char *dir, char folder[HUB_NAME_SIZE]);
bool hub_system4_active_script(const char *dir, char script[HUB_PATH_SIZE]);
bool hub_game_save_path(const char *root, const HubGame *game, char path[HUB_PATH_SIZE]);
bool hub_game_save_manager_path(const char *root, const HubGame *game, char path[HUB_PATH_SIZE]);
bool hub_library_scan(HubLibrary *library, const char *root);
void hub_library_free(HubLibrary *library);
void hub_library_sort(HubLibrary *library, HubSort sort);
bool hub_game_matches(const HubGame *game, const char *query);
bool hub_settings_load(const char *root, HubSettings *settings);
bool hub_settings_save(const char *root, const HubSettings *settings);
bool hub_shader_cache_dir(const char *root, char path[HUB_PATH_SIZE]);
void hub_language_apply(HubLanguage setting, int system_lang);
HubLanguage hub_effective_language(void);
const char *hub_tr(const char *zh, const char *ja, const char *en);
const char *hub_language_name(HubLanguage language);
bool hub_handoff_parse(FILE *file, HubHandoff *handoff);
bool hub_handoff_write(const char *root, bool returning, const HubHandoff *handoff);
bool hub_handoff_take(const char *root, bool returning, HubHandoff *handoff);
void hub_handoff_clear(const char *root, bool returning);
const char *ah_match_xsystem35_modifier_game(const char *name);
const char *ah_resolve_xsystem35_modifier_game(const char *game_dir);

#ifdef __cplusplus
}
#endif

#endif
