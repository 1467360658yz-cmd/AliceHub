package io.github.kichikuou.xsystem4;

import android.app.Activity;
import android.os.Environment;
import android.os.Looper;

import org.junit.After;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.Shadows;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowEnvironment;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicInteger;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
public class LauncherStartupCacheTest {

    private Activity host;

    @Before
    public void setUp() {
        ShadowEnvironment.setExternalStorageState(Environment.MEDIA_MOUNTED);
        host = Robolectric.buildActivity(Activity.class).setup().get();
        host.getSharedPreferences("alicehub_settings", 0).edit().clear().commit();
        AppSettings.INSTANCE.completeOnboarding(host, false);
        AppSettings.INSTANCE.setUpdateCheckEnabled(host, false);
        GameList.Companion.clearStartupCache$app_debug(host);
    }

    @After
    public void tearDown() {
        if (host != null) {
            GameList.Companion.clearStartupCache$app_debug(host);
        }
    }

    private static File createGameDir(File root, String name, String iniContent, String... extraFiles) throws IOException {
        File dir = new File(root, name);
        assertTrue(dir.mkdirs() || dir.isDirectory());
        if (iniContent != null) {
            Files.write(new File(dir, "System40.ini").toPath(), iniContent.getBytes(StandardCharsets.UTF_8));
        }
        for (String extra : extraFiles) {
            assertTrue(new File(dir, extra).createNewFile());
        }
        return dir;
    }

    private static void waitForCacheFile(Activity activity) throws InterruptedException {
        File cacheFile = new File(activity.getFilesDir(), ".gamelist_cache_v1.json");
        long deadline = System.currentTimeMillis() + 5_000L;
        while (!cacheFile.isFile() && System.currentTimeMillis() < deadline) {
            Thread.sleep(20L);
        }
        assertTrue("Expected startup cache file to be persisted", cacheFile.isFile());
    }

    @Test
    public void asyncColdStartHydratesFromCacheImmediatelyAndReconcilesDiskChanges() throws Exception {
        File gamesRoot = AppStorage.INSTANCE.gameRoots(host).get(0);
        assertTrue(gamesRoot.mkdirs() || gamesRoot.isDirectory());

        File rance03Dir = createGameDir(gamesRoot, "Rance03", "GameName = \"兰斯03\"\n", "Rance03.ain");
        createGameDir(gamesRoot, "Kichikuou", null, "KichikuRanceSA.ALD");

        // Warm the persistent cache via a synchronous scan.
        GameList warm = new GameList(host);
        assertEquals(2, warm.getSize());
        waitForCacheFile(host);
        warm.close();

        // Simulate a cold start using async initialization: cached items must be available
        // synchronously BEFORE syncFromDiskAsync runs.
        GameList cold = new GameList(host, true);
        assertFalse(cold.getHasCompletedInitialDiskScan$app_debug());
        assertEquals(2, cold.getSize());
        for (int i = 0; i < cold.getSize(); i++) {
            Item item = cold.get(i);
            assertNotNull("Expected cached classified ID", item.getCachedClassifiedId$app_debug());
            assertNotNull("Expected cached engine", item.getCachedEngine$app_debug());
            assertTrue("Expected cached mod info resolved", item.getCachedModInfoResolved$app_debug());
        }

        // Now mutate disk externally: delete Rance03 and add Evenicle, then trigger background sync.
        deleteRecursively(rance03Dir);
        createGameDir(gamesRoot, "Evenicle", "GameName = \"夏娃年代记\"\n", "Evenicle.ain");

        CountDownLatch changedLatch = new CountDownLatch(1);
        AtomicInteger callbackCount = new AtomicInteger(0);
        cold.syncFromDiskAsync(() -> {
            callbackCount.incrementAndGet();
            changedLatch.countDown();
            return kotlin.Unit.INSTANCE;
        });

        long deadline = System.currentTimeMillis() + 5_000L;
        while (!cold.getHasCompletedInitialDiskScan$app_debug() && System.currentTimeMillis() < deadline) {
            Shadows.shadowOf(Looper.getMainLooper()).idle();
            Thread.sleep(20L);
        }
        Shadows.shadowOf(Looper.getMainLooper()).idle();

        assertTrue("Background sync should have completed", cold.getHasCompletedInitialDiskScan$app_debug());
        assertTrue("Disk change callback should fire", changedLatch.await(1, TimeUnit.SECONDS));
        assertEquals(1, callbackCount.get());
        assertEquals(2, cold.getSize());
        boolean hasEvenicle = false;
        boolean hasKichikuou = false;
        for (int i = 0; i < cold.getSize(); i++) {
            String cid = GameCatalog.INSTANCE.classifyItem(cold.get(i));
            if (GameCatalog.ID_EVENICLE.equals(cid)) hasEvenicle = true;
            if (GameCatalog.ID_KICHIKUOU.equals(cid)) hasKichikuou = true;
        }
        assertTrue("Reconciled list should include newly added Evenicle", hasEvenicle);
        assertTrue("Reconciled list should keep Kichikuou", hasKichikuou);
        cold.close();
    }

