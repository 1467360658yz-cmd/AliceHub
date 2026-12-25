package io.github.kichikuou.xsystem4;

import android.app.AlertDialog;
import android.app.Dialog;
import android.content.Context;
import android.content.Intent;
import android.os.Looper;
import android.text.method.PasswordTransformationMethod;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.EditText;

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
import org.robolectric.annotation.ConscryptMode;
import org.robolectric.fakes.RoboMenuItem;
import org.robolectric.shadows.ShadowAlertDialog;
import org.robolectric.shadows.ShadowLooper;

import java.io.BufferedInputStream;
import java.io.BufferedOutputStream;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.net.ServerSocket;
import java.net.Socket;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Base64;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.function.BooleanSupplier;
import java.util.zip.ZipEntry;
import java.util.zip.ZipFile;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.junit.Assert.assertThrows;
import static org.robolectric.Shadows.shadowOf;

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
                0L,
                true,
                Collections.emptySet()
        );
    }

    @Test
    public void configRoundTripAndClear() {
        Set<String> selected = new LinkedHashSet<>(Arrays.asList("兰斯10", "妻中蜜3"));
        WebDavConfig cfg = new WebDavConfig(
                true,
                false,
                "http://127.0.0.1:" + server.getPort() + "/dav",
                "alice",
                "s3cr3t",
                "/AliceHub/Saves",
                0L,
                false,
                selected
        );
        WebDavSaveSync.INSTANCE.saveConfig(context, cfg);
        WebDavConfig loaded = WebDavSaveSync.INSTANCE.loadConfig(context);
        assertTrue(loaded.getEnabled());
        assertFalse(loaded.getAutoSync());
        assertEquals("http://127.0.0.1:" + server.getPort() + "/dav", loaded.getServerUrl());
        assertEquals("alice", loaded.getUsername());
        assertEquals("s3cr3t", loaded.getPassword());
        assertEquals("/AliceHub/Saves", loaded.getRemotePath());
        assertFalse(loaded.getSyncAllGames());
        assertEquals(selected, loaded.getSelectedGames());
        assertTrue(loaded.shouldSyncGame("兰斯10"));
        assertFalse(loaded.shouldSyncGame("OtherGame"));

        // loadConfigSummary returns metadata without decrypting password (safe on UI thread).
        WebDavConfig summary = WebDavSaveSync.INSTANCE.loadConfigSummary(context);
        assertTrue(summary.getEnabled());
        assertFalse(summary.getAutoSync());
        assertEquals("http://127.0.0.1:" + server.getPort() + "/dav", summary.getServerUrl());
        assertEquals("alice", summary.getUsername());
        assertEquals("", summary.getPassword());
        assertEquals("/AliceHub/Saves", summary.getRemotePath());
        assertFalse(summary.getSyncAllGames());
        assertEquals(selected, summary.getSelectedGames());
        assertTrue(summary.isConfigured());
        assertTrue(summary.isActive());
        assertFalse(summary.isAutoSyncActive());

        // syncGame acquires the cross-process OS file lock (webdav_sync.lock in filesDir).
        File saveDir = new File(context.getFilesDir(), "saves/WebDavLockTest");
        saveDir.mkdirs();
        WebDavSaveSync.INSTANCE.syncGame(context, saveDir, WebDavSaveSync.Mode.UPLOAD_ONLY, testConfig(false));
        assertTrue(new File(context.getFilesDir(), "webdav_sync.lock").isFile());

        WebDavSaveSync.INSTANCE.clearConfig(context);
        assertFalse(WebDavSaveSync.INSTANCE.loadConfig(context).isConfigured());
        assertFalse(WebDavSaveSync.INSTANCE.loadConfigSummary(context).isConfigured());
    }

    @Test
    public void testConnectionCreatesRemoteRootAndRejectsBadAuth() {
        WebDavSaveSync.INSTANCE.testConnection(testConfig(true));
        assertTrue(server.hasDir("/dav/AliceHub/Saves"));

        boolean threwAuth = false;
        try {
            WebDavConfig bad = new WebDavConfig(
                    true, true, "http://127.0.0.1:" + server.getPort() + "/dav",
                    "alice", "wrong", "/AliceHub/Saves", 0L, true, Collections.emptySet());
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
        File autoBackupZip = null;
        if (backups != null) {
            for (File b : backups) {
                if (b.getName().startsWith("SaveData_") && b.getName().endsWith(".zip")) {
                    autoBackupZip = b;
                }
            }
        }
        assertNotNull("Expected SaveData_*.zip auto-backup before overwrite", autoBackupZip);
        try (ZipFile zf = new ZipFile(autoBackupZip)) {
            ZipEntry nested = zf.getEntry("SaveData/SaveData/LocalSave1.asd");
            assertNotNull("Auto-backup must preserve SaveData/ wrapper for SaveBackupRestore", nested);
        }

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
    public void downloadsDoNotOverwriteSavesWrittenDuringGet() throws Exception {
        WebDavConfig cfg = testConfig(true);
        for (boolean existing : new boolean[]{true, false}) {
            String gameName = existing ? "UpdatedSlot" : "NewSlot";
            File game = AppStorage.INSTANCE.saveDir(context, gameName);
            assertTrue(game.mkdirs() || game.isDirectory());
            File slot = new File(game, "slot.asd");
            String path = "/dav/AliceHub/Saves/" + gameName + "/slot.asd";
            if (existing) {
                Files.write(slot.toPath(), new byte[]{1, 2, 3});
                WebDavSaveSync.INSTANCE.syncGame(context, game, WebDavSaveSync.Mode.TWO_WAY, cfg);
            }
            byte[] newer = {4, 5, 6};
            server.putFile(path, new byte[]{7, 8, 9});
            server.writeDuringGet = slot;
            assertThrows(IOException.class, () -> WebDavSaveSync.INSTANCE.syncGame(
                    context, game, WebDavSaveSync.Mode.TWO_WAY, cfg));
            assertArrayEquals(newer, Files.readAllBytes(slot.toPath()));
            WebDavSaveSync.Summary retry = WebDavSaveSync.INSTANCE.syncGame(
                    context, game, WebDavSaveSync.Mode.TWO_WAY, cfg);
            assertEquals(1, retry.getConflicts());
            assertArrayEquals(newer, Files.readAllBytes(slot.toPath()));
        }
    }

    @Test
    public void partialAndStaleDownloadsCannotReplaceSavesOrAdvanceSyncState() throws Exception {
        WebDavConfig cfg = testConfig(true);
        File game = AppStorage.INSTANCE.saveDir(context, "Complete");
        File slot = new File(game, "slot.asd");
        byte[] original = {1, 2, 3};
        byte[] remote = {4, 5, 6, 7};
        writeBytes(slot, original);
        WebDavSaveSync.INSTANCE.syncGame(context, game, WebDavSaveSync.Mode.TWO_WAY, cfg);
        server.putFile("/dav/AliceHub/Saves/Complete/slot.asd", remote);

        org.junit.function.ThrowingRunnable sync = () ->
                WebDavSaveSync.INSTANCE.syncGame(context, game, WebDavSaveSync.Mode.TWO_WAY, cfg);
        server.getStatus = 206;
        assertThrows(WebDavHttpException.class, sync);
        server.getStatus = 204;
        assertThrows(WebDavHttpException.class, sync);
        server.getStatus = 200;
        server.getRange = "bytes 0-3/8";
        assertThrows(IOException.class, sync);
        server.getRange = null;
        server.getBody = new byte[]{4, 5};
        assertThrows(IOException.class, sync);
        server.getBody = null;
        server.getEtag = "\"another-version\"";
        assertThrows(IOException.class, sync);
        server.getEtag = null;

        assertArrayEquals(original, Files.readAllBytes(slot.toPath()));
        assertEquals(1, WebDavSaveSync.INSTANCE.syncGame(
                context, game, WebDavSaveSync.Mode.TWO_WAY, cfg).getPulled());
        assertArrayEquals(remote, Files.readAllBytes(slot.toPath()));
    }

    @Test
    public void remoteOnlyDownloadChecksKnownSizeAndRecoversOldShortRecords() throws Exception {
        WebDavConfig cfg = testConfig(true);
        File game = AppStorage.INSTANCE.saveDir(context, "RemoteOnly");
        File slot = new File(game, "slot.asd");
        String remote = "/dav/AliceHub/Saves/RemoteOnly/slot.asd";
        byte[] complete = {1, 2, 3};
        server.putFile(remote, complete);
        server.getBody = new byte[]{1};
        assertThrows(IOException.class, () -> WebDavSaveSync.INSTANCE.syncGame(
                context, game, WebDavSaveSync.Mode.TWO_WAY, cfg));
        assertFalse(slot.exists());

        // A server omitting the size leaves only the GET body to go on.
        server.omitSize = true;
        WebDavSaveSync.INSTANCE.syncGame(context, game, WebDavSaveSync.Mode.TWO_WAY, cfg);
        assertArrayEquals(new byte[]{1}, Files.readAllBytes(slot.toPath()));
        // The size is now known. The unchanged ETag must not hide the short local copy.
        server.omitSize = false;
        server.getBody = null;
        server.putFile("/dav/AliceHub/Saves/RemoteOnly/empty.asd", new byte[0]);
        assertEquals(2, WebDavSaveSync.INSTANCE.syncGame(
                context, game, WebDavSaveSync.Mode.TWO_WAY, cfg).getPulled());
        assertArrayEquals(complete, Files.readAllBytes(slot.toPath()));
        assertArrayEquals(new byte[0], Files.readAllBytes(new File(game, "empty.asd").toPath()));
    }

    @Test
    public void failedSyncStateWriteDoesNotReportSuccess() throws Exception {
        WebDavConfig cfg = testConfig(true);
        WebDavSaveSync.INSTANCE.saveConfig(context, cfg);
        File game = AppStorage.INSTANCE.saveDir(context, "State");
        writeBytes(new File(game, "slot.asd"), new byte[]{1, 2, 3});
        File blocker = new File(context.getFilesDir(), "webdav_sync_state");
        assertTrue(blocker.createNewFile());
        assertThrows(IOException.class, () -> WebDavSaveSync.INSTANCE.syncGame(
                context, game, WebDavSaveSync.Mode.TWO_WAY, cfg));
        assertEquals(0L, WebDavSaveSync.INSTANCE.loadConfig(context).getLastSyncTimeMs());
        assertTrue(blocker.delete());
        WebDavSaveSync.INSTANCE.syncGame(context, game, WebDavSaveSync.Mode.TWO_WAY, cfg);
        assertTrue(WebDavSaveSync.INSTANCE.loadConfig(context).getLastSyncTimeMs() > 0L);
    }

    @Test
    public void laterFailureDoesNotDuplicateAnEarlierConflictOnRetry() throws Exception {
        WebDavConfig cfg = testConfig(true);
        File game = AppStorage.INSTANCE.saveDir(context, "Partial");
        writeBytes(new File(game, "a.asd"), new byte[]{1});
        server.putFile("/dav/AliceHub/Saves/Partial/a.asd", new byte[]{2});
        server.putFile("/dav/AliceHub/Saves/Partial/b.asd", new byte[]{3});
        assertTrue(new File(game, "b.asd").mkdir());
        for (int i = 0; i < 2; i++) {
            assertThrows(IOException.class, () -> WebDavSaveSync.INSTANCE.syncGame(
                    context, game, WebDavSaveSync.Mode.TWO_WAY, cfg));
        }
        File[] copies = game.listFiles(f -> f.getName().contains(".conflict-"));
        assertEquals(1, copies.length);
        assertArrayEquals(new byte[]{2}, Files.readAllBytes(copies[0].toPath()));
    }

    @Test
    public void failedRemoteInstallPreservesExistingDirectoryAndCanRetry() throws Exception {
        WebDavConfig cfg = testConfig(true);
        byte[] remote = "from-remote".getBytes(StandardCharsets.UTF_8);
        server.putFile("/dav/AliceHub/Saves/Collision/slot.asd", remote);
        File game = AppStorage.INSTANCE.saveDir(context, "Collision");
        File directory = new File(game, "slot.asd");
        assertTrue(directory.mkdirs());

        assertThrows(IOException.class, () -> WebDavSaveSync.INSTANCE.syncGame(
                context, game, WebDavSaveSync.Mode.TWO_WAY, cfg));
        assertTrue(directory.isDirectory());
        assertEquals(1, game.listFiles().length);
        assertTrue(directory.delete());
        WebDavSaveSync.Summary retry = WebDavSaveSync.INSTANCE.syncGame(
                context, game, WebDavSaveSync.Mode.TWO_WAY, cfg);
        assertEquals(1, retry.getPulled());
        assertArrayEquals(remote, Files.readAllBytes(directory.toPath()));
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

    @Test
    public void selectedGamesFilterAndConditionalPut412AndAliasRedirect() throws Exception {
        File gameA = AppStorage.INSTANCE.saveDir(context, "GameA");
        File gameB = AppStorage.INSTANCE.saveDir(context, "GameB");
        writeBytes(new File(gameA, "slot.asd"), "a-v1".getBytes(StandardCharsets.UTF_8));
        writeBytes(new File(gameB, "slot.asd"), "b-v1".getBytes(StandardCharsets.UTF_8));

        // 1. Selected games filter: only GameA should sync
        WebDavConfig onlyA = new WebDavConfig(
                true, true, "http://127.0.0.1:" + server.getPort() + "/dav",
                "alice", "s3cr3t", "/AliceHub/Saves", 0L,
                false, Collections.singleton("GameA")
        );
        WebDavSaveSync.Summary filtered = WebDavSaveSync.INSTANCE.syncAll(context, WebDavSaveSync.Mode.TWO_WAY, onlyA);
        assertEquals(1, filtered.getPushed());
        assertTrue(server.hasFile("/dav/AliceHub/Saves/GameA/slot.asd"));
        assertFalse(server.hasFile("/dav/AliceHub/Saves/GameB/slot.asd"));

        // 2. Concurrent remote change causes HTTP 412 on conditional PUT -> preserves conflict copy, does NOT clobber remote
        byte[] otherDeviceV2 = "other-device-v2".getBytes(StandardCharsets.UTF_8);
        byte[] localV2 = "local-concurrent-v2".getBytes(StandardCharsets.UTF_8);
        writeBytes(new File(gameA, "slot.asd"), localV2);
        server.force412OnNextPut.set(true);
        server.concurrentPayloadOn412 = otherDeviceV2;
        WebDavSaveSync.Summary s412 = WebDavSaveSync.INSTANCE.syncGame(context, gameA, WebDavSaveSync.Mode.TWO_WAY, onlyA);
        assertEquals(0, s412.getPushed());
        assertEquals(1, s412.getConflicts());
        assertArrayEquals(otherDeviceV2, server.getFile("/dav/AliceHub/Saves/GameA/slot.asd"));
        boolean foundConflict = false;
        for (File f : gameA.listFiles()) {
            if (f.getName().contains(".conflict-")) {
                foundConflict = true;
                assertArrayEquals(otherDeviceV2, Files.readAllBytes(f.toPath()));
            }
        }
        assertTrue("Expected conflict copy after HTTP 412", foundConflict);

        // 3. Same-origin alias redirect (/alias -> /dav) still discovers children cleanly
        server.putFile("/dav/AliceHub/Saves/AliasGame/save.asd", "alias-save".getBytes(StandardCharsets.UTF_8));
        WebDavConfig aliasCfg = new WebDavConfig(
                true, true, "http://127.0.0.1:" + server.getPort() + "/alias",
                "alice", "s3cr3t", "/AliceHub/Saves", 0L,
                true, Collections.emptySet()
        );
        File aliasLocal = AppStorage.INSTANCE.saveDir(context, "AliasGame");
        WebDavSaveSync.Summary aliasRes = WebDavSaveSync.INSTANCE.syncGame(context, aliasLocal, WebDavSaveSync.Mode.TWO_WAY, aliasCfg);
        assertEquals(1, aliasRes.getPulled());
        assertArrayEquals("alias-save".getBytes(StandardCharsets.UTF_8),
                Files.readAllBytes(new File(aliasLocal, "save.asd").toPath()));

        // 4. CancelHandle blocks all local writes once cancelled
        WebDavCancelHandle handle = new WebDavCancelHandle();
        handle.cancel();
        AtomicBoolean writeRan = new AtomicBoolean(false);
        assertFalse(handle.runWriteIfActive$app_debug(() -> {
            writeRan.set(true);
            return kotlin.Unit.INSTANCE;
        }));
        assertFalse(writeRan.get());
    }

    private ActivityController<SaveSyncProtocolActivity> openProtocol(
            SaveSyncSettingsActivity list, SyncProtocol protocol) {
        ViewGroup picker = list.findViewById(R.id.sync_protocol_picker);
        // Protocol rows alternate with dividers.
        picker.getChildAt(2 * SyncProtocol.UI_ORDER.indexOf(protocol)).performClick();
        Intent launch = shadowOf(list).getNextStartedActivity();
        assertNotNull(launch);
        assertEquals(SaveSyncProtocolActivity.class.getName(), launch.getComponent().getClassName());
        assertEquals(0, launch.getFlags() & Intent.FLAG_ACTIVITY_NO_ANIMATION);
        assertSame(picker, list.findViewById(R.id.sync_protocol_picker));
        assertNull(list.findViewById(R.id.btn_webdav_save));

        ActivityController<SaveSyncProtocolActivity> detail =
                Robolectric.buildActivity(SaveSyncProtocolActivity.class, launch).create().start().resume();
        assertEquals(protocol.getDisplayName() + " · " + list.getString(R.string.settings_webdav_sync),
                detail.get().getTitle());
        assertNull(detail.get().findViewById(R.id.sync_protocol_picker));
        assertNotNull(detail.get().findViewById(R.id.btn_webdav_save));
        return detail;
    }

    @Test
    public void webDavSettingsDialogButtonsCenteredAndGameRowPresent() {
        SettingsActivity settings = Robolectric.buildActivity(SettingsActivity.class).create().start().resume().get();
        View row = settings.findViewById(R.id.row_settings_webdav);
        assertNotNull(row);
        row.performClick();
        ShadowLooper.idleMainLooper();

        Intent started = Shadows.shadowOf(settings).getNextStartedActivity();
        assertNotNull("Expected SaveSyncSettingsActivity to be launched", started);
        assertEquals(SaveSyncSettingsActivity.class.getName(), started.getComponent().getClassName());

        SaveSyncSettingsActivity list = Robolectric.buildActivity(SaveSyncSettingsActivity.class, started)
                .create().start().resume().get();
        ViewGroup picker = list.findViewById(R.id.sync_protocol_picker);
        assertNotNull("Expected Level 1 5-protocol picker", picker);
        assertNull("Expected Level 2 buttons hidden on Level 1", list.findViewById(R.id.btn_webdav_test));
        SaveSyncProtocolActivity syncActivity = openProtocol(list, SyncProtocol.WEBDAV).get();

        Button btnTest = syncActivity.findViewById(R.id.btn_webdav_test);
        Button btnSync = syncActivity.findViewById(R.id.btn_webdav_sync_now);
        Button btnSave = syncActivity.findViewById(R.id.btn_webdav_save);
        View gamesRow = syncActivity.findViewById(R.id.row_webdav_games);
        assertNotNull(btnTest);
        assertNotNull(btnSync);
        assertNotNull(btnSave);
        assertNotNull(gamesRow);
        assertEquals(Gravity.CENTER, btnTest.getGravity());
        assertEquals(Gravity.CENTER, btnSync.getGravity());
        assertTrue("Expected horizontal padding on Test button", btnTest.getPaddingLeft() > 0 && btnTest.getPaddingRight() > 0);
        assertTrue("Expected horizontal padding on Sync button", btnSync.getPaddingLeft() > 0 && btnSync.getPaddingRight() > 0);
        assertTrue("Expected vertical padding on Test button", btnTest.getPaddingTop() > 0 && btnTest.getPaddingBottom() > 0);

        // Back from Level 2 returns to Level 1 protocol picker
        syncActivity.onBackPressed();
        ShadowLooper.idleMainLooper();
        assertTrue(syncActivity.isFinishing());
        assertFalse(list.isFinishing());
        assertSame(picker, list.findViewById(R.id.sync_protocol_picker));
    }

    @Test
    public void protocolNavigationRejectsDoubleTapAndRestoresDetailAfterRecreation() {
        ActivityController<SaveSyncSettingsActivity> list =
                Robolectric.buildActivity(SaveSyncSettingsActivity.class).create().start().resume();
        ViewGroup picker = list.get().findViewById(R.id.sync_protocol_picker);
        for (SyncProtocol protocol : SyncProtocol.UI_ORDER) {
            ActivityController<SaveSyncProtocolActivity> detail = openProtocol(list.get(), protocol);
            picker.getChildAt(0).performClick();
            assertNull("A second tap must not stack another detail", shadowOf(list.get()).getNextStartedActivity());
            list.pause();
            if (protocol == SyncProtocol.FTP) {
                CharSequence title = detail.get().getTitle();
                detail.recreate();
                assertEquals(title, detail.get().getTitle());
                assertNotNull(detail.get().findViewById(R.id.btn_webdav_save));
            }
            assertTrue(detail.get().onOptionsItemSelected(new RoboMenuItem(android.R.id.home)));
            assertTrue(detail.get().isFinishing());
            detail.pause().stop().destroy();
            list.resume();
            assertSame(picker, list.get().findViewById(R.id.sync_protocol_picker));
        }
        list.pause().stop().destroy();
    }

    @Test
    public void savingAndClearingRefreshStatusWithoutReplacingPicker() {
        ActivityController<SaveSyncSettingsActivity> list =
                Robolectric.buildActivity(SaveSyncSettingsActivity.class).create().start().resume();
        ViewGroup picker = list.get().findViewById(R.id.sync_protocol_picker);
        WebDavSaveSync.INSTANCE.saveConfig(context, testConfig(true));
        ActivityController<SaveSyncProtocolActivity> detail = openProtocol(list.get(), SyncProtocol.WEBDAV);
        list.pause();
        detail.get().findViewById(R.id.btn_webdav_save).performClick();
        assertTrue(detail.get().isFinishing());
        detail.pause().stop().destroy();
        list.resume();

        ArrayList<View> badges = new ArrayList<>();
        picker.findViewsWithText(badges, list.get().getString(R.string.webdav_status_auto), View.FIND_VIEWS_WITH_TEXT);
        assertEquals(1, badges.size());
        assertEquals(View.VISIBLE, badges.get(0).getVisibility());
        detail = openProtocol(list.get(), SyncProtocol.WEBDAV);
        list.pause();
        detail.get().findViewById(R.id.btn_webdav_clear).performClick();
        assertTrue(detail.get().isFinishing());
        detail.pause().stop().destroy();
        list.resume();
        assertSame(picker, list.get().findViewById(R.id.sync_protocol_picker));
        assertEquals(View.GONE, badges.get(0).getVisibility());
        assertFalse(WebDavSaveSync.INSTANCE.loadConfigSummary(context).isConfigured());
        list.pause().stop().destroy();
    }

    @Test
    public void webDavPasswordStartsMaskedAndCanBeShownAndHidden() {
        SaveSyncSettingsActivity list = Robolectric.buildActivity(SaveSyncSettingsActivity.class)
                .create().start().resume().get();
        SaveSyncProtocolActivity syncActivity = openProtocol(list, SyncProtocol.WEBDAV).get();

        ArrayList<View> buttons = new ArrayList<>();
        syncActivity.getWindow().getDecorView().findViewsWithText(
                buttons, syncActivity.getString(R.string.webdav_show_password), View.FIND_VIEWS_WITH_TEXT);
        assertEquals(1, buttons.size());
        View toggle = buttons.get(0);
        EditText password = (EditText) ((ViewGroup) toggle.getParent()).getChildAt(0);
        password.setText("fixture-password");
        assertTrue(password.getTransformationMethod() instanceof PasswordTransformationMethod);
        toggle.performClick();
        assertFalse(password.getTransformationMethod() instanceof PasswordTransformationMethod);
        toggle.performClick();
        assertTrue(password.getTransformationMethod() instanceof PasswordTransformationMethod);
    }

    @Test
    public void multiProtocolConfigPersistenceAndProtocolPickerUi() {
        WebDavConfig smbCfg = new WebDavConfig(
                true, true, "smb://192.168.1.50/Saves/", "alice", "s3cr3t",
                "/AliceHub/Saves", 0L, true, Collections.emptySet(),
                SyncProtocol.SMB, "WORKGROUP", "", false
        );
        WebDavSaveSync.INSTANCE.saveConfig(context, smbCfg);
        WebDavConfig loadedSmb = WebDavSaveSync.INSTANCE.loadConfig(context);
        assertEquals(SyncProtocol.SMB, loadedSmb.getProtocol());
        assertEquals("smb://192.168.1.50/Saves", loadedSmb.getServerUrl());
        assertEquals("WORKGROUP", loadedSmb.getSmbDomain());

        String fakeKey = "-----BEGIN OPENSSH PRIVATE KEY-----\nTEST\n-----END OPENSSH PRIVATE KEY-----";
        WebDavConfig sftpCfg = new WebDavConfig(
                true, false, "sftp://192.168.1.50:22/home/alice", "alice", "passphrase",
                "/AliceHub/Saves", 0L, true, Collections.emptySet(),
                SyncProtocol.SFTP, "", fakeKey, false
        );
        WebDavSaveSync.INSTANCE.saveConfig(context, sftpCfg);
        WebDavConfig loadedSftp = WebDavSaveSync.INSTANCE.loadConfig(context);
        assertEquals(SyncProtocol.SFTP, loadedSftp.getProtocol());
        assertEquals(fakeKey, loadedSftp.getSshPrivateKey());
        // loadConfigSummary must not decrypt SSH private key on the UI thread.
        WebDavConfig summary = WebDavSaveSync.INSTANCE.loadConfigSummary(context);
        assertEquals(SyncProtocol.SFTP, summary.getProtocol());
        assertEquals("", summary.getSshPrivateKey());

        WebDavConfig ftpCfg = new WebDavConfig(
                true, true, "ftpes://nas.local:21", "alice", "pw",
                "/AliceHub/Saves", 0L, true, Collections.emptySet(),
                SyncProtocol.FTP, "", "", true
        );
        WebDavSaveSync.INSTANCE.saveConfig(context, ftpCfg);
        WebDavConfig loadedFtp = WebDavSaveSync.INSTANCE.loadConfig(context);
        assertEquals(SyncProtocol.FTP, loadedFtp.getProtocol());
        assertTrue(loadedFtp.getTlsInsecure());

        // Two-level SaveSyncSettingsActivity renders 5-protocol picker on Level 1 (no SMB hint text)
        SaveSyncSettingsActivity syncActivity = Robolectric.buildActivity(SaveSyncSettingsActivity.class)
                .create().start().resume().get();
        View picker = syncActivity.findViewById(R.id.sync_protocol_picker);
        assertNotNull("Expected 5-protocol picker container", picker);
        assertTrue(picker instanceof ViewGroup);
        assertEquals(9, ((ViewGroup) picker).getChildCount()); // 5 rows + 4 dividers
        ArrayList<View> hintMatches = new ArrayList<>();
        syncActivity.getWindow().getDecorView().findViewsWithText(hintMatches, "Not sure?", View.FIND_VIEWS_WITH_TEXT);
        assertTrue("SMB recommendation hint text should be removed", hintMatches.isEmpty());
        openProtocol(syncActivity, SyncProtocol.SMB);
    }

    @Test
    public void listAndResolveConflictsKeepLocalAndKeepCloud() throws Exception {
        WebDavConfig cfg = testConfig(true);
        File gameDir = AppStorage.INSTANCE.saveDir(context, "ConflictGame");
        File saveDataDir = new File(gameDir, "SaveData");
        assertTrue(saveDataDir.mkdirs());
        File rootFile = new File(gameDir, "GlobalSave.asd");
        File nestedFile = new File(saveDataDir, "LocalSave1.asd");
        writeBytes(rootFile, "global-v1".getBytes(StandardCharsets.UTF_8));
        writeBytes(nestedFile, "slot-v1".getBytes(StandardCharsets.UTF_8));

        // Initial push establishes clean baseline
        assertEquals(2, WebDavSaveSync.INSTANCE.syncGame(context, gameDir, WebDavSaveSync.Mode.TWO_WAY, cfg).getPushed());
        assertTrue(WebDavSaveSync.INSTANCE.listConflicts(context, gameDir, cfg).isEmpty());

        // Diverge both files locally and remotely
        byte[] globalLocal = "global-local-v2".getBytes(StandardCharsets.UTF_8);
        byte[] globalCloud = "global-cloud-v2".getBytes(StandardCharsets.UTF_8);
        byte[] slotLocal = "slot-local-v2".getBytes(StandardCharsets.UTF_8);
        byte[] slotCloud = "slot-cloud-v2".getBytes(StandardCharsets.UTF_8);
        writeBytes(rootFile, globalLocal);
        writeBytes(nestedFile, slotLocal);
        server.putFile("/dav/AliceHub/Saves/ConflictGame/GlobalSave.asd", globalCloud);
        server.putFile("/dav/AliceHub/Saves/ConflictGame/SaveData/LocalSave1.asd", slotCloud);

        WebDavSaveSync.Summary conflictSummary = WebDavSaveSync.INSTANCE.syncGame(
                context, gameDir, WebDavSaveSync.Mode.TWO_WAY, cfg);
        assertEquals(2, conflictSummary.getConflicts());

        List<WebDavSaveSync.ConflictEntry> conflicts = WebDavSaveSync.INSTANCE.listConflicts(context, gameDir, cfg);
        assertEquals(2, conflicts.size());
        assertEquals("GlobalSave.asd", conflicts.get(0).getRelativePath());
        assertNotNull(conflicts.get(0).getConflictFile());
        assertTrue(conflicts.get(0).getConflictFile().isFile());
        assertEquals("SaveData/LocalSave1.asd", conflicts.get(1).getRelativePath());
        assertNotNull(conflicts.get(1).getConflictFile());
        assertTrue(conflicts.get(1).getConflictFile().isFile());

        // 1. Keep Local for GlobalSave.asd -> overwrites cloud, deletes sidecar, clears record
        File globalSidecar = conflicts.get(0).getConflictFile();
        WebDavSaveSync.INSTANCE.resolveConflictKeepLocal(context, gameDir, "GlobalSave.asd", cfg);
        assertArrayEquals(globalLocal, server.getFile("/dav/AliceHub/Saves/ConflictGame/GlobalSave.asd"));
        assertArrayEquals(globalLocal, Files.readAllBytes(rootFile.toPath()));
        assertFalse("Sidecar must be deleted after Keep Local", globalSidecar.exists());
        List<WebDavSaveSync.ConflictEntry> remaining = WebDavSaveSync.INSTANCE.listConflicts(context, gameDir, cfg);
        assertEquals(1, remaining.size());
        assertEquals("SaveData/LocalSave1.asd", remaining.get(0).getRelativePath());

        // 2. Keep Cloud for SaveData/LocalSave1.asd -> backs up local first, replaces local with cloud, deletes sidecar
        File slotSidecar = remaining.get(0).getConflictFile();
        WebDavSaveSync.INSTANCE.resolveConflictKeepCloud(context, gameDir, "SaveData/LocalSave1.asd", cfg);
        assertArrayEquals(slotCloud, Files.readAllBytes(nestedFile.toPath()));
        assertFalse("Sidecar must be deleted after Keep Cloud", slotSidecar.exists());
        assertTrue(WebDavSaveSync.INSTANCE.listConflicts(context, gameDir, cfg).isEmpty());

        // Verify backup ZIP captured the overwritten local save
        File[] backups = AppStorage.INSTANCE.backupDir(context, "ConflictGame")
                .listFiles((dir, name) -> name.startsWith("SaveData_") && name.endsWith(".zip"));
        assertNotNull(backups);
        assertTrue("Expected auto-backup ZIP before Keep Cloud overwrite", backups.length >= 1);
        try (ZipFile zf = new ZipFile(backups[0])) {
            ZipEntry backedSlot = zf.getEntry("SaveData/SaveData/LocalSave1.asd");
            assertNotNull(backedSlot);
            byte[] backedBytes;
            try (java.io.InputStream in = zf.getInputStream(backedSlot)) {
                ByteArrayOutputStream baos = new ByteArrayOutputStream();
                byte[] buf = new byte[1024];
                int n;
                while ((n = in.read(buf)) >= 0) baos.write(buf, 0, n);
                backedBytes = baos.toByteArray();
            }
            assertArrayEquals(slotLocal, backedBytes);
        }

        // 3. Subsequent two-way sync fast-path skips cleanly (0 GETs, 0 PUTs, 0 conflicts)
        int getsBefore = server.getCount.get();
        int putsBefore = server.putCount.get();
        WebDavSaveSync.Summary after = WebDavSaveSync.INSTANCE.syncGame(
                context, gameDir, WebDavSaveSync.Mode.TWO_WAY, cfg);
        assertEquals(0, after.getPulled());
        assertEquals(0, after.getPushed());
        assertEquals(0, after.getConflicts());
        assertEquals(getsBefore, server.getCount.get());
        assertEquals(putsBefore, server.putCount.get());
    }

    @Test
    public void saveManagerActivityDisplaysAndResolvesWebDavConflicts() throws Exception {
        WebDavConfig cfg = testConfig(true);
        WebDavSaveSync.INSTANCE.saveConfig(context, cfg);

        File gameDir = AppStorage.INSTANCE.saveDir(context, "Rance10");
        assertTrue(gameDir.mkdirs() || gameDir.isDirectory());
        File slot1 = new File(gameDir, "GlobalSave.asd");
        File slot2 = new File(gameDir, "Collection.asd");
        writeBytes(slot1, "v1".getBytes(StandardCharsets.UTF_8));
        writeBytes(slot2, "col-v1".getBytes(StandardCharsets.UTF_8));
        assertEquals(2, WebDavSaveSync.INSTANCE.syncGame(context, gameDir, WebDavSaveSync.Mode.TWO_WAY, cfg).getPushed());

        byte[] localV2 = "ui-local-v2".getBytes(StandardCharsets.UTF_8);
        byte[] cloudV2 = "ui-cloud-v2".getBytes(StandardCharsets.UTF_8);
        byte[] colLocalV2 = "col-local-v2".getBytes(StandardCharsets.UTF_8);
        byte[] colCloudV2 = "col-cloud-v2".getBytes(StandardCharsets.UTF_8);
        writeBytes(slot1, localV2);
        writeBytes(slot2, colLocalV2);
        server.putFile("/dav/AliceHub/Saves/Rance10/GlobalSave.asd", cloudV2);
        server.putFile("/dav/AliceHub/Saves/Rance10/Collection.asd", colCloudV2);
        assertEquals(2, WebDavSaveSync.INSTANCE.syncGame(context, gameDir, WebDavSaveSync.Mode.TWO_WAY, cfg).getConflicts());
        assertEquals(2, WebDavSaveSync.INSTANCE.listConflicts(context, gameDir).size());

        Intent intent = new Intent(context, SaveManagerActivity.class)
                .putExtra(SaveManagerActivity.EXTRA_GAME_ID, GameCatalog.ID_RANCE10)
                .putExtra(SaveManagerActivity.EXTRA_DIR_NAME, "Rance10");
        ActivityController<SaveManagerActivity> controller =
                Robolectric.buildActivity(SaveManagerActivity.class, intent).create().start().resume();
        try {
            SaveManagerActivity activity = controller.get();
            View conflictBanner = activity.findViewById(R.id.btn_webdav_conflicts);
            awaitCondition(() -> conflictBanner.getVisibility() == View.VISIBLE && conflictBanner.isEnabled());

            // 1. With 2 conflicts, clicking banner opens list picker; select Collection.asd (index 0) -> Keep Cloud
            conflictBanner.performClick();
            shadowOf(Looper.getMainLooper()).idle();
            AlertDialog listDlg = ShadowAlertDialog.getLatestAlertDialog();
            assertNotNull("Expected conflict list dialog", listDlg);
            shadowOf(listDlg).clickOnItem(0);
            shadowOf(Looper.getMainLooper()).idle();

            AlertDialog resolveDlg1 = ShadowAlertDialog.getLatestAlertDialog();
            assertNotNull("Expected conflict resolution dialog for Collection.asd", resolveDlg1);
            Button keepCloudBtn = resolveDlg1.findViewById(R.id.btn_webdav_conflict_keep_cloud);
            assertNotNull(keepCloudBtn);
            keepCloudBtn.performClick();
            awaitCondition(() -> WebDavSaveSync.INSTANCE.listConflicts(context, gameDir).size() == 1
                    && conflictBanner.isEnabled());
            assertArrayEquals(colCloudV2, Files.readAllBytes(slot2.toPath()));

            // Dismiss result message dialog if shown
            AlertDialog resultDlg1 = ShadowAlertDialog.getLatestAlertDialog();
            if (resultDlg1 != null && resultDlg1.isShowing()) resultDlg1.dismiss();

            // 2. With 1 conflict left (GlobalSave.asd), clicking banner opens resolution dialog directly -> Keep Local
            conflictBanner.performClick();
            shadowOf(Looper.getMainLooper()).idle();
            AlertDialog resolveDlg2 = ShadowAlertDialog.getLatestAlertDialog();
            assertNotNull("Expected conflict resolution dialog for GlobalSave.asd", resolveDlg2);
            Button keepLocalBtn = resolveDlg2.findViewById(R.id.btn_webdav_conflict_keep_local);
            assertNotNull(keepLocalBtn);
            keepLocalBtn.performClick();

            awaitCondition(() -> WebDavSaveSync.INSTANCE.listConflicts(context, gameDir).isEmpty()
                    && conflictBanner.getVisibility() == View.GONE);
            assertArrayEquals(localV2, server.getFile("/dav/AliceHub/Saves/Rance10/GlobalSave.asd"));
            File[] sidecars = gameDir.listFiles(f -> f.getName().contains(".conflict-"));
            assertTrue(sidecars == null || sidecars.length == 0);
        } finally {
            controller.pause().stop().destroy();
        }
    }

    @Test
    public void chunkedBodyRejectsIntOverflowChunkSize() throws Exception {
        try (ServerSocket rawServer = new ServerSocket(0)) {
            Thread responder = new Thread(() -> {
                try (Socket sock = rawServer.accept()) {
                    BufferedInputStream in = new BufferedInputStream(sock.getInputStream());
                    while (true) {
                        String line = MiniWebDavServer.readLine(in);
                        if (line == null || line.isEmpty()) break;
                    }
                    BufferedOutputStream out = new BufferedOutputStream(sock.getOutputStream());
                    String resp = "HTTP/1.1 200 OK\r\n"
                            + "Transfer-Encoding: chunked\r\n"
                            + "Connection: close\r\n"
                            + "\r\n"
                            + "1\r\na\r\n"
                            + "7fffffff\r\n";
                    out.write(resp.getBytes(StandardCharsets.ISO_8859_1));
                    out.flush();
                } catch (Throwable ignored) {
                }
            });
            responder.setDaemon(true);
            responder.start();

            WebDavClient client = new WebDavClient(
                    "http://127.0.0.1:" + rawServer.getLocalPort(),
                    "alice", "s3cr3t", 5_000, 5_000);
            IOException err = assertThrows(IOException.class, () -> client.download("overflow.bin"));
            assertTrue("Expected size-limit error instead of int overflow, got: " + err.getMessage(),
                    err.getMessage() != null && err.getMessage().contains("Chunked response exceeds size limit"));
            responder.join(2_000);
        }
    }

    @Test
    public void digestAuthReauthenticatesAcrossSameOriginRedirectsAndMaxRedirectHops() throws Exception {
        final String realm = "AliceDigest";
        final String user = "alice";
        final String pass = "s3cr3t";
        final Map<String, String> redirects = new LinkedHashMap<>();
        redirects.put("/r0/file.bin", "/r1/file.bin");
        redirects.put("/r1/file.bin", "/r2/file.bin");
        redirects.put("/r2/file.bin", "/final/file.bin?v=1");
        final Map<String, Integer> redirectCodes = new LinkedHashMap<>();
        redirectCodes.put("/r0/file.bin", 307);
        redirectCodes.put("/r1/file.bin", 302);
        redirectCodes.put("/r2/file.bin", 301);
        final byte[] expectedPayload = "digest-after-3-redirects".getBytes(StandardCharsets.UTF_8);
        final List<String> seenInitialAuth = Collections.synchronizedList(new ArrayList<>());
        final List<String> authenticatedTargets = Collections.synchronizedList(new ArrayList<>());
        final AtomicBoolean stop = new AtomicBoolean(false);

        try (ServerSocket rawServer = new ServerSocket(0)) {
            Thread responder = new Thread(() -> {
                while (!stop.get()) {
                    try (Socket sock = rawServer.accept()) {
                        BufferedInputStream in = new BufferedInputStream(sock.getInputStream());
                        String reqLine = MiniWebDavServer.readLine(in);
                        if (reqLine == null) continue;
                        String[] parts = reqLine.split(" ");
                        String method = parts[0];
                        String target = parts[1];
                        Map<String, String> reqHeaders = new LinkedHashMap<>();
                        while (true) {
                            String line = MiniWebDavServer.readLine(in);
                            if (line == null || line.isEmpty()) break;
                            int colon = line.indexOf(':');
                            if (colon > 0) {
                                reqHeaders.put(line.substring(0, colon).trim().toLowerCase(Locale.ROOT),
                                        line.substring(colon + 1).trim());
                            }
                        }
                        String expectedNonce = "nonce-" + target.replace('/', '_');
                        String auth = reqHeaders.get("authorization");
                        boolean ok = false;
                        if (auth != null && auth.startsWith("Digest ")) {
                            Map<String, String> params = parseTestDigestParams(auth.substring(7));
                            String uriParam = params.get("uri");
                            String nonceParam = params.get("nonce");
                            String ncParam = params.get("nc");
                            String cnonceParam = params.get("cnonce");
                            String respParam = params.get("response");
                            if (user.equals(params.get("username"))
                                    && realm.equals(params.get("realm"))
                                    && expectedNonce.equals(nonceParam)
                                    && target.equals(uriParam)
                                    && ncParam != null && cnonceParam != null && respParam != null) {
                                String ha1 = md5Hex(user + ":" + realm + ":" + pass);
                                String ha2 = md5Hex(method + ":" + target);
                                String expectedResp = md5Hex(ha1 + ":" + expectedNonce + ":" + ncParam + ":" + cnonceParam + ":auth:" + ha2);
                                ok = expectedResp.equalsIgnoreCase(respParam);
                            }
                        } else {
                            seenInitialAuth.add(target + ":" + (auth != null && auth.startsWith("Basic ") ? "Basic" : String.valueOf(auth)));
                        }
                        BufferedOutputStream out = new BufferedOutputStream(sock.getOutputStream());
                        if (!ok) {
                            Map<String, String> h = new LinkedHashMap<>();
                            h.put("WWW-Authenticate", "Digest realm=\"" + realm + "\", qop=\"auth\", nonce=\"" + expectedNonce + "\"");
                            MiniWebDavServer.send(out, 401, "Unauthorized", h, new byte[0]);
                            continue;
                        }
                        authenticatedTargets.add(target);
                        if (redirects.containsKey(target)) {
                            Map<String, String> h = new LinkedHashMap<>();
                            h.put("Location", redirects.get(target));
                            MiniWebDavServer.send(out, redirectCodes.get(target), "Redirect", h, new byte[0]);
                        } else if ("/final/file.bin?v=1".equals(target)) {
                            MiniWebDavServer.send(out, 200, "OK", new LinkedHashMap<>(), expectedPayload);
                        } else {
                            MiniWebDavServer.send(out, 404, "Not Found", new LinkedHashMap<>(), new byte[0]);
                        }
                    } catch (Throwable ignored) {
                        if (stop.get()) break;
                    }
                }
            });
            responder.setDaemon(true);
            responder.start();

            WebDavClient client = new WebDavClient(
                    "http://127.0.0.1:" + rawServer.getLocalPort() + "/r0",
                    user, pass, 5_000, 5_000);
            byte[] got = client.download("file.bin");
            assertArrayEquals(expectedPayload, got);
            assertEquals(
                    Arrays.asList("/r0/file.bin", "/r1/file.bin", "/r2/file.bin", "/final/file.bin?v=1"),
                    authenticatedTargets);
            assertEquals(
                    Arrays.asList(
                            "/r0/file.bin:Basic",
                            "/r1/file.bin:Basic",
                            "/r2/file.bin:Basic",
                            "/final/file.bin?v=1:Basic"),
                    seenInitialAuth);
            stop.set(true);
        } finally {
            stop.set(true);
        }
    }

    private static String md5Hex(String s) throws Exception {
        byte[] digest = java.security.MessageDigest.getInstance("MD5")
                .digest(s.getBytes(StandardCharsets.UTF_8));
        StringBuilder sb = new StringBuilder(digest.length * 2);
        for (byte b : digest) sb.append(String.format(Locale.ROOT, "%02x", b & 0xFF));
        return sb.toString();
    }

    private static Map<String, String> parseTestDigestParams(String raw) {
        Map<String, String> out = new LinkedHashMap<>();
        int i = 0, n = raw.length();
        while (i < n) {
            while (i < n && (raw.charAt(i) == ',' || raw.charAt(i) == ' ')) i++;
            int ks = i;
            while (i < n && raw.charAt(i) != '=' && raw.charAt(i) != ',') i++;
            String k = raw.substring(ks, i).trim().toLowerCase(Locale.ROOT);
            if (i >= n || raw.charAt(i) != '=') { while (i < n && raw.charAt(i) != ',') i++; continue; }
            i++;
            while (i < n && raw.charAt(i) == ' ') i++;
            String v;
            if (i < n && raw.charAt(i) == '"') {
                i++;
                StringBuilder sb = new StringBuilder();
                while (i < n && raw.charAt(i) != '"') {
                    if (raw.charAt(i) == '\\' && i + 1 < n) i++;
                    sb.append(raw.charAt(i++));
                }
                if (i < n && raw.charAt(i) == '"') i++;
                v = sb.toString();
            } else {
                int vs = i;
                while (i < n && raw.charAt(i) != ',') i++;
                v = raw.substring(vs, i).trim();
            }
            if (!k.isEmpty()) out.put(k, v);
        }
        return out;
    }

    private static void awaitCondition(BooleanSupplier condition) {
        long deadline = System.nanoTime() + TimeUnit.SECONDS.toNanos(10);
        while (System.nanoTime() < deadline) {
            shadowOf(Looper.getMainLooper()).idle();
            if (condition.getAsBoolean()) return;
            try {
                Thread.sleep(15);
            } catch (InterruptedException e) {
                Thread.currentThread().interrupt();
                break;
            }
        }
        shadowOf(Looper.getMainLooper()).idle();
        assertTrue("Timed out waiting for condition", condition.getAsBoolean());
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
        final AtomicBoolean force412OnNextPut = new AtomicBoolean(false);
        volatile byte[] concurrentPayloadOn412 = null;
        volatile File writeDuringGet;
        volatile int getStatus = 200;
        volatile String getRange;
        volatile String getEtag;
        volatile byte[] getBody;
        volatile boolean omitSize;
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
            if (path.equals("/alias") || path.startsWith("/alias/")) {
                String canonical = "/dav" + path.substring("/alias".length());
                if (target.endsWith("/") && !canonical.endsWith("/")) canonical += "/";
                Map<String, String> h = new LinkedHashMap<>();
                h.put("Location", encodeHref(canonical, target.endsWith("/")));
                send(out, 307, "Temporary Redirect", h, new byte[0]);
                return;
            }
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
                    if (force412OnNextPut.compareAndSet(true, false)) {
                        if (concurrentPayloadOn412 != null) {
                            putFile(path, concurrentPayloadOn412);
                        }
                        send(out, 412, "Precondition Failed", new LinkedHashMap<>(), new byte[0]);
                        break;
                    }
                    String ifNoneMatch = headers.get("if-none-match");
                    String ifMatch = headers.get("if-match");
                    if ("*".equals(ifNoneMatch) && files.containsKey(path)) {
                        send(out, 412, "Precondition Failed", new LinkedHashMap<>(), new byte[0]);
                        break;
                    }
                    if (ifMatch != null && !ifMatch.equals(etags.get(path))) {
                        send(out, 412, "Precondition Failed", new LinkedHashMap<>(), new byte[0]);
                        break;
                    }
                    putCount.incrementAndGet();
                    putFile(path, body);
                    Map<String, String> h = new LinkedHashMap<>();
                    h.put("ETag", etags.get(path));
                    send(out, 201, "Created", h, new byte[0]);
                    break;
                }
                case "GET": {
                    getCount.incrementAndGet();
                    File pending = writeDuringGet;
                    if (pending != null) {
                        writeDuringGet = null;
                        Files.write(pending.toPath(), new byte[]{4, 5, 6});
                    }
                    byte[] data = files.get(path);
                    if (data == null) {
                        send(out, 404, "Not Found", new LinkedHashMap<>(), new byte[0]);
                    } else {
                        Map<String, String> h = new LinkedHashMap<>();
                        h.put("ETag", getEtag != null ? getEtag : etags.get(path));
                        if (getRange != null) h.put("Content-Range", getRange);
                        send(out, getStatus, "GET", h, getStatus == 204 ? new byte[0]
                                : (getBody != null ? getBody : data));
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
                                    .append("</D:href><D:propstat><D:prop><D:resourcetype/>");
                            if (!omitSize) {
                                sb.append("<D:getcontentlength>").append(entry.getValue().length).append("</D:getcontentlength>");
                            }
                            sb.append("<D:getetag>").append(etags.get(f)).append("</D:getetag>")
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
