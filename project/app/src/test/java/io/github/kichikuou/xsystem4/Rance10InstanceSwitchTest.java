package io.github.kichikuou.xsystem4;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.junit.Assert.fail;

import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.concurrent.CancellationException;
import java.util.concurrent.atomic.AtomicInteger;

public class Rance10InstanceSwitchTest {
    @Rule
    public TemporaryFolder tmp = new TemporaryFolder();

    @Test
    public void rance10SwitchDirectoryRowIsAlwaysVisibleWhenInstalled() {
        GameDescriptor r10 = GameCatalog.INSTANCE.descriptorForWithResolver(
                GameCatalog.ID_RANCE10, null, resId -> "Rance10");
        GameDescriptor sengoku = GameCatalog.INSTANCE.descriptorForWithResolver(
                GameCatalog.ID_SENGOKU_RANCE, null, resId -> "SengokuRance");
        GameDescriptor evenicle = GameCatalog.INSTANCE.descriptorForWithResolver(
                GameCatalog.ID_EVENICLE, null, resId -> "Evenicle");

        assertTrue(r10.getSupportsMultiInstance());
        assertTrue(sengoku.getSupportsMultiInstance());
        assertFalse(evenicle.getSupportsMultiInstance());

        assertFalse(GameHubActivity.Companion.shouldShowInstanceRow(r10, 0));
        assertTrue(GameHubActivity.Companion.shouldShowInstanceRow(r10, 1));
        assertTrue(GameHubActivity.Companion.shouldShowInstanceRow(r10, 2));

        assertFalse(GameHubActivity.Companion.shouldShowInstanceRow(sengoku, 0));
        assertTrue(GameHubActivity.Companion.shouldShowInstanceRow(sengoku, 1));
        assertTrue(GameHubActivity.Companion.shouldShowInstanceRow(sengoku, 2));

        assertFalse(GameHubActivity.Companion.shouldShowInstanceRow(evenicle, 0));
        assertFalse(GameHubActivity.Companion.shouldShowInstanceRow(evenicle, 1));
        assertTrue(GameHubActivity.Companion.shouldShowInstanceRow(evenicle, 2));
    }

    @Test
    public void suggestAndValidateDirectoryNamesHandleCollisionsAndIllegalInput() throws Exception {
        File root = tmp.newFolder("games");
        assertTrue(new File(root, "Rance10").mkdir());
        assertEquals("Rance10-1", Rance10InstanceManager.INSTANCE.suggestNextDirName(root, "Rance10"));

        assertTrue(new File(root, "rance10-1").mkdir());
        assertEquals("Rance10-2", Rance10InstanceManager.INSTANCE.suggestNextDirName(root, "Rance10"));

        Rance10InstanceManager.NameValidationResult validCn =
                Rance10InstanceManager.INSTANCE.validateDirName(root, "  Rance10-日不落  ");
        assertTrue(validCn.isValid());
        assertEquals("Rance10-日不落", validCn.getSanitizedName());
        assertNull(validCn.getError());

        assertEquals(Rance10InstanceManager.NameValidationError.EMPTY,
                Rance10InstanceManager.INSTANCE.validateDirName(root, "   ").getError());
        assertEquals(Rance10InstanceManager.NameValidationError.INVALID_CHARS,
                Rance10InstanceManager.INSTANCE.validateDirName(root, ".hidden").getError());
        assertEquals(Rance10InstanceManager.NameValidationError.INVALID_CHARS,
                Rance10InstanceManager.INSTANCE.validateDirName(root, "..").getError());
        assertEquals(Rance10InstanceManager.NameValidationError.INVALID_CHARS,
                Rance10InstanceManager.INSTANCE.validateDirName(root, "a/b").getError());
        assertEquals(Rance10InstanceManager.NameValidationError.INVALID_CHARS,
                Rance10InstanceManager.INSTANCE.validateDirName(root, "a:b").getError());
        assertEquals(Rance10InstanceManager.NameValidationError.ALREADY_EXISTS,
                Rance10InstanceManager.INSTANCE.validateDirName(root, "RANCE10-1").getError());
    }

