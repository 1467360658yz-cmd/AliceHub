package io.github.kichikuou.xsystem4;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.ComponentCallbacks2;
import android.content.Context;
import android.content.Intent;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.graphics.SurfaceTexture;
import android.os.Build;
import android.os.Environment;
import android.os.Looper;
import android.view.Display;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.EditText;
import android.widget.ListView;
import android.widget.SeekBar;
import android.widget.TextView;

import org.json.JSONObject;
import org.junit.After;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;
import org.junit.runner.RunWith;
import org.libsdl.app.SDLSurface;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.Shadows;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.ConscryptMode;
import org.robolectric.shadows.ShadowAlertDialog;
import org.robolectric.shadows.ShadowDisplayManager;
import org.robolectric.shadows.ShadowEnvironment;
import org.robolectric.util.ReflectionHelpers;

import java.io.File;
import java.io.FileOutputStream;
import java.lang.reflect.Proxy;
import java.net.InetAddress;
import java.net.ServerSocket;
import java.net.Socket;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.Collections;
import java.util.HashSet;
import java.util.List;
import java.util.Set;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicInteger;

import javax.crypto.KeyGenerator;
import javax.crypto.SecretKey;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
@ConscryptMode(ConscryptMode.Mode.OFF)
public class AndroidP1PerfTest {
    @Rule
    public final TemporaryFolder tmp = new TemporaryFolder();

    @After
    public void tearDown() {
        AiTranslateConfig.INSTANCE.setSecretKeyProviderForTest$app_debug(null);
        UiKit.INSTANCE.clearIconCaches();
    }

    private static Display.Mode mode(int id, int width, int height, float hz) throws Exception {
        return Display.Mode.class.getConstructor(int.class, int.class, int.class, float.class)
                .newInstance(id, width, height, hz);
    }

    // Task 1: LTPO Battery Saving on Android 11+ (SDLSurface.java)
    @Test
    @Config(sdk = {28, 34})
    public void sdlSurfaceLtpoAvoidsDisplayModeLockOnApi30PlusAndRetainsApi28Fallback() throws Exception {
        try (ActivityController<Activity> controller = Robolectric.buildActivity(Activity.class).setup()) {
            Activity activity = controller.get();
            Display display = activity.getWindowManager().getDefaultDisplay();
            Display.Mode active = display.getMode();
            int w = active.getPhysicalWidth(), h = active.getPhysicalHeight();
            ShadowDisplayManager.setSupportedModes(display.getDisplayId(),
                    mode(active.getModeId(), w, h, 60f),
                    mode(12, w, h, 144f),
                    mode(13, w, h, 119.88f),
                    mode(14, w, h, 90f));

            // Pre-seed a stale display mode lock to confirm API 30+ clears it cleanly.
            WindowManager.LayoutParams attrs = activity.getWindow().getAttributes();
            attrs.preferredDisplayModeId = 13;
            activity.getWindow().setAttributes(attrs);

            SurfaceTexture texture = new SurfaceTexture(0);
            class RecordingSurface extends Surface {
                int setFrameRateCalls;
                float requestedRate;
                int compatibility;
                int changeStrategy;
                RecordingSurface() { super(texture); }
                @Override public boolean isValid() { return true; }
                @Override public void setFrameRate(float rate, int compatibility, int changeStrategy) {
                    setFrameRateCalls++;
                    requestedRate = rate;
                    this.compatibility = compatibility;
                    this.changeStrategy = changeStrategy;
                }
            }
            RecordingSurface surface = new RecordingSurface();
            try {
                SurfaceHolder holder = (SurfaceHolder) Proxy.newProxyInstance(
                        getClass().getClassLoader(), new Class<?>[]{SurfaceHolder.class},
                        (proxy, method, args) -> "getSurface".equals(method.getName()) ? surface : null);
                SDLSurface view = new SDLSurface(activity, 120) {
                    @Override public SurfaceHolder getHolder() { return holder; }
                };
                view.reapplyPreferredFrameRate();

                WindowManager.LayoutParams updated = activity.getWindow().getAttributes();
                assertEquals(119.88f, updated.preferredRefreshRate, 0.01f);
                if (Build.VERSION.SDK_INT >= 30) {
                    assertEquals("API 30+ must not lock preferredDisplayModeId on LTPO displays",
                            0, updated.preferredDisplayModeId);
                    assertEquals(1, surface.setFrameRateCalls);
                    assertEquals(120f, surface.requestedRate, 0f);
                    assertEquals(Surface.FRAME_RATE_COMPATIBILITY_DEFAULT, surface.compatibility);
                    assertEquals(Surface.CHANGE_FRAME_RATE_ONLY_IF_SEAMLESS, surface.changeStrategy);
                } else {
                    assertEquals("API < 30 must keep preferredDisplayModeId fallback",
                            13, updated.preferredDisplayModeId);
                    assertEquals(0, surface.setFrameRateCalls);
                }
            } finally {
                surface.release();
                texture.release();
            }
        }
    }

