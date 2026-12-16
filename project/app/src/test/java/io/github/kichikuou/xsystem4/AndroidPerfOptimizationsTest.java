package io.github.kichikuou.xsystem4;

import android.app.Activity;
import android.content.Context;
import android.content.res.Configuration;
import android.os.Environment;
import android.os.Looper;
import android.widget.EditText;
import android.widget.ListAdapter;
import android.widget.ListView;

import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.Shadows;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.ConscryptMode;
import org.robolectric.shadows.ShadowEnvironment;

import java.io.File;
import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import java.util.concurrent.Callable;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.Future;
import java.util.concurrent.TimeUnit;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
@ConscryptMode(ConscryptMode.Mode.OFF)
public class AndroidPerfOptimizationsTest {
    @Rule
    public final TemporaryFolder tmp = new TemporaryFolder();

    private static void writeBytes(File file, byte[] data) throws Exception {
        File parent = file.getParentFile();
        if (parent != null && !parent.exists()) {
            assertTrue(parent.mkdirs());
        }
        try (FileOutputStream out = new FileOutputStream(file)) {
            out.write(data);
        }
    }

    private static void writeUtf8(File file, String content) throws Exception {
        writeBytes(file, content.getBytes(StandardCharsets.UTF_8));
    }

    @Test
    public void repairSjisAsGbkMojibakeEquivalenceAndThreadSafety() throws Exception {
        String[][] cases = new String[][]{
                {"", ""},
                {"Rance10.ain", "Rance10.ain"},
                {"Data/AliceStart.ini", "Data/AliceStart.ini"},
                {"愴崙儔儞僗GA.ald", "戦国ランスGA.ald"},
                {"movie/僗僞僢僼.alm", "movie/スタッフ.alm"},
                {"儔儞僗丒僋僄僗僩CG.afa", "ランス・クエストCG.afa"},
                {"dat/戦闘EF.acx", "dat/戦闘EF.acx"},
                {"战国兰斯中文版/测试游戏.ain", "战国兰斯中文版/测试游戏.ain"},
                {"媽媽.ain", "媽媽.ain"},
                {"對戰.ini", "對戰.ini"}
        };

        for (String[] tc : cases) {
            assertEquals("Mismatch for input: " + tc[0], tc[1],
                    ArchiveExtractor.INSTANCE.repairSjisAsGbkMojibake(tc[0]));
        }

        // Concurrent verification across 8 threads using ThreadLocal CharsetEncoders & cache
        ExecutorService pool = Executors.newFixedThreadPool(8);
        try {
            List<Callable<Void>> tasks = new ArrayList<>();
            for (int t = 0; t < 8; t++) {
                final int threadIdx = t;
                tasks.add(() -> {
                    for (int iter = 0; iter < 150; iter++) {
                        String[] tc = cases[(iter + threadIdx) % cases.length];
                        String actual = ArchiveExtractor.INSTANCE.repairSjisAsGbkMojibake(tc[0]);
                        assertEquals("Concurrent mismatch for: " + tc[0], tc[1], actual);
                    }
                    return null;
                });
            }
            for (Future<Void> f : pool.invokeAll(tasks)) {
                f.get(10, TimeUnit.SECONDS);
            }
        } finally {
            pool.shutdownNow();
        }
    }

