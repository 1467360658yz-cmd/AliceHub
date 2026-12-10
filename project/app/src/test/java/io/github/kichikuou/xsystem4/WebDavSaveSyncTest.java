package io.github.kichikuou.xsystem4;

import android.content.Context;

import org.junit.After;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.ConscryptMode;

import java.io.BufferedInputStream;
import java.io.BufferedOutputStream;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.net.ServerSocket;
import java.net.Socket;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.Base64;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 33)
@ConscryptMode(ConscryptMode.Mode.OFF)
public class WebDavSaveSyncTest {
    private Context context;
    private MiniWebDavServer server;

    @Before
    public void setUp() throws Exception {
        context = RuntimeEnvironment.getApplication();
        WebDavSaveSync.INSTANCE.clearConfig(context);
        deleteTree(new File(context.getFilesDir(), "saves"));
        deleteTree(new File(context.getFilesDir(), "save_backups"));
        deleteTree(new File(context.getFilesDir(), "webdav_sync_state"));
        server = new MiniWebDavServer("alice", "s3cr3t");
        server.start();
    }

    @After
    public void tearDown() {
        if (server != null) server.stop();
        WebDavSaveSync.INSTANCE.clearConfig(context);
    }

    private static void deleteTree(File f) {
        if (!f.exists()) return;
        File[] children = f.listFiles();
        if (children != null) {
            for (File c : children) deleteTree(c);
        }
        f.delete();
    }

    private static void writeBytes(File f, byte[] data) throws Exception {
        File parent = f.getParentFile();
        if (parent != null && !parent.isDirectory()) parent.mkdirs();
        try (FileOutputStream fos = new FileOutputStream(f)) {
            fos.write(data);
        }
    }

    private WebDavConfig testConfig(boolean autoSync) {
        return new WebDavConfig(
                true,
                autoSync,
                "http://127.0.0.1:" + server.getPort() + "/dav",
                "alice",
                "s3cr3t",
                "/AliceHub/Saves",
                0L
        );
    }

    @Test
    public void configRoundTripAndClear() {
        WebDavConfig cfg = testConfig(false);
        WebDavSaveSync.INSTANCE.saveConfig(context, cfg);
        WebDavConfig loaded = WebDavSaveSync.INSTANCE.loadConfig(context);
        assertTrue(loaded.getEnabled());
        assertFalse(loaded.getAutoSync());
        assertEquals("http://127.0.0.1:" + server.getPort() + "/dav", loaded.getServerUrl());
        assertEquals("alice", loaded.getUsername());
        assertEquals("s3cr3t", loaded.getPassword());
        assertEquals("/AliceHub/Saves", loaded.getRemotePath());

        WebDavSaveSync.INSTANCE.clearConfig(context);
        assertFalse(WebDavSaveSync.INSTANCE.loadConfig(context).isConfigured());
    }

    @Test
    public void testConnectionCreatesRemoteRootAndRejectsBadAuth() {
        WebDavSaveSync.INSTANCE.testConnection(testConfig(true));
        assertTrue(server.hasDir("/dav/AliceHub/Saves"));

        boolean threwAuth = false;
        try {
            WebDavConfig bad = new WebDavConfig(
                    true, true, "http://127.0.0.1:" + server.getPort() + "/dav",
                    "alice", "wrong", "/AliceHub/Saves", 0L);
            WebDavSaveSync.INSTANCE.testConnection(bad);
        } catch (Exception e) {
            threwAuth = (e instanceof WebDavHttpException && ((WebDavHttpException) e).getStatusCode() == 401);
        }
        assertTrue(threwAuth);
    }

