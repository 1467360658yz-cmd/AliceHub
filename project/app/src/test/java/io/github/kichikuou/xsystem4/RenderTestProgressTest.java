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
        check(-1L, R.string.render_progress_preparing, 60);
        check(0L, R.string.render_progress_warmup, 60);
        check(999L, R.string.render_progress_warmup, 60);
        check(1_999L, R.string.render_progress_warmup, 59);
        check(2_000L, R.string.render_progress_measuring, 58);
        check(12_000L, R.string.render_progress_warmup, 48);
        check(50_000L, R.string.render_progress_measuring, 10);
        check(59_999L, R.string.render_progress_measuring, 1);
        check(60_000L, R.string.render_progress_finishing, 0);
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
        assertEquals("Preparing, 60 seconds left", english.getContentDescription());
        assertNull(english.createAccessibilityNodeInfo().getRangeInfo());
        english.setElapsedMs(59_250L);
        assertEquals("5/5 Repeat · Measuring, 1 second left", english.getContentDescription());
        AccessibilityNodeInfo info = english.createAccessibilityNodeInfo();
        assertEquals("android.widget.ProgressBar", info.getClassName());
        assertEquals(59_250f, info.getRangeInfo().getCurrent(), 0f);
        assertEquals(60_000f, info.getRangeInfo().getMax(), 0f);

        RenderTestProgressView chinese = new RenderTestProgressView(localized(Locale.CHINA, 1f));
        chinese.setElapsedMs(1_500L);
        assertEquals("1/5 基线 · 预热中, 剩余 59 秒", chinese.getContentDescription());
        RenderTestProgressView japanese = new RenderTestProgressView(localized(Locale.JAPAN, 1f));
        japanese.setElapsedMs(8_000L);
        assertEquals("1/5 基準 · 計測中, 残り 52 秒", japanese.getContentDescription());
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
        for (long t = 0; t <= 61_000L; t += 250) {
            view.setElapsedMs(t);
            assertFalse(view.isLayoutRequested());
        }
    }
}
