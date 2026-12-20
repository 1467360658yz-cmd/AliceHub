package io.github.kichikuou.xsystem4;

import android.app.ActivityManager;
import android.app.AlertDialog;
import android.content.ActivityNotFoundException;
import android.content.Context;
import android.content.Intent;
import android.os.Looper;
import android.view.View;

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
import org.robolectric.annotation.ConscryptMode;
import org.robolectric.shadows.ShadowAlertDialog;
import org.robolectric.shadows.ShadowStatFs;
import org.robolectric.shadows.ShadowToast;

import java.io.BufferedReader;
import java.io.File;
import java.io.InputStreamReader;
import java.io.OutputStream;
import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.net.InetAddress;
import java.net.ServerSocket;
import java.net.Socket;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.Collections;
import java.util.concurrent.CancellationException;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicReference;

import kotlinx.coroutines.CompletableJob;
import kotlinx.coroutines.JobKt;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.junit.Assert.fail;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
public class GlobalReviewFixesTest {
    @Rule
    public final TemporaryFolder tmp = new TemporaryFolder();

    public static class FailingSafSaveManagerActivity extends SaveManagerActivity {
        boolean throwSecurity = false;

        @Override
        public void startActivityForResult(Intent intent, int requestCode) {
            if (throwSecurity) {
                throw new SecurityException("SAF blocked by ROM");
            }
            throw new ActivityNotFoundException("SAF missing");
        }
    }

    private static void writeFile(File f, String content) throws Exception {
        File parent = f.getParentFile();
        if (parent != null) parent.mkdirs();
        Files.write(f.toPath(), content.getBytes(StandardCharsets.UTF_8));
    }

    @Test
    public void saveManagerSafPickersCatchExceptionsAndResetPendingState() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        File saveDir = new File(context.getFilesDir(), "saves/SafTestGame");
        File saveFile = new File(saveDir, "slot01.asd");
        writeFile(saveFile, "SAVE_DATA");

