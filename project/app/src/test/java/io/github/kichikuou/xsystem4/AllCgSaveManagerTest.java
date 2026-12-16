package io.github.kichikuou.xsystem4;

import android.content.Context;
import android.content.Intent;
import android.os.Looper;
import android.view.View;
import android.widget.TextView;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.ConscryptMode;
import org.robolectric.shadows.ShadowAlertDialog;

import android.app.AlertDialog;
import android.content.DialogInterface;
import android.widget.ListView;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.security.MessageDigest;
import java.util.Arrays;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicLong;
import java.util.function.BooleanSupplier;
import java.util.zip.ZipEntry;
import java.util.zip.ZipFile;
import java.util.zip.ZipOutputStream;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.junit.Assert.fail;
import static org.robolectric.Shadows.shadowOf;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
@ConscryptMode(ConscryptMode.Mode.OFF)
public class AllCgSaveManagerTest {
    private static final String VALID_SHA =
            "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
    private static final String VALID_SHA_2 =
            "fedcba9876543210fedcba9876543210fedcba9876543210fedcba9876543210";

    @Rule
    public final TemporaryFolder tmp = new TemporaryFolder();

    private Context context;

    @Before
    public void setUp() {
        context = RuntimeEnvironment.getApplication();
        AllCgSaveManager.INSTANCE.resetForTest();
        AppSettings.INSTANCE.setOnlineInstallEnabled(context, false);
        new File(context.getCacheDir(), AllCgSaveManager.MANIFEST_CACHE_FILE_NAME).delete();
    }

    @After
    public void tearDown() {
        AllCgSaveManager.INSTANCE.resetForTest();
        AppSettings.INSTANCE.setOnlineInstallEnabled(context, false);
    }

    private static String sha256Hex(byte[] bytes) throws Exception {
        byte[] digest = MessageDigest.getInstance("SHA-256").digest(bytes);
        StringBuilder sb = new StringBuilder(digest.length * 2);
        for (byte b : digest) {
            sb.append(String.format("%02x", b & 0xFF));
        }
        return sb.toString();
    }

    private static byte[] buildZipBytes(Map<String, byte[]> entries) throws IOException {
        ByteArrayOutputStream baos = new ByteArrayOutputStream();
        try (ZipOutputStream zos = new ZipOutputStream(baos, StandardCharsets.UTF_8)) {
            for (Map.Entry<String, byte[]> e : entries.entrySet()) {
                zos.putNextEntry(new ZipEntry(e.getKey()));
                if (!e.getKey().endsWith("/")) {
                    zos.write(e.getValue());
                }
                zos.closeEntry();
            }
        }
        return baos.toByteArray();
    }

    private static String sampleManifestJson(String gameId, String key, long size, String sha256) {
        return "{"
                + "\"version\":1,"
                + "\"updatedAt\":\"2026-12-16T09:19:33Z\","
                + "\"count\":2,"
                + "\"totalBytes\":" + (size + 1024L) + ","
                + "\"packs\":["
                + "{"
                + "\"gameId\":\"" + gameId + "\","
                + "\"engine\":\"system4\","
                + "\"key\":\"" + key + "\","
                + "\"size\":" + size + ","
                + "\"sha256\":\"" + sha256 + "\","
                + "\"fileCount\":3,"
                + "\"files\":[\"AFBGMMode.asd\",\"AFCGMode.asd\",\"Collection.asd\"],"
                + "\"source\":\"2DFan\""
                + "},"
                + "{"
                + "\"gameId\":\"escalayerreboot\","
                + "\"engine\":\"system4\","
                + "\"key\":\"escalayerreboot.zip\","
                + "\"size\":1024,"
                + "\"sha256\":\"" + VALID_SHA_2 + "\","
                + "\"fileCount\":2,"
                + "\"files\":[\"Esca.sav\",\"EscaUser.sav\"],"
                + "\"source\":\"2DFan\""
                + "}"
                + "]"
                + "}";
    }

