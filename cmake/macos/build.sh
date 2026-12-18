#!/bin/bash
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
python=${PYTHON:-python3}
cmake=${CMAKE:-cmake}
build=${ALICEHUB_MAC_BUILD_DIR:-"$root/build-macos"}
deps=${ALICEHUB_MAC_DEPS_DIR:-"$root/build-macos-deps"}
arch=${ALICEHUB_MAC_ARCH:-$(uname -m)}
if [[ "$(uname -s)" != Darwin || ( "$arch" != arm64 && "$arch" != x86_64 ) ]]; then
  echo "Unsupported macOS target architecture '$arch' (supported: arm64, x86_64 on Darwin)." >&2
  exit 1
fi
"$python" -c 'import PIL'  # Artwork generation requires Pillow.
if [[ "${ALICEHUB_MAC_REBUILD_DEPS:-0}" == "1" || ! -f "$deps/stage/lib/libarchive.a" || ! -f "$deps/stage/lib/libSDL2.a" || ! -x "$deps/stage/bin/bison" ]] || ! lipo "$deps/stage/lib/libSDL2.a" -verify_arch "$arch" 2>/dev/null || ! nm -u "$deps/stage/lib/libSDL2.a" 2>/dev/null | grep alicehub_audio_queue_opened >/dev/null; then
  prev_deps_arch=$(cat "$deps/.arch" 2>/dev/null || true)
  if [[ -d "$deps" ]] && { [[ -n "$prev_deps_arch" && "$prev_deps_arch" != "$arch" ]] || { [[ -f "$deps/stage/lib/libSDL2.a" ]] && ! lipo "$deps/stage/lib/libSDL2.a" -verify_arch "$arch" 2>/dev/null; }; }; then
    # Clean stale cross-arch build state (including libffi in-tree objects) while preserving downloaded tarballs.
    rm -rf "$deps/stage" "$deps/CMakeCache.txt" "$deps/CMakeFiles" "$deps/build.ninja" "$deps/.ninja_deps" "$deps/.ninja_log"
    rm -rf "$deps"/*-prefix/src/*-build "$deps"/*-prefix/src/*-stamp "$deps"/*-prefix/tmp
  fi
  "$cmake" -S "$root/cmake/macos/deps" -B "$deps" -G Ninja \
    -DCMAKE_OSX_SYSROOT=macosx -DCMAKE_OSX_ARCHITECTURES="$arch" \
    -DCMAKE_OSX_DEPLOYMENT_TARGET=13.0 -DCMAKE_BUILD_TYPE=Release
  "$cmake" --build "$deps" --parallel 6
  printf '%s\n' "$arch" > "$deps/.arch"
fi
prev_build_arch=$(cat "$build/.arch" 2>/dev/null || true)
if [[ -f "$build/CMakeCache.txt" && "$prev_build_arch" != "$arch" ]]; then
  rm -rf "$build"
fi
"$cmake" -S "$root/cmake/macos" -B "$build" -G Ninja \
  -DCMAKE_OSX_ARCHITECTURES="$arch" -DCMAKE_OSX_DEPLOYMENT_TARGET=13.0 \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$deps/stage" \
  -DPython3_EXECUTABLE="$(command -v "$python")" \
  -DBISON_EXECUTABLE="$deps/stage/bin/bison"
"$cmake" --build "$build" --parallel 8
printf '%s\n' "$arch" > "$build/.arch"
"$python" "$root/cmake/macos/package.py" "$build"
