package io.github.kichikuou.xsystem4;

import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.view.View;
import android.widget.ListView;

import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.Shadows;
import org.robolectric.annotation.Config;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
public class GameFontSettingsTest {
    @Rule
    public final TemporaryFolder tmp = new TemporaryFolder();

    private static void write(File file, String content) throws Exception {
        File parent = file.getParentFile();
        if (parent != null && !parent.exists()) {
            assertTrue(parent.mkdirs());
        }
        Files.write(file.toPath(), content.getBytes(StandardCharsets.UTF_8));
    }

    @Test
    public void acceptsOnlySupportedFontFiles() {
        assertTrue(GameFontSettings.INSTANCE.isSupportedFontName("font.ttf"));
        assertTrue(GameFontSettings.INSTANCE.isSupportedFontName("FONT.OTF"));
        assertTrue(GameFontSettings.INSTANCE.isSupportedFontName("collection.ttc"));
        assertTrue(GameFontSettings.INSTANCE.isSupportedFontName("collection.otc"));
        assertFalse(GameFontSettings.INSTANCE.isSupportedFontName("font.woff"));
        assertFalse(GameFontSettings.INSTANCE.isSupportedFontName("font.zip"));
        assertFalse(GameFontSettings.INSTANCE.isSupportedFontName("font"));
        assertFalse(GameFontSettings.INSTANCE.isSupportedFontName(".ttf"));
        assertFalse(GameFontSettings.INSTANCE.isSupportedFontName(null));
    }

    @Test
    public void sanitizesImportedNamesAgainstPathTraversal() {
        assertEquals("font.ttf", GameFontSettings.INSTANCE.sanitizeFontFileName("font.ttf"));
        assertEquals("font.otf", GameFontSettings.INSTANCE.sanitizeFontFileName("dir/font.otf"));
        assertEquals("font.ttf", GameFontSettings.INSTANCE.sanitizeFontFileName("C:\\fonts\\font.ttf"));
        assertEquals("Font (1).ttf", GameFontSettings.INSTANCE.sanitizeFontFileName("Font (1).ttf"));
        assertEquals("escape.ttf", GameFontSettings.INSTANCE.sanitizeFontFileName("../escape.ttf"));
        assertNull(GameFontSettings.INSTANCE.sanitizeFontFileName("font.txt"));
        assertNull(GameFontSettings.INSTANCE.sanitizeFontFileName(".hidden.ttf"));
        assertNull(GameFontSettings.INSTANCE.sanitizeFontFileName("   "));
        assertNull(GameFontSettings.INSTANCE.sanitizeFontFileName(null));
    }

    @Test
    public void storesSelectionPerGameDirectory() {
        Context context = RuntimeEnvironment.getApplication();
        GameFontSettings.INSTANCE.setSelectedFont(context, "GameA", "A.ttf");
        GameFontSettings.INSTANCE.setSelectedFont(context, "GameB", "B.otf");

        assertEquals("A.ttf", GameFontSettings.INSTANCE.getSelectedFontName(context, "GameA"));
        assertEquals("B.otf", GameFontSettings.INSTANCE.getSelectedFontName(context, "GameB"));
        assertNull(GameFontSettings.INSTANCE.getSelectedFontName(context, "GameC"));

        GameFontSettings.INSTANCE.setSelectedFont(context, "GameA", null);
        assertNull(GameFontSettings.INSTANCE.getSelectedFontName(context, "GameA"));

        // Unsupported stored values are ignored rather than crashing the launcher.
        GameFontSettings.INSTANCE.setSelectedFont(context, "GameA", "A.ttf");
        GameFontSettings.INSTANCE.setSelectedFont(context, "GameA", "bad.txt");
        assertNull(GameFontSettings.INSTANCE.getSelectedFontName(context, "GameA"));
    }

    @Test
    public void libraryLivesNextToGamesAndSaves() {
        Context context = RuntimeEnvironment.getApplication();
        File root = GameFontSettings.INSTANCE.fontsRoot(context);
        assertNotNull(root);
        assertTrue(root.isDirectory());
        assertEquals(GameFontSettings.FONTS_DIR_NAME, root.getName());
        assertEquals(context.getFilesDir(), root.getParentFile());
    }

