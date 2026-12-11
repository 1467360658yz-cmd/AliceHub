package io.github.kichikuou.xsystem4;

import android.content.Context;
import android.content.Intent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.LinearLayout;
import android.widget.Switch;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.Shadows;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.ConscryptMode;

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
}
