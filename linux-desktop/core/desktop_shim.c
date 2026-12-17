/* Desktop (Qt) replacements for the SDL-Hub hooks referenced by the shared C core.
 * The Qt client never calls hub_text_prompt() or hub_launch_game(); it launches engines with
 * QProcess (see src/launchplan.cpp). The HubApp stubs below only satisfy the linker. */
#include "desktop_core.h"
#include "official_stores.inc"
#include <ctype.h>
#include <string.h>

bool hub_app_text_prompt_modal(HubApp *app, const char *header, const char *guide,
                               const char *initial, bool numeric, char *out, size_t cap)
{
    (void)app; (void)header; (void)guide; (void)initial; (void)numeric;
    if (out && cap)
        out[0] = '\0';
    return false;
}

void hub_app_suspend_for_child(HubApp *app) { (void)app; }
void hub_app_resume_from_child(HubApp *app) { (void)app; }

/* Online consent/busy state normally lives in the SDL screen online.c (not linked here). */
static _Atomic bool desktop_online_consent;
static _Atomic bool desktop_online_busy;
void alicehub_desktop_set_online_consent(bool enabled)
{
    desktop_online_consent = enabled;
    if (!enabled)
        hub_allcg_clear_cache();
}
void alicehub_desktop_set_online_busy(bool busy) { desktop_online_busy = busy; }
bool hub_online_access_enabled(void) { return desktop_online_consent; }
bool hub_online_worker_busy(void) { return desktop_online_busy; }

typedef DesktopOnlineGame OnlineGame;
#include "online_catalog.inc"
size_t alicehub_desktop_online_count(void) { return sizeof(online_games) / sizeof(*online_games); }
const DesktopOnlineGame *alicehub_desktop_online_at(size_t i)
{
    return i < alicehub_desktop_online_count() ? &online_games[i] : (const DesktopOnlineGame *)0;
}

static bool desktop_allcg_stopping(void *ctx)
{
    const atomic_bool *cancelled = (const atomic_bool *)ctx;
    return cancelled && atomic_load(cancelled);
}

static void desktop_allcg_report(void *ctx, uint64_t present, uint64_t received)
{
    (void)ctx;
    (void)present;
    (void)received;
}

bool alicehub_desktop_allcg_lookup(const char *root, HubEngine engine, const char *name,
                                   DesktopAllCgInfo *out)
{
    if (!out)
        return false;
    memset(out, 0, sizeof(*out));
    if (!hub_online_access_enabled()) {
        snprintf(out->error, sizeof(out->error), "Online features are disabled");
        return false;
    }
    if (!name || !*name) {
        snprintf(out->error, sizeof(out->error), "Invalid game");
        return false;
    }
    const char *effective_root = (root && *root) ? root : hub_root();
    HubGame g;
    if (!hub_game_init(&g, engine, name)) {
        snprintf(out->error, sizeof(out->error), "Invalid game");
        return false;
    }
    OnlineTransfer t;
    memset(&t, 0, sizeof(t));
    t.stopping = desktop_allcg_stopping;
    t.report = desktop_allcg_report;
    HubAllCgPack pack;
    if (!hub_allcg_find_pack_for_game(&g, effective_root, &pack, &t)) {
        if (t.error[0])
            snprintf(out->error, sizeof(out->error), "%s", t.error);
        return false;
    }
    out->available = true;
    out->file_count = pack.file_count;
    out->size_bytes = pack.size;
    snprintf(out->game_id, sizeof(out->game_id), "%s", pack.game_id);
    snprintf(out->source, sizeof(out->source), "%s", pack.source);
    return true;
}

bool alicehub_desktop_allcg_install(const char *root, HubEngine engine, const char *name,
                                    const atomic_bool *cancelled,
                                    DesktopAllCgInstallResult *out)
{
    if (!out)
        return false;
    memset(out, 0, sizeof(*out));
    if (!hub_online_access_enabled()) {
        snprintf(out->message, sizeof(out->message), "Online features are disabled");
        return false;
    }
    if (!name || !*name) {
        snprintf(out->message, sizeof(out->message), "Invalid game");
        return false;
    }
    const char *effective_root = (root && *root) ? root : hub_root();
    HubGame g;
    if (!hub_game_init(&g, engine, name)) {
        snprintf(out->message, sizeof(out->message), "Invalid game");
        return false;
    }
    OnlineTransfer t;
    memset(&t, 0, sizeof(t));
    t.stopping = desktop_allcg_stopping;
    t.report = desktop_allcg_report;
    t.context = (void *)cancelled;
    HubAllCgPack pack;
    if (!hub_allcg_find_pack_for_game(&g, effective_root, &pack, &t)) {
        snprintf(out->message, sizeof(out->message), "%s",
                 t.error[0] ? t.error : "No All-CG save pack available for this game");
        return false;
    }
    int files = 0;
    char err[160] = "";
    if (!hub_allcg_install_pack(effective_root, &g, &pack, &t, &files, err, sizeof(err))) {
        snprintf(out->message, sizeof(out->message), "%s",
                 err[0] ? err : (t.error[0] ? t.error : "Failed to install All-CG saves"));
        return false;
    }
    out->ok = true;
    out->file_count = files;
    snprintf(out->message, sizeof(out->message), "Installed %d All-CG save files", files);
    return true;
}