    @Test
    public void canonicalSlugNormalization() {
        assertEquals("escalayerreboot", AllCgSaveManager.INSTANCE.canonicalSlug("escalayer_reboot"));
        assertEquals("escalayerreboot", AllCgSaveManager.INSTANCE.canonicalSlug(GameCatalog.ID_ESCALAYER_REBOOT));
        assertEquals("escalayerreboot", AllCgSaveManager.INSTANCE.canonicalSlug("  ESCALAYER_REBOOT "));
        assertEquals("dohnadohna", AllCgSaveManager.INSTANCE.canonicalSlug("dohnadohna"));
        assertEquals("dohnadohna", AllCgSaveManager.INSTANCE.canonicalSlug(" DohnaDohna "));
        assertNull(AllCgSaveManager.INSTANCE.canonicalSlug(""));
        assertNull(AllCgSaveManager.INSTANCE.canonicalSlug("   "));
        assertNull(AllCgSaveManager.INSTANCE.canonicalSlug(null));
    }

    @Test
    public void parseManifestValidAndLookup() throws Exception {
        String json = sampleManifestJson("dohnadohna", "dohnadohna.zip", 27864L, VALID_SHA);
        AllCgSaveManifest manifest = AllCgSaveManager.INSTANCE.parseManifest(json);
        assertEquals(1, manifest.getVersion());
        assertEquals("2026-12-16T09:19:33Z", manifest.getUpdatedAt());
        assertEquals(2, manifest.getPacks().size());

        AllCgSavePack dohna = manifest.findPack("dohnadohna");
        assertNotNull(dohna);
        assertEquals("dohnadohna.zip", dohna.getKey());
        assertEquals(27864L, dohna.getSize());
        assertEquals(3, dohna.getFileCount());
        assertEquals("2DFan", dohna.getSource());
        assertEquals(
                "https://alicehub.000.moe/allcgsaves/files/dohnadohna.zip",
                AllCgSaveManager.INSTANCE.packDownloadUrl(dohna)
        );

        AllCgSavePack esca = manifest.findPack(GameCatalog.ID_ESCALAYER_REBOOT);
        assertNotNull(esca);
        assertEquals("escalayerreboot", esca.getGameId());
        assertNotNull(manifest.findPack("ESCALAYER_REBOOT"));
        assertNull(manifest.findPack(GameCatalog.ID_RANCE10));
        assertNull(manifest.findPack(""));
    }

    @Test
    public void parseManifestRejectsMalformedAndUnsafeEntries() {
        List<String> invalidPayloads = Arrays.asList(
                "not json",
                "{\"version\": 1}",
                "{\"version\": 0, \"packs\": []}",
                sampleManifestJson("dohnadohna", "../dohnadohna.zip", 1024L, VALID_SHA),
                sampleManifestJson("dohnadohna", "sub/dohnadohna.zip", 1024L, VALID_SHA),
                sampleManifestJson("dohnadohna", "sub\\\\dohnadohna.zip", 1024L, VALID_SHA),
                sampleManifestJson("dohnadohna", ".hidden.zip", 1024L, VALID_SHA),
                sampleManifestJson("dohnadohna", "", 1024L, VALID_SHA),
                sampleManifestJson("dohnadohna", "dohnadohna.zip", 0L, VALID_SHA),
                sampleManifestJson("dohnadohna", "dohnadohna.zip", -5L, VALID_SHA),
                sampleManifestJson("dohnadohna", "dohnadohna.zip", AllCgSaveManager.MAX_PACK_BYTES + 1L, VALID_SHA),
                sampleManifestJson("dohnadohna", "dohnadohna.zip", 1024L, "not-a-sha256"),
                sampleManifestJson("dohnadohna", "dohnadohna.zip", 1024L, "0123456789abcdef"),
                sampleManifestJson("../bad", "dohnadohna.zip", 1024L, VALID_SHA),
                sampleManifestJson("", "dohnadohna.zip", 1024L, VALID_SHA)
        );
        for (String payload : invalidPayloads) {
            try {
                AllCgSaveManager.INSTANCE.parseManifest(payload);
                fail("Expected IOException for malformed manifest: " + payload);
            } catch (IOException expected) {
                // expected
            }
        }
    }

