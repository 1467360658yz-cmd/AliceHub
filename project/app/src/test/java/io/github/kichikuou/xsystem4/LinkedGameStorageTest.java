package io.github.kichikuou.xsystem4;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.os.Environment;
import android.os.Looper;
import android.provider.DocumentsContract;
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
import org.robolectric.Shadows;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowEnvironment;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.Collections;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
public class LinkedGameStorageTest {
    @Rule
    public final TemporaryFolder tmp = new TemporaryFolder();

    private Context context;

    @Before
    public void setUp() {
        context = RuntimeEnvironment.getApplication();
        LinkedGameStorage.clearAllForTest(context);
    }

    @After
    public void tearDown() {
        LinkedGameStorage.clearAllForTest(context);
    }

    private static void writeFile(File file, String content) throws Exception {
        File parent = file.getParentFile();
        if (parent != null && !parent.exists()) {
            assertTrue(parent.mkdirs());
        }
        Files.write(file.toPath(), content.getBytes(StandardCharsets.UTF_8));
    }

    private static File createFakeSystem4Game(File dir, String gameName, String ainName) throws Exception {
        assertTrue(dir.isDirectory() || dir.mkdirs());
        writeFile(
            new File(dir, "System40.ini"),
            "GameName = \"" + gameName + "\"\nCodeName = \"" + ainName + "\"\n"
        );
        writeFile(new File(dir, ainName), "FAKE_AIN_DATA");
        return dir;
    }

    @Test
    public void resolvesPrimaryHomeRawAndExternalTfCardTreeUris() throws Exception {
        File primaryRoot = tmp.newFolder("primary");
        File tfRoot = tmp.newFolder("1234-5678");
        Map<String, File> volumes = new HashMap<>();
        volumes.put("1234-5678", tfRoot);

        Uri primaryUri = DocumentsContract.buildTreeDocumentUri(
            "com.android.externalstorage.documents", "primary:Games/Rance10"
        );
        File resolvedPrimary = LinkedGameStorage.resolveTreeUriToFile(context, primaryUri, primaryRoot, volumes);
        assertEquals(new File(primaryRoot, "Games/Rance10").getCanonicalFile(), resolvedPrimary.getCanonicalFile());

        Uri homeUri = DocumentsContract.buildTreeDocumentUri(
            "com.android.externalstorage.documents", "home:AliceGames/Evenicle"
        );
        File resolvedHome = LinkedGameStorage.resolveTreeUriToFile(context, homeUri, primaryRoot, volumes);
        assertEquals(
            new File(primaryRoot, "Documents/AliceGames/Evenicle").getCanonicalFile(),
            resolvedHome.getCanonicalFile()
        );

        // Case-insensitive UUID lookup for external TF / microSD card.
        Uri tfUri = DocumentsContract.buildTreeDocumentUri(
            "com.android.externalstorage.documents", "1234-5678:AliceGames/Rance10"
        );
        File resolvedTf = LinkedGameStorage.resolveTreeUriToFile(context, tfUri, primaryRoot, volumes);
        assertEquals(new File(tfRoot, "AliceGames/Rance10").getCanonicalFile(), resolvedTf.getCanonicalFile());

        Uri tfRootOnly = DocumentsContract.buildTreeDocumentUri(
            "com.android.externalstorage.documents", "1234-5678:"
        );
        assertEquals(
            tfRoot.getCanonicalFile(),
            LinkedGameStorage.resolveTreeUriToFile(context, tfRootOnly, primaryRoot, volumes).getCanonicalFile()
        );

        File rawResolved = LinkedGameStorage.resolveDocumentIdToFile(
            context,
            "com.android.providers.downloads.documents",
            "raw:/storage/ABCD-EF01/Games/Rance09",
            primaryRoot,
            volumes
        );
        assertEquals(new File("/storage/ABCD-EF01/Games/Rance09"), rawResolved);

        File fileSchemeResolved = LinkedGameStorage.resolveTreeUriToFile(
            context,
            Uri.fromFile(new File(tfRoot, "Rance10")),
            primaryRoot,
            volumes
        );
        assertEquals(new File(tfRoot, "Rance10"), fileSchemeResolved);
    }

    @Test
    public void rejectsPathTraversalAndUnsupportedAuthorities() throws Exception {
        File primaryRoot = tmp.newFolder("primary");
        File tfRoot = tmp.newFolder("ABCD-1234");
        Map<String, File> volumes = Collections.singletonMap("ABCD-1234", tfRoot);

        assertNull(LinkedGameStorage.resolveDocumentIdToFile(
            context, "com.android.externalstorage.documents", "primary:../secret", primaryRoot, volumes
        ));
        assertNull(LinkedGameStorage.resolveDocumentIdToFile(
            context, "com.android.externalstorage.documents", "ABCD-1234:Games/../../etc", primaryRoot, volumes
        ));
        assertNull(LinkedGameStorage.resolveDocumentIdToFile(
            context, "com.google.android.apps.docs.storage", "acc=1;doc=123", primaryRoot, volumes
        ));
        assertNull(LinkedGameStorage.resolveDocumentIdToFile(
            context, "com.android.externalstorage.documents", "../evil:Games", primaryRoot, volumes
        ));
    }

