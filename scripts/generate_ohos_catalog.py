#!/usr/bin/env python3
"""Generate HarmonyOS NEXT rawfile game catalog, official store links, and icons.

Single sources of truth:
  - project/app/src/main/java/io/github/kichikuou/xsystem4/GameCatalog.kt
  - project/app/src/main/java/io/github/kichikuou/xsystem4/OnlineInstaller.kt
  - project/app/src/main/java/io/github/kichikuou/xsystem4/GameSortMetadata.kt
  - project/app/src/main/res/values/strings.xml (en)
  - project/app/src/main/res/values-zh/strings.xml (zh)
  - project/app/src/main/res/values-ja/strings.xml (ja)
  - ios/App/OnlineGameCatalog.swift (system13IDs / system35IDs + search aliases)
  - docs/game-sort-vndb-snapshot.json (VNDB release date / alt title metadata)
  - data/official_store_links.json
  - project/app/src/main/res/drawable-nodpi/ic_game_*.webp

Targets written by --sync:
  - ohos/entry/src/main/resources/rawfile/catalog.json
  - ohos/entry/src/main/resources/rawfile/official_store_links.json
  - ohos/entry/src/main/resources/rawfile/build_info.json
  - ohos/entry/src/main/resources/rawfile/icons/ic_game_*.webp

Use --check to validate parsing and assets without modifying files.
"""
from __future__ import annotations

import argparse
import json
import re
import shutil
import subprocess
import sys
import xml.etree.ElementTree as ET
from pathlib import Path
from typing import Any

ROOT = Path(__file__).resolve().parent.parent

GAME_CATALOG_KT = ROOT / "project/app/src/main/java/io/github/kichikuou/xsystem4/GameCatalog.kt"
ONLINE_INSTALLER_KT = ROOT / "project/app/src/main/java/io/github/kichikuou/xsystem4/OnlineInstaller.kt"
GAME_SORT_METADATA_KT = ROOT / "project/app/src/main/java/io/github/kichikuou/xsystem4/GameSortMetadata.kt"
STRINGS_EN_XML = ROOT / "project/app/src/main/res/values/strings.xml"
STRINGS_ZH_XML = ROOT / "project/app/src/main/res/values-zh/strings.xml"
STRINGS_JA_XML = ROOT / "project/app/src/main/res/values-ja/strings.xml"
IOS_CATALOG_SWIFT = ROOT / "ios/App/OnlineGameCatalog.swift"
VNDB_SNAPSHOT_JSON = ROOT / "docs/game-sort-vndb-snapshot.json"
STORE_LINKS_JSON = ROOT / "data/official_store_links.json"
DRAWABLE_NODPI_DIR = ROOT / "project/app/src/main/res/drawable-nodpi"

OHOS_RAWFILE_DIR = ROOT / "ohos/entry/src/main/resources/rawfile"
OHOS_CATALOG_OUT = OHOS_RAWFILE_DIR / "catalog.json"
OHOS_STORES_OUT = OHOS_RAWFILE_DIR / "official_store_links.json"
OHOS_BUILD_INFO_OUT = OHOS_RAWFILE_DIR / "build_info.json"
OHOS_ICONS_OUT_DIR = OHOS_RAWFILE_DIR / "icons"

REQUIRED_SAMPLE_IDS = ("rance10", "dohnadohna", "rance41", "kichikuou")
MIN_GAME_COUNT = 170
VALID_ENGINES = ("xsystem4", "xsystem35", "system3")


def _unescape_android_string(raw: str) -> str:
    text = raw.strip()
    if len(text) >= 2 and text[0] == '"' and text[-1] == '"':
        text = text[1:-1]
    text = (
        text.replace("\\'", "'")
        .replace('\\"', '"')
        .replace("\\n", "\n")
        .replace("\\t", "\t")
        .replace("\\\\", "\\")
    )
    return text


def _load_android_strings(path: Path) -> dict[str, str]:
    tree = ET.parse(path)
    out: dict[str, str] = {}
    for elem in tree.getroot().findall("string"):
        name = elem.attrib.get("name")
        if not name:
            continue
        out[name] = _unescape_android_string("".join(elem.itertext()))
    return out


