package io.github.kichikuou.xsystem4;

import android.app.Activity;
import android.app.ActivityManager;
import android.app.AlertDialog;
import android.content.Context;
import android.content.Intent;
import android.view.View;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.SeekBar;
import android.widget.Switch;
import android.widget.TextView;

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
        for (GameUpscaling mode : GameUpscaling.values()) {
            assertEquals(mode.getKey(), GameUpscalingConfig.forMode(mode).serialize());
        }

        GameUpscalingConfig custom = new GameUpscalingConfig(
                GameUpscaling.ANIME4K, 145, 55, 25, 20, false, 15, 110, 115);
        String wire = custom.serialize();
        assertTrue(wire.startsWith("anime4k;"));
        assertEquals(custom, GameUpscalingConfig.parse(wire));

        Map<String, String> env = custom.toEnvironmentMap();
        assertEquals("anime4k", env.get(GameUpscaling.ENV_MODE));
        assertEquals("145", env.get(GameUpscaling.ENV_STRENGTH));
        assertEquals("55", env.get(GameUpscaling.ENV_DEBLUR));
        assertEquals("25", env.get(GameUpscaling.ENV_EDGE_THRESHOLD));
        assertEquals("20", env.get(GameUpscaling.ENV_SOFTNESS));
        assertEquals("0", env.get(GameUpscaling.ENV_ANTI_RING));
        assertEquals("15", env.get(GameUpscaling.ENV_VIBRANCE));
        assertEquals("110", env.get(GameUpscaling.ENV_GAMMA));
        assertEquals("115", env.get(GameUpscaling.ENV_MIN_SCALE));

        GameUpscalingConfig clamped = new GameUpscalingConfig(
                GameUpscaling.FSR, 999, 80, 150, -20, true, -99, 250, 50).normalized();
        assertEquals(200, clamped.getStrength());
        assertEquals(0, clamped.getDeblur());
        assertEquals(100, clamped.getEdgeThreshold());
        assertEquals(0, clamped.getSoftness());
        assertTrue(clamped.getAntiRinging());
        assertEquals(-50, clamped.getVibrance());
        assertEquals(130, clamped.getGammaPercent());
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

            GameUpscaling.set(activity, firstKey, GameUpscaling.FSR);
            assertEquals("fsr", launchUpscaler(activity, first));
            assertEquals("default", launchUpscaler(activity, second));

            GameUpscaling.set(activity, secondKey, GameUpscaling.XBRZ);
            GameUpscaling.set(activity, firstKey, GameUpscaling.DEFAULT);
            assertEquals("default", launchUpscaler(activity, first));
            assertEquals("xbrz", launchUpscaler(activity, second));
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

            GameUpscalingConfig cfgA = new GameUpscalingConfig(
                    GameUpscaling.ANIME4K, 130, 50, 20, 10, true, 10, 105, 110);
            GameUpscalingConfig cfgB = new GameUpscalingConfig(
                    GameUpscaling.CATMULL_ROM, 25, 0, 0, 15, true, -10, 95, 100);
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
            GameUpscalingConfig initial = GameUpscalingConfig.forMode(GameUpscaling.FSR);
            GameUpscalingConfig tuned = new GameUpscalingConfig(
                    GameUpscaling.FSR, 120, 0, 25, 10, true, 15, 110, 100);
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

    @Test public void standaloneUpscalingActivityPersistsPresetsAlgorithmsAndTuning() throws Exception {
        Item item = game("ui_game", "Rance10.ain");
        Intent intent = new Intent()
                .putExtra(GameUpscalingActivity.EXTRA_GAME_PATH, item.getPath().getPath())
                .putExtra(GameUpscalingActivity.EXTRA_GAME_ID, GameCatalog.ID_RANCE10)
                .putExtra(GameUpscalingActivity.EXTRA_GAME_TITLE, "Rance 10");

        try (ActivityController<GameUpscalingActivity> controller =
                     Robolectric.buildActivity(GameUpscalingActivity.class, intent).setup()) {
            GameUpscalingActivity activity = controller.get();

            // Initially DEFAULT: tuning & tone cards are hidden.
            assertEquals(View.GONE, activity.findViewById(R.id.upscale_tuning_card).getVisibility());
            assertEquals(View.GONE, activity.findViewById(R.id.upscale_tone_card).getVisibility());

            // Click the "FSR Ultra" preset (index 3).
            LinearLayout presetsRow = activity.findViewById(R.id.upscale_presets_row);
            assertEquals(GameUpscalingPreset.values().length, presetsRow.getChildCount());
            presetsRow.getChildAt(3).performClick();

            assertEquals(GameUpscalingPreset.FSR_ULTRA.getConfig(), GameUpscaling.getConfig(activity, item.getPath()));
            assertEquals(View.VISIBLE, activity.findViewById(R.id.upscale_tuning_card).getVisibility());
            assertEquals(View.VISIBLE, activity.findViewById(R.id.upscale_tone_card).getVisibility());
            assertEquals(View.VISIBLE, activity.findViewById(R.id.upscale_edge_group).getVisibility());
            assertEquals(View.VISIBLE, activity.findViewById(R.id.upscale_softness_group).getVisibility());
            assertEquals(View.GONE, activity.findViewById(R.id.upscale_deblur_group).getVisibility());

            // Toggle anti-ringing switch off and verify persistence.
            Switch antiRing = activity.findViewById(R.id.upscale_antiring_switch);
            assertTrue(antiRing.isChecked());
            antiRing.setChecked(false);
            assertFalse(GameUpscaling.getConfig(activity, item.getPath()).getAntiRinging());

            // Click xBR algorithm row (index 6: DEFAULT=0, ANIME4K=1, FSR=2, CAS=3, LANCZOS=4, CATMULL_ROM=5, XBRZ=6).
            LinearLayout modeCard = activity.findViewById(R.id.upscale_mode_card);
            assertEquals(GameUpscaling.values().length, modeCard.getChildCount());
            modeCard.getChildAt(6).performClick();
            assertEquals(GameUpscaling.XBRZ, GameUpscaling.getConfig(activity, item.getPath()).getMode());
            assertEquals(View.VISIBLE, activity.findViewById(R.id.upscale_edge_group).getVisibility());
            assertEquals(View.GONE, activity.findViewById(R.id.upscale_antiring_group).getVisibility());

            SeekBar edgeSeek = activity.findViewById(R.id.upscale_edge_seek);
            assertEquals(4, edgeSeek.getProgress()); // 20 / 5 = 4
            SeekBar vibranceSeek = activity.findViewById(R.id.upscale_vibrance_seek);
            assertEquals(10, vibranceSeek.getProgress()); // (0 - (-50)) / 5 = 10
            SeekBar gammaSeek = activity.findViewById(R.id.upscale_gamma_seek);
            assertEquals(6, gammaSeek.getProgress()); // (100 - 70) / 5 = 6

            Button disableBtn = activity.findViewById(R.id.btn_upscale_disable);
            assertTrue(disableBtn.isEnabled());
            disableBtn.performClick();
            assertEquals(GameUpscalingConfig.DEFAULT, GameUpscaling.getConfig(activity, item.getPath()));
            assertEquals(View.GONE, activity.findViewById(R.id.upscale_tuning_card).getVisibility());
            assertEquals(View.GONE, activity.findViewById(R.id.upscale_tone_card).getVisibility());
        }
    }

    @Test public void runningNoticeIsLiveForSystem35AndRestartForSystem4AndSystem3() throws Exception {
        assertRunningNoticeText("System39.ini", GameCatalog.ID_ESCALAYER, R.string.upscaling_live_notice);
        assertRunningNoticeText("Rance10.ain", GameCatalog.ID_RANCE10, R.string.upscaling_restart_notice);
        assertRunningNoticeText("ADISK.DAT", GameCatalog.ID_RANCE1CLASSIC, R.string.upscaling_restart_notice);
    }

    @Test public void crossProcessUpscalingFileStorePersistsAndFallsBackToPrefs() throws Exception {
        try (ActivityController<Activity> controller = Robolectric.buildActivity(Activity.class).setup()) {
            Activity activity = controller.get();
            Item item = game("cross_proc", "System39.ini");
            GameUpscalingConfig custom = new GameUpscalingConfig(
                    GameUpscaling.ANIME4K, 130, 50, 20, 0, true, 10, 100, 110);
            GameUpscaling.setConfig(activity, item.getPath(), custom);

            File storeFile = new File(activity.getFilesDir(), "upscaling_config.json");
            assertTrue(storeFile.isFile());

            // Clearing SharedPreferences simulates another process reading fresh state from disk.
            activity.getSharedPreferences("alicehub_settings", Context.MODE_PRIVATE).edit().clear().commit();
            assertEquals(custom, GameUpscaling.getConfig(activity, item.getPath()));

            // Re-save to repopulate SharedPreferences, then delete JSON file to verify prefs fallback.
            GameUpscaling.setConfig(activity, item.getPath(), custom);
            assertTrue(storeFile.delete());
            assertEquals(custom, GameUpscaling.getConfig(activity, item.getPath()));
        }
    }

    private void assertRunningNoticeText(String entry, String gameId, int expectedNoticeRes) throws Exception {
        Item item = game("notice_" + gameId, entry);
        Intent intent = new Intent()
                .putExtra(GameUpscalingActivity.EXTRA_GAME_PATH, item.getPath().getPath())
                .putExtra(GameUpscalingActivity.EXTRA_GAME_ID, gameId)
                .putExtra(GameUpscalingActivity.EXTRA_GAME_TITLE, "Test");
        try (ActivityController<GameUpscalingActivity> controller =
                     Robolectric.buildActivity(GameUpscalingActivity.class, intent).create()) {
            GameUpscalingActivity activity = controller.get();
            int pid = 9410;
            ActivityManager manager = activity.getSystemService(ActivityManager.class);
            Shadows.shadowOf(manager).setProcesses(Collections.singletonList(
                    new ActivityManager.RunningAppProcessInfo(
                            activity.getPackageName() + ":game", pid, new String[]{activity.getPackageName()})));
            GameCatalog.INSTANCE.writeRunningGameRoot(activity, item.getPath().getPath());
            GameCatalog.INSTANCE.writeRunningUpscaling(activity, GameUpscalingConfig.DEFAULT);
            controller.start().resume();

            TextView notice = activity.findViewById(R.id.upscale_restart_banner);
            assertEquals(View.GONE, notice.getVisibility());

            LinearLayout modeCard = activity.findViewById(R.id.upscale_mode_card);
            modeCard.getChildAt(1).performClick(); // Anime4K
            assertEquals(View.VISIBLE, notice.getVisibility());
            assertEquals(activity.getString(expectedNoticeRes), notice.getText().toString());

            GameCatalog.INSTANCE.clearRunningGameRoot(activity);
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