    @Test
    public void fetchManifestRespectsConsentGateAndCachesWithDiskFallback() throws Exception {
        AtomicInteger networkCalls = new AtomicInteger(0);
        AtomicBoolean shouldFailNetwork = new AtomicBoolean(false);
        String json = sampleManifestJson("dohnadohna", "dohnadohna.zip", 27864L, VALID_SHA);
        AllCgSaveManager.INSTANCE.setManifestFetcherOverride(url -> {
            networkCalls.incrementAndGet();
            if (shouldFailNetwork.get()) {
                return sneakyThrowIo("Simulated offline");
            }
            return json;
        });

        // Consent gate OFF -> zero network calls, throws IOException
        AppSettings.INSTANCE.setOnlineInstallEnabled(context, false);
        try {
            AllCgSaveManager.INSTANCE.fetchManifest(context);
            fail("Expected IOException when online install is disabled");
        } catch (IOException expected) {
            // expected
        }
        assertEquals(0, networkCalls.get());

        // Consent gate ON -> fetches once and caches in memory + disk
        AtomicLong now = new AtomicLong(1_000_000L);
        AllCgSaveManager.INSTANCE.setClockMs(now::get);
        AppSettings.INSTANCE.setOnlineInstallEnabled(context, true);

        AllCgSaveManifest first = AllCgSaveManager.INSTANCE.fetchManifest(context);
        assertEquals(1, networkCalls.get());
        assertNotNull(first.findPack("dohnadohna"));
        assertTrue(new File(context.getCacheDir(), AllCgSaveManager.MANIFEST_CACHE_FILE_NAME).isFile());

        // Within 5-minute TTL -> served from memory without network
        now.addAndGet(60_000L);
        AllCgSaveManifest second = AllCgSaveManager.INSTANCE.fetchManifest(context);
        assertEquals(1, networkCalls.get());
        assertEquals(first, second);

        // After TTL expires + transient network failure -> falls back to disk cache
        now.addAndGet(AllCgSaveManager.MANIFEST_TTL_MS + 1_000L);
        shouldFailNetwork.set(true);
        AllCgSaveManifest fallback = AllCgSaveManager.INSTANCE.fetchManifest(context);
        assertEquals(2, networkCalls.get());
        assertNotNull(fallback.findPack("escalayer_reboot"));
    }

    @Test
    public void downloadAndVerifyPackChecksSha256AndSize() throws Exception {
        Map<String, byte[]> files = new LinkedHashMap<>();
        files.put("AFCGMode.asd", "cg-data".getBytes(StandardCharsets.UTF_8));
        byte[] zipBytes = buildZipBytes(files);
        String goodSha = sha256Hex(zipBytes);
        AllCgSavePack goodPack = new AllCgSavePack(
                "dohnadohna",
                "system4",
                "dohnadohna.zip",
                zipBytes.length,
                goodSha,
                1,
                Collections.singletonList("AFCGMode.asd"),
                "2DFan"
        );

        // Valid download succeeds
        File goodDest = new File(tmp.getRoot(), "good.zip");
        AllCgSaveManager.INSTANCE.downloadAndVerifyPackWithStream(
                goodPack, goodDest, url -> new ByteArrayInputStream(zipBytes)
        );
        assertTrue(goodDest.isFile());
        assertEquals(zipBytes.length, goodDest.length());
        AllCgSaveManager.INSTANCE.verifyZipFile(goodDest, goodPack.getSize(), goodPack.getSha256());

        // SHA-256 mismatch fails and cleans up temp/dest
        AllCgSavePack badShaPack = new AllCgSavePack(
                "dohnadohna", "system4", "dohnadohna.zip", zipBytes.length,
                VALID_SHA, 1, Collections.singletonList("AFCGMode.asd"), "2DFan"
        );
        File badShaDest = new File(tmp.getRoot(), "bad_sha.zip");
        try {
            AllCgSaveManager.INSTANCE.downloadAndVerifyPackWithStream(
                    badShaPack, badShaDest, url -> new ByteArrayInputStream(zipBytes)
            );
            fail("Expected IOException on SHA-256 mismatch");
        } catch (IOException expected) {
            // expected
        }
        assertFalse(badShaDest.exists());
        File[] rootFiles = tmp.getRoot().listFiles();
        assertNotNull(rootFiles);
        for (File f : rootFiles) {
            assertFalse("Temp file leaked: " + f.getName(), f.getName().endsWith(".tmp"));
        }

        // Size mismatch (shorter stream) fails
        AllCgSavePack wrongSizePack = new AllCgSavePack(
                "dohnadohna", "system4", "dohnadohna.zip", zipBytes.length + 10L,
                goodSha, 1, Collections.singletonList("AFCGMode.asd"), "2DFan"
        );
        File badSizeDest = new File(tmp.getRoot(), "bad_size.zip");
        try {
            AllCgSaveManager.INSTANCE.downloadAndVerifyPackWithStream(
                    wrongSizePack, badSizeDest, url -> new ByteArrayInputStream(zipBytes)
            );
            fail("Expected IOException on short stream size mismatch");
        } catch (IOException expected) {
            // expected
        }
        assertFalse(badSizeDest.exists());

        // Size mismatch (longer stream) fails
        byte[] extraBytes = Arrays.copyOf(zipBytes, zipBytes.length + 2);
        extraBytes[zipBytes.length] = 1;
        extraBytes[zipBytes.length + 1] = 2;
        File badOverDest = new File(tmp.getRoot(), "bad_over.zip");
        try {
            AllCgSaveManager.INSTANCE.downloadAndVerifyPackWithStream(
                    goodPack, badOverDest, url -> new ByteArrayInputStream(extraBytes)
            );
            fail("Expected IOException on oversized stream");
        } catch (IOException expected) {
            // expected
        }
        assertFalse(badOverDest.exists());

        // verifyZipFile rejects wrong size and wrong SHA directly
        try {
            AllCgSaveManager.INSTANCE.verifyZipFile(goodDest, goodPack.getSize() + 1L, goodPack.getSha256());
            fail("Expected verifyZipFile to reject size mismatch");
        } catch (IOException expected) {
            // expected
        }
        try {
            AllCgSaveManager.INSTANCE.verifyZipFile(goodDest, goodPack.getSize(), VALID_SHA);
            fail("Expected verifyZipFile to reject SHA-256 mismatch");
        } catch (IOException expected) {
            // expected
        }
    }