    // Task 2: Release ~40 MiB hardware icon caches on onTrimMemory()
    @Test
    public void onTrimMemoryEvictsBuiltInAndCustomIconCachesWithoutRecyclingBitmaps() throws Exception {
        ShadowEnvironment.setExternalStorageState(Environment.MEDIA_MOUNTED);
        Context app = RuntimeEnvironment.getApplication();
        AppSettings.INSTANCE.completeOnboarding(app, false);
        AppSettings.INSTANCE.setUpdateCheckEnabled(app, false);

        File gameDir = tmp.newFolder("TrimMemoryCustomIcon");
        File iconFile = new File(gameDir, "custom.png");
        Bitmap src = Bitmap.createBitmap(128, 128, Bitmap.Config.ARGB_8888);
        src.eraseColor(Color.rgb(30, 100, 220));
        try (FileOutputStream fos = new FileOutputStream(iconFile)) {
            assertTrue(src.compress(Bitmap.CompressFormat.PNG, 100, fos));
        } finally {
            src.recycle();
        }
        Item item = new Item("TrimMemoryCustomIcon", gameDir, tmp.getRoot(), null, iconFile, null);

        Bitmap builtInBmp = Bitmap.createBitmap(128, 128, Bitmap.Config.RGB_565);
        try (ActivityController<LauncherActivity> controller =
                     Robolectric.buildActivity(LauncherActivity.class).setup()) {
            LauncherActivity launcher = controller.get();

            // 1. TRIM_MEMORY_UI_HIDDEN (e.g. launching :game process) frees both caches safely.
            UiKit.INSTANCE.putBuiltInIconForTest$app_debug(1001, 128, builtInBmp);
            Bitmap customBmp = item.getIconBitmap(128);
            assertNotNull(customBmp);
            assertTrue(UiKit.INSTANCE.builtInIconCacheSizeKbForTest$app_debug() > 0);
            assertTrue(Item.Companion.iconBitmapCacheSizeKbForTest$app_debug() > 0);

            launcher.onTrimMemory(ComponentCallbacks2.TRIM_MEMORY_UI_HIDDEN);
            assertEquals(0, UiKit.INSTANCE.builtInIconCacheSizeKbForTest$app_debug());
            assertEquals(0, Item.Companion.iconBitmapCacheSizeKbForTest$app_debug());
            assertFalse("Eviction must not recycle bitmaps that may still be bound to visible ImageViews",
                    builtInBmp.isRecycled());
            assertFalse(customBmp.isRecycled());

            // 2. TRIM_MEMORY_RUNNING_LOW, TRIM_MEMORY_BACKGROUND, and onLowMemory also evict both caches.
            for (int level : new int[]{
                    ComponentCallbacks2.TRIM_MEMORY_RUNNING_LOW,
                    ComponentCallbacks2.TRIM_MEMORY_RUNNING_CRITICAL,
                    ComponentCallbacks2.TRIM_MEMORY_BACKGROUND
            }) {
                UiKit.INSTANCE.putBuiltInIconForTest$app_debug(1001, 128, builtInBmp);
                assertNotNull(item.getIconBitmap(128));
                assertTrue(UiKit.INSTANCE.builtInIconCacheSizeKbForTest$app_debug() > 0);
                assertTrue(Item.Companion.iconBitmapCacheSizeKbForTest$app_debug() > 0);
                launcher.onTrimMemory(level);
                assertEquals("Level " + level + " should clear builtInIconCache",
                        0, UiKit.INSTANCE.builtInIconCacheSizeKbForTest$app_debug());
                assertEquals("Level " + level + " should clear Item.iconBitmapCache",
                        0, Item.Companion.iconBitmapCacheSizeKbForTest$app_debug());
            }

            // 3. Process-level Application ComponentCallbacks2 registered by UiKit also handles trim.
            UiKit.INSTANCE.putBuiltInIconForTest$app_debug(1002, 128, builtInBmp);
            assertNotNull(item.getIconBitmap(128));
            RuntimeEnvironment.getApplication().onTrimMemory(ComponentCallbacks2.TRIM_MEMORY_UI_HIDDEN);
            assertEquals(0, UiKit.INSTANCE.builtInIconCacheSizeKbForTest$app_debug());
            assertEquals(0, Item.Companion.iconBitmapCacheSizeKbForTest$app_debug());
        } finally {
            if (!builtInBmp.isRecycled()) {
                builtInBmp.recycle();
            }
        }
    }