def _parse_argb_hex(expr: str) -> str:
    m = re.match(r"^0x([0-9A-Fa-f]{8})(?:\.toInt\(\))?$", expr.strip())
    if not m:
        raise ValueError(f"Unsupported color expression: {expr!r}")
    return f"#{m.group(1).upper()}"


def _parse_kt_string_or_null(expr: str) -> str | None:
    expr = expr.strip()
    if expr == "null":
        return None
    m = re.match(r'^"(.*)"$', expr)
    if not m:
        raise ValueError(f"Unsupported string expression: {expr!r}")
    return m.group(1).replace('\\"', '"').replace("\\\\", "\\")


def _parse_kt_bool(expr: str) -> bool:
    val = expr.strip()
    if val == "true":
        return True
    if val == "false":
        return False
    raise ValueError(f"Unsupported boolean expression: {expr!r}")


def _parse_online_installer_cdns(path: Path) -> dict[str, str]:
    src = path.read_text(encoding="utf-8")
    cdns = dict(re.findall(r'const\s+val\s+([A-Z0-9_]+_CDN_URL)\s*=\s*"([^"]+)"', src))
    if len(cdns) < MIN_GAME_COUNT:
        raise RuntimeError(f"Expected >= {MIN_GAME_COUNT} CDN constants in {path}, got {len(cdns)}")
    return cdns


def _parse_ios_catalog(path: Path) -> tuple[set[str], set[str], dict[str, list[str]]]:
    src = path.read_text(encoding="utf-8")

    m13 = re.search(r"system13IDs\s*:\s*Set<String>\s*=\s*\[(.*?)\]", src, re.S)
    m35 = re.search(r"system35IDs\s*:\s*Set<String>\s*=\s*\[(.*?)\]", src, re.S)
    if not m13 or not m35:
        raise RuntimeError(f"Failed to parse system13IDs/system35IDs from {path}")

    sys13 = set(re.findall(r'"([^"]+)"', m13.group(1)))
    sys35 = set(re.findall(r'"([^"]+)"', m35.group(1)))

    aliases_by_id: dict[str, list[str]] = {}
    entry_re = re.compile(
        r'Self\(\s*id:\s*"([^"]+)"[^\n]*?aliases:\s*\[([^\]]*)\]',
    )
    for m in entry_re.finditer(src):
        raw_id = m.group(1)
        gid = "escalayer_reboot" if raw_id == "escalayerreboot" else raw_id
        items = re.findall(r'"([^"]+)"', m.group(2))
        if items:
            aliases_by_id[gid] = items

    return sys13, sys35, aliases_by_id


def _parse_release_dates_and_vndb(
    sort_meta_path: Path,
    vndb_path: Path,
    id_consts: dict[str, str],
) -> tuple[dict[str, str], dict[str, list[str]]]:
    vndb_doc = json.loads(vndb_path.read_text(encoding="utf-8"))
    vndb_by_id: dict[str, dict[str, Any]] = {}
    for entry in vndb_doc.get("response", {}).get("results", []):
        vid = entry.get("id")
        if isinstance(vid, str):
            vndb_by_id[vid] = entry
    for entry in vndb_doc.get("edition_mapping_releases", []):
        rid = entry.get("id")
        if isinstance(rid, str):
            vndb_by_id[rid] = entry

    release_dates: dict[str, str] = {}
    vndb_aliases: dict[str, list[str]] = {}

    if sort_meta_path.is_file():
        src = sort_meta_path.read_text(encoding="utf-8")
        pat = re.compile(
            r'GameCatalog\.(ID_[A-Z0-9_]+)\s+to\s+GameSortInfo\(\s*"([^"]+)"\s*,\s*([^,]+)\s*,\s*([^,]+)\s*,\s*"([^"]+)"\s*\)'
        )
        for m in pat.finditer(src):
            const_name, date_str, _rating, score_url_raw, rel_url = m.groups()
            gid = id_consts.get(const_name)
            if not gid:
                continue
            resolved_date = date_str.strip()
            extra_aliases: list[str] = []
            for url_candidate in (score_url_raw.strip().strip('"'), rel_url.strip()):
                vm = re.search(r"vndb\.org/([vr]\d+)", url_candidate)
                if not vm:
                    continue
                vinfo = vndb_by_id.get(vm.group(1))
                if not vinfo:
                    continue
                if not resolved_date and isinstance(vinfo.get("released"), str):
                    resolved_date = vinfo["released"]
                for key in ("title", "alttitle"):
                    val = vinfo.get(key)
                    if isinstance(val, str) and val.strip() and val.strip() not in extra_aliases:
                        extra_aliases.append(val.strip())
            release_dates[gid] = resolved_date
            if extra_aliases:
                vndb_aliases[gid] = extra_aliases

    return release_dates, vndb_aliases