    @Test
    public void extractVerifiedZipRejectsPathTraversalAndUnsafeEntries() throws Exception {
        List<String> unsafeCases = Arrays.asList(
                "../escape.asd",
                "sub/../../escape.asd",
                "/abs.asd",
                "\\winabs.asd",
                "sub\\nested.asd",
                ".hidden.asd",
                "sub/.hidden.asd"
        );
        for (int i = 0; i < unsafeCases.size(); i++) {
            String unsafeName = unsafeCases.get(i);
            File zipFile = new File(tmp.getRoot(), "unsafe_" + i + ".zip");
            Files.write(zipFile.toPath(), buildZipBytes(
                    Collections.singletonMap(unsafeName, "payload".getBytes(StandardCharsets.UTF_8))
            ));
            File staging = new File(tmp.getRoot(), "staging_unsafe_" + i);
            try {
                AllCgSaveManager.INSTANCE.extractVerifiedZipToStaging(zipFile, staging);
                fail("Expected IOException for unsafe entry: " + unsafeName);
            } catch (IOException expected) {
                // expected
            }
            File[] leftover = staging.listFiles();
            assertTrue(leftover == null || leftover.length == 0);
            assertFalse(new File(tmp.getRoot(), "escape.asd").exists());
        }

        // Empty zip rejected
        File emptyZip = new File(tmp.getRoot(), "empty.zip");
        Files.write(emptyZip.toPath(), buildZipBytes(Collections.emptyMap()));
        try {
            AllCgSaveManager.INSTANCE.extractVerifiedZipToStaging(emptyZip, new File(tmp.getRoot(), "staging_empty"));
            fail("Expected IOException for empty zip");
        } catch (IOException expected) {
            // expected
        }

        // Clean UTF-8 archive succeeds
        Map<String, byte[]> cleanEntries = new LinkedHashMap<>();
        cleanEntries.put("AFCGMode.asd", "cg".getBytes(StandardCharsets.UTF_8));
        cleanEntries.put("ｃｇモード.asd", "jp-cg".getBytes(StandardCharsets.UTF_8));
        File cleanZip = new File(tmp.getRoot(), "clean.zip");
        Files.write(cleanZip.toPath(), buildZipBytes(cleanEntries));
        File cleanStaging = new File(tmp.getRoot(), "staging_clean");
        List<String> extracted = AllCgSaveManager.INSTANCE.extractVerifiedZipToStaging(cleanZip, cleanStaging);
        assertEquals(Arrays.asList("AFCGMode.asd", "ｃｇモード.asd"), extracted);
        assertEquals("jp-cg", new String(
                Files.readAllBytes(new File(cleanStaging, "ｃｇモード.asd").toPath()),
                StandardCharsets.UTF_8
        ));
    }