    // Task 3: Avoid doomed WebDAV upload on normal exit (XSystem4Activity.onPause && !isFinishing)
    @Test
    public void xSystem4OnPauseSkipsWebDavUploadWhenFinishingButUploadsOnBackgroundPause() throws Exception {
        Context app = RuntimeEnvironment.getApplication();
        File saveDir = tmp.newFolder("WebDavExitSave");
        Files.write(new File(saveDir, "save01.asd").toPath(), "save-bytes".getBytes(StandardCharsets.UTF_8));

        AtomicInteger connectionCount = new AtomicInteger(0);
        CountDownLatch firstHit = new CountDownLatch(1);
        try (ServerSocket server = new ServerSocket(0, 8, InetAddress.getByName("127.0.0.1"))) {
            int port = server.getLocalPort();
            Thread acceptor = new Thread(() -> {
                while (!server.isClosed()) {
                    try (Socket s = server.accept()) {
                        connectionCount.incrementAndGet();
                        firstHit.countDown();
                        s.getOutputStream().write("HTTP/1.1 500 Internal Error\r\nContent-Length: 0\r\n\r\n"
                                .getBytes(StandardCharsets.US_ASCII));
                        s.getOutputStream().flush();
                    } catch (Throwable ignored) {
                        break;
                    }
                }
            }, "TestWebDavServer");
            acceptor.setDaemon(true);
            acceptor.start();

            WebDavConfig cfg = new WebDavConfig(
                    true,
                    true,
                    "http://127.0.0.1:" + port,
                    "user",
                    "pass",
                    "/AliceHub/Saves",
                    0L,
                    true,
                    Collections.emptySet()
            );
            WebDavSaveSync.INSTANCE.saveConfig(app, cfg);

            try {
                // Case 1: Activity is finishing (normal exit) -> onPause must NOT fire doomed WebDAV upload.
                XSystem4Activity finishingAct = Robolectric.buildActivity(XSystem4Activity.class).get();
                ReflectionHelpers.setField(finishingAct, "launchedSaveDir", saveDir.getAbsolutePath());
                finishingAct.finish();
                assertTrue(finishingAct.isFinishing());
                finishingAct.onPause();
                assertFalse("Finishing activity must not start doomed WebDAV upload on onPause",
                        firstHit.await(300, TimeUnit.MILLISECONDS));
                assertEquals(0, connectionCount.get());

                // Case 2: Activity is NOT finishing (Home button background pause) -> onPause triggers upload.
                XSystem4Activity pausedAct = Robolectric.buildActivity(XSystem4Activity.class).get();
                ReflectionHelpers.setField(pausedAct, "launchedSaveDir", saveDir.getAbsolutePath());
                assertFalse(pausedAct.isFinishing());
                pausedAct.onPause();
                assertTrue("Non-finishing background pause must still trigger WebDAV upload",
                        firstHit.await(3, TimeUnit.SECONDS));
                assertTrue(connectionCount.get() >= 1);
            } finally {
                WebDavSaveSync.INSTANCE.clearConfig(app);
            }
        }
    }

    // Task 4: Encrypt LLM API Key with AndroidKeyStore AES-GCM + seamless migration + safe fallback
    @Test
    public void aiTranslateConfigEncryptsApiKeyWithAesGcmMigratesPlaintextAndFallsBackSafely() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        File cfgFile = new File(context.getFilesDir(), "ai_translate_config.json");
        if (cfgFile.exists()) {
            assertTrue(cfgFile.delete());
        }