def _resolve_cdn_expr(expr: str, cdn_consts: dict[str, str]) -> str | None:
    expr = expr.strip()
    if expr == "null":
        return None
    if expr.startswith("OnlineInstaller."):
        name = expr.split(".", 1)[1]
        if name not in cdn_consts:
            raise KeyError(f"Unknown OnlineInstaller constant: {expr}")
        return cdn_consts[name]
    return _parse_kt_string_or_null(expr)


def build_catalog() -> list[dict[str, Any]]:
    gc_src = GAME_CATALOG_KT.read_text(encoding="utf-8")
    cdn_consts = _parse_online_installer_cdns(ONLINE_INSTALLER_KT)
    str_en = _load_android_strings(STRINGS_EN_XML)
    str_zh = _load_android_strings(STRINGS_ZH_XML)
    str_ja = _load_android_strings(STRINGS_JA_XML)
    ios_sys13, ios_sys35, ios_aliases = _parse_ios_catalog(IOS_CATALOG_SWIFT)

    id_consts = dict(re.findall(r'const\s+val\s+(ID_[A-Z0-9_]+)\s*=\s*"([^"]+)"', gc_src))
    if len(id_consts) < MIN_GAME_COUNT:
        raise RuntimeError(f"Expected >= {MIN_GAME_COUNT} ID constants in GameCatalog.kt, got {len(id_consts)}")

    order_m = re.search(r"BUILT_IN_SELECT_ORDER\s*:\s*List<String>\s*=\s*listOf\((.*?)\)", gc_src, re.S)
    if not order_m:
        raise RuntimeError("BUILT_IN_SELECT_ORDER not found in GameCatalog.kt")
    order_consts = re.findall(r"ID_[A-Z0-9_]+", order_m.group(1))

    kt13_m = re.search(r"SYSTEM13_BUILT_IN_IDS\s*:\s*Set<String>\s*=\s*hashSetOf\((.*?)\)", gc_src, re.S)
    kt35_m = re.search(r"SYSTEM35_BUILT_IN_IDS\s*:\s*Set<String>\s*=\s*hashSetOf\((.*?)\)", gc_src, re.S)
    if kt13_m and kt35_m:
        kt_sys13 = {id_consts[c] for c in re.findall(r"ID_[A-Z0-9_]+", kt13_m.group(1))}
        kt_sys35 = {id_consts[c] for c in re.findall(r"ID_[A-Z0-9_]+", kt35_m.group(1))}
        if kt_sys13 != ios_sys13:
            raise RuntimeError(f"system13IDs mismatch between GameCatalog.kt and OnlineGameCatalog.swift: {kt_sys13 ^ ios_sys13}")
        if kt_sys35 != ios_sys35:
            raise RuntimeError(f"system35IDs mismatch between GameCatalog.kt and OnlineGameCatalog.swift: {kt_sys35 ^ ios_sys35}")

    release_dates, vndb_aliases = _parse_release_dates_and_vndb(
        GAME_SORT_METADATA_KT, VNDB_SNAPSHOT_JSON, id_consts
    )

    fn_m = re.search(
        r"fun\s+descriptorForWithResolver\b(.*?)^\s*private\s+val\s+BUILT_IN_SELECT_ORDER",
        gc_src,
        re.S | re.M,
    )
    if not fn_m:
        raise RuntimeError("descriptorForWithResolver not found in GameCatalog.kt")

    raw_descriptors: dict[str, str] = {}
    for const_name, body in re.findall(r"(ID_[A-Z0-9_]+)\s*->\s*GameDescriptor\((.*?)\n\s*\)", fn_m.group(1), re.S):
        raw_descriptors[const_name] = body

    games: list[dict[str, Any]] = []
    seen_ids: set[str] = set()

    for const_name in order_consts:
        if const_name not in id_consts:
            raise RuntimeError(f"Unknown ID constant in BUILT_IN_SELECT_ORDER: {const_name}")
        if const_name not in raw_descriptors:
            raise RuntimeError(f"Missing GameDescriptor block for {const_name}")

        gid = id_consts[const_name]
        if gid in seen_ids:
            raise RuntimeError(f"Duplicate game id: {gid}")
        seen_ids.add(gid)

        fields: dict[str, str] = {}
        for line in raw_descriptors[const_name].splitlines():
            stripped = line.strip().rstrip(",")
            if not stripped or stripped.startswith("//"):
                continue
            if "=" not in stripped:
                continue
            k, v = stripped.split("=", 1)
            fields[k.strip()] = v.strip()

        title_m = re.match(r"^stringResolver\(R\.string\.([a-z0-9_]+)\)$", fields["title"])
        if not title_m:
            raise RuntimeError(f"{gid}: unexpected title expression {fields['title']!r}")
        title_key = title_m.group(1)
        if title_key not in str_en or title_key not in str_zh or title_key not in str_ja:
            raise RuntimeError(f"{gid}: missing localized string for {title_key}")

        icon_m = re.match(r"^R\.drawable\.(ic_game_[a-z0-9_]+)$", fields["iconRes"])
        if not icon_m:
            raise RuntimeError(f"{gid}: unexpected iconRes expression {fields['iconRes']!r}")
        icon_file = f"{icon_m.group(1)}.webp"
        icon_src = DRAWABLE_NODPI_DIR / icon_file
        if not icon_src.is_file():
            raise RuntimeError(f"{gid}: missing icon file {icon_src}")

        if gid in ios_sys13:
            engine = "system3"
        elif gid in ios_sys35:
            engine = "xsystem35"
        else:
            engine = "xsystem4"

        default_dir = _parse_kt_string_or_null(fields["defaultDirName"])
        if not default_dir:
            raise RuntimeError(f"{gid}: empty defaultDirName")
        expected_ain = _parse_kt_string_or_null(fields["expectedAinName"]) or ""
        accent_color = _parse_argb_hex(fields["accentColor"])
        border_color = _parse_argb_hex(fields["accentBorderColor"])
        frame_color = _parse_argb_hex(fields["iconFrameColor"])
        supports_online_base = _parse_kt_bool(fields["supportsOnlineBaseInstall"])
        online_base_cdn = _resolve_cdn_expr(fields["onlineBaseCdnUrl"], cdn_consts) or ""
        supports_online_mod = _parse_kt_bool(fields["supportsOnlineMod"])
        supports_local_mod = _parse_kt_bool(fields["supportsLocalMod"])
        is_rance10 = _parse_kt_bool(fields["isRance10"])
        is_cn_patch = _parse_kt_bool(fields.get("isCnPatch", "false"))
        overlay_cdn = _resolve_cdn_expr(fields.get("overlayCdnBaseUrl", "null"), cdn_consts)
        if overlay_cdn is None and supports_online_mod:
            overlay_cdn = online_base_cdn
        overlay_cdn_str = overlay_cdn or ""
        overlay_rel_path = _parse_kt_string_or_null(fields.get("overlayCatalogRelPath", '"files/mods/index.json"')) or "files/mods/index.json"
        supports_uncensored = _parse_kt_bool(fields.get("supportsUncensoredPatch", "false"))
        has_chinese = _parse_kt_bool(fields.get("hasChinese", "false"))

        titles = {
            "zh": str_zh[title_key],
            "en": str_en[title_key],
            "ja": str_ja[title_key],
        }

        alias_list: list[str] = []
        seen_alias_lower: set[str] = {
            gid.lower(),
            default_dir.lower(),
            titles["zh"].lower(),
            titles["en"].lower(),
            titles["ja"].lower(),
        }
        for candidate in [*ios_aliases.get(gid, []), *vndb_aliases.get(gid, [])]:
            c = candidate.strip()
            if c and c.lower() not in seen_alias_lower:
                seen_alias_lower.add(c.lower())
                alias_list.append(c)

        release_date = release_dates.get(gid, "")

        games.append(
            {
                "id": gid,
                "defaultDirName": default_dir,
                "expectedAinName": expected_ain,
                "engine": engine,
                "iconFile": icon_file,
                "titles": titles,
                "accentColor": accent_color,
                "borderColor": border_color,
                "frameColor": frame_color,
                "supportsOnlineBaseInstall": supports_online_base,
                "onlineBaseCdnUrl": online_base_cdn,
                "supportsOnlineMod": supports_online_mod,
                "supportsLocalMod": supports_local_mod,
                "isRance10": is_rance10,
                "isCnPatch": is_cn_patch,
                "overlayCdnBaseUrl": overlay_cdn_str,
                "overlayCatalogRelPath": overlay_rel_path,
                "supportsUncensoredPatch": supports_uncensored,
                "hasChinese": has_chinese,
                "releaseDate": release_date,
                "aliases": alias_list,
            }
        )

    return games


