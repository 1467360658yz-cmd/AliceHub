package io.github.kichikuou.xsystem4;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Context;
import android.graphics.SurfaceTexture;
import android.view.Display;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.widget.TextView;

import org.json.JSONObject;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;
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

import kotlin.Unit;

import static org.junit.Assert.*;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
@ConscryptMode(ConscryptMode.Mode.OFF)
public class TargetFpsTest {
    @Rule public final TemporaryFolder temp = new TemporaryFolder();

    @Test public void reloadsExternalSettingsAndIgnoresUnsupportedRates() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        File file = new File(context.getFilesDir(), "developer_settings.json");
        JSONObject settings = new JSONObject().put("vsync_override", "off");
        Files.write(file.toPath(), settings.toString().getBytes(StandardCharsets.UTF_8));
        assertEquals(60, DeveloperConfig.INSTANCE.load(context).getTargetFps());

        settings.put("target_fps", 144).put("game_target_fps", new JSONObject()
                .put("one", 30).put("two", -1));
        Files.write(file.toPath(), settings.toString().getBytes(StandardCharsets.UTF_8));
        DeveloperConfig.Config loaded = DeveloperConfig.INSTANCE.load(context);
        assertEquals(60, loaded.getTargetFps());
        assertEquals(30, loaded.targetFpsFor("one"));
        assertFalse(loaded.getGameTargetFps().containsKey("two"));
        assertEquals(DeveloperConfig.VSYNC_OFF, loaded.getVsyncOverride());

        settings.put("target_fps", 120);
        Files.write(file.toPath(), settings.toString().getBytes(StandardCharsets.UTF_8));
        loaded = DeveloperConfig.INSTANCE.load(context);
        assertEquals(120, loaded.targetFpsFor("two"));
        assertEquals(30, loaded.targetFpsFor("one"));
    }

    @Test public void globalAndLinkedInstallChoicesRemainIndependent() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        DeveloperConfig.INSTANCE.reset(context);
        String a = GameFontSettings.INSTANCE.gameKey(context, temp.newFolder("one", "Game"));
        String b = GameFontSettings.INSTANCE.gameKey(context, temp.newFolder("two", "Game"));
        assertNotEquals(a, b);
        try (ActivityController<DeveloperSettingsActivity> controller =
                     Robolectric.buildActivity(DeveloperSettingsActivity.class).setup()) {
            DeveloperSettingsActivity activity = controller.get();
            TextView label = activity.findViewById(R.id.value_dev_target_fps);
            assertEquals("60 FPS", label.getText().toString());
            activity.findViewById(R.id.row_dev_target_fps).performClick();
            AlertDialog global = ShadowAlertDialog.getLatestAlertDialog();
            assertEquals(4, global.getListView().getCount());
            Shadows.shadowOf(global).clickOnItem(2);
            assertEquals("90 FPS", label.getText().toString());

            AlertDialog game = TargetFpsPickerKt.targetFpsPicker(activity, a, cfg -> Unit.INSTANCE).show();
            assertEquals(5, game.getListView().getCount());
            Shadows.shadowOf(game).clickOnItem(4);
            DeveloperConfig.Config loaded = DeveloperConfig.INSTANCE.load(context);
            assertEquals(120, loaded.targetFpsFor(a));
            assertEquals(90, loaded.targetFpsFor(b));
            assertEquals(DeveloperConfig.VSYNC_AUTO, loaded.getVsyncOverride());
            game = TargetFpsPickerKt.targetFpsPicker(activity, a, cfg -> Unit.INSTANCE).show();
            Shadows.shadowOf(game).clickOnItem(0);
            loaded = DeveloperConfig.INSTANCE.load(context);
            assertEquals(90, loaded.targetFpsFor(a));
            assertFalse(loaded.getGameTargetFps().containsKey(a));
        } finally {
            DeveloperConfig.INSTANCE.reset(context);
        }
    }

    // Display.Mode has a hidden constructor in the SDK. Supply the modes an
    // Android device would expose to a game running at the default resolution.
    private static Display.Mode mode(int id, int width, int height, float hz) throws Exception {
        return Display.Mode.class.getConstructor(int.class, int.class, int.class, float.class)
                .newInstance(id, width, height, hz);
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
            assertEquals(13, activity.getWindow().getAttributes().preferredDisplayModeId);

            activity.getWindow().getAttributes().preferredDisplayModeId = 0;
            view.handleResume();
            assertEquals(13, activity.getWindow().getAttributes().preferredDisplayModeId);
        }
    }

    @Test public void windowAvoidsResolutionChangesAndFallsBackToAvailableHighRefresh() throws Exception {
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

            ShadowDisplayManager.setSupportedModes(display.getDisplayId(), base, other, mode(15, w, h, 90f));
            for (int cap : new int[]{30, 60}) {
                new SDLSurface(activity, cap).reapplyPreferredFrameRate();
                assertEquals(0, activity.getWindow().getAttributes().preferredDisplayModeId);
            }
            new SDLSurface(activity, 120).reapplyPreferredFrameRate();
            assertEquals(15, activity.getWindow().getAttributes().preferredDisplayModeId);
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
