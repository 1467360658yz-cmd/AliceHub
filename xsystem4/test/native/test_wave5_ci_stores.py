#!/usr/bin/env python3
"""Wave 5D regression tests for CI build caching, workflow hardening, and store sync scripts."""

from __future__ import annotations

import datetime
import email.message
import email.utils
import glob
import importlib.util
import io
import json
import re
import shutil
import subprocess
import tempfile
import textwrap
import threading
import time
import unittest
import urllib.error
from pathlib import Path
from typing import Any

try:
    import yaml as _pyyaml
except ImportError:
    _pyyaml = None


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
            proc = subprocess.run(
                ["node", "-e", script, str(path)],
                capture_output=True,
                text=True,
            )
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
    raise RuntimeError("No YAML parser available (install PyYAML or node-js-yaml)")


REPO_ROOT = Path(__file__).resolve().parents[3]
BUILD_YML = REPO_ROOT / ".github" / "workflows" / "build.yml"
UPDATE_STORES_YML = REPO_ROOT / ".github" / "workflows" / "update-stores.yml"
PAGES_YML = REPO_ROOT / ".github" / "workflows" / "pages.yml"
UPLOAD_SCRIPT = REPO_ROOT / "scripts" / "upload_stores_r2.py"
BUILD_STORES_SCRIPT = REPO_ROOT / "scripts" / "build_stores.py"


def _load_module(name: str, path: Path) -> Any:
    spec = importlib.util.spec_from_file_location(name, path)
    assert spec is not None and spec.loader is not None
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def _iter_strings(obj: Any):
    if isinstance(obj, str):
        yield obj
    elif isinstance(obj, dict):
        for k, v in obj.items():
            yield from _iter_strings(k)
            yield from _iter_strings(v)
    elif isinstance(obj, list):
        for item in obj:
            yield from _iter_strings(item)


def _find_cache_steps(job: dict[str, Any]) -> list[dict[str, Any]]:
    return [
        step
        for step in job.get("steps", [])
        if isinstance(step, dict) and str(step.get("uses", "")).startswith("actions/cache@")
    ]


