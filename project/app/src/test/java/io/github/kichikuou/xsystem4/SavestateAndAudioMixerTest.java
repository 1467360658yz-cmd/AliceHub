package io.github.kichikuou.xsystem4;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.drawable.BitmapDrawable;
import android.os.Looper;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.ImageButton;
import android.widget.ImageView;
import android.widget.ListView;
import android.widget.SeekBar;
import android.widget.TextView;

import org.json.JSONArray;
import org.json.JSONObject;
import org.junit.After;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.Shadows;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowAlertDialog;

import java.io.File;
import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.atomic.AtomicReference;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertTrue;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
public class SavestateAndAudioMixerTest {
    private Context context;
    private File configFile;

    @Before
    public void setUp() {
        context = RuntimeEnvironment.getApplication();
        configFile = new File(context.getFilesDir(), "modifier_config.json");
        if (configFile.exists()) {
            assertTrue(configFile.delete());
        }
        context.getSharedPreferences("game_modifier_prefs", Context.MODE_PRIVATE)
                .edit()
                .clear()
                .commit();
        GameModifierBridge.INSTANCE.clearActiveUiScaleGameKey();
    }

    @After
    public void tearDown() {
        GameModifierBridge.INSTANCE.clearActiveUiScaleGameKey();
        if (configFile != null && configFile.exists()) {
            configFile.delete();
        }
    }

    @Test
    public void perGameAudioMixerConfigPersistsClampsAndRestoresFromPrefsFallback() throws Exception {
        GameModifierBridge bridge = GameModifierBridge.INSTANCE;
        GameModifierBridge.AudioMixerConfig def = bridge.getAudioMixerConfig(context, "DohnaDohna");
        assertTrue(def.isDefault());
        assertEquals(100, def.getMasterPct());
        assertEquals(100, def.getBgmPct());
        assertEquals(100, def.getSePct());
        assertEquals(100, def.getVoicePct());
        assertEquals(0, def.getMuteMask());

        GameModifierBridge.AudioMixerConfig custom = new GameModifierBridge.AudioMixerConfig(
                999, 60, -10, 180,
                GameModifierBridge.AUDIO_MIXER_MUTE_SE | 0xF0
        );
        bridge.setAudioMixerConfig(context, "/games/DohnaDohna/", custom);

        GameModifierBridge.AudioMixerConfig loaded = bridge.getAudioMixerConfig(context, "DohnaDohna");
        assertEquals(150, loaded.getMasterPct());
        assertEquals(60, loaded.getBgmPct());
        assertEquals(0, loaded.getSePct());
        assertEquals(180, loaded.getVoicePct());
        assertEquals(GameModifierBridge.AUDIO_MIXER_MUTE_SE, loaded.getMuteMask());
        assertFalse(loaded.isDefault());

        // Other games stay unaffected
        assertTrue(bridge.getAudioMixerConfig(context, "Rance10").isDefault());

        // Writes go strictly to modifier_config.json without writing cross-process SharedPreferences.
        android.content.SharedPreferences prefs =
                context.getSharedPreferences("game_modifier_prefs", Context.MODE_PRIVATE);
        assertFalse(prefs.contains("game_audio_mixer"));

        // Resetting back to defaults removes the key from persisted JSON
        bridge.setAudioMixerConfig(context, "DohnaDohna", new GameModifierBridge.AudioMixerConfig());
        JSONObject disk = new JSONObject(new String(Files.readAllBytes(configFile.toPath()), StandardCharsets.UTF_8));
        JSONObject mixerMap = disk.getJSONObject("game_audio_mixer");
        assertFalse(mixerMap.has("DohnaDohna"));

        // Legacy SharedPreferences remains a read-only migration fallback when modifier_config.json is absent.
        assertTrue(configFile.delete());
        JSONObject legacyEntry = new JSONObject()
                .put("master", 150)
                .put("bgm", 60)
                .put("se", 0)
                .put("voice", 180)
                .put("muteMask", GameModifierBridge.AUDIO_MIXER_MUTE_SE);
        prefs.edit()
                .putBoolean("floating_default_on_v1", true)
                .putBoolean("ctrl_default_off_v2", true)
                .putString("game_audio_mixer", new JSONObject().put("DohnaDohna", legacyEntry).toString())
                .commit();
        GameModifierBridge.AudioMixerConfig fromPrefs = bridge.getAudioMixerConfig(context, "DohnaDohna");
        assertEquals(loaded, fromPrefs);
    }

