package io.github.kichikuou.xsystem4;

import android.app.Activity;
import android.app.AlertDialog;
import android.app.Dialog;
import android.content.Context;
import android.graphics.Color;
import android.hardware.display.DisplayManager;
import android.os.Build;
import android.os.Looper;
import android.view.Display;
import android.view.View;
import android.view.WindowManager;
import android.widget.LinearLayout;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.Shadows;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.ConscryptMode;
import org.robolectric.shadows.ShadowAlertDialog;
import org.robolectric.shadows.ShadowDisplayManager;

import java.util.concurrent.TimeUnit;

import static org.junit.Assert.*;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
@ConscryptMode(ConscryptMode.Mode.OFF)
public class HighRefreshRateTest {
    private static Display.Mode mode(int id, int width, int height, float hz) throws Exception {
        return Display.Mode.class.getConstructor(int.class, int.class, int.class, float.class)
                .newInstance(id, width, height, hz);
    }

    private static Display defaultDisplay() {
        DisplayManager dm = (DisplayManager) RuntimeEnvironment.getApplication()
                .getSystemService(Context.DISPLAY_SERVICE);
        return dm.getDisplay(Display.DEFAULT_DISPLAY);
    }

    private static void setDisplayModes(Display.Mode... modes) {
        ShadowDisplayManager.setSupportedModes(defaultDisplay().getDisplayId(), modes);
    }

    private static void setDefaultHighRefreshModes(float peakHz) throws Exception {
        Display display = defaultDisplay();
        Display.Mode base = display.getMode();
        int w = base.getPhysicalWidth(), h = base.getPhysicalHeight();
        ShadowDisplayManager.setSupportedModes(display.getDisplayId(),
                mode(base.getModeId(), w, h, 60f),
                mode(11, w * 2, h * 2, 144f),
                mode(12, w, h, peakHz));
    }

    private static int expectedModeId(int modeId) {
        return Build.VERSION.SDK_INT < 30 ? modeId : 0;
    }

    @Test
    @Config(sdk = 35)
    public void scrollingViewsRequestHighFrameRateWithoutLockingDisplayMode() {
        Context app = RuntimeEnvironment.getApplication();
        AppSettings.INSTANCE.completeOnboarding(app, false);
        AppSettings.INSTANCE.setUpdateCheckEnabled(app, false);
        View explicit = new View(app);
        explicit.setRequestedFrameRate(60f);
        HighRefreshRate.INSTANCE.preferSmoothScrolling(explicit);
        assertEquals(60f, explicit.getRequestedFrameRate(), 0f);
        try (ActivityController<LauncherActivity> c = Robolectric.buildActivity(LauncherActivity.class).setup()) {
            assertEquals(View.REQUESTED_FRAME_RATE_CATEGORY_HIGH,
                    c.get().findViewById(R.id.list).getRequestedFrameRate(), 0f);
            assertEquals(0, c.get().getWindow().getAttributes().preferredDisplayModeId);
        }
        try (ActivityController<SettingsActivity> c = Robolectric.buildActivity(SettingsActivity.class).setup()) {
            assertEquals(View.REQUESTED_FRAME_RATE_CATEGORY_HIGH,
                    c.get().findViewById(R.id.settings_scroll_view).getRequestedFrameRate(), 0f);
        }
        try (ActivityController<DeveloperSettingsActivity> c =
                     Robolectric.buildActivity(DeveloperSettingsActivity.class).setup()) {
            assertEquals(View.REQUESTED_FRAME_RATE_CATEGORY_HIGH,
                    c.get().findViewById(R.id.dev_scroll_view).getRequestedFrameRate(), 0f);
        }
        try (ActivityController<AboutActivity> c = Robolectric.buildActivity(AboutActivity.class).setup()) {
            assertEquals(View.REQUESTED_FRAME_RATE_CATEGORY_HIGH,
                    c.get().findViewById(R.id.about_scroll_view).getRequestedFrameRate(), 0f);
        }
    }

