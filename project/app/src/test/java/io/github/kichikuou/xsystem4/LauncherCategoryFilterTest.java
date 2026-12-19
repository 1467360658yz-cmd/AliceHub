package io.github.kichikuou.xsystem4;

import android.app.Activity;
import android.app.AlertDialog;
import android.os.Looper;
import android.view.View;
import android.widget.EditText;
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
import org.robolectric.shadows.ShadowAlertDialog;
import org.robolectric.shadows.ShadowEnvironment;

import java.io.File;
import java.io.IOException;
import java.util.ArrayList;
import java.util.List;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
public class LauncherCategoryFilterTest {

    @Before
    public void setUp() {
        ShadowEnvironment.setExternalStorageState(android.os.Environment.MEDIA_MOUNTED);
        Activity activity = Robolectric.buildActivity(Activity.class).setup().get();
        activity.getSharedPreferences("alicehub_settings", 0).edit().clear().commit();
        AppSettings.INSTANCE.completeOnboarding(activity, false);
        AppSettings.INSTANCE.setUpdateCheckEnabled(activity, false);
    }

    @Test
    public void builtInCatalogEngineCountsAndKeyGamesMatchCanonicalSplit() {
        List<String> allIds = GameCatalog.builtInSelectOrder();
        assertEquals(173, allIds.size());

        int sys4 = 0;
        int sys35 = 0;
        int sys13 = 0;
        for (String id : allIds) {
            GameEngine engine = GameCatalog.catalogEngine(id);
            if (engine == GameEngine.SYSTEM4) {
                sys4++;
            } else if (engine == GameEngine.SYSTEM35) {
                sys35++;
            } else if (engine == GameEngine.SYSTEM13) {
                sys13++;
            }
        }
        assertEquals(81, sys4);
        assertEquals(53, sys35);
        assertEquals(39, sys13);

        assertEquals(GameEngine.SYSTEM4, GameCatalog.catalogEngine(GameCatalog.ID_RANCE10));
        assertEquals(GameEngine.SYSTEM4, GameCatalog.catalogEngine(GameCatalog.ID_HAHARANMAN));
        assertEquals(GameEngine.SYSTEM4, GameCatalog.catalogEngine(GameCatalog.ID_OYAKORANKAN));
        assertEquals(GameEngine.SYSTEM4, GameCatalog.catalogEngine(GameCatalog.ID_ESCALAYER_REBOOT));

        assertEquals(GameEngine.SYSTEM35, GameCatalog.catalogEngine(GameCatalog.ID_KICHIKUOU));
        assertEquals(GameEngine.SYSTEM35, GameCatalog.catalogEngine(GameCatalog.ID_RANCE04));
        assertEquals(GameEngine.SYSTEM35, GameCatalog.catalogEngine(GameCatalog.ID_RANCE5D));
        assertEquals(GameEngine.SYSTEM35, GameCatalog.catalogEngine(GameCatalog.ID_DAIAKUJI));
        assertEquals(GameEngine.SYSTEM35, GameCatalog.catalogEngine(GameCatalog.ID_RANCE1CLASSIC));
        assertEquals(GameEngine.SYSTEM35, GameCatalog.catalogEngine(GameCatalog.ID_DRSTOP));
        assertEquals(GameEngine.SYSTEM35, GameCatalog.catalogEngine(GameCatalog.ID_TOUSHIN1));

        assertEquals(GameEngine.SYSTEM13, GameCatalog.catalogEngine(GameCatalog.ID_RANCE41));
        assertEquals(GameEngine.SYSTEM13, GameCatalog.catalogEngine(GameCatalog.ID_RANCE42));
        assertEquals(GameEngine.SYSTEM13, GameCatalog.catalogEngine(GameCatalog.ID_YAKATA1));
        assertEquals(GameEngine.SYSTEM13, GameCatalog.catalogEngine(GameCatalog.ID_YAKATA2));
        assertEquals(GameEngine.SYSTEM13, GameCatalog.catalogEngine(GameCatalog.ID_YAKATA3));
        assertEquals(GameEngine.SYSTEM13, GameCatalog.catalogEngine(GameCatalog.ID_ONLYYOU));
        assertEquals(GameEngine.SYSTEM13, GameCatalog.catalogEngine(GameCatalog.ID_NINGYO));
    }

