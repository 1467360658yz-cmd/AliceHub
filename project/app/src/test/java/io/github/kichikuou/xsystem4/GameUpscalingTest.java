package io.github.kichikuou.xsystem4;

import android.app.Activity;
import android.app.ActivityManager;
import android.app.AlertDialog;
import android.content.Intent;

import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.Shadows;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowAlertDialog;
import org.robolectric.shadows.ShadowProcess;

import java.io.File;
import java.nio.file.Files;
import java.util.Collections;

import static org.junit.Assert.*;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
public class GameUpscalingTest {
    @Rule public final TemporaryFolder temp = new TemporaryFolder();

    private Item game(String parent, String entry) throws Exception {
        File root = temp.newFolder(parent, "game");
        Files.write(new File(root, entry).toPath(), new byte[]{1});
        if (entry.equals("ADISK.DAT")) {
            Files.write(new File(root, "ACG.DAT").toPath(), new byte[]{1});
            assertTrue(GameCatalog.INSTANCE.isLegacySystem3GameDir(root));
        } else if (entry.equals("System39.ini")) {
            assertTrue(GameCatalog.INSTANCE.isSystem3xGameDir(root));
            assertFalse(GameCatalog.INSTANCE.isLegacySystem3GameDir(root));
        }
        return new Item("Test", root, temp.getRoot(), temp.getRoot(), null, null);
    }

    private String launchUpscaler(Activity activity, Item item) {
        GameCatalog.INSTANCE.launchGameItem(activity, item);
        Intent intent = Shadows.shadowOf(activity).getNextStartedActivity();
        assertNotNull(intent);
        return intent.getStringExtra(XSystem4Activity.EXTRA_UPSCALING);
    }

    @Test public void sameNamedInstallationsKeepSeparateLaunchSettings() throws Exception {
        try (ActivityController<Activity> controller = Robolectric.buildActivity(Activity.class).setup()) {
            Activity activity = controller.get();
            Item first = game("first", "Rance10.ain");
            Item second = game("second", "Rance10.ain");
            String firstKey = LinkedGameStorage.resolveSaveDirBaseName(activity, first.getPath());
            String secondKey = LinkedGameStorage.resolveSaveDirBaseName(activity, second.getPath());
            assertNotEquals(firstKey, secondKey);

            GameUpscaling.Companion.set(activity, firstKey, GameUpscaling.ANIME4K);
            assertEquals("anime4k", launchUpscaler(activity, first));
            assertEquals("default", launchUpscaler(activity, second));

            GameUpscaling.Companion.set(activity, secondKey, GameUpscaling.LANCZOS);
            GameUpscaling.Companion.set(activity, firstKey, GameUpscaling.DEFAULT);
            assertEquals("default", launchUpscaler(activity, first));
            assertEquals("lanczos", launchUpscaler(activity, second));
        }
    }

    @Test public void changedUpscalerPromptsBeforeRestartingSystem4() throws Exception {
        assertUpscalingRestart("Rance10.ain");
    }

    @Test public void changedUpscalerPromptsBeforeRestartingSystem35To39() throws Exception {
        assertUpscalingRestart("System39.ini");
    }

    @Test public void changedUpscalerPromptsBeforeRestartingSystem1To3() throws Exception {
        assertUpscalingRestart("ADISK.DAT");
    }

    private void assertUpscalingRestart(String entry) throws Exception {
        try (ActivityController<Activity> controller = Robolectric.buildActivity(Activity.class).setup()) {
            Activity activity = controller.get();
            Item item = game("running", entry);
            String key = LinkedGameStorage.resolveSaveDirBaseName(activity, item.getPath());
            int pid = 8124;
            ActivityManager manager = activity.getSystemService(ActivityManager.class);
            Shadows.shadowOf(manager).setProcesses(Collections.singletonList(
                    new ActivityManager.RunningAppProcessInfo(
                            activity.getPackageName() + ":game", pid, new String[]{activity.getPackageName()})));
            GameCatalog.INSTANCE.writeRunningGameRoot(activity, item.getPath().getPath());
            GameCatalog.INSTANCE.writeRunningUpscaling(activity, GameUpscaling.DEFAULT);
            GameUpscaling.Companion.set(activity, key, GameUpscaling.NEAREST);

            GameCatalog.INSTANCE.launchGameItem(activity, item);
            assertNull(Shadows.shadowOf(activity).getNextStartedActivity());
            AlertDialog dialog = ShadowAlertDialog.getLatestAlertDialog();
            assertNotNull(dialog);
            assertTrue(dialog.isShowing());
            assertFalse(ShadowProcess.wasKilled(pid));
            dialog.getButton(AlertDialog.BUTTON_NEGATIVE).performClick();
            assertFalse(ShadowProcess.wasKilled(pid));

            GameCatalog.INSTANCE.writeRunningUpscaling(activity, GameUpscaling.NEAREST);
            assertEquals("nearest", launchUpscaler(activity, item));
            GameCatalog.INSTANCE.clearRunningGameRoot(activity);
            assertNull(GameCatalog.INSTANCE.getRunningGameState(activity).getUpscaling());
        }
    }
}