static bool lowercase_trim_copy(const char *src, char *out, size_t cap)
{
    if (!src || !out || cap < 2)
        return false;
    while (*src == ' ' || *src == '\t' || *src == '\r' || *src == '\n')
        ++src;
    size_t len = strlen(src);
    while (len > 0 && (src[len - 1] == ' ' || src[len - 1] == '\t' ||
                       src[len - 1] == '\r' || src[len - 1] == '\n'))
        --len;
    if (len == 0 || len >= cap)
        return false;
    for (size_t i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)src[i];
        out[i] = (char)((c >= 'A' && c <= 'Z') ? (c - 'A' + 'a') : c);
    }
    out[len] = '\0';
    return true;
}

static bool parse_engine_prefix(const char *raw, int *engine_out, const char **name_out)
{
    if (!raw || !*raw)
        return false;
    const char *p = raw;
    if (strncmp(p, "local:", 6) == 0)
        p += 6;
    for (int e = 0; e < HUB_ENGINE_COUNT; ++e) {
        size_t id_len = strlen(hub_engines[e].id);
        if (strncmp(p, hub_engines[e].id, id_len) == 0 && p[id_len] == ':' && p[id_len + 1]) {
            if (engine_out)
                *engine_out = e;
            if (name_out)
                *name_out = p + id_len + 1;
            return true;
        }
    }
    return false;
}

static bool extract_root_and_name_from_dir(const char *install_dir,
                                           int *engine_io,
                                           char *root_out, size_t root_cap,
                                           char *name_out, size_t name_cap)
{
    if (!install_dir || !*install_dir || !root_out || !name_out)
        return false;
    size_t len = strlen(install_dir);
    while (len > 1 && install_dir[len - 1] == '/')
        --len;
    size_t slash = len;
    while (slash > 0 && install_dir[slash - 1] != '/')
        --slash;
    if (slash == 0 || slash >= len)
        return false;
    size_t name_len = len - slash;
    if (name_len == 0 || name_len >= name_cap)
        return false;
    size_t prefix_len = slash - 1;
    if (prefix_len < 7 || memcmp(install_dir + prefix_len - 6, "/games", 6) != 0)
        return false;
    size_t before_games = prefix_len - 6;
    for (int e = 0; e < HUB_ENGINE_COUNT; ++e) {
        size_t id_len = strlen(hub_engines[e].id);
        if (before_games > id_len &&
            install_dir[before_games - id_len - 1] == '/' &&
            memcmp(install_dir + before_games - id_len, hub_engines[e].id, id_len) == 0) {
            size_t root_len = before_games - id_len - 1;
            if (root_len == 0) {
                if (root_cap < 2)
                    return false;
                root_out[0] = '/';
                root_out[1] = '\0';
            } else {
                if (root_len >= root_cap)
                    return false;
                memcpy(root_out, install_dir, root_len);
                root_out[root_len] = '\0';
            }
            memcpy(name_out, install_dir + slash, name_len);
            name_out[name_len] = '\0';
            if (engine_io && (*engine_io < 0 || *engine_io >= HUB_ENGINE_COUNT))
                *engine_io = e;
            return true;
        }
    }
    return false;
}

static bool try_direct_official_slug(const char *raw, char *slug_out, size_t slug_cap)
{
    char norm[64];
    if (!lowercase_trim_copy(raw, norm, sizeof(norm)))
        return false;
    size_t cnt = 0;
    const HubOfficialStoreLink *direct = hub_official_store_lookup(norm, &cnt);
    if (direct == hub_official_store_fallback)
        return false;
    snprintf(slug_out, slug_cap, "%s", hub_official_store_canonical_id(norm));
    return true;
}