    @Test
    public void extractsVolumeRootFromAppExternalFilesDirAndParsesManualPaths() {
        File extracted = LinkedGameStorage.extractVolumeRootFromAppExternalDir(
            new File("/storage/6A3F-91C2/Android/data/io.github.kichikuou.xsystem4/files")
        );
        assertEquals(new File("/storage/6A3F-91C2"), extracted);
        assertNull(LinkedGameStorage.extractVolumeRootFromAppExternalDir(new File("/data/user/0/pkg/files")));

        File primaryRoot = Environment.getExternalStorageDirectory();
        assertEquals(new File("/storage/1234-5678/Rance10"), LinkedGameStorage.resolveManualPath("  \"/storage/1234-5678/Rance10\"  "));
        assertEquals(new File(primaryRoot, "Games/Rance10"), LinkedGameStorage.resolveManualPath("sdcard/Games/Rance10"));
        assertEquals(new File(primaryRoot, "Games/Rance10"), LinkedGameStorage.resolveManualPath("/sdcard/Games/Rance10"));
        assertEquals(primaryRoot, LinkedGameStorage.resolveManualPath("sdcard"));
        assertNull(LinkedGameStorage.resolveManualPath("\""));
        assertNull(LinkedGameStorage.resolveManualPath("'"));
        assertNull(LinkedGameStorage.resolveManualPath("  \"  "));
        assertNull(LinkedGameStorage.resolveManualPath("Games/Rance10"));
        assertNull(LinkedGameStorage.resolveManualPath("   "));
        assertNull(LinkedGameStorage.resolveManualPath("/storage/bad\u0000path"));
    }

    @Test
    public void resolvesSdcardAliasToCurrentPrimaryExternalStorageRoot() throws Exception {
        File secondaryUserRoot = tmp.newFolder("emulated-10");
        ShadowEnvironment.setExternalStorageDirectory(secondaryUserRoot.toPath());
        assertEquals(secondaryUserRoot.getAbsoluteFile(),
                LinkedGameStorage.resolveManualPath("sdcard").getAbsoluteFile());
        assertEquals(new File(secondaryUserRoot, "Games/Rance10").getAbsoluteFile(),
                LinkedGameStorage.resolveManualPath("sdcard/Games/Rance10").getAbsoluteFile());
        assertEquals(new File(secondaryUserRoot, "Games/Rance10").getAbsoluteFile(),
                LinkedGameStorage.resolveManualPath("/sdcard/Games/Rance10").getAbsoluteFile());
    }

    @Test
    public void rejectsConfigOnlyFolderWithoutGameScript() throws Exception {
        File managedRoot = tmp.newFolder("managed_cfg");
        File configOnly = tmp.newFolder("config_only");
        writeFile(new File(configOnly, "System40.ini"), "GameName = \"Broken\"\nCodeName = \"Missing.ain\"\n");

        LinkInspectResult res = LinkedGameStorage.inspectLinkTarget(
            context, configOnly, null, null, Collections.singletonList(managedRoot)
        );
        assertTrue(res instanceof LinkInspectResult.Failure);
        assertEquals(LinkError.NO_GAME_FOUND, ((LinkInspectResult.Failure) res).getReason());
    }

    @Test
    public void canonicalizesSymlinkAliasSoBootSettingsSurviveRestart() throws Exception {
        File realBase = tmp.newFolder("real_storage");
        File realGame = createFakeSystem4Game(new File(realBase, "SengokuRance"), "SengokuRance", "SengokuRance.ain");
        writeFile(new File(realGame, "DaiSengoku.ini"), "GameName = \"DaiSengoku\"\nCodeName = \"DaiSengoku.ain\"\nSaveFolder = \"SaveDataDSR\"\n");
        writeFile(new File(realGame, "DaiSengoku.ain"), "FAKE_DSR_AIN");

        File aliasParent = tmp.newFolder("sdcard_alias");
        File aliasLink = new File(aliasParent, "SengokuRance");
        Files.createSymbolicLink(aliasLink.toPath(), realGame.toPath());

        LinkApplyResult linked = LinkedGameStorage.linkDirectory(context, aliasLink);
        assertNull(linked.getError());
        assertEquals(1, linked.getAddedGames().size());
        File returnedDir = linked.getAddedGames().get(0);
        assertEquals(realGame.getCanonicalPath(), returnedDir.getPath());

        System4BootEntry.setSelectedEntry(context, returnedDir, "DaiSengoku.ini");
        assertTrue(Item.Companion.resolveSaveDir(context, returnedDir).getName().endsWith(Item.DAISENGOKU_SAVE_DIR_SUFFIX));

        // Rebuild GameList (simulating app restart) and verify boot entry & dynamic saveDir switching.
        Activity host = Robolectric.buildActivity(Activity.class).create().get();
        GameList rebuilt = new GameList(host);
        try {
            Item found = null;
            for (int i = 0; i < rebuilt.getSize(); i++) {
                Item item = rebuilt.get(i);
                if (item.getPath().getCanonicalFile().equals(realGame.getCanonicalFile())) {
                    found = item;
                    break;
                }
            }
            assertNotNull(found);
            assertEquals("DaiSengoku.ini", System4BootEntry.getSelectedEntry(context, found.getPath()));
            assertTrue(Item.Companion.resolveSaveDir(context, found.getPath()).getName().endsWith(Item.DAISENGOKU_SAVE_DIR_SUFFIX));

            // Switching boot entry back to vanilla updates resolveSaveDir immediately.
            System4BootEntry.setSelectedEntry(context, found.getPath(), "");
            assertFalse(Item.Companion.resolveSaveDir(context, found.getPath()).getName().endsWith(Item.DAISENGOKU_SAVE_DIR_SUFFIX));
        } finally {
            rebuilt.close();
        }
    }

