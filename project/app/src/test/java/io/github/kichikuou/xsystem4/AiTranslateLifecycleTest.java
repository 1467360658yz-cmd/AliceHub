package io.github.kichikuou.xsystem4;

import android.widget.TextView;

import org.junit.After;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.ConscryptMode;
import org.robolectric.util.ReflectionHelpers;
import org.robolectric.util.ReflectionHelpers.ClassParameter;

import java.io.BufferedReader;
import java.io.IOException;
import java.io.InputStreamReader;
import java.net.InetAddress;
import java.net.ServerSocket;
import java.net.Socket;
import java.nio.charset.StandardCharsets;
import java.util.Collections;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.Future;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicInteger;

import kotlin.Pair;

import static org.junit.Assert.*;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
@ConscryptMode(ConscryptMode.Mode.OFF)
public class AiTranslateLifecycleTest {
    private static final String GAME = "translation-lifecycle";
    private final AtomicInteger requests = new AtomicInteger();
    private volatile CountDownLatch allowResponse = new CountDownLatch(0);
    private ServerSocket server;
    private Thread responder;
    private XSystem4Activity activity;
    private FloatingTranslatorOverlay overlay;
    private AiTranslateCache cache;

    @Before public void setup() throws Exception {
        // Attach an Android context without starting SDL in onCreate.
        activity = Robolectric.buildActivity(XSystem4Activity.class).get();
        ReflectionHelpers.setField(activity, "launchedInstanceKey", GAME);
        server = new ServerSocket(0, 4, InetAddress.getByName("127.0.0.1"));
        responder = new Thread(this::serveTranslations);
        responder.setDaemon(true);
        responder.start();
        overlay = new FloatingTranslatorOverlay(activity);
        cache = AiTranslateCache.Companion.open(activity, GAME);
        configure(AiTranslateConfig.MODE_INJECT, 4);
    }

    private void serveTranslations() {
        while (!server.isClosed()) {
            try (Socket socket = server.accept()) {
                socket.setSoTimeout(5000);
                BufferedReader in = new BufferedReader(new InputStreamReader(
                        socket.getInputStream(), StandardCharsets.ISO_8859_1));
                String line;
                int length = 0;
                while ((line = in.readLine()) != null && !line.isEmpty()) {
                    if (line.regionMatches(true, 0, "Content-Length:", 0, 15)) {
                        length = Integer.parseInt(line.substring(15).trim());
                    }
                }
                for (int i = 0; i < length && in.read() != -1; i++) { /* consume request */ }
                boolean first = requests.incrementAndGet() == 1;
                if (!allowResponse.await(5, TimeUnit.SECONDS)) return;
                byte[] body = (first ? "{\"choices\":[{\"message\":{\"content\":\"辛苦你了。\"}}]}"
                        : "{\"error\":\"verification failed\"}").getBytes(StandardCharsets.UTF_8);
                String header = "HTTP/1.1 " + (first ? "200 OK" : "500 Server Error")
                        + "\r\nContent-Length: " + body.length + "\r\nConnection: close\r\n\r\n";
                socket.getOutputStream().write(header.getBytes(StandardCharsets.US_ASCII));
                socket.getOutputStream().write(body);
            } catch (InterruptedException interrupted) {
                Thread.currentThread().interrupt();
                return;
            } catch (IOException ignored) {
                // Pausing the overlay may disconnect a request before its reply.
            }
        }
    }

    private AiTranslateConfig.EffectiveConfig configure(String mode, int turns) {
        AiTranslateConfig.GameSettings game = new AiTranslateConfig.GameSettings(
                true, mode, AiTranslateConfig.SOURCE_AUTO, "", "", "");
        AiTranslateConfig.GlobalConfig settings = new AiTranslateConfig.GlobalConfig(
                0L, "http://127.0.0.1:" + server.getLocalPort() + "/v1", "", "test",
                "简体中文", turns, 5, 0.2, true, true, 15, 80, -1f, -1f,
                Collections.singletonMap(GAME, game));
        AiTranslateConfig.EffectiveConfig cfg = AiTranslateConfig.INSTANCE.save(activity, settings)
                .effectiveForGame(GAME);
        overlay.configureForTest$app_debug(cfg, cache);
        return cfg;
    }

