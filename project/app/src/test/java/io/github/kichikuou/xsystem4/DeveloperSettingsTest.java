package io.github.kichikuou.xsystem4;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.LinearLayout;
import android.widget.Switch;
import android.widget.TextView;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.Shadows;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.ConscryptMode;
import org.robolectric.shadows.ShadowActivity;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
@ConscryptMode(ConscryptMode.Mode.OFF)
public class DeveloperSettingsTest {

    @Test
    public void configPersistsNormalizesAndParsesExtraArgs() {
        Context context = RuntimeEnvironment.getApplication();
        DeveloperConfig.INSTANCE.reset(context);

        DeveloperConfig.Config saved = DeveloperConfig.INSTANCE.save(
                context,
                new DeveloperConfig.Config(
                        true,
                        true,
                        true,
                        true,
                        true,
                        99, // clamped to 5
                        true,
                        true,
                        true,
                        "OFF",
                        "opensles",
                        "SOFTWARE",
                        "JSON",
                        "  --msgskip-delay 50 --label \"hello world\" 'single arg'  "
                )
        );
        assertEquals(5, saved.getXsystem35DebugLevel());
        assertEquals(DeveloperConfig.VSYNC_OFF, saved.getVsyncOverride());
        assertEquals(DeveloperConfig.AUDIO_OPENSLES, saved.getAudioDriverOverride());
        assertEquals(DeveloperConfig.RENDERER_SOFTWARE, saved.getSys35RendererOverride());
        assertEquals(DeveloperConfig.SAVE_FORMAT_JSON, saved.getSys4SaveFormatOverride());

        DeveloperConfig.Config reloaded = DeveloperConfig.INSTANCE.load(context);
        assertEquals(saved, reloaded);
        assertTrue(reloaded.hasAnyNonDefaultOption());
        assertTrue(reloaded.activeOverrideTags().contains("FULL_LOG"));
        assertTrue(reloaded.activeOverrideTags().contains("FORCE_RGBA_FBO"));

        List<String> tokens = DeveloperConfig.INSTANCE.parseExtraArgs(reloaded.getExtraEngineArgs());
        assertEquals(
                Arrays.asList("--msgskip-delay", "50", "--label", "hello world", "single arg"),
                tokens
        );

        // Full log elevates default level 0 -> 4 automatically across all engines.
        DeveloperConfig.Config fullLogOnly = new DeveloperConfig.Config(
                true, false, false, false, false, 0,
                false, false, false,
                DeveloperConfig.VSYNC_AUTO, DeveloperConfig.AUDIO_AUTO,
                DeveloperConfig.RENDERER_AUTO, DeveloperConfig.SAVE_FORMAT_RSM, ""
        );
        assertEquals(4, fullLogOnly.effectiveXsystem35DebugLevel());
        assertEquals(4, fullLogOnly.effectiveEngineLogLevel());

        // Unified engine log level mapping: 1=Error, 2=Warn, 3=Info, 4=Debug, 5=Verbose.
        DeveloperConfig.Config errorOnly = new DeveloperConfig.Config(
                false, false, false, false, false, 1,
                false, false, false,
                DeveloperConfig.VSYNC_AUTO, DeveloperConfig.AUDIO_AUTO,
                DeveloperConfig.RENDERER_AUTO, DeveloperConfig.SAVE_FORMAT_RSM, ""
        );
        assertEquals(1, errorOnly.effectiveEngineLogLevel());
        assertEquals(0, errorOnly.effectiveXsystem35DebugLevel());

        DeveloperConfig.Config infoLv = new DeveloperConfig.Config(
                false, false, false, false, false, 3,
                false, false, false,
                DeveloperConfig.VSYNC_AUTO, DeveloperConfig.AUDIO_AUTO,
                DeveloperConfig.RENDERER_AUTO, DeveloperConfig.SAVE_FORMAT_RSM, ""
        );
        assertEquals(3, infoLv.effectiveEngineLogLevel());
        assertEquals(2, infoLv.effectiveXsystem35DebugLevel());

        DeveloperConfig.INSTANCE.reset(context);
        assertFalse(DeveloperConfig.INSTANCE.load(context).hasAnyNonDefaultOption());
    }

