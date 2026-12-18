#!/usr/bin/env bash
set -euo pipefail

usage() {
  cat <<'EOF'
Usage:
  build-appimage.sh [--verify | --no-verify] <build_dir> <output_appimage>
  build-appimage.sh --verify-only <existing_appimage>

Packages the Steam Deck (SDL / gamepad) build: a staged CMake AppDir (<build_dir>/AppDir) into a portable
AppImage using linuxdeploy, bundling shared libraries for all four binaries
(AliceHub, xsystem4, xsystem35, system3).

Environment variables:
  ARCH               Target architecture (default: uname -m, e.g. x86_64)
  LINUXDEPLOY_BIN    Path to cached/local linuxdeploy AppImage (downloaded if missing)
  LINUXDEPLOY_TAG    Override pinned linuxdeploy release tag (default: 1-alpha-20251107-1)
  LINUXDEPLOY_URL    Override linuxdeploy download URL
  LINUXDEPLOY_SHA256 Override expected SHA-256 checksum for linuxdeploy AppImage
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

# Host GPU, display server, audio daemon, and low-level system libraries that must
# ALWAYS come from the target OS (SteamOS, Arch, Fedora, Ubuntu, etc.) rather than
# the Ubuntu 22.04 build container. Bundling libGLESv2.so.2 in particular breaks
# libglvnd dispatch against a newer host libGLdispatch.so.0 (SIGSEGV / exit 139).
FORBIDDEN_HOST_LIB_PATTERNS=(
  'libGLESv2.so*'
  'libGLESv1_CM.so*'
  'libEGL.so*'
  'libGL.so*'
  'libGLX.so*'
  'libGLdispatch.so*'
  'libOpenGL.so*'
  'libdrm.so*'
  'libdrm_*.so*'
  'libgbm.so*'
  'libvulkan.so*'
  'libwayland-*.so*'
  'libX11*.so*'
  'libXau.so*'
  'libXcursor.so*'
  'libXdmcp.so*'
  'libXext.so*'
  'libXfixes.so*'
  'libXi.so*'
  'libXinerama.so*'
  'libXrandr.so*'
  'libXrender.so*'
  'libXss.so*'
  'libXxf86vm.so*'
  'libxcb*.so*'
  'libxkbcommon*.so*'
  'libdecor-0.so*'
  'libasound.so*'
  'libpulse*.so*'
  'libasyncns.so*'
  'libpipewire-*.so*'
  'libjack*.so*'
  'libsystemd.so*'
  'libdbus-*.so*'
  'libudev.so*'
  'libapparmor.so*'
  'libcap.so*'
  'libgcrypt.so*'
  'libgpg-error.so*'
  'libbsd.so*'
  'libmd.so*'
)

scrub_forbidden_host_libs() {
  local lib_dir="$1"
  if [ ! -d "${lib_dir}" ]; then
    return 0
  fi
  shopt -s nullglob
  local removed=0
  for pat in "${FORBIDDEN_HOST_LIB_PATTERNS[@]}"; do
    for path in "${lib_dir}"/${pat}; do
      echo "  Excluding host library from AppImage: $(basename "${path}")"
      rm -f "${path}"
      removed=$((removed + 1))
    done
  done
  shopt -u nullglob
  echo "==> Scrubbed ${removed} host GPU/display/audio/system libraries from AppDir/usr/lib"
}

verify_no_forbidden_host_libs() {
  local lib_dir="$1"
  local failed=0
  if [ -d "${lib_dir}" ]; then
    shopt -s nullglob
    for pat in "${FORBIDDEN_HOST_LIB_PATTERNS[@]}"; do
      for path in "${lib_dir}"/${pat}; do
        echo "Error: forbidden host library bundled in AppImage: usr/lib/$(basename "${path}")" >&2
        failed=1
      done
    done
    shopt -u nullglob
  fi
  local sdl_so="${lib_dir}/libSDL2-2.0.so.0"
  if [ ! -f "${sdl_so}" ]; then
    echo "Error: missing bundled portable SDL2 shared library: usr/lib/libSDL2-2.0.so.0" >&2
    failed=1
  elif command -v readelf >/dev/null 2>&1; then
    local sdl_needed
    sdl_needed="$(readelf -d "${sdl_so}" 2>/dev/null | grep '(NEEDED)' || true)"
    if printf '%s\n' "${sdl_needed}" | grep -Eq 'libpulse|libsystemd|libdbus|libwayland|libX11|libXext|libxcb|libxkbcommon|libdecor|libasound|libdrm|libgbm|libGLESv2'; then
      echo "Error: bundled libSDL2-2.0.so.0 has hard-linked host display/audio DT_NEEDED entries:" >&2
      printf '%s\n' "${sdl_needed}" >&2
      failed=1
    else
      echo "  OK  usr/lib/libSDL2-2.0.so.0 (dynamic backend dlopen, zero hard-linked host display/audio deps)"
    fi
  fi
  return "${failed}"
}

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
    usr/share/alicehub/soundfonts/TimGM6mb.sf2 \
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

  if ! verify_no_forbidden_host_libs "${root}/usr/lib"; then
    failed=1
  fi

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

DESKTOP_FILE="${SRC_APPDIR}/usr/share/applications/alicehub-steamdeck.desktop"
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

LINUXDEPLOY_TAG="${LINUXDEPLOY_TAG:-1-alpha-20251107-1}"

resolve_linuxdeploy_sha256() {
  if [ -n "${LINUXDEPLOY_SHA256:-}" ]; then
    printf '%s\n' "${LINUXDEPLOY_SHA256}"
    return 0
  fi
  case "$1" in
    x86_64)  printf '%s\n' 'c20cd71e3a4e3b80c3483cef793cda3f4e990aca14014d23c544ca3ce1270b4d' ;;
    aarch64) printf '%s\n' '620095110d693282b8ebeb244a95b5e911cf8f65f76c88b4b47d16ae6346fcff' ;;
    armhf)   printf '%s\n' 'e359161979fa4bee50b92ce7102fb510299caebf34f711d983fba7a8f4bb1c2e' ;;
    i386)    printf '%s\n' 'a2a88d142aac42db779483ca07c10dbf318b27f514691107fc88a202faae17b5' ;;
    *)
      echo "Error: no pinned linuxdeploy SHA-256 checksum for ARCH='$1'; set LINUXDEPLOY_SHA256 explicitly." >&2
      return 1
      ;;
  esac
}