    @Test
    public void reservesLinkedSaveNamesForSubsequentManagedInstalls() throws Exception {
        File tfCard = tmp.newFolder("tf_first");
        File linkedRance10 = createFakeSystem4Game(new File(tfCard, "Rance10"), "Rance10", "Rance10.ain");

        LinkApplyResult linked = LinkedGameStorage.linkDirectory(context, linkedRance10);
        assertNull(linked.getError());
        assertEquals("Rance10", LinkedGameStorage.resolveSaveDirBaseName(context, linkedRance10));

        File managedRoot = AppStorage.INSTANCE.gameRoots(context).get(0);
        java.util.Set<String> reserved = AppStorage.INSTANCE.privateGameNamesForInstall(context, managedRoot);
        assertTrue("Linked save key 'rance10' must be reserved for managed installs", reserved.contains("rance10"));

        File chosenDest = OnlineInstaller.INSTANCE.resolveBaseInstallDestination$app_debug(
            managedRoot, "Rance10", "https://example.invalid/rance10", reserved
        );
        assertNotEquals("Rance10", chosenDest.getName());
        assertEquals("Rance10-1", chosenDest.getName());
    }

    @Test
    public void sameNamedLinkedFoldersHaveDistinctCustomIdsAndPerGameSettings() throws Exception {
        File tfCard = tmp.newFolder("tf_same_basename");
        File customA = createFakeSystem4Game(new File(tfCard, "TitleA/game"), "Alpha Custom", "AlphaCustom.ain");
        File customB = createFakeSystem4Game(new File(tfCard, "TitleB/game"), "Beta Custom", "BetaCustom.ain");
        File catalogA = createFakeSystem4Game(new File(tfCard, "CatA/game"), "Rance10", "Rance10.ain");
        File catalogB = createFakeSystem4Game(new File(tfCard, "CatB/game"), "Evenicle", "Evenicle.ain");

        assertNull(LinkedGameStorage.linkDirectory(context, customA).getError());
        assertNull(LinkedGameStorage.linkDirectory(context, customB).getError());
        assertNull(LinkedGameStorage.linkDirectory(context, catalogA).getError());
        assertNull(LinkedGameStorage.linkDirectory(context, catalogB).getError());

        // Distinct per-game font/gamepad/UI-scale installation keys for same-named folders
        String keyCatA = GameFontSettings.INSTANCE.gameKey(context, catalogA);
        String keyCatB = GameFontSettings.INSTANCE.gameKey(context, catalogB);
        assertNotNull(keyCatA);
        assertNotNull(keyCatB);
        assertNotEquals(keyCatA, keyCatB);

        File fontsRoot = GameFontSettings.INSTANCE.fontsRoot(context);
        File fontA = new File(fontsRoot, "FontA.ttf");
        File fontB = new File(fontsRoot, "FontB.ttf");
        writeFile(fontA, "TTF_A");
        writeFile(fontB, "TTF_B");
        try {
            GameFontSettings.INSTANCE.setSelectedFont(context, keyCatA, "FontA.ttf");
            GameFontSettings.INSTANCE.setSelectedFont(context, keyCatB, "FontB.ttf");
            assertEquals(fontA.getAbsolutePath(), GameFontSettings.INSTANCE.resolveFontPath(context, catalogA));
            assertEquals(fontB.getAbsolutePath(), GameFontSettings.INSTANCE.resolveFontPath(context, catalogB));
        } finally {
            fontA.delete();
            fontB.delete();
        }

        // Distinct custom IDs and GameHubActivity binding for same-named custom titles
        Activity host = Robolectric.buildActivity(Activity.class).create().get();
        GameList gameList = LauncherActivity.Companion.obtainGameList(host, true);
        Item itemA = null;
        Item itemB = null;
        for (int i = 0; i < gameList.getSize(); i++) {
            Item it = gameList.get(i);
            if (it.getPath().getCanonicalFile().equals(customA.getCanonicalFile())) itemA = it;
            if (it.getPath().getCanonicalFile().equals(customB.getCanonicalFile())) itemB = it;
        }
        assertNotNull(itemA);
        assertNotNull(itemB);
        String idA = GameCatalog.INSTANCE.classifyItem(itemA);
        String idB = GameCatalog.INSTANCE.classifyItem(itemB);
        assertTrue(idA.startsWith(GameCatalog.PREFIX_CUSTOM));
        assertTrue(idB.startsWith(GameCatalog.PREFIX_CUSTOM));
        assertNotEquals(idA, idB);

        Intent hubIntentB = new Intent(context, GameHubActivity.class)
            .putExtra(GameHubActivity.EXTRA_GAME_ID, idB)
            .putExtra(GameHubActivity.EXTRA_GAME_PATH, itemB.getPath().getPath());
        try (ActivityController<GameHubActivity> controller =
                 Robolectric.buildActivity(GameHubActivity.class, hubIntentB).setup()) {
            GameHubActivity hub = controller.get();
            TextView title = hub.findViewById(R.id.hub_title);
            TextView linkedVal = hub.findViewById(R.id.hub_linked_path_value);
            assertEquals("Beta Custom", title.getText().toString());
            assertEquals(customB.getCanonicalPath(), new File(linkedVal.getText().toString()).getCanonicalPath());
        }
    }

