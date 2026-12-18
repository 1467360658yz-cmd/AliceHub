package io.github.kichikuou.xsystem4;

import android.content.Context;
import android.content.Intent;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.widget.ListView;
import android.widget.TextView;

import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.ConscryptMode;

import java.io.File;
import java.nio.file.Files;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
@ConscryptMode(ConscryptMode.Mode.OFF)
public class FontSettingsUiTest {
    @Rule
    public final TemporaryFolder tmp = new TemporaryFolder();

    @Test
    public void fontStatusFallsBackToNoneWithoutNativeLibrary() {
        // Robolectric does not load libxsystem4/libxsystem35, so the JNI lookup fails and
        // the bridge must report "no custom font" instead of crashing the game activity.
        assertEquals(FontStatusBridge.STATUS_NONE, FontStatusBridge.INSTANCE.query());
    }

    @Test
    public void headerExplainsLongPressMenu() {
        Context context = RuntimeEnvironment.getApplication();
        Intent intent = new Intent(context, FontSettingsActivity.class);
        intent.putExtra(FontSettingsActivity.EXTRA_GAME_KEY, "FontHintGame");
        FontSettingsActivity activity = Robolectric
                .buildActivity(FontSettingsActivity.class, intent).create().resume().get();

        View header = LayoutInflater.from(activity)
                .inflate(R.layout.font_settings_header, null, false);
        TextView hint = header.findViewById(R.id.font_settings_hint);
        assertNotNull(hint);
        String text = hint.getText().toString();
        assertTrue(text.length() > 0);
        assertTrue(text.equals(activity.getString(R.string.font_settings_hint)));
    }

    @Test
    public void headerUsesTheGameAccentColorLikeTheSaveManager() {
        Context context = RuntimeEnvironment.getApplication();
        Intent intent = new Intent(context, FontSettingsActivity.class);
        intent.putExtra(FontSettingsActivity.EXTRA_GAME_ID, GameCatalog.ID_RANCE10);
        intent.putExtra(FontSettingsActivity.EXTRA_GAME_KEY, "Rance10");
        FontSettingsActivity activity = Robolectric
                .buildActivity(FontSettingsActivity.class, intent).create().resume().get();

        int expected = GameCatalog.INSTANCE
                .descriptorFor(context, GameCatalog.ID_RANCE10, null)
                .getAccentColor();
        assertEquals(expected, (int) activity.activeGameAccentColor());
    }

    @Test
    public void headerOmitsEmptyDirectoryPlaceholder() {
        Context context = RuntimeEnvironment.getApplication();
        Intent intent = new Intent(context, FontSettingsActivity.class);
        intent.putExtra(FontSettingsActivity.EXTRA_GAME_KEY, "EmptyFontGame");
        FontSettingsActivity activity = Robolectric
                .buildActivity(FontSettingsActivity.class, intent).create().resume().get();

        ViewGroup header = (ViewGroup) LayoutInflater.from(activity)
                .inflate(R.layout.font_settings_header, null, false);
        assertEquals(1, header.getChildCount());
        assertEquals(R.id.font_header_card, header.getChildAt(0).getId());
        ListView listView = activity.findViewById(R.id.font_file_list);
        assertNotNull(listView);
        assertEquals(1, listView.getHeaderViewsCount());
    }

    @Test
    public void fontScaleIsStoredPerGame() {
        Context context = RuntimeEnvironment.getApplication();
        GameModifierBridge bridge = GameModifierBridge.INSTANCE;
        try {
            bridge.setFontScalePercent(context, "FontScaleGame", 115);
            assertEquals(115, bridge.getFontScalePercent(context, "FontScaleGame"));
            assertEquals(
                    GameModifierBridge.DEFAULT_FONT_SCALE_PCT,
                    bridge.getFontScalePercent(context, "OtherGame")
            );
            // Out-of-range values are clamped to the engine-supported range.
            bridge.setFontScalePercent(context, "FontScaleGame", 500);
            assertEquals(GameModifierBridge.MAX_FONT_SCALE_PCT,
                    bridge.getFontScalePercent(context, "FontScaleGame"));
        } finally {
            bridge.setFontScalePercent(context, "FontScaleGame",
                    GameModifierBridge.DEFAULT_FONT_SCALE_PCT);
        }
    }

