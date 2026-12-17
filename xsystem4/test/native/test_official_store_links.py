"""Cross-platform consistency and Switch/Desktop Hub tests for official store links."""
from __future__ import annotations

import json
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest
from urllib.parse import urlparse


REPO = Path(__file__).resolve().parents[3]
DATA_PATH = REPO / "data/official_store_links.json"
GENERATOR = REPO / "scripts/generate_official_stores.py"
GAME_CATALOG_KT = REPO / "project/app/src/main/java/io/github/kichikuou/xsystem4/GameCatalog.kt"
IOS_ONLINE_CATALOG = REPO / "ios/App/OnlineGameCatalog.swift"
MACOS_ONLINE_CATALOG = REPO / "macos/Shared/OnlineGameCatalog.swift"
HUB = REPO / "cmake/switch/hub"

VALID_STORES = {
    "dlsite",
    "steam",
    "fanza",
    "mangagamer",
    "gog",
    "johren",
    "jast",
    "kagura",
    "dmm_pkg",
    "dlsite_maker",
    "alicesoft",
}
DIRECT_PURCHASE_STORES = VALID_STORES - {"alicesoft", "dlsite_maker"}
VALID_LANGS = {"zh-Hans", "zh-Hant", "ja", "en"}
DISALLOWED_HOSTS = {"web.archive.org", "retropc.net"}

SWIFT_BEGIN = "// BEGIN GENERATED OFFICIAL STORE CATALOG"
SWIFT_END = "// END GENERATED OFFICIAL STORE CATALOG"


def _load_builtin_game_ids() -> list[str]:
    kt = GAME_CATALOG_KT.read_text(encoding="utf-8")
    const_map = dict(re.findall(r'const val (ID_\w+) = "([^"]+)"', kt))
    order_block = kt.split("private val BUILT_IN_SELECT_ORDER: List<String> = listOf(", 1)[1]
    order_keys = re.findall(r"ID_\w+", order_block.split(")", 1)[0])
    return [const_map[k] for k in order_keys]


class OfficialStoreConsistencyTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.data = json.loads(DATA_PATH.read_text(encoding="utf-8"))

    def test_generator_check_exits_zero_and_macos_swift_matches_ios(self) -> None:
        proc = subprocess.run(
            [sys.executable, str(GENERATOR), "--check"],
            cwd=REPO,
            capture_output=True,
            text=True,
        )
        self.assertEqual(
            proc.returncode,
            0,
            f"generate_official_stores.py --check failed:\nstdout={proc.stdout}\nstderr={proc.stderr}",
        )

        ios_text = IOS_ONLINE_CATALOG.read_text(encoding="utf-8")
        macos_text = MACOS_ONLINE_CATALOG.read_text(encoding="utf-8")
        self.assertIn(SWIFT_BEGIN, ios_text)
        self.assertIn(SWIFT_END, ios_text)
        self.assertIn(SWIFT_BEGIN, macos_text)
        self.assertIn(SWIFT_END, macos_text)
        ios_block = ios_text[ios_text.index(SWIFT_BEGIN) : ios_text.index(SWIFT_END) + len(SWIFT_END)]
        macos_block = macos_text[
            macos_text.index(SWIFT_BEGIN) : macos_text.index(SWIFT_END) + len(SWIFT_END)
        ]
        self.assertEqual(ios_block, macos_block, "macos/Shared/OnlineGameCatalog.swift is out of sync with ios/App")

    def test_all_173_builtin_game_ids_exist_in_json(self) -> None:
        builtin_ids = _load_builtin_game_ids()
        self.assertEqual(len(builtin_ids), 173, f"Expected 173 built-in GameCatalog IDs, got {len(builtin_ids)}")
        self.assertEqual(len(set(builtin_ids)), 173, "Duplicate IDs found in BUILT_IN_SELECT_ORDER")

        games = self.data["games"]
        missing = [gid for gid in builtin_ids if gid not in games]
        self.assertEqual(missing, [], f"Missing built-in game IDs in official_store_links.json: {missing}")

        # Verify every generated Switch/Desktop online catalog slug resolves cleanly (direct or via alias)
        with tempfile.TemporaryDirectory() as tmp:
            inc = Path(tmp) / "online_catalog.inc"
            subprocess.run(
                [sys.executable, str(HUB / "generate_online_catalog.py"), str(REPO), str(inc)],
                check=True,
            )
            online_section = inc.read_text(encoding="utf-8").split("online_slug_aliases", 1)[0]
            slugs = re.findall(r'^\s*\{"([^"]+)",', online_section, re.M)
            self.assertEqual(len(slugs), 173)
            aliases = self.data.get("aliases", {})
            unmatched = [s for s in slugs if s not in games and aliases.get(s) not in games]
            self.assertEqual(unmatched, [], f"Unmatched online catalog slugs: {unmatched}")

    def test_all_urls_valid_https_unique_and_no_disallowed_hosts(self) -> None:
        self.assertEqual(self.data.get("version"), 1)
        fallback = self.data.get("fallback", [])
        self.assertGreaterEqual(len(fallback), 1, "Fallback links must not be empty")

        all_groups = [("__fallback__", fallback), *sorted(self.data["games"].items())]
        for gid, links in all_groups:
            self.assertIsInstance(links, list, f"{gid}: links must be a list")
            self.assertGreaterEqual(len(links), 1, f"{gid}: empty links list")
            seen_urls: set[str] = set()
            for item in links:
                store = item.get("store")
                lang = item.get("lang")
                url = item.get("url")
                self.assertIn(store, VALID_STORES, f"{gid}: invalid store {store!r}")
                self.assertIn(lang, VALID_LANGS, f"{gid}: invalid lang {lang!r}")
                self.assertIsInstance(url, str, f"{gid}: url must be string")
                self.assertEqual(url, url.strip(), f"{gid}: url has stray whitespace: {url!r}")
                parsed = urlparse(url)
                self.assertEqual(parsed.scheme, "https", f"{gid}: non-HTTPS url {url!r}")
                self.assertTrue(parsed.netloc, f"{gid}: missing host in {url!r}")
                host = (parsed.hostname or "").lower()
                for blocked in DISALLOWED_HOSTS:
                    self.assertFalse(
                        host == blocked or host.endswith("." + blocked),
                        f"{gid}: disallowed host {blocked!r} in {url!r}",
                    )
                self.assertNotIn("web.archive.org", url.lower(), f"{gid}: archive URL forbidden: {url!r}")
                self.assertNotIn("retropc.net", url.lower(), f"{gid}: retropc.net URL forbidden: {url!r}")
                self.assertNotIn(url, seen_urls, f"{gid}: duplicate URL {url!r}")
                seen_urls.add(url)

    def test_key_titles_have_verified_direct_purchase_pages_and_escalayer_alias(self) -> None:
        games = self.data["games"]
        aliases = self.data.get("aliases", {})

        self.assertEqual(aliases.get("escalayerreboot"), "escalayer_reboot")
        for alias, target in aliases.items():
            self.assertIn(target, games, f"Alias {alias!r} targets unknown game {target!r}")

        expected_key_stores = {
            "rance10": {"dlsite", "fanza", "alicesoft"},
            "dohnadohna": {"dlsite", "fanza", "mangagamer", "johren", "jast", "kagura", "alicesoft"},
            "evenicle": {"dlsite", "steam", "fanza", "mangagamer", "gog", "jast", "kagura", "alicesoft"},
            "rance03": {"dlsite", "steam", "fanza", "mangagamer", "alicesoft"},
            "sengokurance": {"dlsite", "steam", "fanza", "mangagamer", "gog", "jast", "kagura", "alicesoft"},
            "escalayer_reboot": {"dlsite", "fanza", "mangagamer", "gog", "jast", "kagura", "alicesoft"},
        }
        for gid, required_stores in expected_key_stores.items():
            self.assertIn(gid, games, f"Key title {gid!r} missing")
            links = games[gid]
            stores = {item["store"] for item in links}
            direct = [item for item in links if item["store"] in DIRECT_PURCHASE_STORES]
            self.assertGreaterEqual(len(direct), 2, f"{gid}: expected verified direct purchase pages")
            self.assertTrue(
                required_stores.issubset(stores),
                f"{gid}: expected stores {sorted(required_stores)}, got {sorted(stores)}",
            )


