#!/bin/bash
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
python=${PYTHON:-python3}
cmake=${CMAKE:-cmake}
build=${ALICEHUB_MAC_BUILD_DIR:-"$root/build-macos"}
deps=${ALICEHUB_MAC_DEPS_DIR:-"$root/build-macos-deps"}
arch=${ALICEHUB_MAC_ARCH:-arm64}
if [[ "$(uname -s)" != Darwin || "$arch" != arm64 ]]; then
  echo 'This experimental build currently targets Apple Silicon macOS only.' >&2
  exit 1
fi
"$python" -c 'import PIL'  # Artwork generation requires Pillow.
if [[ "${ALICEHUB_MAC_REBUILD_DEPS:-0}" == "1" || ! -f "$deps/stage/lib/libarchive.a" || ! -f "$deps/stage/lib/libSDL2.a" || ! -x "$deps/stage/bin/bison" ]] || ! nm -u "$deps/stage/lib/libSDL2.a" 2>/dev/null | grep alicehub_audio_queue_opened >/dev/null; then
  "$cmake" -S "$root/cmake/macos/deps" -B "$deps" -G Ninja \
    -DCMAKE_OSX_SYSROOT=macosx -DCMAKE_OSX_ARCHITECTURES="$arch" \
    -DCMAKE_OSX_DEPLOYMENT_TARGET=13.0 -DCMAKE_BUILD_TYPE=Release
  "$cmake" --build "$deps" --parallel 6
fi
"$cmake" -S "$root/cmake/macos" -B "$build" -G Ninja \
  -DCMAKE_OSX_ARCHITECTURES="$arch" -DCMAKE_OSX_DEPLOYMENT_TARGET=13.0 \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$deps/stage" \
  -DPython3_EXECUTABLE="$(command -v "$python")" \
  -DBISON_EXECUTABLE="$deps/stage/bin/bison"
"$cmake" --build "$build" --parallel 8
"$python" "$root/cmake/macos/package.py" "$build"
