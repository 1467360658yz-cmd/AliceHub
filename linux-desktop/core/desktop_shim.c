/* Desktop (Qt) replacements for the SDL-Hub hooks referenced by the shared C core.
 * The Qt client never calls hub_text_prompt() or hub_launch_game(); it launches engines with
 * QProcess (see src/launchplan.cpp). The HubApp stubs below only satisfy the linker. */
#include "desktop_core.h"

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
void alicehub_desktop_set_online_consent(bool enabled) { desktop_online_consent = enabled; }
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