    @Test
    public void librarySymlinkedChildPreservesBootSelectionUnlinkAndRemovalAcrossRestart() throws Exception {
        File externalReal = tmp.newFolder("external_real_games");
        File realSengoku = createFakeSystem4Game(new File(externalReal, "Sengoku"), "SengokuRance", "SengokuRance.ain");
        writeFile(new File(realSengoku, "DaiSengoku.ini"), "GameName = \"DaiSengoku\"\nCodeName = \"DaiSengoku.ain\"\nSaveFolder = \"SaveDataDSR\"\n");
        writeFile(new File(realSengoku, "DaiSengoku.ain"), "FAKE_DSR_AIN");

        File libDir = tmp.newFolder("symlink_library");
        File symlinkChild = new File(libDir, "Sengoku");
        Files.createSymbolicLink(symlinkChild.toPath(), realSengoku.toPath());
        File otherGame = createFakeSystem4Game(new File(libDir, "Evenicle"), "Evenicle", "Evenicle.ain");

        LinkApplyResult libRes = LinkedGameStorage.linkDirectory(context, libDir);
        assertNull(libRes.getError());
        assertTrue(libRes.getLibraryAdded());
        assertEquals(2, libRes.getAddedGames().size());

        // Initial discovery returns canonical path for the symlinked child
        File discoveredSengoku = null;
        for (File f : libRes.getAddedGames()) {
            if (f.getCanonicalFile().equals(realSengoku.getCanonicalFile())) {
                discoveredSengoku = f;
                break;
            }
        }
        assertNotNull(discoveredSengoku);
        assertEquals(realSengoku.getCanonicalPath(), discoveredSengoku.getPath());

        System4BootEntry.setSelectedEntry(context, discoveredSengoku, "DaiSengoku.ini");

        // Rebuild GameList (app restart): resolveLinkedGameDirs must still return canonical path
        Activity host = Robolectric.buildActivity(Activity.class).create().get();
        GameList rebuilt = new GameList(host);
        try {
            Item foundSengoku = null;
            for (int i = 0; i < rebuilt.getSize(); i++) {
                Item it = rebuilt.get(i);
                if (it.getPath().getCanonicalFile().equals(realSengoku.getCanonicalFile())) {
                    foundSengoku = it;
                    break;
                }
            }
            assertNotNull(foundSengoku);
            assertEquals(realSengoku.getCanonicalPath(), foundSengoku.getPath().getPath());
            assertEquals("DaiSengoku.ini", System4BootEntry.getSelectedEntry(context, foundSengoku.getPath()));

            // Unlinking the symlinked child excludes it from the library while keeping the sibling
            assertTrue(LinkedGameStorage.unlinkGamePath(context, foundSengoku.getPath()));
            List<File> afterUnlink = LinkedGameStorage.resolveLinkedGameDirs(context);
            assertEquals(1, afterUnlink.size());
            assertEquals(otherGame.getCanonicalPath(), afterUnlink.get(0).getPath());

            // Re-adding brings it back, and removeLinkedEntry on the library drops both
            assertTrue(LinkedGameStorage.addGameEntry(context, realSengoku));
            rebuilt.refreshLinkedPathsNow();
            assertTrue(rebuilt.removeLinkedEntry(LinkedGameStorage.normalizePath(libDir), LinkedEntryType.LIBRARY));
            for (int i = 0; i < rebuilt.getSize(); i++) {
                assertNotEquals(realSengoku.getCanonicalPath(), rebuilt.get(i).getPath().getCanonicalPath());
                assertNotEquals(otherGame.getCanonicalPath(), rebuilt.get(i).getPath().getCanonicalPath());
            }
        } finally {
            rebuilt.close();
        }
    }

