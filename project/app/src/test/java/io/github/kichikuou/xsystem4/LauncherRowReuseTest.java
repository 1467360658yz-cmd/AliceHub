package io.github.kichikuou.xsystem4;

import android.content.Context;
import android.graphics.BlendMode;
import android.graphics.BlendModeColorFilter;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.LayerDrawable;
import android.graphics.drawable.RippleDrawable;
import android.os.Environment;
import android.view.View;
import android.widget.ListAdapter;
import android.widget.ListView;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowEnvironment;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
public class LauncherRowReuseTest {
    @Before public void setUp() {
        ShadowEnvironment.setExternalStorageState(Environment.MEDIA_MOUNTED);
        Context context = RuntimeEnvironment.getApplication();
        AppSettings.INSTANCE.completeOnboarding(context, false);
        AppSettings.INSTANCE.setUpdateCheckEnabled(context, false);
        AppSettings.INSTANCE.setThemeMode(context, AppSettings.THEME_LIGHT);
    }

    private static int position(ListAdapter adapter, String gameId) {
        for (int i = 0; i < adapter.getCount(); i++) {
            Object item = adapter.getItem(i);
            if (item instanceof GameSelectEntry &&
                    gameId.equals(((GameSelectEntry) item).getDescriptor().getId())) return i;
        }
        throw new AssertionError("Missing launcher row for " + gameId);
    }

    private static LayerDrawable layers(View row) {
        return (LayerDrawable) ((RippleDrawable) row.getBackground()).getDrawable(0);
    }

    @Test public void rebindReusesLayersAndFrameAndClearsThePreviousGamesRipple() {
        try (ActivityController<LauncherActivity> controller =
                     Robolectric.buildActivity(LauncherActivity.class).setup()) {
            ListView list = controller.get().findViewById(R.id.list);
            ListAdapter adapter = list.getAdapter();
            int first = position(adapter, GameCatalog.ID_RANCE10);
            int next = position(adapter, GameCatalog.ID_DOHNA_DOHNA);
            View row = adapter.getView(first, null, list);
            RippleDrawable ripple = (RippleDrawable) row.getBackground();
            GradientDrawable wash = (GradientDrawable) layers(row).getDrawable(1);
            View frame = row.findViewById(R.id.icon_frame);
            Object frameStateTag = frame.getTag();
            Object outlineProvider = frame.getOutlineProvider();
            GradientDrawable reusedPlaceholder = (GradientDrawable) frame.getBackground();

            row.setPressed(true);
            assertSame(row, adapter.getView(first, row, list));
            assertTrue(row.isPressed());
            for (int index : new int[]{next, first, next}) {
                GameDescriptor game = ((GameSelectEntry) adapter.getItem(index)).getDescriptor();
                assertSame(row, adapter.getView(index, row, list));
                assertFalse(row.isPressed());
                assertSame(ripple, row.getBackground());
                assertSame(wash, layers(row).getDrawable(1));
                assertSame(frameStateTag, frame.getTag());
                assertSame(outlineProvider, frame.getOutlineProvider());
                int rgb = game.getAccentColor() & 0x00FFFFFF;
                assertArrayEquals(new int[]{0x1CFFFFFF, 0x00FFFFFF, 0x00FFFFFF}, wash.getColors());
                assertEquals(new BlendModeColorFilter(0xFF000000 | rgb, BlendMode.SRC_IN), wash.getColorFilter());
                if (frame.getBackground() != null) {
                    GradientDrawable currentBg = (GradientDrawable) frame.getBackground();
                    if (reusedPlaceholder == null) {
                        reusedPlaceholder = currentBg;
                    } else {
                        assertSame(reusedPlaceholder, currentBg);
                    }
                    assertEquals(game.getIconFrameColor(), currentBg.getColor().getDefaultColor());
                }
                assertEquals(index == next ? UiKit.INSTANCE.dpInt(list.getContext(), 2) : 0, frame.getPaddingLeft());
                assertTrue(frame.getClipToOutline());
            }
        }
    }

