#!/usr/bin/env python3
"""Generate GitHub Release notes in the format of the existing AliceHub releases:

  ### 更新内容

  - <change> (#PR)
  ...

  ### 附件

  - ~~AliceHub-<tag>-arm64-v8a.apk~~：Android
  ...

The change list is built from the first-parent history between the previous release tag and the
released commit (merged PRs / squash commits / direct commits), or taken verbatim from --changes.
"""
from __future__ import annotations

import argparse
import re
import subprocess
import sys
from pathlib import Path

ATTACHMENTS = [
    ("-arm64-v8a.apk", "Android"),
    ("-ios-unsigned.ipa", "iOS（未签名）"),
    ("-ohos-unsigned.hap", "HarmonyOS NEXT（未签名，需开发者模式或自签名安装）"),
    ("-macos-arm64.zip", "macOS（Apple Silicon，macOS 13+）"),
    ("-macos-x86_64.zip", "macOS（Intel，macOS 13+）"),
    ("-switch.zip", "Switch"),
    ("-psvita.vpk", "PlayStation Vita（单包多 SELF .vpk；System 4 需安装 libshacccg.suprx）"),
    ("-steamdeck-x86_64.AppImage", "Steam Deck（SDL / 手柄版 AppImage）"),
    ("-linux-x86_64.flatpak", "Linux 桌面版（KDE，Flatpak）"),
    ("-windows-x86_64-setup.exe", "Windows 安装版（Windows 10 19041+ / 11，x64）"),
    ("-web-wasm.zip", "Web / 浏览器版（WASM 离线包，支持 System 1–4）"),
]
PR_RE = re.compile(r"\(#(\d+)\)\s*$")
MERGE_RE = re.compile(r"^Merge pull request #(\d+) from \S+")


def git(*args: str) -> str:
    return subprocess.run(["git", *args], check=True, capture_output=True, text=True).stdout


def changes(prev: str | None, head: str) -> list[str]:
    rng = f"{prev}..{head}" if prev else head
    raw = git("log", "--first-parent", "--format=%H%x1f%s%x1f%b%x1e", *(["-n", "30"] if not prev else []), rng)
    items: list[str] = []
    for rec in raw.split("\x1e"):
        rec = rec.strip("\n")
        if not rec.strip():
            continue
        _, subject, body = (rec.split("\x1f") + ["", ""])[:3]
        subject, body = subject.strip(), body.strip()
        m = MERGE_RE.match(subject)
        if m:
            title = next((l.strip() for l in body.splitlines() if l.strip()), subject)
            num = m.group(1)
        else:
            pm = PR_RE.search(subject)
            num = pm.group(1) if pm else None
            title = PR_RE.sub("", subject).strip()
        items.append(f"- {title}（#{num}）" if num else f"- {title}")
    return items


def build(tag: str, assets: list[str], change_lines: list[str]) -> str:
    out = ["### 更新内容", ""]
    out += change_lines or ["- 常规构建，无面向用户的变更"]
    out += ["", "### 附件", ""]
    for suffix, desc in ATTACHMENTS:
        name = f"AliceHub-{tag}{suffix}"
        if name in assets:
            out.append(f"- ~~{name}~~：{desc}")
    if "SHA256SUMS.txt" in assets:
        out.append("- ~~SHA256SUMS.txt~~：SHA-256 校验和（sha256sum -c SHA256SUMS.txt）")
    return "\n".join(out).replace("~~", chr(96)) + "\n"


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--tag", required=True)
    ap.add_argument("--prev-tag", default="")
    ap.add_argument("--head", default="HEAD")
    ap.add_argument("--assets-dir", required=True, type=Path)
    ap.add_argument("--changes", default="", help="markdown bullets used instead of the generated change list")
    ap.add_argument("--out", required=True, type=Path)
    args = ap.parse_args()
    assets = sorted(p.name for p in args.assets_dir.iterdir() if p.is_file())
    if args.changes.strip():
        lines = [l.rstrip() for l in args.changes.strip().splitlines()]
    else:
        lines = changes(args.prev_tag or None, args.head)
    args.out.write_text(build(args.tag, assets, lines), encoding="utf-8")
    print(args.out.read_text(encoding="utf-8"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
