package io.github.kichikuou.xsystem4;

import android.app.Activity;
import android.app.ActivityManager;
import android.app.AlertDialog;
import android.content.Context;
import android.content.Intent;
import android.os.Looper;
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
import org.robolectric.shadows.ShadowToast;

import java.io.File;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicReference;

import kotlin.Unit;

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

    @Test public void changedUpscalerResumesLiveWithoutRestartForSystem4AndSystem35() throws Exception {
        assertUpscalingLiveResume("Rance10.ain");
        assertUpscalingLiveResume("System39.ini");
    }

    @Test public void changedUpscalerPromptsBeforeRestartingSystem1To3() throws Exception {
        assertUpscalingRestart("ADISK.DAT");
    }

    @Test public void changedFineTuningParamResumesLiveOnSystem4AndPromptsRestartOnLegacySystem3() throws Exception {
        try (ActivityController<Activity> controller = Robolectric.buildActivity(Activity.class).setup()) {
            Activity activity = controller.get();
            Item sys4Item = game("running_tuned_sys4", "Rance10.ain");
            int pid = 9102;
            ActivityManager manager = activity.getSystemService(ActivityManager.class);
            Shadows.shadowOf(manager).setProcesses(Collections.singletonList(
                    new ActivityManager.RunningAppProcessInfo(
                            activity.getPackageName() + ":game", pid, new String[]{activity.getPackageName()})));
            GameCatalog.INSTANCE.writeRunningGameRoot(activity, sys4Item.getPath().getPath());
            GameUpscalingConfig initial = GameUpscalingConfig.forMode(GameUpscaling.FSR);
            GameUpscalingConfig tuned = new GameUpscalingConfig(
                    GameUpscaling.FSR, 120, 0, 25, 10, true, 15, 110, 100);
            GameCatalog.INSTANCE.writeRunningUpscaling(activity, initial);
            GameUpscaling.setConfig(activity, sys4Item.getPath(), tuned);

            // System 4 supports live hot-reload, so launching resumes directly without restart prompt or SIGKILL.
            assertEquals(tuned.serialize(), launchUpscaler(activity, sys4Item));
            assertNull(ShadowAlertDialog.getLatestAlertDialog());
            assertFalse(ShadowProcess.wasKilled(pid));

            // Legacy System 1-3 still requires restart confirmation when fine-tuning changes.
            Item sys13Item = game("running_tuned_sys13", "ADISK.DAT");
            GameCatalog.INSTANCE.writeRunningGameRoot(activity, sys13Item.getPath().getPath());
            GameCatalog.INSTANCE.writeRunningUpscaling(activity, initial);
            GameUpscaling.setConfig(activity, sys13Item.getPath(), tuned);
            GameCatalog.INSTANCE.launchGameItem(activity, sys13Item);
            assertNull(Shadows.shadowOf(activity).getNextStartedActivity());
            AlertDialog dialog = ShadowAlertDialog.getLatestAlertDialog();
            assertNotNull(dialog);
            assertTrue(dialog.isShowing());
            dialog.getButton(AlertDialog.BUTTON_NEGATIVE).performClick();
            assertFalse(ShadowProcess.wasKilled(pid));

            GameCatalog.INSTANCE.writeRunningUpscaling(activity, tuned);
            assertEquals(tuned.serialize(), launchUpscaler(activity, sys13Item));
            GameCatalog.INSTANCE.clearRunningGameRoot(activity);
        }
    }

    @Test public void seekBarDragDefersDiskWriteUntilTouchReleaseOrPause() throws Exception {
        Item item = game("seek_defer_game", "Rance10.ain");
        GameUpscaling.setConfig(
                org.robolectric.RuntimeEnvironment.getApplication(),
                item.getPath(),
                GameUpscalingConfig.forMode(GameUpscaling.FSR)
        );
        Intent intent = new Intent()
                .putExtra(GameUpscalingActivity.EXTRA_GAME_PATH, item.getPath().getPath())
                .putExtra(GameUpscalingActivity.EXTRA_GAME_ID, GameCatalog.ID_RANCE10)
                .putExtra(GameUpscalingActivity.EXTRA_GAME_TITLE, "Rance 10");

        try (ActivityController<GameUpscalingActivity> controller =
                     Robolectric.buildActivity(GameUpscalingActivity.class, intent).setup()) {
            GameUpscalingActivity activity = controller.get();
            SeekBar strengthSeek = activity.findViewById(R.id.upscale_strength_seek);
            TextView strengthValue = activity.findViewById(R.id.upscale_strength_value);
            SeekBar.OnSeekBarChangeListener listener =
                    org.robolectric.util.ReflectionHelpers.getField(strengthSeek, "mOnSeekBarChangeListener");
            assertNotNull(listener);

            // Dragging updates the UI label immediately but does not flush to disk mid-drag.
            listener.onStartTrackingTouch(strengthSeek);
            listener.onProgressChanged(strengthSeek, 28, true); // 28 * 5 = 140%
            assertEquals("140%", strengthValue.getText().toString());
            assertEquals(GameUpscaling.FSR.getDefaultStrength(),
                    GameUpscaling.getConfig(activity, item.getPath()).getStrength());

            // Releasing the thumb persists the updated config once.
            listener.onStopTrackingTouch(strengthSeek);
            assertEquals(140, GameUpscaling.getConfig(activity, item.getPath()).getStrength());

            // Dragging without releasing still flushes cleanly on onPause().
            listener.onProgressChanged(strengthSeek, 32, true); // 32 * 5 = 160%
            assertEquals(140, GameUpscaling.getConfig(activity, item.getPath()).getStrength());
            controller.pause();
            assertEquals(160, GameUpscaling.getConfig(activity, item.getPath()).getStrength());
        }
    }

    @Test public void gameHubPlayButtonStaysResumeForLiveUpscalingAndSwitchesToStartForLegacySystem3() throws Exception {
        Context app = org.robolectric.RuntimeEnvironment.getApplication();
        File root = AppStorage.INSTANCE.gameScanRoots(app, AppStorage.INSTANCE.gameRoots(app)).get(0);
        File sys4Dir = new File(root, "HubUpscaleLiveSys4");
        File sys13Dir = new File(root, "HubUpscaleRestartSys13");
        assertTrue(sys4Dir.exists() || sys4Dir.mkdirs());
        assertTrue(sys13Dir.exists() || sys13Dir.mkdirs());
        try {
            Files.write(new File(sys4Dir, "AliceStart.ini").toPath(),
                    "GameName = \"Rance 10\"\nCodeName = \"Rance10.ain\"\n".getBytes(java.nio.charset.StandardCharsets.UTF_8));
            Files.write(new File(sys4Dir, "Rance10.ain").toPath(), new byte[]{1});
            Files.write(new File(sys13Dir, "ADISK.DAT").toPath(), new byte[]{1, 0, 2, 0});
            Files.write(new File(sys13Dir, "ACG.DAT").toPath(), new byte[]{1});
            Files.write(new File(sys13Dir, "system3.ini").toPath(),
                    "game = rance\n".getBytes(java.nio.charset.StandardCharsets.UTF_8));

            Activity host = Robolectric.buildActivity(Activity.class).create().get();
            LauncherActivity.Companion.obtainGameList(host, true);
            ActivityManager manager = app.getSystemService(ActivityManager.class);
            Shadows.shadowOf(manager).setProcesses(Collections.singletonList(
                    new ActivityManager.RunningAppProcessInfo(
                            app.getPackageName() + ":game", 9511, new String[]{app.getPackageName()})));

            // 1. Running System 4 with changed upscaling -> Hub shows "Resume Game" (live hot-reload).
            GameCatalog.INSTANCE.writeRunningGameRoot(app, sys4Dir.getPath());
            GameCatalog.INSTANCE.writeRunningUpscaling(app, GameUpscalingConfig.DEFAULT);
            GameUpscaling.setConfig(app, sys4Dir, GameUpscalingConfig.forMode(GameUpscaling.FSR));
            Intent sys4Intent = new Intent(app, GameHubActivity.class)
                    .putExtra(GameHubActivity.EXTRA_GAME_ID, GameCatalog.ID_RANCE10)
                    .putExtra(GameHubActivity.EXTRA_GAME_PATH, sys4Dir.getPath());
            try (ActivityController<GameHubActivity> ctrl =
                         Robolectric.buildActivity(GameHubActivity.class, sys4Intent).setup()) {
                GameHubActivity hub = ctrl.get();
                Button playBtn = hub.findViewById(R.id.btn_hub_play);
                assertTrue("Expected Resume button for live-upscaling System 4, got: " + playBtn.getText(),
                        playBtn.getText().toString().contains(hub.getString(R.string.hub_btn_resume_game)));
            }

            // 2. Running Legacy System 1-3 with changed upscaling -> Hub shows "Start Game" (restart required).
            GameCatalog.INSTANCE.writeRunningGameRoot(app, sys13Dir.getPath());
            GameCatalog.INSTANCE.writeRunningUpscaling(app, GameUpscalingConfig.DEFAULT);
            GameUpscaling.setConfig(app, sys13Dir, GameUpscalingConfig.forMode(GameUpscaling.NEAREST));
            Intent sys13Intent = new Intent(app, GameHubActivity.class)
                    .putExtra(GameHubActivity.EXTRA_GAME_ID, GameCatalog.ID_RANCE1CLASSIC)
                    .putExtra(GameHubActivity.EXTRA_GAME_PATH, sys13Dir.getPath());
            try (ActivityController<GameHubActivity> ctrl =
                         Robolectric.buildActivity(GameHubActivity.class, sys13Intent).setup()) {
                GameHubActivity hub = ctrl.get();
                Button playBtn = hub.findViewById(R.id.btn_hub_play);
                assertTrue("Expected Start button for Legacy System 1-3 restart, got: " + playBtn.getText(),
                        playBtn.getText().toString().contains(hub.getString(R.string.hub_btn_start_game)));
            }
        } finally {
            GameCatalog.INSTANCE.clearRunningGameRoot(app);
            GameUpscaling.clear(app, sys4Dir);
            GameUpscaling.clear(app, sys13Dir);
            for (File dir : new File[]{sys4Dir, sys13Dir}) {
                File[] children = dir.listFiles();
                if (children != null) {
                    for (File c : children) c.delete();
                }
                dir.delete();
            }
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

    @Test public void runningNoticeIsLiveForSystem4AndSystem35AndRestartForLegacySystem3() throws Exception {
        assertRunningNoticeText("Rance10.ain", GameCatalog.ID_RANCE10, R.string.upscaling_live_notice);
        assertRunningNoticeText("System39.ini", GameCatalog.ID_ESCALAYER, R.string.upscaling_live_notice);
        assertRunningNoticeText("ADISK.DAT", GameCatalog.ID_RANCE1CLASSIC, R.string.upscaling_restart_notice);
    }

    @Test public void liveUpscalingEnvSyncAndReloadWorksForSystem4AndSystem35AndSkipsLegacySystem3() {
        assertTrue(XSystem4Activity.supportsLiveUpscalingReload(false));
        assertFalse(XSystem4Activity.supportsLiveUpscalingReload(true));

        Map<String, String> env = new LinkedHashMap<>();
        List<String> events = new ArrayList<>();
        AtomicReference<GameUpscalingConfig> writtenRunning = new AtomicReference<>();
        AtomicInteger reloadCount = new AtomicInteger();
        AtomicInteger redrawCount = new AtomicInteger();

        GameUpscalingConfig custom = new GameUpscalingConfig(
                GameUpscaling.ANIME4K, 145, 55, 25, 20, false, 15, 110, 115);
        GameUpscalingConfig applied = XSystem4Activity.applyLiveUpscalingInternal(
                false,
                custom,
                (k, v) -> {
                    env.put(k, v);
                    events.add("env:" + k);
                    return Unit.INSTANCE;
                },
                cfg -> {
                    writtenRunning.set(cfg);
                    events.add("running");
                    return Unit.INSTANCE;
                },
                () -> {
                    reloadCount.incrementAndGet();
                    events.add("reload");
                    return Unit.INSTANCE;
                },
                () -> {
                    redrawCount.incrementAndGet();
                    events.add("redraw");
                    return Unit.INSTANCE;
                });

        assertEquals(custom.normalized(), applied);
        assertEquals(custom.normalized(), writtenRunning.get());
        assertEquals(1, reloadCount.get());
        assertEquals(1, redrawCount.get());
        assertEquals(9, env.size());
        assertEquals("anime4k", env.get(GameUpscaling.ENV_MODE));
        assertEquals("145", env.get(GameUpscaling.ENV_STRENGTH));
        assertEquals("55", env.get(GameUpscaling.ENV_DEBLUR));
        assertEquals("25", env.get(GameUpscaling.ENV_EDGE_THRESHOLD));
        assertEquals("20", env.get(GameUpscaling.ENV_SOFTNESS));
        assertEquals("0", env.get(GameUpscaling.ENV_ANTI_RING));
        assertEquals("15", env.get(GameUpscaling.ENV_VIBRANCE));
        assertEquals("110", env.get(GameUpscaling.ENV_GAMMA));
        assertEquals("115", env.get(GameUpscaling.ENV_MIN_SCALE));
        int reloadIndex = events.indexOf("reload");
        assertTrue(reloadIndex >= 9);
        for (String key : XSystem4Activity.ALL_UPSCALING_ENV_KEYS) {
            assertTrue("Expected env " + key + " before reload", events.indexOf("env:" + key) < reloadIndex);
        }

        // Switching to FSR clears Anime4K-only DEBLUR env var.
        GameUpscalingConfig fsr = GameUpscalingConfig.forMode(GameUpscaling.FSR);
        XSystem4Activity.applyLiveUpscalingInternal(
                false,
                fsr,
                (k, v) -> { env.put(k, v); return Unit.INSTANCE; },
                cfg -> { writtenRunning.set(cfg); return Unit.INSTANCE; },
                () -> { reloadCount.incrementAndGet(); return Unit.INSTANCE; },
                () -> { redrawCount.incrementAndGet(); return Unit.INSTANCE; });
        assertEquals("fsr", env.get(GameUpscaling.ENV_MODE));
        assertEquals("85", env.get(GameUpscaling.ENV_STRENGTH));
        assertEquals("", env.get(GameUpscaling.ENV_DEBLUR));
        assertEquals(2, reloadCount.get());

        // Switching back to DEFAULT clears all parameter env vars.
        XSystem4Activity.applyLiveUpscalingInternal(
                false,
                GameUpscalingConfig.DEFAULT,
                (k, v) -> { env.put(k, v); return Unit.INSTANCE; },
                cfg -> { writtenRunning.set(cfg); return Unit.INSTANCE; },
                () -> { reloadCount.incrementAndGet(); return Unit.INSTANCE; },
                () -> { redrawCount.incrementAndGet(); return Unit.INSTANCE; });
        assertEquals("default", env.get(GameUpscaling.ENV_MODE));
        assertEquals("", env.get(GameUpscaling.ENV_STRENGTH));
        assertEquals("", env.get(GameUpscaling.ENV_DEBLUR));
        assertEquals("", env.get(GameUpscaling.ENV_EDGE_THRESHOLD));
        assertEquals("", env.get(GameUpscaling.ENV_SOFTNESS));
        assertEquals("", env.get(GameUpscaling.ENV_ANTI_RING));
        assertEquals("", env.get(GameUpscaling.ENV_VIBRANCE));
        assertEquals("", env.get(GameUpscaling.ENV_GAMMA));
        assertEquals("", env.get(GameUpscaling.ENV_MIN_SCALE));
        assertEquals(3, reloadCount.get());

        // Legacy System 1-3 never performs live reload.
        env.clear();
        assertNull(XSystem4Activity.applyLiveUpscalingInternal(
                true,
                custom,
                (k, v) -> { env.put(k, v); return Unit.INSTANCE; },
                cfg -> { writtenRunning.set(cfg); return Unit.INSTANCE; },
                () -> { reloadCount.incrementAndGet(); return Unit.INSTANCE; },
                () -> { redrawCount.incrementAndGet(); return Unit.INSTANCE; }));
        assertTrue(env.isEmpty());
        assertEquals(3, reloadCount.get());
    }

    @Test public void onResumeUpscalingSyncReloadsWhenConfigChangesForSystem4AndSystem35() throws Exception {
        Item sys4Item = game("resume_sys4", "Rance10.ain");
        Item sys35Item = game("resume_sys35", "System39.ini");
        Item sys13Item = game("resume_sys13", "ADISK.DAT");

        GameUpscalingConfig tuned = new GameUpscalingConfig(
                GameUpscaling.ANIME4K, 130, 50, 20, 10, true, 10, 105, 110);

        XSystem4Activity sys4 = Robolectric.buildActivity(
                XSystem4Activity.class,
                new Intent().putExtra(XSystem4Activity.EXTRA_GAME_ROOT, sys4Item.getPath().getPath())
        ).get();
        assertTrue(sys4.supportsLiveUpscaling());
        assertFalse(sys4.isSystem3xGame());
        assertFalse(sys4.reloadUpscalingFromConfig());

        GameUpscaling.setConfig(sys4, sys4Item.getPath(), tuned);
        assertTrue(sys4.reloadUpscalingFromConfig());
        assertEquals(tuned, sys4.getCurrentUpscalingConfig());
        assertEquals(tuned.serialize(), readRunningUpscalingMarker(sys4));
        assertFalse(sys4.reloadUpscalingFromConfig());

        // Verify pure sync helper fires reload callback only when disk config differs.
        AtomicInteger syncReloads = new AtomicInteger();
        Map<String, String> syncEnv = new LinkedHashMap<>();
        assertNull(XSystem4Activity.syncUpscalingFromConfigInternal(
                false,
                sys4Item.getPath(),
                tuned,
                dir -> GameUpscaling.getConfig(sys4, dir),
                (k, v) -> { syncEnv.put(k, v); return Unit.INSTANCE; },
                cfg -> Unit.INSTANCE,
                () -> { syncReloads.incrementAndGet(); return Unit.INSTANCE; },
                () -> Unit.INSTANCE));
        assertEquals(0, syncReloads.get());

        GameUpscalingConfig cas = new GameUpscalingConfig(
                GameUpscaling.CAS, 115, 0, 15, 5, false, -5, 95, 100);
        GameUpscaling.setConfig(sys4, sys4Item.getPath(), cas);
        GameUpscalingConfig synced = XSystem4Activity.syncUpscalingFromConfigInternal(
                false,
                sys4Item.getPath(),
                tuned,
                dir -> GameUpscaling.getConfig(sys4, dir),
                (k, v) -> { syncEnv.put(k, v); return Unit.INSTANCE; },
                cfg -> Unit.INSTANCE,
                () -> { syncReloads.incrementAndGet(); return Unit.INSTANCE; },
                () -> Unit.INSTANCE);
        assertEquals(cas, synced);
        assertEquals(1, syncReloads.get());
        assertEquals("cas", syncEnv.get(GameUpscaling.ENV_MODE));
        assertEquals("115", syncEnv.get(GameUpscaling.ENV_STRENGTH));
        assertEquals("", syncEnv.get(GameUpscaling.ENV_DEBLUR));

        // System 3.5-3.9 also hot-reloads on resume.
        XSystem4Activity sys35 = Robolectric.buildActivity(
                XSystem4Activity.class,
                new Intent().putExtra(XSystem4Activity.EXTRA_GAME_ROOT, sys35Item.getPath().getPath())
        ).get();
        assertTrue(sys35.supportsLiveUpscaling());
        assertTrue(sys35.isSystem3xGame());
        GameUpscaling.setConfig(sys35, sys35Item.getPath(), tuned);
        assertTrue(sys35.reloadUpscalingFromConfig());
        assertEquals(tuned, sys35.getCurrentUpscalingConfig());
        assertEquals(tuned.serialize(), readRunningUpscalingMarker(sys35));
        assertFalse(sys35.reloadUpscalingFromConfig());

        // Legacy System 1-3 stays disabled for live hot-reload.
        XSystem4Activity sys13 = Robolectric.buildActivity(
                XSystem4Activity.class,
                new Intent().putExtra(XSystem4Activity.EXTRA_GAME_ROOT, sys13Item.getPath().getPath())
        ).get();
        assertFalse(sys13.supportsLiveUpscaling());
        GameUpscaling.setConfig(sys13, sys13Item.getPath(), tuned);
        assertFalse(sys13.reloadUpscalingFromConfig());
        assertFalse(sys13.applyAndReloadUpscaling(tuned));
        assertEquals(GameUpscalingConfig.DEFAULT, sys13.getCurrentUpscalingConfig());
    }

    @Test public void inGameOverlayUpscalingSwitcherAppliesLiveForSystem4AndSystem35() throws Exception {
        Item sys4Item = game("overlay_sys4", "Rance10.ain");
        Item sys35Item = game("overlay_sys35", "System39.ini");
        Item sys13Item = game("overlay_sys13", "ADISK.DAT");

        // System 4: in-game main menu exposes Upscaling entry, 9-mode live switcher applies immediately,
        // and Fine-Tune opens GameUpscalingActivity.
        XSystem4Activity sys4 = Robolectric.buildActivity(
                XSystem4Activity.class,
                new Intent().putExtra(XSystem4Activity.EXTRA_GAME_ROOT, sys4Item.getPath().getPath())
        ).get();
        FloatingModifierOverlay sys4Overlay = new FloatingModifierOverlay(sys4);
        sys4Overlay.openMainMenu();
        AlertDialog mainMenuDlg = ShadowAlertDialog.getLatestAlertDialog();
        assertNotNull(mainMenuDlg);
        int upscaleMenuIdx = -1;
        for (int i = 0; i < mainMenuDlg.getListView().getCount(); i++) {
            String row = String.valueOf(mainMenuDlg.getListView().getItemAtPosition(i));
            if (row.contains("Upscaling") || row.contains("画面超分") || row.contains("アップスケーリング")) {
                upscaleMenuIdx = i;
                break;
            }
        }
        assertTrue("Expected Upscaling entry in System 4 in-game menu", upscaleMenuIdx >= 0);
        mainMenuDlg.getListView().performItemClick(
                mainMenuDlg.getListView().getChildAt(upscaleMenuIdx),
                upscaleMenuIdx,
                mainMenuDlg.getListView().getItemIdAtPosition(upscaleMenuIdx));
        Shadows.shadowOf(Looper.getMainLooper()).idle();

        AlertDialog sys4Dlg = ShadowAlertDialog.getLatestAlertDialog();
        assertNotNull(sys4Dlg);
        assertEquals(GameUpscaling.values().length, sys4Dlg.getListView().getCount());
        sys4Dlg.getListView().performItemClick(
                sys4Dlg.getListView().getChildAt(1), 1, sys4Dlg.getListView().getItemIdAtPosition(1));
        Shadows.shadowOf(Looper.getMainLooper()).idle();
        assertEquals(GameUpscaling.ANIME4K, GameUpscaling.getConfig(sys4, sys4Item.getPath()).getMode());
        assertEquals(GameUpscaling.ANIME4K, sys4.getCurrentUpscalingConfig().getMode());
        String sys4Toast = ShadowToast.getTextOfLatestToast();
        assertNotNull(sys4Toast);
        assertTrue("Expected live toast for System 4, got: " + sys4Toast,
                sys4Toast.contains("live") || sys4Toast.contains("实时") || sys4Toast.contains("リアルタイム"));

        // Clicking Fine-Tune opens GameUpscalingActivity for the current System 4 game dir.
        sys4Overlay.showUpscalingDialogForTest(sys4Item.getPath(), false, sys4);
        AlertDialog sys4FineDlg = ShadowAlertDialog.getLatestAlertDialog();
        assertNotNull(sys4FineDlg);
        sys4FineDlg.getButton(AlertDialog.BUTTON_NEUTRAL).performClick();
        Shadows.shadowOf(Looper.getMainLooper()).idle();
        Intent fineTuneIntent = Shadows.shadowOf(sys4).getNextStartedActivity();
        assertNotNull(fineTuneIntent);
        assertEquals(GameUpscalingActivity.class.getName(), fineTuneIntent.getComponent().getClassName());
        assertEquals(sys4Item.getPath().getPath(), fineTuneIntent.getStringExtra(GameUpscalingActivity.EXTRA_GAME_PATH));

        // System 3.5: in-game switcher also applies live.
        XSystem4Activity sys35 = Robolectric.buildActivity(
                XSystem4Activity.class,
                new Intent().putExtra(XSystem4Activity.EXTRA_GAME_ROOT, sys35Item.getPath().getPath())
        ).get();
        FloatingModifierOverlay sys35Overlay = new FloatingModifierOverlay(sys35);
        sys35Overlay.showUpscalingDialogForTest(sys35Item.getPath(), false, sys35);
        AlertDialog sys35Dlg = ShadowAlertDialog.getLatestAlertDialog();
        assertNotNull(sys35Dlg);
        sys35Dlg.getListView().performItemClick(
                sys35Dlg.getListView().getChildAt(2), 2, sys35Dlg.getListView().getItemIdAtPosition(2));
        Shadows.shadowOf(Looper.getMainLooper()).idle();
        assertEquals(GameUpscaling.FSR, GameUpscaling.getConfig(sys35, sys35Item.getPath()).getMode());
        assertEquals(GameUpscaling.FSR, sys35.getCurrentUpscalingConfig().getMode());
        String sys35Toast = ShadowToast.getTextOfLatestToast();
        assertNotNull(sys35Toast);
        assertTrue("Expected live toast for System 3.5, got: " + sys35Toast,
                sys35Toast.contains("live") || sys35Toast.contains("实时") || sys35Toast.contains("リアルタイム"));

        // Legacy System 1-3: saves config and informs restart is required.
        XSystem4Activity sys13 = Robolectric.buildActivity(
                XSystem4Activity.class,
                new Intent().putExtra(XSystem4Activity.EXTRA_GAME_ROOT, sys13Item.getPath().getPath())
        ).get();
        FloatingModifierOverlay sys13Overlay = new FloatingModifierOverlay(sys13);
        sys13Overlay.showUpscalingDialogForTest(sys13Item.getPath(), true, sys13);
        AlertDialog sys13Dlg = ShadowAlertDialog.getLatestAlertDialog();
        assertNotNull(sys13Dlg);
        sys13Dlg.getListView().performItemClick(
                sys13Dlg.getListView().getChildAt(8), 8, sys13Dlg.getListView().getItemIdAtPosition(8));
        Shadows.shadowOf(Looper.getMainLooper()).idle();
        assertEquals(GameUpscaling.NEAREST, GameUpscaling.getConfig(sys13, sys13Item.getPath()).getMode());
        assertEquals(GameUpscalingConfig.DEFAULT, sys13.getCurrentUpscalingConfig());
        String sys13Toast = ShadowToast.getTextOfLatestToast();
        assertNotNull(sys13Toast);
        assertTrue("Expected restart toast for Legacy System 3, got: " + sys13Toast,
                sys13Toast.contains("restart") || sys13Toast.contains("重启") || sys13Toast.contains("再起動"));
    }

    private String readRunningUpscalingMarker(Context context) throws Exception {
        File marker = new File(context.getFilesDir(), ".running_upscaling");
        assertTrue(marker.isFile());
        return new String(Files.readAllBytes(marker.toPath()), java.nio.charset.StandardCharsets.UTF_8).trim();
    }

    @Test public void crossProcessUpscalingFileStoreNeverWritesPrefsAndReadsLegacyPrefsFallback() throws Exception {
        try (ActivityController<Activity> controller = Robolectric.buildActivity(Activity.class).setup()) {
            Activity activity = controller.get();
            Item item = game("cross_proc", "System39.ini");
            GameUpscalingConfig custom = new GameUpscalingConfig(
                    GameUpscaling.ANIME4K, 130, 50, 20, 0, true, 10, 100, 110);

            android.content.SharedPreferences sp =
                    activity.getSharedPreferences("alicehub_settings", Context.MODE_PRIVATE);
            sp.edit().clear().putString("unrelated_pref_sentinel", "keep_me").commit();

            // Writing config persists to upscaling_config.json only and never writes alicehub_settings.
            GameUpscaling.setConfig(activity, item.getPath(), custom);
            File storeFile = new File(activity.getFilesDir(), "upscaling_config.json");
            assertTrue(storeFile.isFile());
            String prefKey = "hub_game_upscaling_" + GameUpscaling.resolveInstanceKey(activity, item.getPath());
            assertFalse("GameUpscaling must not write to SharedPreferences", sp.contains(prefKey));
            assertEquals("keep_me", sp.getString("unrelated_pref_sentinel", null));
            assertEquals(custom, GameUpscaling.getConfig(activity, item.getPath()));

            // When upscaling_config.json is absent, legacy entries in alicehub_settings are read-only fallback.
            assertTrue(storeFile.delete());
            sp.edit().putString(prefKey, custom.serialize()).commit();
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

    private void assertUpscalingLiveResume(String entry) throws Exception {
        try (ActivityController<Activity> controller = Robolectric.buildActivity(Activity.class).setup()) {
            Activity activity = controller.get();
            Item item = game("running_live_" + entry.replace('.', '_'), entry);
            String key = LinkedGameStorage.resolveSaveDirBaseName(activity, item.getPath());
            int pid = 8125;
            ActivityManager manager = activity.getSystemService(ActivityManager.class);
            Shadows.shadowOf(manager).setProcesses(Collections.singletonList(
                    new ActivityManager.RunningAppProcessInfo(
                            activity.getPackageName() + ":game", pid, new String[]{activity.getPackageName()})));
            GameCatalog.INSTANCE.writeRunningGameRoot(activity, item.getPath().getPath());
            GameCatalog.INSTANCE.writeRunningUpscaling(activity, GameUpscaling.DEFAULT);
            GameUpscaling.set(activity, key, GameUpscaling.NEAREST);

            assertEquals("nearest", launchUpscaler(activity, item));
            assertNull(ShadowAlertDialog.getLatestAlertDialog());
            assertFalse(ShadowProcess.wasKilled(pid));
            GameCatalog.INSTANCE.clearRunningGameRoot(activity);
            assertNull(GameCatalog.INSTANCE.getRunningGameState(activity).getUpscaling());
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