    @Test
    public void launchArgBuildersApplyDeveloperOverrides() {
        DeveloperConfig.Config cfg = new DeveloperConfig.Config(
                true, true, true, true, true, 0,
                true, true, true,
                DeveloperConfig.VSYNC_OFF,
                DeveloperConfig.AUDIO_ANDROID,
                DeveloperConfig.RENDERER_SOFTWARE,
                DeveloperConfig.SAVE_FORMAT_JSON,
                "--msgskip-delay 40"
        );

        assertEquals("json", XSystem4Activity.resolveSystem4SaveFormat(cfg));

        List<String> sys4Args = new ArrayList<>();
        XSystem4Activity.appendDeveloperSystem4Args(sys4Args, cfg);
        assertEquals(Arrays.asList("--echo-message", "--msgskip-delay", "40"), sys4Args);

        List<String> sys35Args = new ArrayList<>();
        XSystem4Activity.appendDeveloperSystem35Args(sys35Args, cfg);
        assertEquals(
                Arrays.asList("-debuglv", "4", "-renderer", "software", "--msgskip-delay", "40"),
                sys35Args
        );
    }

    @Test
    public void loggerAppendsReadsClearsAndBuildsDiagnosticBundle() {
        Context context = RuntimeEnvironment.getApplication();
        DeveloperLogger.INSTANCE.clearDebugLogs(context);
        assertFalse(DeveloperLogger.INSTANCE.stats(context).getExists());

        DeveloperLogger.INSTANCE.appendLine(context, "TestTag", "INFO", "hello full log line 1");
        DeveloperLogger.INSTANCE.appendLine(context, "TestTag", "WARN", "second line");

        DeveloperLogger.LogStats stats = DeveloperLogger.INSTANCE.stats(context);
        assertTrue(stats.getExists());
        assertEquals(2, stats.getActiveLines());

        String text = DeveloperLogger.INSTANCE.readFullLogText(context, 64 * 1024);
        assertTrue(text.contains("[INFO/TestTag]"));
        assertTrue(text.contains("hello full log line 1"));
        assertTrue(text.contains("second line"));

        String bundle = DeveloperLogger.INSTANCE.buildDiagnosticBundleText(context, false);
        assertTrue(bundle.contains("AliceHub Diagnostic Bundle"));
        assertTrue(bundle.contains("hello full log line 1"));

        int deleted = DeveloperLogger.INSTANCE.clearDebugLogs(context);
        assertEquals(1, deleted);
        assertFalse(DeveloperLogger.INSTANCE.stats(context).getExists());
    }

    @Test
    public void settingsActivityPlacesDeveloperSettingsBelowErrorLogAndLaunchesActivity() {
        try (ActivityController<SettingsActivity> controller =
                     Robolectric.buildActivity(SettingsActivity.class).setup()) {
            SettingsActivity activity = controller.get();
            ViewGroup aboutCard = activity.findViewById(R.id.settings_about_card);
            View errBtn = activity.findViewById(R.id.btn_settings_error_log);
            View devBtn = activity.findViewById(R.id.btn_settings_developer);
            assertNotNull(devBtn);
            assertEquals(aboutCard.indexOfChild(errBtn) + 1, aboutCard.indexOfChild(devBtn));

            devBtn.performClick();
            Intent started = Shadows.shadowOf(activity).getNextStartedActivity();
            assertNotNull(started);
            assertEquals(DeveloperSettingsActivity.class.getName(), started.getComponent().getClassName());
        }
    }