class WorkflowValidationTests(unittest.TestCase):
    def setUp(self) -> None:
        self.build_text = BUILD_YML.read_text(encoding="utf-8")
        self.update_text = UPDATE_STORES_YML.read_text(encoding="utf-8")
        self.pages_text = PAGES_YML.read_text(encoding="utf-8")
        self.build_doc = _load_yaml(BUILD_YML)
        self.update_doc = _load_yaml(UPDATE_STORES_YML)
        self.pages_doc = _load_yaml(PAGES_YML)

    def test_all_workflow_yamls_valid_and_expressions_balanced(self) -> None:
        for path, text, doc in (
            (BUILD_YML, self.build_text, self.build_doc),
            (UPDATE_STORES_YML, self.update_text, self.update_doc),
            (PAGES_YML, self.pages_text, self.pages_doc),
        ):
            self.assertIsInstance(doc, dict, f"{path} did not parse as mapping")
            self.assertIn("jobs", doc, f"{path} missing jobs")
            # Every ${{ must close cleanly with }}
            opens = [m.start() for m in re.finditer(r"\$\{\{", text)]
            exprs = re.findall(r"\$\{\{(.*?)\}\}", text, flags=re.S)
            self.assertEqual(len(opens), len(exprs), f"Unbalanced ${{{{ ... }}}} in {path}")
            for expr in exprs:
                stripped = expr.strip()
                self.assertTrue(stripped, f"Empty GitHub Actions expression in {path}")
                # Check balanced single quotes inside expression
                self.assertEqual(
                    stripped.count("'") % 2,
                    0,
                    f"Unbalanced single quotes in expression in {path}: {stripped}",
                )
                # Check balanced parens inside expression
                depth = 0
                for ch in stripped:
                    if ch == "(":
                        depth += 1
                    elif ch == ")":
                        depth -= 1
                        self.assertGreaterEqual(depth, 0, f"Unbalanced parens in {path}: {stripped}")
                self.assertEqual(depth, 0, f"Unbalanced parens in {path}: {stripped}")

    def test_all_hashfiles_patterns_match_real_repo_files(self) -> None:
        exprs = re.findall(r"\$\{\{(.*?)\}\}", self.build_text, flags=re.S)
        checked = 0
        for expr in exprs:
            for m in re.finditer(r"hashFiles\(([^)]+)\)", expr):
                pats = re.findall(r"'([^']+)'", m.group(1))
                self.assertTrue(pats, f"Empty hashFiles() in {expr}")
                for pat in pats:
                    hits = glob.glob(str(REPO_ROOT / pat), recursive=True)
                    self.assertTrue(hits, f"hashFiles pattern {pat!r} matched 0 files in repo")
                    checked += 1
        self.assertGreaterEqual(checked, 15)

    def test_inline_python_blocks_in_workflows_compile(self) -> None:
        pattern = re.compile(r"python3\s+-\s+<<\s*'PY'\n(.*?)\n\s*PY\b", re.S)
        checked = 0
        for path, doc in ((BUILD_YML, self.build_doc), (UPDATE_STORES_YML, self.update_doc)):
            for s in _iter_strings(doc):
                for m in pattern.finditer(s):
                    src = textwrap.dedent(m.group(1))
                    compile(src, f"{path.name}:inline_py", "exec")
                    checked += 1
        self.assertGreaterEqual(checked, 4)

    def test_build_push_trigger_is_release_tags_only(self) -> None:
        triggers = self.build_doc["on"] if "on" in self.build_doc else self.build_doc[True]
        self.assertIsInstance(triggers, dict)
        push = triggers["push"]
        self.assertIsInstance(push, dict)
        self.assertNotIn("branches", push)
        self.assertNotIn("branches-ignore", push)
        self.assertNotIn("paths", push)
        self.assertNotIn("paths-ignore", push)
        self.assertEqual(push.get("tags"), ["[0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f]"])
        self.assertIn("pull_request", triggers)
        self.assertIn("workflow_dispatch", triggers)

    def test_build_concurrency_keeps_release_runs_independent(self) -> None:
        concurrency = self.build_doc["concurrency"]
        group = " ".join(concurrency["group"].split())
        cancel = " ".join(concurrency["cancel-in-progress"].split())
        branch_push = "github.event_name == 'push' && github.ref_type == 'branch'"
        self.assertIn("github.event_name == 'pull_request' && github.event.pull_request.number", group)
        self.assertIn(branch_push + " && github.ref || github.run_id", group)
        self.assertEqual(cancel, "${{ github.event_name == 'pull_request' || (" + branch_push + ") }}")
        self.assertIs(self.build_doc["jobs"]["release"]["concurrency"]["cancel-in-progress"], False)

    def test_linux_filter_covers_superseded_pushes(self) -> None:
        job = self.build_doc["jobs"]["changes"]
        steps = {s.get("id"): s for s in job["steps"]}
        baseline = steps["baseline"]
        self.assertEqual(baseline["if"], "github.event_name == 'push' && github.ref_type == 'branch'")
        self.assertIn('branch="$GITHUB_REF_NAME" -f event=push -f status=success', baseline["run"])
        self.assertEqual(steps["filter"]["with"]["base"], "${{ steps.baseline.outputs.sha }}")
        self.assertEqual(job["outputs"]["linux"], "${{ steps.filter.outputs.linux || 'true' }}")

        # Run the actual lookup with a local gh stub. An untrusted or missing
        # baseline must leave the filter disabled so the Linux jobs still run.
        previous = "a" * 40
        current = "b" * 40
        for reply, status in [(previous, 0), (current, 0), ("", 0), ("bad", 0), (previous, 1)]:
            with self.subTest(reply=reply, status=status), tempfile.TemporaryDirectory() as tmp:
                output = Path(tmp) / "output"
                output.touch()
                subprocess.run(
                    ["bash", "-ec", 'gh() { echo "$REPLY"; return "$STATUS"; }\n' + baseline["run"]],
                    env={"REPLY": reply, "STATUS": str(status), "GITHUB_OUTPUT": str(output),
                         "GITHUB_SHA": current, "GITHUB_REF_NAME": "main", "GITHUB_REPOSITORY": "org/repo"},
                    capture_output=True, check=True,
                )
                expected = f"sha={previous}" if reply == previous and status == 0 else ""
                self.assertEqual(output.read_text().strip(), expected)

    def test_build_yml_preserves_jobs_needs_and_artifacts(self) -> None:
        self.assertEqual(self.build_doc["name"], "Build")
        jobs = self.build_doc["jobs"]
        expected_jobs = {
            "android",
            "switch",
            "psvita",
            "ios",
            "steamdeck",
            "macos",
            "macos-intel",
            "windows",
            "changes",
            "linux-test",
            "linux-flatpak",
            "wasm",
            "harmonyos",
            "release",
            "stores",
            "site",
        }
        self.assertEqual(set(jobs.keys()), expected_jobs)
        self.assertEqual(
            jobs["release"]["needs"],
            ["android", "switch", "psvita", "ios", "harmonyos", "steamdeck", "macos", "macos-intel", "windows", "linux-test", "linux-flatpak", "wasm"],
        )
        self.assertEqual(jobs["android"]["name"], "Build Android APK")
        self.assertEqual(jobs["stores"]["needs"], "release")
        self.assertEqual(jobs["site"]["needs"], ["release", "stores"])

        artifact_names = set()
        for job in jobs.values():
            for step in job.get("steps", []):
                if str(step.get("uses", "")).startswith("actions/upload-artifact@"):
                    artifact_names.add(step["with"]["name"])
        for required in (
            "AliceHub-switch",
            "AliceHub-psvita",
            "AliceHub-ios-unsigned",
            "AliceHub-steamdeck-x86_64",
            "AliceHub-macos-arm64",
            "AliceHub-macos-x86_64",
            "AliceHub-windows-x86_64-setup",
            "linux-desktop-screenshots",
            "AliceHub-linux-x86_64",
            "AliceHub-web-wasm",
            "AliceHub-ohos-unsigned",
        ):
            self.assertIn(required, artifact_names)

    def test_ios_cache_excludes_xsystem4_and_engine_prefixes(self) -> None:
        ios_job = self.build_doc["jobs"]["ios"]
        cache_steps = _find_cache_steps(ios_job)
        self.assertEqual(len(cache_steps), 1)
        cache_with = cache_steps[0]["with"]
        key = cache_with["key"]
        path = cache_with["path"]

        self.assertNotIn("xsystem4/**", key)
        self.assertNotIn("'cmake/**'", key)
        self.assertNotIn("EnginePlatform", key)
        self.assertIn("ios/CMakeLists.txt", key)
        self.assertIn("ios/*.cmake", key)
        self.assertIn("cmake/patch-libsndfile-opus.cmake", key)
        self.assertIn("steps.toolchain.outputs.id", key)
        self.assertIn("!ios/build/iphoneos/xsystem4-prefix", path)
        self.assertIn("!ios/build/iphoneos/xsystem35-prefix", path)
        self.assertIn("!ios/build/iphoneos/system3-prefix", path)

    def test_android_gradle_and_externalproject_caches_present(self) -> None:
        android_job = self.build_doc["jobs"]["android"]
        cache_steps = _find_cache_steps(android_job)
        self.assertGreaterEqual(len(cache_steps), 2)

        gradle_cache = next(
            (s for s in cache_steps if "~/.gradle/caches" in s["with"]["path"]),
            None,
        )
        self.assertIsNotNone(gradle_cache)
        self.assertIn("~/.gradle/wrapper", gradle_cache["with"]["path"])
        self.assertIn("project/gradle/**", gradle_cache["with"]["key"])
        self.assertIn("project/**/*.gradle*", gradle_cache["with"]["key"])
        self.assertIn("project/gradle.properties", gradle_cache["with"]["key"])

        native_cache = next(
            (s for s in cache_steps if "build/arm64-v8a/*" in s["with"]["path"]),
            None,
        )
        self.assertIsNotNone(native_cache)
        self.assertIn("CMakeLists.txt", native_cache["with"]["key"])
        self.assertIn("build-shared-libs.sh", native_cache["with"]["key"])
        self.assertIn("steps.toolchain.outputs.id", native_cache["with"]["key"])
        self.assertIn("!build/arm64-v8a/xsystem4-prefix", native_cache["with"]["path"])
        self.assertIn("!build/arm64-v8a/xsystem35-prefix", native_cache["with"]["path"])
        self.assertIn("!build/arm64-v8a/system3-prefix", native_cache["with"]["path"])
        self.assertIn("!build/arm64-v8a/archive_jni-prefix", native_cache["with"]["path"])

    def test_windows_msys2_and_nuget_caches_present(self) -> None:
        win_job = self.build_doc["jobs"]["windows"]
        msys_steps = [
            s for s in win_job["steps"] if str(s.get("uses", "")).startswith("msys2/setup-msys2@")
        ]
        self.assertEqual(len(msys_steps), 1)
        self.assertIs(msys_steps[0]["with"].get("cache"), True)

        cache_steps = _find_cache_steps(win_job)
        nuget_cache = next(
            (s for s in cache_steps if "~/.nuget/packages" in s["with"]["path"]),
            None,
        )
        self.assertIsNotNone(nuget_cache)
        self.assertIn("windows/**/*.csproj", nuget_cache["with"]["key"])

    def test_switch_workspace_cache_and_parallel_build(self) -> None:
        sw_job = self.build_doc["jobs"]["switch"]
        cache_steps = _find_cache_steps(sw_job)
        self.assertEqual(len(cache_steps), 1)
        cache_path = cache_steps[0]["with"]["path"]
        for line in cache_path.splitlines():
            clean = line.strip().lstrip("!")
            if not clean:
                continue
            self.assertFalse(clean.startswith("/"), f"Switch container cache path must be workspace-relative: {line}")
            self.assertFalse(clean.startswith("~"), f"Switch container cache path must be workspace-relative: {line}")
            self.assertTrue(clean.startswith("build-switch/"), f"Unexpected switch cache path: {line}")

        build_step = next(s for s in sw_job["steps"] if s.get("name") == "Build Switch NROs")
        run_cmd = build_step["run"]
        self.assertIn("nproc", run_cmd)
        self.assertIn("--parallel", run_cmd)
        self.assertNotIn("--parallel 2", run_cmd)

    def test_flatpak_cache_has_no_github_sha_and_linux_test_uses_workspace_cache(self) -> None:
        fp_job = self.build_doc["jobs"]["linux-flatpak"]
        fp_caches = _find_cache_steps(fp_job)
        self.assertEqual(len(fp_caches), 1)
        fp_key = fp_caches[0]["with"]["key"]
        fp_restore = fp_caches[0]["with"].get("restore-keys", "")
        self.assertNotIn("github.sha", fp_key)
        self.assertIn("linux-desktop/packaging/org.alicehub.AliceHub.yml", fp_key)
        self.assertIn("flatpak-kde611-v2-", fp_key)
        self.assertIn("flatpak-kde611-v2-", fp_restore)

        lt_job = self.build_doc["jobs"]["linux-test"]
        lt_caches = _find_cache_steps(lt_job)
        self.assertEqual(len(lt_caches), 1)
        lt_path = lt_caches[0]["with"]["path"]
        self.assertIn(".cache/fb-deps", lt_path)
        self.assertIn(".cache/fb-deps-state", lt_path)
        self.assertNotIn("/tmp/", lt_path)
        for step in lt_job["steps"]:
            run_text = step.get("run", "")
            self.assertNotIn("/tmp/alicehub-fb-deps", run_text)

    def test_pillow_is_pinned_in_workflows(self) -> None:
        unpinned_re = re.compile(r"pip[\"']?\s+install\b[^\n]*\bpillow(?!==)\b")
        self.assertIsNone(unpinned_re.search(self.build_text), "Found unpinned pip install pillow in build.yml")
        self.assertIsNone(
            unpinned_re.search(self.update_text),
            "Found unpinned pip install pillow in update-stores.yml",
        )
        self.assertIn("pillow==13.0.0", self.build_text)
        self.assertIn("pillow==13.0.0", self.update_text)

    def test_pages_workflow_and_site_dispatch_matching_hardened(self) -> None:
        self.assertIs(self.pages_doc["concurrency"]["cancel-in-progress"], False)
        self.assertIn("run-name", self.pages_doc)
        self.assertIn("dispatch_id", self.pages_doc["run-name"])
        # YAML 1.1 loads `on:` as boolean True; YAML 1.2 loads it as "on"
        on_cfg = self.pages_doc.get(True) or self.pages_doc.get("on")
        self.assertIsInstance(on_cfg, dict)
        wd_inputs = on_cfg["workflow_dispatch"]["inputs"]
        self.assertIn("dispatch_id", wd_inputs)
        self.assertIs(wd_inputs["dispatch_id"]["required"], False)
        self.assertIn("release_tag", wd_inputs)
        self.assertIs(wd_inputs["release_tag"]["required"], False)
        self.assertEqual(self.pages_doc["permissions"].get("actions"), "read")
        deploy_steps = self.pages_doc["jobs"]["deploy"]["steps"]
        upload_idx = next(i for i, s in enumerate(deploy_steps) if s.get("uses") == "actions/upload-pages-artifact@v4")
        wait_idx = next(
            i for i, s in enumerate(deploy_steps)
            if "artifacts?name=github-pages" in s.get("run", "")
        )
        deploy_idx = next(i for i, s in enumerate(deploy_steps) if s.get("uses") == "actions/deploy-pages@v4")
        self.assertLess(upload_idx, wait_idx)
        self.assertLess(wait_idx, deploy_idx)

        site_steps = self.build_doc["jobs"]["site"]["steps"]
        pages_step = next(s for s in site_steps if "pages.yml" in s.get("name", ""))
        run_text = pages_step["run"]
        self.assertIn("headSha", run_text)
        self.assertIn("workflow_dispatch", run_text)
        self.assertIn("cancelled", run_text)
        self.assertIn("DISPATCH_ID", run_text)
        self.assertIn("conclusion", run_text)

    def test_update_stores_uses_parallel_workers_and_retries(self) -> None:
        steps = self.update_doc["jobs"]["publish-stores"]["steps"]
        upload_step = next(s for s in steps if "Upload" in s.get("name", ""))
        self.assertIn("--workers 4", upload_step["run"])
        verify_step = next(s for s in steps if "Verify live store endpoints" in s.get("name", ""))
        self.assertIn("transient_codes", verify_step["run"])
        self.assertIn("Retry-After", verify_step["run"])
        self.assertIn("verify_download", verify_step["run"])


class BuildStoresTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.mod = _load_module("build_stores", BUILD_STORES_SCRIPT)

    def test_kde_platform_version_updated_to_6_11(self) -> None:
        src = BUILD_STORES_SCRIPT.read_text(encoding="utf-8")
        self.assertNotIn("org.kde.Platform 6.8", src)
        self.assertIn("org.kde.Platform 6.11", src)

    def test_fetch_url_with_retry_recovers_from_503_and_429_retry_after(self) -> None:
        now_ts = 1_750_000_000.0
        future_http_date = email.utils.formatdate(now_ts + 9.0, usegmt=True)
        calls = 0
        sleeps: list[float] = []

        class _FakeResp:
            def __init__(self, payload: bytes) -> None:
                self._payload = payload

            def read(self) -> bytes:
                return self._payload

            def __enter__(self):
                return self

            def __exit__(self, *args):
                return False

        def fake_opener(req, timeout=30):
            nonlocal calls
            calls += 1
            if calls == 1:
                hdrs = email.message.Message()
                hdrs["Retry-After"] = "4"
                raise urllib.error.HTTPError(req.full_url, 429, "Too Many Requests", hdrs, io.BytesIO(b"rate limit"))
            if calls == 2:
                hdrs = email.message.Message()
                hdrs["Retry-After"] = future_http_date
                raise urllib.error.HTTPError(req.full_url, 503, "Service Unavailable", hdrs, io.BytesIO(b"busy"))
            if calls == 3:
                raise urllib.error.URLError("temporary dns blip")
            return _FakeResp(b'{"ok":true}')

        data = self.mod.fetch_url_with_retry(
            "https://store.000.moe/fdroid/repo/index-v1.json",
            retries=4,
            base_delay=2.0,
            opener=fake_opener,
            sleep_fn=sleeps.append,
            now_fn=lambda: now_ts,
        )
        self.assertEqual(data, b'{"ok":true}')
        self.assertEqual(calls, 4)
        self.assertEqual(len(sleeps), 3)
        self.assertAlmostEqual(sleeps[0], 4.0, places=3)
        self.assertAlmostEqual(sleeps[1], 9.0, places=3)
        # Attempt 3 URLError uses exponential backoff: base_delay * 2^(3-1) = 8.0
        self.assertAlmostEqual(sleeps[2], 8.0, places=3)

    def test_fetch_url_with_retry_fails_fast_on_404(self) -> None:
        calls = 0
        sleeps: list[float] = []

        def fake_opener(req, timeout=30):
            nonlocal calls
            calls += 1
            raise urllib.error.HTTPError(req.full_url, 404, "Not Found", email.message.Message(), io.BytesIO(b""))

        with self.assertRaises(urllib.error.HTTPError) as ctx:
            self.mod.fetch_url_with_retry(
                "https://store.000.moe/missing.json",
                retries=4,
                opener=fake_opener,
                sleep_fn=sleeps.append,
            )
        self.assertEqual(ctx.exception.code, 404)
        self.assertEqual(calls, 1)
        self.assertEqual(sleeps, [])

    def test_monotonic_check_uses_retry_and_rejects_downgrade(self) -> None:
        live_payload = json.dumps(
            {"packages": {"io.github.alicehub": [{"versionCode": 500, "versionName": "abc1234"}]}}
        ).encode("utf-8")

        def fake_fetcher(url: str, *, timeout: float = 30.0) -> bytes:
            return live_payload

        apk_downgrade = {"packageName": "io.github.alicehub", "versionCode": 499, "versionName": "def5678"}
        with self.assertRaises(SystemExit):
            self.mod.check_version_code_monotonic(
                apk_downgrade, "def5678", "https://store.000.moe/fdroid/repo/index-v1.json", fetcher=fake_fetcher
            )

        apk_upgrade = {"packageName": "io.github.alicehub", "versionCode": 501, "versionName": "def5678"}
        self.mod.check_version_code_monotonic(
            apk_upgrade, "def5678", "https://store.000.moe/fdroid/repo/index-v1.json", fetcher=fake_fetcher
        )


