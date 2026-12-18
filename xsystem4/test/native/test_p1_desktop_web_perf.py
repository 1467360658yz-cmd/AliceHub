#!/usr/bin/env python3
"""Comprehensive regression & behavioral tests for Batch 3 P1 optimizations:
Windows WinUI 3, Linux KDE Desktop, Web/WASM, and Website / GitHub Pages.
"""

from __future__ import annotations

import json
import os
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path
from typing import Any

try:
    import yaml as _pyyaml
except ImportError:
    _pyyaml = None


REPO_ROOT = Path(__file__).resolve().parents[3]


def _find_dotnet() -> str | None:
    for candidate in (shutil.which("dotnet"), "/root/.dotnet/dotnet"):
        if candidate and Path(candidate).is_file():
            return candidate
    return None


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


class WindowsP1RobustnessTests(unittest.TestCase):
    def test_webdav_integration_implements_idisposable_and_app_disposes_on_shutdown(self) -> None:
        integ = (REPO_ROOT / "windows/AliceHub.WinUI/WebDavCoordinator.Integration.cs").read_text(encoding="utf-8")
        coord = (REPO_ROOT / "windows/AliceHub.WinUI/WebDavCoordinator.cs").read_text(encoding="utf-8")
        app_cs = (REPO_ROOT / "windows/AliceHub.WinUI/App.xaml.cs").read_text(encoding="utf-8")

        self.assertIn("class SharedWebDavIntegration : IWebDavIntegration, IDisposable", integ)
        self.assertIn("public void Dispose()", integ)
        self.assertIn("tracker.StateChanged -= OnTrackerStateChanged;", integ)
        self.assertIn("GameExited = null;", integ)
        self.assertIn("(integration as IDisposable)?.Dispose();", coord)
        self.assertIn("WebDav?.Dispose();", app_cs)
        self.assertIn("RuntimeSessionManager.Shared.SessionEnded -= app.OnRuntimeSessionEnded;", app_cs)

    def test_dpapi_and_password_vault_reads_fail_gracefully(self) -> None:
        coord = (REPO_ROOT / "windows/AliceHub.WinUI/WebDavCoordinator.cs").read_text(encoding="utf-8")
        tr_ui = (REPO_ROOT / "windows/AliceHub.WinUI/TranslationUi.cs").read_text(encoding="utf-8")

        unprotect_idx = coord.index("private static async Task<string> UnprotectAsync")
        save_idx = coord.index("public async Task SaveAsync", unprotect_idx)
        unprotect_body = coord[unprotect_idx:save_idx]
        self.assertIn("try", unprotect_body)
        self.assertIn("catch (CryptographicException)", unprotect_body)
        self.assertIn("catch (Exception)", unprotect_body)
        self.assertIn('return "";', unprotect_body)

        read_cred_idx = tr_ui.index("private static PasswordCredential? ReadCredential")
        save_key_idx = tr_ui.index("private static void SaveKey", read_cred_idx)
        vault_read_block = tr_ui[read_cred_idx:save_key_idx]
        self.assertIn("catch (CryptographicException)", vault_read_block)
        self.assertIn("catch (Exception)", vault_read_block)
        self.assertIn("return null;", vault_read_block)
        self.assertIn('return "";', vault_read_block)

    def test_runtime_control_client_uses_async_task_delay_without_thread_sleep(self) -> None:
        rcc = (REPO_ROOT / "windows/AliceHub.Core/RuntimeControlClient.cs").read_text(encoding="utf-8")
        self.assertNotIn("Thread.Sleep", rcc)
        self.assertIn("WriteFileAtomicAsync", rcc)
        self.assertIn("await Task.Delay(", rcc)
        self.assertIn("ct.ThrowIfCancellationRequested();", rcc)

    def test_windows_translation_pipe_timeout_300ms_and_compiles_posix_probe(self) -> None:
        hdr = (REPO_ROOT / "cmake/windows/game_translation.h").read_text(encoding="utf-8")
        self.assertIn("#define ALICEHUB_TRANSLATION_PIPE_TIMEOUT_MS 300", hdr)
        self.assertIn("WaitNamedPipeA(path, ALICEHUB_TRANSLATION_PIPE_TIMEOUT_MS)", hdr)
        self.assertIn("WaitForSingleObject(io.hEvent, ALICEHUB_TRANSLATION_PIPE_TIMEOUT_MS)", hdr)
        self.assertIn("start + ALICEHUB_TRANSLATION_PIPE_TIMEOUT_MS", hdr)
        self.assertNotIn("WaitForSingleObject(io.hEvent, 20)", hdr)

        gcc = shutil.which("gcc") or shutil.which("cc")
        if gcc:
            with tempfile.TemporaryDirectory(prefix="alicehub-p1-tr-probe-") as tmp:
                out_bin = Path(tmp) / "translation_probe"
                proc = subprocess.run(
                    [
                        gcc,
                        "-Wall",
                        "-Wextra",
                        "-Werror",
                        f"-I{REPO_ROOT / 'cmake/windows'}",
                        str(REPO_ROOT / "linux-desktop/tests/translation_probe.c"),
                        "-o",
                        str(out_bin),
                    ],
                    capture_output=True,
                    text=True,
                    check=False,
                )
                self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)

    def test_single_instance_mutex_matches_inno_setup_appmutex(self) -> None:
        program_cs = (REPO_ROOT / "windows/AliceHub.WinUI/Program.cs").read_text(encoding="utf-8")
        app_cs = (REPO_ROOT / "windows/AliceHub.WinUI/App.xaml.cs").read_text(encoding="utf-8")
        iss = (REPO_ROOT / "cmake/windows/setup.iss").read_text(encoding="utf-8")

        m_prog = re.search(r'SingleInstanceMutexName\s*=\s*@"Local\\([^"]+)"', program_cs)
        self.assertIsNotNone(m_prog)
        m_iss = re.search(r"^AppMutex=(.+)$", iss, re.M)
        self.assertIsNotNone(m_iss)
        assert m_prog is not None and m_iss is not None
        self.assertEqual(m_prog.group(1), "AliceHub_SingleInstance_Mutex")
        self.assertEqual(m_iss.group(1).strip(), m_prog.group(1))
        self.assertIn("AbandonedMutexException", program_cs)
        self.assertIn("ReleaseSingleInstanceMutex()", program_cs)
        self.assertIn("Program.ReleaseSingleInstanceMutex();", app_cs)
        self.assertIn("TryFocusExistingInstance()", program_cs)

    def test_dotnet_core_and_runtime_control_tests_pass(self) -> None:
        dotnet = _find_dotnet()
        if not dotnet:
            self.skipTest("dotnet SDK not available")
        nuget_cache = Path("/root/.nuget/packages")
        if not nuget_cache.is_dir():
            self.skipTest("offline NuGet package cache not present")

        csproj = REPO_ROOT / "windows/AliceHub.Tests/AliceHub.Tests.csproj"
        with tempfile.TemporaryDirectory(prefix="alicehub-p1-dotnet-") as tmp:
            obj_dir = str(Path(tmp) / "obj") + "/"
            bin_dir = str(Path(tmp) / "bin") + "/"
            restore = subprocess.run(
                [
                    dotnet,
                    "restore",
                    str(csproj),
                    "--source",
                    str(nuget_cache),
                    f"-p:BaseIntermediateOutputPath={obj_dir}",
                    f"-p:BaseOutputPath={bin_dir}",
                ],
                capture_output=True,
                text=True,
                check=False,
            )
            self.assertEqual(restore.returncode, 0, restore.stdout + restore.stderr)

            build = subprocess.run(
                [
                    dotnet,
                    "build",
                    str(csproj),
                    "--no-restore",
                    f"-p:BaseIntermediateOutputPath={obj_dir}",
                    f"-p:BaseOutputPath={bin_dir}",
                ],
                capture_output=True,
                text=True,
                check=False,
            )
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            self.assertIn("0 Warning(s)", build.stdout)
            self.assertIn("0 Error(s)", build.stdout)

            env = os.environ.copy()
            env["DOTNET_ROLL_FORWARD"] = "Major"
            dll = Path(tmp) / "bin/Debug/net8.0/AliceHub.Tests.dll"
            run = subprocess.run(
                [dotnet, "exec", str(dll), "--portable-checks"],
                capture_output=True,
                text=True,
                env=env,
                check=False,
            )
            self.assertEqual(run.returncode, 0, f"--portable-checks failed:\n{run.stdout}\n{run.stderr}")


