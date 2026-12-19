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
import org.robolectric.shadows.ShadowAlertDialog;
import org.robolectric.shadows.ShadowToast;

import java.io.File;
import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.Collections;
import java.util.concurrent.CancellationException;
import java.util.concurrent.atomic.AtomicBoolean;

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
}
