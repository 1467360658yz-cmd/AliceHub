package io.github.kichikuou.xsystem4;

import android.app.Activity;
import android.app.AlertDialog;
import android.app.Dialog;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.Intent;
import android.os.Looper;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.CheckedTextView;
import android.widget.EditText;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ListView;
import android.widget.SeekBar;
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
import org.robolectric.shadows.ShadowDialog;
import org.robolectric.shadows.ShadowToast;

import java.util.List;
import java.util.Locale;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
public class MonetThemeAndSettingsTest {

    @Test
    public void monetIsDefaultOnAndroid12PlusAndAllSevenSwatchesRender() {
        try (ActivityController<SettingsActivity> controller =
                     Robolectric.buildActivity(SettingsActivity.class).setup()) {
            SettingsActivity activity = controller.get();
            assertTrue(AppSettings.INSTANCE.isMonetSupported());
            assertEquals(AppSettings.PALETTE_MONET, AppSettings.INSTANCE.getColorPalette(activity));

            // Reorganized 4 section cards exist and clip to rounded card outline
            assertTrue(activity.findViewById(R.id.settings_appearance_card).getClipToOutline());
            assertTrue(activity.findViewById(R.id.settings_storage_card).getClipToOutline());
            assertTrue(activity.findViewById(R.id.settings_controls_card).getClipToOutline());
            assertTrue(activity.findViewById(R.id.settings_about_card).getClipToOutline());

            LinearLayout strip = activity.findViewById(R.id.settings_palette_strip);
            List<String> palettes = AppSettings.INSTANCE.availableColorPalettes();
            assertEquals(8, palettes.size());
            assertEquals(8, strip.getChildCount());
            assertEquals(AppSettings.PALETTE_MONET, strip.getChildAt(0).getTag());
            assertEquals(AppSettings.PALETTE_CUSTOM, strip.getChildAt(7).getTag());
            assertTrue(strip.getChildAt(0).isSelected());

            // Switches are themed with custom tint lists
            Switch onlineSwitch = activity.findViewById(R.id.switch_online_install);
            Switch updatesSwitch = activity.findViewById(R.id.switch_updates);
            assertNotNull(onlineSwitch.getThumbTintList());
            assertNotNull(updatesSwitch.getThumbTintList());

            // Version footer shows AliceHub version
            TextView version = activity.findViewById(R.id.text_settings_version);
            assertTrue(version.getText().toString().startsWith("AliceHub"));
        }
    }

    @Test
    @Config(sdk = 28)
    public void preAndroid12FallsBackToClassicIndigoWithoutMonetOption() {
        try (ActivityController<SettingsActivity> controller =
                     Robolectric.buildActivity(SettingsActivity.class).setup()) {
            SettingsActivity activity = controller.get();
            assertFalse(AppSettings.INSTANCE.isMonetSupported());
            assertEquals(AppSettings.PALETTE_INDIGO, AppSettings.INSTANCE.getColorPalette(activity));

            List<String> palettes = AppSettings.INSTANCE.availableColorPalettes();
            assertEquals(7, palettes.size());
            assertFalse(palettes.contains(AppSettings.PALETTE_MONET));
            assertTrue(palettes.contains(AppSettings.PALETTE_CUSTOM));

            LinearLayout strip = activity.findViewById(R.id.settings_palette_strip);
            assertEquals(7, strip.getChildCount());
            assertEquals(AppSettings.PALETTE_INDIGO, strip.getChildAt(0).getTag());
            assertEquals(AppSettings.PALETTE_CUSTOM, strip.getChildAt(6).getTag());
            assertTrue(strip.getChildAt(0).isSelected());
        }
    }