class LinuxKdeP1PerfAndSandboxTests(unittest.TestCase):
    def test_perf_overlay_qml_avoids_repeater_filter_churn(self) -> None:
        qml = (REPO_ROOT / "linux-desktop/qml/components/PerfOverlayWindow.qml").read_text(encoding="utf-8")
        self.assertNotIn(".filter(", qml)
        self.assertRegex(qml, r"Repeater\s*\{\s*model:\s*Launcher\.sessions")
        self.assertIn("readonly property bool hasPerf:", qml)
        self.assertIn("visible: hasPerf", qml)
        self.assertIn("hasPerf ? modelData.perf.fps.toFixed(1)", qml)

    def test_secretstore_caching_async_mutations_and_timeout_safety_cpp23(self) -> None:
        gxx = shutil.which("g++")
        self.assertIsNotNone(gxx, "g++ is required to compile SecretStore behavioral harness")
        assert gxx is not None

        with tempfile.TemporaryDirectory(prefix="alicehub-p1-secretstore-") as tmp:
            inc = Path(tmp) / "mock_inc"
            (inc / "qt6keychain").mkdir(parents=True)

            # Minimal faithful mock of Qt6 + Qt6Keychain headers to exercise REAL secretstore.cpp
            (inc / "QString").write_text(
                """#pragma once
#include <string>
#include <functional>

class QString {
public:
    QString() = default;
    QString(const char *s) : m_s(s ? s : "") {}
    QString(std::string s) : m_s(std::move(s)) {}
    bool isEmpty() const { return m_s.empty(); }
    void clear() { m_s.clear(); }
    const std::string &stdstr() const { return m_s; }
    bool operator==(const QString &o) const { return m_s == o.m_s; }
    bool operator!=(const QString &o) const { return m_s != o.m_s; }
private:
    std::string m_s;
};

inline QString QStringLiteral(const char *s) { return QString(s); }
namespace std {
template<> struct hash<QString> {
    size_t operator()(const QString &s) const noexcept { return std::hash<std::string>{}(s.stdstr()); }
};
}
""",
                encoding="utf-8",
            )
            (inc / "QHash").write_text(
                """#pragma once
#include <QString>
#include <unordered_map>

template<typename K, typename V>
class QHash {
public:
    bool contains(const K &k) const { return m.find(k) != m.end(); }
    V value(const K &k) const { auto it = m.find(k); return it == m.end() ? V{} : it->second; }
    void insert(const K &k, const V &v) { m[k] = v; }
    void remove(const K &k) { m.erase(k); }
private:
    std::unordered_map<K, V> m;
};
""",
                encoding="utf-8",
            )
            (inc / "QSet").write_text(
                """#pragma once
#include <unordered_set>

template<typename T>
class QSet {
public:
    bool contains(const T &v) const { return s.find(v) != s.end(); }
    void insert(const T &v) { s.insert(v); }
    void remove(const T &v) { s.erase(v); }
private:
    std::unordered_set<T> s;
};
""",
                encoding="utf-8",
            )
            (inc / "QList").write_text(
                """#pragma once
#include <vector>

template<typename T>
class QList {
public:
    bool isEmpty() const { return v.empty(); }
    int size() const { return int(v.size()); }
    const T &at(int i) const { return v[size_t(i)]; }
    void append(T item) { v.push_back(std::move(item)); }
    void removeAt(int i) { v.erase(v.begin() + i); }
    T takeFirst() { T out = std::move(v.front()); v.erase(v.begin()); return out; }
private:
    std::vector<T> v;
};
""",
                encoding="utf-8",
            )
            (inc / "QObject").write_text(
                """#pragma once
#include <QString>
#include <cstdlib>
#include <functional>
#include <memory>

#define Q_OBJECT
#define Q_PROPERTY(...)
#define signals public
#define emit

inline bool qEnvironmentVariableIsEmpty(const char *name) {
    const char *v = std::getenv(name);
    return !v || !*v;
}

struct WeakFlag { bool alive = true; };

class QObject {
public:
    explicit QObject(QObject * = nullptr) : m_weak(std::make_shared<WeakFlag>()) {}
    virtual ~QObject() { m_weak->alive = false; }
    static QString tr(const char *s) { return QString(s); }
    std::shared_ptr<WeakFlag> weakFlag() const { return m_weak; }

    template<typename Sender, typename Signal, typename Receiver, typename Slot>
    static void connect(Sender *sender, Signal sig, Receiver *recv, Slot slot) {
        sender->bind(sig, recv, slot);
    }

private:
    std::shared_ptr<WeakFlag> m_weak;
};
""",
                encoding="utf-8",
            )
            (inc / "QPointer").write_text(
                """#pragma once
#include <QObject>

template<typename T>
class QPointer {
public:
    QPointer() = default;
    explicit QPointer(T *p) : m_ptr(p), m_flag(p ? p->weakFlag() : nullptr) {}
    explicit operator bool() const { return m_ptr && m_flag && m_flag->alive; }
    T *operator->() const { return m_ptr; }
private:
    T *m_ptr = nullptr;
    std::shared_ptr<WeakFlag> m_flag;
};
""",
                encoding="utf-8",
            )
            (inc / "QEventLoop").write_text(
                """#pragma once
#include <QObject>
#include <functional>

inline int g_eventLoopExecCount = 0;
inline int g_lastEventLoopFlags = 0;
inline std::function<void()> g_onEventLoopExec;

class QEventLoop : public QObject {
public:
    enum ProcessEventsFlag { AllEvents = 0, ExcludeUserInputEvents = 1 };
    bool isRunning() const { return m_running; }
    void quit() { m_running = false; }
    int exec(int flags = AllEvents) {
        ++g_eventLoopExecCount;
        g_lastEventLoopFlags = flags;
        m_running = true;
        if (g_onEventLoopExec) g_onEventLoopExec();
        m_running = false;
        return 0;
    }
private:
    bool m_running = false;
};
""",
                encoding="utf-8",
            )
            (inc / "QTimer").write_text(
                """#pragma once
#include <QObject>
#include <functional>

class QTimer : public QObject {
public:
    void setSingleShot(bool) {}
    void start(int ms) { m_active = true; m_ms = ms; s_lastMs = ms; s_lastTimer = this; }
    void stop() { m_active = false; }
    void timeout() {}
    void fireTimeout() { if (m_active && m_cb) m_cb(); }
    void bind(void (QTimer::*)(), QObject *, std::function<void()> cb) { m_cb = std::move(cb); }
    static inline QTimer *s_lastTimer = nullptr;
    static inline int s_lastMs = 0;
    int m_ms = 0;
    bool m_active = false;
private:
    std::function<void()> m_cb;
};
""",
                encoding="utf-8",
            )
            (inc / "qt6keychain" / "keychain.h").write_text(
                """#pragma once
#include <QObject>
#include <QString>
#include <functional>
#include <vector>

namespace QKeychain {
enum Error { NoError = 0, EntryNotFound = 1, OtherError = 2 };

class Job : public QObject {
public:
    explicit Job(const QString &service) : m_service(service) {}
    void setAutoDelete(bool ad) { m_autoDelete = ad; }
    void setKey(const QString &k) { m_key = k; }
    QString key() const { return m_key; }
    Error error() const { return m_err; }
    QString errorString() const { return m_errStr; }
    void finished(Job *) {}
    void bind(void (Job::*)(Job *), QObject *, std::function<void(Job *)> cb) { m_cb = std::move(cb); }
    virtual void start() = 0;
    void complete(Error e, const QString &errStr = QString()) {
        m_err = e;
        m_errStr = errStr;
        if (m_cb) m_cb(this);
        if (m_autoDelete) delete this;
    }
protected:
    QString m_service, m_key, m_errStr;
    Error m_err = NoError;
    bool m_autoDelete = true;
    std::function<void(Job *)> m_cb;
};

class ReadPasswordJob : public Job {
public:
    using Job::Job;
    QString textData() const { return m_text; }
    void setTextData(const QString &t) { m_text = t; }
    void start() override {
        ++s_started;
        s_pending.push_back(this);
        if (s_autoComplete) s_autoComplete(this);
    }
    static inline int s_started = 0;
    static inline std::vector<ReadPasswordJob *> s_pending;
    static inline std::function<void(ReadPasswordJob *)> s_autoComplete;
private:
    QString m_text;
};

class WritePasswordJob : public Job {
public:
    using Job::Job;
    void setTextData(const QString &t) { m_text = t; }
    QString textData() const { return m_text; }
    void start() override {
        ++s_started;
        s_pending.push_back(this);
    }
    static inline int s_started = 0;
    static inline std::vector<WritePasswordJob *> s_pending;
private:
    QString m_text;
};

class DeletePasswordJob : public Job {
public:
    using Job::Job;
    void start() override {
        ++s_started;
        s_pending.push_back(this);
    }
    static inline int s_started = 0;
    static inline std::vector<DeletePasswordJob *> s_pending;
};
} // namespace QKeychain
""",
                encoding="utf-8",
            )

            harness = Path(tmp) / "test_secretstore.cpp"
            harness.write_text(
                """#include "secretstore.h"
#include <QEventLoop>
#include <QTimer>
#include <qt6keychain/keychain.h>
#include <cassert>
#include <cstdio>

void SecretStore::changed() {}

int main() {
    unsetenv("ALICEHUB_NO_KEYRING");
    SecretStore store;
    assert(store.available());

    // 1. Cold read hits keyring once with ExcludeUserInputEvents, then repeated reads use cache (zero QEventLoop).
    QKeychain::ReadPasswordJob::s_autoComplete = [](QKeychain::ReadPasswordJob *j) {
        if (j->key() == QString("webdav:u@h")) {
            j->setTextData(QString("pw-1"));
            j->complete(QKeychain::NoError);
        } else {
            j->complete(QKeychain::EntryNotFound);
        }
    };
    assert(store.read(QString("webdav:u@h")) == QString("pw-1"));
    assert(QKeychain::ReadPasswordJob::s_started == 1);
    assert(g_eventLoopExecCount == 0); // completed synchronously -> didn't even need loop.exec()
    assert(store.read(QString("webdav:u@h")) == QString("pw-1"));
    assert(QKeychain::ReadPasswordJob::s_started == 1);

    // 2. Missing key is ALSO cached in m_loadedKeys so repeated QML reads never re-enter QEventLoop!
    assert(store.read(QString("missing-key")) == QString(""));
    assert(QKeychain::ReadPasswordJob::s_started == 2);
    assert(store.read(QString("missing-key")) == QString(""));
    assert(QKeychain::ReadPasswordJob::s_started == 2);

    // 3. write() and remove() NEVER spin a nested QEventLoop and coalesce rapid same-key mutations!
    assert(store.write(QString("k1"), QString("v1")));
    assert(store.write(QString("k1"), QString("v2")));
    assert(store.write(QString("k1"), QString("v3"))); // coalesces over queued v2!
    assert(g_eventLoopExecCount == 0);
    assert(store.read(QString("k1")) == QString("v3"));
    assert(QKeychain::WritePasswordJob::s_started == 1);
    // Finish first async write -> pumps only the coalesced v3 write!
    auto *w1 = QKeychain::WritePasswordJob::s_pending.back();
    QKeychain::WritePasswordJob::s_pending.pop_back();
    w1->complete(QKeychain::NoError);
    assert(QKeychain::WritePasswordJob::s_started == 2);
    auto *w2 = QKeychain::WritePasswordJob::s_pending.back();
    assert(w2->textData() == QString("v3"));
    QKeychain::WritePasswordJob::s_pending.pop_back();
    w2->complete(QKeychain::NoError);

    // 4. Async read completion through QEventLoop uses ExcludeUserInputEvents and handles timeout without UAF!
    QKeychain::ReadPasswordJob::s_autoComplete = nullptr;
    QKeychain::ReadPasswordJob::s_pending.clear();
    g_onEventLoopExec = []() {
        // Simulate hung keyring timing out
        QTimer::s_lastTimer->fireTimeout();
    };
    assert(store.read(QString("hung-key")) == QString(""));
    assert(g_eventLoopExecCount == 1);
    assert(g_lastEventLoopFlags == QEventLoop::ExcludeUserInputEvents);
    assert(QTimer::s_lastMs == 3000);
    // Repeated read while hung-key is still in flight must NOT spin another QEventLoop!
    assert(store.read(QString("hung-key")) == QString(""));
    assert(g_eventLoopExecCount == 1);
    // Late completion after timeout populates cache safely with zero UAF
    assert(!QKeychain::ReadPasswordJob::s_pending.empty());
    auto *lateJob = QKeychain::ReadPasswordJob::s_pending.back();
    QKeychain::ReadPasswordJob::s_pending.pop_back();
    lateJob->setTextData(QString("late-secret"));
    lateJob->complete(QKeychain::NoError);
    assert(store.read(QString("hung-key")) == QString("late-secret"));
    assert(g_eventLoopExecCount == 1);

    // 5. prefetch() loads asynchronously with zero QEventLoop!
    store.prefetch(QString("prefetched-key"));
    assert(g_eventLoopExecCount == 1);
    auto *pfJob = QKeychain::ReadPasswordJob::s_pending.back();
    QKeychain::ReadPasswordJob::s_pending.pop_back();
    pfJob->setTextData(QString("pf-val"));
    pfJob->complete(QKeychain::NoError);
    assert(store.read(QString("prefetched-key")) == QString("pf-val"));
    assert(g_eventLoopExecCount == 1);

    extern std::size_t secretstore_size_without_keychain_macro();
    assert(secretstore_size_without_keychain_macro() == sizeof(SecretStore));

    std::printf("SECRETSTORE_HARNESS_OK\\n");
    return 0;
}
""",
                encoding="utf-8",
            )

            consumer = Path(tmp) / "consumer_no_keychain.cpp"
            consumer.write_text(
                """
#include "secretstore.h"
#include <cassert>
#include <cstddef>

std::size_t secretstore_size_without_keychain_macro() {
    SecretStore local;
    local.write(QString("abi-check"), QString("ok"));
    assert(local.hasSessionEntry(QString("abi-check")));
    return sizeof(SecretStore);
}
""",
                encoding="utf-8",
            )

            lib_obj = Path(tmp) / "secretstore.o"
            consumer_obj = Path(tmp) / "consumer.o"
            harness_obj = Path(tmp) / "harness.o"
            for src_file, obj_file, extra_flags in (
                (REPO_ROOT / "linux-desktop/src/secretstore.cpp", lib_obj, ["-DHAVE_QTKEYCHAIN"]),
                (consumer, consumer_obj, []),
                (harness, harness_obj, ["-DHAVE_QTKEYCHAIN"]),
            ):
                cproc = subprocess.run(
                    [
                        gxx,
                        "-std=c++23",
                        "-Wall",
                        "-Wextra",
                        "-Werror",
                        *extra_flags,
                        f"-I{inc}",
                        f"-I{REPO_ROOT / 'linux-desktop/src'}",
                        "-c",
                        str(src_file),
                        "-o",
                        str(obj_file),
                    ],
                    capture_output=True,
                    text=True,
                    check=False,
                )
                self.assertEqual(cproc.returncode, 0, f"{src_file}: {cproc.stdout}{cproc.stderr}")

            exe = Path(tmp) / "test_secretstore"
            compile_proc = subprocess.run(
                [gxx, "-std=c++23", str(lib_obj), str(consumer_obj), str(harness_obj), "-o", str(exe)],
                capture_output=True,
                text=True,
                check=False,
            )
            self.assertEqual(compile_proc.returncode, 0, compile_proc.stdout + compile_proc.stderr)

            run_proc = subprocess.run([str(exe)], capture_output=True, text=True, timeout=10, check=False)
            self.assertEqual(run_proc.returncode, 0, run_proc.stdout + run_proc.stderr)
            self.assertIn("SECRETSTORE_HARNESS_OK", run_proc.stdout)

    def test_controllers_copies_instead_of_symlinking_ephemeral_portal_paths(self) -> None:
        src = (REPO_ROOT / "linux-desktop/src/controllers.cpp").read_text(encoding="utf-8")
        self.assertIn("isEphemeralPortalPath", src)
        self.assertIn('"/run/user/"', src)
        self.assertIn('"/var/run/user/"', src)
        self.assertIn('"/doc/"', src)
        self.assertIn('qEnvironmentVariable("XDG_RUNTIME_DIR")', src)

        link_idx = src.index("QString ImportController::linkFolder")
        save_idx = src.index("// ================================================================ SaveController", link_idx)
        link_body = src[link_idx:save_idx]
        self.assertIn("if (isEphemeralPortalPath(src))", link_body)
        self.assertIn("importPath(src)", link_body)
        self.assertLess(link_body.index("isEphemeralPortalPath(src)"), link_body.index("QFile::link(src, dest)"))

    def test_enginelauncher_async_start_per_instance_logs_and_ipc_cleanup(self) -> None:
        hdr = (REPO_ROOT / "linux-desktop/src/enginelauncher.h").read_text(encoding="utf-8")
        cpp = (REPO_ROOT / "linux-desktop/src/enginelauncher.cpp").read_text(encoding="utf-8")

        self.assertIsNone(re.search(r"->\s*waitForStarted\s*\(", cpp))
        self.assertIn("&QProcess::started", cpp)
        self.assertIn("&QProcess::errorOccurred", cpp)
        self.assertIn("QProcess::FailedToStart", cpp)
        self.assertIn("&QProcess::finished", cpp)

        # Per-instance unique log file + engine-latest.log link + pruning
        self.assertIn("sanitizeLogSlug", cpp)
        self.assertIn('"/engine-%1-%2-%3.log"', cpp)
        self.assertIn("m_lastEngineLogPath", hdr)
        self.assertIn("pruneOldEngineLogs", cpp)
        self.assertIn("QFile::link(log, latestLink)", cpp)

        # IPC directory cleaned up on finished, FailedToStart, and destructor detach
        self.assertGreaterEqual(cpp.count("removeRecursively()"), 5)


