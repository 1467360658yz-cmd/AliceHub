package io.github.kichikuou.xsystem4;

import android.app.Activity;
import android.content.Context;
import android.content.ContextWrapper;
import android.content.Intent;
import android.content.pm.ApplicationInfo;
import android.content.res.Configuration;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.LayerDrawable;
import android.view.ContextThemeWrapper;
import android.view.LayoutInflater;
import android.view.View;
import android.widget.ImageView;
import android.widget.ListAdapter;
import android.widget.ListView;
import android.widget.TextView;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.Shadows;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowEnvironment;

import java.util.Locale;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
public class AndroidEngineBadgeTest {
    @Before
    public void setUp() {
        ShadowEnvironment.setExternalStorageState(android.os.Environment.MEDIA_MOUNTED);
        Activity probe = Robolectric.buildActivity(Activity.class).setup().get();
        probe.getSharedPreferences("alicehub_settings", 0).edit().clear().commit();
        AppSettings.INSTANCE.completeOnboarding(probe, false);
        AppSettings.INSTANCE.setUpdateCheckEnabled(probe, false);
    }

    @Test
    public void perGameHeaderShowsTheEngineVersionCapsule() {
        int system4Color = assertHubBadge(GameCatalog.ID_RANCE10, "System 4");
        int system35Color = assertHubBadge(GameCatalog.ID_KICHIKUOU, "System 3.5");
        int system13Color = assertHubBadge(GameCatalog.ID_RANCE41, "System 1-3");
        assertNotEquals(system4Color, system35Color);
        assertNotEquals(system4Color, system13Color);
        assertNotEquals(system35Color, system13Color);
    }

    @Test
    public void homeRowsShowTheEngineVersionCapsuleNextToTheOtherBadges() {
        try (ActivityController<LauncherActivity> controller =
                     Robolectric.buildActivity(LauncherActivity.class).setup()) {
            LauncherActivity launcher = controller.get();
            Shadows.shadowOf(android.os.Looper.getMainLooper()).idle();
            ListView list = launcher.findViewById(R.id.list);
            ListAdapter adapter = list.getAdapter();
            assertNotNull(adapter);
            int checked = 0;
            for (int i = 0; i < adapter.getCount(); i++) {
                Object item = adapter.getItem(i);
                if (!(item instanceof GameSelectEntry)) continue;
                GameSelectEntry entry = (GameSelectEntry) item;
                View row = adapter.getView(i, null, list);
                TextView engineBadge = row.findViewById(R.id.engine_badge);
                assertNotNull(engineBadge);
                GameEngine engine = GameCatalog.INSTANCE.resolveEngine(entry.getDescriptor(), entry.getPrimaryItem());
                assertEquals(expectedBadge(engine), engineBadge.getText().toString());
                int expectedFg = launcher.getColor(engine == GameEngine.SYSTEM4
                        ? R.color.tone_engine_s4_fg : engine == GameEngine.SYSTEM35
                        ? R.color.tone_engine_s35_fg : R.color.tone_engine_s13_fg);
                assertEquals("each engine has its own badge color", expectedFg, engineBadge.getCurrentTextColor());
                checked++;
            }
            assertTrue("expected at least one game row", checked > 0);
        }
    }

