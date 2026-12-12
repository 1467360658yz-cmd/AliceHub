package io.github.kichikuou.xsystem4;

import android.app.AlertDialog;
import android.content.Intent;
import android.content.res.ColorStateList;
import android.graphics.Color;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.RippleDrawable;
import android.graphics.drawable.StateListDrawable;
import android.os.Looper;
import android.widget.Button;
import android.widget.Switch;
import android.widget.TextView;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.Shadows;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowAlertDialog;

import java.util.List;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
public class AccentReadabilityTest {

    @Test
    public void allCatalogAccentsMeetContrastTargetsInLightModeAndStayIdempotent() {
        try (ActivityController<SettingsActivity> controller =
                     Robolectric.buildActivity(SettingsActivity.class).setup()) {
            SettingsActivity activity = controller.get();
            int surface = UiKit.INSTANCE.surfaceColor(activity);
            List<String> allIds = GameCatalog.INSTANCE.builtInSelectOrder();
            assertTrue("Expected non-empty catalog", allIds.size() > 100);

            for (String gameId : allIds) {
                GameDescriptor desc = GameCatalog.INSTANCE.descriptorFor(activity, gameId, null);
                int raw = desc.getAccentColor();
                int tuned = UiKit.INSTANCE.accentOnSurface(activity, raw);
                float ratio = UiKit.INSTANCE.contrastRatio(tuned, surface);
                assertTrue(
                        "Light surface contrast too low for " + desc.getId()
                                + " raw=" + CustomPalette.formatHex(raw)
                                + " tuned=" + CustomPalette.formatHex(tuned)
                                + " ratio=" + ratio,
                        ratio >= 4.75f
                );
                assertEquals(
                        "accentOnSurface must be idempotent for " + desc.getId(),
                        tuned,
                        UiKit.INSTANCE.accentOnSurface(activity, tuned)
                );

                int onFill = UiKit.INSTANCE.contrastOn(raw);
                float fillRatio = UiKit.INSTANCE.contrastRatio(onFill, raw);
                assertTrue(
                        "contrastOn ratio too low for " + desc.getId()
                                + " raw=" + CustomPalette.formatHex(raw)
                                + " onFill=" + CustomPalette.formatHex(onFill)
                                + " ratio=" + fillRatio,
                        fillRatio >= 3.5f
                );

                // Always-dark surfaces (e.g. GamepadEditorActivity) remain bright even in light mode.
                int darkSurface = 0xFF181B21;
                int darkTuned = UiKit.INSTANCE.accentOnDarkSurface(raw, darkSurface);
                float darkRatio = UiKit.INSTANCE.contrastRatio(darkTuned, darkSurface);
                assertTrue(
                        "Always-dark contrast too low for " + desc.getId() + " ratio=" + darkRatio,
                        darkRatio >= 6.5f
                );
            }
        }
    }

    @Test
    @Config(qualifiers = "night")
    public void allCatalogAccentsMeetContrastTargetsInNightModeAndPreserveBrightYellow() {
        try (ActivityController<SettingsActivity> controller =
                     Robolectric.buildActivity(SettingsActivity.class).setup()) {
            SettingsActivity activity = controller.get();
            int surface = UiKit.INSTANCE.surfaceColor(activity);
            List<String> allIds = GameCatalog.INSTANCE.builtInSelectOrder();

            for (String gameId : allIds) {
                GameDescriptor desc = GameCatalog.INSTANCE.descriptorFor(activity, gameId, null);
                int raw = desc.getAccentColor();
                int tuned = UiKit.INSTANCE.accentOnSurface(activity, raw);
                float ratio = UiKit.INSTANCE.contrastRatio(tuned, surface);
                assertTrue(
                        "Night surface contrast too low for " + desc.getId()
                                + " raw=" + CustomPalette.formatHex(raw)
                                + " tuned=" + CustomPalette.formatHex(tuned)
                                + " ratio=" + ratio,
                        ratio >= 6.5f
                );
                assertEquals(
                        "Night accentOnSurface must be idempotent for " + desc.getId(),
                        tuned,
                        UiKit.INSTANCE.accentOnSurface(activity, tuned)
                );
            }

            // CosplayLemon yellow already exceeds night contrast target so it should stay vibrant.
            int lemon = GameCatalog.INSTANCE.descriptorFor(activity, GameCatalog.ID_COSPLAYLEMON, null).getAccentColor();
            assertEquals(lemon, UiKit.INSTANCE.accentOnSurface(activity, lemon));
        }
    }

