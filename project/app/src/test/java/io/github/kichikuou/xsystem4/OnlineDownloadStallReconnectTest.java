package io.github.kichikuou.xsystem4;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;
import org.junit.runner.RunWith;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.ConscryptMode;
import org.robolectric.shadows.ShadowStatFs;

import java.io.BufferedReader;
import java.io.File;
import java.io.InputStreamReader;
import java.io.OutputStream;
import java.net.InetAddress;
import java.net.ServerSocket;
import java.net.Socket;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.security.MessageDigest;
import java.util.ArrayList;
import java.util.Collections;
import java.util.HashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.atomic.AtomicInteger;

import kotlin.Unit;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;
import static org.junit.Assert.fail;

import org.json.JSONObject;
import java.io.IOException;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
@ConscryptMode(ConscryptMode.Mode.OFF)
public class OnlineDownloadStallReconnectTest {
    @Rule
    public final TemporaryFolder tmp = new TemporaryFolder();

    private interface ThrottlePolicy {
        /** Returns chunk size & sleepMs per chunk for this request index (0-based), or null for full speed. */
        int[] throttleSpec(int requestIndex, Map<String, String> headers);
    }

    private static final class Resource {
        final byte[] body;
        final String etag;
        final String acceptRangesHeader;
        final boolean supportRange;
        final boolean onlyOpenEndedRange;
        final ThrottlePolicy throttlePolicy;
        final int truncateAfterBytes;
        final AtomicInteger hitCount = new AtomicInteger(0);

        Resource(byte[] body, String etag, String acceptRangesHeader, boolean supportRange, ThrottlePolicy throttlePolicy) {
            this(body, etag, acceptRangesHeader, supportRange, false, throttlePolicy, -1);
        }

        Resource(byte[] body, String etag, String acceptRangesHeader, boolean supportRange,
                 ThrottlePolicy throttlePolicy, int truncateAfterBytes) {
            this(body, etag, acceptRangesHeader, supportRange, false, throttlePolicy, truncateAfterBytes);
        }

        Resource(byte[] body, String etag, String acceptRangesHeader, boolean supportRange,
                 boolean onlyOpenEndedRange, ThrottlePolicy throttlePolicy, int truncateAfterBytes) {
            this.body = body;
            this.etag = etag;
            this.acceptRangesHeader = acceptRangesHeader;
            this.supportRange = supportRange;
            this.onlyOpenEndedRange = onlyOpenEndedRange;
            this.throttlePolicy = throttlePolicy;
            this.truncateAfterBytes = truncateAfterBytes;
        }
    }

    private ServerSocket serverSocket;
    private ExecutorService serverPool;
    private Thread acceptThread;
    private final Map<String, Resource> routes = new ConcurrentHashMap<>();
    private final List<Map<String, String>> recordedRequests = Collections.synchronizedList(new ArrayList<>());

    @Before
    public void setUp() throws Exception {
        OnlineInstaller.INSTANCE.resetLowSpeedStallConfigForTests();
        routes.clear();
        recordedRequests.clear();
        serverPool = Executors.newCachedThreadPool();
        serverSocket = new ServerSocket(0, 64, InetAddress.getByName("127.0.0.1"));
        acceptThread = new Thread(() -> {
            while (!serverSocket.isClosed()) {
                try {
                    Socket s = serverSocket.accept();
                    serverPool.execute(() -> {
                        try (Socket sock = s) {
                            handleHttp(sock);
                        } catch (Exception ignored) {
                        }
                    });
                } catch (Exception ignored) {
                }
            }
        });
        acceptThread.setDaemon(true);
        acceptThread.start();
    }

    @After
    public void tearDown() throws Exception {
        OnlineInstaller.INSTANCE.resetLowSpeedStallConfigForTests();
        if (serverSocket != null) serverSocket.close();
        if (acceptThread != null) acceptThread.join(2000);
        if (serverPool != null) serverPool.shutdownNow();
    }

    private void handleHttp(Socket s) throws Exception {
        BufferedReader reader = new BufferedReader(new InputStreamReader(s.getInputStream(), StandardCharsets.US_ASCII));
        String reqLine = reader.readLine();
        if (reqLine == null) return;
        String[] parts = reqLine.split(" ");
        String path = parts.length > 1 ? parts[1] : "/";
        Map<String, String> headers = new HashMap<>();
        headers.put("_path", path);
        String line;
        while ((line = reader.readLine()) != null && !line.isEmpty()) {
            int colon = line.indexOf(':');
            if (colon > 0) {
                headers.put(line.substring(0, colon).trim().toLowerCase(Locale.ROOT), line.substring(colon + 1).trim());
            }
        }
        recordedRequests.add(headers);

        Resource r = routes.get(path);
        OutputStream out = s.getOutputStream();
        if (r == null) {
            out.write("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n".getBytes(StandardCharsets.US_ASCII));
            out.flush();
            return;
        }

        int reqIdx = r.hitCount.getAndIncrement();
        String range = headers.get("range");
        String ifRange = headers.get("if-range");
        int start = 0;
        int end = r.body.length - 1;
        boolean partial = false;
        if (r.supportRange && range != null && range.startsWith("bytes=")) {
            if (ifRange == null || ifRange.equals(r.etag)) {
                String spec = range.substring("bytes=".length());
                int dash = spec.indexOf('-');
                String endStr = spec.substring(dash + 1).trim();
                if (!r.onlyOpenEndedRange || endStr.isEmpty()) {
                    start = Integer.parseInt(spec.substring(0, dash));
                    end = endStr.isEmpty() ? (r.body.length - 1) : Integer.parseInt(endStr);
                    partial = true;
                }
            }
        }

        int len = r.body.length == 0 ? 0 : (end - start + 1);
        StringBuilder sb = new StringBuilder();
        if (partial) {
            sb.append("HTTP/1.1 206 Partial Content\r\n");
            sb.append("Content-Range: bytes ").append(start).append("-").append(end)
                    .append("/").append(r.body.length).append("\r\n");
        } else {
            sb.append("HTTP/1.1 200 OK\r\n");
        }
        if (r.etag != null) sb.append("ETag: ").append(r.etag).append("\r\n");
        if (r.acceptRangesHeader != null) sb.append("Accept-Ranges: ").append(r.acceptRangesHeader).append("\r\n");
        sb.append("Content-Length: ").append(len).append("\r\n");
        sb.append("Connection: close\r\n\r\n");
        out.write(sb.toString().getBytes(StandardCharsets.US_ASCII));
        out.flush();

        int sendLen = r.truncateAfterBytes >= 0 ? Math.min(len, r.truncateAfterBytes) : len;
        int[] throttle = r.throttlePolicy != null ? r.throttlePolicy.throttleSpec(reqIdx, headers) : null;
        if (throttle == null) {
            if (sendLen > 0) out.write(r.body, start, sendLen);
            out.flush();
        } else {
            int chunkBytes = throttle[0];
            int sleepMs = throttle[1];
            int pos = start;
            int remaining = sendLen;
            while (remaining > 0 && !s.isClosed()) {
                int toWrite = Math.min(chunkBytes, remaining);
                out.write(r.body, pos, toWrite);
                out.flush();
                pos += toWrite;
                remaining -= toWrite;
                if (remaining > 0 && sleepMs > 0) {
                    Thread.sleep(sleepMs);
                }
            }
        }
    }

