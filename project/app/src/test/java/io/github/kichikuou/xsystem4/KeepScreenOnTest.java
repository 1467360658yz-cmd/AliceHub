package io.github.kichikuou.xsystem4;

import android.app.Activity;
import android.content.Context;
import android.os.Handler;
import android.os.Message;
import android.view.WindowManager;
import android.widget.Switch;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.libsdl.app.SDL;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.ConscryptMode;
import org.robolectric.util.ReflectionHelpers;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.Map;

import static org.junit.Assert.*;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
@ConscryptMode(ConscryptMode.Mode.OFF)
public class KeepScreenOnTest {
    @Test public void settingDefaultsOnAndTogglesFromSettingsRow() {
        Context context = RuntimeEnvironment.getApplication();
        try (ActivityController<SettingsActivity> controller =
                     Robolectric.buildActivity(SettingsActivity.class).setup()) {
            SettingsActivity activity = controller.get();
            Switch toggle = activity.findViewById(R.id.switch_settings_keep_screen_on);
            assertTrue(toggle.isChecked());
            assertTrue(DeveloperConfig.INSTANCE.load(context).getKeepScreenOn());

            activity.findViewById(R.id.row_settings_keep_screen_on).performClick();
            assertFalse(toggle.isChecked());
            assertFalse(DeveloperConfig.INSTANCE.load(context).getKeepScreenOn());

            activity.findViewById(R.id.row_settings_keep_screen_on).performClick();
            assertTrue(toggle.isChecked());
            assertTrue(DeveloperConfig.INSTANCE.load(context).getKeepScreenOn());
        }
    }

    @Test public void keepScreenOnFlagFollowsSetting() {
        try (ActivityController<Activity> controller = Robolectric.buildActivity(Activity.class).setup()) {
            Activity activity = controller.get();
            int flag = WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON;

            GameScreenOn.INSTANCE.apply(activity.getWindow(), false);
            assertEquals(0, activity.getWindow().getAttributes().flags & flag);
            assertFalse(activity.getWindow().getDecorView().getKeepScreenOn());

            GameScreenOn.INSTANCE.apply(activity.getWindow(), true);
            assertNotEquals(0, activity.getWindow().getAttributes().flags & flag);
            assertTrue(activity.getWindow().getDecorView().getKeepScreenOn());
        }
    }

    private static DeveloperConfig.Config setKeepScreenOn(Context context, boolean enabled) {
        return DeveloperConfig.INSTANCE.update(
                context,
                cfg -> cfg.copy(
                        cfg.getFullLogEnabled(),
                        cfg.getSdlVerboseLog(),
                        cfg.getGlesDebugEnabled(),
                        cfg.getResumeTraceEnabled(),
                        cfg.getXsystem4EchoMessages(),
                        cfg.getXsystem35DebugLevel(),
                        cfg.getShowPerfHud(),
                        cfg.getShowTouchDebug(),
                        cfg.getForceRgbaFbo(),
                        cfg.getVsyncOverride(),
                        cfg.getAudioDriverOverride(),
                        cfg.getSys35RendererOverride(),
                        cfg.getSys4SaveFormatOverride(),
                        cfg.getExtraEngineArgs(),
                        cfg.getTargetFps(),
                        cfg.getGlesShaderCacheEnabled(),
                        enabled
                )
        );
    }

    @Test public void gameKeepScreenOnDoesNotLeakToAnotherActivityWindow() {
        int flag = WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON;
        try (ActivityController<Activity> game = Robolectric.buildActivity(Activity.class).setup();
             ActivityController<Activity> launcher = Robolectric.buildActivity(Activity.class).setup()) {
            GameScreenOn.INSTANCE.apply(game.get().getWindow(), true);
            assertNotEquals(0, game.get().getWindow().getAttributes().flags & flag);
            assertTrue(game.get().getWindow().getDecorView().getKeepScreenOn());

            assertEquals(0, launcher.get().getWindow().getAttributes().flags & flag);
            assertFalse(launcher.get().getWindow().getDecorView().getKeepScreenOn());
        }
    }

    @Test public void renderEnvMapsKeepScreenOnToSdlScreensaverHint() {
        Context context = RuntimeEnvironment.getApplication();
        DeveloperConfig.Config enabledCfg = setKeepScreenOn(context, true);
        Map<String, String> enabledEnv = enabledCfg.toRenderEnvMap();
        assertEquals("0", enabledEnv.get("SDL_VIDEO_ALLOW_SCREENSAVER"));

        DeveloperConfig.Config disabledCfg = setKeepScreenOn(context, false);
        Map<String, String> disabledEnv = disabledCfg.toRenderEnvMap();
        assertEquals("1", disabledEnv.get("SDL_VIDEO_ALLOW_SCREENSAVER"));
    }

    @Test public void applyKeepScreenOnCommandRespectsUserPreference() {
        Context context = RuntimeEnvironment.getApplication();
        int flag = WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON;
        XSystem4Activity activity = Robolectric.buildActivity(XSystem4Activity.class).get();
        Context previousSdlContext = SDL.getContext();
        try {
            SDL.setContext(activity);
            Handler commandHandler = ReflectionHelpers.getField(activity, "commandHandler");
            int cmdKeepScreenOn = ReflectionHelpers.getStaticField(org.libsdl.app.SDLActivity.class, "COMMAND_SET_KEEP_SCREEN_ON");

            // User disabled keep-screen-on: SDL init / game SetAndroidViewKeepScreen(true) must NOT re-enable it.
            setKeepScreenOn(context, false);
            activity.getWindow().addFlags(flag);
            activity.getWindow().getDecorView().setKeepScreenOn(true);

            activity.applyKeepScreenOnCommand(true);
            assertEquals(0, activity.getWindow().getAttributes().flags & flag);
            assertFalse(activity.getWindow().getDecorView().getKeepScreenOn());

            activity.getWindow().addFlags(flag);
            Message enableMsg = Message.obtain();
            enableMsg.arg1 = cmdKeepScreenOn;
            enableMsg.obj = 1;
            commandHandler.handleMessage(enableMsg);
            assertEquals(0, activity.getWindow().getAttributes().flags & flag);
            assertFalse(activity.getWindow().getDecorView().getKeepScreenOn());

            // User enabled keep-screen-on: game SetAndroidViewKeepScreen(false) must NOT clear it.
            setKeepScreenOn(context, true);
            activity.getWindow().clearFlags(flag);
            activity.getWindow().getDecorView().setKeepScreenOn(false);

            Message disableMsg = Message.obtain();
            disableMsg.arg1 = cmdKeepScreenOn;
            disableMsg.obj = 0;
            commandHandler.handleMessage(disableMsg);
            assertNotEquals(0, activity.getWindow().getAttributes().flags & flag);
            assertTrue(activity.getWindow().getDecorView().getKeepScreenOn());
        } finally {
            SDL.setContext(previousSdlContext);
        }
    }

    @Test public void resettingDeveloperOptionsPreservesKeepScreenOn() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        File file = new File(context.getFilesDir(), "developer_settings.json");
        byte[] json = "{\"target_fps\":120,\"keep_screen_on\":false}".getBytes(StandardCharsets.UTF_8);
        Files.write(file.toPath(), json);

        DeveloperConfig.INSTANCE.reset(context);
        DeveloperConfig.Config reset = DeveloperConfig.INSTANCE.load(context);
        assertEquals(120, reset.getTargetFps());
        assertFalse(reset.getKeepScreenOn());
    }
}