    @Test
    public void customPaletteActiveTokensCachesAndInvalidatesOnColorPaletteAndDarkModeChange() {
        Context base = RuntimeEnvironment.getApplication();
        Configuration lightCfg = new Configuration(base.getResources().getConfiguration());
        lightCfg.uiMode = (lightCfg.uiMode & ~Configuration.UI_MODE_NIGHT_MASK) | Configuration.UI_MODE_NIGHT_NO;
        Context lightCtx = base.createConfigurationContext(lightCfg);

        Configuration darkCfg = new Configuration(base.getResources().getConfiguration());
        darkCfg.uiMode = (darkCfg.uiMode & ~Configuration.UI_MODE_NIGHT_MASK) | Configuration.UI_MODE_NIGHT_YES;
        Context darkCtx = base.createConfigurationContext(darkCfg);

        try {
            AppSettings.INSTANCE.setColorPalette(base, AppSettings.PALETTE_INDIGO);
            assertNull(CustomPalette.activeTokens(lightCtx));

            AppSettings.INSTANCE.setColorPalette(base, AppSettings.PALETTE_CUSTOM);
            AppSettings.INSTANCE.setCustomPaletteColor(base, 0xFF00897B);

            CustomPalette.Tokens firstLight = CustomPalette.activeTokens(lightCtx);
            CustomPalette.Tokens secondLight = CustomPalette.activeTokens(lightCtx);
            assertNotNull(firstLight);
            assertSame("Expected cached CustomPalette.Tokens instance on repeat lookup", firstLight, secondLight);
            assertEquals(CustomPalette.derive(0xFF00897B, false), firstLight);

            // Dark mode context must immediately yield dark tokens without stale light hit.
            CustomPalette.Tokens darkTokens = CustomPalette.activeTokens(darkCtx);
            assertNotNull(darkTokens);
            assertNotSame(firstLight, darkTokens);
            assertEquals(CustomPalette.derive(0xFF00897B, true), darkTokens);
            assertSame("Expected dark cache hit", darkTokens, CustomPalette.activeTokens(darkCtx));

            // Changing custom color must invalidate cache immediately.
            AppSettings.INSTANCE.setCustomPaletteColor(base, 0xFFD84315);
            CustomPalette.Tokens updatedLight = CustomPalette.activeTokens(lightCtx);
            assertNotNull(updatedLight);
            assertNotSame(firstLight, updatedLight);
            assertEquals(CustomPalette.derive(0xFFD84315, false), updatedLight);

            // Switching away from custom palette returns null immediately.
            AppSettings.INSTANCE.setColorPalette(base, AppSettings.PALETTE_OCEAN);
            assertNull(CustomPalette.activeTokens(lightCtx));
        } finally {
            AppSettings.INSTANCE.setColorPalette(base, AppSettings.INSTANCE.defaultColorPalette());
            CustomPalette.invalidateCache();
        }
    }

    @Test
    public void filesDifferHandlesEmptySmallAndMultiChunk64KbComparisons() throws Exception {
        File emptyA = tmp.newFile("emptyA.bin");
        File emptyB = tmp.newFile("emptyB.bin");
        assertFalse(GameModifierBridge.INSTANCE.filesDiffer$app_debug(emptyA, emptyB));

        // Differing length fast-path
        File shortA = tmp.newFile("shortA.bin");
        File shortB = tmp.newFile("shortB.bin");
        writeBytes(shortA, new byte[]{1, 2, 3});
        writeBytes(shortB, new byte[]{1, 2, 3, 4});
        assertTrue(GameModifierBridge.INSTANCE.filesDiffer$app_debug(shortA, shortB));

        // Multi-chunk (> 130 KB, spanning > 2 x 64 KB buffers)
        int size = 140_000;
        byte[] payload = new byte[size];
        for (int i = 0; i < size; i++) {
            payload[i] = (byte) ((i * 31 + 7) & 0xFF);
        }
        File bigA = tmp.newFile("bigA.bin");
        File bigB = tmp.newFile("bigB.bin");
        writeBytes(bigA, payload);
        writeBytes(bigB, payload);
        assertFalse("Identical multi-chunk files must not differ",
                GameModifierBridge.INSTANCE.filesDiffer$app_debug(bigA, bigB));

        // Differ at byte 0
        byte[] diffStart = payload.clone();
        diffStart[0] ^= 0x01;
        writeBytes(bigB, diffStart);
        assertTrue(GameModifierBridge.INSTANCE.filesDiffer$app_debug(bigA, bigB));

        // Differ exactly at 64 KB chunk boundary
        byte[] diffBoundary = payload.clone();
        diffBoundary[65536] ^= 0x80;
        writeBytes(bigB, diffBoundary);
        assertTrue(GameModifierBridge.INSTANCE.filesDiffer$app_debug(bigA, bigB));

        // Differ at very last byte
        byte[] diffEnd = payload.clone();
        diffEnd[size - 1] ^= 0x40;
        writeBytes(bigB, diffEnd);
        assertTrue(GameModifierBridge.INSTANCE.filesDiffer$app_debug(bigA, bigB));
    }

