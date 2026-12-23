package io.github.kichikuou.xsystem4;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Context;
import android.graphics.SurfaceTexture;
import android.os.Build;
import android.view.Display;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.widget.TextView;

import org.json.JSONObject;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.libsdl.app.SDLSurface;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.Shadows;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.ConscryptMode;
import org.robolectric.shadows.ShadowAlertDialog;
import org.robolectric.shadows.ShadowDisplayManager;

import java.io.File;
import java.lang.reflect.Proxy;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;

import static org.junit.Assert.*;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
@ConscryptMode(ConscryptMode.Mode.OFF)
public class TargetFpsTest {
    @Test public void reloadsGlobalRateAndDropsLegacyGameRatesOnSave() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        File file = new File(context.getFilesDir(), "developer_settings.json");
        JSONObject settings = new JSONObject().put("vsync_override", "off");
        Files.write(file.toPath(), settings.toString().getBytes(StandardCharsets.UTF_8));
        assertEquals(60, DeveloperConfig.INSTANCE.load(context).getTargetFps());

        settings.put("target_fps", 143).put("game_target_fps", new JSONObject()
                .put("one", 30).put("two", -1));
        Files.write(file.toPath(), settings.toString().getBytes(StandardCharsets.UTF_8));
        DeveloperConfig.Config loaded = DeveloperConfig.INSTANCE.load(context);
        assertEquals(60, loaded.getTargetFps());
        assertEquals(DeveloperConfig.VSYNC_OFF, loaded.getVsyncOverride());

        settings.put("target_fps", 144);
        Files.write(file.toPath(), settings.toString().getBytes(StandardCharsets.UTF_8));
        assertEquals(144, DeveloperConfig.INSTANCE.load(context).getTargetFps());

