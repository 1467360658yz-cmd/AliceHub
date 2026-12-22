"""Source-level and native behavioral guards for Quick Close Game across platforms.

Verifies that Quick Close Game:
- Bypasses SystemService.SetHookCloseApp(true) and Android's quit confirmation
  dialog via direct modifier_api_quit_game(), flushing mixer + saves + MsgSkip
  before vm_exit(0), and resets quit flags across in-process session relaunches.
- Uses clean native engine quit + lock sync + SDL resume + 1500ms watchdog on
  Android instead of raw Process.killProcess().
- Stays enabled without IPC connection, avoids blocking the GUI thread, and
  suppresses false crash notifications on Linux desktop and macOS.
- Cleanly dismisses the iOS sheet without restoreEngine, checks Windows stop
  results, clears Web confirmation timers, and wires OHOS NapiStopGame.
"""
from pathlib import Path
import plistlib
import re
import subprocess
import tempfile
import unittest
import xml.etree.ElementTree as ET


REPO = Path(__file__).resolve().parents[3]
XSYS4 = REPO / "xsystem4"
ANDROID_SRC = REPO / "project/app/src/main/java/io/github/kichikuou/xsystem4"
IOS_APP = REPO / "ios/App"
IOS_PLATFORM = REPO / "ios/EnginePlatform.m"
MACOS = REPO / "macos"
HUB = REPO / "cmake/switch/hub"
WINUI = REPO / "windows/AliceHub.WinUI"
LINUX_DESKTOP = REPO / "linux-desktop"
WEB = REPO / "web"
OHOS = REPO / "ohos"


def read(path: Path) -> str:
    return path.read_text(encoding="utf-8")


def extract_c_function(source: str, signature: str) -> str:
    start = source.index(signature)
    brace = source.index("{", start)
    depth = 0
    for idx in range(brace, len(source)):
        ch = source[idx]
        if ch == "{":
            depth += 1
        elif ch == "}":
            depth -= 1
            if depth == 0:
                return source[start : idx + 1]
    raise AssertionError(f"Unbalanced braces for {signature}")


