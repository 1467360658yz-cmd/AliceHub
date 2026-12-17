package io.github.kichikuou.xsystem4;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.drawable.BitmapDrawable;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.os.Environment;
import android.view.LayoutInflater;
import android.view.View;
import android.widget.AbsListView;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.ListView;
import android.widget.TextView;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowEnvironment;

import java.io.File;
import java.io.FileOutputStream;
import java.lang.reflect.Field;
import java.nio.file.Files;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
public class LauncherIconPerformanceTest {
    @Before
    public void setUp() {
        ShadowEnvironment.setExternalStorageState(Environment.MEDIA_MOUNTED);
        Context context = RuntimeEnvironment.getApplication();
        AppSettings.INSTANCE.completeOnboarding(context, false);
        AppSettings.INSTANCE.setUpdateCheckEnabled(context, false);
        AppSettings.INSTANCE.setThemeMode(context, AppSettings.THEME_LIGHT);
    }

    @Test
    public void builtInIconCacheBudgetFitsFullCatalogWithoutLruThrashing() {
        int catalogSize = GameCatalog.builtInSelectOrder().size();
        assertTrue("Expected full built-in catalog", catalogSize >= 170);

        // 167 opaque RGB_565 (2 B/px) + 6 alpha ARGB_8888 (4 B/px) at MAX_BUILT_IN_ICON_PX (192).
        int maxPx = UiKit.MAX_BUILT_IN_ICON_PX;
        int alphaCount = 6;
        int opaqueCount = catalogSize - alphaCount;
        long totalBytes = (long) opaqueCount * maxPx * maxPx * 2L + (long) alphaCount * maxPx * maxPx * 4L;
        int totalKb = (int) ((totalBytes + 1023L) / 1024L);

        int budget128Mb = UiKit.INSTANCE.computeBuiltInIconCacheBudgetKb$app_debug(128L * 1024L);
        int budget192Mb = UiKit.INSTANCE.computeBuiltInIconCacheBudgetKb$app_debug(192L * 1024L);
        int budget256Mb = UiKit.INSTANCE.computeBuiltInIconCacheBudgetKb$app_debug(256L * 1024L);
        int budget512Mb = UiKit.INSTANCE.computeBuiltInIconCacheBudgetKb$app_debug(512L * 1024L);
        int budgetTiny = UiKit.INSTANCE.computeBuiltInIconCacheBudgetKb$app_debug(32L * 1024L);

        assertTrue("128 MB heap budget (" + budget128Mb + " KB) must fit all " + catalogSize + " icons (" + totalKb + " KB)",
                budget128Mb > totalKb);
        assertTrue("192 MB heap budget must fit all icons with stride headroom", budget192Mb >= 24 * 1024);
        assertEquals(32 * 1024, budget256Mb);
        assertEquals(32 * 1024, budget512Mb);
        assertEquals(8 * 1024, budgetTiny);
    }

    @Test
    public void targetPxAndSampleSizeNormalizeCleanly() {
        assertEquals(UiKit.MIN_BUILT_IN_ICON_PX, UiKit.INSTANCE.normalizeBuiltInIconTargetPx$app_debug(32));
        assertEquals(128, UiKit.INSTANCE.normalizeBuiltInIconTargetPx$app_debug(128));
        assertEquals(192, UiKit.INSTANCE.normalizeBuiltInIconTargetPx$app_debug(192));
        assertEquals(UiKit.MAX_BUILT_IN_ICON_PX, UiKit.INSTANCE.normalizeBuiltInIconTargetPx$app_debug(256));
        assertEquals(UiKit.MAX_BUILT_IN_ICON_PX, UiKit.INSTANCE.normalizeBuiltInIconTargetPx$app_debug(384));

        assertEquals(1, UiKit.INSTANCE.computeIconSampleSize$app_debug(256, 256, 192));
        assertEquals(2, UiKit.INSTANCE.computeIconSampleSize$app_debug(512, 512, 192));
        assertEquals(4, UiKit.INSTANCE.computeIconSampleSize$app_debug(1024, 1024, 192));
        assertEquals(1, UiKit.INSTANCE.computeIconSampleSize$app_debug(0, 0, 192));
    }

