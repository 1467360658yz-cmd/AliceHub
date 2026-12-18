#!/bin/bash
# Package a previously built app and the exact committed source snapshot.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root"
app=${1:-"$root/build-macos-native.noindex/Build/Products/Release/AliceHub.app"}
out=${2:-"$root/build-macos-release"}
if [[ ! -d "$app" ]]; then echo 'Build the app with macos/build.sh first.' >&2; exit 1; fi
if ! git diff --quiet || ! git diff --cached --quiet; then
  echo 'Commit tracked source changes before creating a release archive.' >&2; exit 1
fi
codesign --verify --deep --strict "$app"
arch=${ALICEHUB_MAC_ARCH:-$(lipo -archs "$app/Contents/MacOS/AliceHub" | awk '{print $1}')}
if [[ "$arch" != arm64 && "$arch" != x86_64 ]]; then
  echo "Unsupported architecture '$arch' in $app (supported: arm64, x86_64)." >&2
  exit 1
fi
for binary in AliceHub system3 xsystem35 xsystem4; do
  lipo "$app/Contents/MacOS/$binary" -verify_arch "$arch"
  bad_deps=$(otool -L "$app/Contents/MacOS/$binary" | tail -n +2 | awk '{print $1}' | grep -Ev '^(/System/Library/|/usr/lib/|@executable_path/|@loader_path/|@rpath/)' || true)
  if [[ -n "$bad_deps" ]]; then
    echo "Unexpected non-system dynamic library dependency in $binary:" >&2
    printf '%s\n' "$bad_deps" >&2
    exit 1
  fi
done
mkdir -p "$out"
archive_name="AliceHub-macOS-${arch}.zip"
ditto -c -k --sequesterRsrc --keepParent "$app" "$out/$archive_name"
git archive --format=zip --prefix=AliceHub-source/ HEAD -o "$out/AliceHub-macOS-source.zip"
{
  echo 'AliceHub macOS experimental preview; not an official upstream release.'
  echo "Source commit: $(git rev-parse HEAD)"
  echo "Packaged UTC: $(date -u +%Y-%m-%dT%H:%M:%SZ)"
  echo "App version: $(/usr/libexec/PlistBuddy -c 'Print CFBundleShortVersionString' "$app/Contents/Info.plist")"
  echo "App build: $(/usr/libexec/PlistBuddy -c 'Print CFBundleVersion' "$app/Contents/Info.plist")"
  echo "Architecture: ${arch}; minimum macOS: 13.0"
  echo 'Signing: ad-hoc; not Developer ID signed or notarized.'
  echo 'Build provenance: the operator must confirm the app was built from this commit.'
  xcodebuild -version
  for binary in AliceHub system3 xsystem35 xsystem4; do
    shasum -a 256 "$app/Contents/MacOS/$binary" | sed "s|$app/Contents/MacOS/||"
  done
} > "$out/BUILD-INFO.txt"
(cd "$out" && shasum -a 256 "$archive_name" AliceHub-macOS-source.zip BUILD-INFO.txt > SHA256SUMS.txt)
printf 'Release assets: %s\n' "$out"
