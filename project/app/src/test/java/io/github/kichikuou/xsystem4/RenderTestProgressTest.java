package io.github.kichikuou.xsystem4;

import android.content.Context;
import android.content.res.Configuration;
import android.view.View;
import android.view.accessibility.AccessibilityNodeInfo;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.GraphicsMode;

import java.util.Locale;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
public class RenderTestProgressTest {
    @Test public void startsAtFirstFrameAndRoundsRemainingTimeUp() {
        check(-1L, R.string.render_progress_preparing, 17);
        check(0L, R.string.render_progress_warmup, 17);
        check(999L, R.string.render_progress_warmup, 17);
        check(1_999L, R.string.render_progress_warmup, 16);
        check(2_000L, R.string.render_progress_measuring, 15);
        check(16_999L, R.string.render_progress_measuring, 1);
        check(17_000L, R.string.render_progress_finishing, 0);
        check(Long.MAX_VALUE, R.string.render_progress_finishing, 0);
    }

    private static void check(long elapsed, int label, int seconds) {
        assertEquals(label, RenderTestProgressView.stageAt(elapsed));
        assertEquals(seconds, RenderTestProgressView.secondsLeft(elapsed));
    }

    private static Context localized(Locale locale, float scale) {
        Context app = RuntimeEnvironment.getApplication();
        Configuration config = new Configuration(app.getResources().getConfiguration());
        config.setLocale(locale);
        config.fontScale = scale;
        return app.createConfigurationContext(config);
    }

    @Test public void talkBackGetsLocalizedStageAndRemainingTime() {
        RenderTestProgressView english = new RenderTestProgressView(localized(Locale.US, 1f));
        assertEquals("Preparing, 17 seconds left", english.getContentDescription());
        assertNull(english.createAccessibilityNodeInfo().getRangeInfo());
        english.setElapsedMs(16_250L);
        assertEquals("Measuring, 1 second left", english.getContentDescription());
        AccessibilityNodeInfo info = english.createAccessibilityNodeInfo();
        assertEquals("android.widget.ProgressBar", info.getClassName());
        assertEquals(16_250f, info.getRangeInfo().getCurrent(), 0f);
        assertEquals(17_000f, info.getRangeInfo().getMax(), 0f);

        RenderTestProgressView chinese = new RenderTestProgressView(localized(Locale.CHINA, 1f));
        chinese.setElapsedMs(1_500L);
        assertEquals("预热中, 剩余 16 秒", chinese.getContentDescription());
        RenderTestProgressView japanese = new RenderTestProgressView(localized(Locale.JAPAN, 1f));
        japanese.setElapsedMs(8_000L);
        assertEquals("計測中, 残り 9 秒", japanese.getContentDescription());
    }

    @Test @GraphicsMode(GraphicsMode.Mode.NATIVE)
    public void largeTextCanStackWithoutReflowDuringSampling() {
        Context context = localized(Locale.JAPAN, 1.8f);
        RenderTestProgressView view = new RenderTestProgressView(context);
        int narrow = UiKit.INSTANCE.dpInt(context, 240);
        int height = View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED);
        view.measure(View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED), height);
        int singleLineHeight = view.getMeasuredHeight();
        view.measure(View.MeasureSpec.makeMeasureSpec(narrow, View.MeasureSpec.AT_MOST), height);
        assertTrue(view.getMeasuredHeight() > singleLineHeight);
        assertTrue(view.getMeasuredWidth() <= narrow);
        view.layout(0, 0, view.getMeasuredWidth(), view.getMeasuredHeight());
        for (long t = 0; t <= 18_000L; t += 250) {
            view.setElapsedMs(t);
            assertFalse(view.isLayoutRequested());
        }
    }
}