    @Test
    public void cloneCleanVanillaStripsModFilesAndRestoresBackupsWithoutTouchingSource() throws Exception {
        File root = tmp.newFolder("storage");
        File src = new File(root, "Rance10");
        assertTrue(src.mkdir());

        byte[] vanillaAin = "VANILLA_AIN_BYTES".getBytes(StandardCharsets.UTF_8);
        byte[] modAin = "MODDED_AIN_BYTES_LONGER".getBytes(StandardCharsets.UTF_8);
        byte[] baseCg = "BASE_CG_DATA".getBytes(StandardCharsets.UTF_8);
        byte[] modCg = "LARGE_MOD_CG_SHOULD_BE_SKIPPED".getBytes(StandardCharsets.UTF_8);
        byte[] iniData = "GameName = \"Rance10\"\n".getBytes(StandardCharsets.UTF_8);

        Files.write(new File(src, "AliceStart.ini").toPath(), iniData);
        Files.write(new File(src, "Rance10.ain").toPath(), modAin);
        Files.write(new File(src, "Rance10.ain.vanilla.bak").toPath(), vanillaAin);
        Files.write(new File(src, "Rance10CG.afa").toPath(), baseCg);
        Files.write(new File(src, "Rance10MODCG.afa").toPath(), modCg);
        Files.write(new File(src, "AsraTest.ini").toPath(), "mod=1\n".getBytes(StandardCharsets.UTF_8));
        Files.write(new File(src, ".mod_version.json").toPath(),
                "{\"version\":\"v0.49\",\"group\":\"日不落\"}".getBytes(StandardCharsets.UTF_8));
        Files.write(new File(src, ".mod_installed_files.txt").toPath(),
                "Rance10MODCG.afa\nRance10.ain\n".getBytes(StandardCharsets.UTF_8));
        Files.write(new File(src, ".mod_apply_123.tmp").toPath(), new byte[]{1, 2, 3});
        Files.write(new File(src, "crash.log").toPath(),
                "Timestamp   : 2026-11-17 23:09:58\nCrash Type  : FATAL SIGNAL\n".getBytes(StandardCharsets.UTF_8));
        Files.write(new File(src, "crash_history.log").toPath(),
                "old crash history\n".getBytes(StandardCharsets.UTF_8));

        Rance10InstanceManager.CopyPlan cleanPlan =
                Rance10InstanceManager.INSTANCE.planCopy(src, true);
        assertTrue(cleanPlan.getCleanVanilla());
        assertEquals(3, cleanPlan.getFileCount());
        assertEquals(iniData.length + vanillaAin.length + baseCg.length, cleanPlan.getTotalBytes());

        File dst = Rance10InstanceManager.INSTANCE.executeCopy(
                cleanPlan, root, "Rance10-原版", 1024L * 1024L * 1024L, null,
                () -> kotlin.Unit.INSTANCE, (done, total, rel) -> kotlin.Unit.INSTANCE);

        assertEquals("Rance10-原版", dst.getName());
        assertArrayEquals(vanillaAin, Files.readAllBytes(new File(dst, "Rance10.ain").toPath()));
        assertArrayEquals(baseCg, Files.readAllBytes(new File(dst, "Rance10CG.afa").toPath()));
        assertFalse(new File(dst, "Rance10.ain.vanilla.bak").exists());
        assertFalse(new File(dst, "Rance10MODCG.afa").exists());
        assertFalse(new File(dst, "AsraTest.ini").exists());
        assertFalse(new File(dst, ".mod_version.json").exists());
        assertFalse(new File(dst, ".mod_installed_files.txt").exists());
        assertFalse(new File(dst, ".mod_apply_123.tmp").exists());
        assertFalse(new File(dst, "crash.log").exists());
        assertFalse(new File(dst, "crash_history.log").exists());
        assertFalse(Item.Companion.detectInstalledMod(dst, null));

        // Source MOD directory must remain untouched
        assertArrayEquals(modAin, Files.readAllBytes(new File(src, "Rance10.ain").toPath()));
        assertTrue(new File(src, "Rance10MODCG.afa").isFile());
        assertTrue(new File(src, "Rance10.ain.vanilla.bak").isFile());
        assertTrue(new File(src, "crash.log").isFile());
        assertTrue(new File(src, "crash_history.log").isFile());

        // Non-clean clone preserves MOD files & backups but still skips .tmp and stale crash logs
        Rance10InstanceManager.CopyPlan fullPlan =
                Rance10InstanceManager.INSTANCE.planCopy(src, false);
        assertFalse(fullPlan.getCleanVanilla());
        File dstMod = Rance10InstanceManager.INSTANCE.executeCopy(
                fullPlan, root, "Rance10-日不落", 1024L * 1024L * 1024L, null,
                () -> kotlin.Unit.INSTANCE, (done, total, rel) -> kotlin.Unit.INSTANCE);
        assertArrayEquals(modAin, Files.readAllBytes(new File(dstMod, "Rance10.ain").toPath()));
        assertTrue(new File(dstMod, "Rance10MODCG.afa").isFile());
        assertTrue(new File(dstMod, "Rance10.ain.vanilla.bak").isFile());
        assertFalse(new File(dstMod, ".mod_apply_123.tmp").exists());
        assertFalse(new File(dstMod, "crash.log").exists());
        assertFalse(new File(dstMod, "crash_history.log").exists());
    }

