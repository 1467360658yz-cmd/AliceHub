package io.github.kichikuou.xsystem4;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import android.app.AppOpsManager;
import android.app.Dialog;
import android.content.Context;
import android.os.Environment;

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
import org.robolectric.shadows.ShadowEnvironment;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.text.SimpleDateFormat;
import java.util.Date;
import java.util.Locale;
import java.util.zip.CRC32;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

import kotlin.Pair;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
public class ErrorReportKitTest {
    @Rule
    public final TemporaryFolder tmp = new TemporaryFolder();

    private static void writeFile(File file, String text, long mtimeMs) throws IOException {
        Files.createDirectories(file.getParentFile().toPath());
        Files.write(file.toPath(), text.getBytes(StandardCharsets.UTF_8));
        assertTrue(file.setLastModified(mtimeMs));
    }

    private static void setSeenMtime(Context context, long seenMs) throws IOException {
        File marker = new File(context.getFilesDir(), ".crash_seen_mtime");
        Files.write(marker.toPath(), Long.toString(seenMs).getBytes(StandardCharsets.UTF_8));
    }

    private static String formatHuman(long ms) {
        return new SimpleDateFormat("yyyy-MM-dd HH:mm:ss", Locale.US).format(new Date(ms));
    }

    @Test
    public void migratedOldCrashWithResetFuseMtimeDoesNotTriggerPendingDialog() throws IOException {
        Context context = RuntimeEnvironment.getApplication();
        File volume = tmp.newFolder("shared_vol");
        ShadowEnvironment.setExternalStorageDirectory(volume.toPath());
        ShadowEnvironment.setExternalStorageState(Environment.MEDIA_MOUNTED);
        Shadows.shadowOf(context.getSystemService(AppOpsManager.class)).setMode(
                "android:manage_external_storage",
                context.getApplicationInfo().uid,
                context.getPackageName(),
                AppOpsManager.MODE_ALLOWED);
        AppSettings.INSTANCE.setPublicStorage(context, true);

        long now = System.currentTimeMillis();
        long elevenDaysAgo = now - 11L * 24L * 60L * 60L * 1000L;
        long fiveDaysAgo = now - 5L * 24L * 60L * 60L * 1000L;
        setSeenMtime(context, fiveDaysAgo);

        // Simulate Android 11+ FUSE resetting copied crash.log mtime to NOW while preserving content.
        File migratedHumanCrash = new File(volume, "AliceHub/saves/Rance10/crash.log");
        writeFile(
                migratedHumanCrash,
                "============================================================\n"
                        + "AliceHub Crash Report\n"
                        + "============================================================\n"
                        + "Timestamp   : " + formatHuman(elevenDaysAgo) + "\n"
                        + "Engine      : xsystem4 d3308c4\n"
                        + "Crash Type  : FATAL SIGNAL\n"
                        + "Signal      : 6 - SIGABRT (Abort)\n",
                now);

        File migratedEpochCrash = new File(volume, "AliceHub/saves/Evenicle/crash.log");
        writeFile(
                migratedEpochCrash,
                "============================================================\n"
                        + "AliceHub Crash Report\n"
                        + "============================================================\n"
                        + "Timestamp   : epoch:" + (elevenDaysAgo / 1000L) + "\n"
                        + "Engine      : xsystem4 d3308c4\n"
                        + "Crash Type  : FATAL SIGNAL\n",
                now);

        assertNull(
                "Old crash logs copied with a fresh filesystem mtime must not pop up as new crashes",
                ErrorReportKit.INSTANCE.findPendingCrashFile(context));
    }