    @Test
    @Config(sdk = {28, 34})
    public void settingsKeepsSwatchesAndRequests120HzContinuouslyAcrossLifecycle() throws Exception {
        setDefaultHighRefreshModes(120f);
        int expectedMode = expectedModeId(12);
        try (ActivityController<SettingsActivity> c = Robolectric.buildActivity(SettingsActivity.class).setup()) {
            SettingsActivity activity = c.get();
            LinearLayout strip = activity.findViewById(R.id.settings_palette_strip);
            Object first = strip.getChildAt(0);

            WindowManager.LayoutParams attrs = activity.getWindow().getAttributes();
            assertEquals(expectedMode, attrs.preferredDisplayModeId);
            assertEquals(120f, attrs.preferredRefreshRate, 0f);

            // Stays active while idle (does not drop back to 60 Hz after 600 ms).
            Shadows.shadowOf(Looper.getMainLooper()).idleFor(2, TimeUnit.SECONDS);
            assertEquals(expectedMode, attrs.preferredDisplayModeId);
            assertEquals(120f, attrs.preferredRefreshRate, 0f);

            // Stays active across pause/resume and preserves palette swatches.
            c.pause();
            assertEquals(expectedMode, attrs.preferredDisplayModeId);
            assertEquals(120f, attrs.preferredRefreshRate, 0f);

            // If OS clears attributes while paused, resume restores 120 Hz immediately.
            attrs.preferredDisplayModeId = 0;
            attrs.preferredRefreshRate = 0f;
            c.resume();
            assertSame(first, strip.getChildAt(0));
            assertEquals(expectedMode, attrs.preferredDisplayModeId);
            assertEquals(120f, attrs.preferredRefreshRate, 0f);

            // Focus regain also reapplies 120 Hz if cleared externally.
            attrs.preferredDisplayModeId = 0;
            attrs.preferredRefreshRate = 0f;
            activity.onWindowFocusChanged(true);
            assertEquals(expectedMode, attrs.preferredDisplayModeId);
            assertEquals(120f, attrs.preferredRefreshRate, 0f);
        }
    }

    @Test
    @Config(sdk = {28, 34})
    public void allUiScreensRequestHighRefreshRateAutomaticallyOnOpen() throws Exception {
        setDefaultHighRefreshModes(120f);
        @SuppressWarnings("unchecked")
        Class<? extends Activity>[] screens = new Class[]{
                LauncherActivity.class,
                OnboardingActivity.class,
                SettingsActivity.class,
                DeveloperSettingsActivity.class,
                RenderTestActivity.class,
                AboutActivity.class,
                LicensesMenuActivity.class,
                GamepadSettingsActivity.class,
                GamepadEditorActivity.class,
                AiTranslateSettingsActivity.class,
                FontSettingsActivity.class,
                SaveManagerActivity.class,
                ManualActivity.class,
        };
        int verified = 0;
        for (Class<? extends Activity> screen : screens) {
            try (ActivityController<? extends Activity> c = Robolectric.buildActivity(screen).setup()) {
                Activity activity = c.get();
                if (activity.isFinishing()) {
                    continue;
                }
                verified++;
                WindowManager.LayoutParams attrs = activity.getWindow().getAttributes();
                assertEquals(screen.getSimpleName() + " should match SDK-aware display mode lock",
                        expectedModeId(12), attrs.preferredDisplayModeId);
                assertEquals(screen.getSimpleName() + " should request 120Hz refresh rate",
                        120f, attrs.preferredRefreshRate, 0f);
            }
        }
        assertTrue("Expected at least 10 UI activities to be verified directly, got " + verified, verified >= 10);
    }