verify_linuxdeploy_sha256() {
  local file="$1"
  local expected="$2"
  local actual
  if command -v sha256sum >/dev/null 2>&1; then
    actual="$(sha256sum "${file}" | awk '{print tolower($1)}')"
  elif command -v shasum >/dev/null 2>&1; then
    actual="$(shasum -a 256 "${file}" | awk '{print tolower($1)}')"
  else
    echo "Error: neither sha256sum nor shasum found to verify linuxdeploy SHA-256" >&2
    return 1
  fi
  expected="$(printf '%s' "${expected}" | tr '[:upper:]' '[:lower:]')"
  if [ "${actual}" != "${expected}" ]; then
    echo "Error: linuxdeploy SHA-256 mismatch for ${file}: got ${actual}, expected ${expected}" >&2
    return 1
  fi
}

# Resolve or download linuxdeploy with mandatory SHA-256 verification.
LINUXDEPLOY=""
if [ -n "${LINUXDEPLOY_BIN:-}" ]; then
  LINUXDEPLOY="${LINUXDEPLOY_BIN}"
  EXPECTED_LINUXDEPLOY_SHA256="$(resolve_linuxdeploy_sha256 "${ARCH}")"
  if [ -f "${LINUXDEPLOY}" ]; then
    if ! verify_linuxdeploy_sha256 "${LINUXDEPLOY}" "${EXPECTED_LINUXDEPLOY_SHA256}"; then
      echo "==> Removing cached linuxdeploy with invalid SHA-256 and re-downloading: ${LINUXDEPLOY}" >&2
      rm -f "${LINUXDEPLOY}"
    elif [ ! -x "${LINUXDEPLOY}" ]; then
      chmod +x "${LINUXDEPLOY}"
    fi
  fi
  if [ ! -x "${LINUXDEPLOY}" ]; then
    mkdir -p "$(dirname "${LINUXDEPLOY}")"
    URL="${LINUXDEPLOY_URL:-https://github.com/linuxdeploy/linuxdeploy/releases/download/${LINUXDEPLOY_TAG}/linuxdeploy-${ARCH}.AppImage}"
    echo "==> Downloading linuxdeploy (${ARCH}, tag ${LINUXDEPLOY_TAG}) to ${LINUXDEPLOY}"
    rm -f "${LINUXDEPLOY}.tmp"
    curl -fsSL --retry 3 --retry-delay 2 -o "${LINUXDEPLOY}.tmp" "${URL}"
    if ! verify_linuxdeploy_sha256 "${LINUXDEPLOY}.tmp" "${EXPECTED_LINUXDEPLOY_SHA256}"; then
      rm -f "${LINUXDEPLOY}.tmp"
      exit 1
    fi
    chmod +x "${LINUXDEPLOY}.tmp"
    mv "${LINUXDEPLOY}.tmp" "${LINUXDEPLOY}"
  fi
  LINUXDEPLOY="$(realpath "${LINUXDEPLOY}")"