    @Test
    public void tappingPaletteSwatchPersistsAndUpdatesResolvedThemeColors() {
        try (ActivityController<SettingsActivity> controller =
                     Robolectric.buildActivity(SettingsActivity.class).setup()) {
            SettingsActivity activity = controller.get();
            LinearLayout strip = activity.findViewById(R.id.settings_palette_strip);

            View sakuraTile = strip.findViewWithTag(AppSettings.PALETTE_SAKURA);
            assertNotNull(sakuraTile);
            sakuraTile.performClick();
            Shadows.shadowOf(Looper.getMainLooper()).idle();

            SettingsActivity recreatedSakura = controller.get();
            assertEquals(AppSettings.PALETTE_SAKURA, AppSettings.INSTANCE.getColorPalette(recreatedSakura));
            assertEquals(R.style.Theme_Launcher_Palette_Sakura,
                    AppSettings.INSTANCE.resolveThemeRes(recreatedSakura, AppSettings.PALETTE_SAKURA));
            assertEquals(recreatedSakura.getColor(R.color.sakura_primary), UiKit.INSTANCE.primaryColor(recreatedSakura));
            assertEquals(recreatedSakura.getColor(R.color.sakura_bg), UiKit.INSTANCE.bgColor(recreatedSakura));
            assertNotEquals(recreatedSakura.getColor(R.color.ui_primary), UiKit.INSTANCE.primaryColor(recreatedSakura));

            // Clicking the theme palette row opens the custom color palette picker dialog.
            recreatedSakura.findViewById(R.id.row_settings_palette).performClick();
            Shadows.shadowOf(Looper.getMainLooper()).idle();
            AlertDialog dialog = ShadowAlertDialog.getLatestAlertDialog();
            assertNotNull(dialog);
            assertTrue(dialog.isShowing());
            LinearLayout quickRow = dialog.findViewById(R.id.custom_palette_quick_row);
            assertNotNull(quickRow);
            int narrowWidthPx = UiKit.INSTANCE.dpInt(recreatedSakura, 220);
            quickRow.measure(
                    View.MeasureSpec.makeMeasureSpec(narrowWidthPx, View.MeasureSpec.EXACTLY),
                    View.MeasureSpec.makeMeasureSpec(UiKit.INSTANCE.dpInt(recreatedSakura, 64), View.MeasureSpec.AT_MOST));
            quickRow.layout(0, 0, quickRow.getMeasuredWidth(), quickRow.getMeasuredHeight());
            assertEquals(8, quickRow.getChildCount());
            assertEquals(narrowWidthPx, quickRow.getWidth());
            for (int i = 0; i < quickRow.getChildCount(); i++) {
                View dot = quickRow.getChildAt(i);
                assertTrue(dot.getWidth() > 0);
                assertTrue(dot.getLeft() >= 0);
                assertTrue(dot.getRight() <= quickRow.getWidth());
            }
            EditText hexInput = dialog.findViewById(R.id.custom_palette_hex_input);
            assertNotNull(hexInput);
            hexInput.setText("#00897B");
            dialog.getButton(AlertDialog.BUTTON_POSITIVE).performClick();
            Shadows.shadowOf(Looper.getMainLooper()).idle();

            SettingsActivity recreatedCustom = controller.get();
            assertEquals(AppSettings.PALETTE_CUSTOM, AppSettings.INSTANCE.getColorPalette(recreatedCustom));
            assertEquals(0xFF00897B, AppSettings.INSTANCE.getCustomPaletteColor(recreatedCustom));
            CustomPalette.Tokens expectedCustom = CustomPalette.derive(0xFF00897B, false);
            assertEquals(expectedCustom.getPrimary(), UiKit.INSTANCE.primaryColor(recreatedCustom));
            assertEquals(expectedCustom.getBg(), UiKit.INSTANCE.bgColor(recreatedCustom));
            ThemeTransition.INSTANCE.clearPending();
        }
    }

    @Test
    @Config(qualifiers = "night")
    public void nightModePalettesResolveDarkThemeAttributesCleanly() {
        try (ActivityController<SettingsActivity> controller =
                     Robolectric.buildActivity(SettingsActivity.class).setup()) {
            SettingsActivity activity = controller.get();
            AppSettings.INSTANCE.setColorPalette(activity, AppSettings.PALETTE_OCEAN);
        }
        try (ActivityController<SettingsActivity> controller =
                     Robolectric.buildActivity(SettingsActivity.class).setup()) {
            SettingsActivity activity = controller.get();
            assertEquals(activity.getColor(R.color.ocean_primary), UiKit.INSTANCE.primaryColor(activity));
            assertEquals(activity.getColor(R.color.ocean_bg), UiKit.INSTANCE.bgColor(activity));
            assertEquals(activity.getColor(R.color.ocean_surface), UiKit.INSTANCE.surfaceColor(activity));

            // FAB icon tint and onboarding step label resolve palette theme attributes cleanly in dark mode
            View launcherView = LayoutInflater.from(activity).inflate(R.layout.launcher, null);
            ImageView fab = launcherView.findViewById(R.id.fab_import_game);
            assertNotNull(fab.getImageTintList());
            assertEquals(activity.getColor(R.color.ocean_on_primary), fab.getImageTintList().getDefaultColor());

            View onboardingView = LayoutInflater.from(activity).inflate(R.layout.activity_onboarding, null);
            TextView step = onboardingView.findViewById(R.id.onboarding_step);
            assertEquals(activity.getColor(R.color.ocean_primary), step.getCurrentTextColor());
        }
    }