    @Test
    public void developerSettingsActivityTogglesOptionsAndRendersEnvRows() {
        Context context = RuntimeEnvironment.getApplication();
        DeveloperConfig.INSTANCE.reset(context);
        try (ActivityController<DeveloperSettingsActivity> controller =
                     Robolectric.buildActivity(DeveloperSettingsActivity.class).setup()) {
            DeveloperSettingsActivity activity = controller.get();
            assertNotNull(activity.findViewById(R.id.dev_scroll_view));

            Switch fullLog = activity.findViewById(R.id.switch_dev_full_log);
            Switch perfHud = activity.findViewById(R.id.switch_dev_perf_hud);
            assertFalse(fullLog.isChecked());
            assertFalse(perfHud.isChecked());

            activity.findViewById(R.id.row_dev_full_log).performClick();
            activity.findViewById(R.id.row_dev_perf_hud).performClick();
            assertTrue(fullLog.isChecked());
            assertTrue(perfHud.isChecked());

            DeveloperConfig.Config persisted = DeveloperConfig.INSTANCE.load(context);
            assertTrue(persisted.getFullLogEnabled());
            assertTrue(persisted.getShowPerfHud());

            LinearLayout envContainer = activity.findViewById(R.id.dev_env_snapshot);
            assertNotNull(envContainer);
            assertEquals(5, envContainer.getChildCount());
        } finally {
            DeveloperConfig.INSTANCE.reset(context);
            DeveloperLogger.INSTANCE.clearDebugLogs(context);
        }
    }

    @Test
    public void changingDeveloperSettingWhileGameRunsShowsRestartToast() {
        Context context = RuntimeEnvironment.getApplication();
        DeveloperConfig.INSTANCE.reset(context);
        try (ActivityController<DeveloperSettingsActivity> controller =
                     Robolectric.buildActivity(DeveloperSettingsActivity.class).setup()) {
            DeveloperSettingsActivity activity = controller.get();
            android.app.ActivityManager manager = activity.getSystemService(android.app.ActivityManager.class);
            Shadows.shadowOf(manager).setProcesses(java.util.Collections.singletonList(
                    new android.app.ActivityManager.RunningAppProcessInfo(
                            activity.getPackageName() + ":game", 9134,
                            new String[]{activity.getPackageName()})));
            org.robolectric.shadows.ShadowToast.reset();

            activity.findViewById(R.id.row_dev_full_log).performClick();

            assertEquals(activity.getString(R.string.game_restart_required_toast),
                    org.robolectric.shadows.ShadowToast.getTextOfLatestToast());
        } finally {
            DeveloperConfig.INSTANCE.reset(context);
            DeveloperLogger.INSTANCE.clearDebugLogs(context);
        }
    }

    @Test
    public void fullLogUsesPrivateFilesDirAndLogcatKeepsNewestLines() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        java.io.File logFile = DeveloperLogger.INSTANCE.fullLogFile(context);
        assertEquals(context.getFilesDir().getCanonicalFile(), logFile.getParentFile().getCanonicalFile());

