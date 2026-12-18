#!/usr/bin/env python3
"""Regression & behavioral verification tests for Batch 2 P0 desktop fixes
(Windows WinUI 3 and Linux KDE Desktop).
"""

from __future__ import annotations

import os
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[3]


def _find_dotnet() -> str | None:
    for candidate in (shutil.which("dotnet"), "/root/.dotnet/dotnet"):
        if candidate and Path(candidate).is_file():
            return candidate
    return None


class WindowsWinUIP0FixTests(unittest.TestCase):
    def test_translation_session_registry_and_clean_shutdown(self) -> None:
        translation_ui = (REPO_ROOT / "windows/AliceHub.WinUI/TranslationUi.cs").read_text(encoding="utf-8")
        app_cs = (REPO_ROOT / "windows/AliceHub.WinUI/App.xaml.cs").read_text(encoding="utf-8")
        subtitle_cs = (REPO_ROOT / "windows/AliceHub.WinUI/SubtitleWindow.cs").read_text(encoding="utf-8")
        game_tr_cs = (REPO_ROOT / "windows/AliceHub.Core/GameTranslation.cs").read_text(encoding="utf-8")

        # Thread-safe session registry + ShutdownAll called from App.ShutdownServices().
        self.assertIn("ActiveSessionsLock", translation_ui)
        self.assertIn("ActiveSessions", translation_ui)
        self.assertIn("internal static void ShutdownAll()", translation_ui)
        self.assertIn("TranslationUi.ShutdownAll();", app_cs)
        self.assertIn("lock (_subtitleGate)\n                CancelSubtitleWork();", game_tr_cs)

        # CancellationToken must be captured before Dispose() and never read from `end.Token`
        # inside LaunchWithSession / SubtitleWindow click callbacks.
        self.assertIn("_token = _end.Token;", translation_ui)
        launch_body = translation_ui[translation_ui.index("LaunchWithSession(GameEntry game)"):]
        self.assertIsNone(re.search(r"\b_?end\.Token\b", launch_body))
        self.assertIn("await gameProcess.WaitForExitAsync(active.Token);", translation_ui)
        self.assertIn("if (!active.TryAttachOverlay(created))", translation_ui)
        self.assertIn("created.Dismiss();", translation_ui)

        # SubtitleWindow async void click handlers must guard against ObjectDisposedException,
        # OperationCanceledException, and generic Exception, and Dismiss() must be thread-safe.
        pause_idx = subtitle_cs.index("_pauseButton.Click += async (_, _) =>")
        retry_idx = subtitle_cs.index("_retryButton.Click += async (_, _) =>")
        toolbar_idx = subtitle_cs.index("_toolbarBorder = new Border")
        pause_block = subtitle_cs[pause_idx:retry_idx]
        retry_block = subtitle_cs[retry_idx:toolbar_idx]

        for label, block in (("pause", pause_block), ("retry", retry_block)):
            self.assertIn("if (_ended)", block, label)
            self.assertIn("catch (ObjectDisposedException)", block, label)
            self.assertIn("catch (OperationCanceledException)", block, label)
            self.assertIn("catch (Exception)", block, label)

        self.assertIn("DispatcherQueue.HasThreadAccess", subtitle_cs)
        self.assertIn("CloseToolbarSafely()", subtitle_cs)
        self.assertIn("private void UpdateVisibility()\n    {\n        if (_ended)\n            return;", subtitle_cs)

    def test_windows_updater_hardening_and_running_game_guard(self) -> None:
        updater_cs = (REPO_ROOT / "windows/AliceHub.Core/AppUpdater.cs").read_text(encoding="utf-8")
        main_win_cs = (REPO_ROOT / "windows/AliceHub.WinUI/MainWindow.xaml.cs").read_text(encoding="utf-8")

        # AppUpdater requires valid SHA-256 + trusted HTTPS host in both DownloadAndStageUpdateAsync and DownloadAsync.
        self.assertIn("IsValidSha256(release.Sha256)", updater_cs)
        self.assertIn("IsTrustedReleaseUrl(release.DownloadUrl)", updater_cs)
        self.assertIn("/TomorrowX6/AliceHub/releases/download/", updater_cs)
        self.assertIn("store.000.moe", updater_cs)
        # Never bypass IncrementalHash when Sha256 is null.
        self.assertNotIn("release.Sha256 is null ? null : IncrementalHash", updater_cs)
        self.assertIn("using var hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);", updater_cs)

        # apply-update.ps1 catch block must relaunch AliceHub.exe and surface update-error.log on rollback.
        catch_idx = updater_cs.index("catch {\n            $failure = $_")
        throw_idx = updater_cs.index("throw $failure", catch_idx)
        catch_block = updater_cs[catch_idx:throw_idx]
        self.assertIn("update-error.log", catch_block)
        self.assertIn("Start-Process -FilePath $exePath -WorkingDirectory $installDir", catch_block)
        self.assertIn("notepad.exe", catch_block)

        # MainWindow update flow must check RunningGameTracker before closing and show a warning dialog.
        self.assertIn("RunningGameTracker.Shared.GetState().IsRunning", main_win_cs)
        self.assertIn("ShowRunningGameBlocksUpdateDialogAsync", main_win_cs)
        # Warning dialog must only be shown after the update ContentDialog closes (WinUI 3 allows only one).
        show_update_idx = main_win_cs.index("await dialog.ShowAsync();")
        warn_call_idx = main_win_cs.index("await ShowRunningGameBlocksUpdateDialogAsync(xamlRoot);")
        self.assertGreater(warn_call_idx, show_update_idx)

    def test_windows_dotnet_updater_suite_passes(self) -> None:
        dotnet = _find_dotnet()
        if not dotnet:
            self.skipTest("dotnet SDK not available")
        nuget_cache = Path("/root/.nuget/packages")
        if not nuget_cache.is_dir():
            self.skipTest("offline NuGet package cache not present")

        csproj = REPO_ROOT / "windows/AliceHub.Tests/AliceHub.Tests.csproj"
        with tempfile.TemporaryDirectory(prefix="alicehub-p0-dotnet-") as tmp:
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
                [dotnet, "exec", str(dll), "--updater-checks"],
                capture_output=True,
                text=True,
                env=env,
                check=False,
            )
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("Updater checks:", run.stdout)


