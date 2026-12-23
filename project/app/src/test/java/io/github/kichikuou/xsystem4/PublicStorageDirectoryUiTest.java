package io.github.kichikuou.xsystem4;

import android.app.Activity;
import android.app.ActivityManager;
import android.app.AlertDialog;
import android.app.AppOpsManager;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.pm.ResolveInfo;
import android.net.Uri;
import android.os.Environment;
import android.os.Looper;
import android.provider.Settings;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.EditText;
import android.widget.LinearLayout;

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
import org.robolectric.shadows.ShadowActivity;
import org.robolectric.shadows.ShadowAlertDialog;
import org.robolectric.shadows.ShadowEnvironment;
import org.robolectric.shadows.ShadowToast;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.Collections;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
public class PublicStorageDirectoryUiTest {
    @Rule
    public final TemporaryFolder tmp = new TemporaryFolder();

    private static void setStorageAccess(Context context) {
        Shadows.shadowOf(context.getSystemService(AppOpsManager.class)).setMode(
                "android:manage_external_storage",
                context.getApplicationInfo().uid, context.getPackageName(), AppOpsManager.MODE_ALLOWED);
    }

    private File enableSharedStorage(Context context) throws Exception {
        File volume = tmp.newFolder("volume");
        ShadowEnvironment.setExternalStorageDirectory(volume.toPath());
        ShadowEnvironment.setExternalStorageState(Environment.MEDIA_MOUNTED);
        setStorageAccess(context);
        AppSettings.INSTANCE.setPublicStorage(context, true);
        AppSettings.INSTANCE.setPublicStorageDirectory(context, null);
        return volume;
    }

    private static EditText findEditText(View view) {
        if (view instanceof EditText) return (EditText) view;
        if (view instanceof ViewGroup) {
            ViewGroup group = (ViewGroup) view;
            for (int i = 0; i < group.getChildCount(); i++) {
                EditText found = findEditText(group.getChildAt(i));
                if (found != null) return found;
            }
        }
        return null;
    }

    private static Button findButton(View view, String text) {
        if (view instanceof Button) {
            Button button = (Button) view;
            if (text.equals(button.getText().toString())) return button;
        }
        if (view instanceof ViewGroup) {
            ViewGroup group = (ViewGroup) view;
            for (int i = 0; i < group.getChildCount(); i++) {
                Button found = findButton(group.getChildAt(i), text);
                if (found != null) return found;
            }
        }
        return null;
    }

    private static AlertDialog openPublicDirectoryOptions(SettingsActivity activity) {
        activity.findViewById(R.id.row_settings_storage).performClick();
        AlertDialog storage = ShadowAlertDialog.getLatestAlertDialog();
        assertNotNull(storage);
        View change = storage.findViewById(R.id.storage_public_path);
        assertNotNull(change);
        assertTrue(change.isEnabled());
        assertTrue(change.isClickable());
        assertNotNull(change.getBackground());
        change.performClick();
        Shadows.shadowOf(Looper.getMainLooper()).idle();
        return ShadowAlertDialog.getLatestAlertDialog();
    }

    private static void assertNoDialogMessage(AlertDialog dialog) {
        // AlertDialog cannot display setMessage() and setItems() together on Android:
        // the message replaces the list and makes the dialog unactionable.
        assertTrue(String.valueOf(Shadows.shadowOf(dialog).getMessage()).isEmpty());
    }