    @Test
    public void importsFontsAndDeduplicatesIdenticalFiles() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        File source = tmp.newFile("My Font.ttf");
        write(source, "fake-font-data");

        File first = GameFontSettings.INSTANCE.importFont(context, Uri.fromFile(source));
        assertEquals("My Font.ttf", first.getName());
        assertTrue(first.isFile());
        assertEquals(GameFontSettings.INSTANCE.fontsRoot(context), first.getParentFile());

        // Importing the same document again reuses the library file.
        File second = GameFontSettings.INSTANCE.importFont(context, Uri.fromFile(source));
        assertEquals(first.getAbsolutePath(), second.getAbsolutePath());
        assertEquals(1, GameFontSettings.INSTANCE.listFonts(context).size());

        // A different file with the same name and exact same length is NOT deduplicated.
        File sameLenDir = tmp.newFolder("sameLen");
        File sameLen = new File(sameLenDir, "My Font.ttf");
        write(sameLen, "FAKE-FONT-DATA");
        assertEquals(source.length(), sameLen.length());
        File sameLenImported = GameFontSettings.INSTANCE.importFont(context, Uri.fromFile(sameLen));
        assertEquals("My Font (1).ttf", sameLenImported.getName());
        assertEquals("FAKE-FONT-DATA", new String(Files.readAllBytes(sameLenImported.toPath()), StandardCharsets.UTF_8));
        assertEquals("fake-font-data", new String(Files.readAllBytes(first.toPath()), StandardCharsets.UTF_8));
        assertEquals(2, GameFontSettings.INSTANCE.listFonts(context).size());