    @Test
    public void mergeInstallPreservesUnrelatedSavesAndCreatesBackupZip() throws Exception {
        AppSettings.INSTANCE.setOnlineInstallEnabled(context, true);
        String dirName = "DohnaDohna_Test_" + System.nanoTime();
        File saveDir = AppStorage.INSTANCE.saveDir(context, dirName);
        assertTrue(saveDir.mkdirs());

        File existingSlot = new File(saveDir, "01.asd");
        File existingCg = new File(saveDir, "AFCGMode.asd");
        Files.write(existingSlot.toPath(), "user-story-progress-slot-01".getBytes(StandardCharsets.UTF_8));
        Files.write(existingCg.toPath(), "old-incomplete-cg".getBytes(StandardCharsets.UTF_8));

        Map<String, byte[]> packFiles = new LinkedHashMap<>();
        packFiles.put("AFCGMode.asd", "all-cg-unlocked-new".getBytes(StandardCharsets.UTF_8));
        packFiles.put("Collection.asd", "all-collection-unlocked".getBytes(StandardCharsets.UTF_8));
        byte[] zipBytes = buildZipBytes(packFiles);
        AllCgSavePack pack = new AllCgSavePack(
                "dohnadohna",
                "system4",
                "dohnadohna.zip",
                zipBytes.length,
                sha256Hex(zipBytes),
                2,
                Arrays.asList("AFCGMode.asd", "Collection.asd"),
                "2DFan"
        );
        AllCgSaveManager.INSTANCE.setPackStreamOpenerOverride(url -> new ByteArrayInputStream(zipBytes));

        SaveManagerActivity.Companion.AllCgImportResult result = SaveManagerActivity.importAllCgSaveOnIo(
                context, pack, saveDir, dirName
        );
        assertEquals(2, result.getInstalledCount());
        assertTrue(result.getBackedUp());

        // Unrelated user save preserved; matching file overwritten; new file added
        assertEquals("user-story-progress-slot-01", readText(existingSlot));
        assertEquals("all-cg-unlocked-new", readText(existingCg));
        assertEquals("all-collection-unlocked", readText(new File(saveDir, "Collection.asd")));

        // Verify backup ZIP was created with original saves before overwrite
        File backupDir = AppStorage.INSTANCE.backupDir(context, dirName);
        File[] allBackups = backupDir.listFiles((dir, name) -> name.endsWith(".zip"));
        assertNotNull(allBackups);
        assertEquals(1, allBackups.length);
        try (ZipFile zf = new ZipFile(allBackups[0])) {
            ZipEntry backedSlot = zf.getEntry("SaveData/01.asd");
            ZipEntry backedCg = zf.getEntry("SaveData/AFCGMode.asd");
            assertNotNull(backedSlot);
            assertNotNull(backedCg);
            assertEquals("user-story-progress-slot-01", readStreamText(zf.getInputStream(backedSlot)));
            assertEquals("old-incomplete-cg", readStreamText(zf.getInputStream(backedCg)));
        }

        // Verify no leftover temp files in saveDir or cacheDir
        for (File f : saveDir.listFiles()) {
            assertFalse("Leftover temp in saveDir: " + f.getName(), f.getName().startsWith(".allcg_"));
        }
        File[] cacheFiles = context.getCacheDir().listFiles();
        if (cacheFiles != null) {
            for (File f : cacheFiles) {
                assertFalse("Leftover temp in cacheDir: " + f.getName(), f.getName().startsWith(".allcg_"));
            }
        }
    }

    @Test
    public void saveManagerHidesAllCgCardAndSkipsNetworkWhenOnlineDisabled() {
        AtomicInteger networkCalls = new AtomicInteger(0);
        AllCgSaveManager.INSTANCE.setManifestFetcherOverride(url -> {
            networkCalls.incrementAndGet();
            return sampleManifestJson("dohnadohna", "dohnadohna.zip", 27864L, VALID_SHA);
        });
        AppSettings.INSTANCE.setOnlineInstallEnabled(context, false);

        File target = new File(context.getFilesDir(), "saves/DohnaDohna");
        target.mkdirs();
        Intent intent = new Intent(context, SaveManagerActivity.class)
                .putExtra(SaveManagerActivity.EXTRA_GAME_ID, GameCatalog.ID_DOHNA_DOHNA)
                .putExtra(SaveManagerActivity.EXTRA_DIR_NAME, target.getName());

        ActivityController<SaveManagerActivity> controller =
                Robolectric.buildActivity(SaveManagerActivity.class, intent).create().start().resume();
        try {
            SaveManagerActivity activity = controller.get();
            awaitCondition(() -> activity.findViewById(R.id.btn_switch_game).isEnabled());
            assertEquals(View.GONE, activity.findViewById(R.id.btn_online_all_cg_save).getVisibility());
            assertEquals(0, networkCalls.get());
        } finally {
            controller.pause().stop().destroy();
        }
    }

