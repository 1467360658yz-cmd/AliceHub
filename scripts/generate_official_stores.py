#!/usr/bin/env python3
"""Generate cross-platform official purchase store lookup tables from data/official_store_links.json.

Single source of truth: data/official_store_links.json
Targets updated by --sync:
  - project/app/src/main/java/io/github/kichikuou/xsystem4/OfficialStoreCatalog.kt
  - ios/App/OnlineGameCatalog.swift (delimited generated section; port to macos/Shared via port-pages.py)
  - windows/AliceHub.Core/OfficialStoreCatalog.cs
  - cmake/switch/hub/official_stores.inc
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path
from urllib.parse import urlparse

ROOT = Path(__file__).resolve().parent.parent
DATA_PATH = ROOT / "data/official_store_links.json"

ANDROID_OUT = ROOT / "project/app/src/main/java/io/github/kichikuou/xsystem4/OfficialStoreCatalog.kt"
IOS_ONLINE_CATALOG = ROOT / "ios/App/OnlineGameCatalog.swift"
WINDOWS_OUT = ROOT / "windows/AliceHub.Core/OfficialStoreCatalog.cs"
C_CORE_OUT = ROOT / "cmake/switch/hub/official_stores.inc"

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
VALID_LANGS = {"zh-Hans", "zh-Hant", "ja", "en"}

SWIFT_BEGIN = "// BEGIN GENERATED OFFICIAL STORE CATALOG"
SWIFT_END = "// END GENERATED OFFICIAL STORE CATALOG"


def c_escape(s: str) -> str:
    return s.replace("\\", "\\\\").replace('"', '\\"')


def load_data(path: Path = DATA_PATH) -> dict:
    data = json.loads(path.read_text(encoding="utf-8"))
    assert data.get("version") == 1, f"Unsupported version: {data.get('version')}"
    fallback = data.get("fallback", [])
    assert fallback, "fallback store list must not be empty"
    games = data.get("games", {})
    assert len(games) >= 173, f"Expected >= 173 games, got {len(games)}"
    for gid, links in [("__fallback__", fallback), *games.items()]:
        assert links, f"{gid}: empty links list"
        seen_urls = set()
        for item in links:
            store = item["store"]
            lang = item["lang"]
            url = item["url"]
            assert store in VALID_STORES, f"{gid}: invalid store {store!r}"
            assert lang in VALID_LANGS, f"{gid}: invalid lang {lang!r}"
            parsed = urlparse(url)
            assert parsed.scheme == "https" and parsed.netloc, f"{gid}: invalid HTTPS URL {url!r}"
            assert url not in seen_urls, f"{gid}: duplicate URL {url!r}"
            seen_urls.add(url)
    return data


def render_kotlin(data: dict) -> str:
    lines = [
        "package io.github.kichikuou.xsystem4",
        "",
        "import android.net.Uri",
        "import java.util.Locale",
        "",
        "// AUTO-GENERATED from data/official_store_links.json by scripts/generate_official_stores.py.",
        "// Do not edit manually.",
        "",
        "data class OfficialStoreLink(",
        "    val store: String,",
        "    val lang: String,",
        "    val url: String,",
        ") {",
        "    val host: String",
        "        get() = runCatching { Uri.parse(url).host.orEmpty().removePrefix(\"www.\") }.getOrDefault(\"\")",
        "",
        "    fun displayName(uiLang: String): String = OfficialStoreCatalog.formatStoreLabel(store, lang, uiLang)",
        "}",
        "",
        "object OfficialStoreCatalog {",
        "    private val aliases: Map<String, String> = mapOf(",
    ]
    for alias, target in sorted(data.get("aliases", {}).items()):
        lines.append(f'        "{c_escape(alias)}" to "{c_escape(target)}",')
    lines += [
        "    )",
        "",
        "    val fallbackLinks: List<OfficialStoreLink> = listOf(",
    ]
    for item in data["fallback"]:
        lines.append(
            f'        OfficialStoreLink("{c_escape(item["store"])}", "{c_escape(item["lang"])}", "{c_escape(item["url"])}"),'
        )
    lines += [
        "    )",
        "",
        "    private val games: Map<String, List<OfficialStoreLink>> = mapOf(",
    ]
    for gid, links in sorted(data["games"].items()):
        items = ", ".join(
            f'OfficialStoreLink("{c_escape(x["store"])}", "{c_escape(x["lang"])}", "{c_escape(x["url"])}")'
            for x in links
        )
        lines.append(f'        "{c_escape(gid)}" to listOf({items}),')
    lines += [
        "    )",
        "",
        "    fun resolveGameId(rawId: String?): String {",
        "        val key = rawId?.trim()?.lowercase(Locale.ROOT).orEmpty()",
        "        return aliases[key] ?: key",
        "    }",
        "",
        "    fun linksFor(gameId: String?): List<OfficialStoreLink> {",
        "        val canonical = resolveGameId(gameId)",
        "        return games[canonical] ?: fallbackLinks",
        "    }",
        "",
        "    fun hasDirectStorePage(gameId: String?): Boolean {",
        "        return linksFor(gameId).any { it.store != \"alicesoft\" && it.store != \"dlsite_maker\" }",
        "    }",
        "",
        "    fun formatStoreLabel(store: String, lang: String, uiLang: String): String {",
        "        val isZh = uiLang.startsWith(\"zh\", ignoreCase = true)",
        "        val isJa = uiLang.startsWith(\"ja\", ignoreCase = true)",
        "        val langTag = when (lang) {",
        "            \"zh-Hans\" -> if (isZh) \"官方简体中文\" else if (isJa) \"公式簡体字中国語\" else \"Simplified Chinese\"",
        "            \"zh-Hant\" -> if (isZh) \"官方繁体中文\" else if (isJa) \"公式繁体字中国語\" else \"Traditional Chinese\"",
        "            \"en\" -> if (isZh) \"英文版\" else if (isJa) \"英語版\" else \"English\"",
        "            else -> if (isZh) \"日文原版\" else if (isJa) \"日本語版\" else \"Japanese\"",
        "        }",
        "        return when (store) {",
        "            \"dlsite\" -> \"DLsite · $langTag\"",
        "            \"steam\" -> \"Steam · $langTag\"",
        "            \"fanza\" -> if (isZh) \"FANZA / DMM · 数字版\" else if (isJa) \"FANZA / DMM・DL版\" else \"FANZA / DMM · Digital\"",
        "            \"mangagamer\" -> \"MangaGamer · $langTag\"",
        "            \"gog\" -> \"GOG · $langTag\"",
        "            \"johren\" -> \"Johren · $langTag\"",
        "            \"jast\" -> \"JAST USA · $langTag\"",
        "            \"kagura\" -> \"Kagura Games · $langTag\"",
        "            \"dmm_pkg\" -> if (isZh) \"DMM / FANZA · 合集/实体版\" else if (isJa) \"DMM / FANZA・パッケージ\" else \"DMM / FANZA · Package\"",
        "            \"dlsite_maker\" -> if (isZh) \"DLsite · AliceSoft 官方社团页\" else if (isJa) \"DLsite・アリスソフト公式ページ\" else \"DLsite · AliceSoft Catalog\"",
        "            \"alicesoft\" -> if (isZh) \"AliceSoft 官网\" else if (isJa) \"アリスソフト公式サイト\" else \"AliceSoft Official Site\"",
        "            else -> store",
        "        }",
        "    }",
        "}",
        "",
    ]
    return "\n".join(lines)


def render_swift_block(data: dict) -> str:
    lines = [
        SWIFT_BEGIN,
        "// AUTO-GENERATED from data/official_store_links.json by scripts/generate_official_stores.py.",
        "// Do not edit manually.",
        "",
        "struct OfficialStoreLink: Identifiable, Hashable {",
        "    let store: String",
        "    let lang: String",
        "    let url: String",
        "    var id: String { url }",
        "",
        "    var host: String {",
        "        let raw = URL(string: url)?.host ?? \"\"",
        "        return raw.hasPrefix(\"www.\") ? String(raw.dropFirst(4)) : raw",
        "    }",
        "",
        "    func displayName(locale: Locale = .current) -> String {",
        "        OfficialStoreCatalog.formatStoreLabel(store: store, lang: lang, locale: locale)",
        "    }",
        "}",
        "",
        "enum OfficialStoreCatalog {",
        "    private static let aliases: [String: String] = [",
    ]
    for alias, target in sorted(data.get("aliases", {}).items()):
        lines.append(f'        "{c_escape(alias)}": "{c_escape(target)}",')
    lines += [
        "    ]",
        "",
        "    static let fallbackLinks: [OfficialStoreLink] = [",
    ]
    for item in data["fallback"]:
        lines.append(
            f'        OfficialStoreLink(store: "{c_escape(item["store"])}", lang: "{c_escape(item["lang"])}", url: "{c_escape(item["url"])}"),'
        )
    lines += [
        "    ]",
        "",
        "    private static let games: [String: [OfficialStoreLink]] = [",
    ]
    for gid, links in sorted(data["games"].items()):
        items = ", ".join(
            f'OfficialStoreLink(store: "{c_escape(x["store"])}", lang: "{c_escape(x["lang"])}", url: "{c_escape(x["url"])}")'
            for x in links
        )
        lines.append(f'        "{c_escape(gid)}": [{items}],')
    lines += [
        "    ]",
        "",
        "    static func resolveGameID(_ rawID: String?) -> String {",
        "        let key = (rawID ?? \"\").trimmingCharacters(in: .whitespacesAndNewlines).lowercased()",
        "        return aliases[key] ?? key",
        "    }",
        "",
        "    static func links(for gameID: String?) -> [OfficialStoreLink] {",
        "        let canonical = resolveGameID(gameID)",
        "        return games[canonical] ?? fallbackLinks",
        "    }",
        "",
        "    static func formatStoreLabel(store: String, lang: String, locale: Locale = .current) -> String {",
        "        let code = locale.identifier.lowercased()",
        "        let isZh = code.hasPrefix(\"zh\")",
        "        let isJa = code.hasPrefix(\"ja\")",
        "        let langTag: String",
        "        switch lang {",
        "        case \"zh-Hans\": langTag = isZh ? \"官方简体中文\" : (isJa ? \"公式簡体字中国語\" : \"Simplified Chinese\")",
        "        case \"zh-Hant\": langTag = isZh ? \"官方繁体中文\" : (isJa ? \"公式繁体字中国語\" : \"Traditional Chinese\")",
        "        case \"en\": langTag = isZh ? \"英文版\" : (isJa ? \"英語版\" : \"English\")",
        "        default: langTag = isZh ? \"日文原版\" : (isJa ? \"日本語版\" : \"Japanese\")",
        "        }",
        "        switch store {",
        "        case \"dlsite\": return \"DLsite · \\(langTag)\"",
        "        case \"steam\": return \"Steam · \\(langTag)\"",
        "        case \"fanza\": return isZh ? \"FANZA / DMM · 数字版\" : (isJa ? \"FANZA / DMM・DL版\" : \"FANZA / DMM · Digital\")",
        "        case \"mangagamer\": return \"MangaGamer · \\(langTag)\"",
        "        case \"gog\": return \"GOG · \\(langTag)\"",
        "        case \"johren\": return \"Johren · \\(langTag)\"",
        "        case \"jast\": return \"JAST USA · \\(langTag)\"",
        "        case \"kagura\": return \"Kagura Games · \\(langTag)\"",
        "        case \"dmm_pkg\": return isZh ? \"DMM / FANZA · 合集/实体版\" : (isJa ? \"DMM / FANZA・パッケージ\" : \"DMM / FANZA · Package\")",
        "        case \"dlsite_maker\": return isZh ? \"DLsite · AliceSoft 官方社团页\" : (isJa ? \"DLsite・アリスソフト公式ページ\" : \"DLsite · AliceSoft Catalog\")",
        "        case \"alicesoft\": return isZh ? \"AliceSoft 官网\" : (isJa ? \"アリスソフト公式サイト\" : \"AliceSoft Official Site\")",
        "        default: return store",
        "        }",
        "    }",
        "}",
        SWIFT_END,
    ]
    return "\n".join(lines)


def render_csharp(data: dict) -> str:
    lines = [
        "using System;",
        "using System.Collections.Generic;",
        "",
        "namespace AliceHub.Core;",
        "",
        "// AUTO-GENERATED from data/official_store_links.json by scripts/generate_official_stores.py.",
        "// Do not edit manually.",
        "",
        "public sealed record OfficialStoreLink(string Store, string Lang, string Url)",
        "{",
        "    public string Host => Uri.TryCreate(Url, UriKind.Absolute, out var uri)",
        "        ? (uri.Host.StartsWith(\"www.\", StringComparison.OrdinalIgnoreCase) ? uri.Host[4..] : uri.Host)",
        "        : string.Empty;",
        "",
        "    public string FormatLabel(string uiLang) => OfficialStoreCatalog.FormatStoreLabel(Store, Lang, uiLang);",
        "}",
        "",
        "public static class OfficialStoreCatalog",
        "{",
        "    private static readonly Dictionary<string, string> Aliases = new(StringComparer.OrdinalIgnoreCase)",
        "    {",
    ]
    for alias, target in sorted(data.get("aliases", {}).items()):
        lines.append(f'        ["{c_escape(alias)}"] = "{c_escape(target)}",')
    lines += [
        "    };",
        "",
        "    public static readonly IReadOnlyList<OfficialStoreLink> FallbackLinks = new OfficialStoreLink[]",
        "    {",
    ]
    for item in data["fallback"]:
        lines.append(
            f'        new("{c_escape(item["store"])}", "{c_escape(item["lang"])}", "{c_escape(item["url"])}"),'
        )
    lines += [
        "    };",
        "",
        "    private static readonly Dictionary<string, OfficialStoreLink[]> Games = new(StringComparer.OrdinalIgnoreCase)",
        "    {",
    ]
    for gid, links in sorted(data["games"].items()):
        items = ", ".join(
            f'new("{c_escape(x["store"])}", "{c_escape(x["lang"])}", "{c_escape(x["url"])}")'
            for x in links
        )
        lines.append(f'        ["{c_escape(gid)}"] = new OfficialStoreLink[] {{ {items} }},')
    lines += [
        "    };",
        "",
        "    public static string ResolveGameId(string? rawId)",
        "    {",
        "        string key = (rawId ?? string.Empty).Trim().ToLowerInvariant();",
        "        return Aliases.TryGetValue(key, out string? mapped) ? mapped : key;",
        "    }",
        "",
        "    public static IReadOnlyList<OfficialStoreLink> GetLinks(string? gameId)",
        "    {",
        "        string canonical = ResolveGameId(gameId);",
        "        return Games.TryGetValue(canonical, out var links) ? links : FallbackLinks;",
        "    }",
        "",
        "    public static string FormatStoreLabel(string store, string lang, string uiLang)",
        "    {",
        "        bool isZh = uiLang.StartsWith(\"zh\", StringComparison.OrdinalIgnoreCase);",
        "        bool isJa = uiLang.StartsWith(\"ja\", StringComparison.OrdinalIgnoreCase);",
        "        string langTag = lang switch",
        "        {",
        "            \"zh-Hans\" => isZh ? \"官方简体中文\" : (isJa ? \"公式簡体字中国語\" : \"Simplified Chinese\"),",
        "            \"zh-Hant\" => isZh ? \"官方繁体中文\" : (isJa ? \"公式繁体字中国語\" : \"Traditional Chinese\"),",
        "            \"en\" => isZh ? \"英文版\" : (isJa ? \"英語版\" : \"English\"),",
        "            _ => isZh ? \"日文原版\" : (isJa ? \"日本語版\" : \"Japanese\"),",
        "        };",
        "        return store switch",
        "        {",
        "            \"dlsite\" => $\"DLsite · {langTag}\",",
        "            \"steam\" => $\"Steam · {langTag}\",",
        "            \"fanza\" => isZh ? \"FANZA / DMM · 数字版\" : (isJa ? \"FANZA / DMM・DL版\" : \"FANZA / DMM · Digital\"),",
        "            \"mangagamer\" => $\"MangaGamer · {langTag}\",",
        "            \"gog\" => $\"GOG · {langTag}\",",
        "            \"johren\" => $\"Johren · {langTag}\",",
        "            \"jast\" => $\"JAST USA · {langTag}\",",
        "            \"kagura\" => $\"Kagura Games · {langTag}\",",
        "            \"dmm_pkg\" => isZh ? \"DMM / FANZA · 合集/实体版\" : (isJa ? \"DMM / FANZA・パッケージ\" : \"DMM / FANZA · Package\"),",
        "            \"dlsite_maker\" => isZh ? \"DLsite · AliceSoft 官方社团页\" : (isJa ? \"DLsite・アリスソフト公式ページ\" : \"DLsite · AliceSoft Catalog\"),",
        "            \"alicesoft\" => isZh ? \"AliceSoft 官网\" : (isJa ? \"アリスソフト公式サイト\" : \"AliceSoft Official Site\"),",
        "            _ => store,",
        "        };",
        "    }",
        "}",
        "",
    ]
    return "\n".join(lines)


def render_c_inc(data: dict) -> str:
    lines = [
        "/* AUTO-GENERATED from data/official_store_links.json by scripts/generate_official_stores.py.",
        " * Do not edit manually.",
        " */",
        "#ifndef ALICEHUB_OFFICIAL_STORES_INC",
        "#define ALICEHUB_OFFICIAL_STORES_INC",
        "",
        "#include <stddef.h>",
        "#include <string.h>",
        "",
        "typedef struct {",
        "    const char *store;",
        "    const char *lang;",
        "    const char *url;",
        "} HubOfficialStoreLink;",
        "",
        "typedef struct {",
        "    const char *game_id;",
        "    size_t offset;",
        "    size_t count;",
        "} HubOfficialStoreGame;",
        "",
        "static const HubOfficialStoreLink hub_official_store_fallback[] = {",
    ]
    for item in data["fallback"]:
        lines.append(f'    {{"{c_escape(item["store"])}", "{c_escape(item["lang"])}", "{c_escape(item["url"])}"}},')
    lines += [
        "};",
        "static const size_t hub_official_store_fallback_count = sizeof(hub_official_store_fallback) / sizeof(hub_official_store_fallback[0]);",
        "",
        "static const HubOfficialStoreLink hub_official_store_links[] = {",
    ]
    game_rows = []
    offset = 0
    for gid, links in sorted(data["games"].items()):
        game_rows.append((gid, offset, len(links)))
        for item in links:
            lines.append(f'    {{"{c_escape(item["store"])}", "{c_escape(item["lang"])}", "{c_escape(item["url"])}"}},')
        offset += len(links)
    lines += [
        "};",
        "",
        "static const HubOfficialStoreGame hub_official_store_games[] = {",
    ]
    for gid, off, cnt in game_rows:
        lines.append(f'    {{"{c_escape(gid)}", {off}u, {cnt}u}},')
    lines += [
        "};",
        "static const size_t hub_official_store_game_count = sizeof(hub_official_store_games) / sizeof(hub_official_store_games[0]);",
        "",
        "static const char *hub_official_store_canonical_id(const char *raw_id) {",
        "    if (!raw_id || !raw_id[0]) return \"\";",
    ]
    for alias, target in sorted(data.get("aliases", {}).items()):
        lines.append(f'    if (strcmp(raw_id, "{c_escape(alias)}") == 0) return "{c_escape(target)}";')
    lines += [
        "    return raw_id;",
        "}",
        "",
        "static const HubOfficialStoreLink *hub_official_store_lookup(const char *game_id, size_t *out_count) {",
        "    const char *key = hub_official_store_canonical_id(game_id);",
        "    size_t lo = 0, hi = hub_official_store_game_count;",
        "    while (lo < hi) {",
        "        size_t mid = lo + (hi - lo) / 2;",
        "        int cmp = strcmp(hub_official_store_games[mid].game_id, key);",
        "        if (cmp == 0) {",
        "            if (out_count) *out_count = hub_official_store_games[mid].count;",
        "            return &hub_official_store_links[hub_official_store_games[mid].offset];",
        "        }",
        "        if (cmp < 0) lo = mid + 1;",
        "        else hi = mid;",
        "    }",
        "    if (out_count) *out_count = hub_official_store_fallback_count;",
        "    return hub_official_store_fallback;",
        "}",
        "",
        "#endif /* ALICEHUB_OFFICIAL_STORES_INC */",
        "",
    ]
    return "\n".join(lines)


def update_swift_file(path: Path, block: str, check_only: bool) -> bool:
    text = path.read_text(encoding="utf-8")
    if SWIFT_BEGIN in text and SWIFT_END in text:
        a = text.index(SWIFT_BEGIN)
        b = text.index(SWIFT_END) + len(SWIFT_END)
        updated = text[:a] + block + text[b:]
    else:
        updated = text.rstrip("\n") + "\n\n" + block + "\n"
    if updated == text:
        return True
    if check_only:
        return False
    path.write_text(updated, encoding="utf-8")
    return True


def write_or_check(path: Path, content: str, check_only: bool) -> bool:
    if path.exists() and path.read_text(encoding="utf-8") == content:
        return True
    if check_only:
        return False
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(content, encoding="utf-8")
    return True


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--sync", action="store_true", help="Write generated platform tables")
    ap.add_argument("--check", action="store_true", help="Verify generated platform tables match data/official_store_links.json")
    args = ap.parse_args()
    if not args.sync and not args.check:
        args.sync = True

    data = load_data()
    check_only = args.check and not args.sync

    results = [
        (ANDROID_OUT, write_or_check(ANDROID_OUT, render_kotlin(data), check_only)),
        (IOS_ONLINE_CATALOG, update_swift_file(IOS_ONLINE_CATALOG, render_swift_block(data), check_only)),
        (WINDOWS_OUT, write_or_check(WINDOWS_OUT, render_csharp(data), check_only)),
        (C_CORE_OUT, write_or_check(C_CORE_OUT, render_c_inc(data), check_only)),
    ]
    bad = [str(p) for p, ok in results if not ok]
    if bad:
        print("Out of sync:", ", ".join(bad), file=sys.stderr)
        return 1
    print(f"Official store tables {'verified' if check_only else 'synced'} ({len(data['games'])} games)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
