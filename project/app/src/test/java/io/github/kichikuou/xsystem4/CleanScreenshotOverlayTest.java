package io.github.kichikuou.xsystem4;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Context;
import android.content.Intent;
import android.content.res.ColorStateList;
import android.os.Looper;
import android.view.View;
import android.widget.ListView;
import android.widget.Switch;

import kotlin.Pair;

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
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.List;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
public class CleanScreenshotOverlayTest {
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
    public void screenshotOverlayEnabledPersistsIncrementsSeqAndSurvivesJsonDeletion() throws Exception {
        GameModifierBridge bridge = GameModifierBridge.INSTANCE;
        assertFalse(bridge.isScreenshotOverlayEnabled(context, "Rance10"));
        int seqBefore = bridge.getConfigSeq(context);

        bridge.setScreenshotOverlayEnabled(context, "Rance10", true);
        assertTrue(bridge.isScreenshotOverlayEnabled(context, "Rance10"));
        assertTrue("Expected config_seq to increment", bridge.getConfigSeq(context) > seqBefore);

        JSONObject disk = new JSONObject(new String(Files.readAllBytes(configFile.toPath()), StandardCharsets.UTF_8));
        assertTrue(disk.getBoolean("screenshot_overlay_enabled"));

        // Writes go solely to modifier_config.json; legacy SharedPreferences stays read-only fallback.
        android.content.SharedPreferences prefs =
                context.getSharedPreferences("game_modifier_prefs", Context.MODE_PRIVATE);
        assertFalse(prefs.contains("screenshot_overlay_enabled"));

        assertTrue(configFile.delete());
        prefs.edit()
                .putBoolean("floating_default_on_v1", true)
                .putBoolean("ctrl_default_off_v2", true)
                .putBoolean("screenshot_overlay_enabled", true)
                .commit();
        assertTrue(bridge.isScreenshotOverlayEnabled(context, "Rance10"));

        bridge.setScreenshotOverlayEnabled(context, "Rance10", false);
        assertFalse(bridge.isScreenshotOverlayEnabled(context, "Rance10"));
    }

    @Test
    public void screenshotOverlayPositionDefaultsClampsAndPersists() throws Exception {
        GameModifierBridge bridge = GameModifierBridge.INSTANCE;

        Pair<Float, Float> defPos = bridge.getScreenshotOverlayPosition(context, "Rance10");
        assertEquals(GameModifierBridge.SCREENSHOT_OVERLAY_POS_UNSET, defPos.getFirst(), 0.0001f);
        assertEquals(GameModifierBridge.SCREENSHOT_OVERLAY_POS_UNSET, defPos.getSecond(), 0.0001f);
        assertFalse(bridge.hasCustomScreenshotOverlayPosition(defPos));

        // Normal valid normalized position persists to JSON without writing SharedPreferences.
        bridge.setScreenshotOverlayPosition(context, "Rance10", 0.82f, 0.14f);
        Pair<Float, Float> loaded = bridge.getScreenshotOverlayPosition(context, "Rance10");
        assertTrue(bridge.hasCustomScreenshotOverlayPosition(loaded));
        assertEquals(0.82f, loaded.getFirst(), 0.0001f);
        assertEquals(0.14f, loaded.getSecond(), 0.0001f);

        android.content.SharedPreferences prefs =
                context.getSharedPreferences("game_modifier_prefs", Context.MODE_PRIVATE);
        assertFalse(prefs.contains("screenshot_overlay_x"));
        assertTrue(configFile.delete());
        prefs.edit()
                .putBoolean("floating_default_on_v1", true)
                .putBoolean("ctrl_default_off_v2", true)
                .putFloat("screenshot_overlay_x", 0.82f)
                .putFloat("screenshot_overlay_y", 0.14f)
                .commit();
        Pair<Float, Float> fromPrefs = bridge.getScreenshotOverlayPosition(context, "Rance10");
        assertEquals(0.82f, fromPrefs.getFirst(), 0.0001f);
        assertEquals(0.14f, fromPrefs.getSecond(), 0.0001f);

        // Out-of-range coordinates clamp strictly into 0f..1f
        bridge.setScreenshotOverlayPosition(context, "Rance10", -0.75f, 2.35f);
        Pair<Float, Float> clamped = bridge.getScreenshotOverlayPosition(context, "Rance10");
        assertEquals(0f, clamped.getFirst(), 0.0001f);
        assertEquals(1f, clamped.getSecond(), 0.0001f);

        // Non-finite coordinates are safely ignored without clobbering stored position
        bridge.setScreenshotOverlayPosition(context, "Rance10", Float.NaN, 0.5f);
        bridge.setScreenshotOverlayPosition(context, "Rance10", 0.5f, Float.POSITIVE_INFINITY);
        Pair<Float, Float> unchanged = bridge.getScreenshotOverlayPosition(context, "Rance10");
        assertEquals(0f, unchanged.getFirst(), 0.0001f);
        assertEquals(1f, unchanged.getSecond(), 0.0001f);

        // Reset restores sentinel (-1f, -1f)
        bridge.resetScreenshotOverlayPosition(context);
        Pair<Float, Float> reset = bridge.getScreenshotOverlayPosition(context, "Rance10");
        assertEquals(GameModifierBridge.SCREENSHOT_OVERLAY_POS_UNSET, reset.getFirst(), 0.0001f);
        assertEquals(GameModifierBridge.SCREENSHOT_OVERLAY_POS_UNSET, reset.getSecond(), 0.0001f);
        assertFalse(bridge.hasCustomScreenshotOverlayPosition(reset));
    }