    @Test
    public void cloneChecksFreeSpaceAndCleansStagingOnCancelOrStaleStartup() throws Exception {
        File root = tmp.newFolder("storage2");
        File src = new File(root, "Rance10");
        assertTrue(src.mkdir());
        Files.write(new File(src, "AliceStart.ini").toPath(), "GameName = \"Rance10\"\n".getBytes(StandardCharsets.UTF_8));
        Files.write(new File(src, "Rance10.ain").toPath(), new byte[1024]);

        Rance10InstanceManager.CopyPlan plan = Rance10InstanceManager.INSTANCE.planCopy(src, false);

        // Insufficient space fails before creating target
        try {
            Rance10InstanceManager.INSTANCE.executeCopy(
                    plan, root, "Rance10-NoSpace", 1024L, null,
                    () -> kotlin.Unit.INSTANCE, (d, t, r) -> kotlin.Unit.INSTANCE);
            fail("Expected InstallFailureException for low space");
        } catch (Exception e) {
            assertTrue("Expected InstallFailureException, got: " + e,
                    e instanceof GameList.InstallFailureException);
            assertEquals(R.string.hub_create_instance_no_space,
                    ((GameList.InstallFailureException) e).getMsgId());
        }
        assertFalse(new File(root, "Rance10-NoSpace").exists());

        // Cancellation cleans staging dir completely
        AtomicInteger checks = new AtomicInteger(0);
        try {
            Rance10InstanceManager.INSTANCE.executeCopy(
                    plan, root, "Rance10-Cancelled", 1024L * 1024L * 1024L, null,
                    () -> {
                        if (checks.incrementAndGet() >= 2) {
                            throw new CancellationException("cancelled");
                        }
                        return kotlin.Unit.INSTANCE;
                    }, (d, t, r) -> kotlin.Unit.INSTANCE);
            fail("Expected CancellationException");
        } catch (CancellationException expected) {
        }
        assertFalse(new File(root, "Rance10-Cancelled").exists());
        for (File child : root.listFiles()) {
            assertFalse("Leftover clone staging: " + child.getName(),
                    child.getName().startsWith(Rance10InstanceManager.CLONE_STAGING_PREFIX));
        }

        // Stale staging cleanup removes only .clone_rance10_* dirs
        File stale = new File(root, Rance10InstanceManager.CLONE_STAGING_PREFIX + "deadbeef");
        assertTrue(stale.mkdir());
        Files.write(new File(stale, "partial.bin").toPath(), new byte[]{1});
        Rance10InstanceManager.INSTANCE.cleanupStaleCloneStaging(root);
        assertFalse(stale.exists());
        assertTrue(src.isDirectory());

        // Active staging dir registered during copy must NEVER be deleted by another GameList's cleanup
        File[] observedStaging = new File[1];
        File safeClone = Rance10InstanceManager.INSTANCE.executeCopy(
                plan, root, "Rance10-Protected", 1024L * 1024L * 1024L,
                staged -> {
                    observedStaging[0] = staged;
                    Rance10InstanceManager.INSTANCE.cleanupStaleCloneStaging(root);
                    assertTrue("Active staging dir must survive concurrent cleanup", staged.isDirectory());
                    return kotlin.Unit.INSTANCE;
                },
                () -> kotlin.Unit.INSTANCE,
                (d, t, r) -> kotlin.Unit.INSTANCE);
        assertNotNull(observedStaging[0]);
        assertTrue(safeClone.isDirectory());
        assertTrue(new File(safeClone, "Rance10.ain").isFile());

        // Cancellation winning right after renameTo(finalDir) must remove the finalized directory
        AtomicInteger postCommitChecks = new AtomicInteger(0);
        boolean[] sawCommit = new boolean[1];
        try {
            Rance10InstanceManager.INSTANCE.executeCopy(
                    plan, root, "Rance10-LateCancel", 1024L * 1024L * 1024L,
                    null,
                    () -> {
                        if (sawCommit[0]) {
                            throw new CancellationException("late cancel after commit");
                        }
                        postCommitChecks.incrementAndGet();
                        return kotlin.Unit.INSTANCE;
                    },
                    (d, t, r) -> kotlin.Unit.INSTANCE,
                    java.util.Collections.emptyList(),
                    committed -> {
                        sawCommit[0] = true;
                        return kotlin.Unit.INSTANCE;
                    });
            fail("Expected CancellationException after commit");
        } catch (CancellationException expected) {
        }
        assertTrue(sawCommit[0]);
        assertFalse("Late-cancelled committed dir must be removed",
                new File(root, "Rance10-LateCancel").exists());
    }