    @Test
    public void resolveEnginePrefersInstalledDirectoryOverCatalogFallback() throws IOException {
        Activity activity = Robolectric.buildActivity(Activity.class).setup().get();
        File root = new File(activity.getFilesDir(), "engine_resolve_test");

        // Uninstalled falls back to catalog engine.
        GameDescriptor drstopDesc = GameCatalog.INSTANCE.descriptorFor(activity, GameCatalog.ID_DRSTOP, null);
        assertEquals(GameEngine.SYSTEM35, GameCatalog.resolveEngine(drstopDesc, null));

        // Installed PC-98 ADISK.DAT copy overrides catalog fallback to SYSTEM13.
        File sys13Dir = new File(root, "drstop_pc98");
        assertTrue(sys13Dir.mkdirs() || sys13Dir.isDirectory());
        assertTrue(new File(sys13Dir, "ADISK.DAT").createNewFile());
        assertTrue(new File(sys13Dir, "ACG.DAT").createNewFile());
        Item sys13Item = new Item("drstop_pc98", sys13Dir, root, null, null, null);
        assertEquals(GameEngine.SYSTEM13, GameCatalog.resolveEngine(drstopDesc, sys13Item));

        // Installed ALD directory resolves to SYSTEM35.
        File sys35Dir = new File(root, "custom_sys35");
        assertTrue(sys35Dir.mkdirs() || sys35Dir.isDirectory());
        assertTrue(new File(sys35Dir, "DS_SA.ALD").createNewFile());
        GameDescriptor customDesc = GameCatalog.INSTANCE.descriptorFor(
                activity, GameCatalog.PREFIX_CUSTOM + "custom_sys35", null);
        Item sys35Item = new Item("custom_sys35", sys35Dir, root, null, null, null);
        assertEquals(GameEngine.SYSTEM35, GameCatalog.resolveEngine(customDesc, sys35Item));

        // Installed AIN directory resolves to SYSTEM4.
        File sys4Dir = new File(root, "custom_sys4");
        assertTrue(sys4Dir.mkdirs() || sys4Dir.isDirectory());
        assertTrue(new File(sys4Dir, "AliceStart.ini").createNewFile());
        assertTrue(new File(sys4Dir, "Custom.ain").createNewFile());
        Item sys4Item = new Item("custom_sys4", sys4Dir, root, null, null, null);
        assertEquals(GameEngine.SYSTEM4, GameCatalog.resolveEngine(customDesc, sys4Item));
    }