    private String localUrl(String path) {
        return "http://127.0.0.1:" + serverSocket.getLocalPort() + path;
    }

    private static byte[] pattern(int size, int seed) {
        byte[] b = new byte[size];
        for (int i = 0; i < size; i++) {
            b[i] = (byte) ((i * 37 + seed) & 0xFF);
        }
        return b;
    }

    private static String sha256(byte[] data) throws Exception {
        byte[] digest = MessageDigest.getInstance("SHA-256").digest(data);
        StringBuilder sb = new StringBuilder();
        for (byte b : digest) sb.append(String.format(Locale.ROOT, "%02x", b));
        return sb.toString();
    }

    @Test
    public void detectorRespectsRampUpGraceAndTriggersAfter15sBelow16Kbps() {
        OnlineInstaller.LowSpeedStallDetector detector = new OnlineInstaller.LowSpeedStallDetector();
        long t = 10_000L;
        detector.startConnection(t, true);
        assertTrue(detector.isEnabledForCurrentConnection());
        assertEquals(15_000L, detector.getCurrentStallWindowMs());

        // 5s ramp-up grace at 4 KiB/s must never trigger or pre-fill low-speed window.
        for (int s = 1; s <= 5; s++) {
            t += 1_000L;
            assertFalse("Must not trigger during ramp-up grace (sec " + s + ")",
                    detector.recordSample(4 * 1024L, t));
        }
        // Next 14s below 16 KiB/s -> still below 15s threshold.
        for (int s = 1; s <= 14; s++) {
            t += 1_000L;
            assertFalse("Must not trigger before 15s low speed (sec " + s + ")",
                    detector.recordSample(4 * 1024L, t));
        }
        // 15th second below 16 KiB/s -> triggers stall reconnect!
        t += 1_000L;
        assertTrue("Must trigger at 15s sustained low speed", detector.recordSample(4 * 1024L, t));
        assertEquals(1, detector.getConsecutiveUnrecoveredStalls());
        assertFalse(detector.getLastConnectionRecovered());
    }

    @Test
    public void detectorAdaptiveWideningAndDisablesAfterThreeUnrecoveredStalls() {
        OnlineInstaller.LowSpeedStallDetector detector = new OnlineInstaller.LowSpeedStallDetector();
        long t = 0L;

        // Stall #1: 5s grace + 15s -> consecutive = 1
        detector.startConnection(t, true);
        assertEquals(15_000L, detector.getCurrentStallWindowMs());
        for (int s = 1; s <= 19; s++) {
            t += 1_000L;
            assertFalse(detector.recordSample(8 * 1024L, t));
        }
        t += 1_000L;
        assertTrue(detector.recordSample(8 * 1024L, t));
        assertEquals(1, detector.getConsecutiveUnrecoveredStalls());

        // Stall #2: 5s grace + 30s -> consecutive = 2
        t += 400L;
        detector.startConnection(t, true);
        assertEquals(30_000L, detector.getCurrentStallWindowMs());
        for (int s = 1; s <= 34; s++) {
            t += 1_000L;
            assertFalse(detector.recordSample(8 * 1024L, t));
        }
        t += 1_000L;
        assertTrue(detector.recordSample(8 * 1024L, t));
        assertEquals(2, detector.getConsecutiveUnrecoveredStalls());

        // Stall #3: 5s grace + 60s -> consecutive = 3
        t += 400L;
        detector.startConnection(t, true);
        assertEquals(60_000L, detector.getCurrentStallWindowMs());
        for (int s = 1; s <= 64; s++) {
            t += 1_000L;
            assertFalse(detector.recordSample(8 * 1024L, t));
        }
        t += 1_000L;
        assertTrue(detector.recordSample(8 * 1024L, t));
        assertEquals(3, detector.getConsecutiveUnrecoveredStalls());

        // Connection #4: >= 3 unrecovered stalls -> low-speed abort disabled for genuinely slow network!
        t += 400L;
        detector.startConnection(t, true);
        assertFalse(detector.isEnabledForCurrentConnection());
        assertEquals(Long.MAX_VALUE, detector.getCurrentStallWindowMs());
        for (int s = 1; s <= 300; s++) {
            t += 1_000L;
            assertFalse("Low-speed abort must stay disabled on genuinely slow link",
                    detector.recordSample(4 * 1024L, t));
        }
    }

    @Test
    public void detectorResetsOnRecoveryAndCatchesBurstyTrickle() {
        OnlineInstaller.LowSpeedStallDetector detector = new OnlineInstaller.LowSpeedStallDetector();
        long t = -500_000L; // Negative monotonic origin must also work cleanly!

        // Push consecutiveUnrecoveredStalls to 2.
        detector.startConnection(t, true);
        for (int s = 1; s <= 20; s++) {
            t += 1_000L;
            detector.recordSample(4 * 1024L, t);
        }
        assertEquals(1, detector.getConsecutiveUnrecoveredStalls());

        t += 400L;
        detector.startConnection(t, true);
        for (int s = 1; s <= 35; s++) {
            t += 1_000L;
            detector.recordSample(4 * 1024L, t);
        }
        assertEquals(2, detector.getConsecutiveUnrecoveredStalls());

        // Connection #3 recovers at 64 KiB/s for 2s (128 KiB total) -> resets consecutiveUnrecoveredStalls to 0!
        t += 400L;
        detector.startConnection(t, true);
        assertEquals(60_000L, detector.getCurrentStallWindowMs());
        t += 1_000L;
        assertFalse(detector.recordSample(64 * 1024L, t));
        assertEquals(2, detector.getConsecutiveUnrecoveredStalls()); // Only 64 KiB so far (< 128 KiB)
        t += 1_000L;
        assertFalse(detector.recordSample(64 * 1024L, t));
        assertTrue(detector.getLastConnectionRecovered());
        assertEquals(0, detector.getConsecutiveUnrecoveredStalls());
        assertEquals(15_000L, detector.getCurrentStallWindowMs());

        // Finish remaining 3s of grace at healthy speed.
        for (int s = 0; s < 3; s++) {
            t += 1_000L;
            assertFalse(detector.recordSample(64 * 1024L, t));
        }

        // Now drop into bursty 8 KiB/s trickle (24 KiB every 3s, 0 on other seconds) -> triggers at 15s!
        boolean triggered = false;
        int secs = 0;
        for (int s = 1; s <= 20; s++) {
            t += 1_000L;
            long bytes = (s % 3 == 0) ? (24 * 1024L) : 0L;
            if (detector.recordSample(bytes, t)) {
                triggered = true;
                secs = s;
                break;
            }
        }
        assertTrue("Bursty 8 KiB/s trickle must still trigger low-speed stall", triggered);
        assertEquals(15, secs);
        assertEquals(1, detector.getConsecutiveUnrecoveredStalls());
    }

    @Test
    public void detectorTriggersOnZeroByteSocketTimeoutSlices() {
        OnlineInstaller.LowSpeedStallDetector detector = new OnlineInstaller.LowSpeedStallDetector();
        long t = 1_000L;
        detector.startConnection(t, true);
        // Fast for 5s (512 KiB/s)
        for (int s = 1; s <= 5; s++) {
            t += 1_000L;
            assertFalse(detector.recordSample(512 * 1024L, t));
        }
        assertTrue(detector.getLastConnectionRecovered());

        // Then dead socket: 3s SocketTimeoutException slices with 0 bytes.
        for (int i = 1; i <= 4; i++) {
            t += 3_000L;
            assertFalse("Should not trigger before 15s (at " + (i * 3) + "s)",
                    detector.recordSample(0L, t));
        }
        t += 3_000L; // 15s of 0 B/s
        assertTrue("Zero-byte dead socket must trigger stall at 15s instead of 45s",
                detector.recordSample(0L, t));
    }

