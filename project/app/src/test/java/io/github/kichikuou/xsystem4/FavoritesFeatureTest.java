package io.github.kichikuou.xsystem4;

import android.app.Activity;
import android.content.Intent;
import android.os.Looper;
import android.view.Menu;
import android.view.MenuItem;
import android.view.View;
import android.widget.EditText;
import android.widget.ListAdapter;
import android.widget.ListView;
import android.widget.PopupMenu;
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
import org.robolectric.shadows.ShadowToast;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import java.util.Set;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
public class FavoritesFeatureTest {

    @Before
    public void setUp() {
        ShadowEnvironment.setExternalStorageState(android.os.Environment.MEDIA_MOUNTED);
        Activity activity = Robolectric.buildActivity(Activity.class).setup().get();
        activity.getSharedPreferences("alicehub_settings", 0).edit().clear().commit();
        AppSettings.INSTANCE.completeOnboarding(activity, false);
        AppSettings.INSTANCE.setUpdateCheckEnabled(activity, false);
    }

    @Test
    public void appSettingsFavoritesToggleAndPersistence() {
        Activity activity = Robolectric.buildActivity(Activity.class).setup().get();
        assertTrue(AppSettings.INSTANCE.getFavoriteGameIds(activity).isEmpty());
        assertFalse(AppSettings.INSTANCE.isGameFavorite(activity, GameCatalog.ID_RANCE10));

        assertTrue(AppSettings.INSTANCE.toggleFavoriteGame(activity, GameCatalog.ID_RANCE10));
        assertTrue(AppSettings.INSTANCE.isGameFavorite(activity, GameCatalog.ID_RANCE10));
        assertEquals(Collections.singleton(GameCatalog.ID_RANCE10),
                AppSettings.INSTANCE.getFavoriteGameIds(activity));

        assertTrue(AppSettings.INSTANCE.toggleFavoriteGame(activity, GameCatalog.ID_SENGOKU_RANCE));
        Set<String> both = AppSettings.INSTANCE.getFavoriteGameIds(activity);
        assertEquals(2, both.size());
        assertTrue(both.contains(GameCatalog.ID_RANCE10));
        assertTrue(both.contains(GameCatalog.ID_SENGOKU_RANCE));

        // Toggling off removes only the specified game.
        assertFalse(AppSettings.INSTANCE.toggleFavoriteGame(activity, GameCatalog.ID_RANCE10));
        assertFalse(AppSettings.INSTANCE.isGameFavorite(activity, GameCatalog.ID_RANCE10));
        assertTrue(AppSettings.INSTANCE.isGameFavorite(activity, GameCatalog.ID_SENGOKU_RANCE));

        // Blank IDs are ignored safely.
        assertFalse(AppSettings.INSTANCE.toggleFavoriteGame(activity, "   "));
        assertFalse(AppSettings.INSTANCE.isGameFavorite(activity, "   "));

        // Non-blank custom IDs with trailing spaces remain distinct from their untrimmed counterparts.
        String spacedId = GameCatalog.PREFIX_CUSTOM + "Indie Game ";
        String plainId = GameCatalog.PREFIX_CUSTOM + "Indie Game";
        assertTrue(AppSettings.INSTANCE.toggleFavoriteGame(activity, spacedId));
        assertTrue(AppSettings.INSTANCE.isGameFavorite(activity, spacedId));
        assertFalse(AppSettings.INSTANCE.isGameFavorite(activity, plainId));
        assertTrue(AppSettings.INSTANCE.getFavoriteGameIds(activity).contains(spacedId));
        assertFalse(AppSettings.INSTANCE.getFavoriteGameIds(activity).contains(plainId));
    }

    @Test
    public void reclassifiedCustomInstallationMigratesFavoriteAndClearsObsoleteKeyOnUnstar() {
        Activity activity = Robolectric.buildActivity(Activity.class).setup().get();
        String legacyCustomId = GameCatalog.PREFIX_CUSTOM + "AmbiguousGame";
        AppSettings.INSTANCE.setGameFavorite(activity, legacyCustomId, true);
        assertTrue(AppSettings.INSTANCE.isGameFavorite(activity, legacyCustomId));

        java.io.File gameDir = new java.io.File(activity.getFilesDir(), "AmbiguousGame");
        Item reclassifiedItem = new Item("AmbiguousGame", gameDir, activity.getFilesDir(), null, null, null);
        GameDescriptor escaDescriptor = GameCatalog.INSTANCE.descriptorFor(activity, GameCatalog.ID_ESCALAYER_REBOOT, null);
        GameSelectEntry reclassifiedEntry = new GameSelectEntry(
                escaDescriptor,
                Collections.singletonList(reclassifiedItem),
                reclassifiedItem
        );

        assertTrue(AppSettings.INSTANCE.migrateReclassifiedFavorites(
                activity, Collections.singletonList(reclassifiedEntry)));
        assertTrue(AppSettings.INSTANCE.isGameFavorite(activity, GameCatalog.ID_ESCALAYER_REBOOT));
        assertFalse(AppSettings.INSTANCE.isGameFavorite(activity, legacyCustomId));

        // Unstarring the migrated catalog entry leaves no obsolete custom favorite key behind.
        assertFalse(AppSettings.INSTANCE.toggleFavoriteGame(activity, GameCatalog.ID_ESCALAYER_REBOOT));
        assertFalse(AppSettings.INSTANCE.isGameFavorite(activity, GameCatalog.ID_ESCALAYER_REBOOT));
        assertTrue(AppSettings.INSTANCE.getFavoriteGameIds(activity).isEmpty());
    }

