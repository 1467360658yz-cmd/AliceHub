#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/../.." && pwd)"

WASM_BUILD_DIR="${WASM_BUILD_DIR:-${REPO_ROOT}/build-wasm}"
WASM_DEPS_DIR="${WASM_DEPS_DIR:-${REPO_ROOT}/build-wasm-deps}"
WASM_DEPS_STAGE="${WASM_DEPS_STAGE:-${WASM_DEPS_DIR}/stage}"
WASM_DIST_DIR="${WASM_DIST_DIR:-${REPO_ROOT}/dist-web}"
ALICEHUB_SHORT_SHA="${ALICEHUB_SHORT_SHA:-$(git -C "${REPO_ROOT}" rev-parse --short=7 HEAD 2>/dev/null || echo dev)}"
JOBS="${WASM_JOBS:-$(nproc 2>/dev/null || echo 4)}"

ONLY_XSYSTEM4=0
DO_PACKAGE="${WASM_PACKAGE:-0}"

while [[ $# -gt 0 ]]; do
  case "$1" in
    --only-xsystem4)
      ONLY_XSYSTEM4=1
      shift
      ;;
    --package)
      DO_PACKAGE=1
      shift
      ;;
    --jobs|-j)
      if [[ $# -lt 2 ]]; then
        echo "ERROR: --jobs requires a numeric argument" >&2
        exit 1
      fi
      JOBS="$2"
      shift 2
      ;;
    -h|--help)
      cat <<EOF
Usage: $(basename "$0") [--only-xsystem4] [--package] [--jobs N]

Environment variables:
  WASM_BUILD_DIR     Engine build directory (default: build-wasm)
  WASM_DEPS_DIR      Dependency build directory (default: build-wasm-deps)
  WASM_DEPS_STAGE    Dependency install prefix (default: \$WASM_DEPS_DIR/stage)
  WASM_DIST_DIR      Assembled web distribution directory (default: dist-web)
  ALICEHUB_SHORT_SHA Short git SHA for package name (default: git rev-parse --short=7 HEAD)
  WASM_PACKAGE       Set to 1 to also emit AliceHub-<sha>-web-wasm.zip
EOF
      exit 0
      ;;
    *)
      echo "Unknown argument: $1" >&2
      exit 1
      ;;
  esac
done

if ! command -v emcc >/dev/null 2>&1 || ! command -v emcmake >/dev/null 2>&1; then
  echo "ERROR: emcc / emcmake not found in PATH. Source emsdk_env.sh first." >&2
  exit 1
fi

# Resolve paths to absolute so CMake works regardless of cwd.
mkdir -p "${WASM_BUILD_DIR}" "${WASM_DEPS_DIR}" "${WASM_DIST_DIR}"
WASM_BUILD_DIR="$(cd "${WASM_BUILD_DIR}" && pwd)"
WASM_DEPS_DIR="$(cd "${WASM_DEPS_DIR}" && pwd)"
mkdir -p "${WASM_DEPS_STAGE}"
WASM_DEPS_STAGE="$(cd "${WASM_DEPS_STAGE}" && pwd)"
WASM_DIST_DIR="$(cd "${WASM_DIST_DIR}" && pwd)"

GENERATOR_ARGS=()
if command -v ninja >/dev/null 2>&1; then
  GENERATOR_ARGS=(-G Ninja)
fi

# Step 1: Cross-compile and stage WASM dependencies (idempotent).
WASM_DEPS_DIR="${WASM_DEPS_DIR}" WASM_DEPS_STAGE="${WASM_DEPS_STAGE}" WASM_JOBS="${JOBS}" \
  bash "${SCRIPT_DIR}/build-deps.sh"

# Step 2: Build xsystem4 to WebAssembly.
XSYS4_BUILD="${WASM_BUILD_DIR}/xsystem4"
echo "[wasm-build] Configuring xsystem4 -> ${XSYS4_BUILD}"
emcmake cmake \
  "${GENERATOR_ARGS[@]}" \
  -S "${REPO_ROOT}/xsystem4" \
  -B "${XSYS4_BUILD}" \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_STAGING_PREFIX="${WASM_DEPS_STAGE}" \
  -DCMAKE_PREFIX_PATH="${WASM_DEPS_STAGE}" \
  -DCMAKE_FIND_ROOT_PATH="${WASM_DEPS_STAGE}"

echo "[wasm-build] Building xsystem4 (jobs=${JOBS})"
cmake --build "${XSYS4_BUILD}" --parallel "${JOBS}"

if [[ ! -f "${XSYS4_BUILD}/xsystem4.js" || ! -f "${XSYS4_BUILD}/xsystem4.wasm" ]]; then
  echo "ERROR: Expected ${XSYS4_BUILD}/xsystem4.{js,wasm} not produced" >&2
  exit 1
fi