class UploadStoresR2Tests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.mod = _load_module("upload_stores_r2", UPLOAD_SCRIPT)

    def _populate_store(self, root: Path) -> None:
        files = {
            "fdroid/repo/AliceHub.apk": b"apk-bytes",
            "fdroid/repo/icons/repo-icon.png": b"png-bytes",
            "fdroid/repo/index-v2.json": b'{"v":2}',
            "fdroid/repo/entry.json": b'{"entry":true}',
            "fdroid/repo/entry.jar": b"jar-entry",
            "fdroid/repo/index-v1.jar": b"jar-v1",
            "altstore/AliceHub.ipa": b"ipa-bytes",
            "altstore/source.json": b'{"apps":[]}',
            "hbas/zips/alicehub.zip": b"zip-bytes",
            "hbas/packages/alicehub/AliceHub.nro": b"nro-bytes",
            "hbas/packages/alicehub/AliceHub.nro.sig": b"sig-bytes",
            "hbas/packages/alicehub/manifest.install": b"U: switch/AliceHub.nro\n",
            "hbas/repo.json": b'{"packages":[]}',
            "index.html": b"<html></html>",
            "build-summary.json": b'{"summary":true}',
        }
        for rel, content in files.items():
            p = root / rel
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_bytes(content)

    def test_payloads_upload_concurrently_strictly_before_sequential_indexes(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            self._populate_store(root)

            lock = threading.Lock()
            events: list[tuple[str, str]] = []
            payload_threads: set[int] = set()
            active_payloads = 0
            max_active_payloads = 0
            active_indexes = 0
            max_active_indexes = 0
            barrier = threading.Barrier(2, timeout=5.0)
            barrier_crossed = False

            def mock_uploader(account_id, bucket, key, file_path, headers, retries):
                nonlocal active_payloads, max_active_payloads, active_indexes, max_active_indexes, barrier_crossed
                is_idx = self.mod.is_index_file(file_path)
                if not is_idx:
                    with lock:
                        active_payloads += 1
                        max_active_payloads = max(max_active_payloads, active_payloads)
                        payload_threads.add(threading.get_ident())
                        events.append(("start_payload", key))
                        need_barrier = not barrier_crossed
                    if need_barrier:
                        try:
                            barrier.wait()
                            with lock:
                                barrier_crossed = True
                        except threading.BrokenBarrierError:
                            pass
                    time.sleep(0.01)
                    with lock:
                        events.append(("end_payload", key))
                        active_payloads -= 1
                else:
                    with lock:
                        active_indexes += 1
                        max_active_indexes = max(max_active_indexes, active_indexes)
                        events.append(("start_index", key))
                    time.sleep(0.005)
                    with lock:
                        events.append(("end_index", key))
                        active_indexes -= 1

            uploaded = self.mod.upload_directory(
                root,
                "acct-1",
                "alicehub-store",
                {"Authorization": "Bearer secret-token"},
                skip_summary=True,
                workers=4,
                uploader=mock_uploader,
            )
            # 15 total files minus build-summary.json = 14
            self.assertEqual(uploaded, 14)
            self.assertGreaterEqual(max_active_payloads, 2, "Payloads should upload concurrently across threads")
            self.assertGreaterEqual(len(payload_threads), 2, "Expected multiple worker threads for payloads")
            self.assertEqual(max_active_indexes, 1, "Index/manifest uploads must be strictly sequential")

            last_payload_end = max(i for i, (ev, _) in enumerate(events) if ev == "end_payload")
            first_index_start = min(i for i, (ev, _) in enumerate(events) if ev == "start_index")
            self.assertLess(
                last_payload_end,
                first_index_start,
                "Every payload must finish before any index/manifest upload starts",
            )

            uploaded_keys = [key for ev, key in events if ev in ("end_payload", "end_index")]
            self.assertNotIn("build-summary.json", uploaded_keys)
            index_order = [key for ev, key in events if ev == "end_index"]
            self.assertLess(index_order.index("fdroid/repo/index-v2.json"), index_order.index("fdroid/repo/entry.json"))
            self.assertLess(index_order.index("fdroid/repo/index-v2.json"), index_order.index("fdroid/repo/entry.jar"))
            self.assertEqual(index_order[-1], "index.html")

    def test_payload_failure_aborts_before_touching_any_index(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            self._populate_store(root)

            lock = threading.Lock()
            touched_indexes: list[str] = []

            def failing_uploader(account_id, bucket, key, file_path, headers, retries):
                if self.mod.is_index_file(file_path):
                    with lock:
                        touched_indexes.append(key)
                    return
                if key.endswith(".ipa"):
                    raise RuntimeError("simulated R2 503 outage")
                time.sleep(0.01)

            with self.assertRaisesRegex(RuntimeError, "simulated R2 503 outage"):
                self.mod.upload_directory(
                    root,
                    "acct-1",
                    "alicehub-store",
                    {"Authorization": "Bearer secret-token"},
                    skip_summary=True,
                    workers=4,
                    uploader=failing_uploader,
                )
            self.assertEqual(
                touched_indexes,
                [],
                f"No index/manifest should be uploaded after a payload failure, got: {touched_indexes}",
            )

    def test_workers_one_runs_sequentially_on_calling_thread(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            self._populate_store(root)
            main_tid = threading.get_ident()
            seen_tids: set[int] = set()
            order: list[str] = []

            def seq_uploader(account_id, bucket, key, file_path, headers, retries):
                seen_tids.add(threading.get_ident())
                order.append(key)

            uploaded = self.mod.upload_directory(
                root,
                "acct-1",
                "alicehub-store",
                {"Authorization": "Bearer token"},
                skip_summary=True,
                workers=1,
                uploader=seq_uploader,
            )
            self.assertEqual(uploaded, 14)
            self.assertEqual(seen_tids, {main_tid})
            # All non-index files appear before all index files
            idx_flags = [self.mod.is_index_file(root / k) for k in order]
            self.assertEqual(idx_flags, sorted(idx_flags))

    def test_parse_retry_after_delta_and_http_date(self) -> None:
        now_ts = 1_750_000_000.0
        self.assertEqual(self.mod.parse_retry_after("7", now=now_ts), 7.0)
        self.assertEqual(self.mod.parse_retry_after(" 2.5 ", now=now_ts), 2.5)
        self.assertEqual(self.mod.parse_retry_after("0", now=now_ts), 0.0)
        self.assertEqual(self.mod.parse_retry_after("-3", now=now_ts), 0.0)
        self.assertEqual(self.mod.parse_retry_after("99999", now=now_ts, max_delay=120.0), 120.0)
        self.assertIsNone(self.mod.parse_retry_after("nan", now=now_ts))
        self.assertIsNone(self.mod.parse_retry_after("inf", now=now_ts))
        self.assertIsNone(self.mod.parse_retry_after("not-a-date", now=now_ts))

        future_date = email.utils.formatdate(now_ts + 15.0, usegmt=True)
        self.assertAlmostEqual(self.mod.parse_retry_after(future_date, now=now_ts), 15.0, places=3)

        past_date = email.utils.formatdate(now_ts - 60.0, usegmt=True)
        self.assertEqual(self.mod.parse_retry_after(past_date, now=now_ts), 0.0)

        far_future_date = email.utils.formatdate(now_ts + 3600.0, usegmt=True)
        self.assertEqual(self.mod.parse_retry_after(far_future_date, now=now_ts, max_delay=90.0), 90.0)

    def test_upload_object_honors_retry_after_on_429_and_503_and_never_leaks_creds(self) -> None:
        now_ts = 1_750_000_000.0
        http_date_12s = email.utils.formatdate(now_ts + 12.0, usegmt=True)
        secret_token = "SUPER_SECRET_CF_TOKEN_987654"

        with tempfile.TemporaryDirectory() as td:
            fpath = Path(td) / "AliceHub.apk"
            fpath.write_bytes(b"hello-apk")

            responses = [
                (429, {"Retry-After": "5"}, b'{"success":false,"errors":[{"message":"rate limited"}]}'),
                (503, {"Retry-After": http_date_12s}, b"temporarily unavailable"),
                (200, {}, b'{"success":true}'),
            ]
            attempts = 0
            sleeps: list[float] = []

            class _FakeResponse:
                def __init__(self, status: int, hdrs: dict[str, str], body: bytes) -> None:
                    self.status = status
                    self._hdrs = {k.lower(): v for k, v in hdrs.items()}
                    self._body = body

                def getheader(self, name: str, default=None):
                    return self._hdrs.get(name.lower(), default)

                def read(self) -> bytes:
                    return self._body

            class _FakeConn:
                def __init__(self, host: str, timeout: int = 300) -> None:
                    self.closed = False

                def putrequest(self, method: str, path: str) -> None:
                    pass

                def putheader(self, k: str, v: str) -> None:
                    pass

                def endheaders(self) -> None:
                    pass

                def send(self, chunk: bytes) -> None:
                    pass

                def getresponse(self):
                    nonlocal attempts
                    status, hdrs, body = responses[attempts]
                    attempts += 1
                    return _FakeResponse(status, hdrs, body)

                def close(self) -> None:
                    self.closed = True

            self.mod.upload_object(
                "acct-1",
                "alicehub-store",
                "fdroid/repo/AliceHub.apk",
                fpath,
                {"Authorization": f"Bearer {secret_token}"},
                retries=4,
                connection_factory=_FakeConn,
                sleep_fn=sleeps.append,
                now_fn=lambda: now_ts,
                jitter_fn=lambda a, b: 0.0,
            )
            self.assertEqual(attempts, 3)
            self.assertEqual(len(sleeps), 2)
            self.assertAlmostEqual(sleeps[0], 5.0, places=3)
            self.assertAlmostEqual(sleeps[1], 12.0, places=3)

            # Non-retryable 403 fails immediately without sleeping and without leaking token
            responses = [(403, {}, b'{"success":false,"errors":[{"message":"forbidden"}]}')]
            attempts = 0
            sleeps.clear()
            with self.assertRaises(RuntimeError) as ctx:
                self.mod.upload_object(
                    "acct-1",
                    "alicehub-store",
                    "fdroid/repo/AliceHub.apk",
                    fpath,
                    {"Authorization": f"Bearer {secret_token}"},
                    retries=4,
                    connection_factory=_FakeConn,
                    sleep_fn=sleeps.append,
                    now_fn=lambda: now_ts,
                )
            self.assertEqual(attempts, 1)
            self.assertEqual(sleeps, [])
            self.assertNotIn(secret_token, str(ctx.exception))

    def test_prune_old_runs_after_uploads_and_preserves_unmanaged_and_untouched_prefixes(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            self._populate_store(root)
            events: list[tuple[str, str]] = []

            remote_by_prefix = {
                "altstore/": [
                    "altstore/AliceHub.ipa",
                    "altstore/AliceHub-old1111-ios-unsigned.ipa",
                    "altstore/source.json",
                ],
                "fdroid/repo/": [
                    "fdroid/repo/AliceHub.apk",
                    "fdroid/repo/AliceHub-old1111-arm64-v8a.apk",
                    "fdroid/repo/icons/repo-icon.png",
                    "fdroid/repo/entry.jar",
                    "fdroid/repo/entry.json",
                    "fdroid/repo/index-v1.jar",
                    "fdroid/repo/index-v2.json",
                ],
                "hbas/": [
                    "hbas/packages/alicehub/AliceHub.nro",
                    "hbas/packages/alicehub/AliceHub.nro.sig",
                    "hbas/packages/alicehub/manifest.install",
                    "hbas/repo.json",
                    "hbas/zips/alicehub.zip",
                    "hbas/zips/alicehub-old.zip",
                ],
                "linux/": [
                    "linux/AliceHub-old1111-x86_64.AppImage",
                ],
                "allcgsaves/": [
                    "allcgsaves/rance10.zip",
                ],
            }
            listed_prefixes: list[str] = []
            deleted_keys: list[str] = []

            def fake_uploader(account_id, bucket, key, file_path, headers, retries):
                events.append(("upload", key))

            def fake_lister(account_id, bucket, prefix, headers, retries):
                listed_prefixes.append(prefix)
                events.append(("list", prefix))
                return list(remote_by_prefix.get(prefix, []))

            def fake_deleter(account_id, bucket, key, headers, retries):
                deleted_keys.append(key)
                events.append(("delete", key))

            uploaded = self.mod.upload_directory(
                root,
                "acct-1",
                "alicehub-store",
                {"Authorization": "Bearer token"},
                skip_summary=True,
                prune_old=True,
                workers=1,
                uploader=fake_uploader,
                lister=fake_lister,
                deleter=fake_deleter,
            )
            self.assertEqual(uploaded, 14)
            # Only prefixes present in staged directory are listed (linux/ and allcgsaves/ untouched)
            self.assertEqual(listed_prefixes, ["altstore/", "fdroid/repo/", "hbas/"])
            self.assertEqual(
                deleted_keys,
                [
                    "altstore/AliceHub-old1111-ios-unsigned.ipa",
                    "fdroid/repo/AliceHub-old1111-arm64-v8a.apk",
                    "hbas/zips/alicehub-old.zip",
                ],
            )
            # Every list/delete happened strictly after the final upload (index.html)
            last_upload_idx = max(i for i, (op, _) in enumerate(events) if op == "upload")
            first_list_idx = min(i for i, (op, _) in enumerate(events) if op == "list")
            first_del_idx = min(i for i, (op, _) in enumerate(events) if op == "delete")
            self.assertLess(last_upload_idx, first_list_idx)
            self.assertLess(first_list_idx, first_del_idx)

    def test_prune_skipped_if_upload_fails(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            self._populate_store(root)
            pruned_called = []

            def failing_uploader(account_id, bucket, key, file_path, headers, retries):
                if key == "index.html":
                    raise RuntimeError("simulated index upload error")

            def fake_lister(*args, **kwargs):
                pruned_called.append("list")
                return []

            def fake_deleter(*args, **kwargs):
                pruned_called.append("delete")

            with self.assertRaisesRegex(RuntimeError, "simulated index upload error"):
                self.mod.upload_directory(
                    root,
                    "acct-1",
                    "alicehub-store",
                    {"Authorization": "Bearer token"},
                    skip_summary=True,
                    prune_old=True,
                    workers=1,
                    uploader=failing_uploader,
                    lister=fake_lister,
                    deleter=fake_deleter,
                )
            self.assertEqual(pruned_called, [])

    def test_list_and_delete_object_pagination_retry_and_404(self) -> None:
        now_ts = 1_750_000_000.0
        secret_token = "SUPER_SECRET_CF_TOKEN_DELETE_TEST"
        sleeps: list[float] = []
        requests_log: list[tuple[str, str]] = []

        list_responses = [
            (429, {"Retry-After": "3"}, b'{"success":false}'),
            (
                200,
                {},
                json.dumps(
                    {
                        "success": True,
                        "result": [{"key": "windows/old1.exe"}],
                        "result_info": {"is_truncated": True, "cursor": "cur-1"},
                    }
                ).encode(),
            ),
            (
                200,
                {},
                json.dumps(
                    {
                        "success": True,
                        "result": [{"key": "windows/new.exe"}],
                        "result_info": {"is_truncated": False},
                    }
                ).encode(),
            ),
        ]
        del_responses = [
            (503, {"Retry-After": "2"}, b"busy"),
            (404, {}, b'{"success":false}'),
            (403, {}, b'{"success":false,"errors":[{"message":"forbidden"}]}'),
        ]

        class _FakeResp:
            def __init__(self, status: int, hdrs: dict[str, str], body: bytes) -> None:
                self.status = status
                self._hdrs = {k.lower(): v for k, v in hdrs.items()}
                self._body = body

            def getheader(self, name: str, default=None):
                return self._hdrs.get(name.lower(), default)

            def read(self) -> bytes:
                return self._body

        class _FakeConn:
            def __init__(self, host: str, timeout: int = 60) -> None:
                self._queue = None

            def request(self, method: str, path: str, headers=None) -> None:
                requests_log.append((method, path))
                self._queue = list_responses if method == "GET" else del_responses

            def getresponse(self):
                status, hdrs, body = self._queue.pop(0)
                return _FakeResp(status, hdrs, body)

            def close(self) -> None:
                pass

        keys = self.mod.list_objects(
            "acct-1",
            "alicehub-store",
            "windows/",
            {"Authorization": f"Bearer {secret_token}"},
            retries=3,
            connection_factory=_FakeConn,
            sleep_fn=sleeps.append,
            now_fn=lambda: now_ts,
            jitter_fn=lambda a, b: 0.0,
        )
        self.assertEqual(keys, ["windows/old1.exe", "windows/new.exe"])
        self.assertEqual(sleeps, [3.0])
        self.assertTrue(any("cursor=cur-1" in p for m, p in requests_log if m == "GET"))

        sleeps.clear()
        self.mod.delete_object(
            "acct-1",
            "alicehub-store",
            "windows/old1.exe",
            {"Authorization": f"Bearer {secret_token}"},
            retries=3,
            connection_factory=_FakeConn,
            sleep_fn=sleeps.append,
            now_fn=lambda: now_ts,
            jitter_fn=lambda a, b: 0.0,
        )
        self.assertEqual(sleeps, [2.0])

        sleeps.clear()
        with self.assertRaises(RuntimeError) as ctx:
            self.mod.delete_object(
                "acct-1",
                "alicehub-store",
                "windows/old2.exe",
                {"Authorization": f"Bearer {secret_token}"},
                retries=3,
                connection_factory=_FakeConn,
                sleep_fn=sleeps.append,
                now_fn=lambda: now_ts,
            )
        self.assertEqual(sleeps, [])
        self.assertNotIn(secret_token, str(ctx.exception))

    def test_update_stores_workflow_enables_prune_old(self) -> None:
        doc = _load_yaml(UPDATE_STORES_YML)
        steps = doc["jobs"]["publish-stores"]["steps"]
        upload_step = next(s for s in steps if s.get("name") == "Upload self-hosted stores to Cloudflare R2")
        self.assertIn("--prune-old", upload_step["run"])


if __name__ == "__main__":
    unittest.main()