    @After public void teardown() throws Exception {
        allowResponse.countDown();
        if (overlay != null) overlay.destroy();
        if (server != null) server.close();
        if (responder != null) responder.join(1000);
        AiTranslateCache.Companion.clear(activity, GAME);
    }

    private void seed(String source, String translated) {
        cache.put(source, "简体中文", "", translated, "", AiTranslateConfig.SOURCE_AUTO, "test");
    }

    @Test public void disabledContextSkipsRetryAndCacheVerification() {
        AiTranslateConfig.EffectiveConfig cfg = configure(AiTranslateConfig.MODE_INJECT, 0);
        OpenAiTranslateClient.TranslateResult result = OpenAiTranslateClient.INSTANCE.translate(
                cfg, "ご苦労さん", Collections.singletonList(new Pair<>("お疲れ様でした", "辛苦你了。")), null, true);
        assertEquals("辛苦你了。", result.getTranslatedText());
        assertTrue(result.getVerifiedStateless());
        seed("お疲れ様でした", "辛苦你了。");
        seed("ご苦労さん", "辛苦你了。");
        assertEquals("辛苦你了。", overlay.beginTranslateForInject("お疲れ様でした", false));
        assertEquals("辛苦你了。", overlay.beginTranslateForInject("ご苦労さん", false));
        assertEquals(1, requests.get());
    }

    @Test public void omittedFragmentDoesNotTriggerAnIdenticalRetry() {
        AiTranslateConfig.EffectiveConfig cfg = configure(AiTranslateConfig.MODE_INJECT, 4);
        OpenAiTranslateClient.TranslateResult result = OpenAiTranslateClient.INSTANCE.translate(
                cfg, "ご苦労さん", Collections.singletonList(new Pair<>("お疲れ様でした、", "辛苦你了。")), null, true);
        assertTrue(result.getVerifiedStateless());
        assertEquals(1, requests.get());
    }

    @Test public void unsuccessfulVerificationKeepsFirstTranslation() {
        AiTranslateConfig.EffectiveConfig cfg = configure(AiTranslateConfig.MODE_OVERLAY, 4);
        OpenAiTranslateClient.TranslateResult result = OpenAiTranslateClient.INSTANCE.translate(
                cfg, "ご苦労さん", Collections.singletonList(new Pair<>("お疲れ様でした", "辛苦你了。")), null, false);
        assertEquals(2, requests.get());
        assertEquals("辛苦你了。", result.getTranslatedText());
        assertTrue(result.getVerificationFailed());
        assertFalse(result.getVerifiedStateless());
    }

    @Test public void completedTranslationCannotBeLostBetweenCacheAndSlotChecks() throws Exception {
        configure(AiTranslateConfig.MODE_INJECT, 0);
        Object lock = ReflectionHelpers.getField(overlay, "inFlightLock");
        ExecutorService reader = Executors.newSingleThreadExecutor();
        try {
            Thread worker = reader.submit(Thread::currentThread).get(5, TimeUnit.SECONDS);
            for (boolean poll : new boolean[]{true, false}) {
                String line = poll ? "　真っ暗な道。" : "次の台詞";
                String translated = poll ? "漆黑的路。" : "下一句";
                Future<String> result;
                synchronized (lock) {
                    result = reader.submit(() -> poll
                            ? overlay.pollTranslateForInject(line)
                            : overlay.beginTranslateForInject(line, false));
                    long deadline = System.nanoTime() + TimeUnit.SECONDS.toNanos(5);
                    while (worker.getState() != Thread.State.BLOCKED && System.nanoTime() < deadline) {
                        Thread.sleep(1);
                    }
                    assertEquals(Thread.State.BLOCKED, worker.getState());
                    // Finish a prefetch while SDL waits for the same lock. A finished
                    // request has published both caches and no longer owns a slot.
                    String normalized = AiTranslateTextPipeline.INSTANCE.normalizeCapturedText(line);
                    seed(normalized, translated);
                    assertEquals(translated, overlay.beginTranslateForInject(normalized, true));
                }
                assertEquals(translated, result.get(5, TimeUnit.SECONDS));
            }
            assertEquals(0, requests.get());
        } finally {
            reader.shutdownNow();
        }
    }

