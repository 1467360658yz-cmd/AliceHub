package io.github.kichikuou.xsystem4;

import android.content.Context;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.annotation.Config;

import java.util.List;

import kotlin.Pair;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
public class QuickSaveAndGamepadShortcutsTest {
    private Context context;

    @Before
    public void setUp() {
        context = RuntimeEnvironment.getApplication();
        AppSettings.INSTANCE.setLanguageMode(context, AppSettings.LANG_ZH);
    }

    @Test
    public void gamepadBridgeDefinesCanonicalQuickSaveAndLoadEmuIds() {
        assertEquals(6, GamepadBridge.EMU_QUICKSAVE);
        assertEquals(7, GamepadBridge.EMU_QUICKLOAD);

        List<Pair<String, List<KeyActionEntry>>> catalog = GamepadBridge.INSTANCE.buildKeyActionCatalog();
        KeyActionEntry quickSaveEntry = null;
        KeyActionEntry quickLoadEntry = null;
        for (Pair<String, List<KeyActionEntry>> group : catalog) {
            for (KeyActionEntry entry : group.getSecond()) {
                GamepadActionSpec spec = entry.getAction();
                if (spec.getType() == GamepadBridge.ACTION_EMU_CMD && spec.getCode() == GamepadBridge.EMU_QUICKSAVE) {
                    quickSaveEntry = entry;
                } else if (spec.getType() == GamepadBridge.ACTION_EMU_CMD && spec.getCode() == GamepadBridge.EMU_QUICKLOAD) {
                    quickLoadEntry = entry;
                }
            }
        }
        assertNotNull("Catalog must include bindable Quick Save action", quickSaveEntry);
        assertNotNull("Catalog must include bindable Quick Load action", quickLoadEntry);
        assertEquals("即时存档", quickSaveEntry.getLabelZh());
        assertEquals("クイックセーブ", quickSaveEntry.getLabelJa());
        assertEquals("Quick Save", quickSaveEntry.getLabelEn());
        assertEquals("即时读档", quickLoadEntry.getLabelZh());
        assertEquals("クイックロード", quickLoadEntry.getLabelJa());
        assertEquals("Quick Load", quickLoadEntry.getLabelEn());
    }

    @Test
    public void gamepadBridgeFormatsQuickSaveAndLoadLabelsAcrossLocales() {
        GamepadActionSpec saveSpec = new GamepadActionSpec(GamepadBridge.ACTION_EMU_CMD, GamepadBridge.EMU_QUICKSAVE, 0, false);
        GamepadActionSpec loadSpec = new GamepadActionSpec(GamepadBridge.ACTION_EMU_CMD, GamepadBridge.EMU_QUICKLOAD, 0, false);

        AppSettings.INSTANCE.setLanguageMode(context, AppSettings.LANG_ZH);
        assertEquals("即时存档", GamepadBridge.INSTANCE.formatActionLabel(context, saveSpec));
        assertEquals("即时读档", GamepadBridge.INSTANCE.formatActionLabel(context, loadSpec));

        AppSettings.INSTANCE.setLanguageMode(context, AppSettings.LANG_JA);
        assertEquals("クイックセーブ", GamepadBridge.INSTANCE.formatActionLabel(context, saveSpec));
        assertEquals("クイックロード", GamepadBridge.INSTANCE.formatActionLabel(context, loadSpec));

        AppSettings.INSTANCE.setLanguageMode(context, AppSettings.LANG_EN);
        assertEquals("Quick Save", GamepadBridge.INSTANCE.formatActionLabel(context, saveSpec));
        assertEquals("Quick Load", GamepadBridge.INSTANCE.formatActionLabel(context, loadSpec));
    }

    @Test
    public void quickSaveShortcutToastFormatsSuccessEmptyAndErrorStates() {
        AppSettings.INSTANCE.setLanguageMode(context, AppSettings.LANG_ZH);
        String saved = XSystem4Activity.formatQuickSaveShortcutToast(
                context, false, new GameModifierBridge.QuickSaveOpResult(true, 1, 1700000000000L, null, null));
        assertEquals("已即时存档 (槽位 1)", saved);

        String loaded = XSystem4Activity.formatQuickSaveShortcutToast(
                context, true, new GameModifierBridge.QuickSaveOpResult(true, 1, 0L, null, null));
        assertEquals("已读取即时存档 (槽位 1)", loaded);

        String empty = XSystem4Activity.formatQuickSaveShortcutToast(
                context, true, new GameModifierBridge.QuickSaveOpResult(false, 1, 0L, null, "slot_empty"));
        assertEquals("槽位 1 暂无即时存档", empty);

        String unsupported = XSystem4Activity.formatQuickSaveShortcutToast(
                context, false, new GameModifierBridge.QuickSaveOpResult(false, 1, 0L, null, "unsupported"));
        assertEquals("当前引擎暂不支持即时存档", unsupported);

        AppSettings.INSTANCE.setLanguageMode(context, AppSettings.LANG_EN);
        assertEquals(
                "Quick Saved (Slot 1)",
                XSystem4Activity.formatQuickSaveShortcutToast(
                        context, false, new GameModifierBridge.QuickSaveOpResult(true, 1, 0L, null, null))
        );
        assertEquals(
                "Slot 1 is empty",
                XSystem4Activity.formatQuickSaveShortcutToast(
                        context, true, new GameModifierBridge.QuickSaveOpResult(false, 1, 0L, null, "slot_empty"))
        );
    }

    @Test
    public void screenshotSavedMessageIncludesGalleryFolderAndFallbackLocation() {
        AppSettings.INSTANCE.setLanguageMode(context, AppSettings.LANG_ZH);
        String galleryMsg = XSystem4Activity.formatCleanScreenshotSavedMessage(
                context, "AliceHub_Rance10_20261216_010203_456.png", true, "Pictures/AliceHub");
        assertTrue(galleryMsg.contains("Pictures/AliceHub"));
        assertTrue(galleryMsg.contains("AliceHub_Rance10_20261216_010203_456.png"));

        String fallbackMsg = XSystem4Activity.formatCleanScreenshotSavedMessage(
                context, "AliceHub_Rance10_20261216_010203_456.png", false, "screenshots");
        assertTrue(fallbackMsg.contains("screenshots"));
        assertTrue(fallbackMsg.contains("AliceHub_Rance10_20261216_010203_456.png"));
    }
}