    @Test
    public void startupCacheDiscardsOnLocaleMismatchAndClear() throws Exception {
        File gamesRoot = AppStorage.INSTANCE.gameRoots(host).get(0);
        assertTrue(gamesRoot.mkdirs() || gamesRoot.isDirectory());
        createGameDir(gamesRoot, "Rance10", "GameName = \"兰斯10\"\n", "Rance10.ain");

        AppSettings.INSTANCE.setLanguageMode(host, AppSettings.LANG_ZH);
        GameList warm = new GameList(host);
        assertEquals(1, warm.getSize());
        waitForCacheFile(host);
        warm.close();

        // Changing language invalidates the startup cache on cold start.
        AppSettings.INSTANCE.setLanguageMode(host, AppSettings.LANG_EN);
        GameList afterLocaleSwitch = new GameList(host, true);
        assertEquals(0, afterLocaleSwitch.getSize());
        afterLocaleSwitch.close();

        // Switching back to zh can read it again until cleared.
        AppSettings.INSTANCE.setLanguageMode(host, AppSettings.LANG_ZH);
        GameList matched = new GameList(host, true);
        assertEquals(1, matched.getSize());
        matched.close();

        GameList.Companion.clearStartupCache$app_debug(host);
        GameList cleared = new GameList(host, true);
        assertEquals(0, cleared.getSize());
        cleared.close();
    }

    @Test
    public void builtInGameSkipsExeIconExtractionAndCachesEngine() throws Exception {
        File root = new File(host.getFilesDir(), "builtin_icon_skip_test");
        File gameDir = createGameDir(root, "Rance10", "GameName = \"兰斯10\"\n", "Rance10.ain", "Rance10.exe");
        Files.write(new File(gameDir, "Rance10.exe").toPath(), "MZ_FAKE_EXE".getBytes(StandardCharsets.US_ASCII));

        Item item = Item.Companion.fromDirectory(gameDir, new File(root, ".xsystem4"), host);
        assertNull("Built-in games must skip .exe icon extraction", item.getIcon());
        assertFalse("Built-in games must not write .xsystem4.ico", new File(gameDir, ".xsystem4.ico").exists());
        assertEquals(GameEngine.SYSTEM4, item.getCachedEngine$app_debug());
        assertEquals(GameCatalog.ID_RANCE10, item.getCachedClassifiedId$app_debug());

        // Cached engine must be served without hitting disk again.
        GameDescriptor desc = GameCatalog.INSTANCE.descriptorFor(host, GameCatalog.ID_RANCE10, null);
        deleteRecursively(gameDir);
        assertEquals(GameEngine.SYSTEM4, GameCatalog.resolveEngine(desc, item));
    }

    @Test
    public void customGameCreatesNegativeIconCacheForIconlessExe() throws Exception {
        File root = new File(host.getFilesDir(), "custom_noicon_test");
        File customDir = createGameDir(root, "MyCustomGame", "GameName = \"Custom\"\n", "MyCustom.ain", "MyCustom.exe");
        Files.write(new File(customDir, "MyCustom.exe").toPath(), "NOT_A_VALID_PE".getBytes(StandardCharsets.US_ASCII));

        File icon = LinkedGameStorage.findOrExtractIconReadOnly(host, customDir);
        assertNull(icon);

        String hash = LinkedGameStorage.INSTANCE.shortPathHash$app_debug(LinkedGameStorage.normalizePath(customDir));
        File noIconMarker = new File(new File(host.getCacheDir(), "linked_icons"), hash + ".noicon");
        assertTrue("Expected negative icon cache marker for iconless custom exe", noIconMarker.isFile());
    }

    @Test
    public void dirSignatureTracksSelectedBootEntryChanges() throws Exception {
        File root = new File(host.getFilesDir(), "boot_sig_test");
        File dir = createGameDir(root, "Sengoku", "GameName = \"战国兰斯\"\n", "SengokuRance.ain");

        GameList.DirSignature sigDefault = GameList.Companion.computeDirSignature$app_debug(dir, null, "", null);
        GameList.DirSignature sigCustom = GameList.Companion.computeDirSignature$app_debug(dir, null, "DaiSengoku.ini", null);
        assertNotEquals("Selected boot entry change must invalidate DirSignature", sigDefault, sigCustom);
    }