    @Test
    public void letterSpacingIsStoredPerGameAndClamped() {
        Context context = RuntimeEnvironment.getApplication();
        GameModifierBridge bridge = GameModifierBridge.INSTANCE;
        try {
            assertEquals(GameModifierBridge.DEFAULT_LETTER_SPACING_PCT,
                    bridge.getLetterSpacingPercent(context, "SpacingGame"));
            bridge.setLetterSpacingPercent(context, "SpacingGame", 130);
            assertEquals(130, bridge.getLetterSpacingPercent(context, "SpacingGame"));
            assertEquals(GameModifierBridge.DEFAULT_LETTER_SPACING_PCT,
                    bridge.getLetterSpacingPercent(context, "OtherGame"));
            // Out-of-range values are clamped to the supported range.
            bridge.setLetterSpacingPercent(context, "SpacingGame", 999);
            assertEquals(GameModifierBridge.MAX_LETTER_SPACING_PCT,
                    bridge.getLetterSpacingPercent(context, "SpacingGame"));
            bridge.setLetterSpacingPercent(context, "SpacingGame", 1);
            assertEquals(GameModifierBridge.MIN_LETTER_SPACING_PCT,
                    bridge.getLetterSpacingPercent(context, "SpacingGame"));
        } finally {
            bridge.setLetterSpacingPercent(context, "SpacingGame",
                    GameModifierBridge.DEFAULT_LETTER_SPACING_PCT);
        }
    }

    @Test
    public void headerHasSeparateFontSizeAndLetterSpacingEntries() {
        Context context = RuntimeEnvironment.getApplication();
        Intent intent = new Intent(context, FontSettingsActivity.class);
        intent.putExtra(FontSettingsActivity.EXTRA_GAME_KEY, "EntryGame");
        FontSettingsActivity activity = Robolectric
                .buildActivity(FontSettingsActivity.class, intent).create().resume().get();
        View header = LayoutInflater.from(activity)
                .inflate(R.layout.font_settings_header, null, false);
        assertNotNull(header.findViewById(R.id.btn_font_size));
        assertNotNull(header.findViewById(R.id.btn_font_spacing));
        assertNotNull(header.findViewById(R.id.btn_font_line_spacing));
        assertNotNull(header.findViewById(R.id.switch_overflow_guard));
    }