    @Test
    public void manualMigrationShowsBothDirectionsAndCancelKeepsLocation() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        enableSharedStorage(context);
        try (ActivityController<SettingsActivity> controller =
                     Robolectric.buildActivity(SettingsActivity.class).setup()) {
            SettingsActivity activity = controller.get();
            activity.findViewById(R.id.row_settings_storage).performClick();
            AlertDialog storage = ShadowAlertDialog.getLatestAlertDialog();
            storage.getButton(AlertDialog.BUTTON_NEUTRAL).performClick();
            Shadows.shadowOf(Looper.getMainLooper()).idle();
            AlertDialog directions = ShadowAlertDialog.getLatestAlertDialog();
            assertEquals(2, directions.getListView().getCount());
            assertEquals(activity.getString(R.string.manual_storage_to_public),
                    directions.getListView().getItemAtPosition(0));
            assertEquals(activity.getString(R.string.manual_storage_to_private),
                    directions.getListView().getItemAtPosition(1));
            Shadows.shadowOf(directions).clickOnItem(1);
            AlertDialog confirm = ShadowAlertDialog.getLatestAlertDialog();
            assertTrue(Shadows.shadowOf(confirm).getMessage().toString().contains(
                    AppStorage.INSTANCE.sharedStoragePath(context)));
            confirm.getButton(AlertDialog.BUTTON_NEGATIVE).performClick();
            Shadows.shadowOf(Looper.getMainLooper()).idle();
            assertTrue(AppSettings.INSTANCE.prefersPublicStorage(context));
        }
    }

    @Test
    public void storageLocationDialogOffersDirectoryPickerAndManualInput() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        enableSharedStorage(context);
        try (ActivityController<SettingsActivity> controller =
                     Robolectric.buildActivity(SettingsActivity.class).setup()) {
            SettingsActivity activity = controller.get();
            AlertDialog options = openPublicDirectoryOptions(activity);
            assertNotNull(options);
            assertNoDialogMessage(options);
            assertEquals(activity.getString(R.string.link_path_opt_pick_folder),
                    options.getListView().getItemAtPosition(0).toString());
            assertEquals(activity.getString(R.string.link_path_opt_manual_input),
                    options.getListView().getItemAtPosition(1).toString());
            Shadows.shadowOf(options).clickOnItem(0);

            ShadowActivity.IntentForResult started =
                    Shadows.shadowOf(activity).getNextStartedActivityForResult();
            assertNotNull(started);
            assertEquals(Intent.ACTION_OPEN_DOCUMENT_TREE, started.intent.getAction());
            assertEquals(42, started.requestCode);
        }
    }

    @Test
    public void pickedFolderCanBeUsedDirectlyOrAsAliceHubParent() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        File volume = enableSharedStorage(context);
        File selected = new File(volume, "SelectedParent");
        assertTrue(selected.mkdirs());
        Uri treeUri = Uri.parse(
                "content://com.android.externalstorage.documents/tree/primary%3ASelectedParent");
        try (ActivityController<SettingsActivity> controller =
                     Robolectric.buildActivity(SettingsActivity.class).setup()) {
            SettingsActivity activity = controller.get();
            activity.onActivityResult(42, Activity.RESULT_OK, new Intent().setData(treeUri));
            AlertDialog mode = ShadowAlertDialog.getLatestAlertDialog();
            assertNotNull(mode);
            assertNoDialogMessage(mode);
            assertEquals(activity.getString(R.string.public_storage_directory_use_selected),
                    mode.getListView().getItemAtPosition(0).toString());
            assertEquals(activity.getString(R.string.public_storage_directory_use_child),
                    mode.getListView().getItemAtPosition(1).toString());

            Shadows.shadowOf(mode).clickOnItem(1);
            assertEquals(new File(selected, "AliceHub").getAbsoluteFile(),
                    new File(AppSettings.INSTANCE.getPublicStorageDirectory(activity)).getAbsoluteFile());
            assertTrue(new File(selected, "AliceHub").isDirectory());
        }
    }

    @Test
    public void manualInputOpensDialogWithCurrentPath() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        File volume = enableSharedStorage(context);
        try (ActivityController<SettingsActivity> controller =
                     Robolectric.buildActivity(SettingsActivity.class).setup()) {
            SettingsActivity activity = controller.get();
            AlertDialog options = openPublicDirectoryOptions(activity);
            Shadows.shadowOf(options).clickOnItem(1);
            AlertDialog inputDialog = ShadowAlertDialog.getLatestAlertDialog();
            Shadows.shadowOf(Looper.getMainLooper()).idle();
            EditText input = findEditText(inputDialog.getWindow().getDecorView());
            assertNotNull(input);
            assertEquals(AppStorage.INSTANCE.sharedStoragePath(activity), input.getText().toString());
        }
    }

    @Test
    public void manualInputCanAppendAliceHub() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        File volume = enableSharedStorage(context);
        try (ActivityController<SettingsActivity> controller =
                     Robolectric.buildActivity(SettingsActivity.class).setup()) {
            SettingsActivity activity = controller.get();
            AlertDialog options = openPublicDirectoryOptions(activity);
            Shadows.shadowOf(options).clickOnItem(1);
            AlertDialog inputDialog = ShadowAlertDialog.getLatestAlertDialog();
            Shadows.shadowOf(Looper.getMainLooper()).idle();
            EditText input = findEditText(inputDialog.getWindow().getDecorView());
            assertNotNull(input);
            input.setText("/storage/emulated/0/Custom");
            Button append = findButton(inputDialog.getWindow().getDecorView(),
                    activity.getString(R.string.public_storage_directory_append_alicehub));
            assertNotNull(append);
            Button rootChip = findButton(inputDialog.getWindow().getDecorView(),
                    activity.getString(R.string.manual_path_prefill_root, volume.getAbsolutePath()));
            assertNotNull(rootChip);
            assertSame(rootChip.getParent(), append.getParent());
            assertTrue(append.getParent() instanceof LinearLayout);
            assertEquals(LinearLayout.VERTICAL, ((LinearLayout) append.getParent()).getOrientation());
            append.performClick();
            assertEquals("/storage/emulated/0/Custom/AliceHub", input.getText().toString());
        }
    }

    @Test
    public void manualInputCanReadClipboard() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        enableSharedStorage(context);
        ClipboardManager clipboard = (ClipboardManager) context.getSystemService(Context.CLIPBOARD_SERVICE);
        clipboard.setPrimaryClip(ClipData.newPlainText("path", "sdcard/ClipboardGame"));
        try (ActivityController<SettingsActivity> controller =
                     Robolectric.buildActivity(SettingsActivity.class).setup()) {
            SettingsActivity activity = controller.get();
            AlertDialog options = openPublicDirectoryOptions(activity);
            Shadows.shadowOf(options).clickOnItem(1);
            AlertDialog inputDialog = ShadowAlertDialog.getLatestAlertDialog();
            EditText input = findEditText(inputDialog.getWindow().getDecorView());
            assertNotNull(input);
            Button readClipboard = findButton(inputDialog.getWindow().getDecorView(),
                    activity.getString(R.string.manual_path_read_clipboard));
            assertNotNull(readClipboard);
            readClipboard.performClick();
            assertEquals("sdcard/ClipboardGame", input.getText().toString());
        }
    }

    @Test
    public void manualExistenceCheckUsesParentForAliceHubPath() throws Exception {
        File volume = tmp.newFolder("check-volume");
        File parent = new File(volume, "MissingParent");
        File aliceHub = new File(parent, "AliceHub");
        assertEquals(parent.getAbsoluteFile(),
                PublicStorageDirectoryUi.INSTANCE.manualPathCheckDirectory(aliceHub).getAbsoluteFile());
        assertFalse(parent.exists());
        assertTrue(parent.mkdirs());
        assertTrue(PublicStorageDirectoryUi.INSTANCE.manualPathCheckDirectory(aliceHub).exists());

        File other = new File(volume, "MissingFolder");
        assertEquals(other.getAbsoluteFile(),
                PublicStorageDirectoryUi.INSTANCE.manualPathCheckDirectory(other).getAbsoluteFile());
    }

    @Test
    public void existingAliceHubChildIsReusedNotDuplicated() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        File volume = enableSharedStorage(context);
        File selected = new File(volume, "ExistingParent");
        File child = new File(selected, "AliceHub");
        assertTrue(child.mkdirs());
        File sentinel = new File(child, "keep.txt");
        Files.write(sentinel.toPath(), "keep".getBytes(StandardCharsets.UTF_8));
        Uri treeUri = Uri.parse(
                "content://com.android.externalstorage.documents/tree/primary%3AExistingParent");
        try (ActivityController<SettingsActivity> controller =
                     Robolectric.buildActivity(SettingsActivity.class).setup()) {
            SettingsActivity activity = controller.get();
            activity.onActivityResult(42, Activity.RESULT_OK, new Intent().setData(treeUri));
            AlertDialog mode = ShadowAlertDialog.getLatestAlertDialog();
            Shadows.shadowOf(mode).clickOnItem(1);

            assertEquals(child.getAbsoluteFile(),
                    new File(AppSettings.INSTANCE.getPublicStorageDirectory(activity)).getAbsoluteFile());
            assertEquals("keep", new String(Files.readAllBytes(sentinel.toPath()), StandardCharsets.UTF_8));
            assertEquals(1, selected.listFiles().length);
        }
    }

    @Test
    public void onboardingPublicPathCapsuleOpensDirectoryOptions() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        enableSharedStorage(context);
        try (ActivityController<OnboardingActivity> controller =
                     Robolectric.buildActivity(OnboardingActivity.class).setup()) {
            OnboardingActivity activity = controller.get();
            activity.findViewById(R.id.onboarding_next).performClick();
            View path = activity.findViewById(R.id.storage_public_path);
            assertNotNull(path);
            assertTrue(path.isEnabled());
            assertTrue(path.isClickable());
            assertNotNull(path.getBackground());
            path.performClick();
            Shadows.shadowOf(Looper.getMainLooper()).idle();

            AlertDialog options = ShadowAlertDialog.getLatestAlertDialog();
            assertNotNull(options);
            assertNoDialogMessage(options);
            assertEquals(activity.getString(R.string.link_path_opt_pick_folder),
                    options.getListView().getItemAtPosition(0).toString());
            assertEquals(activity.getString(R.string.link_path_opt_manual_input),
                    options.getListView().getItemAtPosition(1).toString());
        }
    }

    @Test
    public void onboardingPathCapsuleRequestsPermissionThenOpensDirectoryOptions() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        File volume = tmp.newFolder("onboarding-volume");
        ShadowEnvironment.setExternalStorageDirectory(volume.toPath());
        ShadowEnvironment.setExternalStorageState(Environment.MEDIA_MOUNTED);
        Shadows.shadowOf(context.getSystemService(AppOpsManager.class)).setMode(
                "android:manage_external_storage",
                context.getApplicationInfo().uid, context.getPackageName(), AppOpsManager.MODE_IGNORED);
        Intent permission = new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                Uri.parse("package:" + context.getPackageName()));
        ResolveInfo resolver = new ResolveInfo();
        resolver.activityInfo = new ActivityInfo();
        resolver.activityInfo.packageName = "com.android.settings";
        resolver.activityInfo.name = "AllFilesAccess";
        Shadows.shadowOf(context.getPackageManager()).addResolveInfoForIntent(permission, resolver);

        try (ActivityController<OnboardingActivity> controller =
                     Robolectric.buildActivity(OnboardingActivity.class).setup()) {
            OnboardingActivity activity = controller.get();
            activity.findViewById(R.id.onboarding_next).performClick();
            View path = activity.findViewById(R.id.storage_public_path);
            assertTrue(path.isEnabled());
            path.performClick();
            Shadows.shadowOf(Looper.getMainLooper()).idle();

            ShadowActivity.IntentForResult permissionRequest =
                    Shadows.shadowOf(activity).getNextStartedActivityForResult();
            assertNotNull(permissionRequest);
            assertEquals(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                    permissionRequest.intent.getAction());
            assertTrue(ShadowAlertDialog.getLatestAlertDialog() == null);

            setStorageAccess(context);
            // STORAGE_PERMISSION_REQUEST == 33
            activity.onActivityResult(33, Activity.RESULT_OK, null);
            Shadows.shadowOf(Looper.getMainLooper()).idle();

            AlertDialog options = ShadowAlertDialog.getLatestAlertDialog();
            assertNotNull(options);
            assertNoDialogMessage(options);
            assertEquals(activity.getString(R.string.link_path_opt_pick_folder),
                    options.getListView().getItemAtPosition(0).toString());
        }
    }

    @Test
    public void restoreDefaultDirectoryClearsOverrideToNull() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        File volume = enableSharedStorage(context);
        File custom = new File(volume, "CustomAliceHub");
        assertTrue(custom.mkdirs());
        AppSettings.INSTANCE.setPublicStorageDirectory(context, custom.getAbsolutePath());
        assertFalse(AppStorage.INSTANCE.isUsingDefaultSharedStorageDirectory(context));

        try (ActivityController<SettingsActivity> controller =
                     Robolectric.buildActivity(SettingsActivity.class).setup()) {
            SettingsActivity activity = controller.get();
            AlertDialog options = openPublicDirectoryOptions(activity);
            assertEquals(3, options.getListView().getCount());
            assertEquals(activity.getString(R.string.public_storage_directory_restore_default),
                    options.getListView().getItemAtPosition(2).toString());

            Shadows.shadowOf(options).clickOnItem(2);
            Shadows.shadowOf(Looper.getMainLooper()).idle();

            assertNull(AppSettings.INSTANCE.getPublicStorageDirectory(activity));
            assertTrue(AppStorage.INSTANCE.isUsingDefaultSharedStorageDirectory(activity));
        }
    }

    @Test
    public void rejectsTopLevelMediaFoldersDirectlyButAllowsAliceHubSubfolder() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        File volume = enableSharedStorage(context);
        File dcim = new File(volume, "DCIM");
        assertTrue(dcim.mkdirs());
        Uri dcimUri = Uri.parse(
                "content://com.android.externalstorage.documents/tree/primary%3ADCIM");

        try (ActivityController<SettingsActivity> controller =
                     Robolectric.buildActivity(SettingsActivity.class).setup()) {
            SettingsActivity activity = controller.get();
            // Selecting DCIM directly must be rejected.
            activity.onActivityResult(42, Activity.RESULT_OK, new Intent().setData(dcimUri));
            AlertDialog mode = ShadowAlertDialog.getLatestAlertDialog();
            Shadows.shadowOf(mode).clickOnItem(0);
            assertNull(AppSettings.INSTANCE.getPublicStorageDirectory(activity));

            // Creating and using DCIM/AliceHub is allowed.
            activity.onActivityResult(42, Activity.RESULT_OK, new Intent().setData(dcimUri));
            AlertDialog modeChild = ShadowAlertDialog.getLatestAlertDialog();
            Shadows.shadowOf(modeChild).clickOnItem(1);
            assertEquals(new File(dcim, "AliceHub").getAbsoluteFile(),
                    new File(AppSettings.INSTANCE.getPublicStorageDirectory(activity)).getAbsoluteFile());
        }
    }

    @Test
    public void settingsPathPillWithoutPermissionDoesNotFlipPrefAndOpensEditorAfterGrant() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        File volume = tmp.newFolder("settings-perm-volume");
        ShadowEnvironment.setExternalStorageDirectory(volume.toPath());
        ShadowEnvironment.setExternalStorageState(Environment.MEDIA_MOUNTED);
        AppSettings.INSTANCE.setPublicStorage(context, false);
        AppSettings.INSTANCE.setPublicStorageDirectory(context, null);
        Shadows.shadowOf(context.getSystemService(AppOpsManager.class)).setMode(
                "android:manage_external_storage",
                context.getApplicationInfo().uid, context.getPackageName(), AppOpsManager.MODE_IGNORED);
        Intent permission = new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                Uri.parse("package:" + context.getPackageName()));
        ResolveInfo resolver = new ResolveInfo();
        resolver.activityInfo = new ActivityInfo();
        resolver.activityInfo.packageName = "com.android.settings";
        resolver.activityInfo.name = "AllFilesAccess";
        Shadows.shadowOf(context.getPackageManager()).addResolveInfoForIntent(permission, resolver);

        try (ActivityController<SettingsActivity> controller =
                     Robolectric.buildActivity(SettingsActivity.class).setup()) {
            SettingsActivity activity = controller.get();
            activity.findViewById(R.id.row_settings_storage).performClick();
            AlertDialog storage = ShadowAlertDialog.getLatestAlertDialog();
            assertNotNull(storage);
            storage.findViewById(R.id.storage_option_public).performClick();
            View change = storage.findViewById(R.id.storage_public_path);
            assertTrue(change.isEnabled());
            change.performClick();
            Shadows.shadowOf(Looper.getMainLooper()).idle();

            // Must NOT flip prefersPublicStorage before permission & directory are applied.
            assertFalse(AppSettings.INSTANCE.prefersPublicStorage(activity));
            ShadowActivity.IntentForResult permReq =
                    Shadows.shadowOf(activity).getNextStartedActivityForResult();
            assertNotNull(permReq);
            assertEquals(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION, permReq.intent.getAction());

            // After permission is granted, Settings must open directory options rather than migrating to default.
            setStorageAccess(context);
            activity.onActivityResult(33, Activity.RESULT_OK, null);
            Shadows.shadowOf(Looper.getMainLooper()).idle();

            AlertDialog options = ShadowAlertDialog.getLatestAlertDialog();
            assertNotNull(options);
            assertEquals(activity.getString(R.string.link_path_opt_pick_folder),
                    options.getListView().getItemAtPosition(0).toString());
            assertFalse(new File(volume, "AliceHub").exists());
        }
    }

    @Test
    public void mountAliasCannotBypassSymlinkValidationAndPersistsCanonicalPath() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        File realVolume = enableSharedStorage(context);
        File knownAlias = new File(tmp.getRoot(), "self_primary_alias");
        Files.createSymbolicLink(knownAlias.toPath(), realVolume.toPath());
        File arbitraryAlias = new File(tmp.getRoot(), "untrusted_alias");
        Files.createSymbolicLink(arbitraryAlias.toPath(), realVolume.toPath());

        File realGames = new File(realVolume, "Games");
        assertTrue(realGames.mkdirs());
        File symlinkUnderVolume = new File(realVolume, "MySymlink");
        Files.createSymbolicLink(symlinkUnderVolume.toPath(), realGames.toPath());
        File loopToRoot = new File(realVolume, "LoopToRoot");
        Files.createSymbolicLink(loopToRoot.toPath(), realVolume.toPath());

        PublicStorageDirectoryUi.INSTANCE.setExtraMountRootAliasesForTest$app_debug(
                Collections.singleton(knownAlias.toPath()));
        try (ActivityController<SettingsActivity> controller =
                     Robolectric.buildActivity(SettingsActivity.class).setup()) {
            SettingsActivity activity = controller.get();

            // Symlink under known mount alias must be REJECTED.
            assertNull(PublicStorageDirectoryUi.INSTANCE.validateDirectoryCandidateForTest$app_debug(
                    activity, new File(knownAlias, "MySymlink/AliceHub")));

            // Symlink under real volume must be REJECTED.
            assertNull(PublicStorageDirectoryUi.INSTANCE.validateDirectoryCandidateForTest$app_debug(
                    activity, new File(realVolume, "MySymlink/AliceHub")));

            // Symlink pointing back to root so canonical path equals defaultDir must STILL be REJECTED.
            assertNull(PublicStorageDirectoryUi.INSTANCE.validateDirectoryCandidateForTest$app_debug(
                    activity, new File(realVolume, "LoopToRoot/AliceHub")));
            assertNull(PublicStorageDirectoryUi.INSTANCE.validateDirectoryCandidateForTest$app_debug(
                    activity, new File(knownAlias, "LoopToRoot/AliceHub")));

            // Arbitrary non-mount symlink pointing to volume root must be REJECTED.
            assertNull(PublicStorageDirectoryUi.INSTANCE.validateDirectoryCandidateForTest$app_debug(
                    activity, new File(arbitraryAlias, "Games/AliceHub")));

            // Known mount alias with real subdirectories is accepted and canonicalized.
            File accepted = PublicStorageDirectoryUi.INSTANCE.validateDirectoryCandidateForTest$app_debug(
                    activity, new File(knownAlias, "Games/AliceHub"));
            assertNotNull(accepted);
            assertEquals(new File(realGames, "AliceHub").getCanonicalPath(), accepted.getAbsolutePath());

            // Known mount alias pointing to default AliceHub directory is accepted and canonicalized.
            File acceptedDefault = PublicStorageDirectoryUi.INSTANCE.validateDirectoryCandidateForTest$app_debug(
                    activity, new File(knownAlias, "AliceHub"));
            assertNotNull(acceptedDefault);
            assertEquals(new File(realVolume, "AliceHub").getCanonicalPath(), acceptedDefault.getAbsolutePath());
        } finally {
            PublicStorageDirectoryUi.INSTANCE.setExtraMountRootAliasesForTest$app_debug(Collections.emptySet());
        }
    }

    @Test
    public void storageLocationDialogGuardsRunningGameAndIgnoresNoOpSelection() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        enableSharedStorage(context);
        ActivityManager manager = context.getSystemService(ActivityManager.class);
        try (ActivityController<SettingsActivity> controller =
                     Robolectric.buildActivity(SettingsActivity.class).setup()) {
            SettingsActivity activity = controller.get();
            Shadows.shadowOf(manager).setProcesses(Collections.singletonList(
                    new ActivityManager.RunningAppProcessInfo(
                            activity.getPackageName() + ":game", 9910,
                            new String[]{activity.getPackageName()})));

            // Clicking OK without changing Shared -> Private is a no-op (must NOT prompt to kill game).
            activity.findViewById(R.id.row_settings_storage).performClick();
            AlertDialog storageNoOp = ShadowAlertDialog.getLatestAlertDialog();
            assertNotNull(storageNoOp);
            storageNoOp.getButton(AlertDialog.BUTTON_POSITIVE).performClick();
            Shadows.shadowOf(Looper.getMainLooper()).idle();
            assertTrue(AppSettings.INSTANCE.prefersPublicStorage(activity));
            assertSame(storageNoOp, ShadowAlertDialog.getLatestAlertDialog());

            // Switching Shared -> Private while game is running must prompt ensureGameNotRunning and NOT mutate yet.
            activity.findViewById(R.id.row_settings_storage).performClick();
            AlertDialog storageSwitch = ShadowAlertDialog.getLatestAlertDialog();
            assertNotNull(storageSwitch);
            storageSwitch.findViewById(R.id.storage_option_private).performClick();
            storageSwitch.getButton(AlertDialog.BUTTON_POSITIVE).performClick();
            Shadows.shadowOf(Looper.getMainLooper()).idle();

            assertTrue("Must not flip storage while game is still running",
                    AppSettings.INSTANCE.prefersPublicStorage(activity));
            AlertDialog runningPrompt = ShadowAlertDialog.getLatestAlertDialog();
            assertNotNull(runningPrompt);
            assertFalse(runningPrompt == storageSwitch);
            // Dismiss without confirming -> preference stays unchanged.
            runningPrompt.getButton(AlertDialog.BUTTON_NEGATIVE).performClick();
            Shadows.shadowOf(Looper.getMainLooper()).idle();
            assertTrue(AppSettings.INSTANCE.prefersPublicStorage(activity));
        } finally {
            Shadows.shadowOf(manager).setProcesses(Collections.emptyList());
        }
    }

    @Test
    public void storageLocationDialogBlocksSwitchWhileDownloadIsActive() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        enableSharedStorage(context);
        java.lang.reflect.Field field = AppUpdater.class.getDeclaredField("downloadActive");
        field.setAccessible(true);
        java.util.concurrent.atomic.AtomicBoolean downloadActive =
                (java.util.concurrent.atomic.AtomicBoolean) field.get(AppUpdater.INSTANCE);
        downloadActive.set(true);
        try (ActivityController<SettingsActivity> controller =
                     Robolectric.buildActivity(SettingsActivity.class).setup()) {
            SettingsActivity activity = controller.get();
            activity.findViewById(R.id.row_settings_storage).performClick();
            AlertDialog storage = ShadowAlertDialog.getLatestAlertDialog();
            assertNotNull(storage);
            storage.findViewById(R.id.storage_option_private).performClick();
            storage.getButton(AlertDialog.BUTTON_POSITIVE).performClick();
            Shadows.shadowOf(Looper.getMainLooper()).idle();

            assertTrue("Storage mode must remain public while updater download is active",
                    AppSettings.INSTANCE.prefersPublicStorage(activity));
            assertEquals(activity.getString(R.string.public_storage_directory_busy),
                    ShadowToast.getTextOfLatestToast());
        } finally {
            downloadActive.set(false);
        }
    }

    @Test
    public void publicStorageDirectoryDialogChecksBusyBeforePromptingRunningGame() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        enableSharedStorage(context);
        ActivityManager manager = context.getSystemService(ActivityManager.class);
        java.lang.reflect.Field field = AppUpdater.class.getDeclaredField("downloadActive");
        field.setAccessible(true);
        java.util.concurrent.atomic.AtomicBoolean downloadActive =
                (java.util.concurrent.atomic.AtomicBoolean) field.get(AppUpdater.INSTANCE);
        downloadActive.set(true);
        Shadows.shadowOf(manager).setProcesses(Collections.singletonList(
                new ActivityManager.RunningAppProcessInfo(
                        context.getPackageName() + ":game", 9912,
                        new String[]{context.getPackageName()})));
        try (ActivityController<SettingsActivity> controller =
                     Robolectric.buildActivity(SettingsActivity.class).setup()) {
            SettingsActivity activity = controller.get();
            ShadowToast.reset();
            activity.findViewById(R.id.row_settings_storage).performClick();
            AlertDialog storage = ShadowAlertDialog.getLatestAlertDialog();
            assertNotNull(storage);
            View change = storage.findViewById(R.id.storage_public_path);
            assertNotNull(change);
            change.performClick();
            Shadows.shadowOf(Looper.getMainLooper()).idle();

            assertEquals(activity.getString(R.string.public_storage_directory_busy),
                    ShadowToast.getTextOfLatestToast());
            assertSame("Must not open ensureGameNotRunning dialog while relocation is busy",
                    storage, ShadowAlertDialog.getLatestAlertDialog());
            assertFalse(storage.isShowing());
        } finally {
            downloadActive.set(false);
            Shadows.shadowOf(manager).setProcesses(Collections.emptyList());
        }
    }

    @Test
    public void obtainGameListDoesNotRelocateWhileGameProcessIsRunning() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        File volume = enableSharedStorage(context);
        assertTrue(new File(volume, "AliceHub/games").mkdirs());
        ActivityManager manager = context.getSystemService(ActivityManager.class);
        try (ActivityController<SettingsActivity> controller =
                     Robolectric.buildActivity(SettingsActivity.class).setup()) {
            SettingsActivity activity = controller.get();
            GameList initial = LauncherActivity.Companion.obtainGameList(activity, true);
            assertNotNull(initial);

            Shadows.shadowOf(manager).setProcesses(Collections.singletonList(
                    new ActivityManager.RunningAppProcessInfo(
                            activity.getPackageName() + ":game", 9911,
                            new String[]{activity.getPackageName()})));
            AppSettings.INSTANCE.setPublicStorage(activity, false);

            GameList duringGame = LauncherActivity.Companion.obtainGameList(activity, false);
            assertSame("Must not recreate/relocate GameList while :game is running", initial, duringGame);

            Shadows.shadowOf(manager).setProcesses(Collections.emptyList());
            GameList afterExit = LauncherActivity.Companion.obtainGameList(activity, false);
            assertFalse("GameList should relocate once :game has exited", afterExit == initial);
        } finally {
            Shadows.shadowOf(manager).setProcesses(Collections.emptyList());
        }
    }
}