    @Test
    public void saveManagerShowsAllCgCardForEscalayerRebootWhenOnlineEnabled() {
        AllCgSaveManager.INSTANCE.setManifestFetcherOverride(
                url -> sampleManifestJson("dohnadohna", "dohnadohna.zip", 27864L, VALID_SHA)
        );
        AppSettings.INSTANCE.setOnlineInstallEnabled(context, true);

        File target = new File(context.getFilesDir(), "saves/EscalayerReboot");
        target.mkdirs();
        Intent intent = new Intent(context, SaveManagerActivity.class)
                .putExtra(SaveManagerActivity.EXTRA_GAME_ID, GameCatalog.ID_ESCALAYER_REBOOT)
                .putExtra(SaveManagerActivity.EXTRA_DIR_NAME, target.getName());

        ActivityController<SaveManagerActivity> controller =
                Robolectric.buildActivity(SaveManagerActivity.class, intent).create().start().resume();
        try {
            SaveManagerActivity activity = controller.get();
            View card = activity.findViewById(R.id.btn_online_all_cg_save);
            awaitCondition(() -> card.getVisibility() == View.VISIBLE);
            String subtitle = ((TextView) activity.findViewById(R.id.all_cg_save_subtitle)).getText().toString();
            assertTrue("Expected 2DFan in subtitle: " + subtitle, subtitle.contains("2DFan"));
            assertTrue("Expected file count in subtitle: " + subtitle, subtitle.contains("2"));
        } finally {
            controller.pause().stop().destroy();
        }
    }

    @Test
    public void saveManagerUnscopedClassifiesDirAndHidesCardForRance10() throws Exception {
        Map<String, byte[]> packFiles = new LinkedHashMap<>();
        packFiles.put("AFCGMode.asd", "new-cg".getBytes(StandardCharsets.UTF_8));
        byte[] zipBytes = buildZipBytes(packFiles);
        String sha = sha256Hex(zipBytes);
        AllCgSaveManager.INSTANCE.setManifestFetcherOverride(
                url -> sampleManifestJson("dohnadohna", "dohnadohna.zip", zipBytes.length, sha)
        );
        AllCgSaveManager.INSTANCE.setPackStreamOpenerOverride(url -> new ByteArrayInputStream(zipBytes));
        AppSettings.INSTANCE.setOnlineInstallEnabled(context, true);

        // Unscoped SaveManager (no EXTRA_GAME_ID) for DohnaDohna classifies directory and shows card
        File dohnaSaveDir = AppStorage.INSTANCE.saveDir(context, "DohnaDohna");
        dohnaSaveDir.mkdirs();
        File existingSlot = new File(dohnaSaveDir, "01.asd");
        Files.write(existingSlot.toPath(), "keep-me".getBytes(StandardCharsets.UTF_8));

        Intent unscopedIntent = new Intent(context, SaveManagerActivity.class)
                .putExtra(SaveManagerActivity.EXTRA_DIR_NAME, "DohnaDohna");
        ActivityController<SaveManagerActivity> controller =
                Robolectric.buildActivity(SaveManagerActivity.class, unscopedIntent).create().start().resume();
        try {
            SaveManagerActivity activity = controller.get();
            View card = activity.findViewById(R.id.btn_online_all_cg_save);
            awaitCondition(() -> card.getVisibility() == View.VISIBLE);

            // Tap card -> confirmation dialog appears -> confirm -> downloads, backs up, merges, refreshes list
            card.performClick();
            shadowOf(Looper.getMainLooper()).idle();
            AlertDialog confirmDialog = ShadowAlertDialog.getLatestAlertDialog();
            assertNotNull(confirmDialog);
            confirmDialog.getButton(DialogInterface.BUTTON_POSITIVE).performClick();

            File importedCg = new File(dohnaSaveDir, "AFCGMode.asd");
            awaitCondition(() -> importedCg.isFile() && activity.findViewById(R.id.btn_switch_game).isEnabled());
            assertEquals("keep-me", readText(existingSlot));
            assertEquals("new-cg", readText(importedCg));

            ListView listView = activity.findViewById(R.id.save_file_list);
            awaitCondition(() -> listView.getCount() - listView.getHeaderViewsCount() >= 2);
        } finally {
            controller.pause().stop().destroy();
        }

        // Rance 10 is intentionally not in manifest -> card stays GONE
        File r10Dir = AppStorage.INSTANCE.saveDir(context, "Rance10");
        r10Dir.mkdirs();
        Intent r10Intent = new Intent(context, SaveManagerActivity.class)
                .putExtra(SaveManagerActivity.EXTRA_GAME_ID, GameCatalog.ID_RANCE10)
                .putExtra(SaveManagerActivity.EXTRA_DIR_NAME, "Rance10");
        ActivityController<SaveManagerActivity> r10Controller =
                Robolectric.buildActivity(SaveManagerActivity.class, r10Intent).create().start().resume();
        try {
            SaveManagerActivity activity = r10Controller.get();
            awaitCondition(() -> activity.findViewById(R.id.btn_switch_game).isEnabled());
            shadowOf(Looper.getMainLooper()).idle();
            assertEquals(View.GONE, activity.findViewById(R.id.btn_online_all_cg_save).getVisibility());
        } finally {
            r10Controller.pause().stop().destroy();
        }
    }

