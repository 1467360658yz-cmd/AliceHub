"""Regression guards for dismissing AliceHub's dedicated Android game task."""

import unittest
from pathlib import Path


REPO = Path(__file__).resolve().parents[3]
ANDROID_SRC = REPO / "project/app/src/main/java/io/github/kichikuou/xsystem4"


class AndroidGameTaskDismissalRegressionTests(unittest.TestCase):
    def test_destroy_wakes_sdl_before_joining_and_still_has_force_exit_fallback(self):
        activity = (ANDROID_SRC / "XSystem4Activity.kt").read_text(encoding="utf-8")
        destroy_start = activity.index("    override fun onDestroy() {")
        destroy_end = activity.index("    override fun onUnhandledMessage(", destroy_start)
        destroy = activity[destroy_start:destroy_end]

        self.assertIn("val sdlThread = mSDLThread", destroy)
        quit_game = destroy.index("GameModifierBridge.quitGame()")
        wake = destroy.index("resumeNativeForCleanQuit()")
        super_destroy = destroy.index("super.onDestroy()")
        self.assertLess(quit_game, wake)
        self.assertLess(wake, super_destroy)
        self.assertIn("armSdlDestroyWatchdog(sdlThread)", destroy[wake:super_destroy])
        self.assertGreater(
            destroy.index("Process.killProcess(Process.myPid())", super_destroy),
            super_destroy,
        )

    def test_messagebox_short_circuits_while_destroying_to_avoid_join_deadlock(self):
        activity = (ANDROID_SRC / "XSystem4Activity.kt").read_text(encoding="utf-8")
        show_start = activity.index("    override fun messageboxShowMessageBox(")
        create_start = activity.index("    override fun messageboxCreateAndShow(", show_start)
        show_body = activity[show_start:create_start]
        create_body = activity[create_start : create_start + 300]

        self.assertIn("if (isDestroying || isFinishing || isDestroyed)", show_body)
        self.assertIn("while (!messageboxDone && !isDestroying && !isFinishing && !isDestroyed)", show_body)
        self.assertIn("if (isDestroying || isFinishing || isDestroyed)", create_body)

    def test_destroy_watchdog_waits_then_kills_only_a_stuck_sdl_thread(self):
        activity = (ANDROID_SRC / "XSystem4Activity.kt").read_text(encoding="utf-8")
        self.assertIn("private const val SDL_DESTROY_WATCHDOG_MS = 1500L", activity)
        helper_start = activity.index("internal fun armSdlDestroyWatchdog(")
        helper = activity[helper_start : activity.index("@JvmStatic", helper_start)]

        self.assertIn("if (sdlThread == null || !sdlThread.isAlive) return null", helper)
        self.assertIn("sdlThread.join(timeoutMs.coerceAtLeast(1L))", helper)
        self.assertIn("if (sdlThread.isAlive)", helper)
        self.assertIn("Process.killProcess(Process.myPid())", helper)

    def test_markerless_game_process_is_killed_before_relaunch_wait(self):
        catalog = (ANDROID_SRC / "GameCatalog.kt").read_text(encoding="utf-8")
        branch_start = catalog.index("if (running && runningRoot == null)")
        branch = catalog[branch_start : catalog.index("if (!running)", branch_start)]

        self.assertIn("killRunningGameProcess(activity)", branch)
        self.assertLess(
            branch.index("killRunningGameProcess(activity)"),
            branch.index("waitForGameProcessExit("),
        )


if __name__ == "__main__":
    unittest.main()
