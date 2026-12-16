/* Desktop (Qt) replacements for the SDL-Hub hooks referenced by the shared C core.
 * The Qt client never calls hub_text_prompt() or hub_launch_game(); it launches engines with
 * QProcess (see src/launchplan.cpp). The HubApp stubs below only satisfy the linker. */
#include "desktop_core.h"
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