    @Test
    public void system4BootEntryCachesSinglePassRejectsOversizedIniAndInvalidatesOnChange() throws Exception {
        File dir = tmp.newFolder("BootCacheTestDir");
        System4BootEntry.invalidateCache(dir);
        assertNull(System4BootEntry.getCachedEntries(dir));

        writeUtf8(new File(dir, "System40.ini"), "GameName = \"Test\"\nCodeName = \"Base.ain\"\n");
        writeUtf8(new File(dir, "Alt.ini"), "GameName = \"Alt\"\nCodeName = \"Alt.ain\"\n");
        writeUtf8(new File(dir, "Base.ain"), "x");
        writeUtf8(new File(dir, "Alt.ain"), "y");
        // Oversized INI (> 256 KB) must be ignored cleanly by bounded reader.
        byte[] oversized = new byte[260 * 1024];
        Arrays.fill(oversized, (byte) ' ');
        byte[] header = "CodeName = \"Big.ain\"\n".getBytes(StandardCharsets.UTF_8);
        System.arraycopy(header, 0, oversized, 0, header.length);
        writeBytes(new File(dir, "Oversized.ini"), oversized);
        writeUtf8(new File(dir, "Big.ain"), "z");

        List<String> first = System4BootEntry.listEntries(dir);
        assertEquals(Arrays.asList("Alt.ini", "System40.ini", "Big.ain"), first);
        assertEquals(first, System4BootEntry.getCachedEntries(dir));
        // Second call hits directory-signature cache and returns equal list.
        assertSame(first, System4BootEntry.listEntries(dir));

        // Deleting Alt.ini invalidates signature automatically without manual invalidateCache.
        assertTrue(new File(dir, "Alt.ini").delete());
        List<String> afterDelete = System4BootEntry.listEntries(dir);
        assertEquals(Arrays.asList("System40.ini", "Alt.ain", "Big.ain"), afterDelete);

        System4BootEntry.invalidateCache(dir);
        assertNull(System4BootEntry.getCachedEntries(dir));
    }

