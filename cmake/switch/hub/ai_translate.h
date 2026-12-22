#ifndef ALICEHUB_HUB_AI_TRANSLATE_H
#define ALICEHUB_HUB_AI_TRANSLATE_H

#include "hub.h"
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HUB_AI_URL_SIZE 256
#define HUB_AI_KEY_SIZE 256
#define HUB_AI_MODEL_SIZE 128
#define HUB_AI_LANG_SIZE 32
#define HUB_AI_PRESET_COUNT 15

typedef enum {
    HUB_AI_MODE_SUBTITLES = 0,
    HUB_AI_MODE_INJECT = 1,
} HubAiMode;

typedef struct {
    const char *id;
    const char *label;
    const char *endpoint;
    const char *default_model;
    bool requires_key;
    bool is_anthropic;
} HubAiProviderPreset;

typedef struct {
    bool enabled;
    char provider_id[32];
    char api_url[HUB_AI_URL_SIZE];
    char api_key[HUB_AI_KEY_SIZE];
    char model[HUB_AI_MODEL_SIZE];
    char target_lang[HUB_AI_LANG_SIZE];
    HubAiMode mode;
    int temperature_pct; /* 0..100 => 0.00..1.00 */
    bool transparent_subtitles;
} HubAiTranslateConfig;

const HubAiProviderPreset *hub_ai_presets(size_t *count_out);
const HubAiProviderPreset *hub_ai_find_preset(const char *id);
void hub_ai_config_defaults(HubAiTranslateConfig *cfg);
void hub_ai_config_normalize(HubAiTranslateConfig *cfg);
bool hub_ai_config_load(const char *root, HubAiTranslateConfig *cfg);
bool hub_ai_config_save(const char *root, const HubAiTranslateConfig *cfg);
bool hub_ai_resolve_endpoint(const HubAiTranslateConfig *cfg, char out[HUB_AI_URL_SIZE + 32]);
void hub_ai_strip_think_tags(const char *in, char *out, size_t out_cap);
void hub_ai_cache_clear(void);
bool hub_ai_translate_sync(const HubAiTranslateConfig *cfg, const char *source_utf8,
                           char *out_utf8, size_t out_cap, char error[160]);
bool hub_register_ai_translate(HubApp *app);

#ifdef __cplusplus
}
#endif

#endif
