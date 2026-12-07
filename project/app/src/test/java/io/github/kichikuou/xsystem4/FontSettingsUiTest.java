package io.github.kichikuou.xsystem4;

import android.content.Context;
import android.content.Intent;
import android.view.LayoutInflater;
import android.view.View;
import android.widget.TextView;

import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.annotation.Config;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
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
}