    @Test
    public void gameHubMenuPlacesFavoriteLeftOfDeleteAndTogglesState() {
        Intent intent = new Intent();
        intent.putExtra(GameHubActivity.EXTRA_GAME_ID, GameCatalog.ID_RANCE10);
        try (ActivityController<GameHubActivity> controller =
                     Robolectric.buildActivity(GameHubActivity.class, intent).setup()) {
            GameHubActivity hub = controller.get();
            Menu menu = new PopupMenu(hub, new View(hub)).getMenu();
            assertTrue(hub.onCreateOptionsMenu(menu));
            assertTrue(hub.onPrepareOptionsMenu(menu));

            assertEquals(R.id.menu_favorite, menu.getItem(0).getItemId());
            assertEquals(R.id.menu_delete, menu.getItem(1).getItemId());

            MenuItem favItem = menu.findItem(R.id.menu_favorite);
            assertTrue(favItem.isVisible());
            assertEquals(hub.getString(R.string.action_favorite), favItem.getTitle().toString());

            // Clicking favorite adds the game and updates menu title + toast.
            assertTrue(hub.onOptionsItemSelected(favItem));
            Shadows.shadowOf(Looper.getMainLooper()).idle();
            assertTrue(AppSettings.INSTANCE.isGameFavorite(hub, GameCatalog.ID_RANCE10));
            assertEquals(hub.getString(R.string.favorite_added_toast), ShadowToast.getTextOfLatestToast());

            assertTrue(hub.onPrepareOptionsMenu(menu));
            assertEquals(hub.getString(R.string.action_unfavorite), favItem.getTitle().toString());

            // Clicking again removes favorite.
            assertTrue(hub.onOptionsItemSelected(favItem));
            Shadows.shadowOf(Looper.getMainLooper()).idle();
            assertFalse(AppSettings.INSTANCE.isGameFavorite(hub, GameCatalog.ID_RANCE10));
            assertEquals(hub.getString(R.string.favorite_removed_toast), ShadowToast.getTextOfLatestToast());
        }
    }

