#!/usr/bin/env bash
set -euo pipefail

usage() {
  cat <<'EOF'
Usage:
  build-appimage.sh [--verify | --no-verify] <build_dir> <output_appimage>
  build-appimage.sh --verify-only <existing_appimage>

Packages a staged CMake Linux AppDir (<build_dir>/AppDir) into a portable
AppImage using linuxdeploy, bundling shared libraries for all four binaries
(AliceHub, xsystem4, xsystem35, system3).

Environment variables:
  ARCH             Target architecture (default: uname -m, e.g. x86_64)
  LINUXDEPLOY_BIN  Path to cached/local linuxdeploy AppImage (downloaded if missing)
  LINUXDEPLOY_URL  Override linuxdeploy download URL
EOF
}

DO_VERIFY=1
VERIFY_ONLY=0
POSITIONAL=()

while [ $# -gt 0 ]; do
  case "$1" in
    --verify)
      DO_VERIFY=1
      shift
      ;;
    --no-verify|--skip-verify)
      DO_VERIFY=0
      shift
      ;;
    --verify-only)
      VERIFY_ONLY=1
      DO_VERIFY=1
      shift
      ;;
    -h|--help)
      usage
      exit 0
      ;;
    --)
      shift
      while [ $# -gt 0 ]; do
        POSITIONAL+=("$1")
        shift
      done
      ;;
    -*)
      echo "Error: unknown option '$1'" >&2
      usage >&2
      exit 2
      ;;
    *)
      POSITIONAL+=("$1")
      shift
      ;;
  esac
done

BINARIES=(AliceHub xsystem4 xsystem35 system3)

verify_appimage() {
  local appimage="$1"
  if [ ! -x "${appimage}" ]; then
    echo "Error: AppImage not executable or missing: ${appimage}" >&2
    return 1
  fi

  local vtmp
  vtmp="$(mktemp -d)"
  # shellcheck disable=SC2064
  trap "rm -rf '${vtmp}'" RETURN

  echo "==> Verifying AppImage (${appimage}) via --appimage-extract + ldd"
  (
    cd "${vtmp}"
    "${appimage}" --appimage-extract >/dev/null
  )

  local root="${vtmp}/squashfs-root"
  if [ ! -d "${root}" ]; then
    echo "Error: --appimage-extract did not produce squashfs-root" >&2
    return 1
  fi

  local failed=0
  for bin in "${BINARIES[@]}"; do
    local bin_path="${root}/usr/bin/${bin}"
    if [ ! -x "${bin_path}" ]; then
      echo "Error: missing executable in extracted AppImage: usr/bin/${bin}" >&2
      failed=1
      continue
    fi
    local ldd_out
    if ! ldd_out="$(ldd "${bin_path}" 2>&1)"; then
      echo "Error: ldd failed on ${bin_path}:" >&2
      printf '%s\n' "${ldd_out}" >&2
      failed=1
      continue
    fi
    if printf '%s\n' "${ldd_out}" | grep -iq "not found"; then
      echo "Error: unresolved shared libraries for usr/bin/${bin}:" >&2
      printf '%s\n' "${ldd_out}" >&2
      failed=1
    else
      echo "  OK  usr/bin/${bin} (zero missing shared libraries)"
    fi
  done

  for rel in \
    usr/share/alicehub/alicehub.png \
    usr/share/alicehub/artwork \
    usr/share/alicehub/fonts/VL-Gothic-Regular.ttf \
    usr/share/alicehub/fonts/HanaMinA.ttf \
    usr/share/alicehub/fonts/MTLc3m.ttf \
    usr/share/alicehub/fonts/mincho.ttf \
    usr/share/alicehub/soundfonts/TimGM6mb.sf2 \
    usr/share/alicehub/save-unlock \
    usr/share/alicehub/support/AliceHub.txt \
    usr/share/alicehub/support/xsystem4.txt \
    usr/share/alicehub/support/xsystem35.txt \
    usr/share/alicehub/support/system3-sdl2.txt \
    usr/share/alicehub/support/SDL.txt \
    usr/share/alicehub/support/SDL2_mixer.txt \
    usr/share/alicehub/support/libarchive.txt \
    usr/share/alicehub/support/curl.txt \
    usr/share/alicehub/support/mbedtls.txt \
    usr/share/alicehub/support/TinySoundFont.txt \
    usr/share/alicehub/support/TimGM6mb.txt \
    usr/share/alicehub/support/cJSON.txt \
    usr/share/alicehub/support/libopus.txt \
    usr/share/alicehub/xsystem4/shaders \
    usr/share/alicehub/system3/mda \
    usr/share/alicehub/system3/fonts; do
    if [ ! -e "${root}/${rel}" ]; then
      echo "Error: missing bundled resource in AppImage: ${rel}" >&2
      failed=1
    fi
  done

  if [ "${failed}" -ne 0 ]; then
    return 1
  fi
  echo "==> AppImage verification passed."
}

