package io.github.kichikuou.xsystem4;

import android.app.AlertDialog;
import android.content.Context;
import android.content.Intent;
import android.content.res.Configuration;
import android.content.res.Resources;
import android.os.Looper;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.EditText;
import android.widget.ListView;
import android.widget.TextView;

import org.json.JSONObject;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.Shadows;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.ConscryptMode;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.Locale;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
@ConscryptMode(ConscryptMode.Mode.OFF)
public class AiTranslateTargetLanguageTest {
    @Test
    public void blankSentinelPersistsAndDynamicallyFollowsAppLanguage() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        File configFile = new File(context.getFilesDir(), "ai_translate_config.json");
        if (configFile.exists()) assertTrue(configFile.delete());

        // Default config stores "" sentinel and resolves dynamically as app language changes.
        AppSettings.INSTANCE.setLanguageMode(context, AppSettings.LANG_EN);
        AiTranslateConfig.GlobalConfig initial = AiTranslateConfig.INSTANCE.load(context);
        assertEquals("", initial.getTargetLanguage());
        assertEquals("English", AiTranslateConfig.INSTANCE.effectiveTargetLanguage(context));
        assertEquals("English", initial.effectiveForGame(context, "Rance10").getTargetLanguage());

        // Saving blank sentinel must persist "" on disk (not bake in "English").
        AiTranslateConfig.GlobalConfig saved = AiTranslateConfig.INSTANCE.save(context, initial);
        assertEquals("", saved.getTargetLanguage());
        String rawJson = new String(Files.readAllBytes(configFile.toPath()), StandardCharsets.UTF_8);
        assertEquals("", new JSONObject(rawJson).getString("targetLanguage"));

        // Switching app language after save must dynamically update effective target language.
        AppSettings.INSTANCE.setLanguageMode(context, AppSettings.LANG_JA);
        AiTranslateConfig.GlobalConfig reloadedJa = AiTranslateConfig.INSTANCE.load(context);
        assertEquals("", reloadedJa.getTargetLanguage());
        assertEquals("日本語", AiTranslateConfig.INSTANCE.effectiveTargetLanguage(context));
        assertEquals("日本語", reloadedJa.effectiveForGame(context, "Rance10").getTargetLanguage());