    @Test
    public void everyManifestUiActivityIsCoveredByHighRefreshRate() throws Exception {
        Context ctx = RuntimeEnvironment.getApplication();
        android.content.pm.PackageInfo pkg = ctx.getPackageManager().getPackageInfo(
                ctx.getPackageName(), android.content.pm.PackageManager.GET_ACTIVITIES);
        assertNotNull(pkg.activities);
        assertTrue(pkg.activities.length >= 16);
        for (android.content.pm.ActivityInfo info : pkg.activities) {
            Class<?> cls = Class.forName(info.name);
            if (cls == XSystem4Activity.class || cls == System4RenderActivity.class) {
                continue;
            }
            assertTrue(
                    info.name + " must extend ThemedActivity or be GamepadEditorActivity so high refresh rate applies",
                    ThemedActivity.class.isAssignableFrom(cls) || cls == GamepadEditorActivity.class
            );
        }
    }

    @Test
    @Config(sdk = {28, 34})
    public void selectsHighestRefreshModeAtCurrentResolutionAndAvoidsResolutionChange() throws Exception {
        Display display = defaultDisplay();
        Display.Mode base = display.getMode();
        int w = base.getPhysicalWidth(), h = base.getPhysicalHeight();

        // Picks 144 Hz over 120 Hz / 90 Hz when available at the current physical resolution.
        setDisplayModes(
                mode(base.getModeId(), w, h, 60f),
                mode(11, w * 2, h * 2, 165f),
                mode(12, w, h, 144f),
                mode(13, w, h, 119.88f),
                mode(14, w, h, 90f));
        Display.Mode selected = HighRefreshRate.INSTANCE.selectMode(display);
        assertNotNull(selected);
        assertEquals(12, selected.getModeId());
        assertEquals(144f, selected.getRefreshRate(), 0f);

        // Picks 119.88 Hz (120 Hz class) when 144 Hz is not available at the current resolution.
        setDisplayModes(
                mode(base.getModeId(), w, h, 60f),
                mode(11, w * 2, h * 2, 144f),
                mode(13, w, h, 119.88f),
                mode(14, w, h, 90f));
        selected = HighRefreshRate.INSTANCE.selectMode(display);
        assertNotNull(selected);
        assertEquals(13, selected.getModeId());
        assertEquals(119.88f, selected.getRefreshRate(), 0.01f);

        // Falls back to 90 Hz when max at current resolution is 90 Hz.
        setDisplayModes(
                mode(base.getModeId(), w, h, 60f),
                mode(11, w * 2, h * 2, 144f),
                mode(14, w, h, 90f));
        selected = HighRefreshRate.INSTANCE.selectMode(display);
        assertNotNull(selected);
        assertEquals(14, selected.getModeId());
        assertEquals(90f, selected.getRefreshRate(), 0f);

        // Never changes resolution when high refresh only exists at another resolution.
        setDisplayModes(
                mode(base.getModeId(), w, h, 60f),
                mode(11, w * 2, h * 2, 144f));
        assertNull(HighRefreshRate.INSTANCE.selectMode(display));
    }