    @Test
    public void gameModifierDialogsFollowPerGameAccentColor() {
        Intent intent = new Intent();
        intent.putExtra(GameModifierActivity.EXTRA_GAME_ID, GameCatalog.ID_RANCE02);
        try (ActivityController<GameModifierActivity> controller =
                     Robolectric.buildActivity(GameModifierActivity.class, intent).setup()) {
            GameModifierActivity activity = controller.get();
            SaveScreenLoadingTest.await(() -> activity.findViewById(R.id.btn_mod_font_size).isEnabled());
            int gameAccent = GameCatalog.INSTANCE.descriptorFor(activity, GameCatalog.ID_RANCE02, null).getAccentColor();
            int expectedAccent = UiKit.INSTANCE.accentOnSurface(activity, gameAccent);

            // Header action buttons follow Rance02 accent
            assertEquals(expectedAccent, ((Button) activity.findViewById(R.id.btn_mod_floating_cfg)).getCurrentTextColor());
            assertEquals(expectedAccent, ((Button) activity.findViewById(R.id.btn_mod_switch_dir)).getCurrentTextColor());

            // 1. Font size dialog: SeekBar, preset/step buttons, and dialog action buttons follow Rance02 accent
            activity.findViewById(R.id.btn_mod_font_size).performClick();
            Shadows.shadowOf(Looper.getMainLooper()).idle();
            AlertDialog fontDialog = ShadowAlertDialog.getLatestAlertDialog();
            assertTrue(fontDialog.isShowing());
            assertEquals(expectedAccent, fontDialog.getButton(AlertDialog.BUTTON_POSITIVE).getCurrentTextColor());
            assertEquals(expectedAccent, fontDialog.getButton(AlertDialog.BUTTON_NEGATIVE).getCurrentTextColor());
            assertEquals(expectedAccent, fontDialog.getButton(AlertDialog.BUTTON_NEUTRAL).getCurrentTextColor());
            SeekBar fontSeek = findFirstView(fontDialog.getWindow().getDecorView(), SeekBar.class);
            assertNotNull(fontSeek);
            assertEquals(expectedAccent, fontSeek.getThumbTintList().getDefaultColor());
            Button stepMinus = findButtonWithText(fontDialog.getWindow().getDecorView(), "-5%");
            assertNotNull(stepMinus);
            assertEquals(expectedAccent, stepMinus.getCurrentTextColor());
            Button preset100 = findButtonWithText(fontDialog.getWindow().getDecorView(), "100%");
            assertNotNull(preset100);
            assertEquals(expectedAccent, preset100.getCurrentTextColor());
            fontDialog.dismiss();

            // 2. Scrollbar dialog follows Rance02 accent
            activity.findViewById(R.id.btn_mod_scrollbar).performClick();
            Shadows.shadowOf(Looper.getMainLooper()).idle();
            AlertDialog sbDialog = ShadowAlertDialog.getLatestAlertDialog();
            assertTrue(sbDialog.isShowing());
            assertEquals(expectedAccent, sbDialog.getButton(AlertDialog.BUTTON_POSITIVE).getCurrentTextColor());
            SeekBar sbSeek = findFirstView(sbDialog.getWindow().getDecorView(), SeekBar.class);
            assertNotNull(sbSeek);
            assertEquals(expectedAccent, sbSeek.getProgressTintList().getDefaultColor());
            Button preset200 = findButtonWithText(sbDialog.getWindow().getDecorView(), "200%");
            assertNotNull(preset200);
            assertEquals(expectedAccent, preset200.getCurrentTextColor());
            sbDialog.dismiss();

            // 3. Live locks dialog: action buttons and multi-choice checkmarks follow Rance02 accent
            activity.findViewById(R.id.btn_mod_floating_cfg).performClick();
            Shadows.shadowOf(Looper.getMainLooper()).idle();
            AlertDialog locksDialog = ShadowAlertDialog.getLatestAlertDialog();
            assertTrue(locksDialog.isShowing());
            assertEquals(expectedAccent, locksDialog.getButton(AlertDialog.BUTTON_POSITIVE).getCurrentTextColor());
            assertEquals(expectedAccent, locksDialog.getButton(AlertDialog.BUTTON_NEGATIVE).getCurrentTextColor());
            assertEquals(expectedAccent, locksDialog.getButton(AlertDialog.BUTTON_NEUTRAL).getCurrentTextColor());
            ListView lv = locksDialog.getListView();
            assertNotNull(lv);
            lv.measure(View.MeasureSpec.makeMeasureSpec(800, View.MeasureSpec.EXACTLY),
                    View.MeasureSpec.makeMeasureSpec(800, View.MeasureSpec.AT_MOST));
            lv.layout(0, 0, 800, 800);
            CheckedTextView firstRow = findFirstView(lv, CheckedTextView.class);
            assertNotNull(firstRow);
            assertNotNull(firstRow.getCompoundDrawableTintList());
            assertEquals(expectedAccent,
                    firstRow.getCompoundDrawableTintList().getColorForState(
                            new int[]{android.R.attr.state_checked}, 0));
            locksDialog.dismiss();

            // 4. Switch directory & create directory dialogs follow Rance02 accent
            activity.findViewById(R.id.btn_mod_switch_dir).performClick();
            SaveScreenLoadingTest.await(() -> {
                AlertDialog latest = ShadowAlertDialog.getLatestAlertDialog();
                return latest != null && latest != locksDialog && latest.isShowing();
            });
            AlertDialog switchDialog = ShadowAlertDialog.getLatestAlertDialog();
            assertTrue(switchDialog.isShowing());
            assertEquals(expectedAccent, switchDialog.getButton(AlertDialog.BUTTON_NEGATIVE).getCurrentTextColor());
            ListView switchList = switchDialog.getListView();
            assertNotNull(switchList);
            int createIdx = switchList.getAdapter().getCount() - 1;
            switchList.performItemClick(switchList.getChildAt(createIdx), createIdx, createIdx);
            Shadows.shadowOf(Looper.getMainLooper()).idle();

            AlertDialog createDialog = ShadowAlertDialog.getLatestAlertDialog();
            assertTrue(createDialog.isShowing());
            assertNotEquals(switchDialog, createDialog);
            assertEquals(expectedAccent, createDialog.getButton(AlertDialog.BUTTON_POSITIVE).getCurrentTextColor());
            assertEquals(expectedAccent, createDialog.getButton(AlertDialog.BUTTON_NEGATIVE).getCurrentTextColor());
            EditText dirInput = findFirstView(createDialog.getWindow().getDecorView(), EditText.class);
            assertNotNull(dirInput);
            assertNotNull(dirInput.getBackgroundTintList());
            assertEquals(expectedAccent,
                    dirInput.getBackgroundTintList().getColorForState(
                            new int[]{android.R.attr.state_focused}, 0));
            createDialog.dismiss();
        }
    }