    @Test
    public void twoWaySyncWithCjkNamesFastPathSkipBackupAndConflictCopy() throws Exception {
        WebDavConfig cfg = testConfig(true);
        File gameDir = AppStorage.INSTANCE.saveDir(context, "兰斯10");
        File saveDataDir = new File(gameDir, "SaveData");
        saveDataDir.mkdirs();
        File slot1 = new File(saveDataDir, "LocalSave1.asd");
        byte[] slot1Data = "initial-save-v1".getBytes(StandardCharsets.UTF_8);
        writeBytes(slot1, slot1Data);
        // Ignored files must never be uploaded
        writeBytes(new File(gameDir, ".nomedia"), new byte[0]);
        writeBytes(new File(gameDir, "crash.log"), "ignored log".getBytes(StandardCharsets.UTF_8));
        writeBytes(new File(saveDataDir, "LocalSave1.asd.hub-edit.bak"), "ignored bak".getBytes(StandardCharsets.UTF_8));

        // 1. Initial push
        WebDavSaveSync.Summary s1 = WebDavSaveSync.INSTANCE.syncGame(context, gameDir, WebDavSaveSync.Mode.TWO_WAY, cfg);
        assertEquals(0, s1.getPulled());
        assertEquals(1, s1.getPushed());
        assertEquals(0, s1.getConflicts());
        assertArrayEquals(slot1Data, server.getFile("/dav/AliceHub/Saves/兰斯10/SaveData/LocalSave1.asd"));
        assertFalse(server.hasFile("/dav/AliceHub/Saves/兰斯10/.nomedia"));
        assertFalse(server.hasFile("/dav/AliceHub/Saves/兰斯10/crash.log"));

        // 2. Second sync with no changes must fast-path skip (0 GETs, 0 PUTs)
        int getsBefore = server.getCount.get();
        int putsBefore = server.putCount.get();
        WebDavSaveSync.Summary s2 = WebDavSaveSync.INSTANCE.syncGame(context, gameDir, WebDavSaveSync.Mode.TWO_WAY, cfg);
        assertEquals(0, s2.getPulled());
        assertEquals(0, s2.getPushed());
        assertEquals(0, s2.getConflicts());
        assertEquals(getsBefore, server.getCount.get());
        assertEquals(putsBefore, server.putCount.get());

        // 3. Remote updates slot1 -> pull must back up local save and overwrite slot1
        byte[] remoteV2 = "remote-save-v2".getBytes(StandardCharsets.UTF_8);
        server.putFile("/dav/AliceHub/Saves/兰斯10/SaveData/LocalSave1.asd", remoteV2);
        WebDavSaveSync.Summary s3 = WebDavSaveSync.INSTANCE.syncGame(context, gameDir, WebDavSaveSync.Mode.TWO_WAY, cfg);
        assertEquals(1, s3.getPulled());
        assertEquals(0, s3.getPushed());
        assertEquals(0, s3.getConflicts());
        assertArrayEquals(remoteV2, Files.readAllBytes(slot1.toPath()));
        File[] backups = AppStorage.INSTANCE.backupDir(context, "兰斯10").listFiles();
        boolean hasAutoBackup = false;
        if (backups != null) {
            for (File b : backups) {
                if (b.getName().startsWith("webdav_auto_")) hasAutoBackup = true;
            }
        }
        assertTrue("Expected auto-backup before overwrite", hasAutoBackup);

        // 4. Both local and remote modify slot1 differently -> conflict preserves both without duplicate on re-sync
        byte[] localV3 = "local-branch-v3".getBytes(StandardCharsets.UTF_8);
        byte[] remoteV3 = "remote-branch-v3".getBytes(StandardCharsets.UTF_8);
        writeBytes(slot1, localV3);
        server.putFile("/dav/AliceHub/Saves/兰斯10/SaveData/LocalSave1.asd", remoteV3);
        WebDavSaveSync.Summary s4 = WebDavSaveSync.INSTANCE.syncGame(context, gameDir, WebDavSaveSync.Mode.TWO_WAY, cfg);
        assertEquals(0, s4.getPulled());
        assertEquals(0, s4.getPushed());
        assertEquals(1, s4.getConflicts());
        assertArrayEquals(localV3, Files.readAllBytes(slot1.toPath()));
        File conflict1 = null;
        int conflictCount1 = 0;
        for (File f : saveDataDir.listFiles()) {
            if (f.getName().contains(".conflict-")) {
                conflict1 = f;
                conflictCount1++;
            }
        }
        assertEquals(1, conflictCount1);
        assertArrayEquals(remoteV3, Files.readAllBytes(conflict1.toPath()));

        // Re-syncing the same unresolved conflict must NOT create a second conflict file
        WebDavSaveSync.Summary s5 = WebDavSaveSync.INSTANCE.syncGame(context, gameDir, WebDavSaveSync.Mode.TWO_WAY, cfg);
        assertEquals(1, s5.getConflicts());
        int conflictCount2 = 0;
        for (File f : saveDataDir.listFiles()) {
            if (f.getName().contains(".conflict-")) conflictCount2++;
        }
        assertEquals(1, conflictCount2);
    }

