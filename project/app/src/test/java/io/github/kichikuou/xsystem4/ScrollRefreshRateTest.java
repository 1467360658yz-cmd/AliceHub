package io.github.kichikuou.xsystem4;

import android.app.Activity;
import android.os.Looper;
import android.view.Display;
import android.view.MotionEvent;
import android.view.WindowManager;
import android.widget.AbsListView;
import android.widget.LinearLayout;
import android.widget.ListView;
import android.widget.ScrollView;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.Shadows;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.ConscryptMode;
import org.robolectric.shadows.ShadowDisplayManager;

import java.util.concurrent.TimeUnit;
import static org.junit.Assert.*;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
@ConscryptMode(ConscryptMode.Mode.OFF)
public class ScrollRefreshRateTest {
    private static Display.Mode mode(int id, int width, int height, float hz) throws Exception {
        return Display.Mode.class.getConstructor(int.class, int.class, int.class, float.class)
                .newInstance(id, width, height, hz);
    }

    private static void setModes(Activity host, float peak) throws Exception {
        Display display = host.getWindowManager().getDefaultDisplay();
        Display.Mode base = display.getMode();
        int w = base.getPhysicalWidth(), h = base.getPhysicalHeight();
        ShadowDisplayManager.setSupportedModes(display.getDisplayId(),
                mode(base.getModeId(), w, h, 60f), mode(11, w*2, h*2, 144f), mode(12, w, h, peak));
    }

    @Test public void settingsKeepsSwatchesAndReleasesRateAfterLastScrollOrPause() throws Exception {
        try (ActivityController<SettingsActivity> c = Robolectric.buildActivity(SettingsActivity.class).setup()) {
            SettingsActivity activity = c.get();
            LinearLayout strip = activity.findViewById(R.id.settings_palette_strip);
            Object first = strip.getChildAt(0);
            c.pause().resume();
            assertSame(first, strip.getChildAt(0));

            setModes(activity, 120);
            ScrollView scroll = activity.findViewById(R.id.settings_scroll_view);
            WindowManager.LayoutParams attrs = activity.getWindow().getAttributes();
            assertEquals(0f, attrs.preferredRefreshRate, 0f);
            scroll.scrollBy(0, 30);
            assertEquals(120f, attrs.preferredRefreshRate, 0f);
            Shadows.shadowOf(Looper.getMainLooper()).idleFor(150, TimeUnit.MILLISECONDS);
            scroll.scrollBy(0, 30);
            Shadows.shadowOf(Looper.getMainLooper()).idleFor(150, TimeUnit.MILLISECONDS);
            assertEquals(120f, attrs.preferredRefreshRate, 0f);
            Shadows.shadowOf(Looper.getMainLooper()).idleFor(600, TimeUnit.MILLISECONDS);
            assertEquals(0f, attrs.preferredRefreshRate, 0f);
            scroll.scrollBy(0, -10);
            assertEquals(120f, attrs.preferredRefreshRate, 0f);
            c.pause();
            assertEquals(0f, attrs.preferredRefreshRate, 0f);
        }
    }

    @Test @Config(sdk = {28, 34})
    public void listUsesSameResolutionAndRespectsExistingPreferences() throws Exception {
        try (ActivityController<Activity> c = Robolectric.buildActivity(Activity.class).setup()) {
            Activity activity = c.get();
            ListView list = new ListView(activity);
            activity.setContentView(list);
            ScrollRefreshRate rate = new ScrollRefreshRate(activity.getWindow());
            WindowManager.LayoutParams attrs = activity.getWindow().getAttributes();
            setModes(activity, 90f);
            rate.onScrollStateChanged(list, AbsListView.OnScrollListener.SCROLL_STATE_TOUCH_SCROLL);
            assertEquals(90f, attrs.preferredRefreshRate, 0f);
            rate.onScrollStateChanged(list, AbsListView.OnScrollListener.SCROLL_STATE_FLING);
            assertEquals(90f, attrs.preferredRefreshRate, 0f);
            assertEquals(12, attrs.preferredDisplayModeId);
            rate.onScrollStateChanged(list, AbsListView.OnScrollListener.SCROLL_STATE_IDLE);
            Shadows.shadowOf(Looper.getMainLooper()).idleFor(300, TimeUnit.MILLISECONDS);
            assertEquals(90f, attrs.preferredRefreshRate, 0f);
            rate.onScrollStateChanged(list, AbsListView.OnScrollListener.SCROLL_STATE_FLING);
            Shadows.shadowOf(Looper.getMainLooper()).idleFor(800, TimeUnit.MILLISECONDS);
            assertEquals(90f, attrs.preferredRefreshRate, 0f);
            rate.onScrollStateChanged(list, AbsListView.OnScrollListener.SCROLL_STATE_IDLE);
            Shadows.shadowOf(Looper.getMainLooper()).idleFor(800, TimeUnit.MILLISECONDS);
            assertEquals(0f, attrs.preferredRefreshRate, 0f);
            assertEquals(0, attrs.preferredDisplayModeId);
            attrs.preferredDisplayModeId = 12;
            rate.onScrollStateChanged(list, AbsListView.OnScrollListener.SCROLL_STATE_TOUCH_SCROLL);
            assertEquals(0f, attrs.preferredRefreshRate, 0f);
            rate.stop();
            assertEquals(12, attrs.preferredDisplayModeId);
            attrs.preferredDisplayModeId = 0;
            attrs.preferredRefreshRate = 60;
            rate.onScrollStateChanged(list, AbsListView.OnScrollListener.SCROLL_STATE_TOUCH_SCROLL);
            rate.stop();
            assertEquals(60f, attrs.preferredRefreshRate, 0f);
            attrs.preferredRefreshRate = 0;
            setModes(activity, 60f);
            rate.onScrollStateChanged(list, AbsListView.OnScrollListener.SCROLL_STATE_TOUCH_SCROLL);
            assertEquals(0f, attrs.preferredRefreshRate, 0f);
        }
    }

    @Test public void developerSettingsBoostsBeforeMovementAndIgnoresScrollWhilePaused() throws Exception {
        try (ActivityController<DeveloperSettingsActivity> c =
                     Robolectric.buildActivity(DeveloperSettingsActivity.class).setup()) {
            DeveloperSettingsActivity activity = c.get();
            ScrollView scroll = activity.findViewById(R.id.dev_scroll_view);
            WindowManager.LayoutParams attrs = activity.getWindow().getAttributes();
            setModes(activity, 120);
            MotionEvent down = MotionEvent.obtain(0, 0, MotionEvent.ACTION_DOWN, 20f, 40f, 0);
            activity.dispatchTouchEvent(down);
            down.recycle();
            assertEquals(12, attrs.preferredDisplayModeId);
            assertEquals(120f, attrs.preferredRefreshRate, 0f);
            Shadows.shadowOf(Looper.getMainLooper()).idleFor(800, TimeUnit.MILLISECONDS);
            assertEquals(0, attrs.preferredDisplayModeId);
            scroll.scrollBy(0, 40);
            assertEquals(12, attrs.preferredDisplayModeId);
            c.pause();
            scroll.scrollBy(0, 20);
            assertEquals(0, attrs.preferredDisplayModeId);
            assertEquals(0f, attrs.preferredRefreshRate, 0f);
            c.resume();
            scroll.scrollBy(0, 20);
            assertEquals(12, attrs.preferredDisplayModeId);
            attrs.preferredDisplayModeId = 15;
            c.pause();
            assertEquals(15, attrs.preferredDisplayModeId);
            assertEquals(0f, attrs.preferredRefreshRate, 0f);
        }
    }
}