    @Test
    public void qqGroupSheetShowsCopyButtonAndCopiesGroupNumber() {
        try (ActivityController<SettingsActivity> controller =
                     Robolectric.buildActivity(SettingsActivity.class).setup()) {
            SettingsActivity activity = controller.get();
            activity.findViewById(R.id.btn_settings_qq_group).performClick();
            Shadows.shadowOf(Looper.getMainLooper()).idle();

            Dialog dialog = ShadowDialog.getLatestDialog();
            assertNotNull(dialog);
            assertTrue(dialog.isShowing());

            View decor = dialog.getWindow().getDecorView();
            assertNotNull(findFirstView(decor, ImageView.class));
            String expectedLabel = activity.getString(R.string.qq_group_copy_button, "383917628");
            Button copyButton = findButtonWithText(decor, expectedLabel);
            assertNotNull(copyButton);

            // Constrained split-screen height (220dp) must still measure the full copy button height.
            int widthPx = UiKit.INSTANCE.dpInt(activity, 360);
            int shortHeightPx = UiKit.INSTANCE.dpInt(activity, 220);
            decor.measure(
                    View.MeasureSpec.makeMeasureSpec(widthPx, View.MeasureSpec.EXACTLY),
                    View.MeasureSpec.makeMeasureSpec(shortHeightPx, View.MeasureSpec.EXACTLY));
            decor.layout(0, 0, widthPx, shortHeightPx);
            assertTrue(copyButton.getMeasuredHeight() >= UiKit.INSTANCE.dpInt(activity, 48));

            copyButton.performClick();
            Shadows.shadowOf(Looper.getMainLooper()).idle();

            ClipboardManager cm = (ClipboardManager) activity.getSystemService(Context.CLIPBOARD_SERVICE);
            assertNotNull(cm);
            ClipData clip = cm.getPrimaryClip();
            assertNotNull(clip);
            assertEquals("383917628", clip.getItemAt(0).getText().toString());
            assertEquals(
                    activity.getString(R.string.qq_group_copied, "383917628"),
                    ShadowToast.getTextOfLatestToast());
            dialog.dismiss();
        }
    }