size_t alicehub_desktop_official_stores_lookup(const char *game_id,
                                               const char *install_dir,
                                               int engine,
                                               DesktopOfficialStoreLink *out_links,
                                               size_t max_links,
                                               char *slug_out,
                                               size_t slug_cap)
{
    if (slug_out && slug_cap)
        slug_out[0] = '\0';

    char slug[64] = "";
    int eff_engine = (engine >= 0 && engine < HUB_ENGINE_COUNT) ? engine : -1;
    const char *prefixed_name = NULL;
    int prefixed_engine = -1;
    bool has_prefix = game_id && parse_engine_prefix(game_id, &prefixed_engine, &prefixed_name);
    if (has_prefix && eff_engine < 0)
        eff_engine = prefixed_engine;

    /* 1. Direct canonical slug lookup (e.g. StorePage cards without an install dir). */
    if ((!install_dir || !*install_dir) && !has_prefix && game_id && *game_id)
        try_direct_official_slug(game_id, slug, sizeof(slug));

    /* 2. Installed game resolution via hub_allcg_resolve_game_slug (.alicehub-online-v1,
     *    catalog aliases, directory file markers, clone suffixes). */
    if (!slug[0]) {
        char dir_root[HUB_PATH_SIZE] = "";
        char dir_name[HUB_NAME_SIZE] = "";
        bool have_dir_parts = install_dir && *install_dir &&
                              extract_root_and_name_from_dir(install_dir, &eff_engine,
                                                             dir_root, sizeof(dir_root),
                                                             dir_name, sizeof(dir_name));

        const char *name = have_dir_parts ? dir_name : (has_prefix ? prefixed_name : game_id);
        const char *root = have_dir_parts ? dir_root : hub_root();

        if (name && *name) {
            HubGame g;
            HubEngine try_engine = (eff_engine >= 0 && eff_engine < HUB_ENGINE_COUNT)
                                       ? (HubEngine)eff_engine
                                       : HUB_XSYSTEM4;
            if (hub_game_init(&g, try_engine, name)) {
                char resolved[64] = "";
                if (hub_allcg_resolve_game_slug(&g, root, resolved, sizeof(resolved))) {
                    snprintf(slug, sizeof(slug), "%s", hub_official_store_canonical_id(resolved));
                }
            }
        }
    }

    /* 3. Fallback for install dirs outside <root>/<engine>/games/<name>. */
    if (!slug[0] && install_dir && *install_dir) {
        if (eff_engine >= 0 && eff_engine < HUB_ENGINE_COUNT) {
            const ModsGame *mg = mods_game(install_dir, (HubEngine)eff_engine);
            if (mg && mg->id && mg->id[0])
                try_direct_official_slug(mg->id, slug, sizeof(slug));
        }
        if (!slug[0]) {
            size_t len = strlen(install_dir);
            while (len > 1 && install_dir[len - 1] == '/')
                --len;
            const char *base = install_dir;
            for (size_t i = len; i > 0; --i) {
                if (install_dir[i - 1] == '/') {
                    base = install_dir + i;
                    break;
                }
            }
            size_t base_len = (size_t)((install_dir + len) - base);
            if (base_len > 0 && base_len < HUB_NAME_SIZE) {
                char base_name[HUB_NAME_SIZE];
                memcpy(base_name, base, base_len);
                base_name[base_len] = '\0';
                HubGame g;
                HubEngine try_engine = (eff_engine >= 0 && eff_engine < HUB_ENGINE_COUNT)
                                           ? (HubEngine)eff_engine
                                           : HUB_XSYSTEM4;
                if (hub_game_init(&g, try_engine, base_name)) {
                    char resolved[64] = "";
                    if (hub_allcg_resolve_game_slug(&g, hub_root(), resolved, sizeof(resolved))) {
                        snprintf(slug, sizeof(slug), "%s", hub_official_store_canonical_id(resolved));
                    }
                }
                if (!slug[0])
                    try_direct_official_slug(base_name, slug, sizeof(slug));
            }
        }
    }

    /* 4. Final direct lookup attempt on raw/unprefixed game_id. */
    if (!slug[0]) {
        const char *candidate = has_prefix ? prefixed_name : game_id;
        if (candidate && *candidate)
            try_direct_official_slug(candidate, slug, sizeof(slug));
    }

    size_t count = 0;
    const HubOfficialStoreLink *links = hub_official_store_lookup(slug, &count);
    if (slug_out && slug_cap) {
        if (links != hub_official_store_fallback && slug[0])
            snprintf(slug_out, slug_cap, "%s", slug);
        else
            slug_out[0] = '\0';
    }
    if (out_links && max_links > 0) {
        size_t n = count < max_links ? count : max_links;
        for (size_t i = 0; i < n; ++i) {
            out_links[i].store = links[i].store;
            out_links[i].lang = links[i].lang;
            out_links[i].url = links[i].url;
        }
    }
    return count;
}