    @Test
    public void crossVolumeNameCollisionAndLocalizedGamepadProfileKeysAreIsolated() throws Exception {
        File vol1 = tmp.newFolder("vol1");
        assertTrue(new File(vol1, "Rance10").mkdir());
        // Name used on another storage volume is rejected & skipped by suggestNextDirName
        java.util.List<String> otherVolumeNames = java.util.Arrays.asList("Rance10-1", "Rance10-Custom");
        assertEquals("Rance10-2",
                Rance10InstanceManager.INSTANCE.suggestNextDirName(vol1, "Rance10", otherVolumeNames));
        assertEquals(Rance10InstanceManager.NameValidationError.ALREADY_EXISTS,
                Rance10InstanceManager.INSTANCE.validateDirName(vol1, "rance10-custom", otherVolumeNames).getError());

        // Localized copy names must not collide in GamepadBridge profile keys, and keys must be idempotent
        String keyVanilla = GamepadBridge.INSTANCE.normalizeGameProfileKey("Rance10-原版");
        String keyJp = GamepadBridge.INSTANCE.normalizeGameProfileKey("Rance10-日版");
        String keyAscii = GamepadBridge.INSTANCE.normalizeGameProfileKey("Rance10-1");
        assertNotNull(keyVanilla);
        assertNotNull(keyJp);
        assertEquals("Rance10-1", keyAscii);
        assertFalse("Localized keys must not collide: " + keyVanilla, keyVanilla.equals(keyJp));
        assertEquals(keyVanilla, GamepadBridge.INSTANCE.normalizeGameProfileKey(keyVanilla));
        assertEquals(keyJp, GamepadBridge.INSTANCE.normalizeGameProfileKey(keyJp));
    }