class LinuxDesktopP0FixTests(unittest.TestCase):
    def test_cmake_git_commit_resolution_precedence(self) -> None:
        cmake_text = (REPO_ROOT / "linux-desktop/CMakeLists.txt").read_text(encoding="utf-8")
        self.assertIn('set(ALICEHUB_GIT_COMMIT "" CACHE STRING', cmake_text)
        self.assertIn('${CMAKE_CURRENT_SOURCE_DIR}/GIT_COMMIT', cmake_text)

        # Extract the exact commit-resolution snippet and execute it with real `cmake -P`.
        start = cmake_text.index("get_filename_component(ALICEHUB_REPO_ROOT")
        end = cmake_text.index("# Shared C core", start)
        snippet = cmake_text[start:end]
        # `set_property(DIRECTORY ...)` is a configure-mode command; stub it out for `-P` script mode.
        script_body = re.sub(
            r"set_property\(DIRECTORY[^\n]+\)",
            "# configure-depends recorded",
            snippet,
        )

        cmake_bin = shutil.which("cmake")
        self.assertIsNotNone(cmake_bin, "cmake must be installed")
        assert cmake_bin is not None

        def run_case(
            src_dir: Path,
            cache_arg: str | None = None,
            env_commit: str | None = None,
        ) -> tuple[str, str]:
            script_path = src_dir / "probe.cmake"
            script_path.write_text(
                f'set(CMAKE_CURRENT_SOURCE_DIR "{src_dir.as_posix()}")\n'
                + script_body
                + '\nmessage(STATUS "COMMIT=${ALICEHUB_GIT_COMMIT}")\n'
                + 'message(STATUS "EPOCH=${ALICEHUB_GIT_EPOCH}")\n',
                encoding="utf-8",
            )
            cmd = [cmake_bin]
            if cache_arg is not None:
                cmd.append(f"-DALICEHUB_GIT_COMMIT={cache_arg}")
            cmd.extend(["-P", str(script_path)])
            env = os.environ.copy()
            env.pop("ALICEHUB_GIT_COMMIT", None)
            if env_commit is not None:
                env["ALICEHUB_GIT_COMMIT"] = env_commit
            proc = subprocess.run(cmd, capture_output=True, text=True, env=env, check=True)
            commit_match = re.search(r"COMMIT=(.+)", proc.stdout)
            epoch_match = re.search(r"EPOCH=(.+)", proc.stdout)
            self.assertIsNotNone(commit_match, proc.stdout + proc.stderr)
            self.assertIsNotNone(epoch_match, proc.stdout + proc.stderr)
            assert commit_match is not None and epoch_match is not None
            return commit_match.group(1).strip(), epoch_match.group(1).strip()

        sha_cli = "a" * 40
        sha_env = "b" * 40
        sha_file = "c" * 40

        with tempfile.TemporaryDirectory(prefix="alicehub-p0-cmake-") as tmp:
            root = Path(tmp)
            ld = root / "linux-desktop"
            ld.mkdir()

            # 1. No .git, no GIT_COMMIT, no args -> "unknown" and epoch "0".
            commit, epoch = run_case(ld)
            self.assertEqual(commit, "unknown")
            self.assertEqual(epoch, "0")

            # 2. Staged linux-desktop/GIT_COMMIT (Flatpak build without .git) -> reads file.
            (ld / "GIT_COMMIT").write_text(f"  {sha_file}\n", encoding="utf-8")
            commit, _ = run_case(ld)
            self.assertEqual(commit, sha_file)

            # 3. Environment variable overrides GIT_COMMIT file when cache var is empty.
            commit, _ = run_case(ld, env_commit=sha_env)
            self.assertEqual(commit, sha_env)

            # 4. Explicit -DALICEHUB_GIT_COMMIT=<sha> overrides both env var and GIT_COMMIT file.
            commit, _ = run_case(ld, cache_arg=sha_cli, env_commit=sha_env)
            self.assertEqual(commit, sha_cli)

            # 5. Git fallback works when GIT_COMMIT file and args are absent.
            (ld / "GIT_COMMIT").unlink()
            subprocess.run(["git", "init", "-q"], cwd=root, check=True)
            subprocess.run(["git", "config", "user.email", "test@example.com"], cwd=root, check=True)
            subprocess.run(["git", "config", "user.name", "Test"], cwd=root, check=True)
            (root / "README.md").write_text("hi\n", encoding="utf-8")
            subprocess.run(["git", "add", "README.md"], cwd=root, check=True)
            subprocess.run(["git", "commit", "-q", "-m", "init"], cwd=root, check=True)
            expected_git = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=root, text=True).strip()
            commit, epoch = run_case(ld)
            self.assertEqual(commit, expected_git)
            self.assertTrue(epoch.isdigit() and int(epoch) > 0, epoch)

        # Verify Flatpak manifest remains valid and does not exclude GIT_COMMIT.
        manifest = (REPO_ROOT / "linux-desktop/packaging/org.alicehub.AliceHub.yml").read_text(encoding="utf-8")
        self.assertIn("app-id: org.alicehub.AliceHub", manifest)
        self.assertIn("runtime-version: '6.11'", manifest)
        self.assertNotIn("- GIT_COMMIT", manifest)
        self.assertIn("GIT_COMMIT", (REPO_ROOT / "linux-desktop/.gitignore").read_text(encoding="utf-8"))

    def test_async_thread_pool_safety_and_shutdown_drain_cpp23(self) -> None:
        gxx = shutil.which("g++")
        self.assertIsNotNone(gxx, "g++ is required to compile the async.h C++23 harness")
        assert gxx is not None

        async_h = REPO_ROOT / "linux-desktop/src/async.h"
        async_src = async_h.read_text(encoding="utf-8")
        self.assertNotIn("QThread::create", async_src)
        self.assertIn("QThreadPool", async_src)
        self.assertIn("aboutToQuit", async_src)
        self.assertIn("asyncPool()", async_src)

        # Compile and run the REAL linux-desktop/src/async.h against strict mock Qt6 headers
        # that abort if QPointer is ever checked or dereferenced off the GUI thread!
        with tempfile.TemporaryDirectory(prefix="alicehub-p0-async-") as tmp:
            inc = Path(tmp) / "qt_mock"
            inc.mkdir()

            (inc / "QObject").write_text(
                """#pragma once
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace Qt {
enum ConnectionType { AutoConnection, DirectConnection, QueuedConnection };
}

class QThread;

struct MockWeakControl {
    std::atomic_bool alive{true};
    void *obj = nullptr;
};

class QObject {
public:
    QObject();
    virtual ~QObject();
    QThread *thread() const { return m_thread; }
    void destroyed() {}

    template<typename Sender, typename Signal, typename Receiver, typename Slot>
    static void connect(Sender *sender, Signal sig, Receiver *, Slot slot) {
        sender->registerSignal(sig, std::move(slot));
    }

    template<typename Sender, typename Signal, typename Slot>
    static void connect(Sender *sender, Signal sig, Slot slot) {
        sender->registerSignal(sig, std::move(slot));
    }

    std::shared_ptr<MockWeakControl> weakControl() const { return m_ctrl; }

    void registerSignal(void (QObject::*)(), std::function<void()> fn) {
        m_destroyedSlots.push_back(std::move(fn));
    }

protected:
    QThread *m_thread = nullptr;
    std::shared_ptr<MockWeakControl> m_ctrl;
    std::vector<std::function<void()>> m_destroyedSlots;
};
""",
                encoding="utf-8",
            )

            (inc / "QThread").write_text(
                """#pragma once
#include <thread>

class QThread {
public:
    static int idealThreadCount() { return 4; }
    static QThread *currentThread() {
        thread_local QThread t;
        return &t;
    }
};

inline QObject::QObject() : m_thread(QThread::currentThread()), m_ctrl(std::make_shared<MockWeakControl>()) {
    m_ctrl->obj = this;
}
inline QObject::~QObject() {
    for (auto &fn : m_destroyedSlots) fn();
    m_ctrl->alive.store(false, std::memory_order_release);
    m_ctrl->obj = nullptr;
}
""",
                encoding="utf-8",
            )

            (inc / "QPointer").write_text(
                """#pragma once
#include <QObject>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <thread>

inline std::thread::id &mockGuiThreadId() {
    static std::thread::id id = std::this_thread::get_id();
    return id;
}

template<typename T>
class QPointer {
public:
    QPointer() = default;
    explicit QPointer(T *obj) : m_ctrl(obj ? obj->weakControl() : nullptr) {}

    explicit operator bool() const {
        if (std::this_thread::get_id() != mockGuiThreadId()) {
            std::fprintf(stderr, "FATAL: QPointer::operator bool() called off GUI thread!\\n");
            std::abort();
        }
        return m_ctrl && m_ctrl->alive.load(std::memory_order_acquire);
    }

    T *data() const {
        if (std::this_thread::get_id() != mockGuiThreadId()) {
            std::fprintf(stderr, "FATAL: QPointer::data() called off GUI thread!\\n");
            std::abort();
        }
        return (*this) ? static_cast<T *>(m_ctrl->obj) : nullptr;
    }

private:
    std::shared_ptr<MockWeakControl> m_ctrl;
};
""",
                encoding="utf-8",
            )

            (inc / "QMutex").write_text(
                """#pragma once
#include <mutex>

class QMutex {
public:
    void lock() { m_m.lock(); }
    void unlock() { m_m.unlock(); }
private:
    std::mutex m_m;
};

template<typename M>
class QMutexLocker {
public:
    explicit QMutexLocker(M *m) : m_m(m) { m_m->lock(); }
    ~QMutexLocker() { m_m->unlock(); }
    QMutexLocker(const QMutexLocker &) = delete;
    QMutexLocker &operator=(const QMutexLocker &) = delete;
private:
    M *m_m;
};
""",
                encoding="utf-8",
            )

            (inc / "QCoreApplication").write_text(
                """#pragma once
#include <QObject>
#include <deque>
#include <functional>
#include <mutex>
#include <vector>

class QCoreApplication : public QObject {
public:
    QCoreApplication() { s_instance = this; }
    ~QCoreApplication() override { s_instance = nullptr; }
    static QCoreApplication *instance() { return s_instance; }

    void aboutToQuit() {}
    void emitAboutToQuit() {
        auto copy = m_aboutToQuitSlots;
        for (auto &fn : copy) fn();
    }

    using QObject::registerSignal;
    void registerSignal(void (QCoreApplication::*)(), std::function<void()> fn) {
        m_aboutToQuitSlots.push_back(std::move(fn));
    }

    void postEvent(std::function<void()> fn) {
        std::lock_guard<std::mutex> lk(m_qMutex);
        m_queue.push_back(std::move(fn));
    }

    int processEvents() {
        int ran = 0;
        while (true) {
            std::function<void()> fn;
            {
                std::lock_guard<std::mutex> lk(m_qMutex);
                if (m_queue.empty()) break;
                fn = std::move(m_queue.front());
                m_queue.pop_front();
            }
            fn();
            ++ran;
        }
        return ran;
    }

private:
    static inline QCoreApplication *s_instance = nullptr;
    std::vector<std::function<void()>> m_aboutToQuitSlots;
    std::mutex m_qMutex;
    std::deque<std::function<void()>> m_queue;
};
""",
                encoding="utf-8",
            )

            (inc / "QAbstractEventDispatcher").write_text(
                """#pragma once
#include <QCoreApplication>
#include <QThread>

class QAbstractEventDispatcher : public QObject {
public:
    static QObject *instance(QThread *) { return QCoreApplication::instance(); }
};
""",
                encoding="utf-8",
            )

            (inc / "QMetaObject").write_text(
                """#pragma once
#include <QCoreApplication>
#include <utility>

class QMetaObject {
public:
    template<typename Fn>
    static bool invokeMethod(QObject *target, Fn &&fn, Qt::ConnectionType) {
        auto *app = dynamic_cast<QCoreApplication *>(target);
        if (!app) return false;
        app->postEvent([f = std::forward<Fn>(fn)]() mutable { f(); });
        return true;
    }
};
""",
                encoding="utf-8",
            )

            (inc / "QRunnable").write_text(
                """#pragma once
#include <functional>
#include <utility>

class QRunnable {
public:
    virtual ~QRunnable() = default;
    virtual void run() = 0;
    bool autoDelete() const { return true; }

    template<typename Fn>
    static QRunnable *create(Fn &&fn) {
        struct Impl : QRunnable {
            std::decay_t<Fn> f;
            explicit Impl(Fn &&in) : f(std::forward<Fn>(in)) {}
            void run() override { f(); }
        };
        return new Impl(std::forward<Fn>(fn));
    }
};
""",
                encoding="utf-8",
            )

            (inc / "QThreadPool").write_text(
                """#pragma once
#include <QRunnable>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

class QThreadPool {
public:
    QThreadPool() = default;
    void setMaxThreadCount(int n) {
        std::lock_guard<std::mutex> lk(m_m);
        m_max = n > 0 ? n : 1;
    }
    void start(QRunnable *r) {
        std::lock_guard<std::mutex> lk(m_m);
        m_queue.push_back(r);
        if (int(m_workers.size()) < m_max) {
            m_workers.emplace_back([this] { workerLoop(); });
        }
        m_cv.notify_one();
    }
    void clear() {
        std::lock_guard<std::mutex> lk(m_m);
        while (!m_queue.empty()) {
            delete m_queue.front();
            m_queue.pop_front();
        }
    }
    bool waitForDone(int msecs = -1) {
        std::unique_lock<std::mutex> lk(m_m);
        auto done = [this] { return m_queue.empty() && m_active == 0; };
        if (msecs < 0) {
            m_doneCv.wait(lk, done);
            return true;
        }
        return m_doneCv.wait_for(lk, std::chrono::milliseconds(msecs), done);
    }

private:
    void workerLoop() {
        while (true) {
            QRunnable *r = nullptr;
            {
                std::unique_lock<std::mutex> lk(m_m);
                m_cv.wait(lk, [this] { return !m_queue.empty(); });
                r = m_queue.front();
                m_queue.pop_front();
                ++m_active;
            }
            r->run();
            delete r;
            {
                std::lock_guard<std::mutex> lk(m_m);
                --m_active;
                if (m_queue.empty() && m_active == 0)
                    m_doneCv.notify_all();
            }
        }
    }

    int m_max = 4;
    int m_active = 0;
    std::mutex m_m;
    std::condition_variable m_cv;
    std::condition_variable m_doneCv;
    std::deque<QRunnable *> m_queue;
    std::vector<std::thread> m_workers;
};
""",
                encoding="utf-8",
            )

            harness = Path(tmp) / "test_async.cpp"
            harness.write_text(
                """#include "async.h"
#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <memory>
#include <thread>

int main() {
    mockGuiThreadId() = std::this_thread::get_id();
    QCoreApplication app;
    Async::installShutdownHook();

    // 1. Normal completion delivers result on GUI thread without reading QPointer on worker.
    {
        QObject ctx;
        int delivered = 0;
        runAsync(&ctx, [] { return 42; }, [&delivered](int v) { delivered = v; });
        assert(asyncPool()->waitForDone(5000));
        app.processEvents();
        assert(delivered == 42);
    }

    // 2. Destroyed ctx before GUI delivery must NOT call `done` (no UAF).
    {
        bool called = false;
        std::atomic_bool workerEntered{false};
        std::atomic_bool allowFinish{false};
        {
            QObject ephemeral;
            runAsync(&ephemeral, [&] {
                workerEntered.store(true);
                while (!allowFinish.load())
                    std::this_thread::sleep_for(std::chrono::milliseconds(2));
                return 7;
            }, [&called](int) { called = true; });
            while (!workerEntered.load())
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
        } // ephemeral destroyed while worker still running
        allowFinish.store(true);
        assert(asyncPool()->waitForDone(5000));
        app.processEvents();
        assert(!called);
    }

    // 3. aboutToQuit cancels registered shared_ptr<atomic_bool> flags and drains all workers.
    {
        QObject ctx;
        auto cancelFlag = std::make_shared<std::atomic_bool>(false);
        std::atomic_bool started{false};
        std::atomic_bool sawCancel{false};
        bool doneAfterQuit = false;
        runAsync(&ctx, [cancelFlag, &started, &sawCancel] {
            started.store(true);
            while (!cancelFlag->load())
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            sawCancel.store(true);
            return 99;
        }, [&doneAfterQuit](int) { doneAfterQuit = true; }, cancelFlag);

        while (!started.load())
            std::this_thread::sleep_for(std::chrono::milliseconds(1));

        app.emitAboutToQuit();
        assert(cancelFlag->load());
        assert(sawCancel.load());
        assert(Async::isShuttingDown());
        app.processEvents();
        assert(!doneAfterQuit);

        // Idempotent second drain.
        Async::shutdownAndDrain();
        // Late runAsync after shutdown is ignored cleanly.
        bool lateRan = false;
        runAsync(&ctx, [&lateRan] { lateRan = true; return 1; }, [](int) {});
        assert(!lateRan);
    }

    std::printf("ASYNC_CPP23_HARNESS_OK\\n");
    std::fflush(stdout);
    std::_Exit(0);
}
""",
                encoding="utf-8",
            )

            exe = Path(tmp) / "test_async"
            compile_proc = subprocess.run(
                [
                    gxx,
                    "-std=c++23",
                    "-Wall",
                    "-Wextra",
                    "-Werror",
                    "-pthread",
                    f"-I{inc}",
                    f"-I{REPO_ROOT / 'linux-desktop/src'}",
                    str(harness),
                    "-o",
                    str(exe),
                ],
                capture_output=True,
                text=True,
                check=False,
            )
            self.assertEqual(compile_proc.returncode, 0, compile_proc.stdout + compile_proc.stderr)

            run_proc = subprocess.run([str(exe)], capture_output=True, text=True, timeout=15, check=False)
            self.assertEqual(run_proc.returncode, 0, run_proc.stdout + run_proc.stderr)
            self.assertIn("ASYNC_CPP23_HARNESS_OK", run_proc.stdout)

    def test_linux_controllers_and_main_use_safe_cancellation_and_drain(self) -> None:
        main_cpp = (REPO_ROOT / "linux-desktop/src/main.cpp").read_text(encoding="utf-8")
        testutil_h = (REPO_ROOT / "linux-desktop/tests/testutil.h").read_text(encoding="utf-8")
        controllers_h = (REPO_ROOT / "linux-desktop/src/controllers.h").read_text(encoding="utf-8")
        controllers_cpp = (REPO_ROOT / "linux-desktop/src/controllers.cpp").read_text(encoding="utf-8")
        gamefeatures_h = (REPO_ROOT / "linux-desktop/src/gamefeatures.h").read_text(encoding="utf-8")
        gamefeatures_cpp = (REPO_ROOT / "linux-desktop/src/gamefeatures.cpp").read_text(encoding="utf-8")

        self.assertIn("Async::installShutdownHook();", main_cpp)
        self.assertIn("Async::shutdownAndDrain();", main_cpp)
        self.assertIn("Async::shutdownAndDrain();", testutil_h)

        # No raw member std::atomic_bool cancellation flags passed by address to workers.
        self.assertNotIn("std::atomic_bool m_cancel", controllers_h)
        self.assertNotIn("std::atomic_bool m_stop", controllers_h)
        self.assertEqual(controllers_h.count("std::shared_ptr<std::atomic_bool>"), 4)
        self.assertNotIn("&m_cancel", controllers_cpp)
        self.assertNotIn("&m_stop", controllers_cpp)
        self.assertNotIn("QMetaObject::invokeMethod(this,", controllers_cpp)
        self.assertNotIn("QMetaObject::invokeMethod(qApp,", gamefeatures_cpp)

        # Worker lambdas in controllers.cpp and gamefeatures.cpp must not capture raw `this`.
        for fname, src in (("controllers.cpp", controllers_cpp), ("gamefeatures.cpp", gamefeatures_cpp)):
            for m in re.finditer(r"runAsync\s*\(\s*this\s*,\s*\[([^\]]*)\]", src):
                capture_list = [tok.strip() for tok in m.group(1).split(",") if tok.strip()]
                self.assertNotIn("this", capture_list, f"Raw `this` captured in worker lambda in {fname}: {m.group(0)}")

        # Destructors signal cancellation.
        self.assertIn("~ImportController() override;", controllers_h)
        self.assertIn("~GameTools() override;", controllers_h)
        self.assertIn("~ModsController() override;", gamefeatures_h)
        self.assertIn("WebDavController::~WebDavController()\n{\n    stop();", controllers_cpp)

    def test_qml_pagestack_ownership_and_runtime_poll_cleanup(self) -> None:
        main_qml = (REPO_ROOT / "linux-desktop/qml/Main.qml").read_text(encoding="utf-8")
        runtime_qml = (REPO_ROOT / "linux-desktop/qml/pages/RuntimePage.qml").read_text(encoding="utf-8")

        # Main.qml must NEVER pre-create externally-owned pages via createObject(pageStack...).
        self.assertNotIn(".createObject(pageStack", main_qml)
        self.assertNotIn("Qt.createComponent(", main_qml)
        self.assertIn("pageStack.push(Qt.resolvedUrl(pageUrls[name]))", main_qml)
        self.assertIn('pageStack.push(Qt.resolvedUrl("pages/GameDetailPage.qml"), { game: game })', main_qml)
        self.assertIn("pageStack.layers.push(url, props)", main_qml)
        self.assertIn("while (pageStack.layers.depth > 1) pageStack.layers.pop()", main_qml)

        # RuntimePage.qml must stop polling on both StackView removal and destruction without
        # clobbering a replacement layer for the same session.
        self.assertIn("function deactivateSession()", runtime_qml)
        self.assertIn("QQC2.StackView.onRemoved: deactivateSession()", runtime_qml)
        self.assertIn("Component.onDestruction: deactivateSession()", runtime_qml)
        self.assertIn("session.active = false", runtime_qml)
        self.assertIn("speedTimer.stop()", runtime_qml)
        self.assertIn("mixerTimer.stop()", runtime_qml)
        self.assertIn("QQC2.ApplicationWindow.window", runtime_qml)
        self.assertNotIn("applicationWindow()", runtime_qml)

        tests_cmake = (REPO_ROOT / "linux-desktop/tests/CMakeLists.txt").read_text(encoding="utf-8")
        self.assertNotIn(".*Error", tests_cmake)
        self.assertIn("[^\\\\r\\\\n]*Error", tests_cmake)


if __name__ == "__main__":
    unittest.main()