    @Test
    public void genuineFreshCrashIsStillDetectedEvenWhenStaleCopiedCrashHasNewerMtime() throws IOException {
        Context context = RuntimeEnvironment.getApplication();
        long now = System.currentTimeMillis();
        long seen = now - 60_000L;
        setSeenMtime(context, seen);

        long freshTime = now - 5_000L;
        File freshCrash = new File(context.getFilesDir(), "saves/Rance10/crash.log");
        writeFile(
                freshCrash,
                "============================================================\n"
                        + "AliceHub Crash Report\n"
                        + "============================================================\n"
                        + "Timestamp   : epoch:" + (freshTime / 1000L) + "\n"
                        + "Engine      : xsystem4 latest\n"
                        + "Crash Type  : FATAL SIGNAL\n",
                freshTime);

        File staleCopiedCrash = new File(context.getFilesDir(), "saves/OldGame/crash.log");
        long oldTime = now - 10L * 24L * 60L * 60L * 1000L;
        writeFile(
                staleCopiedCrash,
                "============================================================\n"
                        + "AliceHub Crash Report\n"
                        + "============================================================\n"
                        + "Timestamp   : " + formatHuman(oldTime) + "\n"
                        + "Engine      : xsystem4 d3308c4\n"
                        + "Crash Type  : FATAL SIGNAL\n",
                now);

        Pair<File, Long> pending = ErrorReportKit.INSTANCE.findPendingCrashFile(context);
        assertNotNull(pending);
        assertEquals(freshCrash.getCanonicalPath(), pending.getFirst().getCanonicalPath());
    }

    @Test
    public void sameSecondCrashIsNotDroppedByOneSecondTimestampPrecision() throws IOException {
        Context context = RuntimeEnvironment.getApplication();
        long wholeSecond = (System.currentTimeMillis() / 1000L) * 1000L;
        setSeenMtime(context, wholeSecond + 200L);

        File crashFile = new File(context.getFilesDir(), "saves/Rance10/crash.log");
        writeFile(
                crashFile,
                "============================================================\n"
                        + "AliceHub Crash Report\n"
                        + "============================================================\n"
                        + "Timestamp   : epoch:" + (wholeSecond / 1000L) + "\n"
                        + "Crash Type  : FATAL SIGNAL\n",
                wholeSecond + 700L);

        Pair<File, Long> pending = ErrorReportKit.INSTANCE.findPendingCrashFile(context);
        assertNotNull(pending);
        assertEquals(crashFile.getCanonicalPath(), pending.getFirst().getCanonicalPath());
    }

    @Test
    public void markExistingCrashesSeenSuppressesTimestamplessMigratedLogButAllowsLaterCrash() throws IOException {
        Context context = RuntimeEnvironment.getApplication();
        long now = System.currentTimeMillis();
        setSeenMtime(context, now - 10_000L);

        File legacySys35Crash = new File(context.getFilesDir(), "saves/Kichikuou/crash.log");
        writeFile(
                legacySys35Crash,
                "=== XSystem35 Crash Report ===\nReason: old error\nPage: 1 Address: 0x10\n",
                now);

        ErrorReportKit.INSTANCE.markExistingCrashesSeen(context);
        assertNull(
                "Timestampless pre-existing crash must be suppressed after storage switch",
                ErrorReportKit.INSTANCE.findPendingCrashFile(context));

        writeFile(
                legacySys35Crash,
                "=== XSystem35 Crash Report ===\nReason: real new error\nPage: 2 Address: 0x20\n",
                System.currentTimeMillis() + 5_000L);
        Pair<File, Long> pending = ErrorReportKit.INSTANCE.findPendingCrashFile(context);
        assertNotNull(pending);
        assertEquals(legacySys35Crash.getCanonicalPath(), pending.getFirst().getCanonicalPath());
    }