    @Test
    public void adjustmentsFollowTheFontContentMd5NotItsFileName() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        FontAdjustments adjustments = FontAdjustments.INSTANCE;
        File root = GameFontSettings.INSTANCE.fontsRoot(context);
        File first = new File(root, "AdjustMd5A.ttf");
        File second = new File(root, "AdjustMd5B.ttf");
        try {
            Files.write(first.toPath(), new byte[]{1, 2, 3});
            GameFontSettings.INSTANCE.setSelectedFont(context, "AdjustMd5Game", first.getName());
            String id = adjustments.fontId(context, "AdjustMd5Game");
            assertEquals(adjustments.md5(first), id);

            adjustments.setFontSizePercent(context, "AdjustMd5Game", 130);
            adjustments.setLetterSpacingPercent(context, "AdjustMd5Game", 120);
            adjustments.setLineSpacingPercent(context, "AdjustMd5Game", 135);
            adjustments.setOverflowGuard(context, "AdjustMd5Game", false);
            assertEquals(130, adjustments.effectiveFontSizePercent(context, "AdjustMd5Game"));
            assertEquals(120, adjustments.effectiveLetterSpacingPercent(context, "AdjustMd5Game"));
            assertEquals(135, adjustments.effectiveLineSpacingPercent(context, "AdjustMd5Game"));
            assertFalse(adjustments.effectiveOverflowGuard(context, "AdjustMd5Game"));
            assertEquals(GameModifierBridge.DEFAULT_FONT_SCALE_PCT,
                    adjustments.effectiveFontSizePercent(context, "AdjustMd5OtherGame"));
            assertEquals(FontAdjustments.DEFAULT_LINE_SPACING_PCT,
                    adjustments.effectiveLineSpacingPercent(context, "AdjustMd5OtherGame"));

            // Atomic cross-process JSON file is persisted in filesDir.
            File jsonFile = new File(context.getFilesDir(), FontAdjustments.FILE_NAME);
            assertTrue(jsonFile.isFile());
            // Explicit path lookup works without reading SharedPreferences (used by `:game`).
            assertEquals(id, adjustments.fontIdForPath(first.getAbsolutePath()));
            assertEquals(130, adjustments.effectiveFontSizePercentForPath(
                    context, "AdjustMd5Game", first.getAbsolutePath()));
            assertEquals(135, adjustments.effectiveLineSpacingPercentForPath(
                    context, "AdjustMd5Game", first.getAbsolutePath()));

            // Same content under another file name shares the settings (identity is the MD5).
            Files.write(second.toPath(), new byte[]{1, 2, 3});
            GameFontSettings.INSTANCE.setSelectedFont(context, "AdjustMd5Game", second.getName());
            assertEquals(id, adjustments.fontId(context, "AdjustMd5Game"));
            assertEquals(130, adjustments.effectiveFontSizePercent(context, "AdjustMd5Game"));
            assertEquals(135, adjustments.effectiveLineSpacingPercent(context, "AdjustMd5Game"));

            // Different content with the same file name gets a fresh identity and default settings.
            Files.write(second.toPath(), new byte[]{9, 8, 7, 6});
            assertFalse(id.equals(adjustments.fontId(context, "AdjustMd5Game")));
            assertEquals(GameModifierBridge.DEFAULT_FONT_SCALE_PCT,
                    adjustments.effectiveFontSizePercent(context, "AdjustMd5Game"));
            assertEquals(GameModifierBridge.DEFAULT_LETTER_SPACING_PCT,
                    adjustments.effectiveLetterSpacingPercent(context, "AdjustMd5Game"));
            assertEquals(FontAdjustments.DEFAULT_LINE_SPACING_PCT,
                    adjustments.effectiveLineSpacingPercent(context, "AdjustMd5Game"));

            // Switching back to the original content restores its settings; reset clears them.
            Files.write(second.toPath(), new byte[]{1, 2, 3});
            GameFontSettings.INSTANCE.setSelectedFont(context, "AdjustMd5Game", second.getName());
            assertEquals(130, adjustments.effectiveFontSizePercent(context, "AdjustMd5Game"));
            // Legacy per-game values (older builds, in-game modifier dialog) must be cleared too.
            GameModifierBridge.INSTANCE.setFontScalePercent(context, "AdjustMd5Game", 150);
            GameModifierBridge.INSTANCE.setLetterSpacingPercent(context, "AdjustMd5Game", 140);
            adjustments.reset(context, "AdjustMd5Game");
            assertEquals(GameModifierBridge.DEFAULT_FONT_SCALE_PCT,
                    adjustments.effectiveFontSizePercent(context, "AdjustMd5Game"));
            assertEquals(GameModifierBridge.DEFAULT_LETTER_SPACING_PCT,
                    adjustments.effectiveLetterSpacingPercent(context, "AdjustMd5Game"));
            assertEquals(FontAdjustments.DEFAULT_LINE_SPACING_PCT,
                    adjustments.effectiveLineSpacingPercent(context, "AdjustMd5Game"));
            assertTrue(adjustments.effectiveOverflowGuard(context, "AdjustMd5Game"));
            // The same content under another file name shares the identity, so it is reset too.
            GameFontSettings.INSTANCE.setSelectedFont(context, "AdjustMd5Game", first.getName());
            assertEquals(GameModifierBridge.DEFAULT_FONT_SCALE_PCT,
                    adjustments.effectiveFontSizePercent(context, "AdjustMd5Game"));
        } finally {
            GameFontSettings.INSTANCE.setSelectedFont(context, "AdjustMd5Game", null);
            adjustments.reset(context, "AdjustMd5Game");
            first.delete();
            second.delete();
        }
    }

    @Test
    public void lineSpacingAndClearFieldSemanticsAreClampedAndAtomic() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        FontAdjustments adjustments = FontAdjustments.INSTANCE;
        String game = "LineSpacingGame";
        try {
            assertEquals(FontAdjustments.DEFAULT_LINE_SPACING_PCT,
                    adjustments.effectiveLineSpacingPercent(context, game));
            assertNull(adjustments.getValues(context, game).getLineSpacingPercent());

            // Out-of-range values are clamped on write and read.
            adjustments.setLineSpacingPercent(context, game, 999);
            assertEquals(FontAdjustments.MAX_LINE_SPACING_PCT,
                    adjustments.effectiveLineSpacingPercent(context, game));
            adjustments.setLineSpacingPercent(context, game, 1);
            assertEquals(FontAdjustments.MIN_LINE_SPACING_PCT,
                    adjustments.effectiveLineSpacingPercent(context, game));

            // Clearing individual fields removes the override (null) rather than persisting 100.
            adjustments.setFontSizePercent(context, game, 125);
            adjustments.setLetterSpacingPercent(context, game, 115);
            adjustments.setLineSpacingPercent(context, game, 140);
            adjustments.clearLineSpacingPercent(context, game);
            assertNull(adjustments.getValues(context, game).getLineSpacingPercent());
            assertEquals(FontAdjustments.DEFAULT_LINE_SPACING_PCT,
                    adjustments.effectiveLineSpacingPercent(context, game));
            assertEquals(Integer.valueOf(125), adjustments.getValues(context, game).getFontSizePercent());
            assertEquals(Integer.valueOf(115), adjustments.getValues(context, game).getLetterSpacingPercent());

            adjustments.clearFontSizePercent(context, game);
            assertNull(adjustments.getValues(context, game).getFontSizePercent());
            assertEquals(GameModifierBridge.DEFAULT_FONT_SCALE_PCT,
                    adjustments.effectiveFontSizePercent(context, game));

            adjustments.clearLetterSpacingPercent(context, game);
            assertNull(adjustments.getValues(context, game).getLetterSpacingPercent());
            assertEquals(GameModifierBridge.DEFAULT_LETTER_SPACING_PCT,
                    adjustments.effectiveLetterSpacingPercent(context, game));

            // Persisted JSON file stays valid JSON after all atomic updates.
            File jsonFile = new File(context.getFilesDir(), FontAdjustments.FILE_NAME);
            assertTrue(jsonFile.isFile());
            String raw = new String(Files.readAllBytes(jsonFile.toPath()), "UTF-8");
            assertNotNull(new org.json.JSONObject(raw));
        } finally {
            adjustments.reset(context, game);
        }
    }

    @Test
    public void persistedMd5CacheSurvivesMemoryClearInvalidatesOnEditAndPassesFontIdExtra() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        FontAdjustments adjustments = FontAdjustments.INSTANCE;
        File root = GameFontSettings.INSTANCE.fontsRoot(context);
        File font = new File(root, "PersistedMd5CacheTest.ttf");
        File cacheFile = new File(context.getFilesDir(), FontAdjustments.MD5_CACHE_FILE_NAME);
        File gameDir = tmp.newFolder("Md5ExtraGame");
        try {
            Files.write(font.toPath(), new byte[]{10, 20, 30, 40, 50});
            if (cacheFile.exists()) {
                assertTrue(cacheFile.delete());
            }
            adjustments.clearMemoryMd5CacheForTest$app_debug();

            // Uncached font returns null from non-hashing peek and is omitted from launch intent.
            assertNull(adjustments.peekCachedMd5(context, font));
            assertEquals(FontAdjustments.DEFAULT_FONT_ID, adjustments.peekCachedFontIdForPath(context, null));

            // Computing md5(context, file) persists to font_md5_cache.json and survives memory clear.
            String hash = adjustments.md5(context, font);
            assertNotNull(hash);
            assertEquals(32, hash.length());
            assertTrue(cacheFile.isFile());

            adjustments.clearMemoryMd5CacheForTest$app_debug();
            assertEquals(hash, adjustments.peekCachedMd5(context, font));
            assertEquals(hash, adjustments.peekCachedFontIdForPath(context, font.getAbsolutePath()));

            // Launching a game whose font MD5 is cached passes EXTRA_GAME_FONT_ID without re-hashing.
            Files.write(new File(gameDir, "System40.ini").toPath(),
                    "GameName = \"MD5 Test\"\nCodeName = \"Test.ain\"\n".getBytes("UTF-8"));
            Files.write(new File(gameDir, "Test.ain").toPath(), new byte[]{1});
            GameFontSettings.INSTANCE.setSelectedFont(context, "Md5ExtraGame", font.getName());
            Item item = Item.Companion.fromDirectory(gameDir, tmp.getRoot(), context);
            android.app.Activity host = Robolectric.buildActivity(android.app.Activity.class).create().get();
            GameCatalog.INSTANCE.launchGameItem(host, item);
            Intent launched = org.robolectric.Shadows.shadowOf(host).getNextStartedActivity();
            assertNotNull(launched);
            assertEquals(font.getAbsolutePath(), launched.getStringExtra(XSystem4Activity.EXTRA_GAME_FONT));
            assertEquals(hash, launched.getStringExtra(XSystem4Activity.EXTRA_GAME_FONT_ID));

            // Changing file content/length invalidates both memory and disk cache entries.
            Files.write(font.toPath(), new byte[]{1, 2, 3, 4, 5, 6, 7});
            assertNull(adjustments.peekCachedMd5(context, font));
            String updatedHash = adjustments.md5(context, font);
            assertNotNull(updatedHash);
            assertFalse(hash.equals(updatedHash));
            adjustments.clearMemoryMd5CacheForTest$app_debug();
            assertEquals(updatedHash, adjustments.peekCachedMd5(context, font));
        } finally {
            GameFontSettings.INSTANCE.setSelectedFont(context, "Md5ExtraGame", null);
            font.delete();
        }
    }

    @Test
    public void resetForFontIdClearsLegacyOverridesInSingleAtomicWrite() {
        Context context = RuntimeEnvironment.getApplication();
        FontAdjustments adjustments = FontAdjustments.INSTANCE;
        GameModifierBridge bridge = GameModifierBridge.INSTANCE;
        String game = "AtomicResetFontGame";
        try {
            adjustments.setFontSizePercentForFontId(context, game, FontAdjustments.DEFAULT_FONT_ID, 120);
            adjustments.setLetterSpacingPercentForFontId(context, game, FontAdjustments.DEFAULT_FONT_ID, 115);
            adjustments.setLineSpacingPercentForFontId(context, game, FontAdjustments.DEFAULT_FONT_ID, 130);
            adjustments.setOverflowGuardForFontId(context, game, FontAdjustments.DEFAULT_FONT_ID, false);
            bridge.setFontScalePercent(context, game, 140);
            bridge.setLetterSpacingPercent(context, game, 125);

            int seqBeforeReset = bridge.getConfigSeq(context);
            adjustments.resetForFontId(context, game, FontAdjustments.DEFAULT_FONT_ID);
            int seqAfterReset = bridge.getConfigSeq(context);

            // Both legacy per-game overrides are cleared in a single modifier_config.json write (seq + 1).
            assertEquals(seqBeforeReset + 1, seqAfterReset);
            assertEquals(GameModifierBridge.DEFAULT_FONT_SCALE_PCT,
                    adjustments.effectiveFontSizePercentForFontId(context, game, FontAdjustments.DEFAULT_FONT_ID));
            assertEquals(GameModifierBridge.DEFAULT_LETTER_SPACING_PCT,
                    adjustments.effectiveLetterSpacingPercentForFontId(context, game, FontAdjustments.DEFAULT_FONT_ID));
            assertEquals(FontAdjustments.DEFAULT_LINE_SPACING_PCT,
                    adjustments.effectiveLineSpacingPercentForFontId(context, game, FontAdjustments.DEFAULT_FONT_ID));
            assertTrue(adjustments.effectiveOverflowGuardForFontId(context, game, FontAdjustments.DEFAULT_FONT_ID));

            // A second reset when already clean performs zero modifier_config.json writes.
            adjustments.resetForFontId(context, game, FontAdjustments.DEFAULT_FONT_ID);
            assertEquals(seqAfterReset, bridge.getConfigSeq(context));
        } finally {
            adjustments.resetForFontId(context, game, FontAdjustments.DEFAULT_FONT_ID);
        }
    }

    @Test
    public void liveSyncedAdjustmentStringsDoNotClaimRestartRequired() {
        Context context = RuntimeEnvironment.getApplication();
        String saved = context.getString(R.string.font_settings_saved_restart);
        String size = context.getString(R.string.font_setting_size_applied, 115);
        String spacing = context.getString(R.string.font_setting_spacing_applied, 110);
        String lineSpacing = context.getString(R.string.font_setting_line_spacing_applied, 120);
        for (String msg : new String[]{saved, size, spacing, lineSpacing}) {
            String lower = msg.toLowerCase(java.util.Locale.ROOT);
            assertFalse("Live-synced font adjustment toast should not ask to restart: " + msg,
                    lower.contains("restart") || msg.contains("重启") || msg.contains("再起動"));
        }
        // Font face swap still keeps the restart hint when the game is running.
        String fontFileHint = context.getString(R.string.font_settings_restart_hint);
        assertTrue(fontFileHint.length() > 0);
    }
}