    @Test
    @Config(sdk = 34, qualifiers = "w360dp-h640dp-xhdpi")
    public void favoriteStarDoesNotConsumeTheBadgeRowWidth() {
        Activity host = Robolectric.buildActivity(Activity.class).setup().get();
        host.setTheme(R.style.Theme_Launcher);

        View withoutStar = android.view.LayoutInflater.from(host).inflate(R.layout.launcher_item, null);
        View withStar = android.view.LayoutInflater.from(host).inflate(R.layout.launcher_item, null);
        for (View row : new View[]{withoutStar, withStar}) {
            ((TextView) row.findViewById(R.id.status_badge)).setText(host.getString(R.string.game_status_installed));
            ((TextView) row.findViewById(R.id.translation_badge)).setText(host.getString(R.string.game_translation_cn));
            ((TextView) row.findViewById(R.id.engine_badge)).setText("System 4");
        }
        withoutStar.findViewById(R.id.favorite_star).setVisibility(View.GONE);
        withStar.findViewById(R.id.favorite_star).setVisibility(View.VISIBLE);
        int width = host.getResources().getDisplayMetrics().widthPixels;
        for (View row : new View[]{withoutStar, withStar}) {
            row.measure(View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
                    View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED));
        }
        int widthWithoutStar = withoutStar.findViewById(R.id.badge_row).getMeasuredWidth();
        int widthWithStar = withStar.findViewById(R.id.badge_row).getMeasuredWidth();
        assertTrue(widthWithStar > 0);
        assertEquals("the star lives in the title row and must not shrink the badge row",
                widthWithoutStar, widthWithStar);
    }

    @Test
    @Config(sdk = 34, qualifiers = "en-w360dp-h640dp-xhdpi")
    public void narrow360dpEnglishBadgesWrapWithoutClippingOnLauncherAndHub() {
        Activity host = Robolectric.buildActivity(Activity.class).setup().get();
        Configuration cfg = new Configuration(host.getResources().getConfiguration());
        cfg.setLocale(Locale.ENGLISH);
        cfg.fontScale = 1.25f;
        Context ctx = new ContextThemeWrapper(host.createConfigurationContext(cfg), R.style.Theme_Launcher);
        float density = ctx.getResources().getDisplayMetrics().density;
        int screenWidthPx = (int) (360 * density);
        int cardWidthPx = screenWidthPx - 2 * ctx.getResources().getDimensionPixelSize(R.dimen.ui_screen_padding_h);

        // Launcher item card at 360dp with English badges + 1.25x font scale.
        View row = LayoutInflater.from(ctx).inflate(R.layout.launcher_item, null);
        View badgeRow = row.findViewById(R.id.badge_row);
        assertTrue("launcher badge_row must use ChipFlowLayout", badgeRow instanceof ChipFlowLayout);
        TextView statusBadge = row.findViewById(R.id.status_badge);
        TextView translationBadge = row.findViewById(R.id.translation_badge);
        TextView engineBadge = row.findViewById(R.id.engine_badge);
        statusBadge.setText(ctx.getString(R.string.game_status_not_installed));
        translationBadge.setText(ctx.getString(R.string.game_translation_cn));
        engineBadge.setText("System 3.5");
        UiKit.INSTANCE.styleChip(statusBadge, UiKit.Tone.NEUTRAL, true);
        UiKit.INSTANCE.styleChip(translationBadge, UiKit.Tone.PRIMARY, false);
        UiKit.INSTANCE.styleChip(engineBadge, UiKit.Tone.ENGINE_SYSTEM35, false);

        row.measure(
                View.MeasureSpec.makeMeasureSpec(cardWidthPx, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED));
        row.layout(0, 0, row.getMeasuredWidth(), row.getMeasuredHeight());

        assertTrue(badgeRow.getWidth() > 0);
        assertTrue("status badge must not clip", statusBadge.getRight() <= badgeRow.getWidth());
        assertTrue("translation badge must not clip", translationBadge.getRight() <= badgeRow.getWidth());
        assertTrue("engine badge must not clip on 360dp English layout", engineBadge.getRight() <= badgeRow.getWidth());
        assertTrue("engine badge must remain inside badgeRow height", engineBadge.getBottom() <= badgeRow.getHeight());
        assertTrue("engine badge must have positive width", engineBadge.getWidth() > 0);
        if (statusBadge.getMeasuredWidth() + translationBadge.getMeasuredWidth() + engineBadge.getMeasuredWidth()
                + 2 * ((ChipFlowLayout) badgeRow).getHorizontalSpacing() > badgeRow.getWidth()) {
            assertTrue("engine badge should wrap onto a lower line when 3 chips exceed available width",
                    engineBadge.getTop() >= statusBadge.getBottom());
        }

        // GameHub hero badge row at 360dp with English badges + 1.25x font scale.
        View hubRoot = LayoutInflater.from(ctx).inflate(R.layout.activity_game_hub, null);
        View hubBadgeRow = hubRoot.findViewById(R.id.hub_badge_row);
        assertTrue("hub_badge_row must use ChipFlowLayout", hubBadgeRow instanceof ChipFlowLayout);
        TextView hubStatus = hubRoot.findViewById(R.id.hub_status);
        TextView hubTrans = hubRoot.findViewById(R.id.hub_translation_badge);
        TextView hubEngine = hubRoot.findViewById(R.id.hub_engine_badge);
        hubStatus.setText(ctx.getString(R.string.game_status_not_installed));
        hubTrans.setText(ctx.getString(R.string.game_translation_cn));
        hubEngine.setText("System 3.5");
        UiKit.INSTANCE.styleChip(hubStatus, UiKit.Tone.NEUTRAL, true);
        UiKit.INSTANCE.styleChip(hubTrans, UiKit.Tone.PRIMARY, false);
        UiKit.INSTANCE.styleChip(hubEngine, UiKit.Tone.ENGINE_SYSTEM35, false);

        hubRoot.measure(
                View.MeasureSpec.makeMeasureSpec(screenWidthPx, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED));
        hubRoot.layout(0, 0, hubRoot.getMeasuredWidth(), hubRoot.getMeasuredHeight());

        assertTrue(hubBadgeRow.getWidth() > 0);
        assertTrue("hub engine badge must not clip", hubEngine.getRight() <= hubBadgeRow.getWidth());
        assertTrue("hub engine badge must remain inside hubBadgeRow height", hubEngine.getBottom() <= hubBadgeRow.getHeight());
    }

    @Test
    public void chipFlowLayoutHandlesWrappingGoneChildrenAndRtl() {
        Activity host = Robolectric.buildActivity(Activity.class).setup().get();
        ChipFlowLayout flow = new ChipFlowLayout(host);
        flow.setHorizontalSpacing(10);
        flow.setVerticalSpacing(8);

        View c1 = fixedBox(host, 90, 30);
        View c2 = fixedBox(host, 90, 30);
        View c3 = fixedBox(host, 90, 30);
        flow.addView(c1);
        flow.addView(c2);
        flow.addView(c3);

        // Width 200: c1 (90) + gap (10) + c2 (90) = 190 <= 200; c3 wraps to line 2 flush left.
        flow.measure(
                View.MeasureSpec.makeMeasureSpec(200, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED));
        flow.layout(0, 0, flow.getMeasuredWidth(), flow.getMeasuredHeight());

        assertEquals(68, flow.getMeasuredHeight()); // 30 + 8 + 30
        assertEquals(0, c1.getLeft());
        assertEquals(90, c1.getRight());
        assertEquals(100, c2.getLeft());
        assertEquals(190, c2.getRight());
        assertEquals(0, c3.getLeft());
        assertEquals(90, c3.getRight());
        assertEquals(38, c3.getTop());

        // GONE middle child must not introduce double spacing or unnecessary wrapping.
        c2.setVisibility(View.GONE);
        flow.measure(
                View.MeasureSpec.makeMeasureSpec(200, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED));
        flow.layout(0, 0, flow.getMeasuredWidth(), flow.getMeasuredHeight());
        assertEquals(30, flow.getMeasuredHeight());
        assertEquals(100, c3.getLeft());
        assertEquals(0, c3.getTop());

        // RTL: children flow right-to-left and wrapped items align flush right.
        Context rtlContext = new ContextWrapper(host) {
            @Override
            public ApplicationInfo getApplicationInfo() {
                ApplicationInfo info = new ApplicationInfo(super.getApplicationInfo());
                info.flags |= ApplicationInfo.FLAG_SUPPORTS_RTL;
                return info;
            }
        };
        ChipFlowLayout rtlFlow = new ChipFlowLayout(rtlContext);
        rtlFlow.setHorizontalSpacing(10);
        rtlFlow.setVerticalSpacing(8);
        rtlFlow.setLayoutDirection(View.LAYOUT_DIRECTION_RTL);
        View r1 = fixedBox(rtlContext, 90, 30);
        View r2 = fixedBox(rtlContext, 90, 30);
        View r3 = fixedBox(rtlContext, 90, 30);
        rtlFlow.addView(r1);
        rtlFlow.addView(r2);
        rtlFlow.addView(r3);
        rtlFlow.measure(
                View.MeasureSpec.makeMeasureSpec(200, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED));
        rtlFlow.layout(0, 0, rtlFlow.getMeasuredWidth(), rtlFlow.getMeasuredHeight());
        assertEquals(View.LAYOUT_DIRECTION_RTL, rtlFlow.getLayoutDirection());
        assertEquals(200, r1.getRight());
        assertEquals(110, r1.getLeft());
        assertEquals(100, r2.getRight());
        assertEquals(10, r2.getLeft());
        assertEquals(200, r3.getRight());
        assertEquals(110, r3.getLeft());
        assertEquals(38, r3.getTop());
    }

    @Test
    @Config(sdk = 34, qualifiers = "night")
    public void sortIconIsAutoMirroredThemeTintedInDarkModeAndWorksInSettingsTonalIcon() {
        try (ActivityController<SettingsActivity> controller =
                     Robolectric.buildActivity(SettingsActivity.class).setup()) {
            SettingsActivity settings = controller.get();
            Drawable sortDrawable = settings.getDrawable(R.drawable.ic_sort);
            assertNotNull(sortDrawable);
            assertTrue("ic_sort should auto-mirror in RTL", sortDrawable.isAutoMirrored());

            ImageView settingsSortIcon = settings.findViewById(R.id.icon_settings_game_sort);
            assertNotNull(settingsSortIcon);
            assertTrue("Settings sort row should render a tonal icon",
                    settingsSortIcon.getDrawable() instanceof LayerDrawable);
        }
    }

    @Test
    public void chipTonesMeetContrastTargetsAndEngineBadgesNeverCollideWithStatusOrTranslationInDayMode() {
        Activity host = Robolectric.buildActivity(Activity.class).setup().get();
        host.setTheme(R.style.Theme_Launcher);
        assertChipPaletteHarmonyAndContrast(host, false);
    }

    @Test
    @Config(sdk = 34, qualifiers = "night")
    public void chipTonesMeetContrastTargetsAndEngineBadgesNeverCollideWithStatusOrTranslationInNightMode() {
        Activity host = Robolectric.buildActivity(Activity.class).setup().get();
        host.setTheme(R.style.Theme_Launcher);
        assertChipPaletteHarmonyAndContrast(host, true);
    }

    private static void assertChipPaletteHarmonyAndContrast(Context ctx, boolean night) {
        for (UiKit.Tone tone : UiKit.Tone.values()) {
            int bg = ctx.getColor(tone.getBgRes());
            int fg = ctx.getColor(tone.getFgRes());
            float ratio = UiKit.INSTANCE.contrastRatio(fg, bg);
            assertTrue(
                    "Tone " + tone + " (" + (night ? "night" : "day") + ") contrast too low: " + ratio,
                    ratio >= 4.5f
            );
            int stroke = UiKit.INSTANCE.chipStrokeColor(fg, night);
            assertEquals(night ? 0x42 : 0x2A, (stroke >>> 24) & 0xFF);
            assertEquals(fg & 0x00FFFFFF, stroke & 0x00FFFFFF);
        }
        UiKit.Tone[] engines = {
                UiKit.Tone.ENGINE_SYSTEM4,
                UiKit.Tone.ENGINE_SYSTEM35,
                UiKit.Tone.ENGINE_SYSTEM13
        };
        UiKit.Tone[] nonEngines = {
                UiKit.Tone.NEUTRAL,
                UiKit.Tone.INFO,
                UiKit.Tone.SUCCESS,
                UiKit.Tone.WARNING,
                UiKit.Tone.DANGER,
                UiKit.Tone.PRIMARY
        };
        for (int i = 0; i < engines.length; i++) {
            int eFg = ctx.getColor(engines[i].getFgRes());
            int eBg = ctx.getColor(engines[i].getBgRes());
            for (int j = i + 1; j < engines.length; j++) {
                assertNotEquals("Engine tones must be distinct", eFg, ctx.getColor(engines[j].getFgRes()));
                assertNotEquals("Engine backgrounds must be distinct", eBg, ctx.getColor(engines[j].getBgRes()));
            }
            for (UiKit.Tone other : nonEngines) {
                assertNotEquals(
                        engines[i] + " must not collide with " + other,
                        eFg,
                        ctx.getColor(other.getFgRes())
                );
                assertNotEquals(
                        engines[i] + " bg must not collide with " + other,
                        eBg,
                        ctx.getColor(other.getBgRes())
                );
            }
        }
    }

    private static View fixedBox(Context context, final int width, final int height) {
        return new View(context) {
            @Override
            protected void onMeasure(int widthMeasureSpec, int heightMeasureSpec) {
                setMeasuredDimension(width, height);
            }
        };
    }

    private static int assertHubBadge(String gameId, String expectedLabel) {
        Intent intent = new Intent();
        intent.putExtra(GameHubActivity.EXTRA_GAME_ID, gameId);
        try (ActivityController<GameHubActivity> controller =
                     Robolectric.buildActivity(GameHubActivity.class, intent).setup()) {
            TextView badge = controller.get().findViewById(R.id.hub_engine_badge);
            assertNotNull(badge);
            assertEquals(expectedLabel, badge.getText().toString());
            return badge.getCurrentTextColor();
        }
    }

    private static String expectedBadge(GameEngine engine) {
        switch (engine) {
            case SYSTEM4: return "System 4";
            case SYSTEM35: return "System 3.5";
            default: return "System 1-3";
        }
    }
}
