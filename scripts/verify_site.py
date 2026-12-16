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


def suffixes(js: str) -> dict[str, list[str]]:
    m = re.search(r"const ASSET_SUFFIXES = \{(.*?)\n\};", js, re.S)
    if not m:
        raise SystemExit("ASSET_SUFFIXES not found in site.js")
    body = re.sub(r"//[^\n]*", "", m.group(1))
    out: dict[str, list[str]] = {}
    for key, val in re.findall(r"(\w+)\s*:\s*(\[[^\]]*\]|'[^']*')", body):
        out[key] = re.findall(r"'([^']*)'", val)
    return out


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

    local = suffixes((ROOT / "docs/site.js").read_text("utf-8"))
    if args.live_url:
        live = suffixes(fetch(args.live_url + ("&" if "?" in args.live_url else "?") + "cb=" + args.tag).decode("utf-8"))
        if live != local:
            raise SystemExit(f"deployed site.js differs from docs/site.js: {live} vs {local}")
    for platform, sfx in local.items():
        hit = next((n for s in sfx for n in names if n.endswith(s.lower())), None)
        if not hit:
            raise SystemExit(f"site: no release asset matches {platform} {sfx}")
        print(f"site {platform:10} -> {hit}")
    print(f"website will show {args.tag} with a download link for every platform")
    return 0


if __name__ == "__main__":
    sys.exit(main())