    @Test
    public void audioMixerBadgeFormattingCoversMuteSingleAndCustomStates() {
        GameModifierBridge bridge = GameModifierBridge.INSTANCE;
        kotlin.jvm.functions.Function3<String, String, String, String> zh = (z, j, e) -> z;

        assertEquals("默认", bridge.formatAudioMixerBadge(new GameModifierBridge.AudioMixerConfig(), zh));
        assertEquals(
                "已静音",
                bridge.formatAudioMixerBadge(
                        new GameModifierBridge.AudioMixerConfig(100, 100, 100, 100, GameModifierBridge.AUDIO_MIXER_MUTE_MASTER),
                        zh
                )
        );
        assertEquals(
                "BGM 60%",
                bridge.formatAudioMixerBadge(new GameModifierBridge.AudioMixerConfig(100, 60, 100, 100, 0), zh)
        );
        assertEquals(
                "已调音",
                bridge.formatAudioMixerBadge(new GameModifierBridge.AudioMixerConfig(100, 60, 100, 150, 0), zh)
        );
    }

    @Test
    public void floatingMenuIncludesQuickSaveAndAudioMixerAndDialogRevertsOnCancel() {
        try (ActivityController<Activity> controller = Robolectric.buildActivity(Activity.class).setup()) {
            Activity host = controller.get();
            FloatingModifierOverlay overlay = new FloatingModifierOverlay(host);
            overlay.attach();
            overlay.openMainMenu();
            Shadows.shadowOf(Looper.getMainLooper()).idle();

            AlertDialog menuDialog = ShadowAlertDialog.getLatestAlertDialog();
            assertTrue(menuDialog.isShowing());
            ListView menuList = menuDialog.getListView();
            assertNotNull(menuList);
            List<String> labels = new ArrayList<>();
            for (int i = 0; i < menuList.getAdapter().getCount(); i++) {
                labels.add(menuList.getAdapter().getItem(i).toString());
            }
            assertTrue("Expected speed item first", labels.get(0).contains("1.0x"));
            assertTrue("Expected Quick Save item", labels.stream().anyMatch(s -> s.contains("即时存档") || s.contains("Quick Save")));
            assertTrue("Expected Audio Mixer item", labels.stream().anyMatch(s -> s.contains("独立混音器") || s.contains("Audio Mixer")));
            menuDialog.dismiss();

            // Verify AudioMixerDialog live preview + cancel rollback
            GameModifierBridge.AudioMixerConfig initial = new GameModifierBridge.AudioMixerConfig(100, 80, 100, 120, 0);
            AtomicReference<GameModifierBridge.AudioMixerConfig> lastPreview = new AtomicReference<>(initial);
            AtomicReference<GameModifierBridge.AudioMixerConfig> saved = new AtomicReference<>(null);

            AudioMixerDialog.INSTANCE.show(
                    host,
                    0xFF3366CC,
                    initial,
                    true,
                    true,
                    () -> new AlertDialog.Builder(AppSettings.INSTANCE.wrapDialogContext(host)),
                    cfg -> {
                        lastPreview.set(cfg);
                        return kotlin.Unit.INSTANCE;
                    },
                    (cfg, isReset) -> {
                        saved.set(cfg);
                        return kotlin.Unit.INSTANCE;
                    }
            );
            Shadows.shadowOf(Looper.getMainLooper()).idle();
            AlertDialog mixerDlg = ShadowAlertDialog.getLatestAlertDialog();
            assertTrue(mixerDlg.isShowing());

            // Should have 4 SeekBars when hasVoice == true
            List<SeekBar> bars = new ArrayList<>();
            collectViews(mixerDlg.getWindow().getDecorView(), SeekBar.class, bars);
            assertEquals(4, bars.size());

            // Clicking first Mute button previews muted Master; Cancel reverts to initial
            List<Button> muteBtns = new ArrayList<>();
            collectButtonsContaining(mixerDlg.getWindow().getDecorView(), "静音", "Mute", muteBtns);
            assertTrue(muteBtns.size() >= 4);
            muteBtns.get(0).performClick();
            Shadows.shadowOf(Looper.getMainLooper()).idle();
            assertTrue(lastPreview.get().isMuted(GameModifierBridge.AUDIO_MIXER_MUTE_MASTER));

            mixerDlg.getButton(AlertDialog.BUTTON_NEGATIVE).performClick();
            Shadows.shadowOf(Looper.getMainLooper()).idle();
            assertEquals(initial, lastPreview.get());
            assertEquals(null, saved.get());

            overlay.detach();
        }
    }