    @Test
    public void singleStreamAutoReconnectsOnLowSpeedStallWithRangeAndConnectionClose() throws Exception {
        OnlineInstaller.lowSpeedStallConfig = new OnlineInstaller.LowSpeedStallDetector.Config(
                OnlineInstaller.LOW_SPEED_THRESHOLD_BPS,
                OnlineInstaller.LOW_SPEED_RECOVERY_BPS,
                32 * 1024L,
                150L,
                100L,
                new long[]{400L, 800L, 1_600L}
        );
        OnlineInstaller.stallReconnectDelayMs = 50L;
        OnlineInstaller.readSliceTimeoutMs = 200;

        byte[] data = pattern(128 * 1024, 17);
        String hash = sha256(data);
        // Connection #0 throttles at ~4 KB/s (400 bytes per 100ms); Connection #1+ serves full speed!
        routes.put("/single.bin", new Resource(
                data,
                "\"etag-single\"",
                "bytes",
                true,
                (reqIdx, headers) -> reqIdx == 0 ? new int[]{400, 100} : null
        ));

        File dir = tmp.newFolder("single-stall");
        ShadowStatFs.registerStats(dir.getPath(), 1_000_000, 1_000_000, 1_000_000);
        File part = new File(dir, "single.bin.part");

        OnlineInstaller.INSTANCE.downloadFileWithResume(
                localUrl("/single.bin"),
                part,
                data.length,
                hash,
                Collections.singletonMap("User-Agent", "AliceHubTest/1.0"),
                null,
                () -> Unit.INSTANCE,
                (done, total, speed) -> Unit.INSTANCE
        );

        assertArrayEquals(data, Files.readAllBytes(part.toPath()));
        assertTrue("Expected stall auto-reconnect (>= 2 requests), got " + recordedRequests.size(),
                recordedRequests.size() >= 2);

        Map<String, String> retryReq = recordedRequests.get(1);
        String range = retryReq.get("range");
        assertNotNull("Retry request must resume with Range header", range);
        assertTrue("Unexpected Range header: " + range, range.startsWith("bytes=") && range.endsWith("-"));
        long resumedOffset = Long.parseLong(range.substring("bytes=".length(), range.length() - 1));
        assertTrue("Must resume from >0 bytes without losing prior progress, offset=" + resumedOffset,
                resumedOffset > 0L && resumedOffset < data.length);
        assertEquals("Retry after low-speed stall must force fresh TCP connection via Connection: close",
                "close", retryReq.get("connection"));
    }

    @Test
    public void segmentedDownloadAutoReconnectsOnThrottledSegmentWithoutLosingBytes() throws Exception {
        OnlineInstaller.lowSpeedStallConfig = new OnlineInstaller.LowSpeedStallDetector.Config(
                OnlineInstaller.LOW_SPEED_THRESHOLD_BPS,
                OnlineInstaller.LOW_SPEED_RECOVERY_BPS,
                32 * 1024L,
                150L,
                100L,
                new long[]{400L, 800L, 1_600L}
        );
        OnlineInstaller.stallReconnectDelayMs = 50L;
        OnlineInstaller.readSliceTimeoutMs = 200;

        byte[] data = pattern(256 * 1024, 43);
        String hash = sha256(data);
        AtomicInteger seg0Hits = new AtomicInteger(0);
        AtomicInteger seg1Hits = new AtomicInteger(0);
        // 256 KiB over 2 connections with minSegmentedBytes = 64 KiB produces 8 ordered 32 KiB segments.
        int segSize = 32 * 1024;
        int midpoint = data.length / 2;

        // Throttle FIRST request for BOTH probe segment 0 ([0..segSize-1]) AND worker segment at midpoint
        // ([midpoint..midpoint+segSize-1]), then serve their retries at full speed!
        routes.put("/segmented.bin", new Resource(
                data,
                "\"etag-seg\"",
                "bytes",
                true,
                (reqIdx, headers) -> {
                    String range = headers.get("range");
                    if (range != null && range.startsWith("bytes=")) {
                        String spec = range.substring("bytes=".length());
                        int dash = spec.indexOf('-');
                        long start = Long.parseLong(spec.substring(0, dash));
                        long end = Long.parseLong(spec.substring(dash + 1));
                        if (end == segSize - 1L && start < segSize) {
                            return seg0Hits.getAndIncrement() == 0 ? new int[]{400, 100} : null;
                        } else if (start >= midpoint && end == midpoint + segSize - 1L) {
                            return seg1Hits.getAndIncrement() == 0 ? new int[]{400, 100} : null;
                        }
                    }
                    return null;
                }
        ));

        File dir = tmp.newFolder("seg-stall");
        ShadowStatFs.registerStats(dir.getPath(), 1_000_000, 1_000_000, 1_000_000);
        File part = new File(dir, "segmented.bin.part");

        OnlineInstaller.INSTANCE.downloadFileWithResume(
                localUrl("/segmented.bin"),
                part,
                data.length,
                hash,
                Collections.singletonMap("User-Agent", "AliceHubTest/1.0"),
                null,
                () -> Unit.INSTANCE,
                (done, total, speed) -> Unit.INSTANCE,
                2,
                64 * 1024L
        );

        assertArrayEquals(data, Files.readAllBytes(part.toPath()));
        assertTrue("Probe segment 0 should have reconnected after stall", seg0Hits.get() >= 2);
        assertTrue("Worker segment at midpoint should have reconnected after stall", seg1Hits.get() >= 2);

        boolean foundSeg0FreshRetry = false;
        boolean foundSeg1FreshRetry = false;
        for (Map<String, String> req : recordedRequests) {
            String range = req.get("range");
            if (range == null || !range.startsWith("bytes=")) continue;
            if (!"close".equals(req.get("connection"))) continue;
            String spec = range.substring("bytes=".length());
            int dash = spec.indexOf('-');
            long start = Long.parseLong(spec.substring(0, dash));
            long end = Long.parseLong(spec.substring(dash + 1));
            if (end == segSize - 1L && start > 0L) {
                foundSeg0FreshRetry = true;
            }
            if (end == midpoint + segSize - 1L && start > midpoint) {
                foundSeg1FreshRetry = true;
            }
        }
        assertTrue("Segment 0 retry must advance offset and send Connection: close", foundSeg0FreshRetry);
        assertTrue("Worker segment retry must advance offset and send Connection: close", foundSeg1FreshRetry);
    }