    @Test public void rebindReusesEngineBadgeDrawableAndUpdatesFavoriteStarState() {
        Context context = RuntimeEnvironment.getApplication();
        AppSettings.INSTANCE.setGameFavorite(context, GameCatalog.ID_RANCE10, true);
        try (ActivityController<LauncherActivity> controller =
                     Robolectric.buildActivity(LauncherActivity.class).setup()) {
            LauncherActivity launcher = controller.get();
            ListView list = launcher.findViewById(R.id.list);
            ListAdapter adapter = list.getAdapter();
            int sys4Fav = position(adapter, GameCatalog.ID_RANCE10);
            int sys4Other = position(adapter, GameCatalog.ID_DOHNA_DOHNA);
            int sys35 = position(adapter, GameCatalog.ID_KICHIKUOU);
            int sys13 = position(adapter, GameCatalog.ID_RANCE41);

            View row = adapter.getView(sys4Fav, null, list);
            android.widget.TextView engineBadge = row.findViewById(R.id.engine_badge);
            View star = row.findViewById(R.id.favorite_star);
            GradientDrawable badgeBg = (GradientDrawable) engineBadge.getBackground();
            assertEquals("System 4", engineBadge.getText().toString());
            assertEquals(launcher.getColor(R.color.tone_engine_s4_fg), engineBadge.getCurrentTextColor());
            assertEquals(View.VISIBLE, star.getVisibility());
            assertEquals(launcher.getString(R.string.action_favorite), star.getContentDescription());

            // Same engine tone (System 4 -> System 4): background untouched, favorite star hidden.
            assertSame(row, adapter.getView(sys4Other, row, list));
            assertSame(badgeBg, engineBadge.getBackground());
            assertEquals("System 4", engineBadge.getText().toString());
            assertEquals(View.GONE, star.getVisibility());
            assertEquals(null, star.getContentDescription());

            // Different engine tones (System 3.5 -> System 1-3): reuses GradientDrawable and updates tone/label.
            assertSame(row, adapter.getView(sys35, row, list));
            assertSame(badgeBg, engineBadge.getBackground());
            assertEquals("System 3.5", engineBadge.getText().toString());
            assertEquals(launcher.getColor(R.color.tone_engine_s35_fg), engineBadge.getCurrentTextColor());

            assertSame(row, adapter.getView(sys13, row, list));
            assertSame(badgeBg, engineBadge.getBackground());
            assertEquals("System 1-3", engineBadge.getText().toString());
            assertEquals(launcher.getColor(R.color.tone_engine_s13_fg), engineBadge.getCurrentTextColor());

            // Back to favorited System 4 row restores star & accessibility description.
            assertSame(row, adapter.getView(sys4Fav, row, list));
            assertSame(badgeBg, engineBadge.getBackground());
            assertEquals("System 4", engineBadge.getText().toString());
            assertEquals(launcher.getColor(R.color.tone_engine_s4_fg), engineBadge.getCurrentTextColor());
            assertEquals(View.VISIBLE, star.getVisibility());
            assertEquals(launcher.getString(R.string.action_favorite), star.getContentDescription());
        } finally {
            AppSettings.INSTANCE.setGameFavorite(context, GameCatalog.ID_RANCE10, false);
        }
    }

    @Test public void newAdapterUsesCurrentNightModeAndCustomPalette() {
        View oldRow;
        try (ActivityController<LauncherActivity> controller =
                     Robolectric.buildActivity(LauncherActivity.class).setup()) {
            ListView list = controller.get().findViewById(R.id.list);
            ListAdapter adapter = list.getAdapter();
            oldRow = adapter.getView(position(adapter, GameCatalog.ID_RANCE10), null, list);
        }
        Context context = RuntimeEnvironment.getApplication();
        AppSettings.INSTANCE.setThemeMode(context, AppSettings.THEME_DARK);
        AppSettings.INSTANCE.setColorPalette(context, AppSettings.PALETTE_CUSTOM);
        AppSettings.INSTANCE.setCustomPaletteColor(context, 0xFF00897B);
        try (ActivityController<LauncherActivity> controller =
                     Robolectric.buildActivity(LauncherActivity.class).setup()) {
            ListView list = controller.get().findViewById(R.id.list);
            ListAdapter adapter = list.getAdapter();
            int pos = position(adapter, GameCatalog.ID_RANCE10);
            View row = adapter.getView(pos, oldRow, list);
            assertNotSame(oldRow.getBackground(), row.getBackground());
            GradientDrawable surface = (GradientDrawable) layers(row).getDrawable(0);
            GradientDrawable wash = (GradientDrawable) layers(row).getDrawable(1);
            assertEquals(CustomPalette.derive(0xFF00897B, true).getSurface(), surface.getColor().getDefaultColor());
            assertEquals(0x30, wash.getColors()[0] >>> 24);
        }
    }
}