    @Test
    @Config(sdk = {28, 34})
    public void controllerUpdatesOnDisplayChangeAndRespectsExternalOverride() throws Exception {
        Display display = defaultDisplay();
        Display.Mode base = display.getMode();
        int w = base.getPhysicalWidth(), h = base.getPhysicalHeight();
        setDisplayModes(mode(base.getModeId(), w, h, 60f), mode(12, w, h, 120f));

        try (ActivityController<Activity> c = Robolectric.buildActivity(Activity.class).setup()) {
            Activity activity = c.get();
            HighRefreshRate.WindowController controller = new HighRefreshRate.WindowController(activity);
            WindowManager.LayoutParams attrs = activity.getWindow().getAttributes();

            controller.startListening();
            assertEquals(expectedModeId(12), attrs.preferredDisplayModeId);
            assertEquals(120f, attrs.preferredRefreshRate, 0f);

            // Runtime display change to a new 120 Hz mode ID updates cleanly on API < 30
            // and stays LTPO-safe (modeId == 0) with 120 Hz on API 30+.
            setDisplayModes(mode(base.getModeId(), w, h, 60f), mode(22, w, h, 120f));
            controller.onDisplayChanged(display.getDisplayId());
            assertEquals(expectedModeId(22), attrs.preferredDisplayModeId);
            assertEquals(120f, attrs.preferredRefreshRate, 0f);

            // Runtime display change to a higher refresh rate (144 Hz) updates peak Hz on all APIs.
            setDisplayModes(mode(base.getModeId(), w, h, 60f), mode(23, w, h, 144f));
            controller.onDisplayChanged(display.getDisplayId());
            assertEquals(expectedModeId(23), attrs.preferredDisplayModeId);
            assertEquals(144f, attrs.preferredRefreshRate, 0f);

            // Runtime switch to 60 Hz-only display clears stale applied preference.
            setDisplayModes(mode(base.getModeId(), w, h, 60f));
            controller.onDisplayChanged(display.getDisplayId());
            assertEquals(0, attrs.preferredDisplayModeId);
            assertEquals(0f, attrs.preferredRefreshRate, 0f);

            // External explicit mode preference is respected and not overwritten.
            setDisplayModes(mode(base.getModeId(), w, h, 60f), mode(12, w, h, 120f));
            attrs.preferredDisplayModeId = 99;
            controller.apply();
            assertEquals(99, attrs.preferredDisplayModeId);
            assertFalse(HighRefreshRate.INSTANCE.apply(activity.getWindow(), activity));
            assertEquals(99, attrs.preferredDisplayModeId);

            // External explicit refresh rate preference (without modeId) is also respected.
            attrs.preferredDisplayModeId = 0;
            attrs.preferredRefreshRate = 90f;
            controller.apply();
            assertEquals(0, attrs.preferredDisplayModeId);
            assertEquals(90f, attrs.preferredRefreshRate, 0f);
            assertFalse(HighRefreshRate.INSTANCE.apply(activity.getWindow(), activity));
            assertEquals(0, attrs.preferredDisplayModeId);
            assertEquals(90f, attrs.preferredRefreshRate, 0f);

            controller.stopListening();
        }
    }

    @Test
    @Config(sdk = {28, 34})
    public void dialogWindowsAlsoRequestHighestRefreshRate() throws Exception {
        setDefaultHighRefreshModes(144f);
        int expectedMode = expectedModeId(12);
        try (ActivityController<SettingsActivity> c = Robolectric.buildActivity(SettingsActivity.class).setup()) {
            SettingsActivity activity = c.get();

            AlertDialog dialog = new AlertDialog.Builder(activity)
                    .setTitle("Test")
                    .setMessage("High refresh dialog")
                    .show();
            CustomPalette.INSTANCE.applyToDialog(dialog);
            WindowManager.LayoutParams attrs = dialog.getWindow().getAttributes();
            assertEquals(expectedMode, attrs.preferredDisplayModeId);
            assertEquals(144f, attrs.preferredRefreshRate, 0f);
            dialog.dismiss();

            // Direct import chooser dialog requests highest refresh rate without relying on tintAlertDialog.
            GameCatalog.INSTANCE.showLocalGameImportDialog(activity, R.string.action_import_other_game, 1, 2);
            AlertDialog importChooser = ShadowAlertDialog.getLatestAlertDialog();
            assertNotNull(importChooser);
            WindowManager.LayoutParams importAttrs = importChooser.getWindow().getAttributes();
            assertEquals(expectedMode, importAttrs.preferredDisplayModeId);
            assertEquals(144f, importAttrs.preferredRefreshRate, 0f);
            importChooser.dismiss();

            // Progress dialogs styled via UiKit.tintProgressDialog also request highest refresh rate.
            Dialog progress = new Dialog(activity);
            progress.setContentView(R.layout.progress_dialog);
            progress.show();
            UiKit.INSTANCE.tintProgressDialog(progress, Color.BLUE);
            WindowManager.LayoutParams progressAttrs = progress.getWindow().getAttributes();
            assertEquals(expectedMode, progressAttrs.preferredDisplayModeId);
            assertEquals(144f, progressAttrs.preferredRefreshRate, 0f);
            progress.dismiss();
        }
    }
}