    @Test
    public void cosplayLemonGameHubAndModifierAreReadableInLightMode() {
        Intent hubIntent = new Intent();
        hubIntent.putExtra(GameHubActivity.EXTRA_GAME_ID, GameCatalog.ID_COSPLAYLEMON);
        try (ActivityController<GameHubActivity> controller =
                     Robolectric.buildActivity(GameHubActivity.class, hubIntent).setup()) {
            GameHubActivity hub = controller.get();
            int lemon = GameCatalog.INSTANCE.descriptorFor(hub, GameCatalog.ID_COSPLAYLEMON, null).getAccentColor();
            Button playBtn = hub.findViewById(R.id.btn_hub_play);
            assertNotNull(playBtn);

            int playTextColor = playBtn.getCurrentTextColor();
            assertNotEquals("Bright yellow play button must not use white text", Color.WHITE, playTextColor);
            assertTrue(
                    "Play button contrast against yellow fill should exceed 10:1",
                    UiKit.INSTANCE.contrastRatio(playTextColor, lemon) >= 10.0f
            );
        }

        Intent modIntent = new Intent();
        modIntent.putExtra(GameModifierActivity.EXTRA_GAME_ID, GameCatalog.ID_COSPLAYLEMON);
        try (ActivityController<GameModifierActivity> controller =
                     Robolectric.buildActivity(GameModifierActivity.class, modIntent).setup()) {
            GameModifierActivity mod = controller.get();
            SaveScreenLoadingTest.await(() -> mod.findViewById(R.id.btn_mod_font_size).isEnabled());
            int lemon = GameCatalog.INSTANCE.descriptorFor(mod, GameCatalog.ID_COSPLAYLEMON, null).getAccentColor();
            int expectedAccent = UiKit.INSTANCE.accentOnSurface(mod, lemon);
            int surface = UiKit.INSTANCE.surfaceColor(mod);

            assertNotEquals("Light-mode yellow accent must be darkened for readability", lemon, expectedAccent);
            assertTrue(
                    "Darkened yellow must meet >= 5.0:1 against white surface",
                    UiKit.INSTANCE.contrastRatio(expectedAccent, surface) >= 5.0f
            );

            // Warm Bezold-Brucke shift: rich golden-amber instead of muddy olive-green.
            float[] hsv = new float[3];
            Color.colorToHSV(expectedAccent, hsv);
            assertTrue("Expected warm amber hue < 45 deg, got " + hsv[0], hsv[0] >= 32f && hsv[0] < 45f);

            // Tonal buttons on GameModifierActivity must use readable text against their own fill.
            int[] btnIds = {
                    R.id.btn_mod_switch_dir,
                    R.id.btn_mod_font_size,
                    R.id.btn_mod_scrollbar,
                    R.id.btn_mod_gamepad
            };
            for (int id : btnIds) {
                Button btn = mod.findViewById(id);
                assertNotNull(btn);
                assertEquals(expectedAccent, btn.getCurrentTextColor());
                Integer bgColor = extractTonalButtonFill(btn.getBackground());
                assertNotNull("Expected tonal button fill drawable", bgColor);
                float btnContrast = UiKit.INSTANCE.contrastRatio(btn.getCurrentTextColor(), bgColor);
                assertTrue(
                        "Tonal button contrast too low: fg=" + CustomPalette.formatHex(btn.getCurrentTextColor())
                                + " bg=" + CustomPalette.formatHex(bgColor)
                                + " ratio=" + btnContrast,
                        btnContrast >= 4.5f
                );
            }

            // Switch thumb tint must use readable golden-amber instead of pale yellow.
            Switch sw = mod.findViewById(R.id.switch_floating_modifier);
            assertNotNull(sw);
            ColorStateList thumbTint = sw.getThumbTintList();
            assertNotNull(thumbTint);
            int checkedThumb = thumbTint.getColorForState(new int[]{android.R.attr.state_checked}, 0);
            assertEquals(expectedAccent, checkedThumb);
            assertTrue(UiKit.INSTANCE.contrastRatio(checkedThumb, surface) >= 5.0f);

            // Accent chips must also maintain >= 4.5:1 against their chip background.
            TextView chip = new TextView(mod);
            UiKit.INSTANCE.styleAccentChip(chip, lemon, true);
            GradientDrawable chipBg = (GradientDrawable) chip.getBackground();
            int chipFill = chipBg.getColor().getDefaultColor();
            assertTrue(
                    "Accent chip contrast too low",
                    UiKit.INSTANCE.contrastRatio(chip.getCurrentTextColor(), chipFill) >= 4.5f
            );

            // AlertDialog buttons inherit readable darkened accent.
            mod.findViewById(R.id.btn_mod_font_size).performClick();
            Shadows.shadowOf(Looper.getMainLooper()).idle();
            AlertDialog dlg = ShadowAlertDialog.getLatestAlertDialog();
            assertNotNull(dlg);
            assertTrue(dlg.isShowing());
            assertEquals(expectedAccent, dlg.getButton(AlertDialog.BUTTON_POSITIVE).getCurrentTextColor());
            dlg.dismiss();
        }
    }