    @Test
    public void launcherChipsFilterAllSixCategoriesAndEmptyStates() {
        try (ActivityController<LauncherActivity> controller =
                     Robolectric.buildActivity(LauncherActivity.class).setup()) {
            LauncherActivity launcher = controller.get();
            ListView listView = launcher.findViewById(R.id.list);
            TextView emptyView = launcher.findViewById(R.id.search_empty_view);
            ListAdapter adapter = listView.getAdapter();
            assertNotNull(adapter);

            TextView chipAll = launcher.findViewById(R.id.filter_chip_all);
            TextView chipFav = launcher.findViewById(R.id.filter_chip_favorites);
            TextView chipInstalled = launcher.findViewById(R.id.filter_chip_installed);
            TextView engine = launcher.findViewById(R.id.filter_chip_engine);
            TextView chipSys4 = launcher.findViewById(R.id.filter_chip_system4);
            TextView chipSys35 = launcher.findViewById(R.id.filter_chip_system35);
            TextView chipSys13 = launcher.findViewById(R.id.filter_chip_system13);

            assertTrue(chipAll.isSelected());
            assertFalse(engine.isSelected());
            assertEquals(View.GONE, chipSys4.getVisibility());
            assertEquals(View.GONE, chipSys35.getVisibility());
            assertEquals(View.GONE, chipSys13.getVisibility());
            engine.performClick();
            assertTrue(chipAll.isSelected());
            assertEquals(View.VISIBLE, chipSys4.getVisibility());
            assertEquals(View.VISIBLE, chipSys35.getVisibility());
            assertEquals(View.VISIBLE, chipSys13.getVisibility());
            engine.performClick();
            assertEquals(View.GONE, chipSys4.getVisibility());
            assertEquals(173, adapter.getCount());
            assertEquals(View.GONE, emptyView.getVisibility());

            // Empty favorites shows localized empty state.
            chipFav.performClick();
            assertTrue(chipFav.isSelected());
            assertFalse(chipAll.isSelected());
            assertEquals(0, adapter.getCount());
            // ListView.setSelection(0) can query getItemId(0) on an empty
            // adapter; it must return the invalid id instead of indexing an empty list.
            assertEquals(android.widget.AdapterView.INVALID_ROW_ID, adapter.getItemId(0));
            assertEquals(View.VISIBLE, emptyView.getVisibility());
            assertEquals(View.GONE, listView.getVisibility());
            assertEquals(launcher.getString(R.string.launcher_empty_favorites), emptyView.getText().toString());

            // Empty installed shows localized empty state.
            chipInstalled.performClick();
            assertTrue(chipInstalled.isSelected());
            assertEquals(0, adapter.getCount());
            assertEquals(View.VISIBLE, emptyView.getVisibility());
            assertEquals(launcher.getString(R.string.launcher_empty_installed), emptyView.getText().toString());

            // Star one System 4 game and one System 3.5 game, then resume.
            AppSettings.INSTANCE.setGameFavorite(launcher, GameCatalog.ID_RANCE10, true);
            AppSettings.INSTANCE.setGameFavorite(launcher, GameCatalog.ID_KICHIKUOU, true);
            controller.pause().resume();
            Shadows.shadowOf(Looper.getMainLooper()).idle();

            // Favorites tab displays the two starred games flat (no redundant section header).
            chipFav.performClick();
            assertEquals(2, adapter.getCount());
            assertEquals(View.GONE, emptyView.getVisibility());
            assertEquals(View.VISIBLE, listView.getVisibility());
            assertTrue(adapter.getItem(0) instanceof GameSelectEntry);
            assertTrue(adapter.getItem(1) instanceof GameSelectEntry);

            // System 4 tab shows only the 81 System 4 games (with 2 headers for starred rance10).
            chooseEngine(engine, chipSys4);
            List<String> sys4Ids = collectGameIds(adapter);
            assertEquals(81, sys4Ids.size());
            assertTrue(sys4Ids.contains(GameCatalog.ID_RANCE10));
            assertFalse(sys4Ids.contains(GameCatalog.ID_KICHIKUOU));
            assertFalse(sys4Ids.contains(GameCatalog.ID_RANCE41));

            // System 3.5 tab shows only the 53 System 3.5 games.
            chooseEngine(engine, chipSys35);
            List<String> sys35Ids = collectGameIds(adapter);
            assertEquals(53, sys35Ids.size());
            assertTrue(sys35Ids.contains(GameCatalog.ID_KICHIKUOU));
            assertFalse(sys35Ids.contains(GameCatalog.ID_RANCE10));
            assertFalse(sys35Ids.contains(GameCatalog.ID_RANCE41));

            // System 1-3 tab shows only the 39 System 1-3 games (flat, no starred System 1-3 games).
            chooseEngine(engine, chipSys13);
            assertEquals(39, adapter.getCount());
            List<String> sys13Ids = collectGameIds(adapter);
            assertEquals(39, sys13Ids.size());
            assertTrue(sys13Ids.contains(GameCatalog.ID_RANCE41));
            assertFalse(sys13Ids.contains(GameCatalog.ID_RANCE10));

            // Search combines with the active engine category filter.
            EditText searchInput = launcher.findViewById(R.id.search_input);
            searchInput.setText("rance10");
            Shadows.shadowOf(Looper.getMainLooper()).idleFor(150, java.util.concurrent.TimeUnit.MILLISECONDS);
            assertEquals(0, adapter.getCount());
            assertEquals(View.VISIBLE, emptyView.getVisibility());
            assertEquals(launcher.getString(R.string.search_empty), emptyView.getText().toString());

            searchInput.setText("rance41");
            Shadows.shadowOf(Looper.getMainLooper()).idleFor(150, java.util.concurrent.TimeUnit.MILLISECONDS);
            assertEquals(1, adapter.getCount());
            assertEquals(GameCatalog.ID_RANCE41,
                    ((GameSelectEntry) adapter.getItem(0)).getDescriptor().getId());
        }
    }