class SwitchHubOfficialStoreCTest(unittest.TestCase):
    def test_lookup_formatting_host_extraction_and_ui_flows(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            online_inc = tmp_path / "online_catalog.inc"
            subprocess.run(
                [sys.executable, str(HUB / "generate_online_catalog.py"), str(REPO), str(online_inc)],
                check=True,
            )

            # 1) Direct test of generated official_stores.inc lookup (canonical, alias, fallback)
            lookup_exe = tmp_path / "test_official_stores_inc"
            subprocess.run(
                [
                    "cc",
                    "-std=gnu11",
                    "-Wall",
                    "-Wextra",
                    "-Werror",
                    "-I",
                    str(HUB),
                    "-x",
                    "c",
                    "-",
                    "-o",
                    str(lookup_exe),
                ],
                input=r"""
#include "official_stores.inc"
#include <assert.h>
#include <string.h>

int main(void)
{
    /* Canonical ID lookup */
    size_t n = 0;
    const HubOfficialStoreLink *r10 = hub_official_store_lookup("rance10", &n);
    assert(r10 != NULL && n == 4);
    assert(!strcmp(r10[0].store, "dlsite") && !strcmp(r10[0].lang, "zh-Hans"));
    assert(strstr(r10[0].url, "VJ013573") != NULL);
    assert(!strcmp(r10[2].store, "fanza"));
    assert(!strcmp(r10[3].store, "alicesoft"));

    /* escalayerreboot alias resolves to escalayer_reboot */
    size_t n_alias = 0, n_canon = 0;
    const HubOfficialStoreLink *alias_links = hub_official_store_lookup("escalayerreboot", &n_alias);
    const HubOfficialStoreLink *canon_links = hub_official_store_lookup("escalayer_reboot", &n_canon);
    assert(alias_links == canon_links);
    assert(n_alias == n_canon && n_alias >= 6);
    assert(!strcmp(alias_links[0].store, "dlsite"));

    /* Fallback for unknown, empty, and NULL IDs */
    size_t n_unknown = 0, n_empty = 0, n_null = 0;
    const HubOfficialStoreLink *fb1 = hub_official_store_lookup("my_custom_unlisted_game", &n_unknown);
    const HubOfficialStoreLink *fb2 = hub_official_store_lookup("", &n_empty);
    const HubOfficialStoreLink *fb3 = hub_official_store_lookup(NULL, &n_null);
    assert(fb1 == hub_official_store_fallback && n_unknown == hub_official_store_fallback_count);
    assert(fb2 == hub_official_store_fallback && n_empty == hub_official_store_fallback_count);
    assert(fb3 == hub_official_store_fallback && n_null == hub_official_store_fallback_count);
    assert(n_unknown == 2);
    assert(!strcmp(fb1[0].store, "dlsite_maker"));
    assert(!strcmp(fb1[1].store, "alicesoft"));
    return 0;
}
""",
                text=True,
                check=True,
            )
            subprocess.run([str(lookup_exe)], cwd=tmp, check=True)

            # 2) Full compiled C test of official_store.c + details.c + online.c + model.c
            hub_exe = tmp_path / "test_official_store_hub_ui"
            subprocess.run(
                [
                    "cc",
                    "-std=gnu11",
                    "-Wall",
                    "-Wextra",
                    "-Werror",
                    "-DALICEHUB_LINUX",
                    "-I",
                    str(tmp_path),
                    "-I",
                    str(HUB),
                    str(HUB / "model.c"),
                    str(HUB / "official_store.c"),
                    str(HUB / "details.c"),
                    str(HUB / "online.c"),
                    "-x",
                    "c",
                    "-",
                    "-o",
                    str(hub_exe),
                    "-lpthread",
                ],
                input=r"""
#include "allcg_saves.h"
#include "hub.h"
#include "install_transaction.h"
#include "official_store.h"
#include "online_install.h"
#include "platform.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

void hub_register_online(HubApp *app);

static const HubScreen *g_screens[32];
static size_t g_screen_count = 0;
static const HubActionEntry *g_actions[HUB_ACTION_GROUPS][32];
static size_t g_action_count[HUB_ACTION_GROUPS];

static char g_last_pushed[64];
static bool g_last_pushed_has_game = false;
static HubGame g_last_pushed_game;
static int g_pop_calls = 0;
static int g_wait_release_calls = 0;

static char g_last_heading_title[128];
static char g_last_heading_sub[256];
static char g_last_toast[256];
static char g_last_dialog_title[128];
static char g_last_dialog_detail[512];
static char g_last_hint_confirm[128];
static char g_last_hint_back[128];
static char g_last_hint_action[128];
static char g_last_hint_secondary[128];
static bool g_last_hint_paging = false;

static char g_list_titles[32][128];
static char g_list_subtitles[32][128];
static size_t g_list_count = 0;
static size_t g_list_focus = 0;

static char g_last_opened_url[512];
static int g_open_url_calls = 0;
static bool g_open_url_result = true;

static bool g_inspect_result = true;
static bool g_inspect_conflict = false;

/* Platform & Hub stubs */
const char *hub_root(void) { return "root"; }
const char *hub_storage_label(void) { return "SD"; }
const char *hub_platform_badge(void) { return "LINUX"; }
uint64_t hub_monotonic_ns(void) { return 1000000000ULL; }
bool hub_socket_acquire(void) { return true; }
void hub_socket_release(void) {}
bool hub_https_ready(void) { return true; }
void hub_exit_lock(void) {}
void hub_exit_unlock(void) {}
void hub_lifecycle_register(HubLifecycleNode *n, HubLifecycleCallback cb, void *ud) {
    (void)n; (void)cb; (void)ud;
}
void hub_lifecycle_unregister(HubLifecycleNode *n) { (void)n; }
bool hub_text_prompt(HubApp *app, const char *h, const char *g, const char *init,
                     bool num, char *out, size_t cap) {
    (void)app; (void)h; (void)g; (void)init; (void)num; (void)out; (void)cap;
    return false;
}
bool hub_open_url(const char *url) {
    g_open_url_calls++;
    snprintf(g_last_opened_url, sizeof(g_last_opened_url), "%s", url ? url : "");
    return g_open_url_result;
}
bool hub_register_screen(HubApp *app, const HubScreen *s) {
    (void)app;
    g_screens[g_screen_count++] = s;
    return true;
}
bool hub_register_action(HubApp *app, HubActionGroup g, const HubActionEntry *e) {
    (void)app;
    g_actions[g][g_action_count[g]++] = e;
    return true;
}
const HubActionEntry *hub_action_entry(const HubApp *app, HubActionGroup g,
                                       const HubGame *game, size_t index) {
    (void)app;
    for (size_t i = 0; i < g_action_count[g]; ++i) {
        const HubActionEntry *e = g_actions[g][i];
        if ((!e->available || e->available(game)) && !index--)
            return e;
    }
    return NULL;
}
bool hub_push(HubApp *app, const char *id, const HubGame *game) {
    (void)app;
    snprintf(g_last_pushed, sizeof(g_last_pushed), "%s", id ? id : "");
    g_last_pushed_has_game = game != NULL;
    if (game)
        g_last_pushed_game = *game;
    return true;
}
bool hub_pop(HubApp *app) { (void)app; g_pop_calls++; return true; }
void hub_wait_for_release(HubApp *app) { (void)app; g_wait_release_calls++; }
void hub_dialog(HubApp *app, const char *title, const char *detail) {
    (void)app;
    snprintf(g_last_dialog_title, sizeof(g_last_dialog_title), "%s", title ? title : "");
    snprintf(g_last_dialog_detail, sizeof(g_last_dialog_detail), "%s", detail ? detail : "");
}
void hub_toast(HubApp *app, const char *message) {
    (void)app;
    snprintf(g_last_toast, sizeof(g_last_toast), "%s", message ? message : "");
}
bool hub_refresh_library(HubApp *app) { (void)app; return true; }
void hub_launch(HubApp *app, const HubGame *game) { (void)app; (void)game; }
void hub_heading(HubApp *app, const char *title, const char *subtitle) {
    (void)app;
    snprintf(g_last_heading_title, sizeof(g_last_heading_title), "%s", title ? title : "");
    snprintf(g_last_heading_sub, sizeof(g_last_heading_sub), "%s", subtitle ? subtitle : "");
}
void hub_link_card(HubApp *app, const char *detail, const char *url) {
    (void)app; (void)detail; (void)url;
}
void hub_empty(HubApp *app, const char *title, const char *detail) {
    (void)app; (void)title; (void)detail;
}
void hub_hints_extra(HubApp *app, const char *confirm, const char *back, const char *action,
                     const char *secondary, bool paging) {
    (void)app;
    snprintf(g_last_hint_confirm, sizeof(g_last_hint_confirm), "%s", confirm ? confirm : "");
    snprintf(g_last_hint_back, sizeof(g_last_hint_back), "%s", back ? back : "");
    snprintf(g_last_hint_action, sizeof(g_last_hint_action), "%s", action ? action : "");
    snprintf(g_last_hint_secondary, sizeof(g_last_hint_secondary), "%s", secondary ? secondary : "");
    g_last_hint_paging = paging;
}
void hub_hints(HubApp *app, const char *confirm, const char *back, const char *action) {
    hub_hints_extra(app, confirm, back, action, NULL, true);
}
bool hub_move_focus(size_t *focus, size_t count, size_t columns, size_t page, HubInput event) {
    if (!count || !columns || !page)
        return false;
    if (*focus >= count)
        *focus = 0;
    size_t step;
    switch (event) {
    case HUB_LEFT: case HUB_RIGHT: step = 1; break;
    case HUB_UP: case HUB_DOWN: step = columns; break;
    case HUB_PREV_PAGE: case HUB_NEXT_PAGE: step = page; break;
    default: return false;
    }
    if (event == HUB_LEFT || event == HUB_UP || event == HUB_PREV_PAGE)
        *focus = step > *focus ? 0 : *focus - step;
    else
        *focus += step < count - *focus ? step : count - *focus - 1;
    return true;
}
void hub_list_art(HubApp *app, size_t count, size_t focus, HubItems items,
                  HubArtworkKey artwork, const void *data) {
    (void)app; (void)artwork;
    g_list_count = count;
    g_list_focus = focus;
    for (size_t i = 0; i < count && i < 32; ++i) {
        HubItem it = items(data, i);
        snprintf(g_list_titles[i], sizeof(g_list_titles[i]), "%s", it.title ? it.title : "");
        snprintf(g_list_subtitles[i], sizeof(g_list_subtitles[i]), "%s", it.subtitle ? it.subtitle : "");
    }
}
void hub_list(HubApp *app, size_t count, size_t focus, HubItems items, const void *data) {
    hub_list_art(app, count, focus, items, NULL, data);
}
bool hub_progress_publish(const HubProgress *p) { (void)p; return true; }
size_t hub_progress_snapshot(HubProgress *p, size_t cap) { (void)p; (void)cap; return 0; }
void hub_progress_remove(const char *id) { (void)id; }
void hub_notify_redraw(void) {}

/* Online install / transaction stubs */
bool hub_install_recover(const char *root) { (void)root; return true; }
bool online_inspect(const char *id, OnlinePlan *plan, OnlineTransfer *transfer) {
    memset(plan, 0, sizeof(*plan));
    if (!g_inspect_result) {
        snprintf(transfer->error, sizeof(transfer->error), "simulated error");
        return false;
    }
    plan->game.engine = HUB_XSYSTEM4;
    snprintf(plan->game.name, sizeof(plan->game.name), "%s", id);
    plan->download_bytes = 10485760ULL;
    plan->stage_bytes = 20971520ULL;
    plan->available_bytes = 1073741824ULL;
    plan->conflict = g_inspect_conflict;
    return true;
}
bool online_install(const char *id, const OnlinePlan *plan, OnlineTransfer *transfer, OnlineStep stage) {
    (void)id; (void)plan; (void)transfer; (void)stage;
    return false;
}
bool online_clear_cache(const char *id) { (void)id; return true; }
void online_transfer_cleanup(OnlineTransfer *transfer) { (void)transfer; }

/* Deterministic slug resolver stub exercising canonical, alias, and custom fallback */
bool hub_allcg_resolve_game_slug(const HubGame *game, const char *root,
                                 char *slug_out, size_t slug_cap) {
    (void)root;
    if (!game || !slug_out || slug_cap < 2)
        return false;
    if (!strcmp(game->name, "Rance 10")) {
        snprintf(slug_out, slug_cap, "rance10");
        return true;
    }
    if (!strcmp(game->name, "Escalayer Reboot")) {
        /* Matches real allcg_saves.c canonicalize_slug returning "escalayerreboot" */
        snprintf(slug_out, slug_cap, "escalayerreboot");
        return true;
    }
    return false;
}

static const HubScreen *find_screen(const char *id)
{
    for (size_t i = 0; i < g_screen_count; ++i)
        if (!strcmp(g_screens[i]->id, id))
            return g_screens[i];
    return NULL;
}

static void write_file(const char *path, const char *data)
{
    FILE *fp = fopen(path, "wb");
    assert(fp && fputs(data, fp) >= 0 && !fclose(fp));
}

int main(void)
{
    /* --- 1. Store label formatting across zh / ja / en --- */
    char buf[128];
    assert(hub_official_store_format_label("dlsite", "zh-Hans", HUB_LANG_ZH, buf, sizeof(buf)));
    assert(!strcmp(buf, "DLsite · 官方简体中文"));
    assert(hub_official_store_format_label("dlsite", "zh-Hant", HUB_LANG_ZH, buf, sizeof(buf)));
    assert(!strcmp(buf, "DLsite · 官方繁体中文"));
    assert(hub_official_store_format_label("dlsite", "ja", HUB_LANG_ZH, buf, sizeof(buf)));
    assert(!strcmp(buf, "DLsite · 日文原版"));
    assert(hub_official_store_format_label("steam", "en", HUB_LANG_ZH, buf, sizeof(buf)));
    assert(!strcmp(buf, "Steam · 英文版"));
    assert(hub_official_store_format_label("fanza", "ja", HUB_LANG_ZH, buf, sizeof(buf)));
    assert(!strcmp(buf, "FANZA / DMM · 数字版"));
    assert(hub_official_store_format_label("dmm_pkg", "ja", HUB_LANG_ZH, buf, sizeof(buf)));
    assert(!strcmp(buf, "DMM / FANZA · 合集/实体版"));
    assert(hub_official_store_format_label("dlsite_maker", "ja", HUB_LANG_ZH, buf, sizeof(buf)));
    assert(!strcmp(buf, "DLsite · AliceSoft 官方社团页"));
    assert(hub_official_store_format_label("alicesoft", "ja", HUB_LANG_ZH, buf, sizeof(buf)));
    assert(!strcmp(buf, "AliceSoft 官网"));

    assert(hub_official_store_format_label("dlsite", "zh-Hans", HUB_LANG_EN, buf, sizeof(buf)));
    assert(!strcmp(buf, "DLsite · Simplified Chinese"));
    assert(hub_official_store_format_label("steam", "en", HUB_LANG_EN, buf, sizeof(buf)));
    assert(!strcmp(buf, "Steam · English"));
    assert(hub_official_store_format_label("fanza", "ja", HUB_LANG_EN, buf, sizeof(buf)));
    assert(!strcmp(buf, "FANZA / DMM · Digital"));
    assert(hub_official_store_format_label("mangagamer", "en", HUB_LANG_EN, buf, sizeof(buf)));
    assert(!strcmp(buf, "MangaGamer · English"));
    assert(hub_official_store_format_label("gog", "en", HUB_LANG_EN, buf, sizeof(buf)));
    assert(!strcmp(buf, "GOG · English"));
    assert(hub_official_store_format_label("johren", "en", HUB_LANG_EN, buf, sizeof(buf)));
    assert(!strcmp(buf, "Johren · English"));
    assert(hub_official_store_format_label("jast", "en", HUB_LANG_EN, buf, sizeof(buf)));
    assert(!strcmp(buf, "JAST USA · English"));
    assert(hub_official_store_format_label("kagura", "en", HUB_LANG_EN, buf, sizeof(buf)));
    assert(!strcmp(buf, "Kagura Games · English"));
    assert(hub_official_store_format_label("dlsite_maker", "ja", HUB_LANG_EN, buf, sizeof(buf)));
    assert(!strcmp(buf, "DLsite · AliceSoft Catalog"));
    assert(hub_official_store_format_label("alicesoft", "ja", HUB_LANG_EN, buf, sizeof(buf)));
    assert(!strcmp(buf, "AliceSoft Official Site"));

    assert(hub_official_store_format_label("dlsite", "zh-Hans", HUB_LANG_JA, buf, sizeof(buf)));
    assert(!strcmp(buf, "DLsite · 公式簡体字中国語"));
    assert(hub_official_store_format_label("fanza", "ja", HUB_LANG_JA, buf, sizeof(buf)));
    assert(!strcmp(buf, "FANZA / DMM・DL版"));
    assert(hub_official_store_format_label("alicesoft", "ja", HUB_LANG_JA, buf, sizeof(buf)));
    assert(!strcmp(buf, "アリスソフト公式サイト"));

    /* Unknown store falls back cleanly to raw store key */
    assert(hub_official_store_format_label("custom_store", "en", HUB_LANG_EN, buf, sizeof(buf)));
    assert(!strcmp(buf, "custom_store"));
    assert(!hub_official_store_format_label("", "en", HUB_LANG_EN, buf, sizeof(buf)));
    assert(!hub_official_store_format_label(NULL, "en", HUB_LANG_EN, buf, sizeof(buf)));

    /* --- 2. Host extraction & normalized ID count --- */
    assert(hub_official_store_extract_host("https://www.dlsite.com/pro/work/=/product_id/VJ013573.html", buf, sizeof(buf)));
    assert(!strcmp(buf, "dlsite.com"));
    assert(hub_official_store_extract_host("https://dlsoft.dmm.co.jp/detail/alice_0046/", buf, sizeof(buf)));
    assert(!strcmp(buf, "dlsoft.dmm.co.jp"));
    assert(hub_official_store_extract_host("https://store.steampowered.com/app/955560/?l=english", buf, sizeof(buf)));
    assert(!strcmp(buf, "store.steampowered.com"));
    assert(!hub_official_store_extract_host("", buf, sizeof(buf)));
    assert(!hub_official_store_extract_host(NULL, buf, sizeof(buf)));

    assert(hub_official_store_count_for_id("rance10") == 4);
    assert(hub_official_store_count_for_id("  Rance10  ") == 4);
    assert(hub_official_store_count_for_id("dohnadohna") == 9);
    assert(hub_official_store_count_for_id("escalayerreboot") == hub_official_store_count_for_id("escalayer_reboot"));
    assert(hub_official_store_count_for_id("escalayerreboot") == 7);
    assert(hub_official_store_count_for_id("unknown_custom_game") == 2);

    /* --- 3. Register screens & verify installed details screen integration --- */
    assert(!mkdir("root", 0700));
    assert(!mkdir("root/xsystem4", 0700));
    assert(!mkdir("root/xsystem4/games", 0700));
    assert(!mkdir("root/xsystem4/games/Rance 10", 0700));
    assert(!mkdir("root/xsystem4/games/Escalayer Reboot", 0700));
    assert(!mkdir("root/xsystem4/games/MyCustomGame", 0700));
    write_file("root/.online-consent-v1", "1");

    hub_language_apply(HUB_LANG_ZH, 2);
    assert(hub_register_details_screen(NULL));
    hub_register_official_store(NULL);
    hub_register_online(NULL);

    const HubScreen *details = find_screen("details");
    const HubScreen *store = find_screen(HUB_OFFICIAL_STORE_SCREEN);
    const HubScreen *online_catalog = find_screen("online.catalog");
    const HubScreen *online_detail = find_screen("online.detail");
    assert(details && store && online_catalog && online_detail);

    HubGame rance10;
    assert(hub_game_init(&rance10, HUB_XSYSTEM4, "Rance 10"));
    size_t focus = (size_t)-1;
    details->draw(NULL, &focus, &rance10);
    /* Verify "支持正版" appears as a detail action item AND as Y hint */
    size_t support_idx = 999;
    for (size_t i = 0; i < g_list_count; ++i)
        if (!strcmp(g_list_titles[i], "支持正版"))
            support_idx = i;
    assert(support_idx < g_list_count);
    assert(!strcmp(g_last_hint_secondary, "支持正版"));

    /* Confirming the action item pushes official.store with game */
    focus = support_idx;
    g_last_pushed[0] = '\0';
    assert(details->input(NULL, &focus, &rance10, HUB_CONFIRM));
    assert(!strcmp(g_last_pushed, "official.store"));
    assert(g_last_pushed_has_game && !strcmp(g_last_pushed_game.name, "Rance 10"));

    /* Pressing Y shortcut from row 0 also pushes official.store with game */
    focus = 0;
    g_last_pushed[0] = '\0';
    assert(details->input(NULL, &focus, &rance10, HUB_SECONDARY));
    assert(!strcmp(g_last_pushed, "official.store"));

    /* --- 4. Official store modal for installed Rance 10 (zh), Escalayer Reboot (alias), Custom (fallback) --- */
    size_t s_focus = (size_t)-1;
    store->draw(NULL, &s_focus, &rance10);
    assert(s_focus == 0);
    assert(!strcmp(g_last_heading_title, "支持正版"));
    assert(g_list_count == 4);
    assert(!strcmp(g_list_titles[0], "DLsite · 官方简体中文"));
    assert(!strcmp(g_list_subtitles[0], "dlsite.com"));
    assert(!strcmp(g_list_titles[2], "FANZA / DMM · 数字版"));
    assert(!strcmp(g_list_subtitles[2], "dlsoft.dmm.co.jp"));
    assert(!strcmp(g_list_titles[3], "AliceSoft 官网"));
    assert(!strcmp(g_list_subtitles[3], "alicesoft.com"));

    /* Confirm opens URL successfully */
    g_open_url_calls = 0;
    g_open_url_result = true;
    g_last_toast[0] = '\0';
    g_last_dialog_title[0] = '\0';
    assert(store->input(NULL, &s_focus, &rance10, HUB_CONFIRM));
    assert(g_open_url_calls == 1);
    assert(strstr(g_last_opened_url, "VJ013573") != NULL);
    assert(g_last_toast[0] != '\0');
    assert(g_last_dialog_title[0] == '\0');

    /* Confirm when browser fails -> friendly toast + URL dialog */
    s_focus = 2; /* FANZA */
    g_open_url_result = false;
    g_last_toast[0] = '\0';
    g_last_dialog_title[0] = '\0';
    g_last_dialog_detail[0] = '\0';
    assert(store->input(NULL, &s_focus, &rance10, HUB_CONFIRM));
    assert(!strcmp(g_last_opened_url, "https://dlsoft.dmm.co.jp/detail/alice_0046/"));
    assert(g_last_toast[0] != '\0');
    assert(g_last_dialog_title[0] != '\0');
    assert(!strcmp(g_last_dialog_detail, "https://dlsoft.dmm.co.jp/detail/alice_0046/"));

    /* X (HUB_ACTION) views full URL in dialog */
    g_last_dialog_title[0] = '\0';
    g_last_dialog_detail[0] = '\0';
    assert(store->input(NULL, &s_focus, &rance10, HUB_ACTION));
    assert(!strcmp(g_last_dialog_title, "FANZA / DMM · 数字版"));
    assert(!strcmp(g_last_dialog_detail, "https://dlsoft.dmm.co.jp/detail/alice_0046/"));

    /* Escalayer Reboot resolves via escalayerreboot alias -> 7 verified links */
    HubGame esca;
    assert(hub_game_init(&esca, HUB_XSYSTEM4, "Escalayer Reboot"));
    hub_language_apply(HUB_LANG_EN, 0);
    s_focus = (size_t)-1;
    store->draw(NULL, &s_focus, &esca);
    assert(!strcmp(g_last_heading_title, "Support Official"));
    assert(g_list_count == 7);
    assert(!strcmp(g_list_titles[0], "DLsite · Japanese"));
    assert(!strcmp(g_list_titles[3], "GOG · English"));
    assert(!strcmp(g_list_subtitles[3], "gog.com"));
    assert(g_last_hint_paging == true);

    /* Custom unrecognized game falls back to AliceSoft maker + official site */
    HubGame custom;
    assert(hub_game_init(&custom, HUB_XSYSTEM4, "MyCustomGame"));
    hub_language_apply(HUB_LANG_JA, 1);
    s_focus = (size_t)-1;
    store->draw(NULL, &s_focus, &custom);
    assert(!strcmp(g_last_heading_title, "正規品を応援"));
    assert(g_list_count == 2);
    assert(!strcmp(g_list_titles[0], "DLsite・アリスソフト公式ページ"));
    assert(!strcmp(g_list_titles[1], "アリスソフト公式サイト"));
    /* Back returns false so app stack pops */
    assert(!store->input(NULL, &s_focus, &custom, HUB_BACK));

    /* --- 5. Online catalog detail screen integration (online.c) --- */
    hub_language_apply(HUB_LANG_ZH, 2);
    size_t cat_focus = 0;
    online_catalog->draw(NULL, &cat_focus, NULL);
    /* Find dohnadohna in online catalog */
    size_t dohna_idx = 999;
    for (size_t i = 0; i < g_list_count; ++i) {
        if (!strcmp(g_list_subtitles[i], "dohnadohna")) {
            dohna_idx = i;
            break;
        }
    }
    /* Note: g_list_subtitles only captures first 32 items; pick whichever is in first 32 or use direct open */
    assert(g_list_count >= 173);
    size_t picked = dohna_idx < 32 ? dohna_idx : 0;
    char picked_id[128];
    snprintf(picked_id, sizeof(picked_id), "%s", g_list_subtitles[picked]);
    size_t expected_stores = hub_official_store_count_for_id(picked_id);
    assert(expected_stores >= 2);

    g_inspect_result = true;
    g_inspect_conflict = false;
    g_last_pushed[0] = '\0';
    cat_focus = picked;
    assert(online_catalog->input(NULL, &cat_focus, NULL, HUB_CONFIRM));
    assert(!strcmp(g_last_pushed, "online.detail"));

    /* Wait for worker thread to finish inspect */
    size_t od_focus = (size_t)-1;
    for (int spins = 0; spins < 500; ++spins) {
        online_detail->draw(NULL, &od_focus, NULL);
        if (g_list_count == 6)
            break;
        struct timespec ts = {0, 2000000};
        nanosleep(&ts, NULL);
    }
    assert(g_list_count == 6);
    assert(!strcmp(g_list_titles[5], "支持正版"));
    assert(strstr(g_list_subtitles[5], "官方渠道") != NULL);
    assert(!strcmp(g_last_hint_secondary, "支持正版"));

    /* Row 0 confirm still goes to online.confirm */
    od_focus = 0;
    g_last_pushed[0] = '\0';
    assert(online_detail->input(NULL, &od_focus, NULL, HUB_CONFIRM));
    assert(!strcmp(g_last_pushed, "online.confirm"));

    /* Pressing Y shortcut on online.detail opens official.store */
    g_last_pushed[0] = '\0';
    assert(online_detail->input(NULL, &od_focus, NULL, HUB_SECONDARY));
    assert(!strcmp(g_last_pushed, "official.store"));
    assert(!g_last_pushed_has_game);

    /* Navigating to row 5 ("支持正版") and confirming also opens official.store */
    assert(online_detail->input(NULL, &od_focus, NULL, HUB_NEXT_PAGE));
    assert(od_focus == 5);
    online_detail->draw(NULL, &od_focus, NULL);
    assert(!strcmp(g_last_hint_confirm, "打开"));
    g_last_pushed[0] = '\0';
    assert(online_detail->input(NULL, &od_focus, NULL, HUB_CONFIRM));
    assert(!strcmp(g_last_pushed, "official.store"));

    /* Direct online open for dohnadohna -> 9 links, multi-page navigation works */
    assert(hub_official_store_open_online(NULL, "dohnadohna", "Dohna Dohna"));
    s_focus = (size_t)-1;
    store->draw(NULL, &s_focus, NULL);
    assert(g_list_count == 9);
    assert(!strcmp(g_list_titles[0], "DLsite · 官方简体中文"));
    assert(g_last_hint_paging == true);
    assert(store->input(NULL, &s_focus, NULL, HUB_NEXT_PAGE));
    assert(s_focus == 5);
    g_open_url_result = true;
    g_open_url_calls = 0;
    assert(store->input(NULL, &s_focus, NULL, HUB_CONFIRM));
    assert(g_open_url_calls == 1);
    assert(strstr(g_last_opened_url, "johren.games") != NULL);

    /* Online open with escalayerreboot CDN slug -> resolves alias to escalayer_reboot */
    assert(hub_official_store_open_online(NULL, "escalayerreboot", "Beat Angel Escalayer R"));
    s_focus = (size_t)-1;
    store->draw(NULL, &s_focus, NULL);
    assert(g_list_count == 7);
    assert(!strcmp(g_list_subtitles[0], "dlsite.com"));

    return 0;
}
""",
                text=True,
                check=True,
            )
            subprocess.run([str(hub_exe)], cwd=tmp, check=True)


if __name__ == "__main__":
    unittest.main()