    @Test
    public void findLatestErrorLogFilePicksNewestAcrossCrashAndSynthesizedLastError() throws IOException {
        Context context = RuntimeEnvironment.getApplication();
        long now = System.currentTimeMillis();
        long oldTime = now - 60_000L;
        setSeenMtime(context, now + 60_000L);

        File oldCrash = new File(context.getFilesDir(), "saves/OldGame/crash.log");
        writeFile(
                oldCrash,
                "============================================================\n"
                        + "AliceHub Crash Report\n"
                        + "============================================================\n"
                        + "Timestamp   : " + formatHuman(oldTime) + "\n"
                        + "Crash Type  : FATAL SIGNAL\n"
                        + "Error       : old crash\n",
                oldTime);

        ErrorReportKit.ReportData built = ErrorReportKit.INSTANCE.buildFromGameMessageBox(
                context,
                "Script Error",
                "Null pointer dereference in battle.jaf",
                null,
                null,
                false);
        assertTrue(built.getDisplayLogText().contains("Null pointer dereference in battle.jaf"));

        File latest = ErrorReportKit.INSTANCE.findLatestErrorLogFile(context);
        assertNotNull(latest);
        assertEquals("last_error.log", latest.getName());
        assertNull(
                "Persisted last_error.log must not trigger a duplicate pending crash dialog",
                ErrorReportKit.INSTANCE.findPendingCrashFile(context));

        ErrorReportKit.ReportData reloaded = ErrorReportKit.INSTANCE.buildFromLogFile(context, latest, null);
        assertEquals("Null pointer dereference in battle.jaf", reloaded.getSummary());

        File extDir = context.getExternalFilesDir(null);
        assertNotNull(extDir);
        long newerTime = now + 5_000L;
        File extCrash = new File(extDir, "crash.log");
        writeFile(
                extCrash,
                "============================================================\n"
                        + "AliceHub Crash Report\n"
                        + "============================================================\n"
                        + "Timestamp   : " + formatHuman(newerTime) + "\n"
                        + "Crash Type  : FATAL SIGNAL\n"
                        + "Signal      : 11 - SIGSEGV\n",
                newerTime);

        File latestAfterExtCrash = ErrorReportKit.INSTANCE.findLatestErrorLogFile(context);
        assertNotNull(latestAfterExtCrash);
        assertEquals(extCrash.getCanonicalPath(), latestAfterExtCrash.getCanonicalPath());
    }

    @Test
    public void extractSummaryPreservesMessagesStartingWithHeaderWords() throws IOException {
        Context context = RuntimeEnvironment.getApplication();
        long now = System.currentTimeMillis();
        setSeenMtime(context, now + 60_000L);

        ErrorReportKit.ReportData built = ErrorReportKit.INSTANCE.buildFromGameMessageBox(
                context,
                "Error",
                "Game data file not found",
                null,
                null,
                false);
        assertEquals("Game data file not found", built.getSummary());

        File latest = ErrorReportKit.INSTANCE.findLatestErrorLogFile(context);
        assertNotNull(latest);
        ErrorReportKit.ReportData reloaded = ErrorReportKit.INSTANCE.buildFromLogFile(context, latest, null);
        assertEquals("Game data file not found", reloaded.getSummary());

        File structuredLog = new File(tmp.getRoot(), "structured_crash.log");
        writeFile(
                structuredLog,
                "============================================================\n"
                        + "AliceHub Crash Report\n"
                        + "============================================================\n"
                        + "Timestamp   : " + formatHuman(now) + "\n"
                        + "Game        : Rance 10\n"
                        + "App failed to initialize\n",
                now);
        ErrorReportKit.ReportData structuredReport = ErrorReportKit.INSTANCE.buildFromLogFile(context, structuredLog, null);
        assertEquals("App failed to initialize", structuredReport.getSummary());
    }

