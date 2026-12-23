package io.github.kichikuou.xsystem4;

import android.app.Activity;
import android.app.ActivityManager;
import android.app.AlertDialog;
import android.content.Intent;

import org.json.JSONObject;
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
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.Collections;

import static org.junit.Assert.*;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
public class RunningGameTargetFpsTest {
    private static final int GAME_PID = 8123;
    @Rule public final TemporaryFolder temp = new TemporaryFolder();

    private Item runningGame(Activity activity, String entry) throws Exception {
        ActivityManager manager = activity.getSystemService(ActivityManager.class);
        Shadows.shadowOf(manager).setProcesses(Collections.singletonList(
                new ActivityManager.RunningAppProcessInfo(
                        activity.getPackageName() + ":game", GAME_PID, new String[]{activity.getPackageName()})));
        File root = temp.newFolder(entry + "-game");
        Files.write(new File(root, entry).toPath(), new byte[]{1});
        if (entry.equals("ADISK.DAT")) {
            Files.write(new File(root, "ACG.DAT").toPath(), new byte[]{1});
            assertTrue(GameCatalog.INSTANCE.isLegacySystem3GameDir(root));
        }
        GameCatalog.INSTANCE.writeRunningGameRoot(activity, root.getPath());
        return new Item("Test", root, temp.getRoot(), temp.getRoot(), null, null);
    }

    private static File marker(Activity activity) {
        return new File(activity.getFilesDir(), ".running_target_fps");
    }

    private static void setRate(Activity activity, int global, String legacyGameKey) throws Exception {
        JSONObject config = new JSONObject().put("target_fps", global);
        if (legacyGameKey != null) {
            config.put("game_target_fps", new JSONObject().put(legacyGameKey, 60));
        }
        Files.write(new File(activity.getFilesDir(), "developer_settings.json").toPath(),
                config.toString().getBytes(StandardCharsets.UTF_8));
    }

    @Test public void changedGlobalRateRequiresConfirmationForEveryEngine() throws Exception {
        try (ActivityController<Activity> controller = Robolectric.buildActivity(Activity.class).setup()) {
            Activity activity = controller.get();
            for (String entry : new String[]{"Rance10.ain", "System39.ini", "ADISK.DAT"}) {
                Item item = runningGame(activity, entry);
                String key = GameFontSettings.INSTANCE.gameKey(activity, item.getPath());
                GameCatalog.INSTANCE.writeRunningTargetFps(activity, 60);
                setRate(activity, 120, key);
                GameCatalog.INSTANCE.launchGameItem(activity, item);
                assertNull(entry, Shadows.shadowOf(activity).getNextStartedActivity());
                AlertDialog dialog = ShadowAlertDialog.getLatestAlertDialog();
                assertNotNull(entry, dialog);
                assertTrue(dialog.isShowing());
                assertFalse(ShadowProcess.wasKilled(GAME_PID));
                dialog.getButton(AlertDialog.BUTTON_NEGATIVE).performClick();
                assertFalse(ShadowProcess.wasKilled(GAME_PID));
                assertNull(Shadows.shadowOf(activity).getNextStartedActivity());
            }
        }
    }

    @Test public void staleGameRateAndMissingLegacyMarkerDoNotPromptForRestart() throws Exception {
        try (ActivityController<Activity> controller = Robolectric.buildActivity(Activity.class).setup()) {
            Activity activity = controller.get();
            Item item = runningGame(activity, "Rance10.ain");
            String key = GameFontSettings.INSTANCE.gameKey(activity, item.getPath());
            setRate(activity, 120, key);
            for (String stored : new String[]{null, "invalid", "143", "120"}) {
                if (stored != null) Files.write(marker(activity).toPath(), stored.getBytes(StandardCharsets.UTF_8));
                GameCatalog.INSTANCE.launchGameItem(activity, item);
                Intent intent = Shadows.shadowOf(activity).getNextStartedActivity();
                assertNotNull(intent);
                assertEquals(key, intent.getStringExtra(XSystem4Activity.EXTRA_INSTANCE_KEY));
                assertNull(ShadowAlertDialog.getLatestAlertDialog());
            }

            // Saving the settings drops the obsolete game key without changing the cap.
            setRate(activity, 120, null);
            GameCatalog.INSTANCE.launchGameItem(activity, item);
            assertNotNull(Shadows.shadowOf(activity).getNextStartedActivity());
            assertNull(ShadowAlertDialog.getLatestAlertDialog());

            // A valid 144 FPS marker must prompt when the global setting changes.
            Files.write(marker(activity).toPath(), "144".getBytes(StandardCharsets.UTF_8));
            setRate(activity, 90, null);
            GameCatalog.INSTANCE.launchGameItem(activity, item);
            assertNull(Shadows.shadowOf(activity).getNextStartedActivity());
            assertTrue(ShadowAlertDialog.getLatestAlertDialog().isShowing());
            assertFalse(ShadowProcess.wasKilled(GAME_PID));
            GameCatalog.INSTANCE.clearRunningGameRoot(activity);
            assertFalse(marker(activity).exists());
        }
    }
}
