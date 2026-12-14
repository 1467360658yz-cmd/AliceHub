package io.github.kichikuou.xsystem4;

import android.app.Activity;
import android.app.ActivityManager;
import android.app.AlertDialog;
import android.content.Intent;
import android.view.View;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.SeekBar;
import android.widget.Switch;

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
import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import java.util.Map;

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

    @Test public void configSerializationPresetsAndEnvMapRoundTrip() {
        assertEquals("default", GameUpscalingConfig.DEFAULT.serialize());
        assertEquals("anime4k", GameUpscalingConfig.forMode(GameUpscaling.ANIME4K).serialize());
        assertEquals("cas", GameUpscalingConfig.forMode(GameUpscaling.CAS).serialize());
        assertEquals("lanczos", GameUpscalingConfig.forMode(GameUpscaling.LANCZOS).serialize());
        assertEquals("nearest", GameUpscalingConfig.forMode(GameUpscaling.NEAREST).serialize());

        GameUpscalingConfig custom = new GameUpscalingConfig(GameUpscaling.ANIME4K, 145, 55, false, 110);
        String wire = custom.serialize();
        assertTrue(wire.startsWith("anime4k;"));
        assertEquals(custom, GameUpscalingConfig.parse(wire));

        Map<String, String> env = custom.toEnvironmentMap();
        assertEquals("anime4k", env.get(GameUpscaling.ENV_MODE));
        assertEquals("145", env.get(GameUpscaling.ENV_STRENGTH));
        assertEquals("55", env.get(GameUpscaling.ENV_DEBLUR));
        assertEquals("0", env.get(GameUpscaling.ENV_ANTI_RING));
        assertEquals("110", env.get(GameUpscaling.ENV_MIN_SCALE));

        GameUpscalingConfig clamped = new GameUpscalingConfig(GameUpscaling.CAS, 999, 80, true, 50).normalized();
        assertEquals(200, clamped.getStrength());
        assertEquals(0, clamped.getDeblur());
        assertFalse(clamped.getAntiRinging());
        assertEquals(100, clamped.getMinScalePercent());

        for (GameUpscalingPreset preset : GameUpscalingPreset.values()) {
            GameUpscalingConfig parsed = GameUpscalingConfig.parse(preset.getConfig().serialize());
            assertEquals(preset.getConfig().normalized(), parsed);
            assertEquals(preset, parsed.matchingPreset());
        }
    }

    @Test public void sameNamedInstallationsKeepSeparateLaunchSettings() throws Exception {
        try (ActivityController<Activity> controller = Robolectric.buildActivity(Activity.class).setup()) {
            Activity activity = controller.get();
            Item first = game("first", "Rance10.ain");
            Item second = game("second", "Rance10.ain");
            String firstKey = LinkedGameStorage.resolveSaveDirBaseName(activity, first.getPath());
            String secondKey = LinkedGameStorage.resolveSaveDirBaseName(activity, second.getPath());
            assertNotEquals(firstKey, secondKey);

            GameUpscaling.set(activity, firstKey, GameUpscaling.ANIME4K);
            assertEquals("anime4k", launchUpscaler(activity, first));
            assertEquals("default", launchUpscaler(activity, second));

            GameUpscaling.set(activity, secondKey, GameUpscaling.CAS);
            GameUpscaling.set(activity, firstKey, GameUpscaling.DEFAULT);
            assertEquals("default", launchUpscaler(activity, first));
            assertEquals("cas", launchUpscaler(activity, second));
        }
    }

    @Test public void sameNamedManagedInstallsInDifferentRootsStayIsolated() throws Exception {
        try (ActivityController<Activity> controller = Robolectric.buildActivity(Activity.class).setup()) {
            Activity activity = controller.get();
            File rootA = temp.newFolder("managed_ext");
            File rootB = temp.newFolder("managed_int");
            File dirA = new File(rootA, "Rance10");
            File dirB = new File(rootB, "Rance10");
            assertTrue(dirA.mkdirs());
            assertTrue(dirB.mkdirs());
            List<File> managedRoots = Arrays.asList(rootA, rootB);

            String keyA = GameUpscaling.resolveInstanceKey(activity, dirA, managedRoots);
            String keyB = GameUpscaling.resolveInstanceKey(activity, dirB, managedRoots);
            assertNotEquals(keyA, keyB);

            GameUpscalingConfig cfgA = new GameUpscalingConfig(GameUpscaling.ANIME4K, 130, 50, true, 110);
            GameUpscalingConfig cfgB = new GameUpscalingConfig(GameUpscaling.CAS, 95, 0, false, 100);
            GameUpscaling.setConfig(activity, dirA, cfgA, managedRoots);
            assertEquals(cfgA, GameUpscaling.getConfig(activity, dirA, managedRoots));
            assertEquals(GameUpscalingConfig.DEFAULT, GameUpscaling.getConfig(activity, dirB, managedRoots));

            GameUpscaling.setConfig(activity, dirB, cfgB, managedRoots);
            assertEquals(cfgA, GameUpscaling.getConfig(activity, dirA, managedRoots));
            assertEquals(cfgB, GameUpscaling.getConfig(activity, dirB, managedRoots));

            GameUpscaling.clear(activity, dirA, managedRoots);
            assertEquals(GameUpscalingConfig.DEFAULT, GameUpscaling.getConfig(activity, dirA, managedRoots));
            assertEquals(cfgB, GameUpscaling.getConfig(activity, dirB, managedRoots));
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

    @Test public void changedFineTuningParamPromptsRestart() throws Exception {
        try (ActivityController<Activity> controller = Robolectric.buildActivity(Activity.class).setup()) {
            Activity activity = controller.get();
            Item item = game("running_tuned", "Rance10.ain");
            int pid = 9102;
            ActivityManager manager = activity.getSystemService(ActivityManager.class);
            Shadows.shadowOf(manager).setProcesses(Collections.singletonList(
                    new ActivityManager.RunningAppProcessInfo(
                            activity.getPackageName() + ":game", pid, new String[]{activity.getPackageName()})));
            GameCatalog.INSTANCE.writeRunningGameRoot(activity, item.getPath().getPath());
            GameUpscalingConfig initial = GameUpscalingConfig.forMode(GameUpscaling.ANIME4K);
            GameUpscalingConfig tuned = new GameUpscalingConfig(GameUpscaling.ANIME4K, 150, 40, true, 120);
            GameCatalog.INSTANCE.writeRunningUpscaling(activity, initial);
            GameUpscaling.setConfig(activity, item.getPath(), tuned);

            GameCatalog.INSTANCE.launchGameItem(activity, item);
            assertNull(Shadows.shadowOf(activity).getNextStartedActivity());
            AlertDialog dialog = ShadowAlertDialog.getLatestAlertDialog();
            assertNotNull(dialog);
            assertTrue(dialog.isShowing());
            dialog.getButton(AlertDialog.BUTTON_NEGATIVE).performClick();

            GameCatalog.INSTANCE.writeRunningUpscaling(activity, tuned);
            assertEquals(tuned.serialize(), launchUpscaler(activity, item));
            GameCatalog.INSTANCE.clearRunningGameRoot(activity);
        }
    }

    @Test public void standaloneUpscalingActivityPersistsPresetsAndControls() throws Exception {
        Item item = game("ui_game", "Rance10.ain");
        Intent intent = new Intent()
                .putExtra(GameUpscalingActivity.EXTRA_GAME_PATH, item.getPath().getPath())
                .putExtra(GameUpscalingActivity.EXTRA_GAME_ID, GameCatalog.ID_RANCE10)
                .putExtra(GameUpscalingActivity.EXTRA_GAME_TITLE, "Rance 10");

        try (ActivityController<GameUpscalingActivity> controller =
                     Robolectric.buildActivity(GameUpscalingActivity.class, intent).setup()) {
            GameUpscalingActivity activity = controller.get();

            // Initially DEFAULT: tuning card is hidden.
            assertEquals(View.GONE, activity.findViewById(R.id.upscale_tuning_card).getVisibility());

            // Click the "Crisp Lines" preset (index 2).
            LinearLayout presetsRow = activity.findViewById(R.id.upscale_presets_row);
            assertEquals(GameUpscalingPreset.values().length, presetsRow.getChildCount());
            presetsRow.getChildAt(2).performClick();

            assertEquals(GameUpscalingPreset.ANIME_CRISP.getConfig(), GameUpscaling.getConfig(activity, item.getPath()));
            assertEquals(View.VISIBLE, activity.findViewById(R.id.upscale_tuning_card).getVisibility());
            assertEquals(View.VISIBLE, activity.findViewById(R.id.upscale_deblur_group).getVisibility());

            // Toggle anti-ringing switch off and verify persistence.
            Switch antiRing = activity.findViewById(R.id.upscale_antiring_switch);
            assertTrue(antiRing.isChecked());
            antiRing.setChecked(false);
            assertFalse(GameUpscaling.getConfig(activity, item.getPath()).getAntiRinging());

            // Click CAS algorithm row (index 2: DEFAULT=0, ANIME4K=1, CAS=2).
            LinearLayout modeCard = activity.findViewById(R.id.upscale_mode_card);
            assertEquals(GameUpscaling.values().length, modeCard.getChildCount());
            modeCard.getChildAt(2).performClick();
            assertEquals(GameUpscaling.CAS, GameUpscaling.getConfig(activity, item.getPath()).getMode());
            assertEquals(View.GONE, activity.findViewById(R.id.upscale_deblur_group).getVisibility());
            assertEquals(View.GONE, activity.findViewById(R.id.upscale_antiring_group).getVisibility());

            // Adjust strength slider via SeekBar listener and restore default.
            SeekBar strengthSeek = activity.findViewById(R.id.upscale_strength_seek);
            assertEquals(15, strengthSeek.getProgress()); // 75 / 5 = 15

            Button disableBtn = activity.findViewById(R.id.btn_upscale_disable);
            assertTrue(disableBtn.isEnabled());
            disableBtn.performClick();
            assertEquals(GameUpscalingConfig.DEFAULT, GameUpscaling.getConfig(activity, item.getPath()));
            assertEquals(View.GONE, activity.findViewById(R.id.upscale_tuning_card).getVisibility());
        }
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
            GameUpscaling.set(activity, key, GameUpscaling.NEAREST);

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
