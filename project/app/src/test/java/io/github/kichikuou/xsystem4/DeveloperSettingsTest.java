package io.github.kichikuou.xsystem4;

import android.content.Context;
import android.content.Intent;
import android.os.Looper;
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

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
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

        // Full log elevates default sys35 level 0 -> 4 automatically.
        DeveloperConfig.Config fullLogOnly = new DeveloperConfig.Config(
                true, false, false, false, false, 0,
                false, false, false,
                DeveloperConfig.VSYNC_AUTO, DeveloperConfig.AUDIO_AUTO,
                DeveloperConfig.RENDERER_AUTO, DeveloperConfig.SAVE_FORMAT_RSM, ""
        );
        assertEquals(4, fullLogOnly.effectiveXsystem35DebugLevel());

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

        EngineSelfCheck.SelfCheckReport report = EngineSelfCheck.INSTANCE.runAll(context);
        assertEquals(7, report.getItems().size());
        String formatted = EngineSelfCheck.INSTANCE.formatReportText(report);
        assertTrue(formatted.contains("AliceHub Engine Self-Check Report"));

        String bundle = DeveloperLogger.INSTANCE.buildDiagnosticBundleText(context, report, false);
        assertTrue(bundle.contains("AliceHub Full Diagnostic Bundle"));
        assertTrue(bundle.contains("hello full log line 1"));
        assertTrue(bundle.contains("AliceHub Engine Self-Check Report"));

        int deleted = DeveloperLogger.INSTANCE.clearDebugLogs(context);
        assertEquals(1, deleted);
        assertFalse(DeveloperLogger.INSTANCE.stats(context).getExists());
    }

    @Test
    public void elfHeaderInspectionValidates64BitAlignmentAndRejectsCorruptData() {
        // Synthetic ELF64 AArch64 with 1 PT_LOAD aligned to 16384 bytes
        ByteBuffer elf16k = ByteBuffer.allocate(128).order(ByteOrder.LITTLE_ENDIAN);
        elf16k.put(0, (byte) 0x7f);
        elf16k.put(1, (byte) 'E');
        elf16k.put(2, (byte) 'L');
        elf16k.put(3, (byte) 'F');
        elf16k.put(4, (byte) 2); // ELF64
        elf16k.put(5, (byte) 1); // Little Endian
        elf16k.putShort(18, (short) 183); // EM_AARCH64
        elf16k.putLong(32, 64L); // e_phoff
        elf16k.putShort(54, (short) 56); // e_phentsize
        elf16k.putShort(56, (short) 1); // e_phnum
        elf16k.putInt(64, 1); // PT_LOAD
        elf16k.putLong(64 + 48, 16384L); // p_align

        EngineSelfCheck.ElfInspectResult ok = EngineSelfCheck.INSTANCE.inspectElfHeader$app_debug(elf16k.array());
        assertTrue(ok.getValidElf());
        assertTrue(ok.is64Bit());
        assertEquals("AArch64", ok.getMachineName());
        assertTrue(ok.is16KbAligned());

        // Same ELF64 with 4096 alignment should fail 16KB check
        elf16k.putLong(64 + 48, 4096L);
        EngineSelfCheck.ElfInspectResult unaligned = EngineSelfCheck.INSTANCE.inspectElfHeader$app_debug(elf16k.array());
        assertTrue(unaligned.getValidElf());
        assertFalse(unaligned.is16KbAligned());

        // Non-ELF garbage
        EngineSelfCheck.ElfInspectResult bad = EngineSelfCheck.INSTANCE.inspectElfHeader$app_debug(new byte[64]);
        assertFalse(bad.getValidElf());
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
    public void developerSettingsActivityTogglesOptionsAndRunsSelfCheck() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        DeveloperConfig.INSTANCE.reset(context);
        try (ActivityController<DeveloperSettingsActivity> controller =
                     Robolectric.buildActivity(DeveloperSettingsActivity.class).setup()) {
            DeveloperSettingsActivity activity = controller.get();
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

            LinearLayout resultsContainer = activity.findViewById(R.id.dev_self_check_results);
            assertEquals(View.GONE, resultsContainer.getVisibility());
            activity.findViewById(R.id.btn_dev_run_self_check).performClick();

            long deadline = System.currentTimeMillis() + 5000L;
            while (resultsContainer.getVisibility() != View.VISIBLE && System.currentTimeMillis() < deadline) {
                Shadows.shadowOf(Looper.getMainLooper()).idle();
                Thread.sleep(25L);
            }
            assertEquals(View.VISIBLE, resultsContainer.getVisibility());
            assertEquals(7, resultsContainer.getChildCount());
            assertTrue(activity.findViewById(R.id.btn_dev_view_self_check).isEnabled());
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
    public void jsonDebugSaveIsFlaggedAsXSystem4OnlyAndIniOnlyFolderWarnsSelfCheck() throws Exception {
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

            // System 4 folder with only System40.ini and no .ain script must warn in self-check.
            java.util.List<java.io.File> roots = AppStorage.INSTANCE.gameRoots(context);
            assertFalse(roots.isEmpty());
            java.io.File brokenGameDir = new java.io.File(roots.get(0), "BrokenSys4Game_" + System.nanoTime());
            assertTrue(brokenGameDir.mkdirs());
            java.io.File iniFile = new java.io.File(brokenGameDir, "System40.ini");
            java.nio.file.Files.write(
                    iniFile.toPath(),
                    "CodeName = \"Missing.ain\"\n".getBytes(java.nio.charset.StandardCharsets.UTF_8)
            );
            try {
                EngineSelfCheck.SelfCheckReport sc = EngineSelfCheck.INSTANCE.runAll(context);
                EngineSelfCheck.CheckItem gamesItem = null;
                for (EngineSelfCheck.CheckItem item : sc.getItems()) {
                    if ("installed_games".equals(item.getId())) {
                        gamesItem = item;
                        break;
                    }
                }
                assertNotNull(gamesItem);
                assertEquals(EngineSelfCheck.Status.WARN, gamesItem.getStatus());
                assertTrue(gamesItem.getDetails().contains("missing script"));
            } finally {
                iniFile.delete();
                brokenGameDir.delete();
            }
        } finally {
            for (java.io.File f : tmpDir.listFiles()) {
                if (f.isDirectory()) {
                    for (java.io.File child : f.listFiles()) child.delete();
                }
                f.delete();
            }
            tmpDir.delete();
        }
    }
}