    @Test
    public void telegramSheetShowsQrCopiesLinkAndOpensTelegram() {
        try (ActivityController<SettingsActivity> controller =
                     Robolectric.buildActivity(SettingsActivity.class).setup()) {
            SettingsActivity activity = controller.get();
            activity.findViewById(R.id.btn_settings_telegram).performClick();
            Shadows.shadowOf(Looper.getMainLooper()).idle();

            Dialog dialog = ShadowDialog.getLatestDialog();
            assertNotNull(dialog);
            assertTrue(dialog.isShowing());

            View decor = dialog.getWindow().getDecorView();
            assertNotNull(findFirstView(decor, ImageView.class));
            Button openButton = findButtonWithText(decor, activity.getString(R.string.telegram_open_button));
            Button copyButton = findButtonWithText(
                    decor, activity.getString(R.string.telegram_copy_button, "@alicehub_xyz"));
            assertNotNull(openButton);
            assertNotNull(copyButton);

            copyButton.performClick();
            Shadows.shadowOf(Looper.getMainLooper()).idle();
            ClipboardManager cm = (ClipboardManager) activity.getSystemService(Context.CLIPBOARD_SERVICE);
            assertNotNull(cm);
            ClipData clip = cm.getPrimaryClip();
            assertNotNull(clip);
            assertEquals("https://t.me/alicehub_xyz", clip.getItemAt(0).getText().toString());
            assertEquals(
                    activity.getString(R.string.telegram_copied, "https://t.me/alicehub_xyz"),
                    ShadowToast.getTextOfLatestToast());

            openButton.performClick();
            Shadows.shadowOf(Looper.getMainLooper()).idle();
            Intent started = Shadows.shadowOf(activity).getNextStartedActivity();
            assertNotNull(started);
            assertEquals(Intent.ACTION_VIEW, started.getAction());
            assertEquals("https://t.me/alicehub_xyz", started.getDataString());
            dialog.dismiss();
        }
    }

    @Test
    public void discordSheetShowsQrCopiesLinkAndOpensDiscord() {
        try (ActivityController<SettingsActivity> controller =
                     Robolectric.buildActivity(SettingsActivity.class).setup()) {
            SettingsActivity activity = controller.get();
            activity.findViewById(R.id.btn_settings_discord).performClick();
            Shadows.shadowOf(Looper.getMainLooper()).idle();

            Dialog dialog = ShadowDialog.getLatestDialog();
            assertNotNull(dialog);
            assertTrue(dialog.isShowing());

            View decor = dialog.getWindow().getDecorView();
            assertNotNull(findFirstView(decor, ImageView.class));
            Button openButton = findButtonWithText(decor, activity.getString(R.string.discord_open_button));
            Button copyButton = findButtonWithText(
                    decor, activity.getString(R.string.discord_copy_button, "discord.gg/YfSPQUaAZB"));
            assertNotNull(openButton);
            assertNotNull(copyButton);

            copyButton.performClick();
            Shadows.shadowOf(Looper.getMainLooper()).idle();
            ClipboardManager cm = (ClipboardManager) activity.getSystemService(Context.CLIPBOARD_SERVICE);
            assertNotNull(cm);
            ClipData clip = cm.getPrimaryClip();
            assertNotNull(clip);
            assertEquals("https://discord.gg/YfSPQUaAZB", clip.getItemAt(0).getText().toString());
            assertEquals(
                    activity.getString(R.string.discord_copied, "https://discord.gg/YfSPQUaAZB"),
                    ShadowToast.getTextOfLatestToast());

            openButton.performClick();
            Shadows.shadowOf(Looper.getMainLooper()).idle();
            Intent started = Shadows.shadowOf(activity).getNextStartedActivity();
            assertNotNull(started);
            assertEquals(Intent.ACTION_VIEW, started.getAction());
            assertEquals("https://discord.gg/YfSPQUaAZB", started.getDataString());
            dialog.dismiss();
        }
    }