    @Test
    public void linkingSameNamedCopyFromCustomHubRebindsToNewCopy() throws Exception {
        File tfRoot = tmp.newFolder("custom_hub_rebind");
        File origDir = createFakeSystem4Game(new File(tfRoot, "Original/game"), "Original Custom", "Orig.ain");
        File backupDir = createFakeSystem4Game(new File(tfRoot, "Backup/game"), "Backup Custom", "Backup.ain");

        assertNull(LinkedGameStorage.linkDirectory(context, origDir).getError());
        Activity host = Robolectric.buildActivity(Activity.class).create().get();
        GameList gameList = LauncherActivity.Companion.obtainGameList(host, true);

        Item origItem = null;
        for (int i = 0; i < gameList.getSize(); i++) {
            if (gameList.get(i).getPath().getCanonicalFile().equals(origDir.getCanonicalFile())) {
                origItem = gameList.get(i);
                break;
            }
        }
        assertNotNull(origItem);
        String origId = GameCatalog.INSTANCE.classifyItem(origItem);

        Intent hubIntent = new Intent(context, GameHubActivity.class)
            .putExtra(GameHubActivity.EXTRA_GAME_ID, origId)
            .putExtra(GameHubActivity.EXTRA_GAME_PATH, origItem.getPath().getPath());
        try (ActivityController<GameHubActivity> controller =
                 Robolectric.buildActivity(GameHubActivity.class, hubIntent).setup()) {
            GameHubActivity hub = controller.get();
            hub.linkExternalDirectory$app_debug(backupDir);

            long deadline = System.currentTimeMillis() + 5000L;
            TextView linkedVal = hub.findViewById(R.id.hub_linked_path_value);
            while (System.currentTimeMillis() < deadline &&
                !backupDir.getCanonicalPath().equals(linkedVal.getText().toString())) {
                Shadows.shadowOf(Looper.getMainLooper()).idle();
                Thread.sleep(25);
            }

            assertEquals(backupDir.getCanonicalPath(), linkedVal.getText().toString());
            TextView title = hub.findViewById(R.id.hub_title);
            assertEquals("Backup Custom", title.getText().toString());

            // Linking an ambiguous folder with multiple games from a custom hub keeps the current hub intact.
            File multiFolder = tmp.newFolder("multi_from_custom");
            createFakeSystem4Game(new File(multiFolder, "Evenicle"), "Evenicle", "Evenicle.ain");
            createFakeSystem4Game(new File(multiFolder, "OtherCustom"), "Other Custom", "OtherCustom.ain");
            int countBefore = gameList.getSize();
            hub.linkExternalDirectory$app_debug(multiFolder);
            long multiDeadline = System.currentTimeMillis() + 5000L;
            while (System.currentTimeMillis() < multiDeadline && gameList.getSize() < countBefore + 2) {
                Shadows.shadowOf(Looper.getMainLooper()).idle();
                Thread.sleep(25);
            }
            assertEquals(countBefore + 2, gameList.getSize());
            assertEquals(backupDir.getCanonicalPath(), linkedVal.getText().toString());
            assertEquals("Backup Custom", title.getText().toString());
        }
    }

