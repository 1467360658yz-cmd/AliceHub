#!/usr/bin/env bash
set -euo pipefail

if [ "$#" -lt 2 ]; then
  echo "Usage: $0 <build-dir> <output-zip|-> [stage-dir] [winui-publish-dir]" >&2
  exit 2
fi

BUILD_DIR="$1"
OUTPUT_ZIP="$2"
STAGE_ROOT="${3:-${BUILD_DIR}/portable-stage}"
WINUI_PUBLISH_DIR="${4:-}"
APP_DIR="${STAGE_ROOT}/AliceHub"

rm -rf "${STAGE_ROOT}"
mkdir -p "${APP_DIR}"

if [ -n "${WINUI_PUBLISH_DIR}" ]; then
  if [ ! -f "${WINUI_PUBLISH_DIR}/AliceHub.exe" ]; then
    echo "ERROR: missing WinUI 3 executable ${WINUI_PUBLISH_DIR}/AliceHub.exe" >&2
    exit 1
  fi
  cp -a "${WINUI_PUBLISH_DIR}"/. "${APP_DIR}/"
  ENGINES_DIR="${APP_DIR}/engines"
  mkdir -p "${ENGINES_DIR}"
else
  ENGINES_DIR="${APP_DIR}"
fi

cmake --install "${BUILD_DIR}" --prefix "${ENGINES_DIR}"