    @Test
    public void defaultHomeFilterPersistenceSettingsDialogAndLauncherSync() {
        Activity probe = Robolectric.buildActivity(Activity.class).setup().get();
        assertEquals(LauncherHomeFilter.ALL, AppSettings.INSTANCE.getDefaultHomeFilter(probe));
        assertEquals(LauncherHomeFilter.ALL, LauncherHomeFilter.fromKey("unknown_key"));

        // Configure Default Home via SettingsActivity single-choice dialog.
        try (ActivityController<SettingsActivity> settingsController =
                     Robolectric.buildActivity(SettingsActivity.class).setup()) {
            SettingsActivity settings = settingsController.get();
            TextView valueView = settings.findViewById(R.id.value_settings_default_home);
            assertEquals(settings.getString(R.string.launcher_filter_all), valueView.getText().toString());

            settings.findViewById(R.id.row_settings_default_home).performClick();
            Shadows.shadowOf(Looper.getMainLooper()).idle();

            AlertDialog dialog = ShadowAlertDialog.getLatestAlertDialog();
            assertNotNull(dialog);
            assertTrue(dialog.isShowing());
            assertEquals(6, dialog.getListView().getCount());

            // Select System 3.5 (index 4).
            dialog.getListView().performItemClick(
                    dialog.getListView().getChildAt(4), 4, dialog.getListView().getItemIdAtPosition(4));
            Shadows.shadowOf(Looper.getMainLooper()).idle();

            assertEquals(LauncherHomeFilter.SYSTEM35, AppSettings.INSTANCE.getDefaultHomeFilter(settings));
            assertEquals(settings.getString(R.string.launcher_filter_system35), valueView.getText().toString());
        }

        // Cold launch of LauncherActivity starts directly on System 3.5.
        try (ActivityController<LauncherActivity> controller =
                     Robolectric.buildActivity(LauncherActivity.class).setup()) {
            LauncherActivity launcher = controller.get();
            ListView listView = launcher.findViewById(R.id.list);
            TextView chipSys35 = launcher.findViewById(R.id.filter_chip_system35);
            TextView engine = launcher.findViewById(R.id.filter_chip_engine);
            TextView chipSys4 = launcher.findViewById(R.id.filter_chip_system4);
            TextView chipInstalled = launcher.findViewById(R.id.filter_chip_installed);

            assertTrue(engine.isSelected());
            assertTrue(engine.getText().toString().startsWith(chipSys35.getText().toString()));
            assertEquals(View.GONE, chipSys35.getVisibility());
            assertEquals(53, collectGameIds(listView.getAdapter()).size());

            // Manual chip switch is preserved across pause/resume when Settings did not change.
            chooseEngine(engine, chipSys4);
            controller.pause().resume();
            Shadows.shadowOf(Looper.getMainLooper()).idle();
            assertTrue(engine.isSelected());
            assertTrue(engine.getText().toString().startsWith(chipSys4.getText().toString()));
            assertEquals(81, collectGameIds(listView.getAdapter()).size());

            // Changing default home in Settings applies on next resume.
            AppSettings.INSTANCE.setDefaultHomeFilter(launcher, LauncherHomeFilter.INSTALLED);
            controller.pause().resume();
            Shadows.shadowOf(Looper.getMainLooper()).idle();
            assertTrue(chipInstalled.isSelected());
            assertFalse(engine.isSelected());
            assertTrue(engine.getText().toString().startsWith(launcher.getString(R.string.launcher_filter_engine)));
            assertEquals(0, listView.getAdapter().getCount());
        }
    }

    @Test
    public void engineSelectionSurvivesReopeningTheChoicesAndActivityRecreation() {
        try (ActivityController<LauncherActivity> controller =
                     Robolectric.buildActivity(LauncherActivity.class).setup()) {
            LauncherActivity launcher = controller.get();
            TextView engine = launcher.findViewById(R.id.filter_chip_engine);
            TextView system35 = launcher.findViewById(R.id.filter_chip_system35);
            chooseEngine(engine, system35);
            engine.performClick();
            assertTrue(system35.isSelected());
            assertEquals(View.VISIBLE, system35.getVisibility());
            engine.performClick();
            assertTrue(engine.isSelected());

            controller.recreate();
            LauncherActivity recreated = controller.get();
            TextView restored = recreated.findViewById(R.id.filter_chip_engine);
            assertTrue(restored.isSelected());
            assertTrue(restored.getText().toString().startsWith(recreated.getString(R.string.launcher_filter_system35)));
            assertEquals(View.GONE, recreated.findViewById(R.id.filter_chip_system35).getVisibility());
            ListView list = recreated.findViewById(R.id.list);
            assertEquals(53, collectGameIds(list.getAdapter()).size());

            // Expanding the 2nd row also survives activity recreation via saved instance state.
            restored.performClick();
            assertEquals(View.VISIBLE, recreated.findViewById(R.id.engine_subfilter_scroll).getVisibility());
            assertEquals(View.VISIBLE, recreated.findViewById(R.id.filter_chip_system35).getVisibility());

            controller.recreate();
            LauncherActivity recreatedExpanded = controller.get();
            assertEquals(View.VISIBLE, recreatedExpanded.findViewById(R.id.engine_subfilter_scroll).getVisibility());
            TextView restoredSystem35 = recreatedExpanded.findViewById(R.id.filter_chip_system35);
            assertEquals(View.VISIBLE, restoredSystem35.getVisibility());
            assertTrue(restoredSystem35.isSelected());
            assertFalse(recreatedExpanded.findViewById(R.id.filter_chip_engine).isSelected());
            assertEquals(53, collectGameIds(((ListView) recreatedExpanded.findViewById(R.id.list)).getAdapter()).size());
        }
    }