    @Test
    public void inspectsSingleWrapperLibraryAndScopedTargets() throws Exception {
        File managedRoot = tmp.newFolder("managed");
        List<File> managedRoots = Collections.singletonList(managedRoot);

        // 1. Inside managed root -> ALREADY_MANAGED
        File managedGame = createFakeSystem4Game(new File(managedRoot, "Rance10"), "Rance10", "Rance10.ain");
        LinkInspectResult managedRes = LinkedGameStorage.inspectLinkTarget(context, managedGame, null, null, managedRoots);
        assertTrue(managedRes instanceof LinkInspectResult.Failure);
        assertEquals(LinkError.ALREADY_MANAGED, ((LinkInspectResult.Failure) managedRes).getReason());

        // 2. Single game on TF card
        File tfCard = tmp.newFolder("tf_card");
        File rance10 = createFakeSystem4Game(new File(tfCard, "Rance10"), "Rance10", "Rance10.ain");
        LinkInspectResult singleRes = LinkedGameStorage.inspectLinkTarget(context, rance10, null, null, managedRoots);
        assertTrue(singleRes instanceof LinkInspectResult.SingleGame);
        assertEquals(rance10, ((LinkInspectResult.SingleGame) singleRes).getGameDir());

        // 3. 1-level wrapper folder -> unwraps to inner game dir
        File wrapper = tmp.newFolder("wrapper_pack");
        File innerGame = createFakeSystem4Game(new File(wrapper, "Evenicle"), "Evenicle", "Evenicle.ain");
        LinkInspectResult wrapRes = LinkedGameStorage.inspectLinkTarget(context, wrapper, null, null, managedRoots);
        assertTrue(wrapRes instanceof LinkInspectResult.SingleGame);
        assertEquals(innerGame, ((LinkInspectResult.SingleGame) wrapRes).getGameDir());

        // 4. Multi-game library folder on TF card -> LibraryFolder
        File library = tmp.newFolder("tf_library");
        File libRance10 = createFakeSystem4Game(new File(library, "Rance10"), "Rance10", "Rance10.ain");
        File libEvenicle = createFakeSystem4Game(new File(library, "Evenicle"), "Evenicle", "Evenicle.ain");
        LinkInspectResult libRes = LinkedGameStorage.inspectLinkTarget(context, library, null, null, managedRoots);
        assertTrue(libRes instanceof LinkInspectResult.LibraryFolder);
        assertEquals(2, ((LinkInspectResult.LibraryFolder) libRes).getDetectedGames().size());

        // 5. Scoped Hub check: picking Evenicle for Rance10 fails with WRONG_GAME
        LinkInspectResult wrongRes = LinkedGameStorage.inspectLinkTarget(
            context, libEvenicle, "Rance10.ain", GameCatalog.ID_RANCE10, managedRoots
        );
        assertTrue(wrongRes instanceof LinkInspectResult.Failure);
        assertEquals(LinkError.WRONG_GAME, ((LinkInspectResult.Failure) wrongRes).getReason());

        // 6. Scoped Hub check: picking multi-game library folder for Rance10 selects only Rance10
        LinkInspectResult scopedPick = LinkedGameStorage.inspectLinkTarget(
            context, library, "Rance10.ain", GameCatalog.ID_RANCE10, managedRoots
        );
        assertTrue(scopedPick instanceof LinkInspectResult.SingleGame);
        assertEquals(libRance10, ((LinkInspectResult.SingleGame) scopedPick).getGameDir());
    }

    @Test
    public void allocatesStableCollisionFreeSaveDirBaseNames() throws Exception {
        File managedRoot = tmp.newFolder("managed_games");
        createFakeSystem4Game(new File(managedRoot, "Rance10"), "Rance10", "Rance10.ain");
        List<File> managedRoots = Collections.singletonList(managedRoot);

        // Managed game always keeps its folder name
        assertEquals("Rance10", LinkedGameStorage.resolveSaveDirBaseName(context, new File(managedRoot, "Rance10"), managedRoots));

        // External game with unique folder name reuses its readable name
        File tfCard = tmp.newFolder("tf");
        File extEvenicle = createFakeSystem4Game(new File(tfCard, "Evenicle"), "Evenicle", "Evenicle.ain");
        assertEquals("Evenicle", LinkedGameStorage.resolveSaveDirBaseName(context, extEvenicle, managedRoots));

        // External game colliding with managed "Rance10" gets a stable hash suffix
        File extRance10 = createFakeSystem4Game(new File(tfCard, "Rance10"), "Rance10", "Rance10.ain");
        String extRance10Save = LinkedGameStorage.resolveSaveDirBaseName(context, extRance10, managedRoots);
        assertTrue(extRance10Save.startsWith("Rance10_"));
        assertNotEquals("Rance10", extRance10Save);
        // Repeated lookup returns the exact same persisted name
        assertEquals(extRance10Save, LinkedGameStorage.resolveSaveDirBaseName(context, extRance10, managedRoots));

        // Two external games both residing in folders named "game" get distinct stable save names
        File gameA = createFakeSystem4Game(new File(tfCard, "TitleA/game"), "TitleA", "TitleA.ain");
        File gameB = createFakeSystem4Game(new File(tfCard, "TitleB/game"), "TitleB", "TitleB.ain");
        String saveA = LinkedGameStorage.resolveSaveDirBaseName(context, gameA, managedRoots);
        String saveB = LinkedGameStorage.resolveSaveDirBaseName(context, gameB, managedRoots);
        assertEquals("game", saveA);
        assertTrue(saveB.startsWith("game_"));
        assertNotEquals(saveA, saveB);
    }