    @Test
    public void errorLogRowIsOrderedInAboutCardAndOpensLatestErrorLog() throws Exception {
        try (ActivityController<SettingsActivity> controller =
                     Robolectric.buildActivity(SettingsActivity.class).setup()) {
            SettingsActivity activity = controller.get();
            ViewGroup aboutCard = activity.findViewById(R.id.settings_about_card);
            int qqIdx = aboutCard.indexOfChild(activity.findViewById(R.id.btn_settings_qq_group));
            int tgIdx = aboutCard.indexOfChild(activity.findViewById(R.id.btn_settings_telegram));
            int dcIdx = aboutCard.indexOfChild(activity.findViewById(R.id.btn_settings_discord));
            int errIdx = aboutCard.indexOfChild(activity.findViewById(R.id.btn_settings_error_log));
            int devIdx = aboutCard.indexOfChild(activity.findViewById(R.id.btn_settings_developer));
            int licIdx = aboutCard.indexOfChild(activity.findViewById(R.id.btn_settings_licenses));
            assertTrue(qqIdx >= 0 && tgIdx == qqIdx + 1 && dcIdx == tgIdx + 1
                    && errIdx == dcIdx + 1 && devIdx == errIdx + 1 && licIdx == devIdx + 1);

            // Clean state: clicking Error Log shows an empty-state toast without opening a dialog.
            ShadowDialog.reset();
            ShadowToast.reset();
            activity.findViewById(R.id.btn_settings_error_log).performClick();
            SaveScreenLoadingTest.await(() -> ShadowToast.getTextOfLatestToast() != null);
            assertEquals(
                    activity.getString(R.string.error_log_empty),
                    ShadowToast.getTextOfLatestToast());
            assertTrue(ShadowDialog.getLatestDialog() == null || !ShadowDialog.getLatestDialog().isShowing());

            // Write an older crash log and a newer crash log; Settings must open the newer one.
            long now = System.currentTimeMillis();
            java.io.File oldLog = new java.io.File(activity.getFilesDir(), "saves/OldGame/crash.log");
            oldLog.getParentFile().mkdirs();
            java.nio.file.Files.write(
                    oldLog.toPath(),
                    "AliceHub Crash Report\nError       : OLD_SENTINEL_ERROR\n".getBytes(java.nio.charset.StandardCharsets.UTF_8));
            assertTrue(oldLog.setLastModified(now - 60_000L));

            java.io.File newLog = new java.io.File(activity.getFilesDir(), "crash.log");
            java.nio.file.Files.write(
                    newLog.toPath(),
                    "AliceHub Crash Report\nError       : LATEST_SENTINEL_ERROR\n".getBytes(java.nio.charset.StandardCharsets.UTF_8));
            assertTrue(newLog.setLastModified(now));

            activity.findViewById(R.id.btn_settings_error_log).performClick();
            SaveScreenLoadingTest.await(() -> ShadowDialog.getLatestDialog() != null && ShadowDialog.getLatestDialog().isShowing());

            Dialog dialog = ShadowDialog.getLatestDialog();
            assertNotNull(dialog);
            assertTrue(dialog.isShowing());
            View decor = dialog.getWindow().getDecorView();
            assertNotNull(findTextContaining(decor, "LATEST_SENTINEL_ERROR"));
            dialog.dismiss();
        }
    }

    @Test
    public void modManagerHeaderButtonsStaySingleLineWithUniformAutoSize() {
        try (ActivityController<SettingsActivity> controller =
                     Robolectric.buildActivity(SettingsActivity.class).setup()) {
            SettingsActivity activity = controller.get();
            View header = LayoutInflater.from(activity).inflate(R.layout.mod_manager_header, null, false);
            int[] buttonIds = {
                    R.id.btn_mod_mgr_update,
                    R.id.btn_mod_mgr_local,
                    R.id.btn_mod_mgr_switch_game,
                    R.id.btn_mod_mgr_restore,
            };
            for (int id : buttonIds) {
                Button button = header.findViewById(id);
                assertNotNull(button);
                assertEquals(1, button.getMaxLines());
                assertEquals(TextView.AUTO_SIZE_TEXT_TYPE_UNIFORM, button.getAutoSizeTextType());
                assertTrue(button.getAutoSizeMinTextSize() > 0);
                assertTrue(button.getAutoSizeMaxTextSize() >= button.getAutoSizeMinTextSize());
            }
        }
    }

