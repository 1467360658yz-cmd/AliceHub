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
NCPU=$(sysctl -n hw.ncpu 2>/dev/null || echo 4)
if [[ -z "$NCPU" || ! "$NCPU" =~ ^[0-9]+$ || "$NCPU" -lt 1 ]]; then
  NCPU=4
fi
"$python" -c 'import PIL'  # Icon and artwork generation requires Pillow.

bison_is_v3_or_newer() {
  local bin="$1"
  [[ -n "$bin" && -x "$bin" ]] || return 1
  local major
  major=$("$bin" --version 2>/dev/null | head -n 1 | sed -nE 's/.* ([0-9]+)\.[0-9]+.*/\1/p')
  [[ -n "$major" && "$major" -ge 3 ]]
}

brew_bison=""
if command -v brew >/dev/null 2>&1; then
  brew_bison_prefix=$(brew --prefix bison 2>/dev/null || true)
  if [[ -n "$brew_bison_prefix" ]]; then
    brew_bison="$brew_bison_prefix/bin/bison"
  fi
fi

BISON_BIN=""
BUILD_BISON=ON
for cand in \
  "${ALICEHUB_BISON_EXECUTABLE:-}" \
  "$brew_bison" \
  "/opt/homebrew/opt/bison/bin/bison" \
  "/usr/local/opt/bison/bin/bison" \
  "$(command -v bison 2>/dev/null || true)"; do
  if bison_is_v3_or_newer "$cand"; then
    BISON_BIN="$cand"
    BUILD_BISON=OFF
    break
  fi
done
if [[ -z "$BISON_BIN" ]]; then
  BISON_BIN="$deps/stage/bin/bison"
  BUILD_BISON=ON
fi

need_deps=0
if [[ "${ALICEHUB_MAC_REBUILD_DEPS:-0}" == "1" || ! -f "$deps/stage/lib/libarchive.a" || ! -f "$deps/stage/lib/libSDL2.a" || ! -f "$deps/stage/lib/libalicehub_sync_transport.a" ]]; then
  need_deps=1
elif [[ "$BUILD_BISON" == "ON" && ! -x "$deps/stage/bin/bison" ]]; then
  need_deps=1
elif ! lipo "$deps/stage/lib/libSDL2.a" -verify_arch "$arch" 2>/dev/null || ! nm -u "$deps/stage/lib/libSDL2.a" 2>/dev/null | grep -q alicehub_audio_queue_opened; then
  need_deps=1
fi

if [[ "$need_deps" == "1" ]]; then
  prev_deps_arch=$(cat "$deps/.arch" 2>/dev/null || true)
  if [[ -d "$deps" ]] && { [[ "${ALICEHUB_MAC_REBUILD_DEPS:-0}" == "1" ]] || [[ -n "$prev_deps_arch" && "$prev_deps_arch" != "$arch" ]] || { [[ -f "$deps/stage/lib/libSDL2.a" ]] && ! lipo "$deps/stage/lib/libSDL2.a" -verify_arch "$arch" 2>/dev/null; }; }; then
    # Clean stale stage/build state (including fallback restore-keys hits and cross-arch objects) while preserving downloaded tarballs.
    rm -rf "$deps/stage" "$deps/CMakeCache.txt" "$deps/CMakeFiles" "$deps/build.ninja" "$deps/.ninja_deps" "$deps/.ninja_log"
    rm -rf "$deps"/*-prefix/src/*-build "$deps"/*-prefix/src/*-stamp "$deps"/*-prefix/tmp
  fi
  "$cmake" -S "$root/cmake/macos/deps" -B "$deps" -G Ninja \
    -DCMAKE_OSX_SYSROOT=macosx -DCMAKE_OSX_ARCHITECTURES="$arch" \
    -DCMAKE_OSX_DEPLOYMENT_TARGET=13.0 -DCMAKE_BUILD_TYPE=Release \
    -DALICEHUB_BUILD_BISON="$BUILD_BISON"
  "$cmake" --build "$deps" --parallel "$NCPU"
  printf '%s\n' "$arch" > "$deps/.arch"
fi
prev_build_arch=$(cat "$build/.arch" 2>/dev/null || true)
if [[ -f "$build/CMakeCache.txt" && "$prev_build_arch" != "$arch" ]]; then
  rm -rf "$build"
fi
"$cmake" -S "$root/cmake/macos" -B "$build" -G Ninja \
  -DCMAKE_OSX_ARCHITECTURES="$arch" -DCMAKE_OSX_DEPLOYMENT_TARGET=13.0 \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$deps/stage" \
  -DALICEHUB_BUILD_SDL_HUB="${ALICEHUB_BUILD_SDL_HUB:-OFF}" \
  -DPython3_EXECUTABLE="$(command -v "$python")" \
  -DBISON_EXECUTABLE="$BISON_BIN"
"$cmake" --build "$build" --parallel "$NCPU"
printf '%s\n' "$arch" > "$build/.arch"
"$python" "$root/cmake/macos/package.py" "$build"