    @Test
    public void nonResumableHashlessStreamWithoutStrongEtagDoesNotAbortOnLowSpeed() throws Exception {
        OnlineInstaller.lowSpeedStallConfig = new OnlineInstaller.LowSpeedStallDetector.Config(
                OnlineInstaller.LOW_SPEED_THRESHOLD_BPS,
                OnlineInstaller.LOW_SPEED_RECOVERY_BPS,
                32 * 1024L,
                100L,
                100L,
                new long[]{300L, 600L, 1_200L}
        );
        OnlineInstaller.stallReconnectDelayMs = 50L;
        OnlineInstaller.readSliceTimeoutMs = 200;

        // 4 KiB at ~4 KB/s takes ~1.0s — well past 100ms grace + 300ms stall window!
        byte[] data = pattern(4 * 1024, 91);
        routes.put("/hashless-weak.bin", new Resource(
                data,
                "W/\"weak-etag\"",
                "bytes",
                true,
                (reqIdx, headers) -> new int[]{400, 100}
        ));

        File dir = tmp.newFolder("hashless-no-abort");
        ShadowStatFs.registerStats(dir.getPath(), 1_000_000, 1_000_000, 1_000_000);
        File part = new File(dir, "hashless-weak.bin.part");

        OnlineInstaller.INSTANCE.downloadFileWithResume(
                localUrl("/hashless-weak.bin"),
                part,
                data.length,
                null,
                Collections.singletonMap("User-Agent", "AliceHubTest/1.0"),
                null,
                () -> Unit.INSTANCE,
                (done, total, speed) -> Unit.INSTANCE
        );

        assertArrayEquals(data, Files.readAllBytes(part.toPath()));
        assertEquals("Non-resumable hashless stream without strong ETag must NOT abort on low speed",
                1, recordedRequests.size());
    }

    @Test
    public void serverWithAcceptRangesNoneDoesNotAbortOnLowSpeed() throws Exception {
        OnlineInstaller.lowSpeedStallConfig = new OnlineInstaller.LowSpeedStallDetector.Config(
                OnlineInstaller.LOW_SPEED_THRESHOLD_BPS,
                OnlineInstaller.LOW_SPEED_RECOVERY_BPS,
                32 * 1024L,
                100L,
                100L,
                new long[]{300L, 600L, 1_200L}
        );
        OnlineInstaller.stallReconnectDelayMs = 50L;
        OnlineInstaller.readSliceTimeoutMs = 200;

        byte[] data = pattern(4 * 1024, 105);
        String hash = sha256(data);
        routes.put("/no-range.bin", new Resource(
                data,
                "\"etag-no-range\"",
                "none",
                false,
                (reqIdx, headers) -> new int[]{400, 100}
        ));

        File dir = tmp.newFolder("no-range-no-abort");
        ShadowStatFs.registerStats(dir.getPath(), 1_000_000, 1_000_000, 1_000_000);
        File part = new File(dir, "no-range.bin.part");

        OnlineInstaller.INSTANCE.downloadFileWithResume(
                localUrl("/no-range.bin"),
                part,
                data.length,
                hash,
                Collections.singletonMap("User-Agent", "AliceHubTest/1.0"),
                null,
                () -> Unit.INSTANCE,
                (done, total, speed) -> Unit.INSTANCE
        );

        assertArrayEquals(data, Files.readAllBytes(part.toPath()));
        assertEquals("Accept-Ranges: none stream must NOT abort on low speed",
                1, recordedRequests.size());
    }

    @Test
    public void genuinelySlowNetworkBacksOffAndFinishesAfterThreeUnrecoveredStalls() throws Exception {
        OnlineInstaller.lowSpeedStallConfig = new OnlineInstaller.LowSpeedStallDetector.Config(
                OnlineInstaller.LOW_SPEED_THRESHOLD_BPS,
                OnlineInstaller.LOW_SPEED_RECOVERY_BPS,
                32 * 1024L,
                100L,
                100L,
                new long[]{250L, 400L, 600L}
        );
        OnlineInstaller.stallReconnectDelayMs = 30L;
        OnlineInstaller.readSliceTimeoutMs = 200;

        // 12 KiB at ~4 KB/s (~3s total): stalls 3 times (~0.35s, ~0.5s, ~0.7s -> ~6 KiB),
        // then 4th connection disables low-speed abort and finishes remaining ~6 KiB cleanly!
        byte[] data = pattern(12 * 1024, 211);
        String hash = sha256(data);
        routes.put("/slow-forever.bin", new Resource(
                data,
                "\"etag-slow\"",
                "bytes",
                true,
                (reqIdx, headers) -> new int[]{400, 100}
        ));

        File dir = tmp.newFolder("genuinely-slow");
        ShadowStatFs.registerStats(dir.getPath(), 1_000_000, 1_000_000, 1_000_000);
        File part = new File(dir, "slow-forever.bin.part");

        OnlineInstaller.INSTANCE.downloadFileWithResume(
                localUrl("/slow-forever.bin"),
                part,
                data.length,
                hash,
                Collections.singletonMap("User-Agent", "AliceHubTest/1.0"),
                null,
                () -> Unit.INSTANCE,
                (done, total, speed) -> Unit.INSTANCE
        );

        assertArrayEquals(data, Files.readAllBytes(part.toPath()));
        assertEquals("Expected 3 adaptive stall reconnects followed by 4th connection completing without abort",
                4, recordedRequests.size());
    }

    @Test
    public void hashlessDownloadWithoutStrongEtagExpiresRetryBudgetWhenDroppingPast1MiB() throws Exception {
        OnlineInstaller.retryBackoffBaseMs = 5L;

        // 1.5 MiB payload served hashless with a weak ETag; server drops connection after 1.1 MiB (> 1 MiB) every time.
        // Because the unvalidated .part is discarded on retry, retry budget MUST NOT reset or loop infinitely!
        byte[] data = pattern(1536 * 1024, 53);
        routes.put("/hashless-drop.bin", new Resource(
                data,
                "W/\"weak-etag\"",
                "bytes",
                true,
                null,
                1120 * 1024
        ));

        File dir = tmp.newFolder("hashless-drop");
        ShadowStatFs.registerStats(dir.getPath(), 1_000_000, 1_000_000, 1_000_000);
        File part = new File(dir, "hashless-drop.bin.part");

        try {
            OnlineInstaller.INSTANCE.downloadFileWithResume(
                    localUrl("/hashless-drop.bin"),
                    part,
                    data.length,
                    null,
                    Collections.singletonMap("User-Agent", "AliceHubTest/1.0"),
                    null,
                    () -> Unit.INSTANCE,
                    (done, total, speed) -> Unit.INSTANCE
            );
            fail("Expected IOException once MAX_HTTP_RETRIES is exhausted");
        } catch (Exception expected) {
            assertTrue("Expected IOException, got " + expected, expected instanceof IOException);
            assertTrue(expected.getMessage() != null && !expected.getMessage().isEmpty());
        }
        assertEquals("Retry budget must expire cleanly after 8 attempts instead of resetting infinitely",
                8, recordedRequests.size());
    }

