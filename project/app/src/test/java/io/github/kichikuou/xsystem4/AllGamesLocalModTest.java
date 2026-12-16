package io.github.kichikuou.xsystem4;

import android.content.Context;
import android.content.Intent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.TextView;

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
import org.robolectric.shadows.ShadowEnvironment;

import java.io.File;
import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.Arrays;
import java.util.HashSet;
import java.util.List;
import java.util.Set;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
@ConscryptMode(ConscryptMode.Mode.OFF)
public class AllGamesLocalModTest {
    @Rule
    public final TemporaryFolder tmp = new TemporaryFolder();

    private static void writeBytes(File file, byte[] bytes) throws Exception {
        File parent = file.getParentFile();
        if (parent != null && !parent.exists()) {
            assertTrue(parent.mkdirs());
        }
        try (FileOutputStream out = new FileOutputStream(file)) {
            out.write(bytes);
        }
    }

    private static void writeText(File file, String text) throws Exception {
        writeBytes(file, text.getBytes(StandardCharsets.UTF_8));
    }

    private static String readText(File file) throws Exception {
        return new String(Files.readAllBytes(file.toPath()), StandardCharsets.UTF_8);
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

    @Test
    public void allBuiltInAndCustomDescriptorsEnableLocalModAndGuardOnlineCatalog() {
        Set<String> expectedOnlineModIds = new HashSet<>(Arrays.asList(
                GameCatalog.ID_RANCE10,
                GameCatalog.ID_EVENICLE,
                GameCatalog.ID_EVENICLE2,
                GameCatalog.ID_SENGOKU_RANCE
        ));

        List<String> builtInIds = GameCatalog.builtInSelectOrder();
        assertEquals(173, builtInIds.size());

        Set<String> actualOnlineModIds = new HashSet<>();
        for (String id : builtInIds) {
            GameDescriptor desc = GameCatalog.INSTANCE.descriptorForWithResolver(id, null, resId -> "res:" + resId);
            assertTrue("Expected supportsLocalMod=true for " + id, desc.getSupportsLocalMod());
            if (desc.getSupportsOnlineMod()) {
                actualOnlineModIds.add(id);
                assertNotNull("Expected effectiveOverlayCdnUrl non-null for " + id, desc.getEffectiveOverlayCdnUrl());
            } else {
                assertNull("Expected effectiveOverlayCdnUrl null for local-only game " + id, desc.getEffectiveOverlayCdnUrl());
            }
        }
        assertEquals(expectedOnlineModIds, actualOnlineModIds);

        GameDescriptor customDesc = GameCatalog.INSTANCE.descriptorForWithResolver(
                GameCatalog.PREFIX_CUSTOM + "MyCustomGame", null, resId -> "res:" + resId);
        assertTrue(customDesc.getSupportsLocalMod());
        assertFalse(customDesc.getSupportsOnlineMod());
        assertNull(customDesc.getEffectiveOverlayCdnUrl());
    }

    @Test
    public void system13LocalModInstallAndLosslessRestore() throws Exception {
        File gameDir = tmp.newFolder("Rance1Classic");
        writeText(new File(gameDir, "ADISK.DAT"), "vanilla-adisk");
        writeText(new File(gameDir, "ACG.DAT"), "vanilla-acg");
        writeText(new File(gameDir, "FONT.bmp"), "vanilla-font");
        writeText(new File(gameDir, "system3.ini"), "game = rance\ntitle = Rance 1\n");
        assertEquals(GameCatalog.ID_RANCE1CLASSIC, GameCatalog.INSTANCE.classifyGameRootDir(gameDir));

        File staging = tmp.newFolder("Sys13ModStaging");
        writeText(new File(staging, "Rance1CnPatch/ADISK.DAT"), "mod-adisk");
        writeText(new File(staging, "Rance1CnPatch/ACG.DAT"), "mod-acg");
        writeText(new File(staging, "Rance1CnPatch/FONT.bmp"), "mod-font");
        writeText(new File(staging, "Rance1CnPatch/system3.ini"), "game = rance\ntitle = Rance 1 CN\n");
        writeText(new File(staging, "__MACOSX/Rance1CnPatch/._ADISK.DAT"), "appledouble");

        GameListKt.applyModStagingToGameDirInternal(staging, gameDir, true, false, false);
        assertEquals("mod-adisk", readText(new File(gameDir, "ADISK.DAT")));
        assertEquals("mod-acg", readText(new File(gameDir, "ACG.DAT")));
        assertEquals("mod-font", readText(new File(gameDir, "FONT.bmp")));
        assertEquals("game = rance\ntitle = Rance 1 CN\n", readText(new File(gameDir, "system3.ini")));
        assertFalse(new File(gameDir, "__MACOSX").exists());
        assertTrue(Item.Companion.canRestoreVanillaDir(gameDir));

        GameListKt.restoreVanillaFromModDir(gameDir);
        assertEquals("vanilla-adisk", readText(new File(gameDir, "ADISK.DAT")));
        assertEquals("vanilla-acg", readText(new File(gameDir, "ACG.DAT")));
        assertEquals("vanilla-font", readText(new File(gameDir, "FONT.bmp")));
        assertEquals("game = rance\ntitle = Rance 1\n", readText(new File(gameDir, "system3.ini")));
        assertFalse(Item.Companion.canRestoreVanillaDir(gameDir));
        assertFalse(new File(gameDir, "ADISK.DAT.vanilla.bak").exists());
    }

    @Test
    public void system35LocalModSupportsAldAlkIniAndXsys35rcRestore() throws Exception {
        File gameDir = tmp.newFolder("Rance04Sys35");
        writeText(new File(gameDir, "RANCE4SA.ALD"), "vanilla-sa");
        writeText(new File(gameDir, "System39.ini"), "GameName = \"Rance 4\"\n");
        writeText(new File(gameDir, ".xsys35rc"), "font_device: tt\n");
        assertEquals(GameCatalog.ID_RANCE04, GameCatalog.INSTANCE.classifyGameRootDir(gameDir));

        File staging = tmp.newFolder("Sys35ModStaging");
        writeText(new File(staging, "Rance04Mod/RANCE4SA.ALD"), "mod-sa");
        writeText(new File(staging, "Rance04Mod/Extra.alk"), "mod-alk");
        writeText(new File(staging, "Rance04Mod/System39.ini"), "GameName = \"Rance 4 Hard\"\n");
        writeText(new File(staging, "Rance04Mod/.xsys35rc"), "font_device: tt\nanti_alias: yes\n");
        writeText(new File(staging, "Rance04Mod/.nomedia"), "");

        GameListKt.applyModStagingToGameDirInternal(staging, gameDir, true, false, false);
        assertEquals("mod-sa", readText(new File(gameDir, "RANCE4SA.ALD")));
        assertEquals("mod-alk", readText(new File(gameDir, "Extra.alk")));
        assertEquals("GameName = \"Rance 4 Hard\"\n", readText(new File(gameDir, "System39.ini")));
        assertEquals("font_device: tt\nanti_alias: yes\n", readText(new File(gameDir, ".xsys35rc")));
        assertTrue(new File(gameDir, ".xsys35rc.vanilla.bak").isFile());
        assertTrue(Item.Companion.canRestoreVanillaDir(gameDir));

        GameListKt.restoreVanillaFromModDir(gameDir);
        assertEquals("vanilla-sa", readText(new File(gameDir, "RANCE4SA.ALD")));
        assertFalse(new File(gameDir, "Extra.alk").exists());
        assertEquals("GameName = \"Rance 4\"\n", readText(new File(gameDir, "System39.ini")));
        assertEquals("font_device: tt\n", readText(new File(gameDir, ".xsys35rc")));
        assertFalse(new File(gameDir, ".xsys35rc.vanilla.bak").exists());
        assertFalse(Item.Companion.canRestoreVanillaDir(gameDir));
    }

    @Test
    public void subdirOnlyOverwriteWithZeroAddedFilesIsRestorableAndPreservesSubdirStructure() throws Exception {
        File gameDir = tmp.newFolder("DohnaSubdirMod");
        writeText(new File(gameDir, "AliceStart.ini"), "GameName = \"Dohna Dohna\"\nCodeName = \"dohnadohna.ain\"\n");
        writeText(new File(gameDir, "dohnadohna.ain"), "vanilla-ain");
        writeText(new File(gameDir, "Data/Event.alk"), "vanilla-event-alk");

        // Subdir-only overwrite (0 added files, Data/ must NOT be unwrapped into root!)
        File staging = tmp.newFolder("SubdirOnlyStaging");
        writeText(new File(staging, "HardMode/Data/Event.alk"), "mod-event-alk");

        GameListKt.applyModStagingToGameDirInternal(staging, gameDir, true, false, false);
        assertFalse("Data/ must not be flattened into root", new File(gameDir, "Event.alk").exists());
        assertEquals("mod-event-alk", readText(new File(gameDir, "Data/Event.alk")));
        assertTrue(new File(gameDir, "Data/Event.alk.vanilla.bak").isFile());
        assertFalse("Zero added files -> no manifest needed", new File(gameDir, ".mod_installed_files.txt").exists());
        assertTrue("Nested .vanilla.bak must be detected by canRestoreVanillaDir",
                Item.Companion.canRestoreVanillaDir(gameDir));

        GameListKt.restoreVanillaFromModDir(gameDir);
        assertEquals("vanilla-event-alk", readText(new File(gameDir, "Data/Event.alk")));
        assertFalse(new File(gameDir, "Data/Event.alk.vanilla.bak").exists());
        assertFalse(Item.Companion.canRestoreVanillaDir(gameDir));
    }

    @Test
    public void multiSubdirAndTargetMatchingFilesInstallAndRestoreCleanly() throws Exception {
        File gameDir = tmp.newFolder("MultiSubdirGame");
        writeText(new File(gameDir, "AliceStart.ini"), "GameName = \"Custom Multi\"\nCodeName = \"Custom.ain\"\n");
        writeText(new File(gameDir, "Custom.ain"), "vanilla-ain");
        writeText(new File(gameDir, "playlist.txt"), "vanilla-playlist");

        // Multi-subdir MOD: Data/a.afa + BGM/b.ogg must BOTH be applied (must NOT descend into Data/ only)
        File multiStaging = tmp.newFolder("MultiSubdirStaging");
        writeText(new File(multiStaging, "Data/a.afa"), "mod-data-a");
        writeText(new File(multiStaging, "BGM/b.ogg"), "mod-bgm-b");

        GameListKt.applyModStagingToGameDirInternal(multiStaging, gameDir, true, false, false);
        assertEquals("mod-data-a", readText(new File(gameDir, "Data/a.afa")));
        assertEquals("mod-bgm-b", readText(new File(gameDir, "BGM/b.ogg")));
        assertTrue(Item.Companion.canRestoreVanillaDir(gameDir));

        // Case-variant sibling subdirs (Data/first.afa + data/second.afa) must keep BOTH files intact
        File caseVariantStaging = tmp.newFolder("CaseVariantStaging");
        writeText(new File(caseVariantStaging, "Data/first.afa"), "first");
        writeText(new File(caseVariantStaging, "data/second.afa"), "second");
        GameListKt.applyModStagingToGameDirInternal(caseVariantStaging, gameDir, true, false, false);
        assertFalse(new File(gameDir, "BGM/b.ogg").exists());
        assertEquals("first", readText(GameListKt.resolveCaseInsensitiveDest(gameDir, "Data/first.afa", null)));
        assertEquals("second", readText(GameListKt.resolveCaseInsensitiveDest(gameDir, "Data/second.afa", null)));

        // Clean replace with target-matching uncommon extension file (playlist.txt inside wrapper dir)
        File txtModStaging = tmp.newFolder("TxtModStaging");
        writeText(new File(txtModStaging, "CustomPlaylistMod/playlist.txt"), "mod-playlist");
        GameListKt.applyModStagingToGameDirInternal(txtModStaging, gameDir, true, false, false);
        assertFalse(new File(gameDir, "Data/a.afa").exists());
        assertFalse(new File(gameDir, "BGM/b.ogg").exists());
        assertFalse(GameListKt.resolveCaseInsensitiveDest(gameDir, "Data/first.afa", null).exists());
        assertFalse(GameListKt.resolveCaseInsensitiveDest(gameDir, "Data/second.afa", null).exists());
        assertEquals("mod-playlist", readText(new File(gameDir, "playlist.txt")));
        assertTrue(Item.Companion.canRestoreVanillaDir(gameDir));

        // Incidental top-level readme.txt alongside wrapper/Custom.ain must NOT prevent descending
        // into wrapper/ even when targetDir already contains readme.txt.
        GameListKt.restoreVanillaFromModDir(gameDir);
        writeText(new File(gameDir, "readme.txt"), "vanilla-readme");
        File readmeAndWrapper = tmp.newFolder("ReadmeAndWrapperStaging");
        writeText(new File(readmeAndWrapper, "readme.txt"), "mod-readme");
        writeText(new File(readmeAndWrapper, "Patch/Custom.ain"), "mod-wrapped-ain");
        GameListKt.applyModStagingToGameDirInternal(readmeAndWrapper, gameDir, true, false, false);
        assertEquals("mod-wrapped-ain", readText(new File(gameDir, "Custom.ain")));
        assertFalse("Wrapper folder must be unwrapped", new File(gameDir, "Patch/Custom.ain").exists());
        assertEquals("Incidental outer readme must not overwrite vanilla readme",
                "vanilla-readme", readText(new File(gameDir, "readme.txt")));

        GameListKt.restoreVanillaFromModDir(gameDir);
        assertEquals("vanilla-ain", readText(new File(gameDir, "Custom.ain")));
        assertEquals("vanilla-playlist", readText(new File(gameDir, "playlist.txt")));
        assertFalse(Item.Companion.canRestoreVanillaDir(gameDir));
    }

    @Test
    public void junkOnlyAndLooseSaveDatArchivesDoNotWipeExistingMod() throws Exception {
        File gameDir = tmp.newFolder("DohnaProtectMod");
        writeText(new File(gameDir, "AliceStart.ini"), "GameName = \"Dohna Dohna\"\nCodeName = \"dohnadohna.ain\"\n");
        writeText(new File(gameDir, "dohnadohna.ain"), "vanilla-ain");

        // Install a valid MOD first
        File goodStaging = tmp.newFolder("GoodModStaging");
        writeText(new File(goodStaging, "dohnadohna.ain"), "active-mod-ain");
        writeText(new File(goodStaging, "ExtraMod.afa"), "active-mod-extra");
        GameListKt.applyModStagingToGameDirInternal(goodStaging, gameDir, true, false, false);
        assertEquals("active-mod-ain", readText(new File(gameDir, "dohnadohna.ain")));
        assertEquals("active-mod-extra", readText(new File(gameDir, "ExtraMod.afa")));

        // Junk-only archive must fail with mod_invalid_package and NOT wipe the active MOD!
        File junkStaging = tmp.newFolder("JunkStaging");
        writeText(new File(junkStaging, "readme.txt"), "not a mod");
        writeText(new File(junkStaging, "notes.md"), "instructions");
        GameList.InstallFailureException junkErr = assertThrows(
                GameList.InstallFailureException.class,
                () -> GameListKt.applyModStagingToGameDirInternal(junkStaging, gameDir, true, false, false)
        );
        assertEquals(R.string.mod_invalid_package, junkErr.getMsgId());
        assertEquals("active-mod-ain", readText(new File(gameDir, "dohnadohna.ain")));
        assertEquals("active-mod-extra", readText(new File(gameDir, "ExtraMod.afa")));
        assertTrue(Item.Companion.canRestoreVanillaDir(gameDir));

        // Loose System 3 save .dat files must NOT be accepted as MOD assets either
        File saveDatStaging = tmp.newFolder("SaveDatOnlyStaging");
        writeText(new File(saveDatStaging, "ASLEEP01.DAT"), "save");
        writeText(new File(saveDatStaging, "PSLEEP.DAT"), "save");
        writeText(new File(saveDatStaging, "msgskip.dat"), "save");
        writeText(new File(saveDatStaging, "keyfile.dat"), "save");
        writeText(new File(saveDatStaging, "key0104.dat"), "save");
        GameList.InstallFailureException saveErr = assertThrows(
                GameList.InstallFailureException.class,
                () -> GameListKt.applyModStagingToGameDirInternal(saveDatStaging, gameDir, true, false, false)
        );
        assertEquals(R.string.mod_invalid_package, saveErr.getMsgId());
        assertEquals("active-mod-ain", readText(new File(gameDir, "dohnadohna.ain")));
        assertEquals("active-mod-extra", readText(new File(gameDir, "ExtraMod.afa")));
    }

    @Test
    public void localOnlyGamePreservesCleanDisplayNameWithoutRance10VersionOrGroupMangling() throws Exception {
        File dohnaDir = tmp.newFolder("DohnaVersionClean");
        writeText(new File(dohnaDir, "AliceStart.ini"), "GameName = \"Dohna Dohna v1.03\"\nCodeName = \"dohnadohna.ain\"\n");
        writeText(new File(dohnaDir, "dohnadohna.ain"), "vanilla");

        assertEquals(
                "HardMode",
                OnlineInstaller.INSTANCE.inferLocalOverlayVersion("HardMode.zip", false, dohnaDir, false, false)
        );
        assertEquals(
                "HardMode_v1.2",
                OnlineInstaller.INSTANCE.inferLocalOverlayVersion("HardMode_v1.2.7z", false, dohnaDir, false, false)
        );
        assertEquals(
                "HardMode",
                OnlineInstaller.INSTANCE.inferLocalOverlayVersion("HardMode (1).rar", false, dohnaDir, false, false)
        );
        assertEquals("", OnlineInstaller.INSTANCE.inferModGroup("日不落测试.zip", dohnaDir));

        // Persisting local metadata on a local-only game must NOT rewrite to v1.2正式版 on read()
        InstalledModInfo written = new InstalledModInfo(
                "HardMode_v1.2", "HardMode_v1.2", -1, -1, "HardMode_v1.2.zip", "", "local", 123L,
                InstalledModInfo.KIND_MOD, ""
        );
        InstalledModInfo.Companion.write(dohnaDir, written);
        InstalledModInfo readBack = InstalledModInfo.Companion.read(dohnaDir);
        assertNotNull(readBack);
        assertEquals("HardMode_v1.2", readBack.getVersion());
        assertEquals("HardMode_v1.2", readBack.getBaseVersion());
        assertEquals("", readBack.getGroup());
    }

    @Test
    public void gameHubShowsModManagerAcrossAllEnginesAndModManagerHidesOnlineUiForLocalOnlyGames() throws Exception {
        Context appCtx = RuntimeEnvironment.getApplication();
        ShadowEnvironment.setExternalStorageState(android.os.Environment.MEDIA_MOUNTED);
        boolean prevOnlineEnabled = AppSettings.INSTANCE.isOnlineInstallEnabled(appCtx);
        AppSettings.INSTANCE.setOnlineInstallEnabled(appCtx, true);

        File gamesRoot = AppStorage.INSTANCE.gameRoots(appCtx).get(0);
        File dohnaDir = new File(gamesRoot, "AllModUiDohna");
        File rance04Dir = new File(gamesRoot, "AllModUiRance04");
        File rance1ClassicDir = new File(gamesRoot, "AllModUiRance1Classic");
        File customDir = new File(gamesRoot, "AllModUiCustom");

        try {
            writeText(new File(dohnaDir, "AliceStart.ini"), "GameName = \"Dohna Dohna\"\nCodeName = \"dohnadohna.ain\"\n");
            writeBytes(new File(dohnaDir, "dohnadohna.ain"), new byte[]{1});

            writeText(new File(rance04Dir, "System39.ini"), "GameName = \"Rance 4\"\n");
            writeBytes(new File(rance04Dir, "RANCE4SA.ALD"), new byte[]{1});

            writeBytes(new File(rance1ClassicDir, "ADISK.DAT"), new byte[]{1, 0, 2, 0});
            writeBytes(new File(rance1ClassicDir, "ACG.DAT"), new byte[]{1});
            writeText(new File(rance1ClassicDir, "system3.ini"), "game = rance\ntitle = Rance 1\n");

            writeText(new File(customDir, "AliceStart.ini"), "GameName = \"Homebrew Quest\"\nCodeName = \"Homebrew.ain\"\n");
            writeBytes(new File(customDir, "Homebrew.ain"), new byte[]{1});

            try (ActivityController<SettingsActivity> seedCtrl =
                         Robolectric.buildActivity(SettingsActivity.class).setup()) {
                LauncherActivity.Companion.obtainGameList(seedCtrl.get(), true);
            }

            String customGameId = GameCatalog.PREFIX_CUSTOM + customDir.getName();
            String[] hubGameIds = new String[]{
                    GameCatalog.ID_DOHNA_DOHNA,
                    GameCatalog.ID_RANCE04,
                    GameCatalog.ID_RANCE1CLASSIC,
                    customGameId
            };
            for (String gameId : hubGameIds) {
                Intent hubIntent = new Intent();
                hubIntent.putExtra(GameHubActivity.EXTRA_GAME_ID, gameId);
                try (ActivityController<GameHubActivity> ctrl =
                             Robolectric.buildActivity(GameHubActivity.class, hubIntent).setup()) {
                    GameHubActivity hub = ctrl.get();
                    Button modMgrBtn = hub.findViewById(R.id.btn_hub_mod_manager);
                    assertNotNull("btn_hub_mod_manager must exist for " + gameId, modMgrBtn);
                    assertEquals(
                            "btn_hub_mod_manager must be VISIBLE for " + gameId,
                            View.VISIBLE,
                            modMgrBtn.getVisibility()
                    );
                }
            }

            // ModManagerActivity for a local-only game with online install ENABLED:
            // must hide btn_mod_mgr_update, mod_mgr_group_tabs, and mod_mgr_empty_view,
            // while keeping btn_mod_mgr_local visible, enabled, and full-width (marginStart == 0).
            File[][] modManagerCases = new File[][]{
                    {dohnaDir},
                    {rance04Dir},
                    {rance1ClassicDir},
                    {customDir}
            };
            String[] modManagerIds = new String[]{
                    GameCatalog.ID_DOHNA_DOHNA,
                    GameCatalog.ID_RANCE04,
                    GameCatalog.ID_RANCE1CLASSIC,
                    customGameId
            };
            for (int i = 0; i < modManagerIds.length; i++) {
                Intent modIntent = new Intent();
                modIntent.putExtra(ModManagerActivity.EXTRA_GAME_ID, modManagerIds[i]);
                modIntent.putExtra(ModManagerActivity.EXTRA_GAME_PATH, modManagerCases[i][0].getPath());
                try (ActivityController<ModManagerActivity> ctrl =
                             Robolectric.buildActivity(ModManagerActivity.class, modIntent).setup()) {
                    ModManagerActivity activity = ctrl.get();
                    Button btnUpdate = activity.findViewById(R.id.btn_mod_mgr_update);
                    Button btnLocal = activity.findViewById(R.id.btn_mod_mgr_local);
                    LinearLayout groupTabs = activity.findViewById(R.id.mod_mgr_group_tabs);
                    TextView emptyView = activity.findViewById(R.id.mod_mgr_empty_view);

                    assertNotNull(btnUpdate);
                    assertNotNull(btnLocal);
                    assertNotNull(groupTabs);
                    assertNotNull(emptyView);

                    assertEquals("btn_mod_mgr_update must be GONE for " + modManagerIds[i],
                            View.GONE, btnUpdate.getVisibility());
                    assertEquals("mod_mgr_group_tabs must be GONE for " + modManagerIds[i],
                            View.GONE, groupTabs.getVisibility());
                    assertEquals("mod_mgr_empty_view must be GONE for " + modManagerIds[i],
                            View.GONE, emptyView.getVisibility());
                    assertEquals("btn_mod_mgr_local must be VISIBLE for " + modManagerIds[i],
                            View.VISIBLE, btnLocal.getVisibility());
                    assertTrue("btn_mod_mgr_local must be enabled for " + modManagerIds[i],
                            btnLocal.isEnabled());
                    ViewGroup.MarginLayoutParams lp = (ViewGroup.MarginLayoutParams) btnLocal.getLayoutParams();
                    assertEquals("btn_mod_mgr_local marginStart must be 0 when update button hidden",
                            0, lp.getMarginStart());
                }
            }
        } finally {
            AppSettings.INSTANCE.setOnlineInstallEnabled(appCtx, prevOnlineEnabled);
            deleteRecursively(dohnaDir);
            deleteRecursively(rance04Dir);
            deleteRecursively(rance1ClassicDir);
            deleteRecursively(customDir);
        }
    }
}