        StringBuilder fakeLogcat = new StringBuilder();
        for (int i = 1; i <= 50; i++) {
            fakeLogcat.append("line-").append(i).append("-payload-0123456789\n");
        }
        java.io.BufferedReader reader = new java.io.BufferedReader(new java.io.StringReader(fakeLogcat.toString()));
        String tail = DeveloperLogger.INSTANCE.readTailLinesBounded$app_debug(reader, 120);
        assertFalse("Oldest line must be evicted", tail.contains("line-1-"));
        assertTrue("Newest line must be preserved", tail.contains("line-50-"));
    }

    @Test
    public void developerTestErrorDoesNotOverwriteRealLastErrorLog() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        java.io.File realLog = new java.io.File(context.getFilesDir(), "last_error.log");
        String sentinel = "REAL CRASH LOG SENTINEL 12345\n";
        java.nio.file.Files.write(realLog.toPath(), sentinel.getBytes(java.nio.charset.StandardCharsets.UTF_8));
        try {
            ErrorReportKit.ReportData testReport = ErrorReportKit.INSTANCE.buildDeveloperTestReport(context);
            assertTrue(testReport.getExportText().contains("DEVELOPER DIAGNOSTIC TEST"));
            String after = new String(
                    java.nio.file.Files.readAllBytes(realLog.toPath()),
                    java.nio.charset.StandardCharsets.UTF_8
            );
            assertEquals("Existing last_error.log must remain untouched", sentinel, after);
        } finally {
            realLog.delete();
        }
    }

    @Test
    public void jsonDebugSaveIsFlaggedAsXSystem4Only() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        java.io.File tmpDir = new java.io.File(context.getCacheDir(), "dev_review_test_" + System.nanoTime());
        assertTrue(tmpDir.mkdirs());
        try {
            java.io.File jsonSave = new java.io.File(tmpDir, "Save01.asd");
            java.nio.file.Files.write(
                    jsonSave.toPath(),
                    "{\n  \"key\": \"test\",\n  \"globals\": []\n}".getBytes(java.nio.charset.StandardCharsets.UTF_8)
            );
            assertTrue(GameModifierBridge.INSTANCE.isJsonDebugSaveFile(jsonSave));
            assertTrue(GameModifierBridge.INSTANCE.hasXSystem4OnlyState(jsonSave));

            java.io.File binSave = new java.io.File(tmpDir, "Save02.asd");
            java.nio.file.Files.write(binSave.toPath(), new byte[] { 'R', 'S', 'M', 0, 14, 0, 0, 0 });
            assertFalse(GameModifierBridge.INSTANCE.isJsonDebugSaveFile(binSave));
        } finally {
            for (java.io.File f : tmpDir.listFiles()) {
                f.delete();
            }
            tmpDir.delete();
        }
    }

    @Test
    public void developerSettingsOpensSystem4RenderTest() {
        try (ActivityController<DeveloperSettingsActivity> controller =
                     Robolectric.buildActivity(DeveloperSettingsActivity.class).setup()) {
            DeveloperSettingsActivity activity = controller.get();
            activity.findViewById(R.id.row_dev_render_test).performClick();
            Intent started = Shadows.shadowOf(activity).getNextStartedActivity();
            assertNotNull(started);
            assertEquals(RenderTestActivity.class.getName(), started.getComponent().getClassName());
        }
    }

    private static void assertRenderLoad(RenderTestActivity activity, int selected, int sprites) {
        assertTrue(activity.findViewById(R.id.render_test_preview).getClipToOutline());
        assertEquals(activity.getString(R.string.dev_render_test_count, sprites),
                activity.<TextView>findViewById(R.id.render_test_count).getText().toString());
        for (int id : new int[]{R.id.render_test_light, R.id.render_test_normal, R.id.render_test_stress}) {
            TextView option = activity.findViewById(id);
            assertEquals(id == selected, option.isSelected());
            String label = option.getText().toString();
            assertTrue(label, label.matches("[^\\p{Nd}\\r\\n]+"));
        }
    }

    private static int startRenderTest(RenderTestActivity activity, int height, int sprites) {
        View start = activity.findViewById(R.id.render_test_start);
        assertTrue(start.isEnabled());
        start.performClick();
        assertFalse(start.isEnabled());
        ShadowActivity.IntentForResult run =
                Shadows.shadowOf(activity).getNextStartedActivityForResult();
        assertNotNull(run);
        assertEquals(System4RenderActivity.class.getName(), run.intent.getComponent().getClassName());
        assertEquals(height, run.intent.getIntExtra(System4RenderActivity.EXTRA_HEIGHT, -1));
        assertEquals(sprites, run.intent.getIntExtra(System4RenderActivity.EXTRA_SPRITES, -1));
        return run.requestCode;
    }

    @Test
    @Config(qualifiers = "port")
    public void renderTestDefaultsAndCancellationAllowRetryWithDifferentLoad() {
        try (ActivityController<RenderTestActivity> controller =
                     Robolectric.buildActivity(RenderTestActivity.class).setup()) {
            RenderTestActivity activity = controller.get();
            assertEquals(View.GONE, activity.findViewById(R.id.render_test_result).getVisibility());
            assertTrue(activity.findViewById(R.id.render_test_720p).isSelected());
            assertRenderLoad(activity, R.id.render_test_normal, 96);
            int request = startRenderTest(activity, 720, 96);
            activity.onActivityResult(request, Activity.RESULT_CANCELED, null);
            assertEquals(View.VISIBLE, activity.findViewById(R.id.render_test_interrupted).getVisibility());
            assertEquals(View.GONE, activity.findViewById(R.id.render_test_result).getVisibility());

            activity.findViewById(R.id.render_test_1080p).performClick();
            activity.findViewById(R.id.render_test_light).performClick();
            assertRenderLoad(activity, R.id.render_test_light, 24);
            controller.recreate();
            activity = controller.get();
            assertRenderLoad(activity, R.id.render_test_light, 24);
            assertTrue(activity.findViewById(R.id.render_test_1080p).isSelected());
            request = startRenderTest(activity, 1080, 24);
            activity.onActivityResult(request, Activity.RESULT_OK, null);
            assertEquals(View.VISIBLE, activity.findViewById(R.id.render_test_interrupted).getVisibility());
            assertTrue(activity.findViewById(R.id.render_test_start).isEnabled());
        }
    }

    @Test
    @Config(qualifiers = "land")
    public void renderTestKeepsMeasuredProfileWhenChangingNextRunAndRecreating() {
        try (ActivityController<RenderTestActivity> controller =
                     Robolectric.buildActivity(RenderTestActivity.class).setup()) {
            RenderTestActivity activity = controller.get();
            activity.findViewById(R.id.render_test_1440p).performClick();
            activity.findViewById(R.id.render_test_stress).performClick();
            assertRenderLoad(activity, R.id.render_test_stress, 384);
            int request = startRenderTest(activity, 1440, 384);
            Intent result = RenderBenchmarkTest.fixture();
            activity.onActivityResult(request, Activity.RESULT_OK, result);
            assertEquals(View.VISIBLE, activity.findViewById(R.id.render_test_result).getVisibility());
            assertEquals(View.GONE, activity.findViewById(R.id.render_test_interrupted).getVisibility());
            assertTrue(activity.findViewById(R.id.render_test_chart) instanceof FrameTimeChart);
            assertEquals(activity.getString(R.string.dev_render_test_fps, 100.0),
                    activity.<TextView>findViewById(R.id.render_test_average).getText().toString());
            assertEquals(activity.getString(R.string.dev_render_test_fps, 100.0),
                    activity.<TextView>findViewById(R.id.render_test_minimum).getText().toString());
            assertEquals(activity.getString(R.string.dev_render_test_percentiles, 10.0, 10.0),
                    activity.<TextView>findViewById(R.id.render_test_percentiles).getText().toString());

            ViewGroup phases = activity.findViewById(R.id.bench_phases);
            assertEquals(5, phases.getChildCount());
            phases.getChildAt(3).performClick();
            assertTrue(activity.<TextView>findViewById(R.id.bench_workload).getText().toString().contains("4096"));
            activity.findViewById(R.id.render_test_light).performClick();
            controller.recreate();
            activity = controller.get();
            assertTrue(activity.<TextView>findViewById(R.id.bench_workload).getText().toString().contains("4096"));
            assertRenderLoad(activity, R.id.render_test_light, 24);
            assertTrue(activity.findViewById(R.id.render_test_1440p).isSelected());
            assertEquals(View.VISIBLE, activity.findViewById(R.id.render_test_result).getVisibility());
            assertEquals(activity.getString(R.string.dev_render_test_profile, 1440, 384, 90),
                    activity.<TextView>findViewById(R.id.render_test_profile).getText().toString());
            assertEquals(activity.getString(R.string.dev_render_test_memory, 123L, 45L),
                    activity.<TextView>findViewById(R.id.render_test_memory).getText().toString());
        }
    }

    @Test
    public void shaderBinaryCacheConfigEnvStatsAndActivityToggle() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        DeveloperConfig.INSTANCE.reset(context);
        DeveloperConfig.INSTANCE.clearShaderCache(context);

        DeveloperConfig.Config defaults = DeveloperConfig.INSTANCE.load(context);
        assertTrue(defaults.getGlesShaderCacheEnabled());
        assertFalse(defaults.hasAnyNonDefaultOption());
        assertFalse(defaults.activeOverrideTags().contains("NO_SHADER_CACHE"));

        java.io.File cacheDir = DeveloperConfig.INSTANCE.shaderCacheDir(context);
        java.util.Map<String, String> enabledEnv = defaults.toRenderEnvMap(cacheDir);
        assertEquals("1", enabledEnv.get("ALICEHUB_SHADER_CACHE"));
        assertEquals(cacheDir.getAbsolutePath(), enabledEnv.get("ALICEHUB_SHADER_CACHE_DIR"));

        DeveloperConfig.Config disabled = DeveloperConfig.INSTANCE.save(
                context,
                new DeveloperConfig.Config(
                        false, false, false, false, false, 0,
                        false, false, false,
                        DeveloperConfig.VSYNC_AUTO, DeveloperConfig.AUDIO_AUTO,
                        DeveloperConfig.RENDERER_AUTO, DeveloperConfig.SAVE_FORMAT_RSM,
                        "", DeveloperConfig.DEFAULT_TARGET_FPS, false
                )
        );
        assertFalse(disabled.getGlesShaderCacheEnabled());
        assertTrue(disabled.hasAnyNonDefaultOption());
        assertTrue(disabled.activeOverrideTags().contains("NO_SHADER_CACHE"));
        java.util.Map<String, String> disabledEnv = disabled.toRenderEnvMap(cacheDir);
        assertEquals("0", disabledEnv.get("ALICEHUB_SHADER_CACHE"));
        assertFalse(disabledEnv.containsKey("ALICEHUB_SHADER_CACHE_DIR"));

        DeveloperConfig.Config reloaded = DeveloperConfig.INSTANCE.load(context);
        assertFalse(reloaded.getGlesShaderCacheEnabled());

        // Populate mock binary entries, driver.sig, and a leftover temp file, then verify stats & cleanup.
        assertTrue(cacheDir.isDirectory() || cacheDir.mkdirs());
        java.io.File binA = new java.io.File(cacheDir, "0123456789abcdef0123456789abcdef.bin");
        java.io.File binB = new java.io.File(cacheDir, "fedcba9876543210fedcba9876543210.bin");
        java.io.File sig = new java.io.File(cacheDir, "driver.sig");
        java.io.File tmp = new java.io.File(cacheDir, "deadbeef.bin.tmp.123");
        java.nio.file.Files.write(binA.toPath(), new byte[128]);
        java.nio.file.Files.write(binB.toPath(), new byte[256]);
        java.nio.file.Files.write(sig.toPath(), "0123456789abcdef\n".getBytes(java.nio.charset.StandardCharsets.UTF_8));
        java.nio.file.Files.write(tmp.toPath(), new byte[32]);

        DeveloperConfig.ShaderCacheStats stats = DeveloperConfig.INSTANCE.shaderCacheStats(context);
        assertEquals(2, stats.getFileCount());
        assertEquals(384L, stats.getTotalBytes());

        int cleared = DeveloperConfig.INSTANCE.clearShaderCache(context);
        assertEquals(2, cleared);
        assertFalse(binA.exists());
        assertFalse(binB.exists());
        assertFalse(sig.exists());
        assertFalse(tmp.exists());
        assertEquals(0, DeveloperConfig.INSTANCE.shaderCacheStats(context).getFileCount());

        // Activity toggle defaults to checked (after reset) and persists toggling off.
        DeveloperConfig.INSTANCE.reset(context);
        try (ActivityController<DeveloperSettingsActivity> controller =
                     Robolectric.buildActivity(DeveloperSettingsActivity.class).setup()) {
            DeveloperSettingsActivity activity = controller.get();
            Switch shaderSwitch = activity.findViewById(R.id.switch_dev_shader_cache);
            assertNotNull(shaderSwitch);
            assertTrue(shaderSwitch.isChecked());

            activity.findViewById(R.id.row_dev_shader_cache).performClick();
            assertFalse(shaderSwitch.isChecked());
            assertFalse(DeveloperConfig.INSTANCE.load(context).getGlesShaderCacheEnabled());
        } finally {
            DeveloperConfig.INSTANCE.reset(context);
            DeveloperConfig.INSTANCE.clearShaderCache(context);
        }
    }
}