    @Test
    public void gameCatalogClassificationAndHoistedRegexAliasesPreserveEquivalence() {
        // System 4, System 3.5, and Legacy System 1-3 classification via single-pass ClassifyFileNamesContext
        assertEquals(GameCatalog.ID_RANCE10,
                GameCatalog.INSTANCE.classifyGameRootFiles(Arrays.asList("AliceStart.ini", "Rance10.ain")));
        assertEquals(GameCatalog.ID_SENGOKU_RANCE,
                GameCatalog.INSTANCE.classifyGameRootFiles(Arrays.asList("System40.ini", "SengokuRance.ain")));
        assertEquals(GameCatalog.ID_KICHIKUOU,
                GameCatalog.INSTANCE.classifyGameRootFiles(Arrays.asList("System39.ini", "KichikuRanceSA.ALD")));
        assertEquals(GameCatalog.ID_RANCE5D,
                GameCatalog.INSTANCE.classifyGameRootFiles(Arrays.asList("System39.ini", "R5D_SA.ALD")));
        assertEquals(GameCatalog.ID_NINGYO,
                GameCatalog.INSTANCE.classifyGameRootFiles(
                        Arrays.asList("ADISK.DAT", "ACG.DAT", "system3.ini"),
                        Collections.emptyList(),
                        name -> name.equalsIgnoreCase("system3.ini")
                                ? "game=ningyo\n".getBytes(StandardCharsets.UTF_8)
                                : null
                ));

        // Hoisted regex alias checks across search queries
        assertTrue(GameCatalog.INSTANCE.isRance04Alias("Rance 4"));
        assertFalse(GameCatalog.INSTANCE.isRance04Alias("Rance 4.1"));
        assertTrue(GameCatalog.INSTANCE.isRance41Alias("Rance 4.1"));
        assertTrue(GameCatalog.INSTANCE.isRance42Alias("Rance 4.2"));
        assertTrue(GameCatalog.INSTANCE.isRance5dAlias("Rance 5D"));
        assertTrue(GameCatalog.INSTANCE.isRance06Alias("r6汉硬"));
        assertTrue(GameCatalog.INSTANCE.isTsumamiguiAlias("tsumamigui"));
        assertFalse(GameCatalog.INSTANCE.isTsumamiguiAlias("tsumamigui 2"));
        assertTrue(GameCatalog.INSTANCE.isTsumamigui2Alias("tsumamigui 2"));
        assertTrue(GameCatalog.INSTANCE.isToushin2Alias("Toushin Toshi II"));
        assertFalse(GameCatalog.INSTANCE.isToushin1Alias("Toushin Toshi 2"));
        assertTrue(GameCatalog.INSTANCE.isAyumiAlias("ayumi"));
        assertTrue(GameCatalog.INSTANCE.isDalkAlias("dalk"));
        assertTrue(GameCatalog.INSTANCE.isManana1Alias("manana vol.1"));
        assertTrue(GameCatalog.INSTANCE.isManana5Alias("まなな5"));
        assertTrue(GameCatalog.INSTANCE.isGirlsAlias("girls"));
        assertTrue(GameCatalog.INSTANCE.isDebutAlias("debut"));
        assertTrue(GameCatalog.INSTANCE.isMeganeAlias("megane"));
        assertTrue(GameCatalog.INSTANCE.isRance1ClassicAlias("Rance I"));
        assertTrue(GameCatalog.INSTANCE.isRance2ClassicAlias("Rance II"));
        assertTrue(GameCatalog.INSTANCE.isRance3ClassicAlias("Rance III"));
        assertTrue(GameCatalog.INSTANCE.isFukeiAlias("fukei"));
        assertTrue(GameCatalog.INSTANCE.isBunkasaiAlias("bunkasai"));
        assertTrue(GameCatalog.INSTANCE.isNingyoAlias("ningyo"));
    }

    @Test
    public void saveScreenLoaderReusesSavedGameListSnapshotAndDirectTarget() throws Exception {
        ShadowEnvironment.setExternalStorageState(Environment.MEDIA_MOUNTED);
        try (ActivityController<Activity> controller = Robolectric.buildActivity(Activity.class).create()) {
            Activity activity = controller.get();
            File extRoot = activity.getExternalFilesDir(null);
            File storageRoot = (extRoot != null && Environment.MEDIA_MOUNTED.equals(Environment.getExternalStorageState(extRoot)))
                    ? extRoot
                    : new File(activity.getFilesDir(), "games");
            File r10Dir = new File(storageRoot, "Rance10SnapTest");
            try {
                writeUtf8(new File(r10Dir, "AliceStart.ini"), "GameName = \"Rance 10\"\nCodeName = \"Rance10.ain\"\n");
                writeUtf8(new File(r10Dir, "Rance10.ain"), "x");

                // Populate LauncherActivity.savedGameList so SaveScreenLoader can reuse its snapshot.
                GameList seeded = LauncherActivity.Companion.obtainGameList(activity, true);
                assertNotNull(LauncherActivity.Companion.peekSavedGameListSnapshot$app_debug(activity));
                assertTrue(seeded.getSize() > 0);

                SaveTarget direct = SaveScreenLoaderKt.resolveDirectSaveTarget(
                        activity, GameCatalog.ID_RANCE10, "Rance10SnapTest", true
                );
                assertNotNull(direct);
                assertEquals("Rance10SnapTest", direct.getDirName());
                assertEquals(r10Dir.getPath(), direct.getExternalGameDir().getPath());

                SaveTargets targets = SaveScreenLoaderKt.discoverSaveTargets(
                        activity, GameCatalog.ID_RANCE10, "Rance10SnapTest", true
                );
                assertEquals("Rance10SnapTest", targets.getSelected().getDirName());
            } finally {
                deleteRecursively(r10Dir);
                deleteRecursively(AppStorage.INSTANCE.saveDir(activity, "Rance10SnapTest"));
            }
        }
    }