        // Part A: Real AES-256-GCM encryption via injected SecretKey (simulating AndroidKeyStore)
        KeyGenerator kg = KeyGenerator.getInstance("AES");
        kg.init(256);
        SecretKey aesKey = kg.generateKey();
        AiTranslateConfig.INSTANCE.setSecretKeyProviderForTest$app_debug(() -> aesKey);

        String secret = "sk-live-secret-api-key-987654321";
        AiTranslateConfig.GlobalConfig saved = AiTranslateConfig.INSTANCE.save(
                context,
                new AiTranslateConfig.GlobalConfig(0L, "https://api.deepseek.com/v1", secret, "deepseek-flash")
        );
        assertEquals(secret, saved.getApiKey());

        String rawJsonText1 = new String(Files.readAllBytes(cfgFile.toPath()), StandardCharsets.UTF_8);
        assertFalse("Plaintext API key must never appear on disk", rawJsonText1.contains(secret));
        JSONObject diskObj1 = new JSONObject(rawJsonText1);
        assertFalse("Plaintext apiKey field must not be persisted", diskObj1.has("apiKey"));
        String enc1 = diskObj1.getString("apiKey_enc");
        assertTrue("KeyStore AES-GCM ciphertext must use ks: prefix", enc1.startsWith("ks:"));

        // Round-trip load decrypts back to original secret
        assertEquals(secret, AiTranslateConfig.INSTANCE.load(context).getApiKey());

        // Second save uses a fresh random GCM IV (distinct ciphertext)
        AiTranslateConfig.INSTANCE.save(context, saved);
        String enc2 = new JSONObject(new String(Files.readAllBytes(cfgFile.toPath()), StandardCharsets.UTF_8))
                .getString("apiKey_enc");
        assertTrue(enc2.startsWith("ks:"));
        assertNotEquals("Each AES-GCM encryption must use a fresh random IV", enc1, enc2);

        // Tampered GCM ciphertext must fail authentication and return empty string safely
        String tampered = enc1.substring(0, enc1.length() - 2)
                + (enc1.charAt(enc1.length() - 2) == 'A' ? "B" : "A")
                + enc1.charAt(enc1.length() - 1);
        assertEquals("", AiTranslateConfig.INSTANCE.decryptApiKey$app_debug(tampered));

        // Part B: Seamless migration of legacy plaintext JSON on load()
        String legacySecret = "sk-legacy-plaintext-migration-42";
        JSONObject legacyJson = new JSONObject()
                .put("revision", 9L)
                .put("apiBaseUrl", "https://api.openai.com/v1")
                .put("apiKey", legacySecret)
                .put("model", "gpt-4o-mini");
        Files.write(cfgFile.toPath(), legacyJson.toString(2).getBytes(StandardCharsets.UTF_8));

        AiTranslateConfig.GlobalConfig migrated = AiTranslateConfig.INSTANCE.load(context);
        assertEquals(legacySecret, migrated.getApiKey());
        assertEquals(9L, migrated.getRevision());

        String migratedDisk = new String(Files.readAllBytes(cfgFile.toPath()), StandardCharsets.UTF_8);
        assertFalse("Migrated file must no longer contain plaintext key", migratedDisk.contains(legacySecret));
        JSONObject migratedObj = new JSONObject(migratedDisk);
        assertFalse(migratedObj.has("apiKey"));
        assertTrue(migratedObj.getString("apiKey_enc").startsWith("ks:"));
        assertEquals(legacySecret, AiTranslateConfig.INSTANCE.load(context).getApiKey());

        // Part C: Safe fallback when AndroidKeyStore is unavailable (Robolectric default)
        AiTranslateConfig.INSTANCE.setSecretKeyProviderForTest$app_debug(null);
        String fallbackSecret = "sk-robolectric-fallback-key";
        AiTranslateConfig.INSTANCE.save(
                context,
                new AiTranslateConfig.GlobalConfig(0L, "https://api.deepseek.com/v1", fallbackSecret, "deepseek-flash")
        );
        String fallbackDisk = new String(Files.readAllBytes(cfgFile.toPath()), StandardCharsets.UTF_8);
        assertFalse(fallbackDisk.contains(fallbackSecret));
        assertTrue(new JSONObject(fallbackDisk).getString("apiKey_enc").startsWith("b64:"));
        assertEquals(fallbackSecret, AiTranslateConfig.INSTANCE.load(context).getApiKey());