    @Test public void pausedSubtitlesDoNotDisableInjectionAfterSwitchOrReenable() {
        configure(AiTranslateConfig.MODE_OVERLAY, 0);
        overlay.attach(true);
        seed("こんにちは", "你好");
        ReflectionHelpers.callInstanceMethod(overlay, "togglePause");
        AiTranslateConfig.INSTANCE.updateOverlayLocked(activity, true);
        overlay.reloadConfigAndSync();
        overlay.onActivityPause();
        overlay.onActivityResume();
        assertEquals(Boolean.TRUE, ReflectionHelpers.getField(overlay, "isPausedByUser"));

        AiTranslateConfig.INSTANCE.updateDisplayModeForGame(activity, GAME, AiTranslateConfig.MODE_INJECT);
        overlay.reloadConfigAndSync();
        byte[] line = "こんにちは".getBytes(StandardCharsets.UTF_8);
        byte[] translation = "你好".getBytes(StandardCharsets.UTF_8);
        assertArrayEquals(translation, AiTranslateBridge.beginTranslateForInject(line, true));

        AiTranslateConfig.INSTANCE.updateEnabledForGame(activity, GAME, false);
        overlay.reloadConfigAndSync();
        assertNull(AiTranslateBridge.beginTranslateForInject(line, true));
        AiTranslateConfig.INSTANCE.updateEnabledForGame(activity, GAME, true);
        overlay.reloadConfigAndSync();
        assertArrayEquals(translation, AiTranslateBridge.beginTranslateForInject(line, true));
    }

    @Test public void queuedDialogueAndMenuCannotStartAfterDisableAndReenable() throws Exception {
        assertQueuedWorkCancelled(() -> {
            AiTranslateConfig.INSTANCE.updateEnabledForGame(activity, GAME, false);
            overlay.reloadConfigAndSync();
            AiTranslateConfig.INSTANCE.updateEnabledForGame(activity, GAME, true);
            overlay.reloadConfigAndSync();
        });
    }

    @Test public void queuedWorkCannotReviveOnResumeWithTheSameConfig() throws Exception {
        assertQueuedWorkCancelled(() -> {
            overlay.onActivityPause();
            overlay.onActivityResume();
        });
    }

    private void assertQueuedWorkCancelled(Runnable interrupt) throws Exception {
        ExecutorService pool = ReflectionHelpers.getField(overlay, "urgentExecutor");
        CountDownLatch started = new CountDownLatch(2);
        CountDownLatch release = new CountDownLatch(1);
        try {
            for (int i = 0; i < 2; ++i) {
                pool.submit(() -> {
                    started.countDown();
                    return release.await(10, TimeUnit.SECONDS);
                });
            }
            assertTrue(started.await(5, TimeUnit.SECONDS));
            assertEquals("", overlay.beginTranslateForInject("こんにちは", false));
            overlay.prefetchBatchForInject(Collections.singletonList("選択肢です"), true);
            interrupt.run();
            release.countDown();
            pool.shutdown();
            assertTrue(pool.awaitTermination(5, TimeUnit.SECONDS));
            assertEquals(0, requests.get());
            assertEquals(0, cache.size());
            assertNull(overlay.beginTranslateForInject("こんにちは", true));
        } finally {
            release.countDown();
        }
    }

    @Test public void backgroundFlushCannotHideClearFromFastCache() {
        seed("はじめまして", "初次见面");
        cache.flushToDisk();
        assertEquals("初次见面", overlay.beginTranslateForInject("はじめまして", true));
        assertTrue(AiTranslateCache.Companion.clear(activity, GAME));
        cache.flushToDisk();
        assertTrue(cache.wasClearedExternally());
        assertNull(overlay.beginTranslateForInject("はじめまして", true));
        overlay.reloadConfigAndSync();
        assertNull(overlay.beginTranslateForInject("はじめまして", true));
        assertEquals(0, AiTranslateCache.Companion.count(activity, GAME));
    }