        settings.put("target_fps", 120);
        Files.write(file.toPath(), settings.toString().getBytes(StandardCharsets.UTF_8));
        loaded = DeveloperConfig.INSTANCE.load(context);
        assertEquals(120, loaded.getTargetFps());
        DeveloperConfig.INSTANCE.save(context, loaded);
        JSONObject saved = new JSONObject(new String(Files.readAllBytes(file.toPath()), StandardCharsets.UTF_8));
        assertEquals(120, saved.getInt("target_fps"));
        assertFalse(saved.has("game_target_fps"));
        assertEquals(DeveloperConfig.VSYNC_OFF, saved.getString("vsync_override"));
    }

    @Test public void ordinarySettingsEditsExistingGlobalRate() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        File file = new File(context.getFilesDir(), "developer_settings.json");
        JSONObject settings = new JSONObject().put("target_fps", 90).put("vsync_override", "off");
        Files.write(file.toPath(), settings.toString().getBytes(StandardCharsets.UTF_8));
        try (ActivityController<SettingsActivity> controller =
                     Robolectric.buildActivity(SettingsActivity.class).setup()) {
            SettingsActivity activity = controller.get();
            TextView label = activity.findViewById(R.id.value_settings_target_fps);
            assertEquals("90 FPS", label.getText().toString());
            activity.findViewById(R.id.row_settings_target_fps).performClick();
            AlertDialog picker = ShadowAlertDialog.getLatestAlertDialog();
            assertEquals(5, picker.getListView().getCount());
            assertEquals("144 FPS", picker.getListView().getItemAtPosition(4).toString());
            assertEquals(2, picker.getListView().getCheckedItemPosition());
            Shadows.shadowOf(picker).clickOnItem(3);
            assertEquals("120 FPS", label.getText().toString());
            DeveloperConfig.Config loaded = DeveloperConfig.INSTANCE.load(context);
            assertEquals(120, loaded.getTargetFps());
            assertEquals(DeveloperConfig.VSYNC_OFF, loaded.getVsyncOverride());
        }
    }

    @Test public void changingTargetFpsWhileGameRunsShowsRestartToast() throws Exception {
        try (ActivityController<SettingsActivity> controller =
                     Robolectric.buildActivity(SettingsActivity.class).setup()) {
            SettingsActivity activity = controller.get();
            android.app.ActivityManager manager = activity.getSystemService(android.app.ActivityManager.class);
            Shadows.shadowOf(manager).setProcesses(java.util.Collections.singletonList(
                    new android.app.ActivityManager.RunningAppProcessInfo(
                            activity.getPackageName() + ":game", 9133,
                            new String[]{activity.getPackageName()})));
            org.robolectric.shadows.ShadowToast.reset();

            activity.findViewById(R.id.row_settings_target_fps).performClick();
            AlertDialog picker = ShadowAlertDialog.getLatestAlertDialog();
            Shadows.shadowOf(picker).clickOnItem(3);

            assertEquals(activity.getString(R.string.game_restart_required_toast),
                    org.robolectric.shadows.ShadowToast.getTextOfLatestToast());
        }
    }

    @Test public void gameAndDeveloperSettingsNoLongerExposeRateControls() {
        Context context = RuntimeEnvironment.getApplication();
        String app = context.getResources().getResourcePackageName(R.id.row_settings_target_fps);
        for (String id : new String[]{"hub_target_fps_row", "btn_hub_target_fps", "row_dev_target_fps"}) {
            assertEquals(id, 0, context.getResources().getIdentifier(id, "id", app));
        }
    }

    @Test public void resettingDeveloperOptionsPreservesGlobalRate() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        File file = new File(context.getFilesDir(), "developer_settings.json");
        JSONObject settings = new JSONObject().put("target_fps", 120).put("vsync_override", "off");
        Files.write(file.toPath(), settings.toString().getBytes(StandardCharsets.UTF_8));
        DeveloperConfig.INSTANCE.reset(context);
        DeveloperConfig.Config reset = DeveloperConfig.INSTANCE.load(context);
        assertEquals(120, reset.getTargetFps());
        assertEquals(DeveloperConfig.VSYNC_AUTO, reset.getVsyncOverride());
    }

    // Display.Mode has a hidden constructor in the SDK. Supply the modes an
    // Android device would expose to a game running at the default resolution.
    private static Display.Mode mode(int id, int width, int height, float hz) throws Exception {
        return Display.Mode.class.getConstructor(int.class, int.class, int.class, float.class)
                .newInstance(id, width, height, hz);
    }

    private static int expectedModeId(int modeId) {
        return Build.VERSION.SDK_INT < 30 ? modeId : 0;
    }

    @Test @Config(sdk = {28, 34})
    public void highFpsRequestsMatchingWindowModeOnLaunchAndResume() throws Exception {
        try (ActivityController<Activity> controller = Robolectric.buildActivity(Activity.class).setup()) {
            Activity activity = controller.get();
            Display display = activity.getWindowManager().getDefaultDisplay();
            Display.Mode active = display.getMode();
            int w = active.getPhysicalWidth(), h = active.getPhysicalHeight();
            ShadowDisplayManager.setSupportedModes(display.getDisplayId(),
                    mode(active.getModeId(), w, h, 60f), mode(11, w * 2, h * 2, 120f),
                    mode(12, w, h, 144f), mode(13, w, h, 119.88f), mode(14, w, h, 90f));
            SDLSurface view = new SDLSurface(activity, 120);
            view.reapplyPreferredFrameRate();
            assertEquals(expectedModeId(13), activity.getWindow().getAttributes().preferredDisplayModeId);
            assertEquals(119.88f, activity.getWindow().getAttributes().preferredRefreshRate, 0.01f);

            activity.getWindow().getAttributes().preferredDisplayModeId = 0;
            activity.getWindow().getAttributes().preferredRefreshRate = 0f;
            view.handleResume();
            assertEquals(expectedModeId(13), activity.getWindow().getAttributes().preferredDisplayModeId);
            assertEquals(119.88f, activity.getWindow().getAttributes().preferredRefreshRate, 0.01f);
        }
    }

    @Test @Config(sdk = {28, 34})
    public void windowAvoidsResolutionChangesAndFallsBackToAvailableHighRefresh() throws Exception {
        try (ActivityController<Activity> controller = Robolectric.buildActivity(Activity.class).setup()) {
            Activity activity = controller.get();
            Display display = activity.getWindowManager().getDefaultDisplay();
            Display.Mode active = display.getMode();
            int w = active.getPhysicalWidth(), h = active.getPhysicalHeight();
            Display.Mode base = mode(active.getModeId(), w, h, 60f);
            Display.Mode other = mode(11, w * 2, h * 2, 120f);
            ShadowDisplayManager.setSupportedModes(display.getDisplayId(), base, other);
            new SDLSurface(activity, 120).reapplyPreferredFrameRate();
            assertEquals(0, activity.getWindow().getAttributes().preferredDisplayModeId);
            assertEquals(0f, activity.getWindow().getAttributes().preferredRefreshRate, 0f);

            ShadowDisplayManager.setSupportedModes(display.getDisplayId(), base, other, mode(15, w, h, 90f));
            for (int cap : new int[]{30, 60}) {
                new SDLSurface(activity, cap).reapplyPreferredFrameRate();
                assertEquals(0, activity.getWindow().getAttributes().preferredDisplayModeId);
                assertEquals(0f, activity.getWindow().getAttributes().preferredRefreshRate, 0f);
            }
            new SDLSurface(activity, 120).reapplyPreferredFrameRate();
            assertEquals(expectedModeId(15), activity.getWindow().getAttributes().preferredDisplayModeId);
            assertEquals(90f, activity.getWindow().getAttributes().preferredRefreshRate, 0f);
        }
    }

    @Test public void surfaceReappliesLaunchRateWhenValid() {
        SurfaceTexture texture = new SurfaceTexture(0);
        class RecordingSurface extends Surface {
            boolean ready;
            int requests;
            float fps;
            int strategy;
            int compatibility;
            RecordingSurface() { super(texture); }
            @Override public boolean isValid() { return ready; }
            @Override public void setFrameRate(float rate, int compatibility, int changeStrategy) {
                requests++;
                fps = rate;
                this.compatibility = compatibility;
                strategy = changeStrategy;
            }
        }
        RecordingSurface surface = new RecordingSurface();
        try {
            SurfaceHolder holder = (SurfaceHolder) Proxy.newProxyInstance(
                    getClass().getClassLoader(), new Class<?>[]{SurfaceHolder.class},
                    (proxy, method, args) -> "getSurface".equals(method.getName()) ? surface : null);
            SDLSurface view = new SDLSurface(RuntimeEnvironment.getApplication(), 120) {
                @Override public SurfaceHolder getHolder() { return holder; }
            };
            view.reapplyPreferredFrameRate();
            assertEquals(0, surface.requests);
            surface.ready = true;
            view.reapplyPreferredFrameRate();
            view.reapplyPreferredFrameRate();
            assertEquals(2, surface.requests);
            assertEquals(120f, surface.fps, 0f);
            assertEquals(Surface.FRAME_RATE_COMPATIBILITY_DEFAULT, surface.compatibility);
            assertEquals(Surface.CHANGE_FRAME_RATE_ONLY_IF_SEAMLESS, surface.strategy);
        } finally {
            surface.release();
            texture.release();
        }
    }
}