    @Test
    public void rance10PackMirrorsFlatFilesIntoExistingSaveDataAndIgnoresSymlinkSaveData() throws Exception {
        AppSettings.INSTANCE.setOnlineInstallEnabled(context, true);

        Map<String, byte[]> packFiles = new LinkedHashMap<>();
        packFiles.put("GlobalSave.asd", "new-r10-global".getBytes(StandardCharsets.UTF_8));
        packFiles.put("Collection.asd", "new-r10-collection".getBytes(StandardCharsets.UTF_8));
        packFiles.put("AFCGMode.asd", "new-r10-cg".getBytes(StandardCharsets.UTF_8));
        byte[] zipBytes = buildZipBytes(packFiles);
        AllCgSavePack r10Pack = new AllCgSavePack(
                GameCatalog.ID_RANCE10,
                "system4",
                "rance10.zip",
                zipBytes.length,
                sha256Hex(zipBytes),
                3,
                Arrays.asList("GlobalSave.asd", "Collection.asd", "AFCGMode.asd"),
                "2DFan"
        );
        AllCgSaveManager.INSTANCE.setPackStreamOpenerOverride(url -> new ByteArrayInputStream(zipBytes));

        // 1. Existing real SaveData/ directory receives mirrored flat files while unrelated slots stay intact
        String dirWithNested = "Rance10_Nested_" + System.nanoTime();
        File saveDir1 = AppStorage.INSTANCE.saveDir(context, dirWithNested);
        File nestedDir = new File(saveDir1, "SaveData");
        assertTrue(nestedDir.mkdirs());
        Files.write(new File(saveDir1, "LocalSave01.asd").toPath(), "root-slot".getBytes(StandardCharsets.UTF_8));
        Files.write(new File(nestedDir, "GlobalSave.asd").toPath(), "stale-nested-global".getBytes(StandardCharsets.UTF_8));
        Files.write(new File(nestedDir, "Collection.asd").toPath(), "stale-nested-collection".getBytes(StandardCharsets.UTF_8));
        Files.write(new File(nestedDir, "LocalSave02.asd").toPath(), "nested-slot".getBytes(StandardCharsets.UTF_8));

        SaveManagerActivity.Companion.AllCgImportResult res1 =
                SaveManagerActivity.importAllCgSaveOnIo(context, r10Pack, saveDir1, dirWithNested);
        assertEquals(3, res1.getInstalledCount());
        assertTrue(res1.getBackedUp());
        assertEquals("new-r10-global", readText(new File(saveDir1, "GlobalSave.asd")));
        assertEquals("new-r10-collection", readText(new File(saveDir1, "Collection.asd")));
        assertEquals("new-r10-cg", readText(new File(saveDir1, "AFCGMode.asd")));
        assertEquals("new-r10-global", readText(new File(nestedDir, "GlobalSave.asd")));
        assertEquals("new-r10-collection", readText(new File(nestedDir, "Collection.asd")));
        assertEquals("new-r10-cg", readText(new File(nestedDir, "AFCGMode.asd")));
        assertEquals("root-slot", readText(new File(saveDir1, "LocalSave01.asd")));
        assertEquals("nested-slot", readText(new File(nestedDir, "LocalSave02.asd")));

        // 2. When SaveData/ does not exist, installing Rance 10 pack does NOT create SaveData/
        String dirFlat = "Rance10_Flat_" + System.nanoTime();
        File saveDir2 = AppStorage.INSTANCE.saveDir(context, dirFlat);
        assertTrue(saveDir2.mkdirs());
        SaveManagerActivity.Companion.AllCgImportResult res2 =
                SaveManagerActivity.importAllCgSaveOnIo(context, r10Pack, saveDir2, dirFlat);
        assertEquals(3, res2.getInstalledCount());
        assertEquals("new-r10-global", readText(new File(saveDir2, "GlobalSave.asd")));
        assertFalse(new File(saveDir2, "SaveData").exists());

        // 3. When SaveData is a symlink to outside, it must NOT be written through
        String dirSymlink = "Rance10_Symlink_" + System.nanoTime();
        File saveDir3 = AppStorage.INSTANCE.saveDir(context, dirSymlink);
        assertTrue(saveDir3.mkdirs());
        File outsideDir = tmp.newFolder("outside_savedata");
        File outsideSentinel = new File(outsideDir, "GlobalSave.asd");
        Files.write(outsideSentinel.toPath(), "outside-untouched".getBytes(StandardCharsets.UTF_8));
        Files.createSymbolicLink(new File(saveDir3, "SaveData").toPath(), outsideDir.toPath());

        SaveManagerActivity.Companion.AllCgImportResult res3 =
                SaveManagerActivity.importAllCgSaveOnIo(context, r10Pack, saveDir3, dirSymlink);
        assertEquals(3, res3.getInstalledCount());
        assertEquals("new-r10-global", readText(new File(saveDir3, "GlobalSave.asd")));
        assertEquals("outside-untouched", readText(outsideSentinel));
        assertFalse(new File(outsideDir, "AFCGMode.asd").exists());

        // 4. Non-Rance10 pack does NOT mirror into an existing SaveData/ directory
        AllCgSavePack dohnaPack = new AllCgSavePack(
                GameCatalog.ID_DOHNA_DOHNA,
                "system4",
                "dohnadohna.zip",
                zipBytes.length,
                sha256Hex(zipBytes),
                3,
                Arrays.asList("GlobalSave.asd", "Collection.asd", "AFCGMode.asd"),
                "2DFan"
        );
        String dirOther = "Dohna_Nested_" + System.nanoTime();
        File saveDir4 = AppStorage.INSTANCE.saveDir(context, dirOther);
        File nestedOther = new File(saveDir4, "SaveData");
        assertTrue(nestedOther.mkdirs());
        Files.write(new File(nestedOther, "GlobalSave.asd").toPath(), "other-nested".getBytes(StandardCharsets.UTF_8));
        SaveManagerActivity.importAllCgSaveOnIo(context, dohnaPack, saveDir4, dirOther);
        assertEquals("new-r10-global", readText(new File(saveDir4, "GlobalSave.asd")));
        assertEquals("other-nested", readText(new File(nestedOther, "GlobalSave.asd")));
        assertFalse(new File(nestedOther, "AFCGMode.asd").exists());
    }