        AppSettings.INSTANCE.setLanguageMode(context, AppSettings.LANG_ZH);
        AiTranslateConfig.GlobalConfig reloadedZh = AiTranslateConfig.INSTANCE.load(context);
        assertEquals("", reloadedZh.getTargetLanguage());
        assertEquals("简体中文", AiTranslateConfig.INSTANCE.effectiveTargetLanguage(context));
        assertEquals("简体中文", reloadedZh.effectiveForGame(context, "Rance10").getTargetLanguage());
    }

    @Test
    public void localeFallbackMapsZhHantAndNonCjkAutoLocalesCorrectly() {
        Context context = RuntimeEnvironment.getApplication();
        Configuration sysConfig = Resources.getSystem().getConfiguration();
        Locale prevSysLocale = sysConfig.getLocales().isEmpty()
                ? Locale.getDefault()
                : sysConfig.getLocales().get(0);
        try {
            AppSettings.INSTANCE.setLanguageMode(context, AppSettings.LANG_AUTO);

            sysConfig.setLocale(Locale.forLanguageTag("zh-Hant"));
            assertEquals("繁體中文", AiTranslateConfig.INSTANCE.defaultTargetLanguage(context));

            sysConfig.setLocale(Locale.TAIWAN);
            assertEquals("繁體中文", AiTranslateConfig.INSTANCE.defaultTargetLanguage(context));

            sysConfig.setLocale(Locale.SIMPLIFIED_CHINESE);
            assertEquals("简体中文", AiTranslateConfig.INSTANCE.defaultTargetLanguage(context));

            sysConfig.setLocale(Locale.JAPANESE);
            assertEquals("日本語", AiTranslateConfig.INSTANCE.defaultTargetLanguage(context));

            // Non-CJK system locales fall back to English (matching res/values/strings.xml).
            sysConfig.setLocale(Locale.FRENCH);
            assertEquals("English", AiTranslateConfig.INSTANCE.defaultTargetLanguage(context));

            sysConfig.setLocale(Locale.GERMAN);
            assertEquals("English", AiTranslateConfig.INSTANCE.defaultTargetLanguage(context));

            sysConfig.setLocale(Locale.KOREAN);
            assertEquals("English", AiTranslateConfig.INSTANCE.defaultTargetLanguage(context));
        } finally {
            sysConfig.setLocale(prevSysLocale);
            AppSettings.INSTANCE.setLanguageMode(context, AppSettings.LANG_AUTO);
        }
    }

    @Test
    public void pickerSupportsFollowAppCustomAndReturningToBlankSentinel() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        File configFile = new File(context.getFilesDir(), "ai_translate_config.json");
        if (configFile.exists()) assertTrue(configFile.delete());
        AppSettings.INSTANCE.setLanguageMode(context, AppSettings.LANG_EN);

        Intent intent = new Intent(context, AiTranslateSettingsActivity.class);
        intent.putExtra(AiTranslateSettingsActivity.EXTRA_GAME_ID, GameCatalog.ID_RANCE10);
        intent.putExtra(AiTranslateSettingsActivity.EXTRA_GAME_KEY, "AiTargetLanguageTest");
        ActivityController<AiTranslateSettingsActivity> controller =
                Robolectric.buildActivity(AiTranslateSettingsActivity.class, intent).create().resume();
        AiTranslateSettingsActivity activity = controller.get();
        Button targetButton = activity.findViewById(R.id.btn_ai_target_lang);
        assertEquals(
                activity.getString(R.string.ai_translate_target_lang_follow_app, "English"),
                targetButton.getText().toString()
        );
        assertTrue(!activity.hasUnsavedChanges$app_debug());

        // Picker index 0 is Follow app language (checked when ""), presets follow, Custom… is last.
        targetButton.performClick();
        AlertDialog picker = org.robolectric.shadows.ShadowAlertDialog.getLatestAlertDialog();
        assertNotNull(picker);
        ListView pickerList = picker.getListView();
        assertEquals(0, pickerList.getCheckedItemPosition());
        int customIndex = AiTranslateConfig.INSTANCE.getTARGET_LANGUAGE_OPTIONS().size() + 1;
        Shadows.shadowOf(picker).clickOnItem(customIndex);
        Shadows.shadowOf(Looper.getMainLooper()).idle();

        // Input dialog shows explanatory hint in a TextView above EditText and a short placeholder in EditText.
        AlertDialog inputDialog = org.robolectric.shadows.ShadowAlertDialog.getLatestAlertDialog();
        assertNotNull(inputDialog);
        View decor = inputDialog.getWindow().getDecorView();
        EditText input = findEditText(decor);
        assertNotNull(input);
        assertEquals(activity.getString(R.string.ai_translate_target_lang_example), input.getHint().toString());
        String expectedExplanation = activity.getString(R.string.ai_translate_target_lang_hint, "English");
        assertTrue(containsTextViewWithText(decor, expectedExplanation));

        input.setText("Français");
        inputDialog.getButton(AlertDialog.BUTTON_POSITIVE).performClick();
        Shadows.shadowOf(Looper.getMainLooper()).idle();
        assertEquals("Français", targetButton.getText().toString());

        // Reopening picker highlights Custom… when a custom language is selected.
        targetButton.performClick();
        AlertDialog customCheckedPicker = org.robolectric.shadows.ShadowAlertDialog.getLatestAlertDialog();
        assertNotNull(customCheckedPicker);
        assertEquals(customIndex, customCheckedPicker.getListView().getCheckedItemPosition());
        customCheckedPicker.dismiss();

        activity.findViewById(R.id.btn_ai_save).performClick();
        assertEquals("Français", AiTranslateConfig.INSTANCE.load(context).getTargetLanguage());
        assertEquals("Français", AiTranslateConfig.INSTANCE.effectiveTargetLanguage(context));

        // Selecting Follow app language (index 0) and saving persists "" sentinel again.
        targetButton.performClick();
        AlertDialog followPicker = org.robolectric.shadows.ShadowAlertDialog.getLatestAlertDialog();
        assertNotNull(followPicker);
        Shadows.shadowOf(followPicker).clickOnItem(0);
        Shadows.shadowOf(Looper.getMainLooper()).idle();
        assertEquals(
                activity.getString(R.string.ai_translate_target_lang_follow_app, "English"),
                targetButton.getText().toString()
        );
        activity.findViewById(R.id.btn_ai_save).performClick();
        assertEquals("", AiTranslateConfig.INSTANCE.load(context).getTargetLanguage());
        String rawJson = new String(Files.readAllBytes(configFile.toPath()), StandardCharsets.UTF_8);
        assertEquals("", new JSONObject(rawJson).getString("targetLanguage"));
    }

    private static EditText findEditText(View root) {
        if (root instanceof EditText) return (EditText) root;
        if (root instanceof ViewGroup) {
            ViewGroup group = (ViewGroup) root;
            for (int i = 0; i < group.getChildCount(); i++) {
                EditText found = findEditText(group.getChildAt(i));
                if (found != null) return found;
            }
        }
        return null;
    }

    private static boolean containsTextViewWithText(View root, String expected) {
        if (root instanceof TextView && !(root instanceof EditText)) {
            CharSequence text = ((TextView) root).getText();
            if (text != null && expected.equals(text.toString())) return true;
        }
        if (root instanceof ViewGroup) {
            ViewGroup group = (ViewGroup) root;
            for (int i = 0; i < group.getChildCount(); i++) {
                if (containsTextViewWithText(group.getChildAt(i), expected)) return true;
            }
        }
        return false;
    }
}