    @Test
    public void gameListLoadsLinkedGameWithoutModifyingDirAndUnlinkNeverDeletesUserFiles() throws Exception {
        File tfRoot = tmp.newFolder("tf_direct");
        File tfGame = createFakeSystem4Game(new File(tfRoot, "CustomTfGame"), "CustomTfGame", "CustomTfGame.ain");
        File sentinelData = new File(tfGame, "ImportantData.afa");
        writeFile(sentinelData, "USER_GAME_ARCHIVE_CONTENT");

        LinkApplyResult linked = LinkedGameStorage.linkDirectory(context, tfGame);
        assertNull(linked.getError());
        assertFalse(linked.getAlreadyLinked());
        assertEquals(1, linked.getAddedGames().size());

        Activity activity = Robolectric.buildActivity(Activity.class).create().get();
        GameList gameList = new GameList(activity);
        try {
            Item found = null;
            for (int i = 0; i < gameList.getSize(); i++) {
                Item item = gameList.get(i);
                if (item.getPath().getCanonicalFile().equals(tfGame.getCanonicalFile())) {
                    found = item;
                    break;
                }
            }
            assertNotNull("Linked game should be discovered by GameList", found);
            assertTrue("Linked item must have isLinked=true", found.isLinked());
            assertNull("Linked item should load cleanly without error", found.getError());
            assertNotNull("Linked item should have writable savedir", found.getSavedir());
            assertEquals(new File(context.getFilesDir(), ".xsystem4"), found.getHomedir());

            // Must NOT pollute user's external TF card folder with .nomedia or .xsystem4.ico
            assertFalse(new File(tfGame, AppStorage.NOMEDIA).exists());
            assertFalse(new File(tfGame, ".xsystem4.ico").exists());

            // Cloning from a linked game must target managed storage, NEVER the TF card parent
            File cloneRoot = gameList.cloneInstallRoot$app_debug(found);
            assertNotEquals(tfRoot.getCanonicalFile(), cloneRoot.getCanonicalFile());

            // CRITICAL SAFETY: uninstallAsync on a linked item must ONLY unlink and NEVER delete files!
            String instanceKey = LinkedGameStorage.resolveSaveDirBaseName(context, tfGame);
            GameUpscaling.Companion.set(context, instanceKey, GameUpscaling.ANIME4K);
            CountDownLatch latch = new CountDownLatch(1);
            AtomicBoolean unlinkedOk = new AtomicBoolean(false);
            assertTrue(gameList.uninstallAsync(found, ok -> {
                unlinkedOk.set(ok);
                latch.countDown();
                return kotlin.Unit.INSTANCE;
            }));
            long deadline = System.currentTimeMillis() + 5000L;
            while (latch.getCount() > 0 && System.currentTimeMillis() < deadline) {
                Shadows.shadowOf(Looper.getMainLooper()).idle();
                latch.await(25, TimeUnit.MILLISECONDS);
            }
            assertEquals("Unlink callback timed out", 0L, latch.getCount());
            assertTrue("Unlink should report success", unlinkedOk.get());
            assertEquals(GameUpscaling.DEFAULT, GameUpscaling.Companion.get(context, instanceKey));

            // Every user file on the TF card MUST still exist untouched!
            assertTrue("Linked game directory MUST NOT be deleted", tfGame.isDirectory());
            assertTrue("System40.ini MUST NOT be deleted", new File(tfGame, "System40.ini").isFile());
            assertTrue("User game data file MUST NOT be deleted", sentinelData.isFile());
            assertTrue("Linked entry should be removed from registry", LinkedGameStorage.getEntries(context).isEmpty());
        } finally {
            gameList.close();
        }
    }

    @Test
    public void libraryUnlinkExcludesSingleChildAndUnmountedTfCardIsHandledGracefully() throws Exception {
        File tfLib = tmp.newFolder("tf_lib");
        File game1 = createFakeSystem4Game(new File(tfLib, "GameOne"), "GameOne", "GameOne.ain");
        File game2 = createFakeSystem4Game(new File(tfLib, "GameTwo"), "GameTwo", "GameTwo.ain");

        LinkApplyResult libRes = LinkedGameStorage.linkDirectory(context, tfLib);
        assertNull(libRes.getError());
        assertTrue(libRes.getLibraryAdded());
        assertEquals(2, LinkedGameStorage.resolveLinkedGameDirs(context).size());

        // Unlinking GameOne excludes ONLY GameOne; GameTwo remains linked and GameOne files stay intact
        assertTrue(LinkedGameStorage.unlinkGamePath(context, game1));
        List<File> remaining = LinkedGameStorage.resolveLinkedGameDirs(context);
        assertEquals(1, remaining.size());
        assertEquals(game2.getCanonicalFile(), remaining.get(0).getCanonicalFile());
        assertTrue(game1.isDirectory());
        assertTrue(new File(game1, "GameOne.ain").isFile());

        // Re-linking GameOne removes it from the exclusion list cleanly
        assertTrue(LinkedGameStorage.addGameEntry(context, game1));
        assertEquals(2, LinkedGameStorage.resolveLinkedGameDirs(context).size());

        // Simulate unmounted TF card (non-existent path): must not crash and keeps entry persisted
        File unmountedDir = new File(tmp.getRoot(), "unmounted_sd/Rance10");
        assertTrue(LinkedGameStorage.addGameEntry(context, unmountedDir));
        assertEquals(2, LinkedGameStorage.getEntries(context).size());
        assertEquals(2, LinkedGameStorage.resolveLinkedGameDirs(context).size());

        // Removing the library entry through GameList updates in-memory list & dataVersion immediately
        // without touching any files on disk.
        Activity host = Robolectric.buildActivity(Activity.class).create().get();
        GameList gameList = new GameList(host);
        try {
            long versionBefore = gameList.getDataVersion();
            assertTrue(gameList.removeLinkedEntry(LinkedGameStorage.normalizePath(tfLib), LinkedEntryType.LIBRARY));
            assertTrue(gameList.getDataVersion() > versionBefore);
            for (int i = 0; i < gameList.getSize(); i++) {
                assertFalse(gameList.get(i).getPath().getCanonicalPath().startsWith(tfLib.getCanonicalPath()));
            }
            assertTrue(game1.isDirectory());
            assertTrue(game2.isDirectory());
        } finally {
            gameList.close();
        }
    }