    @Test
    public void launcherSearchDebouncesTypingAndClearsImmediately() {
        ShadowEnvironment.setExternalStorageState(Environment.MEDIA_MOUNTED);
        Activity seed = Robolectric.buildActivity(Activity.class).setup().get();
        seed.getSharedPreferences("alicehub_settings", 0).edit().clear().commit();
        AppSettings.INSTANCE.completeOnboarding(seed, false);
        AppSettings.INSTANCE.setUpdateCheckEnabled(seed, false);

        try (ActivityController<LauncherActivity> controller =
                     Robolectric.buildActivity(LauncherActivity.class).setup()) {
            LauncherActivity launcher = controller.get();
            ListView listView = launcher.findViewById(R.id.list);
            ListAdapter adapter = listView.getAdapter();
            int initialCount = adapter.getCount();
            assertTrue(initialCount >= 170);

            EditText searchInput = launcher.findViewById(R.id.search_input);
            // Rapid typing before debounce window expires does not filter synchronously yet.
            searchInput.setText("rance");
            assertEquals(initialCount, adapter.getCount());

            // Typing again within the window supersedes the earlier timer.
            searchInput.setText("rance10");
            Shadows.shadowOf(Looper.getMainLooper()).idleFor(150, TimeUnit.MILLISECONDS);
            assertEquals(1, adapter.getCount());
            assertEquals(GameCatalog.ID_RANCE10,
                    ((GameSelectEntry) adapter.getItem(0)).getDescriptor().getId());

            // Clearing the query applies immediately without waiting for debounce.
            searchInput.setText("");
            assertEquals(initialCount, adapter.getCount());
        }
    }

    @Test
    public void rance10ClonePreviewAndLinkedStoragePrelistedChildren() throws Exception {
        File src = tmp.newFolder("Rance10Vanilla");
        writeUtf8(new File(src, "Rance10.ain"), "1234567890");
        writeUtf8(new File(src, "AliceStart.ini"), "GameName = \"Rance 10\"\n");

        Rance10InstanceManager.ClonePreview preview =
                Rance10InstanceManager.INSTANCE.computeClonePreview(src, false, true);
        assertFalse(preview.getCanRestoreCleanVanilla());
        assertEquals(new File(src, "Rance10.ain").length() + new File(src, "AliceStart.ini").length(),
                preview.getTotalBytes());

        // Verify GameCatalog.getRunningGameState returns false cleanly when no :game process runs.
        Context ctx = RuntimeEnvironment.getApplication();
        GameCatalog.RunningGameState state = GameCatalog.INSTANCE.getRunningGameState(ctx);
        assertFalse(state.getRunning());
        assertNull(state.getRoot());
    }