    @Test public void slowPrefetchLookupDoesNotBlockForegroundHits() throws Exception {
        seed("こんにちは", "你好");
        seed("明日は雨です", "明天下雨");
        assertEquals("你好", overlay.beginTranslateForInject("こんにちは", true));
        ExecutorService reader = Executors.newSingleThreadExecutor();
        ExecutorService planner = ReflectionHelpers.getField(overlay, "prefetchPlannerExecutor");
        Thread worker = planner.submit(Thread::currentThread).get(5, TimeUnit.SECONDS);
        Object cacheLock = ReflectionHelpers.getField(cache, "lock");
        try {
            synchronized (cacheLock) {
                overlay.prefetchBatchForInject(Collections.singletonList("明日は雨です"), false);
                long deadline = System.nanoTime() + TimeUnit.SECONDS.toNanos(5);
                while (worker.getState() != Thread.State.BLOCKED && System.nanoTime() < deadline) {
                    Thread.sleep(1);
                }
                assertEquals(Thread.State.BLOCKED, worker.getState());
                Future<String> hit = reader.submit(() -> overlay.beginTranslateForInject("こんにちは", true));
                assertEquals("你好", hit.get(3, TimeUnit.SECONDS));
            }
        } finally {
            reader.shutdownNow();
        }
    }

    private void capture(String line) {
        ReflectionHelpers.callInstanceMethod(overlay, "handleUtterance",
                ClassParameter.from(String.class, line), ClassParameter.from(boolean.class, false));
    }

    @Test public void appearanceUpdatesKeepPendingSubtitleAndPreviousDialogue() {
        allowResponse = new CountDownLatch(1);
        configure(AiTranslateConfig.MODE_OVERLAY, 4);
        overlay.attach(true);
        seed("こんにちは", "你好");
        capture("こんにちは");
        capture("次の台詞");
        Object job = ReflectionHelpers.getField(overlay, "activeJob");
        assertNotNull(job);
        java.util.Collection<?> history = ReflectionHelpers.getField(overlay, "recentContext");
        assertEquals(1, history.size());

        AiTranslateConfig.INSTANCE.updateOverlayTransparent(activity, false);
        overlay.reloadConfigAndSync();
        AiTranslateConfig.INSTANCE.updateOverlayLocked(activity, true);
        overlay.reloadConfigAndSync();
        AiTranslateConfig.INSTANCE.updateOverlayPosition(activity, 0.35f, 0.6f);
        overlay.reloadConfigAndSync();
        assertSame(job, ReflectionHelpers.getField(overlay, "activeJob"));
        assertEquals(1, history.size());

        AiTranslateConfig.INSTANCE.updateDisplayModeForGame(activity, GAME, AiTranslateConfig.MODE_INJECT);
        overlay.reloadConfigAndSync();
        assertNull(ReflectionHelpers.getField(overlay, "activeJob"));
        assertTrue(history.isEmpty());
    }

    @Test public void transparentSubtitlesReplaceOldTextAndResumeInterruptedLine() {
        configure(AiTranslateConfig.MODE_OVERLAY, 4);
        overlay.attach(true);
        TextView text = ReflectionHelpers.getField(overlay, "translatedTextView");
        seed("こんにちは", "你好");
        capture("こんにちは");
        assertEquals("你好", text.getText().toString());
        capture("次の台詞");
        assertEquals("次の台詞", text.getText().toString());
        overlay.onActivityPause();
        // Deliver the interrupted line from cache on resume without waiting for a coroutine.
        seed("次の台詞", "下一句");
        overlay.onActivityResume();
        assertEquals("下一句", text.getText().toString());
    }

