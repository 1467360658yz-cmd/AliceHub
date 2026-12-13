package io.github.kichikuou.xsystem4;

import android.app.Activity;
import android.os.Looper;
import android.util.Size;
import android.view.ViewGroup;
import android.widget.TextView;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.Shadows;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;

import java.time.Duration;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
public class DeveloperDebugHudTest {
    @Test
    public void formatsPackedNativeMicrosecondsAndHidesEmptySamples() {
        assertNull(DeveloperDebugHud.Companion.formatFramePercentiles(0));
        assertNull(DeveloperDebugHud.Companion.formatFramePercentiles((32000L << 32) | 16000L));
        assertEquals("P95 16.7 ms  P99 33.3 ms",
                DeveloperDebugHud.Companion.formatFramePercentiles((16667L << 32) | 33333L));
    }

    @Test
    public void benchmarkDisplaysRenderSizeEvenOnADifferentScreen() {
        try (ActivityController<Activity> controller = Robolectric.buildActivity(Activity.class).setup()) {
            Activity activity = controller.get();
            DeveloperConfig.Config config = new DeveloperConfig.Config(false, false, false, false, false, 0, true);
            DeveloperDebugHud hud = new DeveloperDebugHud(activity, "Sys4", config, new Size(2560, 1440));
            ViewGroup content = activity.findViewById(android.R.id.content);
            int before = content.getChildCount();
            hud.attach();
            TextView text = (TextView) ((ViewGroup) content.getChildAt(before)).getChildAt(0);
            assertTrue(text.getText().toString(), text.getText().toString().contains("2560x1440"));
            hud.detach();
        }
    }

    @Test
    public void absentNativeLibraryUsesOnlyUiHzAndStopsUpdatesWhilePaused() {
        try (ActivityController<Activity> controller = Robolectric.buildActivity(Activity.class).setup()) {
            Activity activity = controller.get();
            DeveloperConfig.Config config = new DeveloperConfig.Config(
                    false, false, false, false, false, 0, true, false, false,
                    "auto", "auto", "auto", "rsm", "", 120);
            DeveloperDebugHud hud = new DeveloperDebugHud(activity, "Test", config);
            ViewGroup content = activity.findViewById(android.R.id.content);
            int before = content.getChildCount();
            Shadows.shadowOf(content.getDisplay()).setRefreshRate(60f);
            hud.attach();
            hud.onResume();
            assertEquals(before + 1, content.getChildCount());
            TextView text = (TextView) ((ViewGroup) content.getChildAt(before)).getChildAt(0);
            assertTrue(text.getText().toString().contains("UI-Hz"));
            assertFalse(text.getText().toString().contains("P95"));
            assertTrue(text.getText().toString().contains("Cap 120 FPS"));
            assertTrue(text.getText().toString(), text.getText().toString().contains("60 Hz"));

            hud.onPause();
            text.setText("paused");
            Shadows.shadowOf(Looper.getMainLooper()).idleFor(Duration.ofSeconds(1));
            assertEquals("paused", text.getText().toString());
            Shadows.shadowOf(text.getDisplay()).setRefreshRate(120f);
            hud.onResume();
            assertTrue(text.getText().toString().contains("UI-Hz"));
            assertTrue(text.getText().toString(), text.getText().toString().contains("App 120 Hz"));
            hud.detach();
            assertEquals(before, content.getChildCount());
        }
    }
}