# Step 3: Optionally build xsystem35 and system3 unless --only-xsystem4 was passed.
XSYS35_BUILD="${WASM_BUILD_DIR}/xsystem35"
SYS3_BUILD="${WASM_BUILD_DIR}/system3"
if [[ "${ONLY_XSYSTEM4}" -eq 0 ]]; then
  if [[ -f "${REPO_ROOT}/xsystem35/CMakeLists.txt" ]] && grep -q "EMSCRIPTEN" "${REPO_ROOT}/xsystem35/CMakeLists.txt"; then
    echo "[wasm-build] Building xsystem35 -> ${XSYS35_BUILD}"
    emcmake cmake \
      "${GENERATOR_ARGS[@]}" \
      -S "${REPO_ROOT}/xsystem35" \
      -B "${XSYS35_BUILD}" \
      -DCMAKE_BUILD_TYPE=Release \
      -DXSYSTEM35_SDL_VERSION=2 \
      -DENABLE_DEBUGGER=OFF \
      -DCMAKE_STAGING_PREFIX="${WASM_DEPS_STAGE}" \
      -DCMAKE_PREFIX_PATH="${WASM_DEPS_STAGE}" \
      -DCMAKE_FIND_ROOT_PATH="${WASM_DEPS_STAGE}"
    cmake --build "${XSYS35_BUILD}" --parallel "${JOBS}"
  else
    echo "[wasm-build] Skipping xsystem35 (no EMSCRIPTEN support in xsystem35/CMakeLists.txt)"
  fi

  if [[ -f "${REPO_ROOT}/cmake/system3/CMakeLists.txt" ]] && grep -q "EMSCRIPTEN" "${REPO_ROOT}/cmake/system3/CMakeLists.txt"; then
    echo "[wasm-build] Building system3 -> ${SYS3_BUILD}"
    emcmake cmake \
      "${GENERATOR_ARGS[@]}" \
      -S "${REPO_ROOT}/cmake/system3" \
      -B "${SYS3_BUILD}" \
      -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_STAGING_PREFIX="${WASM_DEPS_STAGE}" \
      -DCMAKE_PREFIX_PATH="${WASM_DEPS_STAGE}" \
      -DCMAKE_FIND_ROOT_PATH="${WASM_DEPS_STAGE}"
    cmake --build "${SYS3_BUILD}" --parallel "${JOBS}"
  else
    echo "[wasm-build] Skipping system3 (no EMSCRIPTEN support in cmake/system3/CMakeLists.txt)"
  fi
fi

# Step 4: Assemble dist-web/.
echo "[wasm-build] Assembling ${WASM_DIST_DIR}"
mkdir -p "${WASM_DIST_DIR}/engines" "${WASM_DIST_DIR}/assets/fonts" "${WASM_DIST_DIR}/assets/mda"

if [[ -d "${REPO_ROOT}/web" ]]; then
  if [[ -f "${REPO_ROOT}/scripts/generate_web_catalog.py" ]]; then
    python3 "${REPO_ROOT}/scripts/generate_web_catalog.py" --check
  fi
  rm -rf "${WASM_DIST_DIR}/js" "${WASM_DIST_DIR}/assets"
  mkdir -p "${WASM_DIST_DIR}/engines" "${WASM_DIST_DIR}/assets/fonts" "${WASM_DIST_DIR}/assets/mda"
  cp -R "${REPO_ROOT}/web/." "${WASM_DIST_DIR}/"
  rm -rf "${WASM_DIST_DIR}/tests"
fi

cp -f "${XSYS4_BUILD}/xsystem4.js" "${XSYS4_BUILD}/xsystem4.wasm" "${WASM_DIST_DIR}/engines/"

for candidate in "${XSYS35_BUILD}/src/xsystem35.js" "${XSYS35_BUILD}/xsystem35.js"; do
  if [[ -f "${candidate}" ]]; then
    dir="$(dirname "${candidate}")"
    cp -f "${dir}/xsystem35.js" "${dir}/xsystem35.wasm" "${WASM_DIST_DIR}/engines/"
    break
  fi
done

if [[ -f "${SYS3_BUILD}/system3.js" && -f "${SYS3_BUILD}/system3.wasm" ]]; then
  cp -f "${SYS3_BUILD}/system3.js" "${SYS3_BUILD}/system3.wasm" "${WASM_DIST_DIR}/engines/"
fi

if [[ "${ONLY_XSYSTEM4}" -eq 0 ]]; then
  for eng in xsystem4 xsystem35 system3; do
    if [[ ! -f "${WASM_DIST_DIR}/engines/${eng}.js" || ! -f "${WASM_DIST_DIR}/engines/${eng}.wasm" ]]; then
      echo "ERROR: Missing expected WASM engine artifacts for ${eng} in ${WASM_DIST_DIR}/engines/" >&2
      exit 1
    fi
  done
fi

for font in MTLc3m.ttf mincho.ttf; do
  if [[ -f "${REPO_ROOT}/xsystem35/fonts/${font}" ]]; then
    cp -f "${REPO_ROOT}/xsystem35/fonts/${font}" "${WASM_DIST_DIR}/assets/fonts/"
  fi