class WebAndWasmP1PerfTests(unittest.TestCase):
    def test_xsystem4_wasm_cmake_avoids_unsafe_ignore_indirect_and_enables_safe_opts(self) -> None:
        cmake = (REPO_ROOT / "xsystem4/CMakeLists.txt").read_text(encoding="utf-8")
        ems_start = cmake.index("elseif(EMSCRIPTEN)")
        ems_end = cmake.index("else()\n  add_library(xsystem4 SHARED)", ems_start)
        ems_block = cmake[ems_start:ems_end]

        # Must NOT enable -sASYNCIFY_IGNORE_INDIRECT=1 on xsystem4 (unsafe due to call_indirect HLL & archive_ops)
        self.assertIsNone(re.search(r"^\s*-sASYNCIFY_IGNORE_INDIRECT=1", ems_block, re.M))
        self.assertIn("wasm_hll_invoke", ems_block)
        self.assertIn("$<$<CONFIG:Release>:-O3>", ems_block)
        self.assertIn("$<$<CONFIG:Debug>:-O1>", ems_block)
        self.assertIn("-sASYNCIFY_REMOVE=SDL_Delay", ems_block)

    def test_web_service_worker_webgl_context_and_audio_visibility_wiring(self) -> None:
        sw = (REPO_ROOT / "web/sw.js").read_text(encoding="utf-8")
        app = (REPO_ROOT / "web/js/app.js").read_text(encoding="utf-8")
        runtime = (REPO_ROOT / "web/js/runtime.js").read_text(encoding="utf-8")
        audio_bridge = (REPO_ROOT / "web/js/audio_bridge.js").read_text(encoding="utf-8")

        self.assertIn("alicehub-web-shell-", sw)
        self.assertIn("navigator.serviceWorker.register('./sw.js'", app)
        self.assertIn("webglcontextlost", runtime)
        self.assertIn("e.preventDefault()", runtime)
        self.assertIn("webglcontextrestored", runtime)
        self.assertIn("onContextLost", app)
        self.assertIn("onContextRestored", app)
        self.assertIn("suspendAudio", runtime)
        self.assertIn("resumeAudioOnVisible", runtime)
        self.assertIn("fetchAssetWithCache", audio_bridge)

        # Ensure naive `.includes('..')` was eliminated across web/js/
        for name in ("lazyfs.js", "detect.js", "runtime.js"):
            src = (REPO_ROOT / "web/js" / name).read_text(encoding="utf-8")
            self.assertIsNone(re.search(r"(?<!segments)\.includes\('\.\.'\)", src), f"{name} still has naive .includes('..')")
            self.assertIn("segments.includes('..')", src, f"{name} must use segment-based '..' validation")

    def test_web_node_p1_unit_suite_passes(self) -> None:
        node = shutil.which("node")
        self.assertIsNotNone(node)
        assert node is not None
        proc = subprocess.run(
            [node, "--test", str(REPO_ROOT / "web/tests/p1_perf_ux.test.mjs")],
            capture_output=True,
            text=True,
            check=False,
        )
        self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)