    @Test
    public void unchangedStrongEtagWith200OkMarksRangeUnsupportedAndCompletesWithoutAbort() throws Exception {
        OnlineInstaller.lowSpeedStallConfig = new OnlineInstaller.LowSpeedStallDetector.Config(
                OnlineInstaller.LOW_SPEED_THRESHOLD_BPS,
                OnlineInstaller.LOW_SPEED_RECOVERY_BPS,
                32 * 1024L,
                100L,
                100L,
                new long[]{300L, 600L, 1_200L}
        );
        OnlineInstaller.stallReconnectDelayMs = 50L;
        OnlineInstaller.readSliceTimeoutMs = 200;

        byte[] data = pattern(6 * 1024, 67);
        String hash = sha256(data);
        String url = localUrl("/ignored-range-same-etag.bin");
        // Misbehaving server advertises Accept-Ranges: bytes and strong ETag, yet ignores Range and returns 200 OK!
        routes.put("/ignored-range-same-etag.bin", new Resource(
                data,
                "\"same-strong-etag\"",
                "bytes",
                false,
                (reqIdx, headers) -> new int[]{400, 100}
        ));

        File dir = tmp.newFolder("ignored-range-same-etag");
        ShadowStatFs.registerStats(dir.getPath(), 1_000_000, 1_000_000, 1_000_000);
        File part = new File(dir, "file.bin.part");
        File meta = new File(part.getPath() + ".meta");
        byte[] prefix = new byte[2048];
        System.arraycopy(data, 0, prefix, 0, prefix.length);
        Files.write(part.toPath(), prefix);
        Files.write(meta.toPath(), new JSONObject()
                .put("url", url)
                .put("etag", "\"same-strong-etag\"")
                .put("totalBytes", data.length)
                .put("sha256", hash)
                .toString()
                .getBytes(StandardCharsets.UTF_8));

        OnlineInstaller.INSTANCE.downloadFileWithResume(
                url,
                part,
                data.length,
                hash,
                Collections.singletonMap("User-Agent", "AliceHubTest/1.0"),
                null,
                () -> Unit.INSTANCE,
                (done, total, speed) -> Unit.INSTANCE
        );

        assertArrayEquals(data, Files.readAllBytes(part.toPath()));
        assertEquals("200 OK with unchanged strong ETag proves Range was ignored; must not abort and discard full stream",
                1, recordedRequests.size());
        assertEquals("bytes=2048-", recordedRequests.get(0).get("range"));
        assertEquals("\"same-strong-etag\"", recordedRequests.get(0).get("if-range"));
    }

    @Test
    public void changedStrongEtagWith200OkStillAllowsResumableStallReconnect() throws Exception {
        OnlineInstaller.lowSpeedStallConfig = new OnlineInstaller.LowSpeedStallDetector.Config(
                OnlineInstaller.LOW_SPEED_THRESHOLD_BPS,
                OnlineInstaller.LOW_SPEED_RECOVERY_BPS,
                32 * 1024L,
                150L,
                100L,
                new long[]{350L, 700L, 1_400L}
        );
        OnlineInstaller.stallReconnectDelayMs = 50L;
        OnlineInstaller.readSliceTimeoutMs = 200;

        byte[] data = pattern(128 * 1024, 73);
        String hash = sha256(data);
        String url = localUrl("/changed-etag.bin");
        // Request 0 sees If-Range mismatch ("old-etag" != "new-etag") -> 200 OK throttled;
        // Request 1 resumes "new-etag" with 206 Partial Content at full speed!
        routes.put("/changed-etag.bin", new Resource(
                data,
                "\"new-strong-etag\"",
                "bytes",
                true,
                (reqIdx, headers) -> reqIdx == 0 ? new int[]{400, 100} : null
        ));

        File dir = tmp.newFolder("changed-etag");
        ShadowStatFs.registerStats(dir.getPath(), 1_000_000, 1_000_000, 1_000_000);
        File part = new File(dir, "file.bin.part");
        File meta = new File(part.getPath() + ".meta");
        Files.write(part.toPath(), pattern(2048, 1));
        Files.write(meta.toPath(), new JSONObject()
                .put("url", url)
                .put("etag", "\"old-strong-etag\"")
                .put("totalBytes", data.length)
                .put("sha256", hash)
                .toString()
                .getBytes(StandardCharsets.UTF_8));

        OnlineInstaller.INSTANCE.downloadFileWithResume(
                url,
                part,
                data.length,
                hash,
                Collections.singletonMap("User-Agent", "AliceHubTest/1.0"),
                null,
                () -> Unit.INSTANCE,
                (done, total, speed) -> Unit.INSTANCE
        );

        assertArrayEquals(data, Files.readAllBytes(part.toPath()));
        assertTrue("Changed strong ETag + 200 OK must still allow stall auto-reconnect", recordedRequests.size() >= 2);
        assertEquals("\"old-strong-etag\"", recordedRequests.get(0).get("if-range"));
        assertEquals("\"new-strong-etag\"", recordedRequests.get(1).get("if-range"));
        assertEquals("close", recordedRequests.get(1).get("connection"));
        assertNotNull(recordedRequests.get(1).get("range"));
    }

    @Test
    public void probe200WithUnchangedEtagDoesNotAbortWhileChangedEtagStillReconnects() throws Exception {
        OnlineInstaller.lowSpeedStallConfig = new OnlineInstaller.LowSpeedStallDetector.Config(
                OnlineInstaller.LOW_SPEED_THRESHOLD_BPS,
                OnlineInstaller.LOW_SPEED_RECOVERY_BPS,
                32 * 1024L,
                100L,
                100L,
                new long[]{300L, 600L, 1_200L}
        );
        OnlineInstaller.stallReconnectDelayMs = 50L;
        OnlineInstaller.readSliceTimeoutMs = 200;

        // Sub-case A: Probe receives 200 OK with UNCHANGED strong ETag -> server ignored Range -> finish in 1 request!
        byte[] sameData = pattern(8 * 1024, 83);
        String sameHash = sha256(sameData);
        String sameUrl = localUrl("/probe-same-etag.bin");
        routes.put("/probe-same-etag.bin", new Resource(
                sameData,
                "\"probe-same-etag\"",
                "bytes",
                false,
                (reqIdx, headers) -> new int[]{400, 100}
        ));

        File dirA = tmp.newFolder("probe-same");
        ShadowStatFs.registerStats(dirA.getPath(), 1_000_000, 1_000_000, 1_000_000);
        File partA = new File(dirA, "probe-same.bin.part");
        File metaA = new File(partA.getPath() + ".meta");
        byte[] prefixA = new byte[1024];
        System.arraycopy(sameData, 0, prefixA, 0, prefixA.length);
        Files.write(partA.toPath(), prefixA);
        Files.write(metaA.toPath(), new JSONObject()
                .put("url", sameUrl)
                .put("etag", "\"probe-same-etag\"")
                .put("totalBytes", sameData.length)
                .put("sha256", sameHash)
                .toString()
                .getBytes(StandardCharsets.UTF_8));

        OnlineInstaller.INSTANCE.downloadFileWithResume(
                sameUrl,
                partA,
                sameData.length,
                sameHash,
                Collections.singletonMap("User-Agent", "AliceHubTest/1.0"),
                null,
                () -> Unit.INSTANCE,
                (done, total, speed) -> Unit.INSTANCE,
                2,
                4096L
        );
        assertArrayEquals(sameData, Files.readAllBytes(partA.toPath()));
        assertEquals("Probe 200 OK with unchanged strong ETag must not abort on low speed", 1, recordedRequests.size());

        // Sub-case B: Probe receives 200 OK with CHANGED strong ETag -> stall auto-reconnect hands off and resumes!
        recordedRequests.clear();
        byte[] newData = pattern(128 * 1024, 89);
        String newHash = sha256(newData);
        String newUrl = localUrl("/probe-changed-etag.bin");
        routes.put("/probe-changed-etag.bin", new Resource(
                newData,
                "\"probe-new-etag\"",
                "bytes",
                true,
                (reqIdx, headers) -> reqIdx == 0 ? new int[]{400, 100} : null
        ));

        File dirB = tmp.newFolder("probe-changed");
        ShadowStatFs.registerStats(dirB.getPath(), 1_000_000, 1_000_000, 1_000_000);
        File partB = new File(dirB, "probe-changed.bin.part");
        File metaB = new File(partB.getPath() + ".meta");
        Files.write(partB.toPath(), pattern(2048, 2));
        Files.write(metaB.toPath(), new JSONObject()
                .put("url", newUrl)
                .put("etag", "\"probe-old-etag\"")
                .put("totalBytes", newData.length)
                .put("sha256", newHash)
                .toString()
                .getBytes(StandardCharsets.UTF_8));

        OnlineInstaller.INSTANCE.downloadFileWithResume(
                newUrl,
                partB,
                newData.length,
                newHash,
                Collections.singletonMap("User-Agent", "AliceHubTest/1.0"),
                null,
                () -> Unit.INSTANCE,
                (done, total, speed) -> Unit.INSTANCE,
                2,
                32 * 1024L
        );
        assertArrayEquals(newData, Files.readAllBytes(partB.toPath()));
        assertTrue("Probe 200 OK with changed strong ETag must still auto-reconnect on stall",
                recordedRequests.size() >= 2);
        assertEquals("\"probe-old-etag\"", recordedRequests.get(0).get("if-range"));
        assertEquals("\"probe-new-etag\"", recordedRequests.get(1).get("if-range"));
        assertEquals("close", recordedRequests.get(1).get("connection"));

        // Sub-case C: Probe receives 200 OK with CHANGED strong ETag but OMITS Accept-Ranges -> must NOT abort!
        recordedRequests.clear();
        byte[] noArData = pattern(6 * 1024, 97);
        String noArHash = sha256(noArData);
        String noArUrl = localUrl("/probe-changed-no-ar.bin");
        routes.put("/probe-changed-no-ar.bin", new Resource(
                noArData,
                "\"probe-new-no-ar\"",
                null,
                false,
                (reqIdx, headers) -> new int[]{400, 100}
        ));

        File dirC = tmp.newFolder("probe-changed-no-ar");
        ShadowStatFs.registerStats(dirC.getPath(), 1_000_000, 1_000_000, 1_000_000);
        File partC = new File(dirC, "probe-changed-no-ar.bin.part");
        File metaC = new File(partC.getPath() + ".meta");
        Files.write(partC.toPath(), pattern(1024, 3));
        Files.write(metaC.toPath(), new JSONObject()
                .put("url", noArUrl)
                .put("etag", "\"probe-old-no-ar\"")
                .put("totalBytes", noArData.length)
                .put("sha256", noArHash)
                .toString()
                .getBytes(StandardCharsets.UTF_8));

        OnlineInstaller.INSTANCE.downloadFileWithResume(
                noArUrl,
                partC,
                noArData.length,
                noArHash,
                Collections.singletonMap("User-Agent", "AliceHubTest/1.0"),
                null,
                () -> Unit.INSTANCE,
                (done, total, speed) -> Unit.INSTANCE,
                2,
                4096L
        );
        assertArrayEquals(noArData, Files.readAllBytes(partC.toPath()));
        assertEquals("Probe 200 OK omitting Accept-Ranges must NOT abort on low speed even if ETag changed",
                1, recordedRequests.size());
    }