    @Test
    public void uploadOnlyDoesNotPullRemoteOnlyFilesAndSyncAllPullsRemoteGames() throws Exception {
        WebDavConfig cfg = testConfig(true);
        byte[] remoteOnlyData = "from-ios-device".getBytes(StandardCharsets.UTF_8);
        server.putFile("/dav/AliceHub/Saves/多娜多娜/SaveData/GlobalSave.asd", remoteOnlyData);

        File localDohna = AppStorage.INSTANCE.saveDir(context, "多娜多娜");
        localDohna.mkdirs();
        WebDavSaveSync.Summary upOnly = WebDavSaveSync.INSTANCE.syncGame(
                context, localDohna, WebDavSaveSync.Mode.UPLOAD_ONLY, cfg);
        assertEquals(0, upOnly.getPulled());
        assertEquals(0, upOnly.getPushed());
        assertFalse(new File(localDohna, "SaveData/GlobalSave.asd").exists());

        WebDavSaveSync.Summary all = WebDavSaveSync.INSTANCE.syncAll(context, WebDavSaveSync.Mode.TWO_WAY, cfg);
        assertEquals(1, all.getPulled());
        assertArrayEquals(remoteOnlyData, Files.readAllBytes(new File(localDohna, "SaveData/GlobalSave.asd").toPath()));
    }

    @Test
    public void propfindParserHandlesDefaultAndCustomNamespaces() {
        String xml = "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
                + "<multistatus xmlns=\"DAV:\" xmlns:lp1=\"DAV:\">"
                + "<response><href>/dav/AliceHub/Saves/</href>"
                + "<propstat><prop><resourcetype><collection/></resourcetype></prop><status>HTTP/1.1 200 OK</status></propstat></response>"
                + "<response><href>/dav/AliceHub/Saves/%E5%85%B0%E6%96%AF10/</href>"
                + "<propstat><prop><lp1:resourcetype><lp1:collection/></lp1:resourcetype></prop><status>HTTP/1.1 200 OK</status></propstat></response>"
                + "<response><href>https://example.com/dav/AliceHub/Saves/save%201%2B2.asd</href>"
                + "<propstat><prop><resourcetype/><getcontentlength>42</getcontentlength>"
                + "<getetag>\"abc-1\"</getetag><getlastmodified>Thu, 10 Dec 2026 10:00:00 GMT</getlastmodified></prop>"
                + "<status>HTTP/1.1 200 OK</status></propstat></response>"
                + "</multistatus>";
        List<WebDavEntry> entries = WebDavClient.parsePropfindXml(
                xml.getBytes(StandardCharsets.UTF_8), "/dav/AliceHub/Saves/", "");
        assertEquals(2, entries.size());
        WebDavEntry dir = null, file = null;
        for (WebDavEntry e : entries) {
            if (e.isDirectory()) dir = e; else file = e;
        }
        assertEquals("兰斯10", dir.getName());
        assertEquals("save 1+2.asd", file.getName());
        assertEquals(42L, file.getSize());
        assertEquals("\"abc-1\"", file.getEtag());
    }

    private static final class MiniWebDavServer {
        private final String expectedUser;
        private final String expectedPass;
        private final Set<String> dirs = ConcurrentHashMap.newKeySet();
        private final ConcurrentHashMap<String, byte[]> files = new ConcurrentHashMap<>();
        private final ConcurrentHashMap<String, String> etags = new ConcurrentHashMap<>();
        private final AtomicInteger etagSeq = new AtomicInteger(1);
        final AtomicInteger getCount = new AtomicInteger(0);
        final AtomicInteger putCount = new AtomicInteger(0);
        private final AtomicBoolean running = new AtomicBoolean(false);
        private ServerSocket serverSocket;

        MiniWebDavServer(String user, String pass) {
            this.expectedUser = user;
            this.expectedPass = pass;
            dirs.add("/");
            dirs.add("/dav");
        }

