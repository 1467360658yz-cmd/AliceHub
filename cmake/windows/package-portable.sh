#!/usr/bin/env bash
set -euo pipefail

if [ "$#" -lt 2 ]; then
  echo "Usage: $0 <build-dir> <output-zip> [stage-dir]" >&2
  exit 2
fi

BUILD_DIR="$1"
OUTPUT_ZIP="$2"
STAGE_ROOT="${3:-${BUILD_DIR}/portable-stage}"
APP_DIR="${STAGE_ROOT}/AliceHub"

rm -rf "${STAGE_ROOT}"
mkdir -p "${APP_DIR}"

cmake --install "${BUILD_DIR}" --prefix "${APP_DIR}"

# Move executables to the root of AliceHub/ so users can double-click AliceHub.exe
# directly and all engines share the same DLL search directory.
if [ -d "${APP_DIR}/bin" ]; then
  mv "${APP_DIR}"/bin/*.exe "${APP_DIR}/"
  rmdir "${APP_DIR}/bin" 2>/dev/null || true
fi

for exe in AliceHub.exe xsystem4.exe xsystem35.exe system3.exe; do
  if [ ! -f "${APP_DIR}/${exe}" ]; then
    echo "ERROR: missing expected executable ${APP_DIR}/${exe}" >&2
    exit 1
  fi
done

# Collect runtime DLLs from MSYS2 UCRT64 (or MINGW64) recursively via ldd,
# excluding Windows system DLLs under /c/Windows or /windows.
collect_dlls() {
  local target="$1"
  ldd "${target}" 2>/dev/null | awk '/=>/ { print $3 }' | while IFS= read -r dll; do
    [ -n "${dll}" ] || continue
    [ -f "${dll}" ] || continue
    case "${dll,,}" in
      /c/windows/*|/windows/*|*/system32/*|*/syswow64/*)
        continue
        ;;
    esac
    local base
    base="$(basename "${dll}")"
    if [ ! -f "${APP_DIR}/${base}" ]; then
      cp -L "${dll}" "${APP_DIR}/${base}"
      collect_dlls "${APP_DIR}/${base}"
    fi
  done
}

for exe in "${APP_DIR}"/*.exe; do
  collect_dlls "${exe}"
done

# Verify there are no unresolved DLL dependencies.
missing=0
for bin in "${APP_DIR}"/*.exe "${APP_DIR}"/*.dll; do
  [ -f "${bin}" ] || continue
  if ldd "${bin}" 2>/dev/null | grep -i "not found"; then
    echo "ERROR: unresolved DLL dependency in ${bin}" >&2
    missing=1
  fi
done
if [ "${missing}" -ne 0 ]; then
  exit 1
fi

# Strip debug symbols if strip is available to keep the portable ZIP lean.
if command -v strip >/dev/null 2>&1; then
  strip --strip-unneeded "${APP_DIR}"/*.exe "${APP_DIR}"/*.dll 2>/dev/null || true
fi

# Include a short README for Windows users.
cat > "${APP_DIR}/README-Windows.txt" <<'EOF'
AliceHub for Windows (x64)
==========================

1. Double-click AliceHub.exe to launch.
2. User data (games, saves, settings) is stored in %LOCALAPPDATA%\AliceHub by default.
   To run in portable mode, create an empty folder named "AliceHub-data" next to AliceHub.exe.
3. Supports AliceSoft System 1-3 (system3), System 3.5-3.9 (xsystem35), and System 4.x (xsystem4).
EOF

# Create the portable ZIP archive using Python's zipfile module (works in MSYS2 without needing zip.exe).
python3 - "${STAGE_ROOT}" "${OUTPUT_ZIP}" <<'PY'
import os
import sys
import zipfile
from pathlib import Path

stage_root = Path(sys.argv[1])
output_zip = Path(sys.argv[2])
output_zip.parent.mkdir(parents=True, exist_ok=True)
if output_zip.exists():
    output_zip.unlink()

with zipfile.ZipFile(output_zip, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=6) as zf:
    for root, dirs, files in os.walk(stage_root):
        dirs.sort()
        files.sort()
        for name in files:
            full = Path(root) / name
            rel = full.relative_to(stage_root)
            zf.write(full, rel.as_posix())
print(f"Created {output_zip} ({output_zip.stat().st_size} bytes)")
PY