    @Test
    public void screenshotOverlayPositionSanitizesCorruptedDiskJson() throws Exception {
        GameModifierBridge bridge = GameModifierBridge.INSTANCE;
        JSONObject disk = new JSONObject();
        disk.put("screenshot_overlay_enabled", true);
        disk.put("screenshot_overlay_x", 1.8);
        disk.put("screenshot_overlay_y", 0.4);
        Files.write(configFile.toPath(), disk.toString().getBytes(StandardCharsets.UTF_8));

        Pair<Float, Float> clamped = bridge.getScreenshotOverlayPosition(context);
        assertEquals(1f, clamped.getFirst(), 0.0001f);
        assertEquals(0.4f, clamped.getSecond(), 0.0001f);

        // Negative coordinate on disk is treated as unset sentinel for both axes
        disk.put("screenshot_overlay_x", -0.2);
        disk.put("screenshot_overlay_y", 0.4);
        Files.write(configFile.toPath(), disk.toString().getBytes(StandardCharsets.UTF_8));

        Pair<Float, Float> unset = bridge.getScreenshotOverlayPosition(context);
        assertEquals(GameModifierBridge.SCREENSHOT_OVERLAY_POS_UNSET, unset.getFirst(), 0.0001f);
        assertEquals(GameModifierBridge.SCREENSHOT_OVERLAY_POS_UNSET, unset.getSecond(), 0.0001f);
    }

    @Test
    public void cleanScreenshotFileNameSanitizesGameNameAndFormatsTimestamp() {
        assertEquals("Rance10", XSystem4Activity.sanitizeScreenshotGameName("Rance10"));
        assertEquals("Rance_10_CN", XSystem4Activity.sanitizeScreenshotGameName("  Rance:10/CN*  "));
        assertEquals("Game", XSystem4Activity.sanitizeScreenshotGameName("   /...///   "));
        assertEquals("Game", XSystem4Activity.sanitizeScreenshotGameName(null));

        String fileName = XSystem4Activity.buildCleanScreenshotFileName("Dohna/Dohna", 1700000000123L);
        assertTrue(
                "Unexpected filename format: " + fileName,
                fileName.matches("^AliceHub_Dohna_Dohna_\\d{8}_\\d{6}_\\d{3}\\.png$")
        );
    }