    @Test
    public void licensesMenuResolvesCollectedAndDynamicEntriesWithoutOmissions() {
        List<LicensesMenuActivity.Entry> full = LicensesMenuActivity.KNOWN_ENTRIES;
        assertTrue(full.size() >= 40);
        boolean hasAliceHub = false;
        boolean hasXsystem35 = false;
        boolean hasSystem3 = false;
        boolean hasLibarchive = false;
        boolean hasKotlin = false;
        for (LicensesMenuActivity.Entry e : full) {
            if ("AliceHub".equals(e.getFileName())) hasAliceHub = true;
            if ("xsystem35".equals(e.getFileName())) hasXsystem35 = true;
            if ("system3-sdl2".equals(e.getFileName())) hasSystem3 = true;
            if ("libarchive".equals(e.getFileName())) hasLibarchive = true;
            if ("kotlin".equals(e.getFileName())) hasKotlin = true;
        }
        assertTrue(hasAliceHub && hasXsystem35 && hasSystem3 && hasLibarchive && hasKotlin);

        // Filters to present files in curated order and appends unexpected bundled files.
        List<LicensesMenuActivity.Entry> resolved = LicensesMenuActivity.resolveDisplayEntries(
                java.util.Arrays.asList("zzz_extra", "xsystem4", "AliceHub", "aaa_extra"));
        assertEquals(4, resolved.size());
        assertEquals("AliceHub", resolved.get(0).getFileName());
        assertEquals("xsystem4", resolved.get(1).getFileName());
        assertEquals("aaa_extra", resolved.get(2).getFileName());
        assertEquals("zzz_extra", resolved.get(3).getFileName());

        // Falls back to KNOWN_ENTRIES when assets directory is empty.
        assertEquals(
                full.size(),
                LicensesMenuActivity.resolveDisplayEntries(java.util.Collections.<String>emptyList()).size());
    }

    @Test
    public void themeSwitchPreservesScrollIdAndTransitionsCleanly() {
        ThemeTransition.INSTANCE.clearPending();
        try (ActivityController<SettingsActivity> controller =
                     Robolectric.buildActivity(SettingsActivity.class).setup()) {
            SettingsActivity activity = controller.get();
            assertNotNull(activity.findViewById(R.id.settings_scroll_view));

            // Switch from light to dark via the theme dialog.
            AppSettings.INSTANCE.setThemeMode(activity, AppSettings.THEME_LIGHT);
            activity.findViewById(R.id.row_settings_theme).performClick();
            Shadows.shadowOf(Looper.getMainLooper()).idle();

            AlertDialog dlg = ShadowAlertDialog.getLatestAlertDialog();
            assertNotNull(dlg);
            ListView choices = dlg.getListView();
            assertNotNull(choices);
            choices.measure(
                    View.MeasureSpec.makeMeasureSpec(800, View.MeasureSpec.EXACTLY),
                    View.MeasureSpec.makeMeasureSpec(800, View.MeasureSpec.AT_MOST));
            choices.layout(0, 0, 800, 800);
            choices.performItemClick(choices.getChildAt(2), 2, choices.getItemIdAtPosition(2));
            Shadows.shadowOf(Looper.getMainLooper()).idle();

            assertEquals(AppSettings.THEME_DARK, AppSettings.INSTANCE.getThemeMode(activity));
            ThemeTransition.INSTANCE.clearPending();
        }
    }

