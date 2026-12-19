#!/usr/bin/env bash
set -euo pipefail

OHOS_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_ROOT="$(cd "${OHOS_DIR}/.." && pwd)"

OHOS_ARCH="${OHOS_ARCH:-arm64-v8a}"
BUILD_TYPE="${CMAKE_BUILD_TYPE:-Release}"
BUILD_DIR="${OHOS_BUILD_DIR:-${REPO_ROOT}/build/ohos-${OHOS_ARCH}}"
STAGE_DIR="${BUILD_DIR}/stage"
LIBS_DIR="${OHOS_DIR}/entry/libs/${OHOS_ARCH}"
RAWFILE_DIR="${OHOS_DIR}/entry/src/main/resources/rawfile"
JOBS="${CMAKE_BUILD_PARALLEL_LEVEL:-$(nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 4)}"

find_ohos_native_dir() {
  local cand
  local sub
  local -a roots=()
  [ -n "${OHOS_CLT_HOME:-}" ] && roots+=("${OHOS_CLT_HOME}")
  [ -n "${COMMANDLINE_TOOLS:-}" ] && roots+=("${COMMANDLINE_TOOLS}")
  [ -n "${OHOS_NATIVE_HOME:-}" ] && roots+=("${OHOS_NATIVE_HOME}")
  [ -n "${OHOS_NDK_HOME:-}" ] && roots+=("${OHOS_NDK_HOME}")
  [ -n "${OHOS_SDK_HOME:-}" ] && roots+=("${OHOS_SDK_HOME}")
  [ -n "${DEVECO_SDK_HOME:-}" ] && roots+=("${DEVECO_SDK_HOME}")
  if command -v hvigorw >/dev/null 2>&1; then
    local hvigor_bin
    hvigor_bin="$(readlink -f "$(command -v hvigorw)" 2>/dev/null || command -v hvigorw)"
    roots+=("$(dirname "$(dirname "${hvigor_bin}")")")
  fi
  roots+=(
    "${HOME}/command-line-tools"
    "${HOME}/harmonyos/command-line-tools"
    "/opt/command-line-tools"
    "/usr/local/command-line-tools"
    "/Applications/DevEco-Studio.app/Contents/sdk"
  )

  for cand in "${roots[@]}"; do
    [ -n "${cand}" ] || continue
    for sub in \
      "" \
      "/native" \
      "/openharmony/native" \
      "/default/openharmony/native" \
      "/sdk/default/openharmony/native" \
      "/hms/native"; do
      if [ -f "${cand}${sub}/build/cmake/ohos.toolchain.cmake" ]; then
        printf '%s\n' "${cand}${sub}"
        return 0
      fi
    done
  done
  return 1
}

if ! OHOS_NATIVE="$(find_ohos_native_dir)"; then
  cat >&2 <<'EOF'
ERROR: Could not locate HarmonyOS Command Line Tools (ohos.toolchain.cmake).
Set OHOS_CLT_HOME (e.g. /path/to/command-line-tools) or DEVECO_SDK_HOME
so that <path>/sdk/default/openharmony/native/build/cmake/ohos.toolchain.cmake exists.
EOF
  exit 1
fi

TOOLCHAIN_FILE="${OHOS_NATIVE}/build/cmake/ohos.toolchain.cmake"
CMAKE_BIN="${OHOS_NATIVE}/build-tools/cmake/bin/cmake"
NINJA_BIN="${OHOS_NATIVE}/build-tools/cmake/bin/ninja"
LLVM_STRIP="${OHOS_NATIVE}/llvm/bin/llvm-strip"
LLVM_READELF="${OHOS_NATIVE}/llvm/bin/llvm-readelf"

for tool in "${CMAKE_BIN}" "${NINJA_BIN}" "${LLVM_STRIP}" "${LLVM_READELF}"; do
  if [ ! -x "${tool}" ]; then
    echo "ERROR: Required HarmonyOS CLT binary not found or not executable: ${tool}" >&2
    exit 1
  fi
done

echo "==> HarmonyOS Native SDK : ${OHOS_NATIVE}"
echo "==> Target ABI / Config  : ${OHOS_ARCH} / ${BUILD_TYPE}"
echo "==> Build Directory      : ${BUILD_DIR}"
echo "==> Parallel Jobs        : ${JOBS}"

"${CMAKE_BIN}" \
  -S "${OHOS_DIR}" \
  -B "${BUILD_DIR}" \
  -G Ninja \
  -DCMAKE_MAKE_PROGRAM="${NINJA_BIN}" \
  -DCMAKE_TOOLCHAIN_FILE="${TOOLCHAIN_FILE}" \
  -DOHOS_ARCH="${OHOS_ARCH}" \
  -DOHOS_STL=c++_static \
  -DOHOS_COMPATIBLE_SDK_VERSION="${OHOS_COMPATIBLE_SDK_VERSION:-16}" \
  -DCMAKE_BUILD_TYPE="${BUILD_TYPE}"

"${CMAKE_BIN}" --build "${BUILD_DIR}" --parallel "${JOBS}"

# ---------------------------------------------------------------------------
# Stage, strip, and verify the 6 native shared libraries
# ---------------------------------------------------------------------------
REQUIRED_LIBS=(
  libSDL3.so
  libSDL2.so
  libalicehub_ohos.so
  libxsystem4.so
  libxsystem35.so
  libsystem3.so
)

