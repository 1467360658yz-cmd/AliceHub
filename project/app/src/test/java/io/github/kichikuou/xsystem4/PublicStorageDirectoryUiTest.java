package io.github.kichikuou.xsystem4;

import android.app.Activity;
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

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;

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
}