    @Test
    public void dialogContextsPreserveActivityWindowTokenAcrossExplicitThemesAndLocales() {
        try (ActivityController<Activity> controller = Robolectric.buildActivity(Activity.class).setup()) {
            Activity host = controller.get();
            host.setTheme(R.style.AppTheme);
            Object expectedWm = host.getSystemService(Context.WINDOW_SERVICE);
            assertNotNull(expectedWm);

            int[] modes = {AppSettings.THEME_LIGHT, AppSettings.THEME_DARK};
            String[] langs = {AppSettings.LANG_EN, AppSettings.LANG_ZH};
            Locale originalLocale = Locale.getDefault();

            try {
                for (int mode : modes) {
                    boolean expectedNight = (mode == AppSettings.THEME_DARK);
                    for (String lang : langs) {
                        AppSettings.INSTANCE.setThemeMode(host, mode);
                        AppSettings.INSTANCE.setLanguageMode(host, lang);

                        // 1. AppSettings.wrapDialogContext keeps Activity + WindowManager attached
                        Context dialogCtx = AppSettings.INSTANCE.wrapDialogContext(host);
                        assertSame(host, GamepadBridge.INSTANCE.resolveActivity(dialogCtx));
                        assertSame(expectedWm, dialogCtx.getSystemService(Context.WINDOW_SERVICE));
                        assertEquals(expectedNight, UiKit.INSTANCE.isNight(dialogCtx));
                        assertEquals(
                                lang,
                                dialogCtx.getResources().getConfiguration().getLocales().get(0).getLanguage());

                        // 2. FloatingModifierOverlay in-game menu dialog preserves Activity token
                        FloatingModifierOverlay overlay = new FloatingModifierOverlay(host);
                        overlay.openMainMenu();
                        Shadows.shadowOf(Looper.getMainLooper()).idle();
                        AlertDialog menuDialog = ShadowAlertDialog.getLatestAlertDialog();
                        assertNotNull(menuDialog);
                        assertTrue(menuDialog.isShowing());
                        assertSame(host, GamepadBridge.INSTANCE.resolveActivity(menuDialog.getContext()));
                        assertSame(expectedWm, menuDialog.getContext().getSystemService(Context.WINDOW_SERVICE));
                        assertEquals(expectedNight, UiKit.INSTANCE.isNight(menuDialog.getContext()));
                        menuDialog.dismiss();

                        // 3. TouchControlsGuide dialog preserves Activity token
                        AlertDialog guideDialog = TouchControlsGuide.INSTANCE.showDialog(
                                host, TouchGuideEngine.SYSTEM_4, null, null);
                        assertNotNull(guideDialog);
                        assertTrue(guideDialog.isShowing());
                        assertSame(host, GamepadBridge.INSTANCE.resolveActivity(guideDialog.getContext()));
                        assertSame(expectedWm, guideDialog.getContext().getSystemService(Context.WINDOW_SERVICE));
                        assertEquals(expectedNight, UiKit.INSTANCE.isNight(guideDialog.getContext()));
                        guideDialog.dismiss();

                        // 4. GamepadConfigDialog preserves Activity token
                        GamepadConfigDialog.INSTANCE.show(
                                host, "dialog-token-test", null, null, null,
                                profile -> kotlin.Unit.INSTANCE, null);
                        Shadows.shadowOf(Looper.getMainLooper()).idle();
                        AlertDialog padDialog = ShadowAlertDialog.getLatestAlertDialog();
                        assertNotNull(padDialog);
                        assertTrue(padDialog.isShowing());
                        assertSame(host, GamepadBridge.INSTANCE.resolveActivity(padDialog.getContext()));
                        assertSame(expectedWm, padDialog.getContext().getSystemService(Context.WINDOW_SERVICE));
                        assertEquals(expectedNight, UiKit.INSTANCE.isNight(padDialog.getContext()));
                        padDialog.dismiss();
                    }
                }
            } finally {
                GamepadConfigDialog.INSTANCE.dismissActive();
                AppSettings.INSTANCE.setThemeMode(host, AppSettings.THEME_AUTO);
                AppSettings.INSTANCE.setLanguageMode(host, AppSettings.LANG_AUTO);
                Locale.setDefault(originalLocale);
            }
        }
    }

    private static TextView findTextContaining(View root, String needle) {
        if (root instanceof TextView && ((TextView) root).getText().toString().contains(needle)) {
            return (TextView) root;
        }
        if (root instanceof ViewGroup) {
            ViewGroup vg = (ViewGroup) root;
            for (int i = 0; i < vg.getChildCount(); i++) {
                TextView found = findTextContaining(vg.getChildAt(i), needle);
                if (found != null) return found;
            }
        }
        return null;
    }

    private static <T extends View> T findFirstView(View root, Class<T> clazz) {
        if (clazz.isInstance(root)) return clazz.cast(root);
        if (root instanceof ViewGroup) {
            ViewGroup vg = (ViewGroup) root;
            for (int i = 0; i < vg.getChildCount(); i++) {
                T found = findFirstView(vg.getChildAt(i), clazz);
                if (found != null) return found;
            }
        }
        return null;
    }

    private static Button findButtonWithText(View root, String text) {
        if (root instanceof Button && text.equals(((Button) root).getText().toString())) {
            return (Button) root;
        }
        if (root instanceof ViewGroup) {
            ViewGroup vg = (ViewGroup) root;
            for (int i = 0; i < vg.getChildCount(); i++) {
                Button found = findButtonWithText(vg.getChildAt(i), text);
                if (found != null) return found;
            }
        }
        return null;
    }
}