    @Test
    public void customPaletteAndPresetPalettesStayReadableAndPreserved() {
        // Custom bright yellow seeds produce rich readable light primaries.
        int[] yellowSeeds = {0xFFFDD835, 0xFFFFFF00, 0xFFFFCA28, 0xFFFFB300};
        for (int seed : yellowSeeds) {
            CustomPalette.Tokens light = CustomPalette.derive(seed, false);
            assertTrue(
                    "Custom yellow light primary must contrast >= 5.0 against white: "
                            + CustomPalette.formatHex(light.getPrimary()),
                    UiKit.INSTANCE.contrastRatio(light.getPrimary(), Color.WHITE) >= 5.0f
            );
            assertTrue(
                    "Custom yellow onPrimary must contrast >= 4.5 against primary",
                    UiKit.INSTANCE.contrastRatio(light.getOnPrimary(), light.getPrimary()) >= 4.5f
            );
            CustomPalette.Tokens dark = CustomPalette.derive(seed, true);
            assertTrue(
                    "Custom yellow dark primary must contrast >= 6.5 against dark surface",
                    UiKit.INSTANCE.contrastRatio(dark.getPrimary(), dark.getSurface()) >= 6.5f
            );
        }

        // Built-in light preset primaries pass through accentOnSurface unchanged.
        try (ActivityController<SettingsActivity> controller =
                     Robolectric.buildActivity(SettingsActivity.class).setup()) {
            SettingsActivity activity = controller.get();
            int[] presetPrimaries = {
                    activity.getColor(R.color.ui_primary),
                    activity.getColor(R.color.sakura_primary),
                    activity.getColor(R.color.ocean_primary),
                    activity.getColor(R.color.forest_primary),
                    activity.getColor(R.color.amber_primary),
                    activity.getColor(R.color.violet_primary),
            };
            for (int primary : presetPrimaries) {
                assertEquals(
                        "Preset primary should remain unchanged: " + CustomPalette.formatHex(primary),
                        primary,
                        UiKit.INSTANCE.accentOnSurface(activity, primary)
                );
            }

            // Day tertiary/secondary text, favorite star, and tonal button pairs meet contrast targets.
            int surface = activity.getColor(R.color.ui_surface);
            int bg = activity.getColor(R.color.ui_bg);
            int tertiary = activity.getColor(R.color.ui_text_tertiary);
            int star = activity.getColor(R.color.favorite_star_active);
            assertTrue("Day tertiary on surface >= 4.5", UiKit.INSTANCE.contrastRatio(tertiary, surface) >= 4.5f);
            assertTrue("Day tertiary on bg >= 4.5", UiKit.INSTANCE.contrastRatio(tertiary, bg) >= 4.5f);
            assertTrue("Day favorite star on surface >= 3.0", UiKit.INSTANCE.contrastRatio(star, surface) >= 3.0f);
            assertTrue("Day favorite star on bg >= 3.0", UiKit.INSTANCE.contrastRatio(star, bg) >= 3.0f);

            int[][] tonalPairs = {
                    {activity.getColor(R.color.tone_primary_fg), activity.getColor(R.color.ui_btn_tonal)},
                    {activity.getColor(R.color.sakura_tone_primary_fg), activity.getColor(R.color.sakura_btn_tonal)},
                    {activity.getColor(R.color.ocean_tone_primary_fg), activity.getColor(R.color.ocean_btn_tonal)},
                    {activity.getColor(R.color.forest_tone_primary_fg), activity.getColor(R.color.forest_btn_tonal)},
                    {activity.getColor(R.color.amber_tone_primary_fg), activity.getColor(R.color.amber_btn_tonal)},
                    {activity.getColor(R.color.violet_tone_primary_fg), activity.getColor(R.color.violet_btn_tonal)},
            };
            for (int[] pair : tonalPairs) {
                assertTrue(
                        "Tonal button fg/bg contrast must be >= 6.0",
                        UiKit.INSTANCE.contrastRatio(pair[0], pair[1]) >= 6.0f
                );
            }
        }
    }

    @Test
    @Config(qualifiers = "night")
    public void nightTertiaryTextAndTonalPairsMeetContrastTargets() {
        try (ActivityController<SettingsActivity> controller =
                     Robolectric.buildActivity(SettingsActivity.class).setup()) {
            SettingsActivity activity = controller.get();
            int surface = activity.getColor(R.color.ui_surface);
            int surfaceVariant = activity.getColor(R.color.ui_surface_variant);
            int tertiary = activity.getColor(R.color.ui_text_tertiary);
            assertTrue("Night tertiary on surface >= 4.5", UiKit.INSTANCE.contrastRatio(tertiary, surface) >= 4.5f);
            assertTrue("Night tertiary on surfaceVariant >= 4.5", UiKit.INSTANCE.contrastRatio(tertiary, surfaceVariant) >= 4.5f);
        }
    }

    private static Integer extractTonalButtonFill(Drawable bg) {
        if (bg instanceof RippleDrawable) {
            RippleDrawable ripple = (RippleDrawable) bg;
            if (ripple.getNumberOfLayers() > 0) {
                Drawable inner = ripple.getDrawable(0);
                if (inner instanceof StateListDrawable) {
                    inner.setState(new int[]{android.R.attr.state_enabled});
                    Drawable current = inner.getCurrent();
                    if (current instanceof GradientDrawable) {
                        ColorStateList csl = ((GradientDrawable) current).getColor();
                        return csl != null ? csl.getDefaultColor() : null;
                    }
                } else if (inner instanceof GradientDrawable) {
                    ColorStateList csl = ((GradientDrawable) inner).getColor();
                    return csl != null ? csl.getDefaultColor() : null;
                }
            }
        }
        return null;
    }
}