    @Test
    public void restoredSaveBackupWithLegacyTimestamplessCrashDoesNotOutrankNewerError() throws IOException {
        Context context = RuntimeEnvironment.getApplication();
        long now = System.currentTimeMillis();
        long crashTime = now - 60_000L;
        setSeenMtime(context, now - 30_000L);

        File extDir = context.getExternalFilesDir(null);
        assertNotNull(extDir);
        File extCrash = new File(extDir, "crash.log");
        writeFile(
                extCrash,
                "============================================================\n"
                        + "AliceHub Crash Report\n"
                        + "============================================================\n"
                        + "Timestamp   : " + formatHuman(crashTime) + "\n"
                        + "Crash Type  : FATAL SIGNAL\n"
                        + "Signal      : 11 - SIGSEGV\n",
                crashTime);

        File backup = tmp.newFile("legacy_save_backup.zip");
        try (ZipOutputStream zos = new ZipOutputStream(Files.newOutputStream(backup.toPath()))) {
            byte[] saveBytes = "save-payload".getBytes(StandardCharsets.UTF_8);
            ZipEntry saveEntry = new ZipEntry("SaveData/slot01.asd");
            saveEntry.setMethod(ZipEntry.STORED);
            saveEntry.setSize(saveBytes.length);
            saveEntry.setCompressedSize(saveBytes.length);
            CRC32 saveCrc = new CRC32();
            saveCrc.update(saveBytes);
            saveEntry.setCrc(saveCrc.getValue());
            zos.putNextEntry(saveEntry);
            zos.write(saveBytes);
            zos.closeEntry();

            byte[] legacyCrashBytes =
                    "=== XSystem35 Crash Report ===\nReason: ancient crash\nPage: 1 Address: 0x10\n"
                            .getBytes(StandardCharsets.UTF_8);
            ZipEntry crashEntry = new ZipEntry("SaveData/crash.log");
            crashEntry.setMethod(ZipEntry.STORED);
            crashEntry.setSize(legacyCrashBytes.length);
            crashEntry.setCompressedSize(legacyCrashBytes.length);
            CRC32 crashCrc = new CRC32();
            crashCrc.update(legacyCrashBytes);
            crashEntry.setCrc(crashCrc.getValue());
            zos.putNextEntry(crashEntry);
            zos.write(legacyCrashBytes);
            zos.closeEntry();
        }

        File saveDir = new File(context.getFilesDir(), "saves/Kichikuou");
        int restoredCount = SaveBackupRestore.INSTANCE.restore(backup, saveDir);
        assertEquals(1, restoredCount);
        assertTrue(new File(saveDir, "slot01.asd").isFile());
        assertFalse(new File(saveDir, "crash.log").exists());

        File latest = ErrorReportKit.INSTANCE.findLatestErrorLogFile(context);
        assertNotNull(latest);
        assertEquals(extCrash.getCanonicalPath(), latest.getCanonicalPath());
        assertNull(ErrorReportKit.INSTANCE.findPendingCrashFile(context));
    }

    @Test
    public void restoringSavesPreservesLiveTimestamplessCrashWithoutBumpingItsTimestamp() throws IOException {
        Context context = RuntimeEnvironment.getApplication();
        long now = System.currentTimeMillis();
        long oldCrashTime = ((now - 300_000L) / 1000L) * 1000L;
        long newerCrashTime = ((now - 60_000L) / 1000L) * 1000L;
        setSeenMtime(context, now - 30_000L);

        File extDir = context.getExternalFilesDir(null);
        assertNotNull(extDir);
        File extCrash = new File(extDir, "crash.log");
        writeFile(
                extCrash,
                "============================================================\n"
                        + "AliceHub Crash Report\n"
                        + "============================================================\n"
                        + "Timestamp   : " + formatHuman(newerCrashTime) + "\n"
                        + "Crash Type  : FATAL SIGNAL\n"
                        + "Signal      : 11 - SIGSEGV\n",
                newerCrashTime);

        File saveDir = new File(context.getFilesDir(), "saves/Kichikuou");
        File liveLegacyCrash = new File(saveDir, "crash.log");
        writeFile(
                liveLegacyCrash,
                "=== XSystem35 Crash Report ===\nReason: old live crash\nPage: 1 Address: 0x10\n",
                oldCrashTime);

        File backup = tmp.newFile("save_only_backup.zip");
        try (ZipOutputStream zos = new ZipOutputStream(Files.newOutputStream(backup.toPath()))) {
            byte[] saveBytes = "restored-save".getBytes(StandardCharsets.UTF_8);
            ZipEntry saveEntry = new ZipEntry("SaveData/slot01.asd");
            saveEntry.setMethod(ZipEntry.STORED);
            saveEntry.setSize(saveBytes.length);
            saveEntry.setCompressedSize(saveBytes.length);
            CRC32 crc = new CRC32();
            crc.update(saveBytes);
            saveEntry.setCrc(crc.getValue());
            zos.putNextEntry(saveEntry);
            zos.write(saveBytes);
            zos.closeEntry();
        }

        assertEquals(1, SaveBackupRestore.INSTANCE.restore(backup, saveDir));
        assertTrue(liveLegacyCrash.isFile());
        assertEquals(oldCrashTime, liveLegacyCrash.lastModified());

        File latest = ErrorReportKit.INSTANCE.findLatestErrorLogFile(context);
        assertNotNull(latest);
        assertEquals(extCrash.getCanonicalPath(), latest.getCanonicalPath());
        assertNull(ErrorReportKit.INSTANCE.findPendingCrashFile(context));
    }