    @Test
    public void floatingMenuExposesCleanScreenshotActionAndOverlayToggle() {
        try (ActivityController<Activity> controller = Robolectric.buildActivity(Activity.class).setup()) {
            Activity host = controller.get();
            FloatingModifierOverlay overlay = new FloatingModifierOverlay(host);
            overlay.attach();
            overlay.openMainMenu();
            Shadows.shadowOf(Looper.getMainLooper()).idle();

            AlertDialog dlg = ShadowAlertDialog.getLatestAlertDialog();
            assertTrue(dlg.isShowing());
            ListView list = dlg.getListView();
            assertNotNull(list);
            List<String> labels = new ArrayList<>();
            int toggleIndex = -1;
            boolean hasAction = false;
            for (int i = 0; i < list.getAdapter().getCount(); i++) {
                String label = list.getAdapter().getItem(i).toString();
                labels.add(label);
                if (label.contains("一键纯净截图") || label.contains("Clean Screenshot")) {
                    hasAction = true;
                }
                if (label.contains("纯净截图悬浮窗") || label.contains("Screenshot Overlay")) {
                    toggleIndex = i;
                }
            }
            assertTrue("Expected one-tap clean screenshot menu action in " + labels, hasAction);
            assertTrue("Expected screenshot overlay toggle row in " + labels, toggleIndex >= 0);
            assertTrue(
                    "Expected initial OFF label, got: " + labels.get(toggleIndex),
                    labels.get(toggleIndex).contains("关") || labels.get(toggleIndex).contains("OFF")
            );

            // Toggle ON from the menu
            list.performItemClick(list.getChildAt(toggleIndex), toggleIndex, toggleIndex);
            Shadows.shadowOf(Looper.getMainLooper()).idle();
            assertTrue(GameModifierBridge.INSTANCE.isScreenshotOverlayEnabled(host));

            // Re-open menu and confirm updated ON label
            overlay.openMainMenu();
            Shadows.shadowOf(Looper.getMainLooper()).idle();
            AlertDialog reopened = ShadowAlertDialog.getLatestAlertDialog();
            ListView list2 = reopened.getListView();
            boolean foundOn = false;
            for (int i = 0; i < list2.getAdapter().getCount(); i++) {
                String label = list2.getAdapter().getItem(i).toString();
                if ((label.contains("纯净截图悬浮窗") || label.contains("Screenshot Overlay"))
                        && (label.contains("开") || label.contains("ON"))) {
                    foundOn = true;
                }
            }
            assertTrue("Expected ON label after toggling", foundOn);
            reopened.dismiss();
            overlay.detach();
        }
    }

    @Test
    public void gameModifierActivityShowsTintedScreenshotOverlaySwitchForAllEngines() {
        String[] gameIds = new String[]{
                GameCatalog.ID_RANCE10,
                GameCatalog.ID_ESCALAYER,
                GameCatalog.ID_RANCE1CLASSIC
        };
        for (String gameId : gameIds) {
            GameModifierBridge.INSTANCE.setScreenshotOverlayEnabled(context, false);
            Intent intent = new Intent(context, GameModifierActivity.class)
                    .putExtra(GameModifierActivity.EXTRA_GAME_ID, gameId);
            try (ActivityController<GameModifierActivity> controller =
                         Robolectric.buildActivity(GameModifierActivity.class, intent).setup()) {
                GameModifierActivity act = controller.get();
                SaveScreenLoadingTest.await(() -> act.findViewById(R.id.switch_screenshot_overlay).isEnabled());

                Switch sw = act.findViewById(R.id.switch_screenshot_overlay);
                Switch ctrlSw = act.findViewById(R.id.switch_ctrl_overlay);
                assertNotNull(sw);
                assertEquals(View.VISIBLE, sw.getVisibility());
                assertFalse("Should default to OFF for " + gameId, sw.isChecked());

                ColorStateList swTint = sw.getThumbTintList();
                ColorStateList ctrlTint = ctrlSw.getThumbTintList();
                assertNotNull("Switch should receive dynamic theme tint", swTint);
                assertNotNull(ctrlTint);
                int[] checkedState = new int[]{android.R.attr.state_checked};
                assertEquals(
                        ctrlTint.getColorForState(checkedState, 0),
                        swTint.getColorForState(checkedState, 0)
                );

                sw.setChecked(true);
                SaveScreenLoadingTest.await(() -> act.findViewById(R.id.switch_screenshot_overlay).isEnabled());
                assertTrue("Toggling switch should persist ON for " + gameId,
                        GameModifierBridge.INSTANCE.isScreenshotOverlayEnabled(context));
            }
        }
    }
}
