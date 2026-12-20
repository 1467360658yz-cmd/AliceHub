package io.github.kichikuou.xsystem4;

import android.app.ActivityManager;
import android.app.AlertDialog;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.os.Looper;
import android.widget.Button;

import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.Shadows;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowAlertDialog;
import org.robolectric.shadows.ShadowProcess;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.Collections;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
public class AndroidGameWindowTest {
    @Rule
    public TemporaryFolder tmp = new TemporaryFolder();

    @Test
    public void gameActivityUsesItsOwnTaskForRecentsAndMultiWindow() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        ActivityInfo game = context.getPackageManager().getActivityInfo(
                new ComponentName(context, XSystem4Activity.class), 0);
        ActivityInfo launcher = context.getPackageManager().getActivityInfo(
                new ComponentName(context, LauncherActivity.class), 0);

        assertEquals(context.getPackageName() + ".game", game.taskAffinity);
        assertNotEquals(launcher.taskAffinity, game.taskAffinity);
        assertEquals(ActivityInfo.LAUNCH_SINGLE_TASK, game.launchMode);
        assertTrue((game.flags & ActivityInfo.FLAG_AUTO_REMOVE_FROM_RECENTS) != 0);
    }

    @Test
    public void launchingGameOpensItInASeparateReusableTask() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        File gameDir = tmp.newFolder("WindowGame");
        write(new File(gameDir, "System40.ini"),
                "GameName = \"Window Test\"\nCodeName = \"Test.ain\"\n");
        write(new File(gameDir, "Test.ain"), "x");

        Item item = Item.Companion.fromDirectory(gameDir, tmp.getRoot(), context);
        GameHubActivity activity = Robolectric.buildActivity(GameHubActivity.class).create().get();
        ActivityManager manager = activity.getSystemService(ActivityManager.class);
        try {
            // Fresh launch clears any dead-process game task/icicle before booting the new session.
            GameCatalog.INSTANCE.launchGameItem(activity, item);
            Intent fresh = Shadows.shadowOf(activity).getNextStartedActivity();
            assertNotNull(fresh);
            assertTrue((fresh.getFlags() & Intent.FLAG_ACTIVITY_NEW_TASK) != 0);
            assertTrue((fresh.getFlags() & Intent.FLAG_ACTIVITY_CLEAR_TASK) != 0);
            assertFalse((fresh.getFlags() & Intent.FLAG_ACTIVITY_MULTIPLE_TASK) != 0);

            // Resuming the already-running unchanged session reuses the existing task without clearing it.
            Shadows.shadowOf(manager).setProcesses(Collections.singletonList(
                    new ActivityManager.RunningAppProcessInfo(
                            activity.getPackageName() + ":game", 9140,
                            new String[]{activity.getPackageName()})));
            GameCatalog.INSTANCE.writeRunningGameRoot(activity, gameDir.getPath());

            GameCatalog.INSTANCE.launchGameItem(activity, item);
            Intent resumed = Shadows.shadowOf(activity).getNextStartedActivity();
            assertNotNull(resumed);
            assertTrue((resumed.getFlags() & Intent.FLAG_ACTIVITY_NEW_TASK) != 0);
            assertTrue((resumed.getFlags() & Intent.FLAG_ACTIVITY_SINGLE_TOP) != 0);
            assertFalse((resumed.getFlags() & Intent.FLAG_ACTIVITY_CLEAR_TASK) != 0);
            assertFalse((resumed.getFlags() & Intent.FLAG_ACTIVITY_MULTIPLE_TASK) != 0);
        } finally {
            GameCatalog.INSTANCE.clearRunningGameRoot(activity);
            Shadows.shadowOf(manager).setProcesses(Collections.emptyList());
        }
    }

    @Test
    public void switchingRunningGameClearsStaleGameTaskBeforeStartingNextGame() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        File gameADir = tmp.newFolder("WindowGameA");
        File gameBDir = tmp.newFolder("WindowGameB");
        write(new File(gameADir, "System40.ini"),
                "GameName = \"Window A\"\nCodeName = \"A.ain\"\n");
        write(new File(gameADir, "A.ain"), "x");
        write(new File(gameBDir, "System40.ini"),
                "GameName = \"Window B\"\nCodeName = \"B.ain\"\n");
        write(new File(gameBDir, "B.ain"), "x");

        Item itemB = Item.Companion.fromDirectory(gameBDir, tmp.getRoot(), context);
        GameHubActivity activity = Robolectric.buildActivity(GameHubActivity.class).create().get();
        ActivityManager manager = activity.getSystemService(ActivityManager.class);
        try {
            Shadows.shadowOf(manager).setProcesses(Collections.singletonList(
                    new ActivityManager.RunningAppProcessInfo(
                            activity.getPackageName() + ":game", 9141,
                            new String[]{activity.getPackageName()})));
            GameCatalog.INSTANCE.writeRunningGameRoot(activity, gameADir.getPath());

            GameCatalog.INSTANCE.launchGameItem(activity, itemB);
            AlertDialog confirm = ShadowAlertDialog.getLatestAlertDialog();
            assertNotNull(confirm);
            // Simulate :game exiting right as the switch is confirmed.
            Shadows.shadowOf(manager).setProcesses(Collections.emptyList());
            confirm.getButton(AlertDialog.BUTTON_POSITIVE).performClick();
            Shadows.shadowOf(Looper.getMainLooper()).idle();

            Intent switched = Shadows.shadowOf(activity).getNextStartedActivity();
            assertNotNull(switched);
            assertEquals(gameBDir.getPath(), switched.getStringExtra(XSystem4Activity.EXTRA_GAME_ROOT));
            assertTrue((switched.getFlags() & Intent.FLAG_ACTIVITY_NEW_TASK) != 0);
            assertTrue((switched.getFlags() & Intent.FLAG_ACTIVITY_CLEAR_TASK) != 0);
        } finally {
            GameCatalog.INSTANCE.clearRunningGameRoot(activity);
            Shadows.shadowOf(manager).setProcesses(Collections.emptyList());
        }
    }

    @Test
    public void gameHubUpdatesRunningStateOnExitBroadcastWhilePausedInMultiWindow() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        File gamesRoot = new File(context.getFilesDir(), "games");
        File gameDir = new File(gamesRoot, "Rance10");
        write(new File(gameDir, "AliceStart.ini"),
                "GameName = \"Rance 10\"\nCodeName = \"Rance10.ain\"\n");
        write(new File(gameDir, "Rance10.ain"), "x");

        try (ActivityController<SettingsActivity> seedCtrl =
                     Robolectric.buildActivity(SettingsActivity.class).setup()) {
            LauncherActivity.Companion.obtainGameList(seedCtrl.get(), true);
        }

        ActivityManager manager = context.getSystemService(ActivityManager.class);
        Shadows.shadowOf(manager).setProcesses(Collections.singletonList(
                new ActivityManager.RunningAppProcessInfo(
                        context.getPackageName() + ":game", 9240,
                        new String[]{context.getPackageName()})));
        GameCatalog.INSTANCE.writeRunningGameRoot(context, gameDir.getPath());

        Intent hubIntent = new Intent(context, GameHubActivity.class);
        hubIntent.putExtra(GameHubActivity.EXTRA_GAME_ID, GameCatalog.ID_RANCE10);
        hubIntent.putExtra(GameHubActivity.EXTRA_GAME_PATH, gameDir.getPath());

        try (ActivityController<GameHubActivity> controller =
                     Robolectric.buildActivity(GameHubActivity.class, hubIntent).setup()) {
            GameHubActivity hub = controller.get();
            Shadows.shadowOf(Looper.getMainLooper()).idle();

            Button playBtn = hub.findViewById(R.id.btn_hub_play);
            assertTrue("Expected Resume Game label while running, got: " + playBtn.getText(),
                    playBtn.getText().toString().contains(hub.getString(R.string.hub_btn_resume_game)));

            // Simulate split-screen / independent game window taking focus: Hub is paused but still started/visible.
            controller.pause();
            GameCatalog.INSTANCE.clearRunningGameRoot(context);
            context.sendBroadcast(
                    new Intent(GameCatalog.ACTION_GAME_PROCESS_EXITED).setPackage(context.getPackageName()));
            Shadows.shadowOf(Looper.getMainLooper()).idle();

            assertTrue("Paused-but-started Hub must switch from Running to Start on exit broadcast, got: " + playBtn.getText(),
                    playBtn.getText().toString().contains(hub.getString(R.string.hub_btn_start_game)));

            // Stopping the Hub must unregister the receiver cleanly.
            controller.stop();
        } finally {
            GameCatalog.INSTANCE.clearRunningGameRoot(context);
            Shadows.shadowOf(manager).setProcesses(Collections.emptyList());
        }
    }

    @Test
    public void launcherUpdatesRunningStateOnExitBroadcastWhilePausedInMultiWindow() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        AppSettings.INSTANCE.completeOnboarding(context, false);
        File gamesRoot = new File(context.getFilesDir(), "games");
        File gameDir = new File(gamesRoot, "Rance10");
        write(new File(gameDir, "AliceStart.ini"),
                "GameName = \"Rance 10\"\nCodeName = \"Rance10.ain\"\n");
        write(new File(gameDir, "Rance10.ain"), "x");

        try (ActivityController<SettingsActivity> seedCtrl =
                     Robolectric.buildActivity(SettingsActivity.class).setup()) {
            LauncherActivity.Companion.obtainGameList(seedCtrl.get(), true);
        }

        ActivityManager manager = context.getSystemService(ActivityManager.class);
        Shadows.shadowOf(manager).setProcesses(Collections.singletonList(
                new ActivityManager.RunningAppProcessInfo(
                        context.getPackageName() + ":game", 9241,
                        new String[]{context.getPackageName()})));
        GameCatalog.INSTANCE.writeRunningGameRoot(context, gameDir.getPath());

        try (ActivityController<LauncherActivity> controller =
                     Robolectric.buildActivity(LauncherActivity.class).setup()) {
            LauncherActivity launcher = controller.get();
            Shadows.shadowOf(Looper.getMainLooper()).idle();

            java.lang.reflect.Field lastRunningField =
                    LauncherActivity.class.getDeclaredField("lastRenderedRunningRoot");
            lastRunningField.setAccessible(true);
            assertEquals(gameDir.getPath(), lastRunningField.get(launcher));

            // Simulate multi-window focus moving to :game: Launcher is paused but still started.
            controller.pause();
            GameCatalog.INSTANCE.clearRunningGameRoot(context);
            context.sendBroadcast(
                    new Intent(GameCatalog.ACTION_GAME_PROCESS_EXITED).setPackage(context.getPackageName()));
            Shadows.shadowOf(Looper.getMainLooper()).idle();

            assertEquals(null, lastRunningField.get(launcher));
            controller.stop();
        } finally {
            GameCatalog.INSTANCE.clearRunningGameRoot(context);
            Shadows.shadowOf(manager).setProcesses(Collections.emptyList());
        }
    }

    @Test
    public void startingGameAgainAfterDismissedTaskKillsStaleProcessBeforeRelaunch() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        File gameDir = tmp.newFolder("DismissedWindowGame");
        write(new File(gameDir, "System40.ini"),
                "GameName = \"Dismissed Window Test\"\nCodeName = \"Test.ain\"\n");
        write(new File(gameDir, "Test.ain"), "x");
        Item item = Item.Companion.fromDirectory(gameDir, tmp.getRoot(), context);
        GameHubActivity activity = Robolectric.buildActivity(GameHubActivity.class).create().get();
        ActivityManager manager = activity.getSystemService(ActivityManager.class);
        int pid = 9242;
        try {
            Shadows.shadowOf(manager).setProcesses(Collections.singletonList(
                    new ActivityManager.RunningAppProcessInfo(
                            activity.getPackageName() + ":game", pid,
                            new String[]{activity.getPackageName()})));
            // XSystem4Activity.onDestroy() has already cleared its markers and notified the hub,
            // so the button says Start while the :game process itself is still alive.
            GameCatalog.INSTANCE.clearRunningGameRoot(activity);

            GameCatalog.INSTANCE.launchGameItem(activity, item);

            assertTrue("Relaunch must actively kill a live :game process without a running marker",
                    ShadowProcess.wasKilled(pid));
            assertNull("The replacement task must wait for the stale process to exit",
                    Shadows.shadowOf(activity).getNextStartedActivity());

            Shadows.shadowOf(manager).setProcesses(Collections.emptyList());
            Shadows.shadowOf(Looper.getMainLooper()).idleFor(100, TimeUnit.MILLISECONDS);
            Intent relaunched = Shadows.shadowOf(activity).getNextStartedActivity();
            assertNotNull("The replacement game should start once the stale process exits", relaunched);
            assertEquals(gameDir.getPath(), relaunched.getStringExtra(XSystem4Activity.EXTRA_GAME_ROOT));
            assertTrue((relaunched.getFlags() & Intent.FLAG_ACTIVITY_CLEAR_TASK) != 0);
        } finally {
            GameCatalog.INSTANCE.clearRunningGameRoot(activity);
            Shadows.shadowOf(manager).setProcesses(Collections.emptyList());
        }
    }

    @Test
    public void sdlDestroyWatchdogKillsGameProcessWhenNativeThreadStaysAlive() throws Exception {
        CountDownLatch started = new CountDownLatch(1);
        Thread stuckSdlThread = new Thread(() -> {
            started.countDown();
            try {
                Thread.sleep(60_000L);
            } catch (InterruptedException ignored) {
                Thread.currentThread().interrupt();
            }
        });
        stuckSdlThread.setDaemon(true);
        stuckSdlThread.start();
        assertTrue(started.await(1, TimeUnit.SECONDS));
        try {
            int pid = android.os.Process.myPid();
            Thread watchdog = XSystem4Activity.armSdlDestroyWatchdog(stuckSdlThread, 40L);
            assertNotNull(watchdog);
            watchdog.join(2_000L);
            assertFalse(watchdog.isAlive());
            assertTrue("The watchdog must force-kill the :game process after the join times out",
                    ShadowProcess.wasKilled(pid));
        } finally {
            stuckSdlThread.interrupt();
            stuckSdlThread.join(1_000L);
        }
    }

    @Test
    public void sdlDestroyWatchdogDoesNotKillAfterNativeThreadExits() throws Exception {
        CountDownLatch started = new CountDownLatch(1);
        CountDownLatch release = new CountDownLatch(1);
        Thread sdlThread = new Thread(() -> {
            started.countDown();
            try {
                release.await();
            } catch (InterruptedException ignored) {
                Thread.currentThread().interrupt();
            }
        });
        sdlThread.start();
        assertTrue(started.await(1, TimeUnit.SECONDS));
        int pid = android.os.Process.myPid();
        Thread watchdog = XSystem4Activity.armSdlDestroyWatchdog(sdlThread, 5_000L);
        assertNotNull(watchdog);
        release.countDown();
        sdlThread.join(1_000L);
        watchdog.join(1_000L);
        assertFalse(watchdog.isAlive());
        assertFalse("A native thread which exits in time must not trigger a force-kill",
                ShadowProcess.wasKilled(pid));
    }

    @Test
    public void sdlDestroyWatchdogIgnoresMissingOrDeadThread() throws Exception {
        int pid = android.os.Process.myPid();
        assertNull(XSystem4Activity.armSdlDestroyWatchdog(null, 10L));
        Thread finished = new Thread(() -> {});
        finished.start();
        finished.join(1_000L);
        assertNull(XSystem4Activity.armSdlDestroyWatchdog(finished, 10L));
        assertFalse(ShadowProcess.wasKilled(pid));
    }

    private static void write(File file, String text) throws Exception {
        File parent = file.getParentFile();
        if (parent != null) parent.mkdirs();
        Files.write(file.toPath(), text.getBytes(StandardCharsets.UTF_8));
    }
}