    @Test
    public void system4BootEntryNestedCodeNameUpdatesReflectImmediately() throws Exception {
        File dir = tmp.newFolder("NestedCodeNameBootGame");
        File dataDir = new File(dir, "Data");
        File patchDir = new File(dataDir, "Patch");
        assertTrue(patchDir.mkdirs());
        writeUtf8(new File(dir, "System40.ini"), "GameName = \"Nested\"\nCodeName = \"Main.ain\"\n");
        writeUtf8(new File(dir, "Main.ain"), "main");
        writeUtf8(new File(dir, "Alt.ini"), "GameName = \"Alt\"\nCodeName = \"Data/Patch/Alternate.ain\"\n");
        long topDataMtime = dataDir.lastModified();

        System4BootEntry.invalidateCache(dir);

        // Before adding Data/Patch/Alternate.ain, only System40.ini resolves (no multi-entry picker).
        assertEquals(Collections.emptyList(), System4BootEntry.listEntries(dir));
        assertNull("Directory with nested CodeName path must bypass entriesCache",
                System4BootEntry.getCachedEntries(dir));

        // Add nested script while preserving top-level Data/ mtime so top-level signature is unchanged.
        File nestedScript = new File(patchDir, "Alternate.ain");
        writeUtf8(nestedScript, "alt");
        dataDir.setLastModified(topDataMtime);

        List<String> afterAdd = System4BootEntry.listEntries(dir);
        assertEquals(Arrays.asList("Alt.ini", "System40.ini"), afterAdd);

        // Remove nested script while preserving top-level Data/ mtime.
        assertTrue(nestedScript.delete());
        dataDir.setLastModified(topDataMtime);

        assertEquals(Collections.emptyList(), System4BootEntry.listEntries(dir));
    }

    @Test
    public void resolveDirectSaveTargetPreservesLinkedInstallAfterProcessDeath() throws Exception {
        ShadowEnvironment.setExternalStorageState(Environment.MEDIA_MOUNTED);
        Context app = RuntimeEnvironment.getApplication();
        LinkedGameStorage.clearAllForTest(app);

        File tfCard = tmp.newFolder("tf_linked_restore");
        File linkedRance10 = new File(tfCard, "Rance10");
        assertTrue(linkedRance10.mkdirs());
        writeUtf8(new File(linkedRance10, "AliceStart.ini"), "GameName = \"Rance10\"\nCodeName = \"Rance10.ain\"\n");
        writeUtf8(new File(linkedRance10, "Rance10.ain"), "ain");

        LinkApplyResult linkRes = LinkedGameStorage.linkDirectory(app, linkedRance10);
        assertNull(linkRes.getError());

        String linkedSaveName = LinkedGameStorage.resolveSaveDirBaseName(app, linkedRance10);
        File linkedSaveDir = AppStorage.INSTANCE.saveDir(app, linkedSaveName);
        assertTrue(linkedSaveDir.mkdirs());

        try {
            Activity activity = Robolectric.buildActivity(Activity.class).create().get();
            // Simulate process death: no savedGameList snapshot for this fresh test filesDir.
            assertNull(LauncherActivity.Companion.peekSavedGameListSnapshot$app_debug(activity));

            SaveTarget direct = SaveScreenLoaderKt.resolveDirectSaveTarget(
                    activity, GameCatalog.ID_RANCE10, linkedSaveName, false
            );
            // Must NOT return an orphan target with externalGameDir == null.
            if (direct != null) {
                assertNotNull(direct.getExternalGameDir());
                assertEquals(linkedRance10.getCanonicalFile(), direct.getExternalGameDir().getCanonicalFile());
            }

            // Full SaveManagerActivity fallback flow resolves the linked install with externalGameDir intact.
            SaveTarget selected = direct != null
                    ? direct
                    : SaveScreenLoaderKt.discoverSaveTargets(
                            activity, GameCatalog.ID_RANCE10, linkedSaveName, false
                    ).getSelected();
            assertEquals(linkedSaveName, selected.getDirName());
            assertNotNull(selected.getExternalGameDir());
            assertEquals(linkedRance10.getCanonicalFile(), selected.getExternalGameDir().getCanonicalFile());
        } finally {
            LinkedGameStorage.clearAllForTest(app);
            deleteRecursively(linkedSaveDir);
        }
    }