    @Test
    public void launcherShowsMyFavoritesSectionAndFavoriteStarAndCollapsesWhenCleared() {
        try (ActivityController<LauncherActivity> controller =
                     Robolectric.buildActivity(LauncherActivity.class).setup()) {
            LauncherActivity launcher = controller.get();
            ListView listView = launcher.findViewById(R.id.list);
            ListAdapter adapter = listView.getAdapter();
            assertNotNull(adapter);

            // With no favorites, list stays flat (position 0 is a game row, not a section header)
            // and favorite stars are hidden.
            int totalGames = adapter.getCount();
            assertTrue(totalGames > 2);
            assertTrue(adapter.getItem(0) instanceof GameSelectEntry);
            View initialStar = adapter.getView(0, null, listView).findViewById(R.id.favorite_star);
            assertNotNull(initialStar);
            assertEquals(View.GONE, initialStar.getVisibility());

            // Star two games and resume LauncherActivity.
            AppSettings.INSTANCE.setGameFavorite(launcher, GameCatalog.ID_EVENICLE, true);
            AppSettings.INSTANCE.setGameFavorite(launcher, GameCatalog.ID_SENGOKU_RANCE, true);
            controller.pause().resume();
            Shadows.shadowOf(Looper.getMainLooper()).idle();

            // Expect 2 headers ("My Favorites" + "All Games") + all games (no duplicates).
            assertEquals(totalGames + 2, adapter.getCount());
            assertFalse(adapter.isEnabled(0));
            assertEquals(launcher.getString(R.string.launcher_section_favorites), adapter.getItem(0));
            View favHeaderView = adapter.getView(0, null, listView);
            assertEquals(launcher.getString(R.string.launcher_section_favorites),
                    ((TextView) favHeaderView.findViewById(R.id.section_header_title)).getText().toString());
            assertEquals("2",
                    ((TextView) favHeaderView.findViewById(R.id.section_header_count)).getText().toString());
            assertEquals(View.VISIBLE, favHeaderView.findViewById(R.id.section_header_icon).getVisibility());

            List<String> favIds = Arrays.asList(
                    ((GameSelectEntry) adapter.getItem(1)).getDescriptor().getId(),
                    ((GameSelectEntry) adapter.getItem(2)).getDescriptor().getId()
            );
            assertTrue(favIds.contains(GameCatalog.ID_EVENICLE));
            assertTrue(favIds.contains(GameCatalog.ID_SENGOKU_RANCE));
            for (int pos : new int[]{1, 2}) {
                View favRow = adapter.getView(pos, null, listView);
                View star = favRow.findViewById(R.id.favorite_star);
                assertNotNull(star);
                assertEquals(View.VISIBLE, star.getVisibility());
                assertEquals(launcher.getString(R.string.action_favorite), star.getContentDescription());
                assertTrue(star.getImportantForAccessibility() != View.IMPORTANT_FOR_ACCESSIBILITY_NO);
            }

            assertFalse(adapter.isEnabled(3));
            assertEquals(launcher.getString(R.string.launcher_section_all_games), adapter.getItem(3));
            View allHeaderView = adapter.getView(3, null, listView);
            assertEquals(View.GONE, allHeaderView.findViewById(R.id.section_header_icon).getVisibility());

            // Verify favorited games do not duplicate into the "All Games" section and non-favorites hide the star.
            List<String> remainingIds = new ArrayList<>();
            for (int i = 4; i < adapter.getCount(); i++) {
                GameSelectEntry entry = (GameSelectEntry) adapter.getItem(i);
                remainingIds.add(entry.getDescriptor().getId());
            }
            assertFalse(remainingIds.contains(GameCatalog.ID_EVENICLE));
            assertFalse(remainingIds.contains(GameCatalog.ID_SENGOKU_RANCE));
            assertEquals(totalGames - 2, remainingIds.size());
            assertEquals(View.GONE, adapter.getView(4, null, listView)
                    .findViewById(R.id.favorite_star).getVisibility());

            // The favorites-only filter lists the starred games flat (no redundant header), each with its star.
            TextView chipFav = launcher.findViewById(R.id.filter_chip_favorites);
            chipFav.performClick();
            assertEquals(2, adapter.getCount());
            assertTrue(adapter.getItem(0) instanceof GameSelectEntry);
            for (int i = 0; i < adapter.getCount(); i++) {
                View row = adapter.getView(i, null, listView);
                assertEquals(View.VISIBLE, row.findViewById(R.id.favorite_star).getVisibility());
            }
            TextView chipAll = launcher.findViewById(R.id.filter_chip_all);
            chipAll.performClick();

            // Search for only a favorited game: no empty "All Games" header should appear; row keeps its star.
            EditText searchInput = launcher.findViewById(R.id.search_input);
            searchInput.setText("sengokurance");
            Shadows.shadowOf(Looper.getMainLooper()).idleFor(150, java.util.concurrent.TimeUnit.MILLISECONDS);
            assertEquals(2, adapter.getCount());
            assertEquals(launcher.getString(R.string.launcher_section_favorites), adapter.getItem(0));
            assertEquals(GameCatalog.ID_SENGOKU_RANCE,
                    ((GameSelectEntry) adapter.getItem(1)).getDescriptor().getId());
            assertEquals(View.VISIBLE, adapter.getView(1, null, listView)
                    .findViewById(R.id.favorite_star).getVisibility());

            // Search for only a non-favorited game: no empty "My Favorites" header should appear; star hidden.
            searchInput.setText("dohnadohna");
            Shadows.shadowOf(Looper.getMainLooper()).idleFor(150, java.util.concurrent.TimeUnit.MILLISECONDS);
            assertEquals(1, adapter.getCount());
            assertTrue(adapter.getItem(0) instanceof GameSelectEntry);
            assertEquals(GameCatalog.ID_DOHNA_DOHNA,
                    ((GameSelectEntry) adapter.getItem(0)).getDescriptor().getId());
            assertEquals(View.GONE, adapter.getView(0, null, listView)
                    .findViewById(R.id.favorite_star).getVisibility());
            searchInput.setText("");
            Shadows.shadowOf(Looper.getMainLooper()).idleFor(150, java.util.concurrent.TimeUnit.MILLISECONDS);

            // Unstarring all games collapses back to the flat game list on resume and hides stars.
            AppSettings.INSTANCE.setGameFavorite(launcher, GameCatalog.ID_EVENICLE, false);
            AppSettings.INSTANCE.setGameFavorite(launcher, GameCatalog.ID_SENGOKU_RANCE, false);
            controller.pause().resume();
            Shadows.shadowOf(Looper.getMainLooper()).idle();
            assertEquals(totalGames, adapter.getCount());
            assertTrue(adapter.getItem(0) instanceof GameSelectEntry);
            assertEquals(View.GONE, adapter.getView(0, null, listView)
                    .findViewById(R.id.favorite_star).getVisibility());
        }
    }
}
