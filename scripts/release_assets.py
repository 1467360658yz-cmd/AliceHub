#!/usr/bin/env python3
"""Stage the CI artifacts of one build run as GitHub Release assets.

  scripts/release_assets.py --artifacts <dir of download-artifact output> --tag 5690699 --out <dir>

Reproduces the asset names of the existing releases (tag = 7-character commit SHA):

  AliceHub-<tag>-arm64-v8a.apk                 Android (release-signed)
  AliceHub-<tag>-ios-unsigned.ipa              iOS
  AliceHub-<tag>-ohos-unsigned.hap             HarmonyOS NEXT (unsigned)
  AliceHub-<tag>-macos-arm64.zip               macOS (Apple Silicon)
  AliceHub-<tag>-macos-x86_64.zip              macOS (Intel)
  AliceHub-<tag>-switch.zip                    Switch (the .nro files, zipped flat)
  AliceHub-<tag>-psvita.vpk                    PlayStation Vita (multi-SELF VPK)
  AliceHub-<tag>-steamdeck-x86_64.AppImage     Steam Deck (SDL / gamepad AppImage)
  AliceHub-<tag>-linux-x86_64.flatpak          Linux (KDE desktop client)
  AliceHub-<tag>-windows-x86_64-setup.exe      Windows installer
  AliceHub-<tag>-web-wasm.zip                  Web / Browser (WASM static bundle)
  SHA256SUMS.txt                               sha256sum -c compatible

Exit status is non-zero when a required artifact is missing, ambiguous or only debug-signed.
"""
from __future__ import annotations

import argparse
import hashlib
import re
import shutil
import sys
import zipfile
from pathlib import Path

# (artifact directory, glob inside it, final name template, required)
PLATFORMS = [
    ("AliceHub-arm64-v8a", "*.apk", "AliceHub-{tag}-arm64-v8a.apk"),
    ("AliceHub-ios-unsigned", "AliceHub-*-ios-unsigned.ipa", "AliceHub-{tag}-ios-unsigned.ipa"),
    ("AliceHub-ohos-unsigned", "AliceHub-*-ohos-unsigned.hap", "AliceHub-{tag}-ohos-unsigned.hap"),
    ("AliceHub-macos-arm64", "AliceHub-*-macos-arm64.zip", "AliceHub-{tag}-macos-arm64.zip"),
    ("AliceHub-macos-x86_64", "AliceHub-*-macos-x86_64.zip", "AliceHub-{tag}-macos-x86_64.zip"),
    ("AliceHub-switch", "*.nro", "AliceHub-{tag}-switch.zip"),
    ("AliceHub-psvita", "AliceHub-*-psvita.vpk", "AliceHub-{tag}-psvita.vpk"),
    ("AliceHub-steamdeck-x86_64", "AliceHub-*-steamdeck-x86_64.AppImage", "AliceHub-{tag}-steamdeck-x86_64.AppImage"),
    ("AliceHub-linux-x86_64", "AliceHub-*-linux-x86_64.flatpak", "AliceHub-{tag}-linux-x86_64.flatpak"),
    ("AliceHub-windows-x86_64-setup", "AliceHub-*-windows-x86_64-setup.exe", "AliceHub-{tag}-windows-x86_64-setup.exe"),
    ("AliceHub-web-wasm", "AliceHub-*-web-wasm.zip", "AliceHub-{tag}-web-wasm.zip"),
]
TAG_RE = re.compile(r"^[0-9a-f]{7}$")


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def stage(artifacts: Path, tag: str, out: Path) -> list[Path]:
    if not TAG_RE.match(tag):
        raise SystemExit(f"release tag must be a 7-character lowercase commit SHA, got {tag!r}")
    if (artifacts / "AliceHub-arm64-v8a-debug-signed").exists() and not (artifacts / "AliceHub-arm64-v8a").exists():
        raise SystemExit("only a debug-signed APK was built: a release needs the release-signed APK (signing secrets)")
    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True)
    staged: list[Path] = []
    for art, pattern, template in PLATFORMS:
        src_dir = artifacts / art
        files = sorted(p for p in src_dir.glob(pattern) if p.is_file()) if src_dir.is_dir() else []
        if not files:
            raise SystemExit(f"missing artifact {art}/{pattern}")
        dest = out / template.format(tag=tag)
        if art == "AliceHub-switch":
            names = [p.name for p in files]
            if len(set(names)) != len(names):
                raise SystemExit("duplicate .nro names in the Switch artifact")
            with zipfile.ZipFile(dest, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as zf:
                for p in files:
                    zf.write(p, arcname=p.name)
        else:
            if len(files) != 1:
                raise SystemExit(f"expected exactly one file in {art}, found {[p.name for p in files]}")
            # The build jobs embed the commit hash they computed ('git rev-parse --short'); force the release tag.
            m = re.match(r"^AliceHub-([0-9a-f]{7,40})-", files[0].name)
            if m and m.group(1) != tag and not m.group(1).startswith(tag):
                raise SystemExit(f"{files[0].name} was built from a different commit than {tag}")
            shutil.copyfile(files[0], dest)
        staged.append(dest)
    lines = [f"{sha256(p)}  {p.name}" for p in staged]
    sums = out / "SHA256SUMS.txt"
    sums.write_text("\n".join(lines) + "\n", encoding="utf-8")
    staged.append(sums)
    return staged


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--artifacts", required=True, type=Path)
    ap.add_argument("--tag", required=True)
    ap.add_argument("--out", required=True, type=Path)
    args = ap.parse_args()
    for p in stage(args.artifacts, args.tag, args.out):
        print(f"{p.stat().st_size:>12}  {p.name}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
