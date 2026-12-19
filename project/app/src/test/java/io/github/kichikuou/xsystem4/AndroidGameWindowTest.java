package io.github.kichikuou.xsystem4;

import android.app.ActivityManager;
import android.app.AlertDialog;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.os.Looper;

import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.Shadows;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowAlertDialog;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.Collections;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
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

    private static void write(File file, String text) throws Exception {
        File parent = file.getParentFile();
        if (parent != null) parent.mkdirs();
        Files.write(file.toPath(), text.getBytes(StandardCharsets.UTF_8));
    }
}
