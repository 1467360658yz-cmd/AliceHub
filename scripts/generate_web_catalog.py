#!/usr/bin/env python3
"""Generate compact static Web Player game catalog (`web/assets/catalog.json`).

Reuses the single-source-of-truth catalog builder in `scripts/generate_ohos_catalog.py`
plus `data/official_store_links.json` and `docs/game-sort-vndb-snapshot.json`.

Usage:
  python3 scripts/generate_web_catalog.py --sync
  python3 scripts/generate_web_catalog.py --check
"""
from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path
from typing import Any
from urllib.parse import urlparse

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "scripts"))

import generate_ohos_catalog as ohos_cat  # noqa: E402

WEB_CATALOG_OUT = ROOT / "web/assets/catalog.json"
APP_SETTINGS_KT = ROOT / "project/app/src/main/java/io/github/kichikuou/xsystem4/AppSettings.kt"
DEFAULT_CDN_BASE = "https://alicehub.000.moe"


def _extract_slug(cdn_url: str, fallback_id: str) -> str:
    if not cdn_url:
        return fallback_id
    parsed = urlparse(cdn_url)
    path = parsed.path.strip("/")
    return path or fallback_id


def _load_id_const_map() -> dict[str, str]:
    """Parse `const val ID_FOO = "foo"` from GameCatalog.kt."""
    out: dict[str, str] = {}
    if not ohos_cat.GAME_CATALOG_KT.is_file():
        return out
    text = ohos_cat.GAME_CATALOG_KT.read_text(encoding="utf-8")
    for m in re.finditer(r'const\s+val\s+(ID_[A-Z0-9_]+)\s*=\s*"([^"]+)"', text):
        out[m.group(1)] = m.group(2)
    return out


def _load_vndb_ratings(id_consts: dict[str, str]) -> dict[str, float]:
    ratings: dict[str, float] = {}
    if not ohos_cat.GAME_SORT_METADATA_KT.is_file():
        return ratings
    text = ohos_cat.GAME_SORT_METADATA_KT.read_text(encoding="utf-8")
    for m in re.finditer(
        r'GameCatalog\.(ID_[A-Z0-9_]+)\s+to\s+GameSortInfo\(\s*"[^"]*"\s*,\s*([0-9]+(?:\.[0-9]+)?|null)',
        text,
    ):
        const_name, raw_rating = m.group(1), m.group(2)
        if raw_rating == "null":
            continue
        gid = id_consts.get(const_name)
        if gid:
            ratings[gid] = round(float(raw_rating), 1)
    return ratings


def _load_approx_sizes(id_consts: dict[str, str]) -> dict[str, int]:
    """Parse `DEFAULT_<NAME>_BYTES = 12345L` from AppSettings.kt."""
    sizes: dict[str, int] = {}
    if not APP_SETTINGS_KT.is_file():
        return sizes
    text = APP_SETTINGS_KT.read_text(encoding="utf-8")
    # Build normalized const suffix -> game id lookup (handles DOHNA_DOHNA vs DOHNADOHNA, etc.)
    norm_to_gid: dict[str, str] = {"DOHNA": "dohnadohna"}
    for const_name, gid in id_consts.items():
        suffix = const_name[3:]  # strip ID_
        norm_to_gid[suffix] = gid
        norm_to_gid[suffix.replace("_", "")] = gid
        norm_to_gid[gid.upper().replace("_", "")] = gid

    for m in re.finditer(r'const\s+val\s+DEFAULT_([A-Z0-9_]+)_BYTES\s*=\s*([0-9_]+)L?', text):
        key = m.group(1)
        val = int(m.group(2).replace("_", ""))
        if val <= 0:
            continue
        gid = norm_to_gid.get(key) or norm_to_gid.get(key.replace("_", ""))
        if gid:
            sizes[gid] = val
    return sizes