done

# Bundle crisp Gothic Sans-Serif CJK collection (NotoSansCJK-Regular.ttc, SIL OFL 1.1)
# instead of hairline serif HanaMinA.ttf. Smaller (~18.6 MiB vs 21.7 MiB) and provides
# both Noto Sans Mono CJK SC and Noto Sans Mono CJK JP matching Android/Linux/Desktop.
NOTO_CJK_SRC="${WASM_CJK_FONT:-}"
if [[ -z "${NOTO_CJK_SRC}" || ! -f "${NOTO_CJK_SRC}" ]]; then
  for candidate in \
    /usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc \
    /usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc \
    /usr/share/fonts/truetype/noto/NotoSansCJK-Regular.ttc \
    /usr/share/fonts/truetype/NotoSansCJK-Regular.ttc; do
    if [[ -f "${candidate}" ]]; then
      NOTO_CJK_SRC="${candidate}"
      break
    fi
  done
fi

if [[ -n "${NOTO_CJK_SRC}" && -f "${NOTO_CJK_SRC}" ]]; then
  cp -f "${NOTO_CJK_SRC}" "${WASM_DIST_DIR}/assets/fonts/NotoSansCJK-Regular.ttc"
  rm -f "${WASM_DIST_DIR}/assets/fonts/HanaMinA.ttf" "${WASM_DIST_DIR}/assets/fonts/HanaMinA.license"
  if [[ -f /usr/share/doc/fonts-noto-cjk/copyright ]]; then
    cp -f /usr/share/doc/fonts-noto-cjk/copyright "${WASM_DIST_DIR}/assets/fonts/NotoSansCJK-Regular.license"
  fi
else
  echo "[wasm-build] WARNING: NotoSansCJK-Regular.ttc not found (install fonts-noto-cjk or set WASM_CJK_FONT); falling back to HanaMinA.ttf" >&2
  rm -f "${WASM_DIST_DIR}/assets/fonts/NotoSansCJK-Regular.ttc" "${WASM_DIST_DIR}/assets/fonts/NotoSansCJK-Regular.license"
  if [[ -f "${REPO_ROOT}/xsystem4/fonts/HanaMinA.ttf" ]]; then
    cp -f "${REPO_ROOT}/xsystem4/fonts/HanaMinA.ttf" "${WASM_DIST_DIR}/assets/fonts/HanaMinA.ttf"
  fi
  if [[ -f "${REPO_ROOT}/xsystem4/fonts/HanaMinA.license" ]]; then
    cp -f "${REPO_ROOT}/xsystem4/fonts/HanaMinA.license" "${WASM_DIST_DIR}/assets/fonts/HanaMinA.license"
  fi
fi

MDA_SRC="${SYS3_BUILD}/_deps/system3_source-src/resources/mda"
if [[ -d "${MDA_SRC}" ]]; then
  shopt -s nullglob
  mda_files=("${MDA_SRC}"/*.MDA "${MDA_SRC}"/*.mda)
  shopt -u nullglob
  if [[ ${#mda_files[@]} -gt 0 ]]; then
    cp -f "${mda_files[@]}" "${WASM_DIST_DIR}/assets/mda/"
  fi
fi

python3 - "${WASM_DIST_DIR}/assets/mda" <<'PY'
import json, sys
from pathlib import Path

mda_dir = Path(sys.argv[1])
files = sorted(p.name for p in mda_dir.iterdir() if p.is_file() and p.suffix.lower() == ".mda")
(mda_dir / "manifest.json").write_text(json.dumps(files, indent=2) + "\n", encoding="utf-8")
PY

if [[ "${DO_PACKAGE}" == "1" ]]; then
  RAW_ZIP_PATH="${WASM_PACKAGE_OUT:-$(dirname "${WASM_DIST_DIR}")/AliceHub-${ALICEHUB_SHORT_SHA}-web-wasm.zip}"
  ZIP_DIR="$(dirname "${RAW_ZIP_PATH}")"
  mkdir -p "${ZIP_DIR}"
  ZIP_PATH="$(cd "${ZIP_DIR}" && pwd)/$(basename "${RAW_ZIP_PATH}")"
  ABS_DIST_DIR="$(cd "${WASM_DIST_DIR}" && pwd)"
  if [[ "${ZIP_PATH}" == "${ABS_DIST_DIR}/"* ]]; then
    echo "ERROR: WASM_PACKAGE_OUT (${ZIP_PATH}) must not reside inside WASM_DIST_DIR (${ABS_DIST_DIR})" >&2
    exit 1
  fi
  rm -f "${ZIP_PATH}"
  (cd "${ABS_DIST_DIR}" && python3 -m zipfile -c "${ZIP_PATH}" .)
  echo "[wasm-build] Packaged ${ZIP_PATH}"
fi

echo "[wasm-build] Done. Artifacts in ${WASM_DIST_DIR}:"
ls -lh "${WASM_DIST_DIR}/engines/"