if [ "${VERIFY_ONLY}" -eq 1 ]; then
  if [ "${#POSITIONAL[@]}" -ne 1 ]; then
    echo "Error: --verify-only requires exactly 1 argument (<existing_appimage>)" >&2
    usage >&2
    exit 2
  fi
  ABS_APPIMAGE="$(realpath "${POSITIONAL[0]}")"
  verify_appimage "${ABS_APPIMAGE}"
  exit 0
fi

if [ "${#POSITIONAL[@]}" -ne 2 ]; then
  echo "Error: expected <build_dir> <output_appimage>" >&2
  usage >&2
  exit 2
fi

BUILD_DIR="${POSITIONAL[0]}"
OUTPUT_APPIMAGE="${POSITIONAL[1]}"
SRC_APPDIR="${BUILD_DIR}/AppDir"

if [ ! -d "${SRC_APPDIR}" ]; then
  echo "Error: AppDir not found at '${SRC_APPDIR}'. Build the 'appdir' target first." >&2
  exit 1
fi

for bin in "${BINARIES[@]}"; do
  if [ ! -x "${SRC_APPDIR}/usr/bin/${bin}" ]; then
    echo "Error: missing executable '${SRC_APPDIR}/usr/bin/${bin}'" >&2
    exit 1
  fi
done

DESKTOP_FILE="${SRC_APPDIR}/usr/share/applications/alicehub.desktop"
ICON_FILE="${SRC_APPDIR}/usr/share/icons/hicolor/256x256/apps/alicehub.png"

if [ ! -f "${DESKTOP_FILE}" ]; then
  echo "Error: missing desktop file '${DESKTOP_FILE}'" >&2
  exit 1
fi
if [ ! -f "${ICON_FILE}" ]; then
  echo "Error: missing icon file '${ICON_FILE}'" >&2
  exit 1
fi

if ! command -v desktop-file-validate >/dev/null 2>&1; then
  echo "Error: desktop-file-validate not found (install desktop-file-utils)" >&2
  exit 1
fi
desktop-file-validate "${DESKTOP_FILE}"
echo "==> Validated ${DESKTOP_FILE}"

ARCH="${ARCH:-$(uname -m)}"
case "${ARCH}" in
  amd64) ARCH="x86_64" ;;
  arm64) ARCH="aarch64" ;;
esac

OUTPUT_DIR="$(dirname "${OUTPUT_APPIMAGE}")"
mkdir -p "${OUTPUT_DIR}"
ABS_OUTPUT="$(realpath -m "${OUTPUT_APPIMAGE}")"
ABS_DESKTOP="$(realpath "${DESKTOP_FILE}")"
ABS_ICON="$(realpath "${ICON_FILE}")"

TMPDIR_WORK="$(mktemp -d)"
cleanup() {
  rm -rf "${TMPDIR_WORK}"
}
trap cleanup EXIT