    private static String readText(File file) throws IOException {
        return new String(Files.readAllBytes(file.toPath()), StandardCharsets.UTF_8);
    }

    private static String readStreamText(InputStream in) throws IOException {
        try (InputStream stream = in) {
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            byte[] buf = new byte[4096];
            int n;
            while ((n = stream.read(buf)) >= 0) {
                out.write(buf, 0, n);
            }
            return new String(out.toByteArray(), StandardCharsets.UTF_8);
        }
    }

    @SuppressWarnings("unchecked")
    private static <E extends Throwable, R> R sneakyThrow(Throwable t) throws E {
        throw (E) t;
    }

    private static String sneakyThrowIo(String msg) {
        return sneakyThrow(new IOException(msg));
    }

    private static void awaitCondition(BooleanSupplier condition) {
        long deadline = System.nanoTime() + TimeUnit.SECONDS.toNanos(5);
        while (System.nanoTime() < deadline) {
            shadowOf(Looper.getMainLooper()).idle();
            if (condition.getAsBoolean()) return;
            try {
                Thread.sleep(10);
            } catch (InterruptedException e) {
                Thread.currentThread().interrupt();
                break;
            }
        }
        shadowOf(Looper.getMainLooper()).idle();
        assertTrue("Timed out waiting for condition", condition.getAsBoolean());
    }
}