class WebsiteAndPagesP1PerfTests(unittest.TestCase):
    def test_all_docs_html_load_google_fonts_non_blocking(self) -> None:
        html_files = [REPO_ROOT / "docs/index.html"] + sorted((REPO_ROOT / "docs/assets/guides").glob("*.html"))
        self.assertGreaterEqual(len(html_files), 11)
        for path in html_files:
            html = path.read_text(encoding="utf-8")
            self.assertIn('media="print" onload="this.media=\'all\'"', html, str(path))
            self.assertIn("<noscript><link rel=\"stylesheet\" href=\"https://fonts.googleapis.com/", html, str(path))
            # No render-blocking stylesheet link to fonts.googleapis.com outside <noscript>
            stripped = re.sub(r"<noscript>.*?</noscript>", "", html, flags=re.S)
            for tag in re.findall(r"<link\b[^>]*fonts\.googleapis\.com[^>]*>", stripped):
                if 'rel="preconnect"' in tag:
                    continue
                self.assertIn('media="print"', tag, f"Render-blocking Google Font link in {path}: {tag}")

    def test_pages_workflow_generates_static_latest_release_json(self) -> None:
        pages_yml = REPO_ROOT / ".github/workflows/pages.yml"
        doc = _load_yaml(pages_yml)
        steps = doc["jobs"]["deploy"]["steps"]
        stage_step = next(s for s in steps if "WebAssembly" in s.get("name", ""))
        run_text = stage_step["run"]
        self.assertIn("_site/latest-release.json", run_text)
        self.assertIn("retry gh api", run_text)
        self.assertNotIn("2>/dev/null || true", run_text)

    def test_site_js_gpu_pausing_dpr_cap_rect_cache_and_static_release_json(self) -> None:
        site_js = REPO_ROOT / "docs/site.js"
        src = site_js.read_text(encoding="utf-8")
        self.assertNotIn("powerPreference: 'high-performance'", src)
        self.assertIn("./latest-release.json", src)

        node = shutil.which("node")
        self.assertIsNotNone(node)
        assert node is not None

        harness = r"""
const fs = require('node:fs');
const vm = require('node:vm');

let siteSrc = fs.readFileSync(process.argv[1], 'utf8');
siteSrc = siteSrc.replace(/^import \* as THREE from .*?;\s*$/m, '');

function runScenario({ mobile, staticOk }) {
  const winListeners = new Map();
  const docListeners = new Map();
  const rafMap = new Map();
  let nextRaf = 1;
  let rendererOpts = null;
  let lastDpr = null;
  let renderCalls = 0;
  let rectCalls = 0;
  let fetchUrls = [];
  let dlOpenClick = null;
  let dlCloseClick = null;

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
      constructor(opts) { rendererOpts = opts; }
      setPixelRatio(d) { lastDpr = d; }
      setSize() {}
      setClearColor() {}
      render() { renderCalls += 1; }
    },
    Scene: class { add() {} },
    PerspectiveCamera: class {
      constructor(_f, aspect) { this.aspect = aspect; this.position = new Vec3(); }
      updateProjectionMatrix() {}
      lookAt() {}
    },
    ShaderMaterial: class { constructor(o) { this.uniforms = o.uniforms || {}; } },
    PlaneGeometry: class {},
    Mesh: class {
      constructor(_g, mat) {
        this.mat = mat; this.position = new Vec3(); this.rotation = new Vec3();
        this.scale = new Vec3(1, 1, 1); this.userData = {};
      }
    },
    Group: class { constructor() { this.rotation = new Vec3(); } add() {} },
    TextureLoader: class { load(url) { return { url }; } },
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

  const dlModal = {
    attrs: new Set(['hidden']),
    setAttribute(k) { this.attrs.add(k); },
    removeAttribute(k) { this.attrs.delete(k); },
    querySelectorAll() { return []; },
    contains() { return false; },
  };
  const avatarBox = {
    classList: { contains: () => false, add() {}, remove() {} },
    getBoundingClientRect() {
      rectCalls += 1;
      return { left: 10, top: 20, width: 60, height: 60 };
    },
  };
  const eyeM = { style: {} };
  const eyeC = { style: {} };
  const heroVer = { textContent: 'Latest' };

  const win = {
    innerWidth: mobile ? 390 : 1440,
    innerHeight: mobile ? 844 : 900,
    devicePixelRatio: 3,
    location: { search: '' },
    matchMedia: () => ({ matches: false }),
    addEventListener(ev, fn) {
      if (!winListeners.has(ev)) winListeners.set(ev, []);
      winListeners.get(ev).push(fn);
    },
  };
  const doc = {
    hidden: false,
    documentElement: { lang: 'zh-CN' },
    getElementById(id) {
      if (id === 'webgl-stage') return { classList: { add() {}, remove() {} } };
      if (id === 'alice-emblem') return { addEventListener() {} };
      if (id === 'alice-avatar-box') return avatarBox;
      if (id === 'alice-eye-m') return eyeM;
      if (id === 'alice-eye-c') return eyeC;
      if (id === 'dl-modal') return dlModal;
      if (id === 'hero-ver') return heroVer;
      return null;
    },
    querySelectorAll(sel) {
      if (sel === '[data-open-dl]') return [{ addEventListener(_e, fn) { dlOpenClick = fn; } }];
      if (sel === '[data-close-dl]') return [{ addEventListener(_e, fn) { dlCloseClick = fn; } }];
      return [];
    },
    addEventListener(ev, fn) {
      if (!docListeners.has(ev)) docListeners.set(ev, []);
      docListeners.get(ev).push(fn);
    },
  };

  let nowMs = 1000;
  const sandbox = {
    THREE,
    window: win,
    document: doc,
    navigator: { language: 'en-US', maxTouchPoints: mobile ? 5 : 0 },
    localStorage: { getItem: () => null, setItem: () => {} },
    performance: { now: () => nowMs },
    requestAnimationFrame(cb) { const id = nextRaf++; rafMap.set(id, cb); return id; },
    cancelAnimationFrame(id) { rafMap.delete(id); },
    setTimeout: () => 0,
    clearTimeout: () => {},
    fetch(url) {
      fetchUrls.push(url);
      if (url === './latest-release.json') {
        if (!staticOk) return Promise.resolve({ ok: false, status: 404 });
        return Promise.resolve({
          ok: true,
          json: async () => ({
            tag_name: 'static-tag-123',
            assets: [{ name: 'AliceHub-static-windows-x86_64-setup.exe', size: 10485760, browser_download_url: 'https://example.test/win.exe' }],
          }),
        });
      }
      return Promise.resolve({
        ok: true,
        json: async () => ({
          tag_name: 'live-api-456',
          assets: [{ name: 'AliceHub-live-windows-x86_64-setup.exe', size: 10485760, browser_download_url: 'https://example.test/win-live.exe' }],
        }),
      });
    },
    URLSearchParams,
    console,
  };
  vm.runInNewContext(siteSrc, sandbox);

  // 1. No powerPreference: 'high-performance'
  if (rendererOpts.powerPreference === 'high-performance') {
    throw new Error('WebGLRenderer must not request powerPreference: high-performance');
  }
  // 2. Mobile DPR capped at 1.5, Desktop DPR capped at 2
  const expectedDpr = mobile ? 1.5 : 2;
  if (lastDpr !== expectedDpr) {
    throw new Error(`Expected DPR=${expectedDpr} (mobile=${mobile}), got ${lastDpr}`);
  }
  // 3. Initial frame rendered and 1 rAF scheduled
  if (renderCalls !== 1 || rafMap.size !== 1) {
    throw new Error(`Expected 1 render + 1 pending rAF, got renders=${renderCalls}, rafs=${rafMap.size}`);
  }
  // 4. Pause on document.hidden === true, resume on false
  doc.hidden = true;
  for (const fn of (docListeners.get('visibilitychange') || [])) fn();
  if (rafMap.size !== 0) {
    throw new Error(`Expected rAF paused when document.hidden=true, pending=${rafMap.size}`);
  }
  doc.hidden = false;
  nowMs += 5000;
  for (const fn of (docListeners.get('visibilitychange') || [])) fn();
  if (rafMap.size !== 1) {
    throw new Error(`Expected rAF resumed when document.hidden=false, pending=${rafMap.size}`);
  }
  // 5. Pause when modal opens, resume when modal closes
  dlOpenClick();
  if (rafMap.size !== 0) {
    throw new Error(`Expected rAF paused when modal is open, pending=${rafMap.size}`);
  }
  dlCloseClick();
  if (rafMap.size !== 1) {
    throw new Error(`Expected rAF resumed when modal closes, pending=${rafMap.size}`);
  }
  // 6. getBoundingClientRect() cached across 50 pointermove events, refreshed on resize/scroll
  const rectBefore = rectCalls;
  for (let i = 0; i < 50; i++) {
    for (const fn of (winListeners.get('pointermove') || [])) fn({ clientX: 50 + i, clientY: 60 + i });
  }
  if (rectCalls !== rectBefore) {
    throw new Error(`getBoundingClientRect() reflowed during pointermove (${rectBefore} -> ${rectCalls})`);
  }
  for (const fn of (winListeners.get('resize') || [])) fn();
  if (rectCalls !== rectBefore + 1) {
    throw new Error(`Expected resize to refresh cached rect (${rectBefore + 1} vs ${rectCalls})`);
  }
  for (const fn of (winListeners.get('scroll') || [])) fn();
  if (rectCalls !== rectBefore + 2) {
    throw new Error(`Expected scroll to refresh cached rect (${rectBefore + 2} vs ${rectCalls})`);
  }

  return new Promise((resolve) => setTimeout(() => resolve({ fetchUrls, tag: heroVer.textContent }), 20));
}

(async () => {
  const s1 = await runScenario({ mobile: true, staticOk: true });
  if (s1.fetchUrls.length !== 1 || s1.fetchUrls[0] !== './latest-release.json' || s1.tag !== 'static-tag-123') {
    throw new Error(`Static release JSON failed: ${JSON.stringify(s1)}`);
  }
  const s2 = await runScenario({ mobile: false, staticOk: false });
  if (
    s2.fetchUrls.length !== 2 ||
    s2.fetchUrls[0] !== './latest-release.json' ||
    !s2.fetchUrls[1].includes('api.github.com') ||
    s2.tag !== 'live-api-456'
  ) {
    throw new Error(`Fallback to live GitHub API failed: ${JSON.stringify(s2)}`);
  }
  console.log('SITE_JS_P1_HARNESS_OK');
})().catch((e) => { console.error(e); process.exit(1); });
"""
        proc = subprocess.run([node, "-e", harness, str(site_js)], capture_output=True, text=True)
        self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
        self.assertIn("SITE_JS_P1_HARNESS_OK", proc.stdout)

    def test_verify_site_script_matches_docs_site_js(self) -> None:
        synthetic_release = {
            "tag_name": "p1test",
            "assets": [
                {"name": "AliceHub-p1test.apk"},
                {"name": "AliceHub-p1test.ipa"},
                {"name": "AliceHub-p1test-ohos-unsigned.hap"},
                {"name": "AliceHub-p1test-macos-arm64.zip"},
                {"name": "AliceHub-p1test-macos-x86_64.zip"},
                {"name": "AliceHub-p1test-windows-x86_64-setup.exe"},
                {"name": "AliceHub-p1test-switch.zip"},
                {"name": "AliceHub-p1test-psvita.vpk"},
                {"name": "AliceHub-p1test-linux-x86_64.flatpak"},
                {"name": "AliceHub-p1test-steamdeck-x86_64.AppImage"},
                {"name": "AliceHub-p1test-web-wasm.zip"},
            ],
        }
        with tempfile.TemporaryDirectory(prefix="alicehub-p1-verify-site-") as tmp:
            rel_path = Path(tmp) / "latest-release.json"
            rel_path.write_text(json.dumps(synthetic_release), encoding="utf-8")
            proc = subprocess.run(
                [
                    "python3",
                    str(REPO_ROOT / "scripts/verify_site.py"),
                    "--tag",
                    "p1test",
                    "--release-json",
                    str(rel_path),
                ],
                capture_output=True,
                text=True,
                check=False,
            )
            self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
            self.assertIn("website will show p1test", proc.stdout)


if __name__ == "__main__":
    unittest.main()