    @Test
    public void boundedProbe200ThenOpenEnded206ClearsRangeUnsupportedAndSurvivesOver8Drops() throws Exception {
        OnlineInstaller.retryBackoffBaseMs = 5L;

        // 10 MiB payload: bounded probe gets 200 OK (drops after 1.1 MiB -> falls back with initialRangeUnsupported = true),
        // then open-ended Range: bytes=<offset>- gets validated 206 Partial Content (each dropping after 1.1 MiB).
        // Validated 206 must clear rangeUnsupported so progress-based retry reset lets it survive > 8 drops and succeed!
        byte[] data = pattern(10 * 1024 * 1024, 131);
        String hash = sha256(data);
        routes.put("/open-ended-206.bin", new Resource(
                data,
                "\"etag-open-ended\"",
                "bytes",
                true,
                true,
                null,
                1120 * 1024
        ));

        File dir = tmp.newFolder("open-ended-206");
        ShadowStatFs.registerStats(dir.getPath(), 100_000_000, 100_000_000, 100_000_000);
        File part = new File(dir, "open-ended-206.bin.part");

        OnlineInstaller.INSTANCE.downloadFileWithResume(
                localUrl("/open-ended-206.bin"),
                part,
                data.length,
                hash,
                Collections.singletonMap("User-Agent", "AliceHubTest/1.0"),
                null,
                () -> Unit.INSTANCE,
                (done, total, speed) -> Unit.INSTANCE,
                2,
                2 * 1024 * 1024L
        );

        assertArrayEquals(data, Files.readAllBytes(part.toPath()));
        assertTrue("Expected > 8 interrupted requests (>8 retries) to complete via validated 206 retry reset, got "
                + recordedRequests.size(), recordedRequests.size() >= 10);
    }

    @Test
    public void detectorPreservesPendingRecoveryAcrossMixedHealthyWindows() {
        OnlineInstaller.LowSpeedStallDetector detector = new OnlineInstaller.LowSpeedStallDetector();
        long t = 0L;

        // Trigger 1 unrecovered stall -> consecutive = 1 (30s window).
        detector.startConnection(t, true);
        for (int s = 1; s <= 20; s++) {
            t += 1_000L;
            detector.recordSample(0L, t);
        }
        assertEquals(1, detector.getConsecutiveUnrecoveredStalls());

        // Conn 2: 5s grace + 12s silent -> inLowSpeed.
        // Then mixed healthy pair: 128 KiB (qualifies for recovery >= 32 KiB/s & >= 128 KiB) followed by 20 KiB (>= 16 KiB/s, < 32 KiB/s).
        t += 400L;
        detector.startConnection(t, true);
        assertEquals(30_000L, detector.getCurrentStallWindowMs());
        for (int s = 1; s <= 17; s++) {
            t += 1_000L;
            assertFalse(detector.recordSample(0L, t));
        }
        t += 1_000L; // Window 1: 128 KiB -> pendingRecovery = true, still inLowSpeed
        assertFalse(detector.recordSample(128 * 1024L, t));
        assertFalse(detector.getLastConnectionRecovered());
        assertEquals(1, detector.getConsecutiveUnrecoveredStalls());

        t += 1_000L; // Window 2: 20 KiB -> 2 consecutive healthy windows clear inLowSpeed AND apply pendingRecovery!
        assertFalse(detector.recordSample(20 * 1024L, t));
        assertTrue("Pending recovery from window 1 must be applied when window 2 confirms healthy streak",
                detector.getLastConnectionRecovered());
        assertEquals(0, detector.getConsecutiveUnrecoveredStalls());
        assertEquals(15_000L, detector.getCurrentStallWindowMs());

        // Negative case: low-speed window between 128 KiB burst and two 20 KiB windows must clear pendingRecovery!
        OnlineInstaller.LowSpeedStallDetector broken = new OnlineInstaller.LowSpeedStallDetector();
        long bt = 0L;
        broken.startConnection(bt, true);
        for (int s = 1; s <= 20; s++) { bt += 1_000L; broken.recordSample(0L, bt); }
        assertEquals(1, broken.getConsecutiveUnrecoveredStalls());
        bt += 400L;
        broken.startConnection(bt, true);
        for (int s = 1; s <= 17; s++) { bt += 1_000L; assertFalse(broken.recordSample(0L, bt)); }
        bt += 1_000L; assertFalse(broken.recordSample(128 * 1024L, bt)); // sets pendingRecovery
        bt += 1_000L; assertFalse(broken.recordSample(0L, bt));          // breaks healthy streak -> clears pendingRecovery!
        bt += 1_000L; assertFalse(broken.recordSample(20 * 1024L, bt));
        bt += 1_000L; assertFalse(broken.recordSample(20 * 1024L, bt));  // exits inLowSpeed without recovery!
        assertFalse("Broken streak must NOT apply stale pendingRecovery", broken.getLastConnectionRecovered());
        assertEquals(1, broken.getConsecutiveUnrecoveredStalls());
    }