    private static void chooseEngine(TextView engine, TextView option) {
        assertEquals(View.GONE, option.getVisibility());
        engine.performClick();
        assertFalse(engine.isSelected());
        assertEquals(View.VISIBLE, option.getVisibility());
        option.performClick();
        // Choosing an engine keeps the new second row open and highlights the chosen option.
        assertEquals(View.VISIBLE, option.getVisibility());
        assertTrue(option.isSelected());
        assertFalse(engine.isSelected());
        // Clicking the Engine button again is what collapses the row and promotes the
        // selected engine name onto the top-level button.
        engine.performClick();
        assertEquals(View.GONE, option.getVisibility());
        assertTrue(engine.isSelected());
        assertTrue(engine.getText().toString().startsWith(option.getText().toString()));
    }

    @Test
    public void engineFiltersOpenInASecondRowAndAutoCollapseOnNonEngineFilters() {
        try (ActivityController<LauncherActivity> controller =
                     Robolectric.buildActivity(LauncherActivity.class).setup()) {
            LauncherActivity launcher = controller.get();
            TextView engine = launcher.findViewById(R.id.filter_chip_engine);
            TextView chipSys4 = launcher.findViewById(R.id.filter_chip_system4);
            TextView chipSys35 = launcher.findViewById(R.id.filter_chip_system35);
            TextView chipSys13 = launcher.findViewById(R.id.filter_chip_system13);
            View secondRow = launcher.findViewById(R.id.engine_subfilter_scroll);
            ListView listView = launcher.findViewById(R.id.list);

            assertEquals(View.GONE, secondRow.getVisibility());
            engine.performClick();
            assertEquals(View.VISIBLE, secondRow.getVisibility());
            assertEquals(launcher.findViewById(R.id.engine_subfilter_container), chipSys4.getParent());
            assertEquals(launcher.findViewById(R.id.engine_subfilter_container), chipSys35.getParent());
            assertEquals(launcher.findViewById(R.id.engine_subfilter_container), chipSys13.getParent());
            assertFalse(engine.isSelected());

            // Selecting an engine keeps the second row visible and highlights the selected chip.
            chipSys4.performClick();
            assertEquals(View.VISIBLE, secondRow.getVisibility());
            assertTrue(chipSys4.isSelected());
            assertFalse(chipSys35.isSelected());
            assertFalse(engine.isSelected());
            assertTrue(engine.getText().toString().startsWith(launcher.getString(R.string.launcher_filter_engine)));
            assertEquals(81, collectGameIds(listView.getAdapter()).size());

            // Another engine can be selected directly without reopening the row.
            chipSys35.performClick();
            assertEquals(View.VISIBLE, secondRow.getVisibility());
            assertFalse(chipSys4.isSelected());
            assertTrue(chipSys35.isSelected());
            assertFalse(engine.isSelected());
            assertEquals(53, collectGameIds(listView.getAdapter()).size());

            // Tapping Engine again collapses the row and promotes the selected engine name to the button.
            engine.performClick();
            assertEquals(View.GONE, secondRow.getVisibility());
            assertTrue(engine.isSelected());
            assertTrue(engine.getText().toString().startsWith(chipSys35.getText().toString()));

            // Selecting All, Favorites, or Installed auto-collapses the expanded 2nd row.
            TextView all = launcher.findViewById(R.id.filter_chip_all);
            TextView favorites = launcher.findViewById(R.id.filter_chip_favorites);
            TextView installed = launcher.findViewById(R.id.filter_chip_installed);

            for (TextView nonEngineChip : new TextView[]{all, favorites, installed}) {
                engine.performClick();
                assertEquals(View.VISIBLE, secondRow.getVisibility());
                nonEngineChip.performClick();
                assertEquals(View.GONE, secondRow.getVisibility());
                assertEquals(View.GONE, chipSys4.getVisibility());
                assertEquals(View.GONE, chipSys35.getVisibility());
                assertEquals(View.GONE, chipSys13.getVisibility());
                assertTrue(nonEngineChip.isSelected());
                assertFalse(engine.isSelected());
                assertTrue(engine.getText().toString().startsWith(launcher.getString(R.string.launcher_filter_engine)));
            }
        }
    }

    private static List<String> collectGameIds(ListAdapter adapter) {
        List<String> ids = new ArrayList<>();
        for (int i = 0; i < adapter.getCount(); i++) {
            Object item = adapter.getItem(i);
            if (item instanceof GameSelectEntry) {
                ids.add(((GameSelectEntry) item).getDescriptor().getId());
            }
        }
        return ids;
    }
}
