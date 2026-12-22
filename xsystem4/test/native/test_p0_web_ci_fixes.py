#!/usr/bin/env python3
"""Regression tests for Batch 2 P0 Web/WASM, Website, CI/CD & Release Script fixes."""

from __future__ import annotations

import importlib.util
import json
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path
from typing import Any
from unittest import mock

try:
    import yaml as _pyyaml
except ImportError:
    _pyyaml = None


REPO_ROOT = Path(__file__).resolve().parents[3]
BUILD_YML = REPO_ROOT / ".github" / "workflows" / "build.yml"
PAGES_YML = REPO_ROOT / ".github" / "workflows" / "pages.yml"
UPDATE_STORES_YML = REPO_ROOT / ".github" / "workflows" / "update-stores.yml"
BUILD_STORES_PY = REPO_ROOT / "scripts" / "build_stores.py"
SITE_JS = REPO_ROOT / "docs" / "site.js"
STORAGE_JS = REPO_ROOT / "web" / "js" / "storage.js"
APP_JS = REPO_ROOT / "web" / "js" / "app.js"
AUDIO_BRIDGE_JS = REPO_ROOT / "web" / "js" / "audio_bridge.js"
GITIGNORE = REPO_ROOT / ".gitignore"

PINNED_OHOS_COMMIT = "9fddf73bec2217cb16aee23a4179100f2f055bfa"
PINNED_OHOS_SHA256 = "e971348eabe959b41b1d07fae037b3cc53ab2c0a8306f0895357dd45f98ad421"


def _load_yaml(path: Path) -> dict[str, Any]:
    text = path.read_text(encoding="utf-8")
    if _pyyaml is not None:
        return _pyyaml.safe_load(text)
    if shutil.which("node"):
        for mod in ("/usr/share/nodejs/js-yaml", "/usr/share/nodejs/yaml", "js-yaml", "yaml"):
            script = (
                "const fs = require('fs');"
                f"const y = require({json.dumps(mod)});"
                "const raw = fs.readFileSync(process.argv[1], 'utf8');"
                "const doc = y.load ? y.load(raw) : y.parse(raw);"
                "process.stdout.write(JSON.stringify(doc));"
            )
            proc = subprocess.run(["node", "-e", script, str(path)], capture_output=True, text=True)
            if proc.returncode == 0 and proc.stdout:
                return json.loads(proc.stdout)
    if shutil.which("ruby"):
        proc = subprocess.run(
            ["ruby", "-ryaml", "-rjson", "-e", "puts JSON.generate(YAML.safe_load(File.read(ARGV[0])))", str(path)],
            capture_output=True,
            text=True,
        )
        if proc.returncode == 0 and proc.stdout:
            return json.loads(proc.stdout)
    raise RuntimeError("No YAML parser available")


def _load_module(name: str, path: Path) -> Any:
    spec = importlib.util.spec_from_file_location(name, path)
    assert spec is not None and spec.loader is not None
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