        // A different file with the same name and different length is also stored under a new name.
        File otherDir = tmp.newFolder("other");
        File other = new File(otherDir, "My Font.ttf");
        write(other, "different-font-data-longer");
        File renamed = GameFontSettings.INSTANCE.importFont(context, Uri.fromFile(other));
        assertEquals("My Font (2).ttf", renamed.getName());
        assertEquals(3, GameFontSettings.INSTANCE.listFonts(context).size());
    }

    @Test
    public void runningFontMarkerTracksDefaultAndCustomPaths() {
        assertEquals("default", GameFontSettings.INSTANCE.runningMarkerValue(null));
        assertEquals("default", GameFontSettings.INSTANCE.runningMarkerValue("   "));
        assertEquals("/fonts/a.ttf", GameFontSettings.INSTANCE.runningMarkerValue("/fonts/a.ttf"));
    }

    @Test(expected = IllegalArgumentException.class)
    public void rejectsUnsupportedImport() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        File source = tmp.newFile("notes.txt");
        write(source, "not a font");
        GameFontSettings.INSTANCE.importFont(context, Uri.fromFile(source));
    }

    @Test
    public void deletesOnlyLibraryFonts() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        File libraryFont = new File(GameFontSettings.INSTANCE.fontsRoot(context), "Lib.ttf");
        write(libraryFont, "data");
        File outside = tmp.newFile("Outside.ttf");
        write(outside, "data");

        GameFontSettings.INSTANCE.setSelectedFont(context, "GameA", "Lib.ttf");
        assertTrue(GameFontSettings.INSTANCE.deleteFont(context, libraryFont));
        assertFalse(libraryFont.exists());
        assertFalse(GameFontSettings.INSTANCE.deleteFont(context, outside));
        assertTrue(outside.exists());
    }

    @Test
    public void buildsEngineFontArguments() {
        List<String> sys4 = new ArrayList<>(
                Arrays.asList("--save-folder", "/saves", "--save-format=rsm"));
        XSystem4Activity.appendGameFontArgs(sys4, "/fonts/a.ttf", false);
        sys4.add("/game");
        assertArrayEquals(
                new String[]{"--save-folder", "/saves", "--save-format=rsm",
                        "--font-gothic", "/fonts/a.ttf", "--font-mincho", "/fonts/a.ttf", "/game"},
                sys4.toArray()
        );

        List<String> sys35 = new ArrayList<>(Arrays.asList("-gamedir", "/game", "-savedir", "/saves"));
        XSystem4Activity.appendGameFontArgs(sys35, "/fonts/a.otf", true);
        assertArrayEquals(
                new String[]{"-gamedir", "/game", "-savedir", "/saves",
                        "-ttfont_gothic", "/fonts/a.otf", "-ttfont_mincho", "/fonts/a.otf"},
                sys35.toArray()
        );

        List<String> unchanged = new ArrayList<>(Arrays.asList("-gamedir", "/game"));
        XSystem4Activity.appendGameFontArgs(unchanged, null, false);
        XSystem4Activity.appendGameFontArgs(unchanged, "", false);
        assertArrayEquals(new String[]{"-gamedir", "/game"}, unchanged.toArray());
    }

    @Test
    public void passesSelectedFontToTheGameActivity() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        File gameDir = tmp.newFolder("FontGame");
        write(new File(gameDir, "System40.ini"), "GameName = \"Font Test\"\nCodeName = \"Test.ain\"\n");
        write(new File(gameDir, "Test.ain"), "x");
        File font = new File(GameFontSettings.INSTANCE.fontsRoot(context), "Chosen.ttf");
        write(font, "font");
        GameFontSettings.INSTANCE.setSelectedFont(context, "FontGame", "Chosen.ttf");

        Item item = Item.Companion.fromDirectory(gameDir, tmp.getRoot(), context);
        GameHubActivity activity = Robolectric.buildActivity(GameHubActivity.class).create().get();
        GameCatalog.INSTANCE.launchGameItem(activity, item);
        Intent launched = Shadows.shadowOf(activity).getNextStartedActivity();
        assertNotNull(launched);
        assertEquals(font.getAbsolutePath(), launched.getStringExtra(XSystem4Activity.EXTRA_GAME_FONT));
    }

    @Test
    public void passesDefaultFontAsEmptyExtra() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        File gameDir = tmp.newFolder("DefaultFontGame");
        write(new File(gameDir, "System40.ini"), "GameName = \"Font Test\"\nCodeName = \"Test.ain\"\n");
        write(new File(gameDir, "Test.ain"), "x");

        Item item = Item.Companion.fromDirectory(gameDir, tmp.getRoot(), context);
        GameHubActivity activity = Robolectric.buildActivity(GameHubActivity.class).create().get();
        GameCatalog.INSTANCE.launchGameItem(activity, item);
        Intent launched = Shadows.shadowOf(activity).getNextStartedActivity();
        assertNotNull(launched);
        assertTrue(launched.hasExtra(XSystem4Activity.EXTRA_GAME_FONT));
        assertEquals("", launched.getStringExtra(XSystem4Activity.EXTRA_GAME_FONT));
    }

    @Test
    public void fontScreenListsLibraryAndAppliesSelection() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        File font = new File(GameFontSettings.INSTANCE.fontsRoot(context), "Ui.ttf");
        write(font, "data");
        GameFontSettings.INSTANCE.setSelectedFont(context, "FontUiGame", null);

        Intent intent = new Intent(context, FontSettingsActivity.class);
        intent.putExtra(FontSettingsActivity.EXTRA_GAME_KEY, "FontUiGame");
        intent.putExtra(FontSettingsActivity.EXTRA_GAME_TITLE, "Font UI Test");
        FontSettingsActivity activity = Robolectric
                .buildActivity(FontSettingsActivity.class, intent).create().resume().get();
        ListView list = activity.findViewById(R.id.font_file_list);
        assertNotNull(list);
        long deadline = System.nanoTime() + java.util.concurrent.TimeUnit.SECONDS.toNanos(5);
        while (list.getAdapter().getCount() < 3 && System.nanoTime() < deadline) {
            Shadows.shadowOf(android.os.Looper.getMainLooper()).idle();
            Thread.yield();
        }
        // Header card + system default entry + the imported font.
        assertEquals(3, list.getAdapter().getCount());

        View fontRow = list.getAdapter().getView(2, null, list);
        list.performItemClick(fontRow, 2, list.getAdapter().getItemId(2));
        assertEquals("Ui.ttf", GameFontSettings.INSTANCE.getSelectedFontName(context, "FontUiGame"));

        View defaultRow = list.getAdapter().getView(1, null, list);
        list.performItemClick(defaultRow, 1, list.getAdapter().getItemId(1));
        assertNull(GameFontSettings.INSTANCE.getSelectedFontName(context, "FontUiGame"));
    }
}