# Resolve or download linuxdeploy.
LINUXDEPLOY=""
if [ -n "${LINUXDEPLOY_BIN:-}" ]; then
  LINUXDEPLOY="${LINUXDEPLOY_BIN}"
  if [ ! -x "${LINUXDEPLOY}" ]; then
    mkdir -p "$(dirname "${LINUXDEPLOY}")"
    URL="${LINUXDEPLOY_URL:-https://github.com/linuxdeploy/linuxdeploy/releases/download/continuous/linuxdeploy-${ARCH}.AppImage}"
    echo "==> Downloading linuxdeploy (${ARCH}) to ${LINUXDEPLOY}"
    curl -fsSL --retry 3 --retry-delay 2 -o "${LINUXDEPLOY}.tmp" "${URL}"
    chmod +x "${LINUXDEPLOY}.tmp"
    mv "${LINUXDEPLOY}.tmp" "${LINUXDEPLOY}"
  fi
  LINUXDEPLOY="$(realpath "${LINUXDEPLOY}")"
elif command -v linuxdeploy >/dev/null 2>&1; then
  LINUXDEPLOY="$(command -v linuxdeploy)"
else
  LINUXDEPLOY="${TMPDIR_WORK}/linuxdeploy-${ARCH}.AppImage"
  URL="${LINUXDEPLOY_URL:-https://github.com/linuxdeploy/linuxdeploy/releases/download/continuous/linuxdeploy-${ARCH}.AppImage}"
  echo "==> Downloading linuxdeploy (${ARCH}) from ${URL}"
  curl -fsSL --retry 3 --retry-delay 2 -o "${LINUXDEPLOY}" "${URL}"
  chmod +x "${LINUXDEPLOY}"
fi

# Stage a clean working copy of AppDir so linuxdeploy does not mutate build_dir/AppDir
# or collide with pre-staged top-level desktop/icon files.
WORK_APPDIR="${TMPDIR_WORK}/AppDir"
cp -a "${SRC_APPDIR}" "${WORK_APPDIR}"
rm -f "${WORK_APPDIR}/alicehub.desktop" "${WORK_APPDIR}/alicehub.png" "${WORK_APPDIR}/.DirIcon"

OUT_STAGE="${TMPDIR_WORK}/out"
mkdir -p "${OUT_STAGE}"

echo "==> Packaging AppImage (${ARCH}) -> ${ABS_OUTPUT}"
(
  cd "${OUT_STAGE}"
  export ARCH
  export APPIMAGE_EXTRACT_AND_RUN=1
  export OUTPUT="${ABS_OUTPUT}"
  export LDAI_OUTPUT="${ABS_OUTPUT}"
  "${LINUXDEPLOY}" \
    --appdir "${WORK_APPDIR}" \
    -e "${WORK_APPDIR}/usr/bin/AliceHub" \
    -e "${WORK_APPDIR}/usr/bin/xsystem4" \
    -e "${WORK_APPDIR}/usr/bin/xsystem35" \
    -e "${WORK_APPDIR}/usr/bin/system3" \
    --desktop-file "${ABS_DESKTOP}" \
    --icon-file "${ABS_ICON}" \
    --output appimage
)

if [ ! -f "${ABS_OUTPUT}" ]; then
  GENERATED="$(ls -1 "${OUT_STAGE}"/*.AppImage 2>/dev/null | head -n 1 || true)"
  if [ -z "${GENERATED}" ] || [ ! -f "${GENERATED}" ]; then
    echo "Error: linuxdeploy completed but no AppImage was produced" >&2
    ls -la "${OUT_STAGE}" >&2
    exit 1
  fi
  mv "${GENERATED}" "${ABS_OUTPUT}"
fi
chmod +x "${ABS_OUTPUT}"

SIZE_HUMAN="$(du -h "${ABS_OUTPUT}" | awk '{print $1}')"
echo "==> Built ${ABS_OUTPUT} (${SIZE_HUMAN})"

if [ "${DO_VERIFY}" -eq 1 ]; then
  verify_appimage "${ABS_OUTPUT}"
fi