    @Test
    public void resolveDirectSaveTargetPreservesSengokuRanceGameDirAcrossInactiveBootFolders() throws Exception {
        ShadowEnvironment.setExternalStorageState(Environment.MEDIA_MOUNTED);
        Context app = RuntimeEnvironment.getApplication();
        LinkedGameStorage.clearAllForTest(app);

        File managedRoot = AppStorage.INSTANCE.gameRoots(app).get(0);
        File srDir = new File(managedRoot, "SengokuRanceBootTest");
        assertTrue(srDir.mkdirs());
        writeUtf8(new File(srDir, "System40.ini"),
                "GameName = \"戦国ランス\"\nCodeName = \"SengokuRance.ain\"\nSaveFolder = \"SaveData\"\n");
        writeUtf8(new File(srDir, "SengokuRance.ain"), "vanilla");
        writeUtf8(new File(srDir, "DaiSengoku.ini"),
                "GameName = \"大战国ランス\"\nCodeName = \"DaiSengoku.ain\"\nSaveFolder = \"SaveDataDSR\"\n");
        writeUtf8(new File(srDir, "DaiSengoku.ain"), "dsr");

        String vanillaSaveName = srDir.getName();
        String dsrSaveName = srDir.getName() + Item.DAISENGOKU_SAVE_DIR_SUFFIX;
        File vanillaSaveDir = AppStorage.INSTANCE.saveDir(app, vanillaSaveName);
        File dsrSaveDir = AppStorage.INSTANCE.saveDir(app, dsrSaveName);
        assertTrue(vanillaSaveDir.mkdirs());
        assertTrue(dsrSaveDir.mkdirs());

        try {
            Activity activity = Robolectric.buildActivity(Activity.class).create().get();
            assertNull(LauncherActivity.Companion.peekSavedGameListSnapshot$app_debug(activity));

            // Direction 1 (cold / no snapshot): vanilla active in hub, restore inactive DaiSengoku folder.
            System4BootEntry.setSelectedEntry(app, srDir, "System40.ini");
            SaveTarget coldDsr = SaveScreenLoaderKt.resolveDirectSaveTarget(
                    activity, GameCatalog.ID_SENGOKU_RANCE, dsrSaveName, false
            );
            assertNotNull(coldDsr);
            assertEquals(dsrSaveName, coldDsr.getDirName());
            assertNotNull("Inactive DaiSengoku save folder must preserve gameDir", coldDsr.getExternalGameDir());
            assertEquals(srDir.getCanonicalFile(), coldDsr.getExternalGameDir().getCanonicalFile());

            // Direction 2 (cold / no snapshot): DaiSengoku active in hub, restore inactive vanilla folder.
            System4BootEntry.setSelectedEntry(app, srDir, "DaiSengoku.ini");
            SaveTarget coldVanilla = SaveScreenLoaderKt.resolveDirectSaveTarget(
                    activity, GameCatalog.ID_SENGOKU_RANCE, vanillaSaveName, false
            );
            assertNotNull(coldVanilla);
            assertEquals(vanillaSaveName, coldVanilla.getDirName());
            assertNotNull("Inactive vanilla save folder must preserve gameDir", coldVanilla.getExternalGameDir());
            assertEquals(srDir.getCanonicalFile(), coldVanilla.getExternalGameDir().getCanonicalFile());

            // Warm snapshot path: verify both directions preserve gameDir when savedGameList is populated.
            System4BootEntry.setSelectedEntry(app, srDir, "System40.ini");
            GameList gl = LauncherActivity.Companion.obtainGameList(activity, true, false);
            assertNotNull(LauncherActivity.Companion.peekSavedGameListSnapshot$app_debug(activity));
            SaveTarget warmDsr = SaveScreenLoaderKt.resolveDirectSaveTarget(
                    activity, GameCatalog.ID_SENGOKU_RANCE, dsrSaveName, false
            );
            assertNotNull(warmDsr);
            assertEquals(dsrSaveName, warmDsr.getDirName());
            assertNotNull(warmDsr.getExternalGameDir());
            assertEquals(srDir.getCanonicalFile(), warmDsr.getExternalGameDir().getCanonicalFile());

            System4BootEntry.setSelectedEntry(app, srDir, "DaiSengoku.ini");
            GameList gl2 = LauncherActivity.Companion.obtainGameList(activity, true, false);
            SaveTarget warmVanilla = SaveScreenLoaderKt.resolveDirectSaveTarget(
                    activity, GameCatalog.ID_SENGOKU_RANCE, vanillaSaveName, false
            );
            assertNotNull(warmVanilla);
            assertEquals(vanillaSaveName, warmVanilla.getDirName());
            assertNotNull(warmVanilla.getExternalGameDir());
            assertEquals(srDir.getCanonicalFile(), warmVanilla.getExternalGameDir().getCanonicalFile());
            gl.close();
            gl2.close();
        } finally {
            System4BootEntry.clearSelectedEntry(app, srDir);
            System4BootEntry.invalidateCache(srDir);
            deleteRecursively(srDir);
            deleteRecursively(vanillaSaveDir);
            deleteRecursively(dsrSaveDir);
        }
    }