    @Test
    public void saveScreenLoaderPreservesExactSelectionWhenManagedAndLinkedShareBasename() throws Exception {
        File managedRoot = AppStorage.INSTANCE.gameRoots(context).get(0);
        File managedRance10 = createFakeSystem4Game(new File(managedRoot, "Rance10"), "Rance10", "Rance10.ain");
        File tfCard = tmp.newFolder("tf_save_collision");
        File linkedRance10 = createFakeSystem4Game(new File(tfCard, "Rance10"), "Rance10", "Rance10.ain");

        try {
            LinkApplyResult linkRes = LinkedGameStorage.linkDirectory(context, linkedRance10);
            assertNull(linkRes.getError());

            String linkedSaveName = LinkedGameStorage.resolveSaveDirBaseName(context, linkedRance10);
            assertTrue(linkedSaveName.startsWith("Rance10_"));

            Activity activity = Robolectric.buildActivity(Activity.class).create().get();
            SaveTargets managedTargets = SaveScreenLoaderKt.discoverSaveTargets(
                activity, GameCatalog.ID_RANCE10, "Rance10", true
            );
            assertEquals("Rance10", managedTargets.getSelected().getDirName());

            SaveTargets linkedTargets = SaveScreenLoaderKt.discoverSaveTargets(
                activity, GameCatalog.ID_RANCE10, linkedSaveName, true
            );
            assertEquals(linkedSaveName, linkedTargets.getSelected().getDirName());
            assertEquals(
                linkedRance10.getCanonicalFile(),
                linkedTargets.getSelected().getExternalGameDir().getCanonicalFile()
            );
        } finally {
            // Clean up managed test dir so other tests stay isolated.
            deleteRecursively(managedRance10);
        }
    }

    @Test
    public void settingsAndGameHubShowLinkedExternalPathUi() throws Exception {
        File tfCard = tmp.newFolder("tf_ui");
        File tfRance10 = createFakeSystem4Game(new File(tfCard, "Rance10"), "Rance10", "Rance10.ain");

        try (ActivityController<SettingsActivity> controller =
                 Robolectric.buildActivity(SettingsActivity.class).setup()) {
            SettingsActivity settings = controller.get();
            TextView value = settings.findViewById(R.id.value_settings_linked_paths);
            assertNotNull(value);
            assertEquals(settings.getString(R.string.settings_linked_paths_none), value.getText().toString());
        }

        LinkApplyResult linked = LinkedGameStorage.linkDirectory(context, tfRance10);
        assertNull(linked.getError());

        try (ActivityController<SettingsActivity> controller =
                 Robolectric.buildActivity(SettingsActivity.class).setup()) {
            SettingsActivity settings = controller.get();
            TextView value = settings.findViewById(R.id.value_settings_linked_paths);
            assertEquals(settings.getString(R.string.settings_linked_paths_count, 1), value.getText().toString());
        }

        Activity host = Robolectric.buildActivity(Activity.class).create().get();
        LauncherActivity.Companion.obtainGameList(host, true);
        Intent hubIntent = new Intent(context, GameHubActivity.class)
            .putExtra(GameHubActivity.EXTRA_GAME_ID, GameCatalog.ID_RANCE10)
            .putExtra(GameHubActivity.EXTRA_GAME_PATH, tfRance10.getPath());
        try (ActivityController<GameHubActivity> controller =
                 Robolectric.buildActivity(GameHubActivity.class, hubIntent).setup()) {
            GameHubActivity hub = controller.get();
            View linkedRow = hub.findViewById(R.id.hub_linked_path_row);
            TextView linkedVal = hub.findViewById(R.id.hub_linked_path_value);
            assertEquals(View.VISIBLE, linkedRow.getVisibility());
            assertEquals(tfRance10.getCanonicalPath(), new File(linkedVal.getText().toString()).getCanonicalPath());
        }
    }

    private static void deleteRecursively(File file) {
        if (file == null || !file.exists()) return;
        if (file.isDirectory()) {
            File[] children = file.listFiles();
            if (children != null) {
                for (File c : children) {
                    deleteRecursively(c);
                }
            }
        }
        file.delete();
    }
}