elif command -v linuxdeploy >/dev/null 2>&1; then
  LINUXDEPLOY="$(command -v linuxdeploy)"
else
  EXPECTED_LINUXDEPLOY_SHA256="$(resolve_linuxdeploy_sha256 "${ARCH}")"
  LINUXDEPLOY="${TMPDIR_WORK}/linuxdeploy-${ARCH}.AppImage"
  URL="${LINUXDEPLOY_URL:-https://github.com/linuxdeploy/linuxdeploy/releases/download/${LINUXDEPLOY_TAG}/linuxdeploy-${ARCH}.AppImage}"
  echo "==> Downloading linuxdeploy (${ARCH}, tag ${LINUXDEPLOY_TAG}) from ${URL}"
  curl -fsSL --retry 3 --retry-delay 2 -o "${LINUXDEPLOY}.tmp" "${URL}"
  if ! verify_linuxdeploy_sha256 "${LINUXDEPLOY}.tmp" "${EXPECTED_LINUXDEPLOY_SHA256}"; then
    rm -f "${LINUXDEPLOY}.tmp"
    exit 1
  fi
  chmod +x "${LINUXDEPLOY}.tmp"
  mv "${LINUXDEPLOY}.tmp" "${LINUXDEPLOY}"
fi

# Stage a clean working copy of AppDir so linuxdeploy does not mutate build_dir/AppDir
# or collide with pre-staged top-level desktop/icon files.
WORK_APPDIR="${TMPDIR_WORK}/AppDir"
cp -a "${SRC_APPDIR}" "${WORK_APPDIR}"
rm -f "${WORK_APPDIR}/alicehub.desktop" "${WORK_APPDIR}/alicehub-steamdeck.desktop" "${WORK_APPDIR}/alicehub.png" "${WORK_APPDIR}/.DirIcon"

OUT_STAGE="${TMPDIR_WORK}/out"
mkdir -p "${OUT_STAGE}"

LINUXDEPLOY_EXCLUDE_ARGS=()
for pat in "${FORBIDDEN_HOST_LIB_PATTERNS[@]}"; do
  LINUXDEPLOY_EXCLUDE_ARGS+=(--exclude-library "${pat}")
done

echo "==> Deploying portable dependencies into AppDir (${ARCH})"
(
  cd "${OUT_STAGE}"
  export ARCH
  export APPIMAGE_EXTRACT_AND_RUN=1
  "${LINUXDEPLOY}" \
    --appdir "${WORK_APPDIR}" \
    -e "${WORK_APPDIR}/usr/bin/AliceHub" \
    -e "${WORK_APPDIR}/usr/bin/xsystem4" \
    -e "${WORK_APPDIR}/usr/bin/xsystem35" \
    -e "${WORK_APPDIR}/usr/bin/system3" \
    --desktop-file "${ABS_DESKTOP}" \
    --icon-file "${ABS_ICON}" \
    "${LINUXDEPLOY_EXCLUDE_ARGS[@]}"
)

scrub_forbidden_host_libs "${WORK_APPDIR}/usr/lib"
verify_no_forbidden_host_libs "${WORK_APPDIR}/usr/lib"

echo "==> Packaging AppImage (${ARCH}) -> ${ABS_OUTPUT}"
(
  cd "${OUT_STAGE}"
  export ARCH
  export APPIMAGE_EXTRACT_AND_RUN=1
  export OUTPUT="${ABS_OUTPUT}"
  export LDAI_OUTPUT="${ABS_OUTPUT}"
  "${LINUXDEPLOY}" \
    --appdir "${WORK_APPDIR}" \
    "${LINUXDEPLOY_EXCLUDE_ARGS[@]}" \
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