def validate_catalog(games: list[dict[str, Any]]) -> None:
    if len(games) < MIN_GAME_COUNT:
        raise AssertionError(f"Expected >= {MIN_GAME_COUNT} games, got {len(games)}")

    by_id = {g["id"]: g for g in games}
    if len(by_id) != len(games):
        raise AssertionError("Duplicate game IDs in generated catalog")

    for req_id in REQUIRED_SAMPLE_IDS:
        if req_id not in by_id:
            raise AssertionError(f"Required sample game missing: {req_id}")

    engine_counts: dict[str, int] = {e: 0 for e in VALID_ENGINES}
    for g in games:
        eng = g["engine"]
        if eng not in engine_counts:
            raise AssertionError(f"{g['id']}: invalid engine {eng!r}")
        engine_counts[eng] += 1

        icon_src = DRAWABLE_NODPI_DIR / g["iconFile"]
        if not icon_src.is_file():
            raise AssertionError(f"{g['id']}: missing icon {icon_src}")

        for lang in ("zh", "en", "ja"):
            if not g["titles"].get(lang):
                raise AssertionError(f"{g['id']}: empty title for {lang}")

        for color_key in ("accentColor", "borderColor", "frameColor"):
            if not re.match(r"^#[0-9A-F]{8}$", g[color_key]):
                raise AssertionError(f"{g['id']}: invalid {color_key}={g[color_key]!r}")

    for eng, cnt in engine_counts.items():
        if cnt == 0:
            raise AssertionError(f"Engine {eng!r} has 0 games in catalog")

    # Sanity-check engine classification of anchor games
    assert by_id["rance10"]["engine"] == "xsystem4", by_id["rance10"]["engine"]
    assert by_id["dohnadohna"]["engine"] == "xsystem4", by_id["dohnadohna"]["engine"]
    assert by_id["rance41"]["engine"] == "system3", by_id["rance41"]["engine"]
    assert by_id["kichikuou"]["engine"] == "xsystem35", by_id["kichikuou"]["engine"]

    # Validate official_store_links.json is valid JSON
    store_data = json.loads(STORE_LINKS_JSON.read_text(encoding="utf-8"))
    if store_data.get("version") != 1 or not isinstance(store_data.get("games"), dict):
        raise AssertionError("Invalid data/official_store_links.json")