    @Test
    public void quickSaveListJsonParsesTenSlotsWithoutFourSlotCap() throws Exception {
        JSONArray slotsArr = new JSONArray();
        for (int slot = 1; slot <= 10; slot++) {
            JSONObject item = new JSONObject();
            item.put("slot", slot);
            boolean exists = (slot == 1 || slot == 5 || slot == 10);
            item.put("exists", exists);
            item.put("compatible", exists && slot != 5);
            item.put("timestampMs", exists ? 1700000000000L + slot * 1000L : 0L);
            if (slot == 10) {
                item.put("thumbnailPath", "/tmp/slot_10.png");
                item.put("sizeBytes", 65536L);
            }
            slotsArr.put(item);
        }
        JSONObject payload = new JSONObject();
        payload.put("supported", true);
        payload.put("maxSlots", 10);
        payload.put("slots", slotsArr);

        GameModifierBridge.QuickSaveListResult parsed =
                GameModifierBridge.INSTANCE.parseQuickSaveListJson(payload.toString());
        assertTrue(parsed.getSupported());
        assertEquals(10, parsed.getMaxSlots());
        assertEquals(10, parsed.getSlots().size());
        for (int i = 0; i < 10; i++) {
            assertEquals(i + 1, parsed.getSlots().get(i).getSlot());
        }
        assertTrue(parsed.getSlots().get(0).getExists());
        assertTrue(parsed.getSlots().get(0).getCompatible());
        assertTrue(parsed.getSlots().get(4).getExists());
        assertFalse(parsed.getSlots().get(4).getCompatible());
        GameModifierBridge.QuickSaveSlotInfo slot10 = parsed.getSlots().get(9);
        assertEquals(10, slot10.getSlot());
        assertTrue(slot10.getExists());
        assertTrue(slot10.getCompatible());
        assertEquals(1700000010000L, slot10.getTimestampMs());
        assertEquals("/tmp/slot_10.png", slot10.getThumbnailPath());
        assertEquals(65536L, slot10.getSizeBytes());

        // Omitted maxSlots falls back to actual slot array length (10)
        payload.remove("maxSlots");
        GameModifierBridge.QuickSaveListResult fallbackParsed =
                GameModifierBridge.INSTANCE.parseQuickSaveListJson(payload.toString());
        assertEquals(10, fallbackParsed.getMaxSlots());
        assertEquals(10, fallbackParsed.getSlots().size());

        GameModifierBridge.QuickSaveOpResult deleteOp =
                GameModifierBridge.INSTANCE.parseQuickSaveOpResult("{\"ok\":true,\"slot\":10}", 10);
        assertTrue(deleteOp.getOk());
        assertEquals(10, deleteOp.getSlot());
    }