# Move installed engine executables and DLLs to the root of ENGINES_DIR so they share one DLL search path.
if [ -d "${ENGINES_DIR}/bin" ]; then
  mv "${ENGINES_DIR}"/bin/*.exe "${ENGINES_DIR}/"
  if compgen -G "${ENGINES_DIR}/bin/*.dll" > /dev/null; then
    mv "${ENGINES_DIR}"/bin/*.dll "${ENGINES_DIR}/"
  fi
  rmdir "${ENGINES_DIR}/bin" 2>/dev/null || true
fi

if [ -n "${WINUI_PUBLISH_DIR}" ]; then
  EXPECTED_EXES=(xsystem4.exe xsystem35.exe system3.exe)
else
  EXPECTED_EXES=(AliceHub.exe xsystem4.exe xsystem35.exe system3.exe)
fi

for exe in "${EXPECTED_EXES[@]}"; do
  if [ ! -f "${ENGINES_DIR}/${exe}" ]; then
    echo "ERROR: missing expected executable ${ENGINES_DIR}/${exe}" >&2
    exit 1
  fi
done

for asset in \
  "share/alicehub/fonts/VL-Gothic-Regular.ttf" \
  "share/alicehub/fonts/HanaMinA.ttf" \
  "share/alicehub/fonts/MTLc3m.ttf" \
  "share/alicehub/soundfonts/TimGM6mb.sf2"; do
  if [ ! -f "${ENGINES_DIR}/${asset}" ]; then
    echo "ERROR: missing bundled engine asset ${ENGINES_DIR}/${asset}" >&2
    exit 1
  fi
done

# Drop redundant mincho.ttf (all launchers fall back to HanaMinA.ttf).
rm -f \
  "${ENGINES_DIR}/share/alicehub/fonts/mincho.ttf" \
  "${ENGINES_DIR}/share/alicehub/xsystem35/fonts/mincho.ttf" \
  "${ENGINES_DIR}/share/xsystem35/fonts/mincho.ttf"

# WinUI passes the shared fonts and MIDI bank to all three engines and ships
# its own WebP catalog artwork under Artwork/. Keep distinct engine assets,
# shader trees, and bundled license notices.
if [ -n "${WINUI_PUBLISH_DIR}" ]; then
  find "${APP_DIR}" -type f -iname '*.pdb' -delete
  rm -rf "${ENGINES_DIR}/share/alicehub/artwork"
  python3 - "${ENGINES_DIR}/share" <<'PYTHON'
import filecmp
import sys
from pathlib import Path

share = Path(sys.argv[1])
for engine in ("alicehub/xsystem4", "alicehub/xsystem35", "system3", "xsystem35"):
    directory = share / engine
    for pattern in ("fonts/*.ttf", "soundfonts/*.sf2"):
        for asset in directory.glob(pattern):
            shared = share / "alicehub" / asset.relative_to(directory)
            if shared.is_file() and filecmp.cmp(asset, shared, shallow=False):
                asset.unlink()
PYTHON
fi

# Collect runtime DLLs from MSYS2 UCRT64 recursively via ldd,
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
    if [ ! -f "${ENGINES_DIR}/${base}" ]; then
      cp -L "${dll}" "${ENGINES_DIR}/${base}"
      collect_dlls "${ENGINES_DIR}/${base}"
    fi
  done
}

if [ -n "${WINUI_PUBLISH_DIR}" ]; then
  # Resolve libarchive-13.dll explicitly (P/Invoked by ArchiveFiles.cs) before
  # removing the unused SDL Hub executable so dead libcurl/OpenSSL/SSH2 DLLs
  # linked only by AliceHub.exe are never copied into the WinUI package.
  LIBARCHIVE_DLL=""
  for candidate in \
    "${BUILD_DIR}/libarchive-13.dll" \
    "${MINGW_PREFIX:-/ucrt64}/bin/libarchive-13.dll" \
    "/ucrt64/bin/libarchive-13.dll"; do
    if [ -f "${candidate}" ]; then
      LIBARCHIVE_DLL="${candidate}"
      break
    fi
  done
  if [ -z "${LIBARCHIVE_DLL}" ] && [ -f "${ENGINES_DIR}/AliceHub.exe" ]; then
    LIBARCHIVE_DLL="$(ldd "${ENGINES_DIR}/AliceHub.exe" 2>/dev/null | awk 'tolower($1) == "libarchive-13.dll" && $2 == "=>" { print $3; exit }' || true)"
  fi
  if [ -z "${LIBARCHIVE_DLL}" ]; then
    LIBARCHIVE_DLL="$(command -v libarchive-13.dll 2>/dev/null || true)"
  fi

  rm -f "${ENGINES_DIR}/AliceHub.exe"
  for exe in "${EXPECTED_EXES[@]}"; do
    collect_dlls "${ENGINES_DIR}/${exe}"
  done

  if [ -z "${LIBARCHIVE_DLL}" ] || [ ! -f "${LIBARCHIVE_DLL}" ]; then
    echo "ERROR: missing WinUI archive reader libarchive-13.dll" >&2
    exit 1
  fi
  if [ ! -f "${ENGINES_DIR}/libarchive-13.dll" ]; then
    cp -L "${LIBARCHIVE_DLL}" "${ENGINES_DIR}/libarchive-13.dll"
  fi
  collect_dlls "${ENGINES_DIR}/libarchive-13.dll"
  if [ ! -f "${ENGINES_DIR}/alicehub_sync_transport.dll" ]; then
    echo "ERROR: missing WinUI multi-protocol sync library alicehub_sync_transport.dll" >&2
    exit 1
  fi
  collect_dlls "${ENGINES_DIR}/alicehub_sync_transport.dll"
  if [ -f "${ENGINES_DIR}/share/alicehub/support/mbedtls.txt" ] && [ -d "${APP_DIR}/Licenses" ]; then
    cp "${ENGINES_DIR}/share/alicehub/support/mbedtls.txt" "${APP_DIR}/Licenses/mbedtls.txt"
  fi
  if [ -f "${ENGINES_DIR}/libcurl-4.dll" ]; then
    echo "ERROR: unexpected dead dependency libcurl-4.dll in ${ENGINES_DIR}" >&2
    exit 1
  fi
else
  for exe in "${ENGINES_DIR}"/*.exe; do
    collect_dlls "${exe}"
  done
fi

# Verify there are no unresolved DLL dependencies in the MSYS2 engines.
missing=0
for bin in "${ENGINES_DIR}"/*.exe "${ENGINES_DIR}"/*.dll; do
  [ -f "${bin}" ] || continue
  if ldd "${bin}" 2>/dev/null | grep -i "not found"; then
    echo "ERROR: unresolved DLL dependency in ${bin}" >&2
    missing=1
  fi
done
if [ "${missing}" -ne 0 ]; then
  exit 1
fi

# Strip debug symbols from MSYS2 engine binaries to keep the portable ZIP lean.
if command -v strip >/dev/null 2>&1; then
  strip --strip-unneeded "${ENGINES_DIR}"/*.exe "${ENGINES_DIR}"/*.dll 2>/dev/null || true
fi

cat > "${APP_DIR}/README-Windows.txt" <<'EOF'
AliceHub for Windows (x64, WinUI 3)
===================================

1. Double-click AliceHub.exe to launch the native WinUI 3 desktop launcher.
2. Portable data (games, saves, backups, settings) is stored in "AliceHub-data"
   next to AliceHub.exe when writable, or %LOCALAPPDATA%\AliceHub otherwise.
   You can also override it with the ALICEHUB_DATA_DIR environment variable.
3. Bundled native engines under engines\:
   - xsystem4.exe  (AliceSoft System 4.x)
   - xsystem35.exe (AliceSoft System 3.5-3.9)
   - system3.exe   (AliceSoft System 1-3)
4. Existing Windows PC saves (SaveData\, save\, or .asd/.sav in game root) are preserved.
EOF

# The installer consumes the staging tree directly.
if [ "$OUTPUT_ZIP" = "-" ]; then
  exit 0
fi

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