def render_catalog_json(games: list[dict[str, Any]]) -> str:
    return json.dumps(games, ensure_ascii=False, indent=2) + "\n"


def resolve_build_commit(commit_arg: str | None = None) -> str:
    if commit_arg is not None and commit_arg.strip():
        return commit_arg.strip()
    try:
        proc = subprocess.run(
            ["git", "rev-parse", "--short=7", "HEAD"],
            cwd=str(ROOT),
            capture_output=True,
            text=True,
            check=False,
        )
        sha = proc.stdout.strip()
        if proc.returncode == 0 and sha:
            return sha
    except OSError:
        pass
    return "dev"


def write_build_info(out_path: Path, commit_sha: str | None = None) -> dict[str, str]:
    resolved = resolve_build_commit(commit_sha)
    payload = {
        "versionName": resolved,
        "commit": resolved,
    }
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_text(json.dumps(payload, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    return payload


def sync_files(games: list[dict[str, Any]], commit_sha: str | None = None) -> None:
    OHOS_RAWFILE_DIR.mkdir(parents=True, exist_ok=True)
    OHOS_ICONS_OUT_DIR.mkdir(parents=True, exist_ok=True)

    catalog_text = render_catalog_json(games)
    # Round-trip JSON check before writing
    parsed = json.loads(catalog_text)
    assert isinstance(parsed, list) and len(parsed) == len(games)
    OHOS_CATALOG_OUT.write_text(catalog_text, encoding="utf-8")

    # Copy official_store_links.json
    shutil.copyfile(STORE_LINKS_JSON, OHOS_STORES_OUT)

    # Stamp build commit / version metadata for in-app display and update checks
    build_info = write_build_info(OHOS_BUILD_INFO_OUT, commit_sha=commit_sha)

    # Sync all ic_game_*.webp icons
    expected_icons = {p.name for p in DRAWABLE_NODPI_DIR.glob("ic_game_*.webp") if p.is_file()}
    for g in games:
        if g["iconFile"] not in expected_icons:
            raise RuntimeError(f"Icon {g['iconFile']} not found in {DRAWABLE_NODPI_DIR}")

    copied = 0
    for icon_name in sorted(expected_icons):
        src = DRAWABLE_NODPI_DIR / icon_name
        dst = OHOS_ICONS_OUT_DIR / icon_name
        if not dst.is_file() or dst.stat().st_size != src.stat().st_size or dst.read_bytes() != src.read_bytes():
            shutil.copyfile(src, dst)
            copied += 1

    # Remove stale icon files not present in source
    for existing in list(OHOS_ICONS_OUT_DIR.glob("ic_game_*.webp")):
        if existing.name not in expected_icons:
            existing.unlink()

    print(
        f"Synced {len(games)} games -> {OHOS_CATALOG_OUT.relative_to(ROOT)}, "
        f"stores -> {OHOS_STORES_OUT.relative_to(ROOT)}, "
        f"build_info ({build_info['commit']}) -> {OHOS_BUILD_INFO_OUT.relative_to(ROOT)}, "
        f"icons -> {OHOS_ICONS_OUT_DIR.relative_to(ROOT)} ({len(expected_icons)} total, {copied} updated)"
    )


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    mode = ap.add_mutually_exclusive_group(required=True)
    mode.add_argument("--sync", action="store_true", help="Write catalog.json, official_store_links.json, build_info.json, and icons/")
    mode.add_argument("--check", action="store_true", help="Validate parsing, icons, engines, and JSON schema without writing")
    ap.add_argument("--commit", default=None, help="Short commit SHA to stamp into rawfile/build_info.json during --sync")
    args = ap.parse_args(argv)

    games = build_catalog()
    validate_catalog(games)
    catalog_text = render_catalog_json(games)
    # Validate JSON serialization
    json.loads(catalog_text)

    counts = {e: sum(1 for g in games if g["engine"] == e) for e in VALID_ENGINES}
    if args.check:
        print(
            f"OHOS catalog check OK: {len(games)} games "
            f"(xsystem4={counts['xsystem4']}, xsystem35={counts['xsystem35']}, system3={counts['system3']}), "
            f"0 missing icons, valid JSON"
        )
        return 0

    sync_files(games, commit_sha=args.commit)
    return 0


if __name__ == "__main__":
    sys.exit(main())
