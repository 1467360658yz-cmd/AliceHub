#!/bin/bash
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
arch=${ALICEHUB_MAC_ARCH:-$(uname -m)}
if [[ "$arch" != arm64 && "$arch" != x86_64 ]]; then
  echo "Unsupported macOS target architecture '$arch' (supported: arm64, x86_64)." >&2
  exit 1
fi
export ALICEHUB_MAC_ARCH="$arch"
if [[ "${1:-}" == --rebuild-engines || ! -f "$root/build-macos-deps/stage/lib/libarchive.a" || ! -x "$root/build-macos/AliceHub-engine-assets/Contents/MacOS/xsystem4" ]] || ! lipo "$root/build-macos/AliceHub-engine-assets/Contents/MacOS/xsystem4" -verify_arch "$arch" 2>/dev/null; then
  if ! command -v cmake >/dev/null 2>&1 || ! command -v ninja >/dev/null 2>&1 || ! "${PYTHON:-python3}" -c 'import PIL' 2>/dev/null; then
    python3 -m venv "$root/build-macos-tools"
    "$root/build-macos-tools/bin/pip" install cmake==4.5.1 ninja==1.13.2 pillow==13.0.0
    export PATH="$root/build-macos-tools/bin:$PATH"
    export PYTHON="$root/build-macos-tools/bin/python"
  fi
  bash "$root/cmake/macos/build.sh"
fi
xcodebuild -project "$root/macos/AliceHub.xcodeproj" -scheme AliceHub -configuration Release -derivedDataPath "$root/build-macos-native.noindex" ARCHS="$arch" ONLY_ACTIVE_ARCH=NO build
printf '\nBuilt (%s): %s\n' "$arch" "$root/build-macos-native.noindex/Build/Products/Release/AliceHub.app"
