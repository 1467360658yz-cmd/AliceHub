#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/../.." && pwd)"

BUILD_DIR="${VITA_BUILD_DIR:-${REPO_ROOT}/build-vita}"
SHORT_SHA="${ALICEHUB_SHORT_SHA:-$(git -C "${REPO_ROOT}" rev-parse --short=7 HEAD 2>/dev/null || echo dev)}"
OUT_VPK="${VITA_VPK_OUT:-${REPO_ROOT}/AliceHub-${SHORT_SHA}-psvita.vpk}"
JOBS="${VITA_JOBS:-$(nproc 2>/dev/null || echo 4)}"

if [[ -z "${VITASDK:-}" || ! -f "${VITASDK}/share/vita.toolchain.cmake" ]]; then
  echo "ERROR: VITASDK is not configured. Run inside vitasdk/vitasdk Docker container or export VITASDK." >&2
  exit 1
fi

export PKG_CONFIG_LIBDIR="${VITASDK}/arm-vita-eabi/lib/pkgconfig"
export PKG_CONFIG_PATH="${PKG_CONFIG_LIBDIR}"

GENERATOR_ARGS=()
if command -v ninja >/dev/null 2>&1; then
  GENERATOR_ARGS=(-G Ninja)
fi

GIT_COMMIT="$(git -C "${REPO_ROOT}" rev-parse HEAD 2>/dev/null || echo unknown)"
GIT_TS="$(git -C "${REPO_ROOT}" show -s --format=%ct HEAD 2>/dev/null || echo 0)"

echo "[vita-build] Configuring ${BUILD_DIR} (version=${SHORT_SHA})"
cmake "${GENERATOR_ARGS[@]}" \
  -S "${SCRIPT_DIR}" \
  -B "${BUILD_DIR}" \
  -DCMAKE_TOOLCHAIN_FILE="${VITASDK}/share/vita.toolchain.cmake" \
  -DCMAKE_BUILD_TYPE=Release \
  -DALICEHUB_APP_VERSION="${SHORT_SHA}" \
  -DALICEHUB_GIT_COMMIT="${GIT_COMMIT}" \
  -DALICEHUB_GIT_TIMESTAMP="${GIT_TS}"

echo "[vita-build] Building AliceHub.vpk (jobs=${JOBS})"
cmake --build "${BUILD_DIR}" --target AliceHub_vpk --parallel "${JOBS}"

if [[ ! -f "${BUILD_DIR}/AliceHub.vpk" ]]; then
  echo "ERROR: Expected ${BUILD_DIR}/AliceHub.vpk not produced" >&2
  exit 1
fi

cp -f "${BUILD_DIR}/AliceHub.vpk" "${OUT_VPK}"
echo "[vita-build] Built ${OUT_VPK} ($(du -h "${OUT_VPK}" | cut -f1))"

python3 - "${OUT_VPK}" <<'PY'
import sys, zipfile
vpk = sys.argv[1]
required = [
    "eboot.bin",
    "xsystem4.self",
    "xsystem35.self",
    "system3.self",
    "sce_sys/param.sfo",
    "sce_sys/icon0.png",
    "sce_sys/livearea/contents/bg.png",
    "sce_sys/livearea/contents/startup.png",
    "sce_sys/livearea/contents/template.xml",
    "assets/cacert.pem",
    "assets/fonts/HanaMinA.ttf",
    "assets/fonts/VL-Gothic-Regular.ttf",
    "assets/fonts/MTLc3m.ttf",
    "assets/soundfonts/TimGM6mb.sf2",
    "assets/xsystem4/shaders/render.v.glsl",
    "assets/xsystem4/shaders/render.f.glsl",
]
with zipfile.ZipFile(vpk, "r") as zf:
    names = set(zf.namelist())
    missing = [r for r in required if r not in names]
    if missing:
        print("ERROR: VPK missing required entries:", missing, file=sys.stderr)
        sys.exit(1)
    ca_pem = zf.read("assets/cacert.pem").decode("utf-8", errors="ignore")
    ca_cnt = ca_pem.count("-----BEGIN CERTIFICATE-----")
    if ca_cnt < 20:
        print(f"ERROR: assets/cacert.pem has too few certificates ({ca_cnt})", file=sys.stderr)
        sys.exit(1)
    shader_cnt = sum(1 for n in names if n.startswith("assets/xsystem4/shaders/") and n.endswith(".glsl"))
    print(f"[vita-build] Verified VPK OK: {len(names)} entries, {shader_cnt} xsystem4 GLSL shaders, {ca_cnt} CA certs")
PY