        int getPort() { return serverSocket.getLocalPort(); }
        boolean hasDir(String path) { return dirs.contains(norm(path)); }
        boolean hasFile(String path) { return files.containsKey(norm(path)); }
        byte[] getFile(String path) { return files.get(norm(path)); }

        void putFile(String path, byte[] data) {
            String n = norm(path);
            String cur = n.contains("/") ? n.substring(0, n.lastIndexOf('/')) : "";
            while (!cur.isEmpty()) {
                dirs.add(cur);
                cur = cur.contains("/") ? cur.substring(0, cur.lastIndexOf('/')) : "";
            }
            files.put(n, data.clone());
            etags.put(n, "\"e-" + etagSeq.getAndIncrement() + "\"");
        }

        void start() throws Exception {
            serverSocket = new ServerSocket(0);
            running.set(true);
            Thread t = new Thread(() -> {
                while (running.get()) {
                    try (Socket sock = serverSocket.accept()) {
                        handle(sock);
                    } catch (Throwable ignored) {
                        if (!running.get()) break;
                    }
                }
            });
            t.setDaemon(true);
            t.start();
        }

        void stop() {
            running.set(false);
            try { serverSocket.close(); } catch (Throwable ignored) {}
        }

        private static String norm(String raw) {
            String decoded = WebDavClient.decodePath(raw);
            StringBuilder sb = new StringBuilder();
            for (String p : decoded.split("/")) {
                if (!p.isEmpty()) sb.append('/').append(p);
            }
            return sb.length() == 0 ? "/" : sb.toString();
        }

        private static String encodeHref(String path, boolean isDir) {
            StringBuilder sb = new StringBuilder();
            for (String p : path.split("/")) {
                if (!p.isEmpty()) sb.append('/').append(WebDavClient.encodeSegment(p));
            }
            if (sb.length() == 0) sb.append('/');
            if (isDir && sb.charAt(sb.length() - 1) != '/') sb.append('/');
            return sb.toString();
        }

        private void handle(Socket sock) throws Exception {
            BufferedInputStream in = new BufferedInputStream(sock.getInputStream());
            BufferedOutputStream out = new BufferedOutputStream(sock.getOutputStream());
            String reqLine = readLine(in);
            if (reqLine == null) return;
            String[] parts = reqLine.split(" ");
            if (parts.length < 2) return;
            String method = parts[0];
            String target = parts[1];
            Map<String, String> headers = new LinkedHashMap<>();
            while (true) {
                String line = readLine(in);
                if (line == null || line.isEmpty()) break;
                int colon = line.indexOf(':');
                if (colon > 0) {
                    headers.put(line.substring(0, colon).trim().toLowerCase(Locale.ROOT),
                            line.substring(colon + 1).trim());
                }
            }
            int len = 0;
            if (headers.containsKey("content-length")) {
                len = Integer.parseInt(headers.get("content-length"));
            }
            byte[] body = new byte[len];
            int off = 0;
            while (off < len) {
                int n = in.read(body, off, len - off);
                if (n < 0) break;
                off += n;
            }
            String expectedAuth = "Basic " + Base64.getEncoder().encodeToString(
                    (expectedUser + ":" + expectedPass).getBytes(StandardCharsets.UTF_8));
            if (!expectedAuth.equals(headers.get("authorization"))) {
                Map<String, String> h = new LinkedHashMap<>();
                h.put("WWW-Authenticate", "Basic realm=\"Test\"");
                send(out, 401, "Unauthorized", h, new byte[0]);
                return;
            }
            String path = norm(target);
            switch (method) {
                case "OPTIONS":
                    send(out, 200, "OK", new LinkedHashMap<>(), new byte[0]);
                    break;
                case "MKCOL":
                    if (dirs.contains(path)) {
                        send(out, 405, "Method Not Allowed", new LinkedHashMap<>(), new byte[0]);
                    } else {
                        dirs.add(path);
                        send(out, 201, "Created", new LinkedHashMap<>(), new byte[0]);
                    }
                    break;
                case "PUT": {
                    putCount.incrementAndGet();
                    putFile(path, body);
                    Map<String, String> h = new LinkedHashMap<>();
                    h.put("ETag", etags.get(path));
                    send(out, 201, "Created", h, new byte[0]);
                    break;
                }
                case "GET": {
                    getCount.incrementAndGet();
                    byte[] data = files.get(path);
                    if (data == null) {
                        send(out, 404, "Not Found", new LinkedHashMap<>(), new byte[0]);
                    } else {
                        Map<String, String> h = new LinkedHashMap<>();
                        h.put("ETag", etags.get(path));
                        send(out, 200, "OK", h, data);
                    }
                    break;
                }
                case "PROPFIND": {
                    String depth = headers.getOrDefault("depth", "1");
                    if (!dirs.contains(path) && !files.containsKey(path)) {
                        send(out, 404, "Not Found", new LinkedHashMap<>(), new byte[0]);
                        return;
                    }
                    byte[] xml = buildPropfindXml(path, depth);
                    Map<String, String> h = new LinkedHashMap<>();
                    h.put("Content-Type", "application/xml; charset=utf-8");
                    send(out, 207, "Multi-Status", h, xml);
                    break;
                }
                default:
                    send(out, 405, "Method Not Allowed", new LinkedHashMap<>(), new byte[0]);
                    break;
            }
        }