def build_web_catalog() -> dict[str, Any]:
    raw_games = ohos_cat.build_catalog()
    ohos_cat.validate_catalog(raw_games)

    store_doc = json.loads(ohos_cat.STORE_LINKS_JSON.read_text(encoding="utf-8"))
    store_games: dict[str, list[dict[str, str]]] = store_doc.get("games", {})
    store_aliases: dict[str, str] = store_doc.get("aliases", {})
    fallback_stores: list[dict[str, str]] = store_doc.get("fallback", [])
    compact_fallback = [
        {"s": item["store"], "l": item["lang"], "u": item["url"]}
        for item in fallback_stores
        if item.get("url")
    ]

    id_consts = _load_id_const_map()
    ratings = _load_vndb_ratings(id_consts)
    approx_sizes = _load_approx_sizes(id_consts)

    out_games: list[dict[str, Any]] = []
    for g in raw_games:
        gid = g["id"]
        cdn_url = g.get("onlineBaseCdnUrl") or ""
        if cdn_url and not cdn_url.startswith(DEFAULT_CDN_BASE):
            raise ValueError(f"Unexpected CDN host for {gid}: {cdn_url}")
        slug = _extract_slug(cdn_url, gid)
        store_key = store_aliases.get(gid, gid)
        stores = store_games.get(store_key) or []
        # Keep non-fallback direct links compact; client falls back to `fallbackStores`
        compact_stores = [
            {"s": item["store"], "l": item["lang"], "u": item["url"]}
            for item in stores
            if item.get("url")
        ]
        if compact_stores == compact_fallback:
            compact_stores = []

        entry: dict[str, Any] = {
            "id": gid,
            "slug": slug,
            "engine": g["engine"],
            "defaultDir": g["defaultDirName"],
            "titles": g["titles"],
            "hasChinese": bool(g.get("hasChinese")),
        }
        if g["engine"] == "xsystem4" and g.get("expectedAinName"):
            entry["ain"] = g["expectedAinName"]
        if g.get("supportsUncensoredPatch"):
            entry["hasUncensored"] = True
        if g.get("supportsOnlineMod"):
            entry["hasMods"] = True
            if g.get("isCnPatch"):
                entry["isCnPatch"] = True
        if g.get("releaseDate"):
            entry["releaseDate"] = g["releaseDate"]
        if gid in ratings:
            entry["rating"] = ratings[gid]
        size_val = approx_sizes.get(gid) or approx_sizes.get(slug)
        if not size_val or size_val <= 0:
            raise ValueError(f"Missing DEFAULT_*_BYTES size metadata for {gid} ({slug})")
        entry["sizeBytes"] = size_val
        if g.get("aliases"):
            entry["aliases"] = g["aliases"][:8]
        if compact_stores:
            entry["stores"] = compact_stores
        out_games.append(entry)

    return {
        "version": 1,
        "defaultCdnBaseUrl": DEFAULT_CDN_BASE,
        "fallbackStores": compact_fallback,
        "games": out_games,
    }


def render_web_catalog(doc: dict[str, Any]) -> str:
    return json.dumps(doc, ensure_ascii=False, separators=(",", ":")) + "\n"


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    mode = ap.add_mutually_exclusive_group(required=True)
    mode.add_argument("--sync", action="store_true", help="Write web/assets/catalog.json")
    mode.add_argument("--check", action="store_true", help="Verify web/assets/catalog.json is up-to-date")
    args = ap.parse_args(argv)

    doc = build_web_catalog()
    rendered = render_web_catalog(doc)
    games = doc["games"]
    if len(games) < ohos_cat.MIN_GAME_COUNT:
        raise SystemExit(f"Expected >= {ohos_cat.MIN_GAME_COUNT} games, got {len(games)}")

    if args.check:
        if not WEB_CATALOG_OUT.is_file():
            raise SystemExit(f"Missing {WEB_CATALOG_OUT}; run `python3 scripts/generate_web_catalog.py --sync`")
        existing = WEB_CATALOG_OUT.read_text(encoding="utf-8")
        if existing != rendered:
            raise SystemExit(
                f"{WEB_CATALOG_OUT.relative_to(ROOT)} is out of date; "
                "run `python3 scripts/generate_web_catalog.py --sync`"
            )
        print(f"Web catalog check OK: {len(games)} games ({len(rendered.encode('utf-8'))} bytes)")
        return 0

    WEB_CATALOG_OUT.parent.mkdir(parents=True, exist_ok=True)
    WEB_CATALOG_OUT.write_text(rendered, encoding="utf-8")
    print(f"Synced {len(games)} games -> {WEB_CATALOG_OUT.relative_to(ROOT)} ({len(rendered.encode('utf-8'))} bytes)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
