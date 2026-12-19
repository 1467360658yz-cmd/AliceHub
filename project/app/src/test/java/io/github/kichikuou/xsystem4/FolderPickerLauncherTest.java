package io.github.kichikuou.xsystem4;

import android.app.Activity;
import android.app.AlertDialog;
import android.app.AppOpsManager;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.os.Looper;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.Shadows;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowActivity;
import org.robolectric.shadows.ShadowAlertDialog;
import org.robolectric.shadows.ShadowToast;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
public class FolderPickerLauncherTest {
    public static class NativeFallbackActivity extends Activity {
        @Override
        public void startActivityForResult(Intent intent, int requestCode) {
            if (intent.getPackage() == null) {
                throw new ActivityNotFoundException("OEM folder picker missing");
            }
            super.startActivityForResult(intent, requestCode);
        }
    }

    public static class NoFolderPickerActivity extends Activity {
        @Override
        public void startActivityForResult(Intent intent, int requestCode) {
            throw new ActivityNotFoundException("folder picker missing");
        }
    }

    public static class SecurityFallbackActivity extends Activity {
        @Override
        public void startActivityForResult(Intent intent, int requestCode) {
            if (intent.getPackage() == null) {
                throw new SecurityException("OEM folder picker denied");
            }
            super.startActivityForResult(intent, requestCode);
        }
    }

    public static class AllSecurityErrorActivity extends Activity {
        @Override
        public void startActivityForResult(Intent intent, int requestCode) {
            throw new SecurityException("folder picker denied");
        }
    }

    @Test
    public void launchesImplicitTreePickerFirst() {
        try (ActivityController<Activity> controller =
                     Robolectric.buildActivity(Activity.class).setup()) {
            Activity activity = controller.get();
            assertTrue(FolderPickerLauncher.INSTANCE.launch(activity, 777));
            ShadowActivity.IntentForResult started =
                    Shadows.shadowOf(activity).getNextStartedActivityForResult();
            assertNotNull(started);
            assertEquals(777, started.requestCode);
            assertEquals(Intent.ACTION_OPEN_DOCUMENT_TREE, started.intent.getAction());
            assertNull(started.intent.getPackage());
            assertTrue((started.intent.getFlags() & Intent.FLAG_GRANT_READ_URI_PERMISSION) != 0);
            assertTrue((started.intent.getFlags() & Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION) != 0);
            assertTrue((started.intent.getFlags() & Intent.FLAG_GRANT_PREFIX_URI_PERMISSION) != 0);
        }
    }

    @Test
    public void fallsBackToNativeDocumentsUiWhenOemPickerIsMissing() {
        try (ActivityController<NativeFallbackActivity> controller =
                     Robolectric.buildActivity(NativeFallbackActivity.class).setup()) {
            NativeFallbackActivity activity = controller.get();
            assertTrue(FolderPickerLauncher.INSTANCE.launch(activity, 778));
            ShadowActivity.IntentForResult started =
                    Shadows.shadowOf(activity).getNextStartedActivityForResult();
            assertNotNull(started);
            assertEquals(778, started.requestCode);
            assertEquals(Intent.ACTION_OPEN_DOCUMENT_TREE, started.intent.getAction());
            assertEquals("com.android.documentsui", started.intent.getPackage());
        }
    }

    @Test
    public void returnsFalseWhenNoPickerOrNativeFallbackIsAvailable() {
        try (ActivityController<NoFolderPickerActivity> controller =
                     Robolectric.buildActivity(NoFolderPickerActivity.class).setup()) {
            assertFalse(FolderPickerLauncher.INSTANCE.launch(controller.get(), 779));
        }
    }

    @Test
    public void fallsBackToNativeDocumentsUiWhenImplicitPickerThrowsSecurityException() {
        try (ActivityController<SecurityFallbackActivity> controller =
                     Robolectric.buildActivity(SecurityFallbackActivity.class).setup()) {
            SecurityFallbackActivity activity = controller.get();
            assertTrue(FolderPickerLauncher.INSTANCE.launch(activity, 780));
            ShadowActivity.IntentForResult started =
                    Shadows.shadowOf(activity).getNextStartedActivityForResult();
            assertNotNull(started);
            assertEquals("com.android.documentsui", started.intent.getPackage());
        }
    }