    @Test
    public void detectorCatchesPeriodic128KiBBurstsEvery14SecondsAndBacksOff() {
        OnlineInstaller.LowSpeedStallDetector detector = new OnlineInstaller.LowSpeedStallDetector();
        long t = 0L;

        // Conn 1 (15s window): 5s grace + 13s silent + 128 KiB burst at sec 14 (~9.1 KiB/s avg) + sec 15 silent -> triggers!
        detector.startConnection(t, true);
        for (int s = 1; s <= 5; s++) {
            t += 1_000L;
            assertFalse(detector.recordSample(0L, t));
        }
        for (int s = 1; s <= 14; s++) {
            t += 1_000L;
            long burst = (s == 14) ? (128 * 1024L) : 0L;
            assertFalse("Isolated 128 KiB burst at sec 14 must neither trigger early nor clear stall",
                    detector.recordSample(burst, t));
        }
        assertFalse("Isolated 128 KiB burst inside low-speed episode must not falsely mark connection recovered",
                detector.getLastConnectionRecovered());
        t += 1_000L; // sec 15 post-grace
        assertTrue("Periodic 128 KiB / 14s (~9.1 KiB/s) trickle must trigger at 15s",
                detector.recordSample(0L, t));
        assertEquals(1, detector.getConsecutiveUnrecoveredStalls());

        // Conn 2 (30s window): 128 KiB burst at sec 14 and sec 28 (~8.5 KiB/s avg) -> triggers at 30s!
        t += 400L;
        detector.startConnection(t, true);
        assertEquals(30_000L, detector.getCurrentStallWindowMs());
        for (int s = 1; s <= 5; s++) {
            t += 1_000L;
            assertFalse(detector.recordSample(0L, t));
        }
        for (int s = 1; s <= 29; s++) {
            t += 1_000L;
            long burst = (s % 14 == 0) ? (128 * 1024L) : 0L;
            assertFalse(detector.recordSample(burst, t));
        }
        t += 1_000L; // sec 30 post-grace
        assertTrue("Conn 2 must trigger at 30s despite periodic 128 KiB / 14s bursts",
                detector.recordSample(0L, t));
        assertEquals(2, detector.getConsecutiveUnrecoveredStalls());

        // Conn 3 (60s window): 128 KiB burst every 14s (sec 14, 28, 42, 56) -> triggers at 60s!
        t += 400L;
        detector.startConnection(t, true);
        assertEquals(60_000L, detector.getCurrentStallWindowMs());
        for (int s = 1; s <= 5; s++) {
            t += 1_000L;
            assertFalse(detector.recordSample(0L, t));
        }
        for (int s = 1; s <= 59; s++) {
            t += 1_000L;
            long burst = (s % 14 == 0) ? (128 * 1024L) : 0L;
            assertFalse(detector.recordSample(burst, t));
        }
        t += 1_000L; // sec 60 post-grace
        assertTrue("Conn 3 must trigger at 60s despite periodic 128 KiB / 14s bursts",
                detector.recordSample(0L, t));
        assertEquals(3, detector.getConsecutiveUnrecoveredStalls());

        // Conn 4: disabled after 3 unrecovered stalls.
        t += 400L;
        detector.startConnection(t, true);
        assertFalse(detector.isEnabledForCurrentConnection());

        // Also verify genuine recovery: 2 consecutive healthy >= 32 KiB/s windows clear low-speed and mark recovered!
        OnlineInstaller.LowSpeedStallDetector rec = new OnlineInstaller.LowSpeedStallDetector();
        long rt = 0L;
        rec.startConnection(rt, true);
        for (int s = 1; s <= 20; s++) { rt += 1_000L; rec.recordSample(0L, rt); }
        assertEquals(1, rec.getConsecutiveUnrecoveredStalls());
        rt += 400L;
        rec.startConnection(rt, true);
        for (int s = 1; s <= 5; s++) { rt += 1_000L; assertFalse(rec.recordSample(0L, rt)); }
        for (int s = 1; s <= 13; s++) { rt += 1_000L; assertFalse(rec.recordSample(0L, rt)); }
        // Two consecutive healthy windows (64 KiB/s each -> 128 KiB total) genuinely recover!
        rt += 1_000L; assertFalse(rec.recordSample(64 * 1024L, rt));
        assertFalse(rec.getLastConnectionRecovered());
        rt += 1_000L; assertFalse(rec.recordSample(64 * 1024L, rt));
        assertTrue(rec.getLastConnectionRecovered());
        assertEquals(0, rec.getConsecutiveUnrecoveredStalls());
    }

    @Test
    public void detectorFinishConnectionCreditsFastShortSegmentRecovery() {
        OnlineInstaller.LowSpeedStallDetector detector = new OnlineInstaller.LowSpeedStallDetector();
        long t = 0L;
        // Trigger 2 unrecovered stalls.
        detector.startConnection(t, true);
        for (int s = 1; s <= 20; s++) { t += 1_000L; detector.recordSample(0L, t); }
        t += 400L;
        detector.startConnection(t, true);
        for (int s = 1; s <= 35; s++) { t += 1_000L; detector.recordSample(0L, t); }
        assertEquals(2, detector.getConsecutiveUnrecoveredStalls());

        // Tiny segment (< 128 KiB) completing quickly must NOT reset backoff.
        t += 400L;
        detector.startConnection(t, true);
        assertFalse(detector.recordSample(64 * 1024L, t + 100L));
        detector.finishConnection(t + 100L);
        assertEquals(2, detector.getConsecutiveUnrecoveredStalls());

        // Fast short segment delivered entirely in the final unsampled read (192 KiB in 200ms) MUST reset backoff.
        t += 500L;
        detector.startConnection(t, true);
        detector.finishConnection(t + 200L, 192 * 1024L);
        assertTrue(detector.getLastConnectionRecovered());
        assertEquals(0, detector.getConsecutiveUnrecoveredStalls());

        // Trigger 1 stall again, then verify 64 KiB sampled + 128 KiB final read recovers too.
        t += 400L;
        detector.startConnection(t, true);
        for (int s = 1; s <= 20; s++) { t += 1_000L; detector.recordSample(0L, t); }
        assertEquals(1, detector.getConsecutiveUnrecoveredStalls());
        t += 400L;
        detector.startConnection(t, true);
        assertFalse(detector.recordSample(64 * 1024L, t + 100L));
        detector.finishConnection(t + 200L, 128 * 1024L);
        assertTrue(detector.getLastConnectionRecovered());
        assertEquals(0, detector.getConsecutiveUnrecoveredStalls());

        // Slow segment (>= 128 KiB at ~8 KiB/s) must NOT reset backoff even when disabled after 3 stalls.
        for (int stall = 0; stall < 3; stall++) {
            t += 400L;
            detector.startConnection(t, true);
            long win = (stall == 0) ? 20 : (stall == 1 ? 35 : 65);
            for (int s = 1; s <= win; s++) { t += 1_000L; detector.recordSample(0L, t); }
        }
        assertEquals(3, detector.getConsecutiveUnrecoveredStalls());
        t += 400L;
        detector.startConnection(t, true);
        assertFalse(detector.isEnabledForCurrentConnection());
        for (int s = 1; s <= 20; s++) {
            t += 1_000L;
            assertFalse(detector.recordSample(8 * 1024L, t));
        }
        detector.finishConnection(t);
        assertEquals(3, detector.getConsecutiveUnrecoveredStalls());
    }