        private byte[] buildPropfindXml(String path, String depth) {
            StringBuilder sb = new StringBuilder();
            sb.append("<?xml version=\"1.0\" encoding=\"utf-8\"?><D:multistatus xmlns:D=\"DAV:\">");
            if (dirs.contains(path)) {
                sb.append("<D:response><D:href>").append(encodeHref(path, true))
                        .append("</D:href><D:propstat><D:prop><D:resourcetype><D:collection/></D:resourcetype></D:prop>")
                        .append("<D:status>HTTP/1.1 200 OK</D:status></D:propstat></D:response>");
                if (!"0".equals(depth)) {
                    String prefix = "/".equals(path) ? "/" : path + "/";
                    for (String d : dirs) {
                        if (!d.equals(path) && d.startsWith(prefix) && !d.substring(prefix.length()).contains("/")) {
                            sb.append("<D:response><D:href>").append(encodeHref(d, true))
                                    .append("</D:href><D:propstat><D:prop><D:resourcetype><D:collection/></D:resourcetype></D:prop>")
                                    .append("<D:status>HTTP/1.1 200 OK</D:status></D:propstat></D:response>");
                        }
                    }
                    for (Map.Entry<String, byte[]> entry : files.entrySet()) {
                        String f = entry.getKey();
                        if (f.startsWith(prefix) && !f.substring(prefix.length()).contains("/")) {
                            sb.append("<D:response><D:href>").append(encodeHref(f, false))
                                    .append("</D:href><D:propstat><D:prop><D:resourcetype/>")
                                    .append("<D:getcontentlength>").append(entry.getValue().length).append("</D:getcontentlength>")
                                    .append("<D:getetag>").append(etags.get(f)).append("</D:getetag>")
                                    .append("</D:prop><D:status>HTTP/1.1 200 OK</D:status></D:propstat></D:response>");
                        }
                    }
                }
            }
            sb.append("</D:multistatus>");
            return sb.toString().getBytes(StandardCharsets.UTF_8);
        }

        private static String readLine(BufferedInputStream in) throws Exception {
            ByteArrayOutputStream buf = new ByteArrayOutputStream();
            boolean any = false;
            while (true) {
                int b = in.read();
                if (b < 0) return any ? buf.toString("ISO-8859-1") : null;
                any = true;
                if (b == '\n') break;
                if (b != '\r') buf.write(b);
            }
            return buf.toString("ISO-8859-1");
        }

        private static void send(BufferedOutputStream out, int code, String reason,
                                 Map<String, String> headers, byte[] body) throws Exception {
            StringBuilder sb = new StringBuilder();
            sb.append("HTTP/1.1 ").append(code).append(' ').append(reason).append("\r\n");
            sb.append("Content-Length: ").append(body.length).append("\r\n");
            sb.append("Connection: close\r\n");
            for (Map.Entry<String, String> e : headers.entrySet()) {
                sb.append(e.getKey()).append(": ").append(e.getValue()).append("\r\n");
            }
            sb.append("\r\n");
            out.write(sb.toString().getBytes(StandardCharsets.ISO_8859_1));
            if (body.length > 0) out.write(body);
            out.flush();
        }
    }
}