        Intent intent = new Intent(context, FailingSafSaveManagerActivity.class);
        intent.putExtra(SaveManagerActivity.EXTRA_DIR_NAME, "SafTestGame");
        try (ActivityController<FailingSafSaveManagerActivity> controller =
                     Robolectric.buildActivity(FailingSafSaveManagerActivity.class, intent).setup()) {
            FailingSafSaveManagerActivity activity = controller.get();
            // Wait briefly for initial async save list load.
            long deadline = System.currentTimeMillis() + 5_000L;
            Field currentTargetField = SaveManagerActivity.class.getDeclaredField("currentTarget");
            currentTargetField.setAccessible(true);
            while (currentTargetField.get(activity) == null && System.currentTimeMillis() < deadline) {
                Shadows.shadowOf(Looper.getMainLooper()).idle();
                Thread.sleep(10L);
            }
            Shadows.shadowOf(Looper.getMainLooper()).idle();
            assertNotNull(currentTargetField.get(activity));

            Field pendingExportAsPcField = SaveManagerActivity.class.getDeclaredField("pendingExportAsPc");
            pendingExportAsPcField.setAccessible(true);
            Field pendingSingleFileField = SaveManagerActivity.class.getDeclaredField("pendingSingleExportFile");
            pendingSingleFileField.setAccessible(true);
            Field pendingSingleAsPcField = SaveManagerActivity.class.getDeclaredField("pendingSingleExportAsPc");
            pendingSingleAsPcField.setAccessible(true);

            Method chooseImportDir = SaveManagerActivity.class.getDeclaredMethod("chooseImportDirectory");
            chooseImportDir.setAccessible(true);
            Method chooseExportZip = SaveManagerActivity.class.getDeclaredMethod("chooseExportZip", boolean.class);
            chooseExportZip.setAccessible(true);
            Method chooseExportDir = SaveManagerActivity.class.getDeclaredMethod("chooseExportDirectory", boolean.class);
            chooseExportDir.setAccessible(true);
            Method startSingleExport = SaveManagerActivity.class.getDeclaredMethod(
                    "startSingleFileExport", File.class, String.class, boolean.class);
            startSingleExport.setAccessible(true);

            for (boolean securityMode : new boolean[]{false, true}) {
                activity.throwSecurity = securityMode;

                // Import dir
                chooseImportDir.invoke(activity);
                assertNotNull(ShadowToast.getTextOfLatestToast());

                // Export ZIP (ACTION_CREATE_DOCUMENT)
                chooseExportZip.invoke(activity, true);
                assertFalse("pendingExportAsPc must be reset on create-document failure",
                        pendingExportAsPcField.getBoolean(activity));
                assertNotNull(ShadowToast.getTextOfLatestToast());

                // Export dir (ACTION_OPEN_DOCUMENT_TREE)
                chooseExportDir.invoke(activity, true);
                assertFalse("pendingExportAsPc must be reset on tree-picker failure",
                        pendingExportAsPcField.getBoolean(activity));
                assertNotNull(ShadowToast.getTextOfLatestToast());

                // Single file export (ACTION_CREATE_DOCUMENT)
                startSingleExport.invoke(activity, saveFile, "application/octet-stream", true);
                assertNull("pendingSingleExportFile must be reset on failure",
                        pendingSingleFileField.get(activity));
                assertFalse("pendingSingleExportAsPc must be reset on failure",
                        pendingSingleAsPcField.getBoolean(activity));
                assertNotNull(ShadowToast.getTextOfLatestToast());
            }
        }
    }

    @Test
    public void gameListGuardsRestoreModOnRetiringBarrierAndBlocksCancelWhenNonCancellable() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        File gameDir = tmp.newFolder("ModGuardGame");
        writeFile(new File(gameDir, "System40.ini"),
                "GameName = \"Mod Guard\"\nCodeName = \"Guard.ain\"\n");
        writeFile(new File(gameDir, "Guard.ain"), "MODDED");
        writeFile(new File(gameDir, "Guard.ain.vanilla.bak"), "VANILLA");

        Item item = Item.Companion.fromDirectory(gameDir, tmp.getRoot(), context);
        try (ActivityController<ThemedActivity> controller =
                     Robolectric.buildActivity(ThemedActivity.class).setup()) {
            GameList gameList = LauncherActivity.Companion.obtainGameList(controller.get(), true);

            // Simulate active retiringBarrierJob from a recently cancelled install.
            CompletableJob barrier = JobKt.Job(null);
            Field barrierField = GameList.class.getDeclaredField("retiringBarrierJob");
            barrierField.setAccessible(true);
            barrierField.set(gameList, barrier);
            try {
                assertFalse("restoreMod must refuse while retiringBarrierJob is active",
                        gameList.restoreMod(item));
                AtomicBoolean doneCalled = new AtomicBoolean(false);
                assertFalse("launchRestoreMod must refuse while retiringBarrierJob is active",
                        gameList.launchRestoreMod(item, ok -> {
                            doneCalled.set(true);
                            return kotlin.Unit.INSTANCE;
                        }));
                assertFalse(doneCalled.get());
            } finally {
                barrier.complete();
                barrierField.set(gameList, null);
            }

            // Once installState transitions to cancellable = false, cancelInstall() must be ignored.
            Field stateField = GameList.class.getDeclaredField("installState");
            stateField.setAccessible(true);
            InstallState.Installing nonCancellable =
                    new InstallState.Installing("Applying", 500, false, false);
            stateField.set(gameList, nonCancellable);
            try {
                gameList.cancelInstall();
                assertEquals(nonCancellable, gameList.getInstallState());
            } finally {
                stateField.set(gameList, InstallState.Idle.INSTANCE);
            }
        }

        // applyModStagingToGameDirInternal must honour checkCancelled before touching live targetDir.
        File stagingDir = tmp.newFolder("ModStaging");
        writeFile(new File(stagingDir, "Guard.ain"), "NEW_MOD");
        try {
            GameListKt.applyModStagingToGameDirInternal(
                    stagingDir,
                    gameDir,
                    true,
                    false,
                    false,
                    () -> {
                        throw new CancellationException("cancelled before apply");
                    },
                    null
            );
            fail("Expected CancellationException before live targetDir mutation");
        } catch (CancellationException expected) {
            // ok
        }
        assertEquals("MODDED", new String(Files.readAllBytes(new File(gameDir, "Guard.ain").toPath()),
                StandardCharsets.UTF_8));
    }

    @Test
    public void fontSettingsAndSharedHelperDialogsAreDismissedOnActivityDestroy() throws Exception {
        Context context = RuntimeEnvironment.getApplication();

        // 1. FontSettingsActivity: showPercentDialog & confirmDeleteFont dismissed on destroy.
        Intent fontIntent = new Intent(context, FontSettingsActivity.class);
        fontIntent.putExtra(FontSettingsActivity.EXTRA_GAME_KEY, "FontLifecycleGame");
        ActivityController<FontSettingsActivity> fontCtrl =
                Robolectric.buildActivity(FontSettingsActivity.class, fontIntent).setup();
        FontSettingsActivity fontAct = fontCtrl.get();
        View sizeBtn = fontAct.findViewById(R.id.btn_font_size);
        assertNotNull(sizeBtn);
        sizeBtn.performClick();
        AlertDialog percentDlg = ShadowAlertDialog.getLatestAlertDialog();
        assertNotNull(percentDlg);
        assertTrue(percentDlg.isShowing());

        Method confirmDelete = FontSettingsActivity.class.getDeclaredMethod("confirmDeleteFont", File.class);
        confirmDelete.setAccessible(true);
        confirmDelete.invoke(fontAct, new File(tmp.getRoot(), "test.ttf"));
        AlertDialog deleteDlg = ShadowAlertDialog.getLatestAlertDialog();
        assertNotNull(deleteDlg);
        assertTrue(deleteDlg.isShowing());

        fontCtrl.pause().stop().destroy();
        assertFalse("Percent dialog must be dismissed on destroy", percentDlg.isShowing());
        assertFalse("Delete font dialog must be dismissed on destroy", deleteDlg.isShowing());

        // 2. GameCatalog.showLocalGameImportDialog + ensureGameNotRunning dismissed on destroy and skipped once destroyed.
        ActivityManager manager = context.getSystemService(ActivityManager.class);
        Shadows.shadowOf(manager).setProcesses(Collections.singletonList(
                new ActivityManager.RunningAppProcessInfo(
                        context.getPackageName() + ":game", 9555,
                        new String[]{context.getPackageName()})));
        try {
            ActivityController<ThemedActivity> hostCtrl =
                    Robolectric.buildActivity(ThemedActivity.class).setup();
            ThemedActivity host = hostCtrl.get();

            GameCatalog.INSTANCE.showLocalGameImportDialog(host, R.string.action_import_other_game, 10, 11);
            AlertDialog importDlg = ShadowAlertDialog.getLatestAlertDialog();
            assertNotNull(importDlg);
            assertTrue(importDlg.isShowing());

            SaveManagerActivityKt.ensureGameNotRunning(host, () -> kotlin.Unit.INSTANCE);
            AlertDialog runningDlg = ShadowAlertDialog.getLatestAlertDialog();
            assertNotNull(runningDlg);
            assertTrue(runningDlg.isShowing());

            hostCtrl.pause().stop().destroy();
            assertFalse("Import dialog must be dismissed on destroy", importDlg.isShowing());
            assertFalse("Running-game dialog must be dismissed on destroy", runningDlg.isShowing());

            // Calling helpers on a destroyed activity must be a no-op (no BadTokenException / new dialog).
            ShadowAlertDialog.reset();
            SaveManagerActivityKt.ensureGameNotRunning(host, () -> kotlin.Unit.INSTANCE);
            GameCatalog.INSTANCE.showLocalGameImportDialog(host, R.string.action_import_other_game, 10, 11);
            assertNull(ShadowAlertDialog.getLatestAlertDialog());
        } finally {
            Shadows.shadowOf(manager).setProcesses(Collections.emptyList());
        }

        // 3. AppUpdater.checkManually dismisses checking dialog cleanly when host activity is destroyed.
        ActivityController<ThemedActivity> updaterCtrl =
                Robolectric.buildActivity(ThemedActivity.class).setup();
        ThemedActivity updaterHost = updaterCtrl.get();
        AppUpdater.INSTANCE.checkManually(updaterHost, null);
        AlertDialog checkingDlg = ShadowAlertDialog.getLatestAlertDialog();
        assertNotNull(checkingDlg);
        assertTrue(checkingDlg.isShowing());

        updaterCtrl.pause().stop().destroy();
        assertFalse("AppUpdater checking dialog must be dismissed when host activity is destroyed",
                checkingDlg.isShowing());
    }

    private static byte[] buildMinimalIso(String fileName, byte[] payload) {
        byte[] bytes = new byte[22 * 2048];
        ByteBuffer buf = ByteBuffer.wrap(bytes).order(ByteOrder.LITTLE_ENDIAN);
        // Sector 16: Primary Volume Descriptor
        int pvd = 16 * 2048;
        bytes[pvd] = 1;
        System.arraycopy("CD001".getBytes(StandardCharsets.US_ASCII), 0, bytes, pvd + 1, 5);
        bytes[pvd + 6] = 1;
        bytes[pvd + 156] = 34;
        buf.putInt(pvd + 158, 20);
        buf.putInt(pvd + 166, 2048);
        bytes[pvd + 181] = 2;
        // Sector 17: Volume Descriptor Set Terminator
        int term = 17 * 2048;
        bytes[term] = (byte) 0xFF;
        System.arraycopy("CD001".getBytes(StandardCharsets.US_ASCII), 0, bytes, term + 1, 5);
        bytes[term + 6] = 1;
        // Sector 20: Root directory entry for fileName;1
        int dir = 20 * 2048;
        byte[] ident = (fileName + ";1").getBytes(StandardCharsets.US_ASCII);
        int recLen = 33 + ident.length;
        if ((recLen & 1) != 0) recLen++;
        bytes[dir] = (byte) recLen;
        buf.putInt(dir + 2, 21);
        buf.putInt(dir + 10, payload.length);
        bytes[dir + 25] = 0;
        bytes[dir + 32] = (byte) ident.length;
        System.arraycopy(ident, 0, bytes, dir + 33, ident.length);
        // Sector 21: file payload
        System.arraycopy(payload, 0, bytes, 21 * 2048, payload.length);
        return bytes;
    }

    @Test
    @ConscryptMode(ConscryptMode.Mode.OFF)
    public void installOnlineModPlanTransitionsNonCancellableBeforeMutatingTargetDir() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        File gamesRoot = tmp.newFolder("OnlineGamesRoot").getCanonicalFile();
        ShadowStatFs.registerStats(gamesRoot.getPath(), 1024 * 1024, 1024 * 1024, 1024 * 1024);
        ShadowStatFs.registerStats(new File(gamesRoot, ".online_mod_cache").getPath(),
                1024 * 1024, 1024 * 1024, 1024 * 1024);

        File gameDir = new File(gamesRoot, "OnlineModGuardGame");
        File ainFile = new File(gameDir, "Online.ain");
        writeFile(new File(gameDir, "System40.ini"),
                "GameName = \"Online Mod Guard\"\nCodeName = \"Online.ain\"\n");
        writeFile(ainFile, "VANILLA");
        Item item = Item.Companion.fromDirectory(gameDir, gamesRoot, context);

        byte[] isoBytes = buildMinimalIso("Online.ain", "ONLINE_MOD_V2".getBytes(StandardCharsets.UTF_8));
        AtomicBoolean stopServer = new AtomicBoolean(false);
        try (ServerSocket server = new ServerSocket(0, 16, InetAddress.getByName("127.0.0.1"))) {
            Thread serverThread = new Thread(() -> {
                while (!stopServer.get()) {
                    try (Socket s = server.accept()) {
                        BufferedReader reader = new BufferedReader(
                                new InputStreamReader(s.getInputStream(), StandardCharsets.US_ASCII));
                        String reqLine = reader.readLine();
                        if (reqLine == null) continue;
                        while (true) {
                            String h = reader.readLine();
                            if (h == null || h.isEmpty()) break;
                        }
                        boolean isHead = reqLine.startsWith("HEAD ");
                        OutputStream out = s.getOutputStream();
                        String resp = "HTTP/1.1 200 OK\r\n"
                                + "Content-Length: " + isoBytes.length + "\r\n"
                                + "Accept-Ranges: none\r\n"
                                + "Connection: close\r\n\r\n";
                        out.write(resp.getBytes(StandardCharsets.US_ASCII));
                        if (!isHead) out.write(isoBytes);
                        out.flush();
                    } catch (Throwable ignored) {
                        if (stopServer.get()) break;
                    }
                }
            });
            serverThread.setDaemon(true);
            serverThread.start();

            ModReleaseEntry release = new ModReleaseEntry(
                    101,
                    "v2.0",
                    "mod_v2.iso",
                    "",
                    "",
                    "2026-12-20",
                    "http://127.0.0.1:" + server.getLocalPort() + "/mod_v2.iso",
                    false,
                    null,
                    null,
                    isoBytes.length,
                    null,
                    ""
            );

            try (ActivityController<ThemedActivity> controller =
                         Robolectric.buildActivity(ThemedActivity.class).setup()) {
                GameList gameList = LauncherActivity.Companion.obtainGameList(controller.get(), true);
                Field genField = GameList.class.getDeclaredField("activeSessionGen");
                genField.setAccessible(true);
                long nextGen = genField.getLong(gameList) + 1L;
                ShadowStatFs.registerStats(
                        new File(gamesRoot, ".mod_online_extract_temp_" + nextGen).getPath(),
                        1024 * 1024, 1024 * 1024, 1024 * 1024);
                AtomicBoolean sawNonCancellable = new AtomicBoolean(false);
                AtomicBoolean revertedToCancellable = new AtomicBoolean(false);
                AtomicReference<String> ainAtFirstNonCancellable = new AtomicReference<>(null);
                AtomicBoolean succeeded = new AtomicBoolean(false);
                AtomicBoolean cancelled = new AtomicBoolean(false);
                AtomicInteger failedMsg = new AtomicInteger(0);

                gameList.setObserver(new GameListObserver() {
                    @Override
                    public void onInstallProgress(String progress) {
                        InstallState st = gameList.getInstallState();
                        if (st instanceof InstallState.Installing) {
                            InstallState.Installing ins = (InstallState.Installing) st;
                            if (!ins.getCancellable()) {
                                assertFalse("resumable must be false during apply phase", ins.getResumable());
                                if (sawNonCancellable.compareAndSet(false, true)) {
                                    try {
                                        ainAtFirstNonCancellable.set(new String(
                                                Files.readAllBytes(ainFile.toPath()), StandardCharsets.UTF_8));
                                    } catch (Exception ignored) {
                                    }
                                    // Attempting cancel/pause once non-cancellable must be ignored!
                                    gameList.cancelInstall();
                                    gameList.pauseInstall();
                                }
                            } else if (sawNonCancellable.get()) {
                                revertedToCancellable.set(true);
                            }
                        }
                    }

                    @Override
                    public void onInstallSuccess() {
                        succeeded.set(true);
                    }

                    @Override
                    public void onInstallCancelled() {
                        cancelled.set(true);
                    }

                    @Override
                    public void onInstallFailure(int msgId) {
                        failedMsg.set(msgId);
                    }
                });

                try {
                    gameList.installOnlineModPlan(item, Collections.singletonList(release), true);
                    long deadline = System.currentTimeMillis() + 10_000L;
                    while (!succeeded.get() && !cancelled.get() && failedMsg.get() == 0
                            && System.currentTimeMillis() < deadline) {
                        Shadows.shadowOf(Looper.getMainLooper()).idle();
                        Thread.sleep(10L);
                    }
                    Shadows.shadowOf(Looper.getMainLooper()).idle();

                    assertEquals("Install failed with msgId=" + failedMsg.get(), 0, failedMsg.get());
                    assertFalse("Install must not be cancelled after entering non-cancellable apply phase",
                            cancelled.get());
                    assertTrue("Install should succeed", succeeded.get());
                    assertTrue("Must transition to cancellable=false before applying mod",
                            sawNonCancellable.get());
                    assertFalse("Queued extraction progress must not revert cancellable back to true",
                            revertedToCancellable.get());
                    assertEquals("Target file must still be vanilla when transitioning to cancellable=false",
                            "VANILLA", ainAtFirstNonCancellable.get());
                    assertEquals("ONLINE_MOD_V2", new String(
                            Files.readAllBytes(ainFile.toPath()), StandardCharsets.UTF_8));
                } finally {
                    gameList.setObserver(null);
                    gameList.consumeInstallResult();
                }
            } finally {
                stopServer.set(true);
            }
        }
    }
}