    @Test public void overlayStreamsIncrementalTokensAndDropsStaleStreamOnNewerDialogue() throws Exception {
        CountDownLatch firstChunkSent = new CountDownLatch(1);
        CountDownLatch allowSecondChunk = new CountDownLatch(1);
        ServerSocket sseServer = new ServerSocket(0, 4, InetAddress.getByName("127.0.0.1"));
        Thread sseThread = new Thread(() -> {
            try (Socket sock = sseServer.accept()) {
                BufferedReader in = new BufferedReader(new InputStreamReader(
                        sock.getInputStream(), StandardCharsets.ISO_8859_1));
                String line;
                int length = 0;
                while ((line = in.readLine()) != null && !line.isEmpty()) {
                    if (line.regionMatches(true, 0, "Content-Length:", 0, 15)) {
                        length = Integer.parseInt(line.substring(15).trim());
                    }
                }
                for (int i = 0; i < length && in.read() != -1; i++) { /* consume request */ }
                java.io.OutputStream os = sock.getOutputStream();
                os.write(("HTTP/1.1 200 OK\r\nContent-Type: text/event-stream; charset=utf-8\r\nConnection: close\r\n\r\n")
                        .getBytes(StandardCharsets.US_ASCII));
                os.write("data: {\"choices\":[{\"delta\":{\"content\":\"第一部分\"}}]}\n\n".getBytes(StandardCharsets.UTF_8));
                os.flush();
                firstChunkSent.countDown();
                if (!allowSecondChunk.await(5, TimeUnit.SECONDS)) return;
                Thread.sleep(50L);
                os.write("data: {\"choices\":[{\"delta\":{\"content\":\"，第二部分\"}}]}\n\n".getBytes(StandardCharsets.UTF_8));
                os.write("data: [DONE]\n\n".getBytes(StandardCharsets.UTF_8));
                os.flush();
            } catch (Throwable ignored) {
            }
        });
        sseThread.setDaemon(true);
        sseThread.start();
        try {
            AiTranslateConfig.GameSettings game = new AiTranslateConfig.GameSettings(
                    true, AiTranslateConfig.MODE_OVERLAY, AiTranslateConfig.SOURCE_AUTO, "", "", "");
            AiTranslateConfig.GlobalConfig settings = new AiTranslateConfig.GlobalConfig(
                    0L, "http://127.0.0.1:" + sseServer.getLocalPort() + "/v1", "", "sse-test",
                    "简体中文", 0, 5, 0.2, true, false, 15, 80, -1f, -1f,
                    Collections.singletonMap(GAME, game));
            AiTranslateConfig.EffectiveConfig cfg = AiTranslateConfig.INSTANCE.save(activity, settings)
                    .effectiveForGame(GAME);
            overlay.configureForTest$app_debug(cfg, cache);
            overlay.attach(true);

            TextView text = ReflectionHelpers.getField(overlay, "translatedTextView");
            capture("最初の台詞です。");
            assertTrue("First SSE chunk should be sent", firstChunkSent.await(5, TimeUnit.SECONDS));

            // Pump Robolectric main looper until the incremental partial arrives on translatedTextView.
            long deadline = System.currentTimeMillis() + 3000L;
            while (System.currentTimeMillis() < deadline && !"第一部分".equals(text.getText().toString())) {
                org.robolectric.Shadows.shadowOf(android.os.Looper.getMainLooper()).idle();
                Thread.sleep(10L);
            }
            assertEquals("第一部分", text.getText().toString());

            // Now advance to a newer cached dialogue line BEFORE the second chunk finishes.
            // The stale stream must be cancelled and must NEVER overwrite the newer line!
            cache.put("次の台詞です。", "简体中文", "", "新的台词！", "", AiTranslateConfig.SOURCE_AUTO, "sse-test");
            capture("次の台詞です。");
            assertEquals("新的台词！", text.getText().toString());

            allowSecondChunk.countDown();
            sseThread.join(3000L);
            Thread.sleep(80L);
            org.robolectric.Shadows.shadowOf(android.os.Looper.getMainLooper()).idle();
            assertEquals("新的台词！", text.getText().toString());
        } finally {
            allowSecondChunk.countDown();
            sseServer.close();
        }
    }

    @Test public void destroyJoinsCacheFlushBeforeReturning() {
        seed("終了保存テスト", "退出保存测试");
        assertEquals(0, AiTranslateCache.Companion.count(activity, GAME));
        overlay.destroy();
        assertEquals(1, AiTranslateCache.Companion.count(activity, GAME));
    }

    @Test public void reloadConfigAndSyncOpensCacheOffMainThread() throws Exception {
        seed("非同期読込テスト", "异步加载测试");
        cache.flushToDisk();
        ReflectionHelpers.setField(overlay, "cache", null);
        ReflectionHelpers.setField(overlay, "cacheGameKey", null);
        ReflectionHelpers.setField(overlay, "loadingCacheKey", null);

        overlay.reloadConfigAndSync();
        long deadline = System.nanoTime() + TimeUnit.SECONDS.toNanos(5);
        while (ReflectionHelpers.getField(overlay, "cache") == null && System.nanoTime() < deadline) {
            Thread.sleep(5L);
        }
        assertNotNull("Expected background cache open to install cache", ReflectionHelpers.getField(overlay, "cache"));
        assertEquals("异步加载测试", overlay.beginTranslateForInject("非同期読込テスト", true));
    }
}
