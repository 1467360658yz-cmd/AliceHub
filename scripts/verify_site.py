#!/usr/bin/env python3
"""Check that the website would show the given release: the asset suffixes in docs/site.js
(ASSET_SUFFIXES) must each match an asset of the release, and optionally the deployed
site.js (--live-url) must carry the same suffixes.

  scripts/verify_site.py --tag 5690699 [--release-json file.json | --repo TomorrowX6/AliceHub] [--live-url https://alice.000.moe/site.js]
"""
from __future__ import annotations

import argparse
import json
import os
import re
import sys
import urllib.parse
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def suffixes(js: str, source_name: str = "site.js") -> dict[str, list[str]]:
    m = re.search(r"const ASSET_SUFFIXES = \{(.*?)\n\};", js, re.S)
    if not m:
        raise SystemExit(f"ASSET_SUFFIXES not found in {source_name}")
    body = re.sub(r"//[^\n]*", "", m.group(1))
    out: dict[str, list[str]] = {}
    for key, val in re.findall(r"(\w+)\s*:\s*(\[[^\]]*\]|'[^']*')", body):
        out[key] = re.findall(r"'([^']*)'", val)
    return out


def guide_platform_ids(guide_data_js: str) -> list[str]:
    m = re.search(r"export\s+const\s+PLATFORMS\s*=\s*\[(.*?)\];", guide_data_js, re.S)
    if not m:
        raise SystemExit("PLATFORMS not found in guide-data.js")
    ids = re.findall(r"\bid\s*:\s*['\"]([^'\"]+)['\"]", m.group(1))
    if not ids:
        raise SystemExit("No platform IDs found in guide-data.js PLATFORMS")
    return ids


def live_guide_js_url(live_site_js_url: str) -> str:
    return urllib.parse.urljoin(live_site_js_url, "assets/guides/guide.js")


def verify_guides(docs_dir: Path, site_suffixes: dict[str, list[str]]) -> tuple[str, str]:
    guides_dir = docs_dir / "assets" / "guides"
    guide_js_path = guides_dir / "guide.js"
    guide_data_path = guides_dir / "guide-data.js"
    if not guide_js_path.is_file():
        raise SystemExit(f"Missing {guide_js_path}")
    if not guide_data_path.is_file():
        raise SystemExit(f"Missing {guide_data_path}")

    guide_js_text = guide_js_path.read_text("utf-8")
    guide_suffixes = suffixes(guide_js_text, "docs/assets/guides/guide.js")
    if guide_suffixes != site_suffixes:
        raise SystemExit(
            f"docs/assets/guides/guide.js ASSET_SUFFIXES differs from docs/site.js: "
            f"{guide_suffixes} vs {site_suffixes}"
        )

    m_data_ver = re.search(r"['\"]\./guide-data\.js\?v=([^'\"]+)['\"]", guide_js_text)
    if not m_data_ver:
        raise SystemExit("guide-data.js?v=<ver> import not found in docs/assets/guides/guide.js")
    guide_data_ver = m_data_ver.group(1)

    platform_ids = guide_platform_ids(guide_data_path.read_text("utf-8"))
    if len(platform_ids) != 10:
        raise SystemExit(f"Expected 10 platforms in guide-data.js PLATFORMS, got {len(platform_ids)}: {platform_ids}")

    expected_files = {f"{pid}.html" for pid in platform_ids}
    actual_files = {p.name for p in guides_dir.glob("*.html")}
    missing = sorted(expected_files - actual_files)
    extra = sorted(actual_files - expected_files)
    if missing:
        raise SystemExit(f"Missing guide HTML files for PLATFORMS: {missing}")
    if extra:
        raise SystemExit(f"Unexpected guide HTML files not listed in PLATFORMS: {extra}")

    js_versions: dict[str, str] = {}
    css_versions: dict[str, str] = {}
    for fname in sorted(expected_files):
        html_text = (guides_dir / fname).read_text("utf-8")
        js_hits = re.findall(r"""src=['"]guide\.js\?v=([^'"]+)['"]""", html_text)
        if len(js_hits) != 1:
            raise SystemExit(f"{fname}: expected exactly 1 guide.js?v=<ver> tag, got {js_hits}")
        css_hits = re.findall(r"""href=['"]guide\.css\?v=([^'"]+)['"]""", html_text)
        if len(css_hits) != 1:
            raise SystemExit(f"{fname}: expected exactly 1 guide.css?v=<ver> tag, got {css_hits}")
        js_versions[fname] = js_hits[0]
        css_versions[fname] = css_hits[0]

    unique_js = set(js_versions.values())
    if len(unique_js) != 1:
        raise SystemExit(f"Inconsistent guide.js?v= versions across guide HTMLs: {js_versions}")
    js_ver = next(iter(unique_js))
    if js_ver != guide_data_ver:
        raise SystemExit(
            f"guide.js?v={js_ver} in guide HTMLs does not match guide.js import ./guide-data.js?v={guide_data_ver}"
        )

    unique_css = set(css_versions.values())
    if len(unique_css) != 1:
        raise SystemExit(f"Inconsistent guide.css?v= versions across guide HTMLs: {css_versions}")
    css_ver = next(iter(unique_css))
    return js_ver, css_ver