    @Test
    public void lifoTaskQueueServesNewestVisibleRowsFirst() {
        UiKit.LifoTaskQueue<String> queue = new UiKit.LifoTaskQueue<>();
        queue.offer("row-1");
        queue.offer("row-2");
        queue.offer("row-3");

        assertEquals("row-3", queue.poll());
        assertEquals("row-2", queue.poll());
        assertEquals("row-1", queue.poll());
        assertNull(queue.poll());
    }

    @Test
    public void styleChipReusesBackgroundAndDotWithoutReallocatingOrRelayingOut() {
        Context context = RuntimeEnvironment.getApplication();
        final int[] layoutRequests = new int[]{0};
        FrameLayout host = new FrameLayout(context) {
            @Override
            public void requestLayout() {
                layoutRequests[0]++;
                super.requestLayout();
            }
        };
        LayoutInflater.from(context).inflate(R.layout.launcher_item, host);
        TextView badge = host.findViewById(R.id.status_badge);

        UiKit.INSTANCE.styleChip(badge, UiKit.Tone.NEUTRAL, true);
        GradientDrawable firstBg = (GradientDrawable) badge.getBackground();
        Drawable firstDot = badge.getCompoundDrawablesRelative()[0];
        assertNotNull(firstBg);
        assertNotNull(firstDot);

        host.measure(View.MeasureSpec.makeMeasureSpec(1080, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(400, View.MeasureSpec.AT_MOST));
        host.layout(0, 0, host.getMeasuredWidth(), host.getMeasuredHeight());
        layoutRequests[0] = 0;

        UiKit.INSTANCE.styleChip(badge, UiKit.Tone.SUCCESS, true);
        assertSame(firstBg, badge.getBackground());
        assertSame(firstDot, badge.getCompoundDrawablesRelative()[0]);
        assertEquals(0, layoutRequests[0]);
        assertEquals(context.getColor(UiKit.Tone.SUCCESS.getBgRes()), firstBg.getColor().getDefaultColor());
        assertEquals(context.getColor(UiKit.Tone.SUCCESS.getFgRes()), badge.getCurrentTextColor());
    }

    @Test
    public void deferAsyncDecodeAndOpaqueIconBackdropEliminationWorkCleanly() {
        Context context = RuntimeEnvironment.getApplication();
        View row = LayoutInflater.from(context).inflate(R.layout.launcher_item, null);
        View frame = row.findViewById(R.id.icon_frame);
        ImageView icon = row.findViewById(R.id.icon);
        GameDescriptor desc = GameCatalog.INSTANCE.descriptorFor(context, GameCatalog.ID_RANCE10, null);

        boolean boundDeferred = UiKit.INSTANCE.bindGameIcon(frame, icon, desc, null, 16f, true);
        // Either already cached in-process (true) or cleanly deferred during fling (false).
        assertTrue(frame.getClipToOutline());
        if (!boundDeferred) {
            assertNotNull("Placeholder backdrop must remain visible while deferred", frame.getBackground());
            assertNull("Deferred row must clear recycled drawable", icon.getDrawable());
        }

        // Verify full-bleed opaque icons drop backdrop overdraw while padded/alpha icons keep it.
        Bitmap opaqueSquare = Bitmap.createBitmap(128, 128, Bitmap.Config.RGB_565);
        Bitmap alphaSquare = Bitmap.createBitmap(128, 128, Bitmap.Config.ARGB_8888);
        Bitmap nonSquare = Bitmap.createBitmap(128, 64, Bitmap.Config.RGB_565);
        try {
            assertFalse(UiKit.INSTANCE.iconNeedsFrameBackdrop$app_debug(0, opaqueSquare));
            assertTrue(UiKit.INSTANCE.iconNeedsFrameBackdrop$app_debug(4, opaqueSquare));
            assertTrue(UiKit.INSTANCE.iconNeedsFrameBackdrop$app_debug(0, alphaSquare));
            assertTrue(UiKit.INSTANCE.iconNeedsFrameBackdrop$app_debug(0, nonSquare));
        } finally {
            opaqueSquare.recycle();
            alphaSquare.recycle();
            nonSquare.recycle();
        }
    }

    @Test
    public void launcherScrollListenerTogglesFlingDeferralCleanly() throws Exception {
        try (ActivityController<LauncherActivity> controller =
                     Robolectric.buildActivity(LauncherActivity.class).setup()) {
            LauncherActivity activity = controller.get();
            ListView list = activity.findViewById(R.id.list);
            Field listenerField = AbsListView.class.getDeclaredField("mOnScrollListener");
            listenerField.setAccessible(true);
            AbsListView.OnScrollListener scrollListener =
                    (AbsListView.OnScrollListener) listenerField.get(list);
            assertNotNull(scrollListener);

            Object adapter = list.getAdapter();
            Field deferField = adapter.getClass().getDeclaredField("deferAsyncIconDecode");
            deferField.setAccessible(true);
            assertFalse(deferField.getBoolean(adapter));

            scrollListener.onScrollStateChanged(list, AbsListView.OnScrollListener.SCROLL_STATE_FLING);
            assertTrue(deferField.getBoolean(adapter));

            scrollListener.onScrollStateChanged(list, AbsListView.OnScrollListener.SCROLL_STATE_IDLE);
            assertFalse(deferField.getBoolean(adapter));
        }
    }

    @Test
    public void customIconBitmapIsDownscaledToNormalizedMaxPx() throws Exception {
        File root = Files.createTempDirectory("alicehub-custom-icon-test").toFile();
        try {
            File gameDir = new File(root, "BigIconGame");
            assertTrue(gameDir.mkdirs());
            File iconFile = new File(gameDir, "custom.png");
            Bitmap oversized = Bitmap.createBitmap(512, 512, Bitmap.Config.ARGB_8888);
            oversized.eraseColor(Color.rgb(40, 120, 200));
            try (FileOutputStream fos = new FileOutputStream(iconFile)) {
                assertTrue(oversized.compress(Bitmap.CompressFormat.PNG, 100, fos));
            } finally {
                oversized.recycle();
            }

            Item item = new Item("BigIconGame", gameDir, root, null, iconFile, null);
            Bitmap decoded = item.getIconBitmap(320);
            assertNotNull(decoded);
            assertTrue("Expected downscaled width <= " + UiKit.MAX_BUILT_IN_ICON_PX + ", got " + decoded.getWidth(),
                    decoded.getWidth() <= UiKit.MAX_BUILT_IN_ICON_PX);
            assertTrue("Expected downscaled height <= " + UiKit.MAX_BUILT_IN_ICON_PX + ", got " + decoded.getHeight(),
                    decoded.getHeight() <= UiKit.MAX_BUILT_IN_ICON_PX);
            assertSame("Normalized target size must share cached bitmap", decoded, item.getCachedIconBitmap$app_debug(256));
            assertFalse(decoded.isRecycled());
        } finally {
            deleteRecursively(root);
        }
    }

    @Test
    public void themeTransitionDrawDecorSoftwareSafeHandlesHardwareBitmapsAndRestoresOriginalDrawable() {
        Context context = RuntimeEnvironment.getApplication();
        FrameLayout decor = new FrameLayout(context);
        ImageView iconView = new ImageView(context);
        Bitmap swSrc = Bitmap.createBitmap(32, 32, Bitmap.Config.ARGB_8888);
        swSrc.eraseColor(Color.rgb(200, 50, 90));
        Bitmap hwBitmap = swSrc.copy(Bitmap.Config.HARDWARE, false);
        swSrc.recycle();
        assertNotNull(hwBitmap);
        assertEquals(Bitmap.Config.HARDWARE, hwBitmap.getConfig());

        BitmapDrawable originalDrawable = new BitmapDrawable(context.getResources(), hwBitmap);
        iconView.setImageDrawable(originalDrawable);
        decor.addView(iconView, new FrameLayout.LayoutParams(64, 64));
        decor.measure(View.MeasureSpec.makeMeasureSpec(64, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(64, View.MeasureSpec.EXACTLY));
        decor.layout(0, 0, 64, 64);

        Bitmap snapshot = Bitmap.createBitmap(64, 64, Bitmap.Config.ARGB_8888);
        try {
            ThemeTransition.INSTANCE.drawDecorSoftwareSafe$app_debug(decor, new Canvas(snapshot));
            assertSame("Original hardware BitmapDrawable must be restored after capture",
                    originalDrawable, iconView.getDrawable());
            assertFalse("Original hardware bitmap must not be recycled by capture", hwBitmap.isRecycled());
        } finally {
            snapshot.recycle();
            hwBitmap.recycle();
        }
    }

    private static void deleteRecursively(File f) {
        if (f == null || !f.exists()) return;
        File[] children = f.listFiles();
        if (children != null) {
            for (File c : children) {
                deleteRecursively(c);
            }
        }
        f.delete();
    }
}