    @Test
    public void quickSaveDialogRendersTenSlotsWithTrashIconAndTwoStepDeleteConfirmation() throws Exception {
        File thumbFile = new File(context.getCacheDir(), "qs_test_slot10.png");
        Bitmap seedBmp = Bitmap.createBitmap(8, 8, Bitmap.Config.ARGB_8888);
        try (FileOutputStream fos = new FileOutputStream(thumbFile)) {
            assertTrue(seedBmp.compress(Bitmap.CompressFormat.PNG, 100, fos));
        } finally {
            seedBmp.recycle();
        }

        List<GameModifierBridge.QuickSaveSlotInfo> state = new ArrayList<>();
        for (int slot = 1; slot <= 10; slot++) {
            boolean exists = (slot == 2 || slot == 10);
            state.add(new GameModifierBridge.QuickSaveSlotInfo(
                    slot,
                    exists,
                    exists,
                    exists ? 1700000000000L + slot * 1000L : 0L,
                    slot == 10 ? thumbFile.getAbsolutePath() : null,
                    exists ? 4096L : 0L
            ));
        }
        List<Integer> deletedSlots = new ArrayList<>();
        QuickSaveDialog.Backend fakeBackend = new QuickSaveDialog.Backend() {
            @Override
            public GameModifierBridge.QuickSaveListResult listQuickSaves() {
                return new GameModifierBridge.QuickSaveListResult(true, 10, new ArrayList<>(state));
            }

            @Override
            public GameModifierBridge.QuickSaveOpResult quickSave(int slot) {
                return new GameModifierBridge.QuickSaveOpResult(true, slot, 1700000099000L, null, null);
            }

            @Override
            public GameModifierBridge.QuickSaveOpResult quickLoad(int slot) {
                return new GameModifierBridge.QuickSaveOpResult(true, slot, 0L, null, null);
            }

            @Override
            public GameModifierBridge.QuickSaveOpResult quickSaveDelete(int slot) {
                deletedSlots.add(slot);
                for (int i = 0; i < state.size(); i++) {
                    if (state.get(i).getSlot() == slot) {
                        state.set(i, new GameModifierBridge.QuickSaveSlotInfo(slot, false, false, 0L, null, 0L));
                    }
                }
                return new GameModifierBridge.QuickSaveOpResult(true, slot, 0L, null, null);
            }
        };

        try (ActivityController<Activity> controller = Robolectric.buildActivity(Activity.class).setup()) {
            Activity host = controller.get();
            QuickSaveDialog.INSTANCE.showForTest(
                    host,
                    0xFF3366CC,
                    () -> new AlertDialog.Builder(AppSettings.INSTANCE.wrapDialogContext(host)),
                    null,
                    fakeBackend,
                    Runnable::run
            );
            Shadows.shadowOf(Looper.getMainLooper()).idle();

            AlertDialog quickSaveDlg = ShadowAlertDialog.getLatestAlertDialog();
            assertNotNull(quickSaveDlg);
            assertTrue(quickSaveDlg.isShowing());

            View decor = quickSaveDlg.getWindow().getDecorView();
            List<TextView> texts = new ArrayList<>();
            collectViews(decor, TextView.class, texts);
            assertTrue(
                    "Expected 10-slot description",
                    texts.stream().anyMatch(tv -> {
                        String s = tv.getText().toString();
                        return s.contains("10 个独立槽位") || s.contains("10個の独立スロット") || s.contains("10 slots");
                    })
            );
            assertFalse(
                    "Should not mention 4 slots anymore",
                    texts.stream().anyMatch(tv -> {
                        String s = tv.getText().toString();
                        return s.contains("4 个独立槽位") || s.contains("4 slots");
                    })
            );
            for (int slot = 1; slot <= 10; slot++) {
                final int expectedSlot = slot;
                assertTrue(
                        "Expected slot card for slot " + slot,
                        texts.stream().anyMatch(tv -> {
                            String s = tv.getText().toString();
                            return s.equals("槽位 " + expectedSlot)
                                    || s.equals("スロット " + expectedSlot)
                                    || s.equals("Slot " + expectedSlot);
                        })
                );
            }

            // Old text delete buttons must be gone; occupied slots use trash-can ImageButtons
            List<Button> oldTextDeleteBtns = new ArrayList<>();
            collectButtonsExact(decor, oldTextDeleteBtns, "删", "消", "×");
            assertEquals(0, oldTextDeleteBtns.size());

            List<ImageButton> deleteButtons = new ArrayList<>();
            collectViews(decor, ImageButton.class, deleteButtons);
            assertEquals(2, deleteButtons.size());
            ImageButton slot10DeleteBtn = null;
            for (ImageButton btn : deleteButtons) {
                assertEquals(ImageView.ScaleType.CENTER_INSIDE, btn.getScaleType());
                assertNotNull(btn.getDrawable());
                assertNotNull(btn.getColorFilter());
                assertNotNull(btn.getBackground());
                CharSequence desc = btn.getContentDescription();
                assertNotNull(desc);
                if (desc.toString().contains("10")) {
                    slot10DeleteBtn = btn;
                }
            }
            assertNotNull("Expected delete ImageButton for slot 10", slot10DeleteBtn);

            // Capture slot 10's thumbnail Bitmap to verify clean recycling on reload
            List<ImageView> thumbViews = new ArrayList<>();
            collectNonButtonImageViews(decor, thumbViews);
            Bitmap slot10ThumbBmp = null;
            for (ImageView iv : thumbViews) {
                if (iv.getDrawable() instanceof BitmapDrawable) {
                    slot10ThumbBmp = ((BitmapDrawable) iv.getDrawable()).getBitmap();
                }
            }
            assertNotNull("Expected decoded thumbnail bitmap for slot 10", slot10ThumbBmp);
            assertFalse(slot10ThumbBmp.isRecycled());

            // Step 1: clicking trash-can opens confirmation dialog and does NOT delete yet
            slot10DeleteBtn.performClick();
            Shadows.shadowOf(Looper.getMainLooper()).idle();
            assertTrue("Delete must not run before confirmation", deletedSlots.isEmpty());

            AlertDialog confirmDlg = ShadowAlertDialog.getLatestAlertDialog();
            assertNotNull(confirmDlg);
            assertNotSame(quickSaveDlg, confirmDlg);
            assertTrue(confirmDlg.isShowing());
            ShadowAlertDialog shadowConfirm = Shadows.shadowOf(confirmDlg);
            String confirmTitle = shadowConfirm.getTitle().toString();
            String confirmMessage = shadowConfirm.getMessage().toString();
            assertTrue(
                    "Unexpected confirm title: " + confirmTitle,
                    confirmTitle.contains("确认删除即时存档")
                            || confirmTitle.contains("クイックセーブを削除")
                            || confirmTitle.contains("Delete Quick Save")
            );
            assertTrue("Expected slot 10 in confirm message: " + confirmMessage, confirmMessage.contains("10"));

            // Cancelling confirmation leaves slot 10 intact
            confirmDlg.getButton(AlertDialog.BUTTON_NEGATIVE).performClick();
            Shadows.shadowOf(Looper.getMainLooper()).idle();
            assertFalse(confirmDlg.isShowing());
            assertTrue("Cancel must not delete slot", deletedSlots.isEmpty());

            // Step 2: clicking trash-can again and confirming deletes slot 10 and reloads UI
            slot10DeleteBtn.performClick();
            Shadows.shadowOf(Looper.getMainLooper()).idle();
            AlertDialog confirmDlg2 = ShadowAlertDialog.getLatestAlertDialog();
            assertNotNull(confirmDlg2);
            assertTrue(confirmDlg2.isShowing());
            confirmDlg2.getButton(AlertDialog.BUTTON_POSITIVE).performClick();
            Shadows.shadowOf(Looper.getMainLooper()).idle();

            assertEquals(1, deletedSlots.size());
            assertEquals(Integer.valueOf(10), deletedSlots.get(0));
            assertTrue("Old thumbnail bitmap should be recycled on reload", slot10ThumbBmp.isRecycled());

            List<ImageButton> remainingDeleteButtons = new ArrayList<>();
            collectViews(decor, ImageButton.class, remainingDeleteButtons);
            assertEquals(1, remainingDeleteButtons.size());
            assertTrue(remainingDeleteButtons.get(0).getContentDescription().toString().contains("2"));

            quickSaveDlg.dismiss();
            Shadows.shadowOf(Looper.getMainLooper()).idle();
        } finally {
            thumbFile.delete();
        }
    }