rm -rf "${LIBS_DIR}"
mkdir -p "${LIBS_DIR}"

echo "==> Staging shared libraries into ${LIBS_DIR}"
for lib in "${REQUIRED_LIBS[@]}"; do
  src="${STAGE_DIR}/lib/${lib}"
  dst="${LIBS_DIR}/${lib}"
  if [ ! -e "${src}" ]; then
    echo "ERROR: Expected shared library not found: ${src}" >&2
    exit 1
  fi
  if [ -L "${src}" ]; then
    echo "ERROR: ${src} is a symlink; HarmonyOS HAP libs must be unversioned regular files" >&2
    exit 1
  fi
  cp "${src}" "${dst}"
  if [ "${OHOS_NO_STRIP:-0}" != "1" ] && [ "${BUILD_TYPE}" != "Debug" ]; then
    "${LLVM_STRIP}" --strip-unneeded "${dst}"
  fi
done

symlinks="$(find "${LIBS_DIR}" -type l)"
if [[ -n "${symlinks}" ]]; then
  echo "ERROR: Symlinks detected inside ${LIBS_DIR}; aborting" >&2
  printf '%s\n' "${symlinks}" >&2
  exit 1
fi

echo "==> Verifying ELF DT_SONAME and DT_NEEDED with llvm-readelf"
for lib in "${REQUIRED_LIBS[@]}"; do
  dst="${LIBS_DIR}/${lib}"
  dyn="$("${LLVM_READELF}" -d "${dst}")"
  soname="$(printf '%s\n' "${dyn}" | sed -n 's/.*(SONAME).*Library soname: \[\(.*\)\].*/\1/p' | head -n 1)"
  if [ "${soname}" != "${lib}" ]; then
    echo "ERROR: ${lib} has unexpected DT_SONAME='${soname}' (expected '${lib}')" >&2
    exit 1
  fi
  needed="$(printf '%s\n' "${dyn}" | sed -n 's/.*(NEEDED).*Shared library: \[\(.*\)\].*/\1/p')"
  printf '  %-22s SONAME=%-22s NEEDED=%s\n' "${lib}" "${soname}" "$(printf '%s' "${needed}" | tr '\n' ' ')"
  bad_needed="$(printf '%s\n' "${needed}" | grep -E '^libSDL(2|3).*\.so\.|^libSDL2-2\.0\.so|^libc\+\+_shared\.so$' || true)"
  if [[ -n "${bad_needed}" ]]; then
    echo "ERROR: ${lib} has disallowed DT_NEEDED entry:" >&2
    printf '%s\n' "${bad_needed}" >&2
    exit 1
  fi
done

sdl3_dynsyms="$("${LLVM_READELF}" --dyn-syms "${LIBS_DIR}/libSDL3.so")"
if [[ "${sdl3_dynsyms}" != *"SDL_OpenHarmonySetSurfaceCallbacks"* ]]; then
  echo "ERROR: libSDL3.so does not export SDL_OpenHarmonySetSurfaceCallbacks" >&2
  exit 1
fi

# ---------------------------------------------------------------------------
# Stage runtime assets into ohos/entry/src/main/resources/rawfile/
# Note: HarmonyOS NEXT already ships /system/fonts/HarmonyOS_Sans_SC.ttf
# (20.6 MB full CJK sans), so omit 22 MB HanaMinA.ttf to keep the HAP compact.
# ---------------------------------------------------------------------------
echo "==> Staging runtime assets into ${RAWFILE_DIR}"
mkdir -p "${RAWFILE_DIR}"

rm -rf "${RAWFILE_DIR}/shaders"
cp -R "${REPO_ROOT}/xsystem4/shaders" "${RAWFILE_DIR}/shaders"

rm -rf "${RAWFILE_DIR}/fonts"
mkdir -p "${RAWFILE_DIR}/fonts"
cp "${REPO_ROOT}/xsystem35/fonts/MTLc3m.ttf" "${RAWFILE_DIR}/fonts/"
cp "${REPO_ROOT}/xsystem35/fonts/mincho.ttf" "${RAWFILE_DIR}/fonts/"
cp "${REPO_ROOT}/xsystem4/fonts/VL-Gothic-Regular.ttf" "${RAWFILE_DIR}/fonts/"

rm -rf "${RAWFILE_DIR}/soundfonts"
mkdir -p "${RAWFILE_DIR}/soundfonts"
cp "${REPO_ROOT}/xsystem35/soundfonts/TimGM6mb.sf2" "${RAWFILE_DIR}/soundfonts/"

if [ ! -d "${STAGE_DIR}/share/system3/mda" ]; then
  echo "ERROR: Missing System 3 MDA assets at ${STAGE_DIR}/share/system3/mda" >&2
  exit 1
fi
rm -rf "${RAWFILE_DIR}/mda"
cp -R "${STAGE_DIR}/share/system3/mda" "${RAWFILE_DIR}/mda"

echo "==> Done! Staged libraries and runtime assets:"
ls -lh "${LIBS_DIR}"
du -sh "${RAWFILE_DIR}/shaders" "${RAWFILE_DIR}/fonts" "${RAWFILE_DIR}/soundfonts" "${RAWFILE_DIR}/mda"
