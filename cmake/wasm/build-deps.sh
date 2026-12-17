#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/../.." && pwd)"

WASM_DEPS_DIR="${WASM_DEPS_DIR:-${REPO_ROOT}/build-wasm-deps}"
WASM_DEPS_STAGE="${WASM_DEPS_STAGE:-${WASM_DEPS_DIR}/stage}"
JOBS="${WASM_JOBS:-$(nproc 2>/dev/null || echo 4)}"

if ! command -v emcc >/dev/null 2>&1 || ! command -v emcmake >/dev/null 2>&1; then
  echo "ERROR: emcc / emcmake not found in PATH. Source emsdk_env.sh first." >&2
  exit 1
fi

EMCC_VER="$(emcc --version | head -n 1)"
DEPS_STAMP_EXPECTED="v1|cglm=0.9.2|webp=1.5.0|turbojpeg=3.1.0|ogg=1.3.5|vorbis=1.3.7|opus=1.5.2|sndfile=1.2.2-opus|sjlj=wasm|${EMCC_VER}"
STAMP_FILE="${WASM_DEPS_STAGE}/.deps-complete"

if [[ -f "${STAMP_FILE}" ]] && [[ "$(cat "${STAMP_FILE}")" == "${DEPS_STAMP_EXPECTED}" ]]; then
  echo "[wasm-deps] Staged dependencies already up to date at ${WASM_DEPS_STAGE}"
  exit 0
fi

mkdir -p "${WASM_DEPS_DIR}" "${WASM_DEPS_STAGE}"

GENERATOR_ARGS=()
if command -v ninja >/dev/null 2>&1; then
  GENERATOR_ARGS=(-G Ninja)
fi

echo "[wasm-deps] Configuring WASM dependencies in ${WASM_DEPS_DIR} (stage=${WASM_DEPS_STAGE})"
emcmake cmake \
  "${GENERATOR_ARGS[@]}" \
  -S "${SCRIPT_DIR}/deps" \
  -B "${WASM_DEPS_DIR}" \
  -DCMAKE_BUILD_TYPE=Release \
  -DWASM_DEPS_STAGE="${WASM_DEPS_STAGE}"

echo "[wasm-deps] Building WASM dependencies (jobs=${JOBS})"
cmake --build "${WASM_DEPS_DIR}" --parallel "${JOBS}"

# Verify all required static libraries and Opus support in libsndfile.
REQUIRED_LIBS=(
  "libcglm.a"
  "libwebp.a"
  "libturbojpeg.a"
  "libogg.a"
  "libvorbis.a"
  "libvorbisenc.a"
  "libopus.a"
  "libsndfile.a"
)
for lib in "${REQUIRED_LIBS[@]}"; do
  if [[ ! -f "${WASM_DEPS_STAGE}/lib/${lib}" ]]; then
    echo "ERROR: Missing staged library: ${WASM_DEPS_STAGE}/lib/${lib}" >&2
    exit 1
  fi
done

SNDFILE_CFG="${WASM_DEPS_STAGE}/lib/cmake/SndFile/SndFileConfig.cmake"
if [[ -f "${SNDFILE_CFG}" ]]; then
  if ! grep -q "SndFile_WITH_OPUS 1" "${SNDFILE_CFG}"; then
    echo "ERROR: libsndfile was not built with SndFile_WITH_OPUS=1 (${SNDFILE_CFG})" >&2
    exit 1
  fi
fi

printf '%s\n' "${DEPS_STAMP_EXPECTED}" > "${STAMP_FILE}"
echo "[wasm-deps] Complete: ${WASM_DEPS_STAGE}"
