#!/usr/bin/env bash
# Build + ctest the KDE desktop client inside the Flatpak KDE SDK, i.e. against exactly the Qt / KF6
# versions the shipped Flatpak uses. Used by CI (job linux-test) and for local verification.
#
#   linux-desktop/tools/flatpak-build-test.sh [deps_build_dir] [build_dir]
#
# Needs flatpak, flatpak-builder and the org.kde.Sdk / org.kde.Platform runtime of the manifest.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
DEPS="${1:-/tmp/alicehub-fb-deps}"
OUT="${2:-$ROOT/build-desktop}"
MANIFEST="$ROOT/linux-desktop/packaging/org.alicehub.AliceHub.yml"

# 1. libsecret + qtkeychain are built by the manifest into /app of a scratch build dir ...
# (state dir next to the build dir: flatpak-builder wants both on one filesystem)
flatpak-builder --force-clean --disable-rofiles-fuse --stop-at=alicehub-engines \
  --state-dir="${FB_STATE_DIR:-$DEPS-state}" \
  ${FB_ARGS:-} "$DEPS" "$MANIFEST"

# The build dir is created here (outside the sandbox) and made world-writable: inside 'flatpak build' (a nested
# user namespace, e.g. in a CI container) the invoking user may not be the owner of the mounted workspace.
mkdir -p "$OUT"
chmod a+rwx "$OUT"

# 2. ... then the client is configured, built and tested inside the SDK with that /app on the prefix path.
INNER='set -euo pipefail
export QT_QPA_PLATFORM=offscreen PYTHONPATH=/tmp/pillow
python3 -m pip install --quiet --no-cache-dir --target=/tmp/pillow pillow
cmake -S "$1/linux-desktop" -B "$2" -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_PREFIX_PATH=/app
cmake --build "$2" --parallel
ctest --test-dir "$2" --output-on-failure --timeout 180'
flatpak build --share=network --filesystem="$ROOT" --filesystem="$OUT" "$DEPS" bash -c "$INNER" _ "$ROOT" "$OUT"
