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
import static org.junit.Assert.assertTrue;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
public class DocumentPickerLauncherTest {
    public static class DocumentPickerMissingActivity extends Activity {
        @Override
        public void startActivityForResult(Intent intent, int requestCode) {
            if (Intent.ACTION_OPEN_DOCUMENT.equals(intent.getAction())) {
                throw new ActivityNotFoundException("document picker missing");
            }
            super.startActivityForResult(intent, requestCode);
        }
    }

    public static class NoPickerActivity extends Activity {
        @Override
        public void startActivityForResult(Intent intent, int requestCode) {
            throw new ActivityNotFoundException("picker missing");
        }
    }

    public static class DocumentPickerSecurityErrorActivity extends Activity {
        @Override
        public void startActivityForResult(Intent intent, int requestCode) {
            if (Intent.ACTION_OPEN_DOCUMENT.equals(intent.getAction())) {
                throw new SecurityException("document picker denied");
            }
            super.startActivityForResult(intent, requestCode);
        }
    }

    public static class AllPickersSecurityErrorActivity extends Activity {
        @Override
        public void startActivityForResult(Intent intent, int requestCode) {
            throw new SecurityException("picker denied");
        }
    }

    @Test
    public void opensTheDefaultDocumentPickerDirectlyWithoutAChooserWrapper() {
        try (ActivityController<Activity> controller =
                     Robolectric.buildActivity(Activity.class).setup()) {
            Activity activity = controller.get();
            assertTrue(DocumentPickerLauncher.INSTANCE.launch(activity, 777, true, "Pick"));
            ShadowActivity.IntentForResult started =
                    Shadows.shadowOf(activity).getNextStartedActivityForResult();
            assertNotNull(started);
            Intent intent = started.intent;
            assertEquals(777, started.requestCode);
            // This must be the same direct ACTION_OPEN_DOCUMENT call used by font import,
            // not Intent.createChooser(ACTION_OPEN_DOCUMENT).
            assertEquals(Intent.ACTION_OPEN_DOCUMENT, intent.getAction());
            assertTrue(intent.hasCategory(Intent.CATEGORY_OPENABLE));
            assertEquals("*/*", intent.getType());
            assertTrue(intent.getBooleanExtra(Intent.EXTRA_ALLOW_MULTIPLE, false));
            assertTrue((intent.getFlags() & Intent.FLAG_GRANT_READ_URI_PERMISSION) != 0);
        }
    }

    @Test
    public void fallsBackToPlatformGetContentWhenNoDocumentPickerIsAvailable() {
        try (ActivityController<DocumentPickerMissingActivity> controller =
                     Robolectric.buildActivity(DocumentPickerMissingActivity.class).setup()) {
            DocumentPickerMissingActivity activity = controller.get();
            assertTrue(DocumentPickerLauncher.INSTANCE.launch(activity, 778, true, "Pick"));
            ShadowActivity.IntentForResult started =
                    Shadows.shadowOf(activity).getNextStartedActivityForResult();
            assertNotNull(started);
            Intent chooser = started.intent;
            assertEquals(778, started.requestCode);
            assertEquals(Intent.ACTION_CHOOSER, chooser.getAction());
            Intent fallback = chooser.getParcelableExtra(Intent.EXTRA_INTENT);
            assertNotNull(fallback);
            assertEquals(Intent.ACTION_GET_CONTENT, fallback.getAction());
            assertTrue(fallback.hasCategory(Intent.CATEGORY_OPENABLE));
            assertEquals("*/*", fallback.getType());
            assertTrue(fallback.getBooleanExtra(Intent.EXTRA_ALLOW_MULTIPLE, false));
        }
    }

    @Test
    public void returnsFalseWhenNeitherPickerIsAvailable() {
        try (ActivityController<NoPickerActivity> controller =
                     Robolectric.buildActivity(NoPickerActivity.class).setup()) {
            assertFalse(DocumentPickerLauncher.INSTANCE.launch(
                    controller.get(), 779, false, "Pick"));
        }
    }

    @Test
    public void fallsBackToPlatformGetContentWhenDocumentPickerThrowsSecurityException() {
        try (ActivityController<DocumentPickerSecurityErrorActivity> controller =
                     Robolectric.buildActivity(DocumentPickerSecurityErrorActivity.class).setup()) {
            DocumentPickerSecurityErrorActivity activity = controller.get();
            assertTrue(DocumentPickerLauncher.INSTANCE.launch(activity, 780, false, "Pick"));
            ShadowActivity.IntentForResult started =
                    Shadows.shadowOf(activity).getNextStartedActivityForResult();
            assertNotNull(started);
            Intent chooser = started.intent;
            assertEquals(780, started.requestCode);
            assertEquals(Intent.ACTION_CHOOSER, chooser.getAction());
            Intent fallback = chooser.getParcelableExtra(Intent.EXTRA_INTENT);
            assertNotNull(fallback);
            assertEquals(Intent.ACTION_GET_CONTENT, fallback.getAction());
        }
    }

    @Test
    public void returnsFalseWhenBothPickersThrowSecurityException() {
        try (ActivityController<AllPickersSecurityErrorActivity> controller =
                     Robolectric.buildActivity(AllPickersSecurityErrorActivity.class).setup()) {
            assertFalse(DocumentPickerLauncher.INSTANCE.launch(
                    controller.get(), 781, false, "Pick"));
        }
    }
}