    @Test
    public void cachedErrorItemRevalidatesWhenSubfolderScriptIsRestored() throws Exception {
        File gamesRoot = AppStorage.INSTANCE.gameRoots(host).get(0);
        assertTrue(gamesRoot.mkdirs() || gamesRoot.isDirectory());

        File dir = createGameDir(gamesRoot, "NestedScriptGame", "CodeName = \"Data/NestedGame.ain\"\n");
        File dataDir = new File(dir, "Data");
        assertTrue(dataDir.mkdirs());
        long origTopMtime = dir.lastModified();

        GameList warm = new GameList(host);
        assertEquals(1, warm.getSize());
        assertNotNull("Missing nested script must produce a cached error item", warm.get(0).getError());
        waitForCacheFile(host);
        warm.close();

        // Restore script inside existing subfolder without modifying INI or top-level dir mtime.
        assertTrue(new File(dataDir, "NestedGame.ain").createNewFile());
        dir.setLastModified(origTopMtime);

        GameList cold = new GameList(host, true);
        assertEquals(1, cold.getSize());
        assertNotNull(cold.get(0).getError());

        CountDownLatch changed = new CountDownLatch(1);
        cold.syncFromDiskAsync(() -> {
            changed.countDown();
            return kotlin.Unit.INSTANCE;
        });

        long deadline = System.currentTimeMillis() + 5_000L;
        while (!cold.getHasCompletedInitialDiskScan$app_debug() && System.currentTimeMillis() < deadline) {
            Shadows.shadowOf(Looper.getMainLooper()).idle();
            Thread.sleep(20L);
        }
        Shadows.shadowOf(Looper.getMainLooper()).idle();

        assertTrue("Revalidated error item should notify UI", changed.await(1, TimeUnit.SECONDS));
        assertNull("Restored nested script must clear cached error", cold.get(0).getError());
        assertEquals("NestedGame", cold.get(0).getName());
        cold.close();
    }

    @Test
    public void hashCommentedSaveDataDsrMatchesLaunchSaveDirectory() throws Exception {
        File root = new File(host.getFilesDir(), "hash_comment_dsr_test");
        File dir = createGameDir(
                root,
                "SengokuHash",
                "GameName = \"战国兰斯\"\nSaveFolder = \"SaveDataDSR\" # separate mod saves\n",
                "SengokuRance.ain");

        Item item = Item.Companion.fromDirectory(dir, new File(root, ".xsystem4"), host);
        File launchTarget = System4BootEntry.resolveLaunchTarget(host, dir);
        File launchSaveDir = Item.Companion.resolveSaveDirForTarget(host, dir, launchTarget);

        assertNotNull(item.getSavedir());
        assertTrue("Expected __SaveDataDSR suffix", item.getSavedir().getName().endsWith(Item.DAISENGOKU_SAVE_DIR_SUFFIX));
        assertEquals("Item savedir must match launch savedir for hash-commented SaveFolder", launchSaveDir, item.getSavedir());
    }

    @Test
    public void dualIniHaruStillInfersModFromSystem40Ini() throws Exception {
        File root = new File(host.getFilesDir(), "dual_ini_mod_test");
        File dir = createGameDir(
                root,
                "HaruDual",
                "GameName = \"兰斯10 日不落 v2.0\"\nSaveFolder = \"ModSaveData\"\n",
                "haru_c.ain");
        Files.write(
                new File(dir, "AliceStart2.ini").toPath(),
                "GameName = \"HaruCN\"\nCodeName = \"haru_c.ain\"\n".getBytes(StandardCharsets.UTF_8));

        Item item = Item.Companion.fromDirectory(dir, new File(root, ".xsystem4"), host);
        assertEquals(Boolean.TRUE, item.getCachedHasMod$app_debug());
        assertNotNull("Mod metadata should still be inferred from System40.ini when launch selects AliceStart2.ini",
                item.getCachedModInfo$app_debug());
    }

    @Test
    public void inPlaceCustomIconOverwriteFiresSyncChangeCallback() throws Exception {
        File gamesRoot = AppStorage.INSTANCE.gameRoots(host).get(0);
        assertTrue(gamesRoot.mkdirs() || gamesRoot.isDirectory());

        File dir = createGameDir(gamesRoot, "CustomIconGame", "GameName = \"CustomIcon\"\n", "CustomIcon.ain");
        File ico = new File(dir, "custom.ico");
        Files.write(ico.toPath(), new byte[]{0, 0, 1, 0, 1, 0});
        ico.setLastModified(1_000_000L);

        GameList warm = new GameList(host);
        assertEquals(1, warm.getSize());
        String fpBefore = warm.get(0).iconFingerprint$app_debug();
        waitForCacheFile(host);
        warm.close();

        // Overwrite custom .ico in place with different content/length.
        Files.write(ico.toPath(), new byte[]{0, 0, 1, 0, 1, 0, 9, 9, 9, 9});
        ico.setLastModified(1_002_000L);

        GameList cold = new GameList(host, true);
        CountDownLatch changed = new CountDownLatch(1);
        cold.syncFromDiskAsync(() -> {
            changed.countDown();
            return kotlin.Unit.INSTANCE;
        });

        long deadline = System.currentTimeMillis() + 5_000L;
        while (!cold.getHasCompletedInitialDiskScan$app_debug() && System.currentTimeMillis() < deadline) {
            Shadows.shadowOf(Looper.getMainLooper()).idle();
            Thread.sleep(20L);
        }
        Shadows.shadowOf(Looper.getMainLooper()).idle();

        assertTrue("In-place .ico overwrite must trigger sync callback", changed.await(1, TimeUnit.SECONDS));
        assertNotEquals(fpBefore, cold.get(0).iconFingerprint$app_debug());
        cold.close();
    }

    private static void deleteRecursively(File f) {
        if (f == null || !f.exists()) return;
        File[] children = f.listFiles();
        if (children != null) {
            for (File c : children) {
                deleteRecursively(c);
            }
        }
        f.delete();
    }
}