def _is_github_api_url(url: str) -> bool:
    parsed = urllib.parse.urlsplit(url)
    return parsed.scheme.lower() == "https" and (parsed.hostname or "").lower() == "api.github.com"


def build_headers(url: str) -> dict[str, str]:
    headers = {"User-Agent": "AliceHub-CI/1.0"}
    if _is_github_api_url(url):
        headers["Accept"] = "application/vnd.github+json"
        token = (os.environ.get("GH_TOKEN") or "").strip() or (os.environ.get("GITHUB_TOKEN") or "").strip()
        if token:
            headers["Authorization"] = f"Bearer {token}"
    return headers


class _SafeRedirectHandler(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        new_req = super().redirect_request(req, fp, code, msg, headers, newurl)
        if new_req is not None and not _is_github_api_url(new_req.full_url):
            for header in ("Authorization", "Accept"):
                new_req.remove_header(header)
                new_req.unredirected_hdrs.pop(header, None)
        return new_req


def fetch(url: str) -> bytes:
    req = urllib.request.Request(url, headers=build_headers(url))
    opener = urllib.request.build_opener(_SafeRedirectHandler)
    with opener.open(req, timeout=30) as r:
        return r.read()


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--tag", required=True)
    ap.add_argument("--release-json", type=Path)
    ap.add_argument("--repo", default="TomorrowX6/AliceHub")
    ap.add_argument("--live-url", default="")
    args = ap.parse_args()

    rel = json.loads(args.release_json.read_text("utf-8")) if args.release_json else json.loads(
        fetch(f"https://api.github.com/repos/{args.repo}/releases/latest"))
    if rel.get("tag_name") != args.tag:
        raise SystemExit(f"latest release is {rel.get('tag_name')!r}, expected {args.tag!r}")
    names = [a["name"].lower() for a in rel.get("assets", [])]

    local = suffixes((ROOT / "docs/site.js").read_text("utf-8"), "docs/site.js")
    guide_js_ver, guide_css_ver = verify_guides(ROOT / "docs", local)
    if args.live_url:
        live = suffixes(
            fetch(args.live_url + ("&" if "?" in args.live_url else "?") + "cb=" + args.tag).decode("utf-8"),
            args.live_url,
        )
        if live != local:
            raise SystemExit(f"deployed site.js differs from docs/site.js: {live} vs {local}")
        guide_url = live_guide_js_url(args.live_url)
        live_guide = suffixes(
            fetch(guide_url + ("&" if "?" in guide_url else "?") + "cb=" + args.tag).decode("utf-8"),
            guide_url,
        )
        if live_guide != local:
            raise SystemExit(
                f"deployed assets/guides/guide.js differs from docs/site.js: {live_guide} vs {local}"
            )
        live_rel_url = urllib.parse.urljoin(args.live_url, "latest-release.json")
        live_rel = json.loads(
            fetch(live_rel_url + ("&" if "?" in live_rel_url else "?") + "cb=" + args.tag).decode("utf-8")
        )
        if live_rel.get("tag_name") != args.tag:
            raise SystemExit(
                f"deployed latest-release.json has tag_name={live_rel.get('tag_name')!r}, expected {args.tag!r}"
            )
        live_names = [a["name"].lower() for a in live_rel.get("assets", [])]
        for platform, sfx in local.items():
            if not any(n.endswith(s.lower()) for s in sfx for n in live_names):
                raise SystemExit(f"deployed latest-release.json: no release asset matches {platform} {sfx}")
    for platform, sfx in local.items():
        hit = next((n for s in sfx for n in names if n.endswith(s.lower())), None)
        if not hit:
            raise SystemExit(f"site: no release asset matches {platform} {sfx}")
        print(f"site {platform:10} -> {hit}")
    print(f"guides: 10 platforms ok (guide.js?v={guide_js_ver}, guide.css?v={guide_css_ver})")
    print(f"website will show {args.tag} with a download link for every platform")
    return 0


if __name__ == "__main__":
    sys.exit(main())
