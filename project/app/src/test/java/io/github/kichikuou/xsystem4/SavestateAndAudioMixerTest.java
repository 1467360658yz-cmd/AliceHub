package io.github.kichikuou.xsystem4;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Context;
import android.os.Looper;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.ListView;
import android.widget.SeekBar;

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
import java.util.concurrent.atomic.AtomicReference;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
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

        // SharedPreferences fallback survives deletion of modifier_config.json
        assertTrue(configFile.delete());
        GameModifierBridge.AudioMixerConfig fromPrefs = bridge.getAudioMixerConfig(context, "DohnaDohna");
        assertEquals(loaded, fromPrefs);

        // Resetting back to defaults removes the key from persisted JSON
        bridge.setAudioMixerConfig(context, "DohnaDohna", new GameModifierBridge.AudioMixerConfig());
        JSONObject disk = new JSONObject(new String(Files.readAllBytes(configFile.toPath()), StandardCharsets.UTF_8));
        JSONObject mixerMap = disk.getJSONObject("game_audio_mixer");
        assertFalse(mixerMap.has("DohnaDohna"));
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