class QuickCloseGameTests(unittest.TestCase):
    def test_system4_force_quit_bypasses_close_hook_and_flushes_state(self):
        input_src = read(XSYS4 / "src/input.c")
        fns = "\n\n".join(
            extract_c_function(input_src, sig)
            for sig in (
                "void input_reset_close_hook(",
                "void input_set_close_hook(",
                "bool input_get_close_hook(",
                "void input_request_force_quit(",
                "bool input_is_force_quit_requested(",
                "void input_clear_force_quit_request(",
                "static bool input_hook_close_request(",
                "static void handle_quit_event(",
            )
        )
        harness = f"""
#include <assert.h>
#include <setjmp.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint32_t Uint32;
enum {{ SDL_QUIT = 0x100 }};
typedef struct {{ Uint32 type; }} SDL_Event;

static atomic_bool hook_close_app = false;
static atomic_bool force_quit_requested = false;
static atomic_bool touch_ctrl_skip = false;
static unsigned pending_close_requests = 0;
static uint32_t first_unpopped_close_tick = 0;

static uint32_t g_ticks = 1000;
static int g_pushed_quit_events = 0;
static int g_mixer_flushes = 0;
static int g_savedata_flushes = 0;
static int g_vm_exit_calls = 0;
static int g_vm_exit_code = -1;
static jmp_buf g_exit_jmp;

static uint32_t SDL_GetTicks(void) {{ return g_ticks; }}
static int SDL_PushEvent(SDL_Event *ev) {{
    if (ev && ev->type == SDL_QUIT) g_pushed_quit_events++;
    return 1;
}}
static void mixer_flush_state(bool force) {{ if (force) g_mixer_flushes++; }}
static void savedata_flush_on_background(void) {{ g_savedata_flushes++; }}
static _Noreturn void vm_exit(int code) {{
    g_vm_exit_calls++;
    g_vm_exit_code = code;
    longjmp(g_exit_jmp, 1);
}}

{fns}

int main(void) {{
    /* 1. Normal SDL_QUIT respects SetHookCloseApp(true). */
    input_reset_close_hook();
    input_set_close_hook(true);
    if (setjmp(g_exit_jmp) == 0) {{
        handle_quit_event();
    }}
    assert(g_vm_exit_calls == 0);
    assert(pending_close_requests == 1);
    assert(g_mixer_flushes == 0 && g_savedata_flushes == 0);

    /* 2. Direct force quit bypasses SetHookCloseApp(true), clears Ctrl-skip,
     * flushes mixer + savedata/MsgSkip, clears the quit flag, and exits(0). */
    atomic_store(&touch_ctrl_skip, true);
    input_request_force_quit();
    assert(input_is_force_quit_requested());
    assert(!atomic_load(&touch_ctrl_skip));
    assert(g_pushed_quit_events == 1);

    if (setjmp(g_exit_jmp) == 0) {{
        handle_quit_event();
        assert(0 && "handle_quit_event must call vm_exit(0)");
    }}
    assert(g_vm_exit_calls == 1 && g_vm_exit_code == 0);
    assert(g_mixer_flushes == 1 && g_savedata_flushes == 1);
    assert(!input_is_force_quit_requested());

    /* 3. Subsequent in-process launch sees clean state (no stale quit flag). */
    input_set_close_hook(true);
    pending_close_requests = 0;
    if (setjmp(g_exit_jmp) == 0) {{
        handle_quit_event();
    }}
    assert(g_vm_exit_calls == 1);
    assert(pending_close_requests == 1);

    /* 4. Clear helper cancels pending force quit (e.g. restart after quit). */
    input_request_force_quit();
    assert(input_is_force_quit_requested());
    input_clear_force_quit_request();
    assert(!input_is_force_quit_requested());

    puts("OK");
    return 0;
}}
"""
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "test_quit.c"
            exe = Path(tmp) / "test_quit"
            src.write_text(harness, encoding="utf-8")
            subprocess.run(
                ["cc", "-std=c11", "-Wall", "-Wextra", "-Wno-unused-function", str(src), "-o", str(exe)],
                check=True,
            )
            out = subprocess.check_output([str(exe)], text=True).strip()
        self.assertEqual(out, "OK")

        # Also verify modifier.c wires modifier_api_quit_game(), modifier_on_frame(),
        # session init/fini reset, and Android JNI nativeQuitGame.
        mod_src = read(XSYS4 / "src/modifier.c")
        self.assertIn("void modifier_api_quit_game(void)", mod_src)
        self.assertIn("bool modifier_api_is_quit_requested(void)", mod_src)
        on_frame = extract_c_function(mod_src, "void modifier_on_frame(")
        self.assertIn("if (modifier_api_is_quit_requested())", on_frame)
        self.assertIn("modifier_perform_clean_quit();", on_frame)
        self.assertIn("Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeQuitGame", mod_src)
        # Desktop IPC dispatchers also expose "quit" across all 3 engines.
        for ipc_file in (
            REPO / "cmake/macos/game_modifier.m",
            REPO / "cmake/linux/game_modifier_posix.c",
            REPO / "cmake/windows/game_modifier_win32.c",
        ):
            text = read(ipc_file)
            self.assertIn("modifier_api_quit_game()", text, ipc_file.name)
            self.assertIn("sys35_quit_game", text, ipc_file.name)
            self.assertIn("sys3_quit_game", text, ipc_file.name)

    def test_android_clean_quit_syncs_locks_resumes_sdl_and_arms_watchdog(self):
        overlay = read(ANDROID_SRC / "FloatingModifierOverlay.kt")
        bridge = read(ANDROID_SRC / "GameModifierBridge.kt")
        activity = read(ANDROID_SRC / "XSystem4Activity.kt")
        self.assertIn("external fun nativeQuitGame()", bridge)
        self.assertIn("fun quitGame(): Boolean", bridge)
        self.assertIn("internal fun syncLockMasksFromNativeForExit()", activity)
        self.assertIn("internal fun resumeNativeForCleanQuit()", activity)

        close_idx = overlay.index('tr("快速关闭游戏…"')
        close_block = overlay[close_idx : close_idx + 2200]
        self.assertIn("xsAct?.setCtrlSkipLatched(false)", close_block)
        self.assertIn("syncLockMasksFromNativeForExit()", close_block)
        self.assertIn("GameCatalog.clearRunningGameRoot(activity)", close_block)
        self.assertIn("detach()", close_block)
        self.assertIn("resumeNativeForCleanQuit()", close_block)
        self.assertIn("GameModifierBridge.quitGame()", close_block)
        self.assertIn("finishAndRemoveTask()", close_block)
        self.assertIn("1500L", close_block)
        self.assertLess(
            close_block.index("GameModifierBridge.quitGame()"),
            close_block.index("Process.killProcess("),
        )

        # All 3 engines implement JNI nativeQuitGame.
        self.assertIn(
            "Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeQuitGame",
            read(REPO / "xsystem35/src/alicehub_bridge.c"),
        )
        self.assertIn(
            "Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeQuitGame",
            read(REPO / "cmake/system3/system3_modifier.cpp"),
        )

    def test_ios_menu_entry_is_below_restart_and_confirms_first(self):
        view = read(IOS_APP / "ModifierView.swift")
        restart = view.index('Label("快速重启游戏"')
        close = view.index('Label("快速关闭游戏"')
        self.assertLess(restart, close)
        self.assertIn('title: localized("快速关闭游戏")', view)
        self.assertIn('message: localized("要关闭当前游戏吗？未保存的进度将会丢失。")', view)
        self.assertIn("ModifierBridge.closeGame(engine: engine)", view)
        self.assertIn("dismissForClose()", view)

        app = read(IOS_APP / "AliceHubApp.swift")
        self.assertIn("dismissForClose:", app)
        close_cb = app[app.index("dismissForClose:") : app.index("editScale:")]
        self.assertIn("weakPanel?.dismiss(animated: false)", close_cb)
        self.assertNotIn("restoreEngine", close_cb)

        bridge = read(IOS_APP / "ModifierBridge.swift")
        self.assertIn('xsystem35_modifier_apply_action("sys35_quit_game")', bridge)
        self.assertIn('alicehub_s3_apply_action("sys3_quit_game")', bridge)
        self.assertIn("alicehub_ios_quit_game()", bridge)
        platform = read(IOS_PLATFORM)
        self.assertIn("void alicehub_ios_quit_game(void)", platform)
        self.assertIn("modifier_api_quit_game();", platform)
        self.assertIn(".type = SDL_QUIT", platform)
        self.assertIn("SDL_PushEvent(&event);", platform)
        ios_strings = read(IOS_APP / "en.lproj/Localizable.strings")
        for key in ("快速关闭游戏", "要关闭当前游戏吗？未保存的进度将会丢失。"):
            self.assertIn(key, ios_strings)
        for language in ("ja", "zh-Hans"):
            table = read(IOS_APP / f"{language}.lproj" / "Localizable.strings")
            for key in ("快速关闭游戏", "要关闭当前游戏吗？未保存的进度将会丢失。"):
                self.assertIn(key, table)
        zh_hant = plistlib.loads(
            (MACOS / "Resources/zh-Hant.lproj/Localizable.strings").read_bytes()
        )
        self.assertEqual(zh_hant["快速关闭游戏"], "快速關閉遊戲")

    def test_macos_bridge_asks_the_launcher_to_stop_the_owned_process(self):
        # Generated from the iOS view/bridge; the macOS quit action must stay linked
        # to the host-side session stop (the same path as the launcher's Stop button).
        self.assertIn(
            "static func closeGame(engine: ModifierEngine) { MacModifierClient.closeGame() }",
            read(MACOS / "Shared/ModifierBridge.swift"),
        )
        self.assertIn("Label(\"快速关闭游戏\"", read(MACOS / "Shared/ModifierView.swift"))
        self.assertIn("static func closeGame()", read(MACOS / "App/MacModifierClient.swift"))
        self.assertIn("static var closeGameHandler", read(MACOS / "App/MacModifierClient.swift"))
        panel = read(MACOS / "App/MacModifierPanel.swift")
        self.assertIn("MacModifierClient.closeGameHandler =", panel)
        self.assertIn("model.stop(entry.id)", panel)
        self.assertIn("MacModifierClient.postFailure(client)", panel)
        self.assertIn("MacModifierClient.closeGame()", read(MACOS / "Scripts/modifier-pages.py"))

        sessions = read(MACOS / "App/MacGameSessions.swift")
        self.assertIn("consumeIntentionalStop", sessions)
        stop_body = sessions[sessions.index("func stop(_ id: String)") : sessions.index("func stopAll()")]
        self.assertIn("DispatchQueue.main.asyncAfter(deadline: .now() + 2.5)", stop_body)
        self.assertIn("kill(pid, SIGKILL)", stop_body)
        library = read(MACOS / "App/MacLibrary.swift")
        self.assertIn("consumeIntentionalStop(child)", library)

    def test_runtime_controls_place_restart_between_quick_save_and_mixer(self):
        for path in (IOS_APP / "ModifierView.swift", MACOS / "Shared/ModifierView.swift"):
            view = read(path)
            self.assertLess(view.index("speedAndSkipSection"), view.index("quickSaveSection"))
            self.assertLess(view.index("quickSaveSection"), view.index('Label("快速重启游戏"'))
            self.assertLess(view.index('Label("快速重启游戏"'), view.index("audioMixerSection"))

        xaml = ET.parse(WINUI / "RuntimeControlWindow.xaml")
        name = "{http://schemas.microsoft.com/winfx/2006/xaml}Name"
        controls = next(list(panel) for panel in xaml.iter()
                        if any(child.get(name) == "QuickSaveCard" for child in panel))
        names = [child.get(name) for child in controls]
        start = names.index("QuickSaveCard")
        self.assertGreater(start, 0)
        self.assertIn("SpeedSlider", [item.get(name) for item in controls[start - 1].iter()])
        self.assertEqual(names[start:start + 3], ["QuickSaveCard", "RestartGameButton", "AudioMixerCard"])

        qml = read(LINUX_DESKTOP / "qml/pages/RuntimePage.qml")
        positions = [qml.index(key) for key in ('id: speed;', 'I18n.tr("即时存档"', '重新开始游戏…', 'I18n.tr("独立混音器"')]
        self.assertEqual(positions, sorted(positions))

    def test_windows_dialog_reuses_running_game_tracker_stop(self):
        xaml = read(WINUI / "RuntimeControlWindow.xaml")
        self.assertLess(
            xaml.index('x:Name="RestartGameButton"'), xaml.index('x:Name="CloseGameButton"')
        )
        code = read(WINUI / "RuntimeControlWindow.xaml.cs")
        handler = code.index("private async void CloseGameButton_Click")
        confirm = code.index("private async Task<bool> ConfirmSessionActionAsync")
        restart = code.index("private async void RestartGameButton_Click")
        self.assertIn("new ContentDialog", code[confirm:restart])
        self.assertIn("DefaultButton = ContentDialogButton.Close", code[confirm:restart])
        self.assertIn("ContentDialogResult.Primary", code[confirm:restart])
        self.assertIn("await ConfirmSessionActionAsync(", code[restart:code.index("client.RestartGameAsync()", restart)])
        stop = code.index("RunningGameTracker.Shared.StopRunningAsync()", handler)
        self.assertIn("await ConfirmSessionActionAsync(", code[handler:stop])
        self.assertIn("CloseGameButton.Content = Strings.T(lang,", code)
        self.assertIn("要关闭当前游戏吗？未保存的进度将会丢失。", code)
        self.assertIn("現在のゲームを終了しますか？未保存のデータは失われます。", code)
        handler_body = code[handler : code.index("private void CollapseToggleButton_Click", handler)]
        self.assertIn("bool stopped = await RunningGameTracker.Shared.StopRunningAsync();", handler_body)
        self.assertIn("ShowFeedback(", handler_body)

    def test_linux_desktop_prompt_and_session_signal_reach_engine_launcher_stop(self):
        qml = read(LINUX_DESKTOP / "qml/pages/RuntimePage.qml")
        self.assertLess(
            qml.index("重新开始游戏…"), qml.index("快速关闭游戏…")
        )
        # Quick Close Game must live in a FormLayout gated only on !!page.session,
        # not inside the page.session.connected FormLayout.
        other_sep = qml.index('Kirigami.FormData.label: I18n.tr("其他"')
        pre_other = qml[qml.rindex("Kirigami.FormLayout", 0, other_sep) : other_sep]
        self.assertIn("Kirigami.FormLayout", pre_other)
        self.assertIn("enabled: !!page.session", pre_other)
        self.assertNotIn("page.session.connected", pre_other)
        close_line = qml[qml.index("快速关闭游戏…") - 40 : qml.index("快速关闭游戏…") + 160]
        self.assertIn("enabled: !!page.session", close_line)

        self.assertLess(qml.index("id: restartDialog"), qml.index("id: closeGameDialog"))
        self.assertIn("onAccepted: { if (page.session) page.session.closeGame() }", qml)
        header = read(LINUX_DESKTOP / "src/runtimecontrol.h")
        self.assertIn("Q_INVOKABLE void closeGame();", header)
        self.assertIn("void closeRequested();", header)
        self.assertIn("emit closeRequested();", read(LINUX_DESKTOP / "src/runtimecontrol.cpp"))
        launcher = read(LINUX_DESKTOP / "src/enginelauncher.cpp")
        self.assertIn("connect(session, &RuntimeSession::closeRequested, this, [this, key]() { stop(key); });", launcher)
        stop_body = launcher[launcher.index("void EngineLauncher::stop(") : launcher.index("void EngineLauncher::stopAll(")]
        self.assertNotIn("waitForFinished(", stop_body)
        self.assertIn("m_stoppingKeys.insert(gamePath);", stop_body)
        self.assertIn("QTimer::singleShot(2500", stop_body)
        self.assertIn("p->kill();", stop_body)
        self.assertIn("m_stoppingKeys.remove(key)", launcher)

    def test_web_button_confirms_then_uses_exit_to_library(self):
        html = read(WEB / "index.html")
        self.assertLess(html.index('id="btn-mod-restart"'), html.index('id="btn-mod-close"'))
        app = read(WEB / "js/app.js")
        self.assertIn("function clearModifierConfirmTimers()", app)
        self.assertIn("clearTimeout(state.modConfirmCloseTimer);", app)
        self.assertIn("clearTimeout(state.modConfirmRestartTimer);", app)
        handler = app.index("els.btnModClose?.addEventListener")
        self.assertIn("state.modConfirmClose", app[handler : handler + 900])
        self.assertIn("state.modConfirmCloseTimer = setTimeout(", app[handler : handler + 900])
        self.assertIn("await exitToLibrary();", app[handler : handler + 1200])
        i18n = read(WEB / "js/i18n.js")
        for key in ("'mod.close':", "'mod.closeConfirm':"):
            self.assertEqual(i18n.count(key), 3, key)

    def test_switch_and_steam_deck_runtime_menus_close_below_restart(self):
        system4 = read(HUB / "runtime_menu_system4.c")
        self.assertIn("RESTART_GAME, CLOSE_GAME", system4)
        self.assertIn('switch_menu_tr_lang(lang, "关闭游戏", "ゲームを終了", "Close game")', system4)
        close_s4 = system4[system4.index("action == CLOSE_GAME") : system4.index("action == FONT_SCALE")]
        self.assertIn("modifier_api_set_ctrl_skip(false);", close_s4)
        self.assertIn("modifier_api_quit_game();", close_s4)
        system35 = read(HUB / "runtime_menu_system35.c")
        self.assertIn("RESTART_GAME = 4,\n    CLOSE_GAME = 5,", system35)
        self.assertIn('xsystem35_modifier_apply_action("sys35_quit_game")', system35)
        system3 = read(HUB / "runtime_menu_system3.cpp")
        self.assertIn("RESTART_GAME = 1,\n    CLOSE_GAME = 2,", system3)
        self.assertIn('system3_modifier_apply_action("sys3_quit_game")', system3)
        for source in (system4, system35, system3):
            close_row = source.index("关闭游戏")
            window = source[close_row - 200 : close_row + 250]
            self.assertIn(".confirm = true", window)
            self.assertIn(".close_after = true", window)

    def test_engine_modifier_actions_use_the_existing_direct_quit_calls(self):
        sys35 = read(REPO / "xsystem35/src/escalayer_modifier.c")
        self.assertIn('strcmp(action, "sys35_quit_game") == 0', sys35)
        self.assertIn("pending_quit = true;", sys35)
        self.assertIn("pending_restart = false;", sys35)
        tick = sys35[sys35.index("void escalayer_modifier_tick(void)"):]
        self.assertIn("if (pending_quit)", tick)
        self.assertIn("nact_quit(false);", tick[: tick.index("if (pending_restart)")])
        sys3 = read(REPO / "cmake/system3/system3_modifier.cpp")
        self.assertIn('std::strcmp(action_spec, "sys3_quit_game") == 0', sys3)
        self.assertIn("if (g_pending_quit)", sys3)
        self.assertIn("nact->quit(0);", sys3)

    def test_ohos_napi_stop_game_wires_engine_direct_quit(self):
        napi = read(OHOS / "cpp/alicehub_ohos_napi.cpp")
        self.assertIn('"modifier_api_quit_game"', napi)
        m = re.search(r"napi_value NapiStopGame\b(.*?)^\}", napi, re.S | re.M)
        self.assertIsNotNone(m)
        body = m.group(1)
        self.assertIn("quit_game_fn()", body)
        self.assertIn('"sys35_quit_game"', body)
        self.assertIn('"sys3_quit_game"', body)


if __name__ == "__main__":
    unittest.main()