    @Test
    public void recordOnlineInstallErrorWritesLastErrorLogWithoutPendingCrashPopup() throws IOException {
        Context context = RuntimeEnvironment.getApplication();
        long now = System.currentTimeMillis();
        setSeenMtime(context, now + 60_000L);

        File storageDir = tmp.newFolder("online_storage");
        File stagingDir = new File(storageDir, ".online_base_staging_NingenGari");
        File bgmDir = new File(stagingDir, "bgm");
        assertTrue(bgmDir.mkdirs());
        writeFile(new File(stagingDir, "人狩GA.ALD.abc123.part"), "partial", now);
        writeFile(new File(bgmDir, "ningengari_02.ogg"), "ogg", now);

        ErrorReportKit.INSTANCE.recordOnlineInstallError(
                context,
                GameCatalog.ID_NINGENGARI,
                OnlineInstaller.NINGENGARI_CDN_URL,
                storageDir,
                stagingDir,
                new IOException("Connection reset by peer"));

        File latest = ErrorReportKit.INSTANCE.findLatestErrorLogFile(context);
        assertNotNull(latest);
        assertEquals("last_error.log", latest.getName());
        assertNull(
                "Online install failure log must not trigger a pending crash popup on next launch",
                ErrorReportKit.INSTANCE.findPendingCrashFile(context));

        ErrorReportKit.ReportData report = ErrorReportKit.INSTANCE.buildFromLogFile(context, latest, null);
        assertEquals(ErrorReportKit.ErrorKind.RUNTIME, report.getKind());
        assertTrue(report.getSummary().contains("Connection reset by peer"));
        assertTrue(report.getDisplayLogText().contains(OnlineInstaller.NINGENGARI_CDN_URL));
        assertTrue(report.getDisplayLogText().contains(".online_base_staging_NingenGari"));
        assertTrue(report.getDisplayLogText().contains("partFiles=1"));
        assertTrue(report.getDisplayLogText().contains("java.io.IOException"));
    }

    @Test
    public void themedActivityDestroyDismissesActiveErrorReportDialog() {
        Context context = RuntimeEnvironment.getApplication();
        ErrorReportKit.ReportData report = ErrorReportKit.INSTANCE.buildFromGameMessageBox(
                context,
                "Runtime Error",
                "Something failed",
                null,
                null,
                false);

        ActivityController<ThemedActivity> controller1 = Robolectric.buildActivity(ThemedActivity.class).setup();
        ThemedActivity act1 = controller1.get();
        Dialog dlg1 = ErrorReportKit.INSTANCE.showReportDialog(act1, report);
        assertNotNull(dlg1);
        assertTrue(dlg1.isShowing());

        // Destroying host ThemedActivity must invoke ErrorReportKit.dismissFor(this) and dismiss the dialog.
        controller1.pause().stop().destroy();
        assertFalse("Error report dialog must be dismissed when host ThemedActivity is destroyed", dlg1.isShowing());

        // A new activity must be able to show a fresh error report dialog without being blocked.
        try (ActivityController<ThemedActivity> controller2 =
                     Robolectric.buildActivity(ThemedActivity.class).setup()) {
            Dialog dlg2 = ErrorReportKit.INSTANCE.showReportDialog(controller2.get(), report);
            assertNotNull(dlg2);
            assertTrue(dlg2.isShowing());
        }
    }
}