class P0WebAndWebsiteTests(unittest.TestCase):
    def test_web_app_gracefully_falls_back_to_session_when_opfs_fails(self) -> None:
        storage_src = STORAGE_JS.read_text(encoding="utf-8")
        app_src = APP_JS.read_text(encoding="utf-8")

        self.assertIn("FileSystemFileHandle.prototype?.createWritable", storage_src)
        self.assertIn("createSyncAccessHandle", storage_src)
        self.assertIn("closeOpfsWorker", storage_src)
        self.assertIn("closeOpfsWorker", app_src)
        self.assertIn("catch (opfsErr)", app_src)
        self.assertIn("useOpfs = false;", app_src)
        self.assertIn("toast.opfsFallback", app_src)

    def test_audio_bridge_guards_pump_fm_buffer_against_asyncify_reentry(self) -> None:
        src = AUDIO_BRIDGE_JS.read_text(encoding="utf-8")
        m = re.search(r"function pumpFmBufferDetailed\(frames\)\s*\{(.*?)\n  \}", src, re.S)
        self.assertIsNotNone(m)
        body = m.group(1)
        self.assertIn("mod.Asyncify && mod.Asyncify.state !== 0", body)
        self.assertLess(body.index("mod.Asyncify.state !== 0"), body.index("mod._malloc("))
        self.assertLess(body.index("mod.Asyncify.state !== 0"), body.index("mod._audio_callback("))

    def test_site_js_reduced_motion_rerenders_on_texture_load_and_resize(self) -> None:
        src = SITE_JS.read_text(encoding="utf-8")
        self.assertIn("function renderOnce()", src)
        self.assertIn("if (!REDUCED_MOTION || reducedRenderRaf) return;", src)
        self.assertRegex(src, r"texLoader\.load\(`assets/games/\$\{slug\}\.webp`,\s*\(\)\s*=>\s*\{[^}]*renderOnce\(\)")

        # Run a live Node.js harness simulating prefers-reduced-motion: reduce,
        # async TextureLoader.load callbacks, and window resize events.
        if shutil.which("node"):
            harness = r"""
const fs = require('node:fs');
const vm = require('node:vm');

let siteSrc = fs.readFileSync(process.argv[1], 'utf8');
siteSrc = siteSrc.replace(/^import \* as THREE from .*?;\s*$/m, '');

const listeners = new Map();
const rafQueue = [];
const texCallbacks = [];
let renderCalls = 0;
let lastCameraZ = null;
let lastAspect = null;

class Vec2 {
  constructor(x = 0, y = 0) { this.x = x; this.y = y; }
  set(x, y) { this.x = x; this.y = y; return this; }
}
class Vec3 {
  constructor(x = 0, y = 0, z = 0) { this.x = x; this.y = y; this.z = z; }
  set(x, y, z) { this.x = x; this.y = y; this.z = z; return this; }
}
const THREE = {
  NoColorSpace: 0,
  LinearMipmapLinearFilter: 1,
  AdditiveBlending: 2,
  WebGLRenderer: class {
    setPixelRatio() {}
    setSize() {}
    setClearColor() {}
    render(_scene, cam) {
      renderCalls += 1;
      lastCameraZ = cam.position.z;
      lastAspect = cam.aspect;
    }
  },
  Scene: class { add() {} },
  PerspectiveCamera: class {
    constructor(_fov, aspect) {
      this.aspect = aspect;
      this.position = new Vec3();
    }
    updateProjectionMatrix() {}
    lookAt() {}
  },
  ShaderMaterial: class { constructor(o) { this.uniforms = o.uniforms || {}; } },
  PlaneGeometry: class {},
  Mesh: class {
    constructor(_g, mat) {
      this.mat = mat;
      this.position = new Vec3();
      this.rotation = new Vec3();
      this.scale = new Vec3(1, 1, 1);
      this.userData = {};
    }
  },
  Group: class {
    constructor() { this.rotation = new Vec3(); }
    add() {}
  },
  TextureLoader: class {
    load(url, onLoad) {
      const tex = { url };
      texCallbacks.push(() => onLoad && onLoad(tex));
      return tex;
    }
  },
  Color: class { constructor() { this.r = 1; this.g = 1; this.b = 1; } },
  BufferGeometry: class {
    constructor() { this.attributes = {}; }
    setAttribute(k, v) { this.attributes[k] = v; }
  },
  BufferAttribute: class {
    constructor(arr) { this.arr = arr; }
    getY(i) { return this.arr[i * 3 + 1]; }
    setY(i, v) { this.arr[i * 3 + 1] = v; }
  },
  Points: class { constructor() { this.rotation = new Vec3(); } },
  Raycaster: class { setFromCamera() {} intersectObjects() { return []; } },
  Vector2: Vec2,
};

const win = {
  innerWidth: 1280,
  innerHeight: 800,
  devicePixelRatio: 1,
  matchMedia: () => ({ matches: true }),
  addEventListener: (ev, fn) => {
    if (!listeners.has(ev)) listeners.set(ev, []);
    listeners.get(ev).push(fn);
  },
};
const doc = {
  documentElement: { lang: 'en' },
  getElementById: (id) => (id === 'webgl-stage' ? { classList: { add() {}, remove() {} } } : null),
  querySelectorAll: () => [],
  addEventListener: () => {},
};
const sandbox = {
  THREE,
  window: win,
  document: doc,
  navigator: { language: 'en-US' },
  localStorage: { getItem: () => null, setItem: () => {} },
  performance: { now: () => 1000 },
  requestAnimationFrame: (cb) => { rafQueue.push(cb); return rafQueue.length; },
  setTimeout: () => 0,
  clearTimeout: () => {},
  fetch: () => Promise.reject(new Error('offline')),
  URLSearchParams,
  console,
};
win.location = { search: '' };
vm.runInNewContext(siteSrc, sandbox);

if (renderCalls !== 1) throw new Error(`Expected 1 initial render, got ${renderCalls}`);
if (texCallbacks.length !== 70) throw new Error(`Expected 70 textures, got ${texCallbacks.length}`);

// Multiple textures finishing in the same frame must debounce into a single rAF render
for (let i = 0; i < 10; i++) texCallbacks[i]();
if (rafQueue.length !== 1) throw new Error(`Expected 1 coalesced rAF, got ${rafQueue.length}`);
rafQueue.shift()();
if (renderCalls !== 2) throw new Error(`Expected renderCalls === 2 after texture batch, got ${renderCalls}`);

// Remaining textures finishing later trigger another coalesced render
for (let i = 10; i < 70; i++) texCallbacks[i]();
if (rafQueue.length !== 1) throw new Error(`Expected 1 coalesced rAF for second batch, got ${rafQueue.length}`);
rafQueue.shift()();
if (renderCalls !== 3) throw new Error(`Expected renderCalls === 3, got ${renderCalls}`);

// Window resize to narrow mobile viewport updates aspect + camera.position.z and schedules renderOnce()
win.innerWidth = 400;
win.innerHeight = 800;
for (const fn of (listeners.get('resize') || [])) fn();
if (rafQueue.length !== 1) throw new Error(`Expected resize to schedule renderOnce(), got ${rafQueue.length}`);
rafQueue.shift()();
if (renderCalls !== 4) throw new Error(`Expected renderCalls === 4 after resize, got ${renderCalls}`);
if (lastCameraZ !== 15.2) throw new Error(`Expected mobile camera.position.z=15.2, got ${lastCameraZ}`);
if (Math.abs(lastAspect - 0.5) > 1e-6) throw new Error(`Expected aspect 0.5, got ${lastAspect}`);
"""
            proc = subprocess.run(["node", "-e", harness, str(SITE_JS)], capture_output=True, text=True)
            self.assertEqual(proc.returncode, 0, f"Reduced-motion harness failed:\n{proc.stderr}\n{proc.stdout}")