    @Test
    public void segmentedDownloadWorkerPreservesSlowLinkBackoffAcrossClaimedSegments() throws Exception {
        // Short adaptive windows (150ms -> 200ms -> 250ms -> disabled) on a consistently slow ~4 KB/s link.
        // With 1 worker resuming 4 pre-existing unfinished segments, sharing the worker's stall detector
        // means backoff triggers at most 3 times total (4 segments + 3 stall retries = 7 requests),
        // rather than 3 times per segment (16 requests).
        OnlineInstaller.lowSpeedStallConfig = new OnlineInstaller.LowSpeedStallDetector.Config(
                OnlineInstaller.LOW_SPEED_THRESHOLD_BPS,
                OnlineInstaller.LOW_SPEED_RECOVERY_BPS,
                128 * 1024L,
                50L,
                50L,
                new long[]{150L, 200L, 250L}
        );
        OnlineInstaller.stallReconnectDelayMs = 20L;
        OnlineInstaller.readSliceTimeoutMs = 150;

        byte[] data = pattern(16 * 1024, 59); // 4 segments x 4 KiB
        String hash = sha256(data);
        String url = localUrl("/slow-multi-seg.bin");
        routes.put("/slow-multi-seg.bin", new Resource(
                data,
                "\"etag-slow-multi\"",
                "bytes",
                true,
                (reqIdx, headers) -> new int[]{400, 100} // ~4 KiB/s on every request
        ));

        File dir = tmp.newFolder("seg-slow-backoff");
        ShadowStatFs.registerStats(dir.getPath(), 1_000_000, 1_000_000, 1_000_000);
        File part = new File(dir, "slow-multi-seg.bin.part");
        Files.write(part.toPath(), new byte[0]);
        File meta = new File(part.getPath() + ".meta");
        String metaJson = "{\"url\":\"" + url + "\",\"etag\":\"\\\"etag-slow-multi\\\"\",\"totalBytes\":"
                + data.length + ",\"sha256\":\"" + hash + "\",\"segmented\":true,\"segments\":"
                + "[[0,4095,0],[4096,8191,0],[8192,12287,0],[12288,16383,0]]}";
        Files.write(meta.toPath(), metaJson.getBytes(StandardCharsets.UTF_8));

        OnlineInstaller.INSTANCE.downloadFileWithResume(
                url,
                part,
                data.length,
                hash,
                Collections.singletonMap("User-Agent", "AliceHubTest/1.0"),
                null,
                () -> Unit.INSTANCE,
                (done, total, speed) -> Unit.INSTANCE,
                1,
                4 * 1024L
        );

        assertArrayEquals(data, Files.readAllBytes(part.toPath()));
        int freshRetries = 0;
        for (Map<String, String> req : recordedRequests) {
            if ("close".equals(req.get("connection"))) {
                freshRetries++;
            }
        }
        assertEquals("Worker must trigger exactly 3 adaptive backoff retries across all 4 slow segments, not reset per segment",
                3, freshRetries);
        assertEquals("Expected 4 segment requests + 3 stall reconnects = 7 total requests",
                7, recordedRequests.size());
    }

    @Test
    public void segmentedDownloadFastFinalReadResetsSharedWorkerBackoffForNextSegment() throws Exception {
        // Configure a single-entry stall window [250ms]: after 1 unrecovered stall, backoff would be
        // exhausted unless the fast retry tail (<= 256 KiB, completing on its final read) resets it!
        // Segment 0 stalls once -> retries remaining ~190 KiB at full speed (fitting in a single 256 KiB read)
        // -> must credit recovery via finishConnection(now, finalBytes) -> Segment 1 stalls once and
        // MUST STILL trigger automatic stall reconnect (which would be disabled if recovery wasn't credited).
        OnlineInstaller.lowSpeedStallConfig = new OnlineInstaller.LowSpeedStallDetector.Config(
                OnlineInstaller.LOW_SPEED_THRESHOLD_BPS,
                OnlineInstaller.LOW_SPEED_RECOVERY_BPS,
                128 * 1024L,
                50L,
                50L,
                new long[]{250L}
        );
        OnlineInstaller.stallReconnectDelayMs = 20L;
        OnlineInstaller.readSliceTimeoutMs = 150;

        int segLen = 192 * 1024; // Fits in one 256 KiB read buffer!
        byte[] data = pattern(segLen * 2, 77);
        String hash = sha256(data);
        String url = localUrl("/fast-tail-recovery.bin");
        AtomicInteger seg0Reqs = new AtomicInteger(0);
        AtomicInteger seg1Reqs = new AtomicInteger(0);
        routes.put("/fast-tail-recovery.bin", new Resource(
                data,
                "\"etag-fast-tail\"",
                "bytes",
                true,
                (reqIdx, headers) -> {
                    String range = headers.get("range");
                    if (range != null && range.startsWith("bytes=")) {
                        String spec = range.substring("bytes=".length());
                        long start = Long.parseLong(spec.substring(0, spec.indexOf('-')));
                        if (start < segLen) {
                            return seg0Reqs.getAndIncrement() == 0 ? new int[]{400, 100} : null;
                        } else {
                            return seg1Reqs.getAndIncrement() == 0 ? new int[]{400, 100} : null;
                        }
                    }
                    return null;
                }
        ));

        File dir = tmp.newFolder("seg-fast-tail-recovery");
        ShadowStatFs.registerStats(dir.getPath(), 1_000_000, 1_000_000, 1_000_000);
        File part = new File(dir, "fast-tail-recovery.bin.part");
        Files.write(part.toPath(), new byte[0]);
        File meta = new File(part.getPath() + ".meta");
        String metaJson = "{\"url\":\"" + url + "\",\"etag\":\"\\\"etag-fast-tail\\\"\",\"totalBytes\":"
                + data.length + ",\"sha256\":\"" + hash + "\",\"segmented\":true,\"segments\":"
                + "[[0," + (segLen - 1) + ",0],[" + segLen + "," + (segLen * 2 - 1) + ",0]]}";
        Files.write(meta.toPath(), metaJson.getBytes(StandardCharsets.UTF_8));

        OnlineInstaller.INSTANCE.downloadFileWithResume(
                url,
                part,
                data.length,
                hash,
                Collections.singletonMap("User-Agent", "AliceHubTest/1.0"),
                null,
                () -> Unit.INSTANCE,
                (done, total, speed) -> Unit.INSTANCE,
                1,
                segLen
        );

        assertArrayEquals(data, Files.readAllBytes(part.toPath()));
        assertEquals("Segment 0 must stall once and recover on fast final-read retry", 2, seg0Reqs.get());
        assertEquals("Segment 1 must still auto-reconnect (proving segment 0's fast final read reset backoff)",
                2, seg1Reqs.get());
    }
}
