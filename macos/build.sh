#!/bin/bash
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
if [[ "${1:-}" == --rebuild-engines || ! -f "$root/build-macos-deps/stage/lib/libarchive.a" || ! -x "$root/build-macos/AliceHub-engine-assets/Contents/MacOS/xsystem4" ]]; then
  python3 -m venv "$root/build-macos-tools"
  "$root/build-macos-tools/bin/pip" install cmake==4.2.0 ninja==1.13.0 pillow==12.0.0
  export PATH="$root/build-macos-tools/bin:$PATH"
  export PYTHON="$root/build-macos-tools/bin/python"
  bash "$root/cmake/macos/build.sh"
fi
xcodebuild -project "$root/macos/AliceHub.xcodeproj" -scheme AliceHub -configuration Release -derivedDataPath "$root/build-macos-native.noindex" build
printf '\nBuilt: %s\n' "$root/build-macos-native.noindex/Build/Products/Release/AliceHub.app"
