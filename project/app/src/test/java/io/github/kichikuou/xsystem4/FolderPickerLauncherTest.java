package io.github.kichikuou.xsystem4;

import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.Intent;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.Shadows;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowActivity;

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
}