    @Test
    public void returnsFalseWhenAllFolderPickersThrowSecurityException() {
        try (ActivityController<AllSecurityErrorActivity> controller =
                     Robolectric.buildActivity(AllSecurityErrorActivity.class).setup()) {
            assertFalse(FolderPickerLauncher.INSTANCE.launch(controller.get(), 781));
        }
    }

    @Test
    public void launchRespectsWriteAndPersistableFlagParameters() {
        try (ActivityController<Activity> controller =
                     Robolectric.buildActivity(Activity.class).setup()) {
            Activity activity = controller.get();
            assertTrue(FolderPickerLauncher.INSTANCE.launch(activity, 782, true, false));
            ShadowActivity.IntentForResult writeStarted =
                    Shadows.shadowOf(activity).getNextStartedActivityForResult();
            assertNotNull(writeStarted);
            assertTrue((writeStarted.intent.getFlags() & Intent.FLAG_GRANT_READ_URI_PERMISSION) != 0);
            assertTrue((writeStarted.intent.getFlags() & Intent.FLAG_GRANT_WRITE_URI_PERMISSION) != 0);
            assertEquals(0, writeStarted.intent.getFlags() & Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
            assertEquals(0, writeStarted.intent.getFlags() & Intent.FLAG_GRANT_PREFIX_URI_PERMISSION);

            assertTrue(FolderPickerLauncher.INSTANCE.launch(activity, 783, false, false));
            ShadowActivity.IntentForResult readOnlyStarted =
                    Shadows.shadowOf(activity).getNextStartedActivityForResult();
            assertNotNull(readOnlyStarted);
            assertTrue((readOnlyStarted.intent.getFlags() & Intent.FLAG_GRANT_READ_URI_PERMISSION) != 0);
            assertEquals(0, readOnlyStarted.intent.getFlags() & Intent.FLAG_GRANT_WRITE_URI_PERMISSION);
            assertEquals(0, readOnlyStarted.intent.getFlags() & Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
        }
    }

    @Test
    public void localGameImportDialogHandlesUnavailableFolderPickerGracefully() {
        try (ActivityController<AllSecurityErrorActivity> controller =
                     Robolectric.buildActivity(AllSecurityErrorActivity.class).setup()) {
            AllSecurityErrorActivity activity = controller.get();
            GameCatalog.INSTANCE.showLocalGameImportDialog(
                    activity,
                    R.string.action_import_other_game,
                    901,
                    902
            );
            AlertDialog dlg = ShadowAlertDialog.getLatestAlertDialog();
            assertNotNull(dlg);
            Shadows.shadowOf(dlg).clickOnItem(1);
            Shadows.shadowOf(Looper.getMainLooper()).idle();
            assertNotNull(ShadowToast.getTextOfLatestToast());
        }
    }

    @Test
    public void linkedPathChooserFallsBackToManualInputOnSecurityException() {
        try (ActivityController<AllSecurityErrorActivity> controller =
                     Robolectric.buildActivity(AllSecurityErrorActivity.class).setup()) {
            AllSecurityErrorActivity activity = controller.get();
            Shadows.shadowOf(activity.getSystemService(AppOpsManager.class)).setMode(
                    "android:manage_external_storage",
                    activity.getApplicationInfo().uid,
                    activity.getPackageName(),
                    AppOpsManager.MODE_ALLOWED);
            LinkedPathUi.INSTANCE.showLinkPathChooser(
                    activity,
                    903,
                    () -> kotlin.Unit.INSTANCE,
                    file -> kotlin.Unit.INSTANCE,
                    dlg -> kotlin.Unit.INSTANCE
            );
            AlertDialog chooser = ShadowAlertDialog.getLatestAlertDialog();
            assertNotNull(chooser);
            Shadows.shadowOf(chooser).clickOnItem(0);
            Shadows.shadowOf(Looper.getMainLooper()).idle();
            AlertDialog manual = ShadowAlertDialog.getLatestAlertDialog();
            assertNotNull(manual);
            assertEquals(activity.getString(R.string.link_path_manual_title),
                    Shadows.shadowOf(manual).getTitle().toString());
        }
    }
}