    private static void collectButtonsExact(View root, List<Button> out, String... labels) {
        if (root instanceof Button) {
            String t = ((Button) root).getText().toString();
            for (String label : labels) {
                if (t.equals(label)) {
                    out.add((Button) root);
                    break;
                }
            }
        }
        if (root instanceof ViewGroup) {
            ViewGroup vg = (ViewGroup) root;
            for (int i = 0; i < vg.getChildCount(); i++) {
                collectButtonsExact(vg.getChildAt(i), out, labels);
            }
        }
    }

    private static void collectNonButtonImageViews(View root, List<ImageView> out) {
        if (root instanceof ImageView && !(root instanceof ImageButton)) {
            out.add((ImageView) root);
        }
        if (root instanceof ViewGroup) {
            ViewGroup vg = (ViewGroup) root;
            for (int i = 0; i < vg.getChildCount(); i++) {
                collectNonButtonImageViews(vg.getChildAt(i), out);
            }
        }
    }

    private static <T extends View> void collectViews(View root, Class<T> clazz, List<T> out) {
        if (clazz.isInstance(root)) {
            out.add(clazz.cast(root));
        }
        if (root instanceof ViewGroup) {
            ViewGroup vg = (ViewGroup) root;
            for (int i = 0; i < vg.getChildCount(); i++) {
                collectViews(vg.getChildAt(i), clazz, out);
            }
        }
    }

    private static void collectButtonsContaining(View root, String zh, String en, List<Button> out) {
        if (root instanceof Button) {
            String t = ((Button) root).getText().toString();
            if (t.contains(zh) || t.contains(en)) {
                out.add((Button) root);
            }
        }
        if (root instanceof ViewGroup) {
            ViewGroup vg = (ViewGroup) root;
            for (int i = 0; i < vg.getChildCount(); i++) {
                collectButtonsContaining(vg.getChildAt(i), zh, en, out);
            }
        }
    }
}
