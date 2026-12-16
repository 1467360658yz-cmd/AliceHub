package io.github.kichikuou.xsystem4;

import android.app.Activity;
import android.app.AlertDialog;
import android.view.ContextThemeWrapper;
import android.view.View;
import android.view.ViewGroup;
import android.widget.EditText;
import android.widget.TextView;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.ConscryptMode;
import org.robolectric.shadows.ShadowAlertDialog;

import java.lang.reflect.Method;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import java.util.Map;
import java.util.Set;

import kotlin.Triple;
import kotlin.Unit;
import kotlin.jvm.functions.Function0;
import kotlin.jvm.functions.Function1;

import static org.junit.Assert.*;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
@ConscryptMode(ConscryptMode.Mode.OFF)
public class FloatingModifierDialogThemeTest {

    private static void collectViews(View root, List<View> out) {
        if (root == null) return;
        out.add(root);
        if (root instanceof ViewGroup) {
            ViewGroup vg = (ViewGroup) root;
            for (int i = 0; i < vg.getChildCount(); i++) {
                collectViews(vg.getChildAt(i), out);
            }
        }
    }

    private static void assertDialogCustomViewsThemedAndReadable(Activity rawGameActivity, AlertDialog dlg) {
        assertNotNull("Expected AlertDialog to be shown", dlg);
        ViewGroup custom = dlg.findViewById(android.R.id.custom);
        assertNotNull("Expected custom view container inside AlertDialog", custom);

        int surfaceBg = dlg.getContext().getColor(R.color.ui_surface_dialog);
        int expectedPrimary = dlg.getContext().getColor(R.color.ui_text_primary);
        int expectedSecondary = dlg.getContext().getColor(R.color.ui_text_secondary);

        List<View> all = new ArrayList<>();
        collectViews(custom, all);

        int editCount = 0;
        int labelCount = 0;
        for (View v : all) {
            if (v == custom) continue;
            assertNotSame("Custom dialog child must not inherit raw AppTheme Activity context: " + v,
                    rawGameActivity, v.getContext());
            assertTrue("Custom dialog child should use wrapped dialog theme context: " + v,
                    v.getContext() instanceof ContextThemeWrapper);

            if (v instanceof EditText) {
                editCount++;
                EditText et = (EditText) v;
                int fg = et.getCurrentTextColor();
                assertEquals("EditText text color should match ui_text_primary", expectedPrimary, fg);
                float ratio = UiKit.INSTANCE.contrastRatio(fg, surfaceBg);
                assertTrue("EditText contrast on dialog surface too low: " + ratio, ratio >= 7.0f);
            } else if (v instanceof TextView) {
                labelCount++;
                TextView tv = (TextView) v;
                int fg = tv.getCurrentTextColor();
                assertTrue("Label color should match ui_text_primary or ui_text_secondary",
                        fg == expectedPrimary || fg == expectedSecondary);
                float ratio = UiKit.INSTANCE.contrastRatio(fg, surfaceBg);
                assertTrue("Label contrast on dialog surface too low: " + ratio, ratio >= 4.5f);
            }
        }
        assertTrue("Expected at least one EditText in form dialog", editCount >= 1);
        assertTrue("Expected non-negative label count", labelCount >= 0);
    }

    private void verifyAllModifierFormDialogs(int themeMode) throws Exception {
        try (ActivityController<Activity> c = Robolectric.buildActivity(Activity.class).create().start().resume()) {
            Activity rawGameActivity = c.get();
            AppSettings.INSTANCE.setThemeMode(rawGameActivity, themeMode);
            // Reproduce XSystem4Activity's AndroidManifest theme (@style/AppTheme = Theme.NoTitleBar.Fullscreen).
            rawGameActivity.setTheme(R.style.AppTheme);

            FloatingModifierOverlay overlay = new FloatingModifierOverlay(rawGameActivity);

            // 1. Dohna economy/resources form dialog (summary + labels + numeric EditTexts)
            Method showDohna = FloatingModifierOverlay.class.getDeclaredMethod(
                    "showDohnaFormDialog",
                    String.class, String.class, List.class, boolean.class, Set.class,
                    String.class, Function0.class, Function1.class);
            showDohna.setAccessible(true);
            List<Triple<String, String, Integer>> dohnaFields = Arrays.asList(
                    new Triple<>("ddMoney", "持有资金 0~999999999", 67420),
                    new Triple<>("ddDay", "当前天数 1~99999", 13),
                    new Triple<>("ddTp", "当前调教点 TP", 3));
            Function1<Map<String, Integer>, Unit> noopApply = m -> Unit.INSTANCE;
            showDohna.invoke(overlay, "经营与资源", "基地日常 · 店面: 5/6", dohnaFields, true,
                    Collections.emptySet(), null, null, noopApply);
            AlertDialog dohnaDlg = ShadowAlertDialog.getLatestAlertDialog();
            assertDialogCustomViewsThemedAndReadable(rawGameActivity, dohnaDlg);
            dohnaDlg.dismiss();

            // 2. Generic numeric input dialog
            Method showNum = FloatingModifierOverlay.class.getDeclaredMethod(
                    "showNumberInputDialog", String.class, List.class, boolean.class);
            showNum.setAccessible(true);
            showNum.invoke(overlay, "数值修改", Collections.singletonList(new Triple<>("gold", "金钱", 9999)), false);
            AlertDialog numDlg = ShadowAlertDialog.getLatestAlertDialog();
            assertDialogCustomViewsThemedAndReadable(rawGameActivity, numDlg);
            numDlg.dismiss();

            // 3. Cheat code dialog
            Method showCheat = FloatingModifierOverlay.class.getDeclaredMethod("showCheatCodeDialog", String.class);
            showCheat.setAccessible(true);
            showCheat.invoke(overlay, "whosyourdaddy");
            AlertDialog cheatDlg = ShadowAlertDialog.getLatestAlertDialog();
            assertDialogCustomViewsThemedAndReadable(rawGameActivity, cheatDlg);
            cheatDlg.dismiss();
        }
    }

    @Test
    public void modifierFormDialogsHaveReadableContrastInLightMode() throws Exception {
        verifyAllModifierFormDialogs(AppSettings.THEME_LIGHT);
    }

    @Test
    public void modifierFormDialogsHaveReadableContrastInDarkMode() throws Exception {
        verifyAllModifierFormDialogs(AppSettings.THEME_DARK);
    }
}
