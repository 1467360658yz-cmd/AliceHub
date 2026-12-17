#ifndef ALICEHUB_OFFICIAL_STORE_H
#define ALICEHUB_OFFICIAL_STORE_H

#include "hub.h"
#include "model.h"

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HUB_OFFICIAL_STORE_SCREEN "official.store"

const char *hub_official_store_action_label(void);
const char *hub_official_store_hint_label(void);
size_t hub_official_store_count_for_id(const char *game_id);
bool hub_official_store_format_label(const char *store, const char *lang,
                                     HubLanguage ui_lang, char *out, size_t cap);
bool hub_official_store_extract_host(const char *url, char *out, size_t cap);
bool hub_official_store_open_online(HubApp *app, const char *game_id, const char *title);
void hub_register_official_store(HubApp *app);

#ifdef __cplusplus
}
#endif

#endif