        // When KeyStore becomes available again, load() upgrades b64: to ks: AES-GCM automatically.
        AiTranslateConfig.INSTANCE.setSecretKeyProviderForTest$app_debug(() -> aesKey);
        assertEquals(fallbackSecret, AiTranslateConfig.INSTANCE.load(context).getApiKey());
        String upgradedDisk = new String(Files.readAllBytes(cfgFile.toPath()), StandardCharsets.UTF_8);
        assertTrue(new JSONObject(upgradedDisk).getString("apiKey_enc").startsWith("ks:"));
    }

    // Task 5: Live-preview sliders without disk writes + clean Cancel + immediate redraw
    @Test
    public void floatingModifierScaleSlidersPreviewLiveWithoutDiskWritesAndRevertOnCancel() throws Exception {
        File gameDir = tmp.newFolder("SliderPreviewRance10");
        Files.write(new File(gameDir, "AliceStart.ini").toPath(),
                "GameName = \"Rance 10\"\nCodeName = \"Rance10.ain\"\n".getBytes(StandardCharsets.UTF_8));
        Files.write(new File(gameDir, "Rance10.ain").toPath(), "ain".getBytes(StandardCharsets.UTF_8));

        XSystem4Activity act = Robolectric.buildActivity(
                XSystem4Activity.class,
                new Intent().putExtra(XSystem4Activity.EXTRA_GAME_ROOT, gameDir.getPath())
        ).get();
        String gameKey = act.currentUiScaleGameKey();
        assertNotNull(gameKey);

        // Seed initial persisted scales: font = 105%, scrollbar = 140%.
        FontAdjustments.INSTANCE.setFontSizePercentForFontId(act, gameKey, FontAdjustments.DEFAULT_FONT_ID, 105);
        GameModifierBridge.INSTANCE.setScrollbarScalePercent(act, gameKey, 140);

        File fontAdjFile = new File(act.getFilesDir(), FontAdjustments.FILE_NAME);
        File modCfgFile = new File(act.getFilesDir(), "modifier_config.json");
        assertTrue(fontAdjFile.isFile());
        assertTrue(modCfgFile.isFile());

        FloatingModifierOverlay overlay = new FloatingModifierOverlay(act);
        List<int[]> previewCalls = new ArrayList<>();
        AtomicInteger redrawCount = new AtomicInteger(0);
        overlay.setLiveUiScalePreviewHookForTest$app_debug((f, s) -> {
            previewCalls.add(new int[]{f, s});
            return kotlin.Unit.INSTANCE;
        });
        overlay.setRedrawHookForTest$app_debug(() -> {
            redrawCount.incrementAndGet();
            return kotlin.Unit.INSTANCE;
        });

        // --- 1. Font scale slider: drag + preset preview live with ZERO disk writes, Cancel reverts ---
        String fontFileBefore = new String(Files.readAllBytes(fontAdjFile.toPath()), StandardCharsets.UTF_8);
        String modFileBefore = new String(Files.readAllBytes(modCfgFile.toPath()), StandardCharsets.UTF_8);
        int seqBefore = GameModifierBridge.INSTANCE.getConfigSeq(act);

        overlay.showFontScaleDialog();
        Shadows.shadowOf(Looper.getMainLooper()).idle();
        AlertDialog fontDlg = ShadowAlertDialog.getLatestAlertDialog();
        assertNotNull(fontDlg);
        assertTrue(fontDlg.isShowing());

        SeekBar fontBar = findFirstView(fontDlg.getWindow().getDecorView(), SeekBar.class);
        assertNotNull(fontBar);
        SeekBar.OnSeekBarChangeListener fontListener = ReflectionHelpers.getField(fontBar, "mOnSeekBarChangeListener");
        assertNotNull(fontListener);

        // Simulate 3 user drag ticks (115%, 125%, 135%)
        fontListener.onProgressChanged(fontBar, 115 - GameModifierBridge.MIN_FONT_SCALE_PCT, true);
        fontListener.onProgressChanged(fontBar, 125 - GameModifierBridge.MIN_FONT_SCALE_PCT, true);
        fontListener.onProgressChanged(fontBar, 135 - GameModifierBridge.MIN_FONT_SCALE_PCT, true);
        assertEquals(3, previewCalls.size());
        assertEquals(115, previewCalls.get(0)[0]);
        assertEquals(140, previewCalls.get(0)[1]);
        assertEquals(135, previewCalls.get(2)[0]);
        assertEquals(3, redrawCount.get());

        // ZERO disk writes during live drag preview!
        assertEquals(fontFileBefore, new String(Files.readAllBytes(fontAdjFile.toPath()), StandardCharsets.UTF_8));
        assertEquals(modFileBefore, new String(Files.readAllBytes(modCfgFile.toPath()), StandardCharsets.UTF_8));
        assertEquals(seqBefore, GameModifierBridge.INSTANCE.getConfigSeq(act));
        assertEquals(105, FontAdjustments.INSTANCE.effectiveFontSizePercentForFontId(
                act, gameKey, FontAdjustments.DEFAULT_FONT_ID));

        // Cancel restores original 105% + immediate redraw, STILL zero disk writes!
        fontDlg.getButton(AlertDialog.BUTTON_NEGATIVE).performClick();
        Shadows.shadowOf(Looper.getMainLooper()).idle();
        assertEquals(4, previewCalls.size());
        assertEquals(105, previewCalls.get(3)[0]);
        assertEquals(140, previewCalls.get(3)[1]);
        assertEquals(4, redrawCount.get());
        assertEquals(fontFileBefore, new String(Files.readAllBytes(fontAdjFile.toPath()), StandardCharsets.UTF_8));
        assertEquals(105, FontAdjustments.INSTANCE.effectiveFontSizePercentForFontId(
                act, gameKey, FontAdjustments.DEFAULT_FONT_ID));

        // Confirm persists 130% once and triggers immediate redraw
        previewCalls.clear();
        redrawCount.set(0);
        overlay.showFontScaleDialog();
        Shadows.shadowOf(Looper.getMainLooper()).idle();
        AlertDialog fontDlg2 = ShadowAlertDialog.getLatestAlertDialog();
        Button btn130 = findButtonWithText(fontDlg2.getWindow().getDecorView(), "130%");
        assertNotNull(btn130);
        btn130.performClick();
        assertEquals(1, previewCalls.size());
        assertEquals(130, previewCalls.get(0)[0]);
        // Still not persisted until OK
        assertEquals(105, FontAdjustments.INSTANCE.effectiveFontSizePercentForFontId(
                act, gameKey, FontAdjustments.DEFAULT_FONT_ID));
        fontDlg2.getButton(AlertDialog.BUTTON_POSITIVE).performClick();
        Shadows.shadowOf(Looper.getMainLooper()).idle();
        assertEquals(130, FontAdjustments.INSTANCE.effectiveFontSizePercentForFontId(
                act, gameKey, FontAdjustments.DEFAULT_FONT_ID));
        assertTrue(redrawCount.get() >= 2);

        // --- 2. Scrollbar scale slider: live preview without disk writes, Cancel reverts, OK persists ---
        previewCalls.clear();
        redrawCount.set(0);
        String modBeforeSb = new String(Files.readAllBytes(modCfgFile.toPath()), StandardCharsets.UTF_8);
        int seqBeforeSb = GameModifierBridge.INSTANCE.getConfigSeq(act);

        overlay.showScrollbarScaleDialog();
        Shadows.shadowOf(Looper.getMainLooper()).idle();
        AlertDialog sbDlg = ShadowAlertDialog.getLatestAlertDialog();
        SeekBar sbBar = findFirstView(sbDlg.getWindow().getDecorView(), SeekBar.class);
        assertNotNull(sbBar);
        SeekBar.OnSeekBarChangeListener sbListener = ReflectionHelpers.getField(sbBar, "mOnSeekBarChangeListener");
        assertNotNull(sbListener);

        sbListener.onProgressChanged(sbBar, 180 - GameModifierBridge.MIN_SCROLLBAR_SCALE_PCT, true);
        sbListener.onProgressChanged(sbBar, 220 - GameModifierBridge.MIN_SCROLLBAR_SCALE_PCT, true);
        assertEquals(2, previewCalls.size());
        assertEquals(130, previewCalls.get(1)[0]);
        assertEquals(220, previewCalls.get(1)[1]);
        assertEquals(2, redrawCount.get());
        // ZERO disk writes during scrollbar drag!
        assertEquals(modBeforeSb, new String(Files.readAllBytes(modCfgFile.toPath()), StandardCharsets.UTF_8));
        assertEquals(seqBeforeSb, GameModifierBridge.INSTANCE.getConfigSeq(act));
        assertEquals(140, GameModifierBridge.INSTANCE.getScrollbarScalePercent(act, gameKey));

        // Back/outside cancel restores (130, 140) + redraw with zero disk writes
        sbDlg.cancel();
        Shadows.shadowOf(Looper.getMainLooper()).idle();
        assertEquals(3, previewCalls.size());
        assertEquals(130, previewCalls.get(2)[0]);
        assertEquals(140, previewCalls.get(2)[1]);
        assertEquals(3, redrawCount.get());
        assertEquals(modBeforeSb, new String(Files.readAllBytes(modCfgFile.toPath()), StandardCharsets.UTF_8));

        // Confirm persists 250%
        overlay.showScrollbarScaleDialog();
        Shadows.shadowOf(Looper.getMainLooper()).idle();
        AlertDialog sbDlg2 = ShadowAlertDialog.getLatestAlertDialog();
        Button btn250 = findButtonWithText(sbDlg2.getWindow().getDecorView(), "250%");
        assertNotNull(btn250);
        btn250.performClick();
        assertEquals(140, GameModifierBridge.INSTANCE.getScrollbarScalePercent(act, gameKey));
        sbDlg2.getButton(AlertDialog.BUTTON_POSITIVE).performClick();
        Shadows.shadowOf(Looper.getMainLooper()).idle();
        assertEquals(250, GameModifierBridge.INSTANCE.getScrollbarScalePercent(act, gameKey));
    }

    // Task 6: Launcher prebuilt search alias index + stable IDs + diff/incremental update
    @Test
    public void launcherPrebuiltSearchAliasIndexStableIdsAndIncrementalDiffOptimization() {
        ShadowEnvironment.setExternalStorageState(Environment.MEDIA_MOUNTED);
        Context app = RuntimeEnvironment.getApplication();
        app.getSharedPreferences("alicehub_settings", 0).edit().clear().commit();
        AppSettings.INSTANCE.completeOnboarding(app, false);
        AppSettings.INSTANCE.setUpdateCheckEnabled(app, false);

        // 1. Prebuilt O(1) alias index covers all 160 catalog entries.
        assertEquals(160, GameSelectAdapter.Companion.getALIAS_MATCHERS$app_debug().size());
        assertTrue(GameSelectAdapter.Companion.getALIAS_MATCHERS$app_debug().containsKey(GameCatalog.ID_RANCE04));
        assertTrue(GameSelectAdapter.Companion.getALIAS_MATCHERS$app_debug().containsKey(GameCatalog.ID_TSUMAMIGUI3JUN));
        assertTrue(GameSelectAdapter.Companion.getALIAS_MATCHERS$app_debug().containsKey(GameCatalog.ID_NINGYO));

        try (ActivityController<LauncherActivity> controller =
                     Robolectric.buildActivity(LauncherActivity.class).setup()) {
            LauncherActivity launcher = controller.get();
            ListView listView = launcher.findViewById(R.id.list);
            GameSelectAdapter adapter = (GameSelectAdapter) listView.getAdapter();
            assertNotNull(adapter);
            assertTrue("Adapter must expose stable IDs for ListView recycling", adapter.hasStableIds());

            // 2. Stable IDs are unique across all 173+ rows and preserved across filtering.
            Set<Long> seenIds = new HashSet<>();
            long rance10Id = -1L;
            long ningyoId = -1L;
            for (int i = 0; i < adapter.getCount(); i++) {
                long id = adapter.getItemId(i);
                assertTrue("Duplicate stable ID at pos " + i, seenIds.add(id));
                GameSelectEntry entry = adapter.getGameEntry(i);
                if (entry != null) {
                    if (GameCatalog.ID_RANCE10.equals(entry.getDescriptor().getId())) rance10Id = id;
                    if (GameCatalog.ID_NINGYO.equals(entry.getDescriptor().getId())) ningyoId = id;
                }
            }
            assertTrue(rance10Id > 0L);
            assertTrue(ningyoId > 0L);

            // 3. O(1) alias index & extra keyword haystack match accurately (early, special, tail).
            EditText searchInput = launcher.findViewById(R.id.search_input);
            searchInput.setText("ningyo");
            Shadows.shadowOf(Looper.getMainLooper()).idleFor(150, TimeUnit.MILLISECONDS);
            assertTrue(adapter.getCount() >= 1);
            boolean foundNingyo = false;
            for (int i = 0; i < adapter.getCount(); i++) {
                GameSelectEntry e = adapter.getGameEntry(i);
                if (e != null && GameCatalog.ID_NINGYO.equals(e.getDescriptor().getId())) {
                    assertEquals("Stable ID must stay identical under search filter", ningyoId, adapter.getItemId(i));
                    foundNingyo = true;
                }
            }
            assertTrue("Expected ID_NINGYO alias match", foundNingyo);

            searchInput.setText("tsuma3so_junai");
            Shadows.shadowOf(Looper.getMainLooper()).idleFor(150, TimeUnit.MILLISECONDS);
            assertEquals(1, adapter.getCount());
            assertEquals(GameCatalog.ID_TSUMAMIGUI3JUN, adapter.getGameEntry(0).getDescriptor().getId());

            searchInput.setText("tsuma3so_netorare");
            Shadows.shadowOf(Looper.getMainLooper()).idleFor(150, TimeUnit.MILLISECONDS);
            assertEquals(1, adapter.getCount());
            assertEquals(GameCatalog.ID_TSUMAMIGUI3NTR, adapter.getGameEntry(0).getDescriptor().getId());

            // Clear filter back to full list
            searchInput.setText("");
            assertTrue(adapter.getCount() >= 173);

            // 4. Unchanged refresh skips notifyDataSetChanged() completely!
            int beforeUnchanged = adapter.getNotifyDataSetChangedCountForTest$app_debug();
            adapter.refreshFavorites();
            adapter.refreshTransientStates(null);
            assertEquals("Unchanged data must skip notifyDataSetChanged()",
                    beforeUnchanged, adapter.getNotifyDataSetChangedCountForTest$app_debug());

            // 5. Structural filter change triggers notifyDataSetChanged() cleanly.
            adapter.setFilter("rance10");
            assertEquals(beforeUnchanged + 1, adapter.getNotifyDataSetChangedCountForTest$app_debug());
            assertEquals(1, adapter.getCount());
            assertEquals(rance10Id, adapter.getItemId(0));

            // 6. Measure & layout ListView so child views exist, then verify in-place visible rebind
            //    skips notifyDataSetChanged() when only row visual content changes!
            listView.measure(
                    View.MeasureSpec.makeMeasureSpec(1080, View.MeasureSpec.EXACTLY),
                    View.MeasureSpec.makeMeasureSpec(800, View.MeasureSpec.EXACTLY)
            );
            listView.layout(0, 0, 1080, 800);
            assertTrue(listView.getChildCount() >= 1);

            GameList gl = ReflectionHelpers.getField(adapter, "gameList");
            try {
                ReflectionHelpers.setField(gl, "installState", new InstallState.Installing("50%", 500, true, false));
                ReflectionHelpers.setField(gl, "activeTargetGameId", GameCatalog.ID_RANCE10);
                int notifyBeforeInPlace = adapter.getNotifyDataSetChangedCountForTest$app_debug();
                int rebindBefore = adapter.getInPlaceRowRebindCountForTest$app_debug();
                adapter.refreshTransientStates(null);
                assertEquals("In-place badge update must avoid full notifyDataSetChanged()",
                        notifyBeforeInPlace, adapter.getNotifyDataSetChangedCountForTest$app_debug());
                assertEquals("Visible row must be rebound in place",
                        rebindBefore + 1, adapter.getInPlaceRowRebindCountForTest$app_debug());
                TextView badge = listView.getChildAt(0).findViewById(R.id.status_badge);
                assertEquals(launcher.getString(R.string.game_status_installing), badge.getText().toString());
            } finally {
                ReflectionHelpers.setField(gl, "installState", InstallState.Idle.INSTANCE);
                ReflectionHelpers.setField(gl, "activeTargetGameId", null);
            }
        }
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