class P0CiAndReleaseHardeningTests(unittest.TestCase):
    def setUp(self) -> None:
        self.build_doc = _load_yaml(BUILD_YML)
        self.pages_doc = _load_yaml(PAGES_YML)
        self.update_doc = _load_yaml(UPDATE_STORES_YML)

    def test_harmonyos_cmdtools_pinned_and_sha256_verified(self) -> None:
        ohos = self.build_doc["jobs"]["harmonyos"]
        env = ohos["env"]
        url = env["OHOS_CMDTOOLS_URL"]
        self.assertNotIn("/resolve/main/", url)
        self.assertIn(f"/resolve/{PINNED_OHOS_COMMIT}/commandline-tools-linux-x64-6.0.1.251.zip", url)
        self.assertEqual(env["OHOS_CMDTOOLS_SHA256"], PINNED_OHOS_SHA256)

        setup_step = next(s for s in ohos["steps"] if s.get("name") == "Set up HarmonyOS Command Line Tools")
        run_text = setup_step["run"]
        self.assertIn("sha256sum -c -", run_text)
        self.assertIn("${OHOS_CMDTOOLS_SHA256}", run_text)
        self.assertLess(run_text.index("sha256sum -c -"), run_text.index("unzip "))

    def test_macos_and_flatpak_wire_git_commit_and_versions(self) -> None:
        for job_name, step_name in (
            ("macos", "Build macOS engines and native app"),
            ("macos-intel", "Build macOS Intel engines and native app"),
        ):
            job = self.build_doc["jobs"][job_name]
            step = next(s for s in job["steps"] if s.get("name") == step_name)
            run_text = step["run"]
            self.assertIn('ALICEHUB_GIT_COMMIT="${GITHUB_SHA}"', run_text)
            self.assertIn('MARKETING_VERSION="${SHORT_SHA}"', run_text)
            self.assertIn('CURRENT_PROJECT_VERSION="$((100 + GITHUB_RUN_NUMBER))"', run_text)

        fp_job = self.build_doc["jobs"]["linux-flatpak"]
        fp_step = next(s for s in fp_job["steps"] if s.get("name") == "Build Flatpak")
        run_text = fp_step["run"]
        self.assertIn("printf '%s\\n' \"$GITHUB_SHA\" > linux-desktop/GIT_COMMIT", run_text)
        self.assertLess(run_text.index("linux-desktop/GIT_COMMIT"), run_text.index("flatpak-builder"))

    def test_pages_workflow_fails_fast_on_missing_wasm_release_or_engines(self) -> None:
        steps = self.pages_doc["jobs"]["deploy"]["steps"]
        stage_step = next(s for s in steps if "WebAssembly" in s.get("name", ""))
        run_text = stage_step["run"]

        self.assertIn("retry()", run_text)
        self.assertNotIn("--clobber 2>/dev/null", run_text)
        self.assertNotIn("2>/dev/null || true", run_text)
        self.assertIn("retry gh release download", run_text)
        for eng in ("xsystem4", "xsystem35", "system3"):
            self.assertIn(eng, run_text)
        self.assertIn("_site/play/engines/${eng}.wasm", run_text)
        self.assertIn("_site/play/engines/${eng}.js", run_text)

    def test_build_stores_never_passes_plaintext_keystore_passwords_on_cli(self) -> None:
        bs = _load_module("build_stores_p0_test", BUILD_STORES_PY)
        secret_store = "SUPER_SECRET_STOREPASS_123!"
        secret_key = "SUPER_SECRET_KEYPASS_456!"

        with mock.patch.object(bs.subprocess, "check_output", return_value=b"fake-der-cert") as m_co:
            fp = bs.export_keystore_fingerprint(Path("/tmp/fake.p12"), "fdroid", secret_store)
            self.assertEqual(len(fp), 64)
            args = m_co.call_args[0][0]
            kwargs = m_co.call_args[1]
            self.assertNotIn(secret_store, args)
            self.assertIn("-storepass:env", args)
            self.assertIn("ALICEHUB_FDROID_STOREPASS", args)
            self.assertEqual(kwargs["env"]["ALICEHUB_FDROID_STOREPASS"], secret_store)

        with tempfile.TemporaryDirectory() as td:
            out_jar = Path(td) / "entry.jar"
            with mock.patch.object(bs.subprocess, "run") as m_run:
                bs.make_signed_jar(
                    "entry.json",
                    b'{"ok":true}',
                    out_jar,
                    Path("/tmp/fake.p12"),
                    "fdroid",
                    secret_store,
                    secret_key,
                )
                args = m_run.call_args[0][0]
                kwargs = m_run.call_args[1]
                self.assertNotIn(secret_store, args)
                self.assertNotIn(secret_key, args)
                self.assertIn("-storepass:env", args)
                self.assertIn("ALICEHUB_FDROID_STOREPASS", args)
                self.assertIn("-keypass:env", args)
                self.assertIn("ALICEHUB_FDROID_KEYPASS", args)
                self.assertEqual(kwargs["env"]["ALICEHUB_FDROID_STOREPASS"], secret_store)
                self.assertEqual(kwargs["env"]["ALICEHUB_FDROID_KEYPASS"], secret_key)

    def test_build_stores_real_pkcs12_keytool_and_jarsigner_env_roundtrip(self) -> None:
        if not (shutil.which("keytool") and shutil.which("jarsigner") and shutil.which("javac") and shutil.which("java")):
            self.skipTest("JDK keytool/jarsigner/javac/java not available")

        bs = _load_module("build_stores_p0_e2e", BUILD_STORES_PY)
        storepass = "test-store-pass-987"
        with tempfile.TemporaryDirectory() as td:
            ks = Path(td) / "test.p12"
            jar_path = Path(td) / "entry.jar"
            env = {**bs.os.environ, "TEST_KS_PASS": storepass}
            subprocess.run(
                [
                    "keytool", "-genkeypair",
                    "-keystore", str(ks),
                    "-storetype", "PKCS12",
                    "-alias", "fdroid",
                    "-keyalg", "RSA",
                    "-keysize", "2048",
                    "-validity", "10",
                    "-dname", "CN=AliceHub Test",
                    "-storepass:env", "TEST_KS_PASS",
                    "-keypass:env", "TEST_KS_PASS",
                ],
                check=True,
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
                env=env,
            )
            fp = bs.export_keystore_fingerprint(ks, "fdroid", storepass)
            self.assertEqual(len(fp), 64)
            bs.make_signed_jar("entry.json", b'{"version":20002}', jar_path, ks, "fdroid", storepass, storepass)
            bs.verify_fdroid_jar(jar_path, "entry.json", fp)

    def test_update_stores_workflow_hardens_keystore_decode_and_cleanup(self) -> None:
        steps = self.update_doc["jobs"]["publish-stores"]["steps"]
        build_step = next(s for s in steps if s.get("name") == "Build F-Droid, SideStore, and HBAS repositories")
        run_text = build_step["run"]
        self.assertIn("set -euo pipefail", run_text)
        self.assertIn("trap 'rm -f \"${KS_PATH}\"' EXIT", run_text)
        self.assertIn("tr -d '\\r\\n'", run_text)
        self.assertIn('if [ -z "${CLEAN_KS_B64}" ]', run_text)
        self.assertIn('if [ ! -s "${KS_PATH}" ]', run_text)

        cleanup_steps = [
            s
            for s in steps
            if s.get("if") == "always()" and "fdroid-repo-keystore.p12" in s.get("run", "")
        ]
        self.assertEqual(len(cleanup_steps), 1, "Expected an if: always() keystore cleanup step in update-stores.yml")

    def test_gitignore_ignores_python_bytecode(self) -> None:
        lines = [line.strip() for line in GITIGNORE.read_text(encoding="utf-8").splitlines()]
        self.assertIn("__pycache__/", lines)
        self.assertIn("*.pyc", lines)


if __name__ == "__main__":
    unittest.main()