    @Test
    public void sengokuRanceCloneCleanVanillaAndIsolatedSaveDirs() throws Exception {
        File root = tmp.newFolder("sr_storage");
        File savesRoot = tmp.newFolder("sr_saves");
        File src = new File(root, "SengokuRance");
        assertTrue(src.mkdir());

        byte[] vanillaIni = "GameName = \"战国兰斯中文版\"\nCodeName = \"AliceCN.ain\"\nSaveFolder = \"SaveData\"\n"
                .getBytes(StandardCharsets.UTF_8);
        byte[] dsrIni = "GameName = \"大战国兰斯 CN Ver.\"\nCodeName = \"戦国ランス.ain\"\nSaveFolder = \"SaveDataDSR\"\n"
                .getBytes(StandardCharsets.UTF_8);
        byte[] vanillaAin = "ALICE_CN_AIN".getBytes(StandardCharsets.UTF_8);
        byte[] vanillaGa = "VANILLA_GA_753MB".getBytes(StandardCharsets.UTF_8);
        byte[] dsrGa = "DSR_GA_196KB".getBytes(StandardCharsets.UTF_8);
        byte[] dsrGm = "DSR_GM_988MB".getBytes(StandardCharsets.UTF_8);
        byte[] dsrAin = "DSR_AIN".getBytes(StandardCharsets.UTF_8);
        byte[] vanillaPic = "VANILLA_NSPIC".getBytes(StandardCharsets.UTF_8);
        byte[] dsrPic = "DSR_NSPIC".getBytes(StandardCharsets.UTF_8);

        Files.write(new File(src, "System40.ini").toPath(), dsrIni);
        Files.write(new File(src, "System40.ini.vanilla.bak").toPath(), vanillaIni);
        Files.write(new File(src, "AliceCN.ain").toPath(), vanillaAin);
        Files.write(new File(src, "戦国ランスGA.ald").toPath(), dsrGa);
        Files.write(new File(src, "戦国ランスGA.ald.vanilla.bak").toPath(), vanillaGa);
        Files.write(new File(src, "戦国ランスGM.ald").toPath(), dsrGm);
        Files.write(new File(src, "戦国ランス.ain").toPath(), dsrAin);
        File nsPicDir = new File(src, "NSPic");
        File nsPicDsrDir = new File(src, "NSPicDSR");
        assertTrue(nsPicDir.mkdirs());
        assertTrue(nsPicDsrDir.mkdirs());
        Files.write(new File(nsPicDir, "cg10079.QNT").toPath(), vanillaPic);
        Files.write(new File(nsPicDsrDir, "cg10079.qnt").toPath(), dsrPic);
        Files.write(new File(src, ".mod_version.json").toPath(),
                "{\"version\":\"v1.0正式版\",\"group\":\"大战国兰斯MOD\"}".getBytes(StandardCharsets.UTF_8));
        Files.write(new File(src, ".mod_installed_files.txt").toPath(),
                "戦国ランスGM.ald\n戦国ランス.ain\nNSPicDSR/cg10079.qnt\n".getBytes(StandardCharsets.UTF_8));

        assertEquals("SengokuRance-1", Rance10InstanceManager.INSTANCE.suggestNextDirName(root, "SengokuRance"));

        // Reserved Dai Sengoku save suffix must be rejected so vanilla clones never share MOD saves
        assertEquals(Rance10InstanceManager.NameValidationError.INVALID_CHARS,
                Rance10InstanceManager.INSTANCE.validateDirName(root, "SengokuRance__SaveDataDSR").getError());
        assertEquals(Rance10InstanceManager.NameValidationError.INVALID_CHARS,
                Rance10InstanceManager.INSTANCE.validateDirName(root, "MyCopy__savedatadsr").getError());
        assertEquals(Rance10InstanceManager.NameValidationError.ALREADY_EXISTS,
                Rance10InstanceManager.INSTANCE.validateDirName(
                        root, "LegacySR", java.util.Collections.singletonList("LegacySR__SaveDataDSR")).getError());

        // Journaled Dai Sengoku source is cleanly restorable to vanilla
        assertTrue(Rance10InstanceManager.INSTANCE.canCloneCleanVanilla(src));

        // Clean vanilla clone strips Dai Sengoku MOD files & NSPicDSR and restores vanilla backups
        Rance10InstanceManager.CopyPlan cleanPlan = Rance10InstanceManager.INSTANCE.planCopy(src, true);
        assertTrue(cleanPlan.getCleanVanilla());
        File vanillaClone = Rance10InstanceManager.INSTANCE.executeCopy(
                cleanPlan, root, "SengokuRance-原版", 1024L * 1024L * 1024L, null,
                () -> kotlin.Unit.INSTANCE, (d, t, r) -> kotlin.Unit.INSTANCE);
        assertArrayEquals(vanillaIni, Files.readAllBytes(new File(vanillaClone, "System40.ini").toPath()));
        assertArrayEquals(vanillaGa, Files.readAllBytes(new File(vanillaClone, "戦国ランスGA.ald").toPath()));
        assertArrayEquals(vanillaAin, Files.readAllBytes(new File(vanillaClone, "AliceCN.ain").toPath()));
        assertArrayEquals(vanillaPic, Files.readAllBytes(new File(vanillaClone, "NSPic/cg10079.QNT").toPath()));
        assertFalse(new File(vanillaClone, "戦国ランスGM.ald").exists());
        assertFalse(new File(vanillaClone, "戦国ランス.ain").exists());
        assertFalse(new File(vanillaClone, "NSPicDSR").exists());
        assertFalse(new File(vanillaClone, "戦国ランスGA.ald.vanilla.bak").exists());
        assertFalse(Item.Companion.detectInstalledMod(vanillaClone, null));
        assertEquals(GameCatalog.ID_SENGOKU_RANCE, GameCatalog.INSTANCE.classifyGameRootDir(vanillaClone));
        assertEquals("SengokuRance-原版",
                Item.Companion.resolveSaveDir(savesRoot, vanillaClone, null).getName());

        // Full MOD clone keeps Dai Sengoku files and gets its own isolated __SaveDataDSR save directory
        Rance10InstanceManager.CopyPlan fullPlan = Rance10InstanceManager.INSTANCE.planCopy(src, false);
        File dsrClone = Rance10InstanceManager.INSTANCE.executeCopy(
                fullPlan, root, "SengokuRance-Reboot", 1024L * 1024L * 1024L, null,
                () -> kotlin.Unit.INSTANCE, (d, t, r) -> kotlin.Unit.INSTANCE);
        assertArrayEquals(dsrGm, Files.readAllBytes(new File(dsrClone, "戦国ランスGM.ald").toPath()));
        assertArrayEquals(dsrPic, Files.readAllBytes(new File(dsrClone, "NSPicDSR/cg10079.qnt").toPath()));
        assertTrue(Item.Companion.detectInstalledMod(dsrClone, null));
        assertEquals(GameCatalog.ID_SENGOKU_RANCE, GameCatalog.INSTANCE.classifyGameRootDir(dsrClone));
        assertEquals("SengokuRance-Reboot" + Item.DAISENGOKU_SAVE_DIR_SUFFIX,
                Item.Companion.resolveSaveDir(savesRoot, dsrClone, null).getName());

        // Source MOD directory remains untouched
        assertArrayEquals(dsrGa, Files.readAllBytes(new File(src, "戦国ランスGA.ald").toPath()));
        assertTrue(new File(src, "戦国ランスGM.ald").isFile());

        // Backup-only Dai Sengoku source WITHOUT .mod_installed_files.txt must NOT claim clean vanilla clone
        File backupOnly = new File(root, "SengokuRance-BackupOnly");
        assertTrue(backupOnly.mkdir());
        Files.write(new File(backupOnly, "System40.ini").toPath(), dsrIni);
        Files.write(new File(backupOnly, "System40.ini.vanilla.bak").toPath(), vanillaIni);
        Files.write(new File(backupOnly, "AliceCN.ain").toPath(), vanillaAin);
        Files.write(new File(backupOnly, "戦国ランス.ain").toPath(), dsrAin);
        Files.write(new File(backupOnly, "戦国ランスGA.ald").toPath(), dsrGa);
        Files.write(new File(backupOnly, "戦国ランスGA.ald.vanilla.bak").toPath(), vanillaGa);
        assertTrue(Item.Companion.canRestoreVanillaDir(backupOnly));
        assertFalse(Rance10InstanceManager.INSTANCE.canCloneCleanVanilla(backupOnly));
        assertFalse(Rance10InstanceManager.INSTANCE.planCopy(backupOnly, true).getCleanVanilla());

        // Dai Sengoku GM.ald aliases without metadata or MOD INI are still detected as MOD
        for (String gmAlias : new String[]{"战国兰斯GM.ald", "Rance7GM.ald", "AliceCNGM.ald"}) {
            File aliasDir = new File(root, "SR_" + gmAlias);
            assertTrue(aliasDir.mkdir());
            Files.write(new File(aliasDir, "System40.ini").toPath(), vanillaIni);
            Files.write(new File(aliasDir, gmAlias).toPath(), dsrGm);
            assertTrue("Expected MOD detection for " + gmAlias, Item.Companion.detectInstalledMod(aliasDir, null));
        }
    }
}