    @Test
    public void canRestoreVanillaDirBoundsDepthOnVanillaTreesWhilePreservingRealModDetection() throws Exception {
        File gameDir = tmp.newFolder("BoundedVanillaBackupScan");
        writeUtf8(new File(gameDir, "AliceStart.ini"), "GameName = \"Test\"\nCodeName = \"Game.ain\"\n");
        writeUtf8(new File(gameDir, "Game.ain"), "vanilla");

        // Vanilla game with deeply nested folders or ignored SaveData/hidden dirs: must return false
        // without walking deep subtrees when neither journal nor MOD metadata exists.
        writeUtf8(new File(gameDir, "SaveData/slot.asd.vanilla.bak"), "ignored-save");
        writeUtf8(new File(gameDir, ".hidden/foo.vanilla.bak"), "ignored-hidden");
        writeUtf8(new File(gameDir, "Data/Sub1/Sub2/Deep.afa.vanilla.bak"), "deep-orphan");
        assertFalse(Item.Companion.canRestoreVanillaDir(gameDir));

        // When real MOD metadata (.mod_version.json) is present (0 added files, deep overwrite),
        // bounded deeper scan still detects the nested .vanilla.bak (no false negatives).
        InstalledModInfo meta = new InstalledModInfo(
                "v1.0", "v1.0", -1, -1, "deep.zip", "", "local", 1L, InstalledModInfo.KIND_MOD, ""
        );
        InstalledModInfo.Companion.write(gameDir, meta);
        assertTrue(Item.Companion.canRestoreVanillaDir(gameDir));
        InstalledModInfo.Companion.delete(gameDir);
        assertFalse(Item.Companion.canRestoreVanillaDir(gameDir));

        // Depth-2 backup (dir/Data/Event.alk.vanilla.bak) is detected even without journal or metadata.
        File depth2Bak = new File(gameDir, "Data/Event.alk.vanilla.bak");
        writeUtf8(depth2Bak, "vanilla-event");
        assertTrue(Item.Companion.canRestoreVanillaDir(gameDir));

        // NON_VANILLA_BASELINE_MARKER always takes precedence over backups and journals.
        writeUtf8(new File(gameDir, ".mod_installed_files.txt"), "Extra.afa\n");
        writeUtf8(new File(gameDir, Item.NON_VANILLA_BASELINE_MARKER), "preinstalled-mod\n");
        assertFalse(Item.Companion.canRestoreVanillaDir(gameDir));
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
