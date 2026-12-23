package io.github.kichikuou.xsystem4;

import android.Manifest;
import android.app.Activity;
import android.app.AppOpsManager;
import android.content.ContentProvider;
import android.content.ContentValues;
import android.content.Context;
import android.content.pm.ProviderInfo;
import android.database.Cursor;
import android.net.Uri;
import android.os.Environment;
import android.os.ParcelFileDescriptor;

import org.robolectric.shadows.ShadowContentResolver;

import java.io.FileNotFoundException;
import java.io.OutputStream;

import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.Shadows;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowEnvironment;
import org.robolectric.shadows.ShadowToast;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.nio.file.attribute.FileTime;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Set;

import kotlin.Unit;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
public class AppStorageTest {
    @Rule
    public final TemporaryFolder tmp = new TemporaryFolder();

    private static void write(File file, String value) throws IOException {
        Files.createDirectories(file.getParentFile().toPath());
        Files.write(file.toPath(), value.getBytes(StandardCharsets.UTF_8));
    }

    private static String read(File file) throws IOException {
        return new String(Files.readAllBytes(file.toPath()), StandardCharsets.UTF_8);
    }

    private static void setStorageAccess(Context context, int mode) {
        Shadows.shadowOf(context.getSystemService(AppOpsManager.class)).setMode(
                "android:manage_external_storage",
                context.getApplicationInfo().uid, context.getPackageName(), mode);
    }

    private Context manualContext() throws IOException {
        Context context = RuntimeEnvironment.getApplication();
        File volume = tmp.newFolder();
        ShadowEnvironment.setExternalStorageDirectory(volume.toPath());
        ShadowEnvironment.setExternalStorageState(Environment.MEDIA_MOUNTED);
        setStorageAccess(context, AppOpsManager.MODE_ALLOWED);
        AppSettings.INSTANCE.setPublicStorageDirectory(context, new File(volume, "MyLibrary").getPath());
        AppSettings.INSTANCE.setPublicStorage(context, false);
        return context;
    }

    @Test
    public void manualMigrationRoundTripsManagedDataWithoutMovingUnrelatedFiles() throws IOException {
        Context context = manualContext();
        AppStorage storage = AppStorage.INSTANCE;
        File game = new File(storage.privateGamesPath(context), "Example");
        File other = new File(game.getParentFile(), "Pictures/keep.png");
        File shared = storage.sharedStorageDirectory(context);
        File save = new File(context.getFilesDir(), "saves/Example/slot.asd");
        File backup = new File(context.getFilesDir(), "save_backups/Example/slot.bak");
        write(new File(game, "System40.ini"), "[System]");
        write(new File(game, ".mods/data"), "mod");
        write(new File(game, "Example.ain"), "game");
        write(other, "keep");
        write(save, "slot");
        write(backup, "backup");
        List<Integer> amounts = new ArrayList<>();
        assertEquals(R.string.manual_storage_done, storage.migrateManually(context, true, p -> {
            amounts.add(p.getPercent());
            return Unit.INSTANCE;
        }).getMessage());
        assertEquals(Integer.valueOf(100), amounts.get(amounts.size() - 1));
        assertEquals(shared, storage.publicRoot(context));
        assertEquals("game", read(new File(shared, "games/Example/Example.ain")));
        assertEquals("mod", read(new File(shared, "games/Example/.mods/data")));
        assertEquals("slot", read(new File(storage.saveDir(context, "Example"), "slot.asd")));
        assertEquals("backup", read(new File(storage.backupDir(context, "Example"), "slot.bak")));
        assertFalse(game.exists());
        assertFalse(save.exists());
        assertFalse(backup.exists());
        assertEquals("keep", read(other));
        File publicGame = new File(shared, "games/Example");
        assertEquals(publicGame.getPath(), storage.resolveGamePath(context, game.getPath()));
        assertEquals(R.string.manual_storage_done, storage.migrateManually(context, false, p -> Unit.INSTANCE).getMessage());
        assertNull(storage.publicRoot(context));
        assertEquals(game.getPath(), storage.resolveGamePath(context, publicGame.getPath()));
        assertEquals("mod", read(new File(game, ".mods/data")));
        assertEquals("slot", read(save));
        assertEquals("backup", read(backup));
        assertFalse(publicGame.exists());
        assertFalse(storage.needsPublicStoragePreparation(context, false));
    }

    @Test
    public void manualConflictStopsBatchAndIdenticalRetryDoesNotOverwrite() throws IOException {
        Context context = manualContext();
        AppStorage storage = AppStorage.INSTANCE;
        File src = new File(context.getFilesDir(), "saves/Example/slot.asd");
        File target = new File(storage.sharedStorageDirectory(context), "saves/Example/slot.asd");
        File second = new File(context.getFilesDir(), "saves/Second/data");
        write(src, "left");
        write(target, "diff");
        write(second, "safe");
        assertEquals(R.string.manual_storage_conflict, storage.migrateManually(context, true, p -> Unit.INSTANCE).getMessage());
        assertEquals("left", read(src));
        assertEquals("diff", read(target));
        assertEquals("safe", read(second));
        assertFalse(AppSettings.INSTANCE.prefersPublicStorage(context));
        write(target, "left");
        assertEquals(R.string.manual_storage_done, storage.migrateManually(context, true, p -> Unit.INSTANCE).getMessage());
        assertFalse(src.exists());
        assertEquals("left", read(target));
        assertEquals(R.string.manual_storage_empty, storage.migrateManually(context, true, p -> Unit.INSTANCE).getMessage());
    }

    @Test
    public void manualMigrationKeepsAnOriginalEditedAfterPublication() throws IOException {
        Context context = manualContext();
        AppStorage storage = AppStorage.INSTANCE;
        File original = new File(context.getFilesDir(), "saves/Example/slot.asd");
        File copy = new File(storage.sharedStorageDirectory(context), "saves/Example/slot.asd");
        write(original, "old");
        AppStorage.ManualResult result = storage.migrateManually(context, true, progress -> {
            if (progress.getPercent() == 90 && copy.exists()) {
                try {
                    write(original, "new");
                } catch (IOException e) {
                    throw new AssertionError(e);
                }
            }
            return Unit.INSTANCE;
        });
        assertEquals(R.string.manual_storage_retained, result.getMessage());
        assertEquals("new", read(original));
        assertEquals("old", read(copy));
    }

    @Test
    public void manualMoveRejectsLinksAndDeniedStorageBeforeDeletingSources() throws IOException {
        Context context = manualContext();
        AppStorage storage = AppStorage.INSTANCE;
        File src = new File(context.getFilesDir(), "saves/Example/slot.asd");
        write(src, "slot");
        setStorageAccess(context, AppOpsManager.MODE_IGNORED);
        assertEquals(R.string.manual_storage_unavailable, storage.migrateManually(context, true, p -> Unit.INSTANCE).getMessage());
        setStorageAccess(context, AppOpsManager.MODE_ALLOWED);
        File outside = tmp.newFolder();
        File shared = storage.sharedStorageDirectory(context);
        assertTrue(shared.mkdirs());
        Files.createSymbolicLink(new File(shared, "saves").toPath(), outside.toPath());
        assertEquals(R.string.manual_storage_unavailable, storage.migrateManually(context, true, p -> Unit.INSTANCE).getMessage());
        assertEquals("slot", read(src));
        assertEquals(0, outside.list().length);
    }

    @Test
    public void migrationReportsCurrentItemAndIntermediatePercent() throws IOException {
        Context context = RuntimeEnvironment.getApplication();
        File volume = tmp.newFolder();
        ShadowEnvironment.setExternalStorageDirectory(volume.toPath());
        ShadowEnvironment.setExternalStorageState(Environment.MEDIA_MOUNTED);
        setStorageAccess(context, AppOpsManager.MODE_ALLOWED);
        AppSettings.INSTANCE.setPublicStorage(context, true);
        File original = new File(context.getFilesDir(), "saves/LegacyGame/slot.asd");
        File shared = new File(volume, "AliceHub/saves/LegacyGame/slot.asd");
        byte[] data = new byte[128 * 1024];
        Files.createDirectories(original.getParentFile().toPath());
        Files.createDirectories(shared.getParentFile().toPath());
        Files.write(original.toPath(), data);
        Files.write(shared.toPath(), data);
        List<Integer> percentages = new ArrayList<>();

        assertTrue(AppStorage.INSTANCE.preparePublicStorage(context, status -> {
            assertEquals("LegacyGame", status.getItemName());
            percentages.add(status.getPercent());
            return Unit.INSTANCE;
        }));
        assertEquals(Integer.valueOf(0), percentages.get(0));
        assertTrue(percentages.stream().anyMatch(percent -> percent > 0 && percent < 100));
        assertEquals(Integer.valueOf(100), percentages.get(percentages.size() - 1));
        assertFalse(original.exists());
        assertTrue(shared.isFile());
    }

    @Test
    public void permissionGatesMigrationAndNewInstalls() throws IOException {
        Context context = RuntimeEnvironment.getApplication();
        File volume = tmp.newFolder();
        ShadowEnvironment.setExternalStorageDirectory(volume.toPath());
        ShadowEnvironment.setExternalStorageState(Environment.MEDIA_MOUNTED);
        File legacyGame = new File(context.getExternalFilesDir(null), "Game");
        ShadowEnvironment.setExternalStorageState(legacyGame.getParentFile(), Environment.MEDIA_MOUNTED);
        File legacySave = new File(context.getFilesDir(), "saves/Game");
        File legacyBackup = new File(context.getFilesDir(), "save_backups/Game");
        write(new File(legacyGame, "Game.ain"), "game");
        write(new File(legacySave, "SaveData/save.asd"), "save");
        write(new File(legacyBackup, "backup.zip"), "backup");
        System4BootEntry.setSelectedEntry(context, legacyGame, "System40.ini");

        AppStorage storage = AppStorage.INSTANCE;
        setStorageAccess(context, AppOpsManager.MODE_ALLOWED);
        assertFalse(AppSettings.INSTANCE.isOnboardingComplete(context));
        assertFalse(storage.needsPublicStoragePreparation(context));
        assertTrue(storage.preparePublicStorage(context));
        assertEquals(legacyGame.getPath(), storage.resolveGamePath(context, legacyGame.getPath()));
        assertEquals("save", read(new File(storage.saveDir(context, "Game"), "SaveData/save.asd")));
        assertEquals("backup", read(new File(storage.backupDir(context, "Game"), "backup.zip")));
        assertEquals("System40.ini", System4BootEntry.getSelectedEntry(context, legacyGame));
        assertFalse(new File(volume, "AliceHub").exists());

        AppSettings.INSTANCE.setPublicStorage(context, true);
        setStorageAccess(context, AppOpsManager.MODE_IGNORED);
        assertEquals(legacyGame.getParentFile(), storage.gameRoots(context).get(0));
        assertEquals(legacySave, storage.saveDir(context, "Game"));
        assertTrue(storage.preparePublicStorage(context));
        assertTrue(legacyGame.isDirectory());
        assertFalse(new File(volume, "AliceHub").exists());

        setStorageAccess(context, AppOpsManager.MODE_ALLOWED);
        assertTrue(storage.needsPublicStoragePreparation(context));
        assertTrue(storage.preparePublicStorage(context));
        assertFalse(storage.needsPublicStoragePreparation(context));
        File publicGames = new File(volume, "AliceHub/games");
        File publicGame = new File(publicGames, "Game");
        File publicSave = new File(volume, "AliceHub/saves/Game");
        assertEquals(publicGames, storage.gameRoots(context).get(0));
        assertFalse(publicGame.exists());
        assertEquals("game", read(new File(legacyGame, "Game.ain")));
        assertEquals(publicSave, storage.saveDir(context, "Game"));
        assertEquals("save", read(new File(publicSave, "SaveData/save.asd")));
        assertEquals("backup", read(new File(storage.backupDir(context, "Game"), "backup.zip")));
        assertTrue(legacyGame.isDirectory());
        assertFalse(legacySave.exists());
        assertFalse(legacyBackup.exists());
        assertEquals(legacyGame.getPath(), storage.resolveGamePath(context, legacyGame.getPath()));
        assertEquals(new File(publicSave, "SaveData/save.asd").getPath(),
                storage.resolveSavePath(context, new File(legacySave, "SaveData/save.asd").getPath()));
        assertEquals("System40.ini", System4BootEntry.getSelectedEntry(context, legacyGame));
        assertTrue(storage.preparePublicStorage(context));
        assertTrue(new File(volume, "AliceHub/save_backups").renameTo(new File(volume, "backup-on-hold")));
        assertTrue(storage.needsPublicStoragePreparation(context));
        assertTrue(storage.preparePublicStorage(context));
        assertFalse(storage.needsPublicStoragePreparation(context));

        setStorageAccess(context, AppOpsManager.MODE_IGNORED);
        assertEquals(legacyGame.getParentFile(), storage.gameRoots(context).get(0));
        assertEquals(legacySave, storage.saveDir(context, "Game"));
        assertEquals(legacyGame.getPath(), storage.resolveGamePath(context, legacyGame.getPath()));
        assertTrue(publicSave.isDirectory());
        String sharedSavePath = new File(publicSave, "SaveData/save.asd").getPath();
        String privateSavePath = new File(legacySave, "SaveData/save.asd").getPath();
        assertEquals(privateSavePath, storage.resolveSavePath(context, sharedSavePath, true));
        assertEquals(sharedSavePath, storage.resolveSavePath(context, sharedSavePath));
        setStorageAccess(context, AppOpsManager.MODE_ALLOWED);
        assertEquals(sharedSavePath, storage.resolveSavePath(context, sharedSavePath, true));
        assertFalse(storage.needsPublicStoragePreparation(context));
        AppSettings.INSTANCE.setPublicStorage(context, false);
        assertFalse(storage.needsPublicStoragePreparation(context));
        assertEquals(legacyGame.getParentFile(), storage.gameRoots(context).get(0));
        assertEquals(legacySave, storage.saveDir(context, "Game"));
        assertEquals(privateSavePath, storage.resolveSavePath(context, sharedSavePath, true));
        assertEquals("save", read(new File(sharedSavePath)));
    }

    @Test
    public void gameLibraryPrefersLegacyCopyAndStillListsNewSharedGames() throws IOException {
        Context context = RuntimeEnvironment.getApplication();
        File volume = tmp.newFolder();
        ShadowEnvironment.setExternalStorageDirectory(volume.toPath());
        ShadowEnvironment.setExternalStorageState(Environment.MEDIA_MOUNTED);
        setStorageAccess(context, AppOpsManager.MODE_ALLOWED);
        AppSettings.INSTANCE.setPublicStorage(context, true);
        AppStorage storage = AppStorage.INSTANCE;
        assertTrue(storage.preparePublicStorage(context));
        File publicGames = new File(volume, "AliceHub/games");
        File legacyGame = new File(context.getFilesDir(), "games/Rance");
        File duplicate = new File(publicGames, "rance");
        File newGame = new File(publicGames, "Other");
        for (File directory : new File[] {legacyGame, duplicate, newGame}) {
            write(new File(directory, "System40.ini"), "GameName=Test");
        }
        assertEquals(publicGames, storage.gameRoots(context).get(0));
        assertTrue(storage.privateGameNamesForInstall(context, publicGames).contains("rance"));
        try (org.robolectric.android.controller.ActivityController<Activity> controller =
                     Robolectric.buildActivity(Activity.class).setup()) {
            GameList games = new GameList(controller.get());
            try {
                List<File> listed = new ArrayList<>();
                for (int i = 0; i < games.getSize(); i++) listed.add(games.get(i).getPath());
                assertTrue(listed.contains(legacyGame));
                assertTrue(listed.contains(newGame));
                assertFalse(listed.contains(duplicate));
            } finally {
                games.close();
            }
        }
    }

    @Test
    public void interruptedStagingAndEmptyPrivateSaveDoNotHideSharedData() throws IOException {
        Context context = RuntimeEnvironment.getApplication();
        File volume = tmp.newFolder();
        ShadowEnvironment.setExternalStorageDirectory(volume.toPath());
        ShadowEnvironment.setExternalStorageState(Environment.MEDIA_MOUNTED);
        setStorageAccess(context, AppOpsManager.MODE_ALLOWED);
        AppSettings.INSTANCE.setPublicStorage(context, true);
        AppStorage storage = AppStorage.INSTANCE;
        File legacySave = new File(context.getFilesDir(), "saves/Game");
        assertTrue(legacySave.mkdirs());
        File sharedSave = new File(volume, "AliceHub/saves/Game");
        write(new File(sharedSave, "slot.asd"), "shared");
        File manualPartial = new File(context.getFilesDir(), "saves/.alicehub-migration-abandoned/data/slot.asd");
        write(manualPartial, "unfinished");
        File staging = new File(volume, "AliceHub/games/.alicehub-migration-abandoned");
        write(new File(staging, "data/partial.ain"), "partial");
        context.getSharedPreferences("public_storage_paths", Context.MODE_PRIVATE).edit()
                .putString("active_staging", staging.getAbsolutePath()).commit();
        File unrelated = new File(volume, "AliceHub/games/.alicehub-migration-user-copy/data/backup.ain");
        write(unrelated, "keep");

        assertEquals(sharedSave, storage.saveDir(context, "Game"));
        assertTrue(storage.preparePublicStorage(context));
        assertFalse(staging.exists());
        assertEquals("unfinished", read(manualPartial));
        assertFalse(new File(volume, "AliceHub/saves/.alicehub-migration-abandoned").exists());
        assertFalse(storage.needsPublicStoragePreparation(context, false));
        assertEquals("keep", read(unrelated));
        assertFalse(legacySave.exists());
        assertEquals("shared", read(new File(storage.saveDir(context, "Game"), "slot.asd")));
    }

    @Test
    public void sharedSaveDocumentCheckUsesProviderVolumeAndPathBoundaries() throws IOException {
        Context context = RuntimeEnvironment.getApplication();
        ShadowEnvironment.setExternalStorageDirectory(tmp.newFolder().toPath());
        String provider = "content://com.android.externalstorage.documents/";
        AppStorage storage = AppStorage.INSTANCE;
        assertTrue(storage.isSharedSaveDocument(context, Uri.parse(provider + "tree/primary%3AAliceHub%2Fsaves"), true));
        assertTrue(storage.isSharedSaveDocument(context, Uri.parse(provider +
                "tree/primary%3AAliceHub/document/primary%3AAliceHub%2Fsaves%2FGame%2Fslot.asd"), false));
        assertFalse(storage.isSharedSaveDocument(context, Uri.parse(provider + "tree/primary%3AAliceHub%2Fsaves-copy"), true));
        assertFalse(storage.isSharedSaveDocument(context, Uri.parse(provider + "tree/AB12-3456%3AAliceHub%2Fsaves"), true));
    }

    @Test
    public void conflictLeavesBothVersionsAndCanBeRetried() throws IOException {
        File legacy = new File(tmp.newFolder(), "Game");
        File shared = new File(tmp.newFolder(), "Game");
        write(new File(legacy, "slot.asd"), "old");
        write(new File(shared, "slot.asd"), "new");

        assertFalse(AppStorage.migrateEntry(legacy, shared));
        assertEquals("old", read(new File(legacy, "slot.asd")));
        assertEquals("new", read(new File(shared, "slot.asd")));

        write(new File(shared, "slot.asd"), "old");
        assertTrue(AppStorage.migrateEntry(legacy, shared));
        assertFalse(legacy.exists());
        assertTrue(AppStorage.migrateEntry(legacy, shared));
        assertEquals("old", read(new File(shared, "slot.asd")));
    }

    @Test
    public void retainedConflictDoesNotTriggerStartupAgainAndDoesNotBlockNewBackups() throws IOException {
        Context context = RuntimeEnvironment.getApplication();
        File volume = enableSharedStorage(context);
        File privateSave = new File(context.getFilesDir(), "saves/Game/SaveData/slot.asd");
        File sharedSave = new File(volume, "AliceHub/saves/Game/SaveData/slot.asd");
        write(privateSave, "private version");
        write(sharedSave, "shared version");
        AppStorage storage = AppStorage.INSTANCE;

        assertTrue(storage.needsPublicStoragePreparation(context));
        assertFalse(storage.preparePublicStorage(context));
        assertFalse(storage.needsPublicStoragePreparation(context));
        assertTrue(storage.needsPublicStoragePreparation(context, true));
        assertEquals("private version", read(privateSave));
        assertEquals("shared version", read(sharedSave));
        assertEquals(privateSave.getPath(), storage.resolveSavePath(context, sharedSave.getPath(), true));

        File sharedGames = new File(volume, "AliceHub/games");
        File sharedGamesNoMedia = new File(sharedGames, AppStorage.NOMEDIA);
        assertTrue(sharedGamesNoMedia.isFile());
        assertTrue(sharedGamesNoMedia.delete());
        assertTrue(sharedGames.delete());
        assertTrue(storage.needsPublicStoragePreparation(context));
        List<String> repaired = new ArrayList<>();
        assertFalse(storage.preparePublicStorage(context, status -> {
            repaired.add(status.getItemName());
            return Unit.INSTANCE;
        }));
        assertTrue(sharedGames.isDirectory());
        assertTrue(sharedGamesNoMedia.isFile());
        assertTrue(repaired.isEmpty());
        assertFalse(storage.needsPublicStoragePreparation(context));

        File privateBackup = new File(context.getFilesDir(), "save_backups/NewGame/backup.zip");
        write(privateBackup, "backup");
        assertTrue(storage.needsPublicStoragePreparation(context));
        List<String> attempted = new ArrayList<>();
        assertFalse(storage.preparePublicStorage(context, status -> {
            attempted.add(status.getItemName());
            return Unit.INSTANCE;
        }));
        assertTrue(attempted.contains("NewGame"));
        assertFalse(attempted.contains("Game"));
        assertEquals("backup", read(new File(volume, "AliceHub/save_backups/NewGame/backup.zip")));
        assertFalse(storage.needsPublicStoragePreparation(context));

        File additionalSlot = new File(privateSave.getParentFile(), "new-slot.asd");
        write(additionalSlot, "new save");
        assertTrue(storage.needsPublicStoragePreparation(context));
        assertFalse(storage.preparePublicStorage(context));
        assertFalse(storage.needsPublicStoragePreparation(context));

        assertTrue(sharedSave.delete());
        assertFalse(storage.needsPublicStoragePreparation(context));
        write(sharedSave, "private version");
        write(new File(sharedSave.getParentFile(), additionalSlot.getName()), "new save");
        assertTrue(storage.preparePublicStorage(context, true, progress -> Unit.INSTANCE));
        assertFalse(privateSave.exists());
        assertFalse(storage.needsPublicStoragePreparation(context, true));
    }

    @Test
    public void replacementSaveWithSameSizeAndTimestampIsNotTreatedAsRetained() throws IOException {
        Context context = RuntimeEnvironment.getApplication();
        File volume = enableSharedStorage(context);
        File privateSave = new File(context.getFilesDir(), "saves/Game/slot.asd");
        File sharedSave = new File(volume, "AliceHub/saves/Game/slot.asd");
        File replacement = new File(context.getFilesDir(), "replacement.asd");
        write(privateSave, "old");
        write(sharedSave, "new");
        AppStorage storage = AppStorage.INSTANCE;
        assertFalse(storage.preparePublicStorage(context));
        assertFalse(storage.needsPublicStoragePreparation(context));

        FileTime oldTimestamp = Files.getLastModifiedTime(privateSave.toPath());
        write(replacement, "new");
        Files.setLastModifiedTime(replacement.toPath(), oldTimestamp);
        Files.move(replacement.toPath(), privateSave.toPath(), StandardCopyOption.REPLACE_EXISTING);
        assertEquals(oldTimestamp.toMillis(), Files.getLastModifiedTime(privateSave.toPath()).toMillis());

        assertTrue(storage.needsPublicStoragePreparation(context));
        assertTrue(storage.preparePublicStorage(context));
        assertFalse(privateSave.exists());
        assertEquals("new", read(sharedSave));
    }

    @Test
    @Config(sdk = 28)
    public void legacyWritePermissionGatesSharedMigration() throws IOException {
        Context context = RuntimeEnvironment.getApplication();
        File volume = tmp.newFolder();
        ShadowEnvironment.setExternalStorageDirectory(volume.toPath());
        ShadowEnvironment.setExternalStorageState(Environment.MEDIA_MOUNTED);
        AppSettings.INSTANCE.setPublicStorage(context, true);
        File privateSave = new File(context.getFilesDir(), "saves/Game/slot.asd");
        write(privateSave, "save");
        AppStorage storage = AppStorage.INSTANCE;
        assertFalse(storage.hasPermission(context));
        assertFalse(storage.needsPublicStoragePreparation(context));

        Shadows.shadowOf(RuntimeEnvironment.getApplication()).grantPermissions(Manifest.permission.WRITE_EXTERNAL_STORAGE);
        assertTrue(storage.hasPermission(context));
        assertTrue(storage.needsPublicStoragePreparation(context));
        assertTrue(storage.preparePublicStorage(context));
        assertFalse(privateSave.exists());
        assertEquals("save", read(new File(volume, "AliceHub/saves/Game/slot.asd")));
    }

    @Test
    public void emptySharedPlaceholderAcceptsLegacySaveAndNewPrivatePlaceholderDoesNotTriggerMigration() throws IOException {
        Context context = RuntimeEnvironment.getApplication();
        File volume = enableSharedStorage(context);
        File privateSave = new File(context.getFilesDir(), "saves/Game/slot.asd");
        File sharedDir = new File(volume, "AliceHub/saves/Game");
        write(privateSave, "save");
        assertTrue(sharedDir.mkdirs());
        AppStorage storage = AppStorage.INSTANCE;

        assertTrue(storage.preparePublicStorage(context));
        assertEquals("save", read(new File(sharedDir, "slot.asd")));
        assertFalse(privateSave.exists());
        assertTrue(new File(context.getFilesDir(), "saves/Placeholder").mkdirs());
        assertFalse(storage.needsPublicStoragePreparation(context));
        assertEquals(new File(volume, "AliceHub/saves/Placeholder"), storage.saveDir(context, "Placeholder"));
    }

    @Test
    public void emptySharedDirectoryReplacementPreservesNonemptyDestinationAndSource() throws IOException {
        Context context = RuntimeEnvironment.getApplication();
        File volume = enableSharedStorage(context);
        File privateSave = new File(context.getFilesDir(), "saves/Game/slot.asd");
        File sharedDir = new File(volume, "AliceHub/saves/Game");
        File newSharedSave = new File(sharedDir, "new-slot.asd");
        byte[] data = new byte[128 * 1024];
        Files.createDirectories(privateSave.getParentFile().toPath());
        Files.write(privateSave.toPath(), data);
        assertTrue(sharedDir.mkdirs());

        AppStorage storage = AppStorage.INSTANCE;
        assertFalse(storage.preparePublicStorage(context, status -> {
            if (status.getPercent() > 0 && status.getPercent() < 100 && !newSharedSave.exists()) {
                try {
                    write(newSharedSave, "added during copy");
                } catch (IOException e) {
                    throw new AssertionError(e);
                }
            }
            return Unit.INSTANCE;
        }));
        assertTrue(privateSave.isFile());
        assertEquals(data.length, privateSave.length());
        assertEquals("added during copy", read(newSharedSave));
        assertFalse(new File(sharedDir, privateSave.getName()).exists());
    }

    @Test
    public void nextStorageScreenShowsFailureThatFinishedWithoutAnActivity() throws IOException {
        Context context = RuntimeEnvironment.getApplication();
        File volume = enableSharedStorage(context);
        write(new File(context.getFilesDir(), "saves/Game/slot.asd"), "private");
        write(new File(volume, "AliceHub/saves/Game/slot.asd"), "shared");
        AppStorage storage = AppStorage.INSTANCE;
        assertFalse(storage.preparePublicStorage(context));
        assertFalse(storage.needsPublicStoragePreparation(context));

        ShadowToast.reset();
        try (org.robolectric.android.controller.ActivityController<SettingsActivity> controller =
                     Robolectric.buildActivity(SettingsActivity.class).setup()) {
            assertEquals(context.getString(R.string.public_storage_migration_incomplete), ShadowToast.getTextOfLatestToast());
            ShadowToast.reset();
            controller.pause().resume();
            assertNull(ShadowToast.getTextOfLatestToast());
        }
    }

    @Test
    public void blockedSharedSaveAndBackupPathsFallBackToPrivateStorage() throws IOException {
        Context context = RuntimeEnvironment.getApplication();
        File volume = enableSharedStorage(context);
        File privateSaveDir = new File(context.getFilesDir(), "saves/Game");
        assertTrue(privateSaveDir.mkdirs());
        File sharedSave = new File(volume, "AliceHub/saves/Game");
        File sharedBackup = new File(volume, "AliceHub/save_backups/Game");
        write(sharedSave, "occupied");
        write(sharedBackup, "occupied");
        AppStorage storage = AppStorage.INSTANCE;

        assertFalse(storage.preparePublicStorage(context));
        assertEquals(privateSaveDir, storage.saveDir(context, "Game"));
        assertEquals(new File(context.getFilesDir(), "save_backups/Game"), storage.backupDir(context, "Game"));
        assertEquals("occupied", read(sharedSave));
        assertEquals("occupied", read(sharedBackup));
    }

    @Test
    public void incompleteWarningStillShowsWhenItsPreferenceCannotBeWritten() throws IOException {
        Context context = RuntimeEnvironment.getApplication().createDeviceProtectedStorageContext();
        context.getSharedPreferences("public_storage_paths", Context.MODE_PRIVATE);
        File prefsDir = new File(context.getDataDir(), "shared_prefs");
        assertTrue(prefsDir.delete());
        write(prefsDir, "occupied");

        assertTrue(AppStorage.INSTANCE.consumePublicStorageFailureNotice(context));
        assertFalse(AppStorage.INSTANCE.consumePublicStorageFailureNotice(context));
    }

    @Test
    public void blockedLayoutIsNotRetriedUntilItChangesAndWarningCanOnlyBeConsumedOnce() throws IOException {
        Context context = RuntimeEnvironment.getApplication();
        File volume = enableSharedStorage(context);
        File blocked = new File(volume, "AliceHub/saves");
        write(blocked, "path occupied");
        File privateSave = new File(context.getFilesDir(), "saves/Game/slot.asd");
        write(privateSave, "save");
        AppStorage storage = AppStorage.INSTANCE;

        assertFalse(storage.preparePublicStorage(context));
        assertFalse(storage.needsPublicStoragePreparation(context));
        assertTrue(storage.consumePublicStorageFailureNotice(context));
        AppSettings.INSTANCE.setPublicStorage(context, false);
        AppSettings.INSTANCE.setPublicStorage(context, true);
        assertFalse(storage.consumePublicStorageFailureNotice(context));
        assertFalse(storage.needsPublicStoragePreparation(context));

        assertTrue(blocked.delete());
        assertTrue(storage.needsPublicStoragePreparation(context));
        assertTrue(storage.preparePublicStorage(context));
        assertEquals("save", read(new File(blocked, "Game/slot.asd")));
    }

    @Test
    public void failureNoticeResetsAcrossCustomPublicDirectorySwitchAndRetry() throws IOException {
        Context context = RuntimeEnvironment.getApplication();
        File volume = enableSharedStorage(context);
        AppSettings.INSTANCE.setPublicStorageDirectory(context, null);
        File blockedDefault = new File(volume, "AliceHub/saves");
        write(blockedDefault, "occupied-default");
        File privateSave = new File(context.getFilesDir(), "saves/Game/slot.asd");
        write(privateSave, "save");
        AppStorage storage = AppStorage.INSTANCE;

        // 1. Initial failure arms notice once.
        assertFalse(storage.preparePublicStorage(context));
        assertTrue(storage.hasPendingPublicStorageFailureNotice(context));
        assertTrue(storage.consumePublicStorageFailureNotice(context));
        assertFalse(storage.hasPendingPublicStorageFailureNotice(context));
        assertFalse(storage.consumePublicStorageFailureNotice(context));

        // 2. Non-retry re-attempt on the same root keeps notice suppressed.
        assertFalse(storage.preparePublicStorage(context, false, progress -> kotlin.Unit.INSTANCE));
        assertFalse(storage.hasPendingPublicStorageFailureNotice(context));
        assertFalse(storage.consumePublicStorageFailureNotice(context));

        // 3. Explicit retry on the same root resets notice so the user sees the failure again.
        assertFalse(storage.preparePublicStorage(context, true, progress -> kotlin.Unit.INSTANCE));
        assertTrue(storage.hasPendingPublicStorageFailureNotice(context));
        assertTrue(storage.consumePublicStorageFailureNotice(context));
        assertFalse(storage.consumePublicStorageFailureNotice(context));

        // 4. Switching to a different custom public storage directory resets notice on failure.
        File customRoot = new File(volume, "CustomDir/AliceHub");
        File blockedCustom = new File(customRoot, "saves");
        write(blockedCustom, "occupied-custom");
        AppSettings.INSTANCE.setPublicStorageDirectory(context, customRoot.getAbsolutePath());
        try {
            assertFalse(storage.preparePublicStorage(context));
            assertTrue(storage.hasPendingPublicStorageFailureNotice(context));
            assertTrue(storage.consumePublicStorageFailureNotice(context));
            assertFalse(storage.consumePublicStorageFailureNotice(context));

            // 5. Completing migration resets notice state so a future failure on the same root notifies again.
            assertTrue(blockedCustom.delete());
            assertTrue(storage.preparePublicStorage(context));
            assertFalse(storage.hasPendingPublicStorageFailureNotice(context));

            File secondPrivateSave = new File(context.getFilesDir(), "saves/Game2/slot.asd");
            write(secondPrivateSave, "save2");
            write(new File(customRoot, "saves/Game2"), "occupied-game2");
            assertFalse(storage.preparePublicStorage(context));
            assertTrue(storage.hasPendingPublicStorageFailureNotice(context));
            assertTrue(storage.consumePublicStorageFailureNotice(context));
        } finally {
            AppSettings.INSTANCE.setPublicStorageDirectory(context, null);
        }
    }

    private File enableSharedStorage(Context context) throws IOException {
        File volume = tmp.newFolder();
        ShadowEnvironment.setExternalStorageDirectory(volume.toPath());
        ShadowEnvironment.setExternalStorageState(Environment.MEDIA_MOUNTED);
        setStorageAccess(context, AppOpsManager.MODE_ALLOWED);
        AppSettings.INSTANCE.setPublicStorage(context, true);
        return volume;
    }

    @Test
    public void unwritableDestinationDoesNotRetireSource() throws IOException {
        File legacy = new File(tmp.newFolder(), "Game");
        write(new File(legacy, "slot.asd"), "save");
        File blocked = tmp.newFile();
        File shared = new File(blocked, "Game");

        assertThrows(IOException.class, () -> AppStorage.migrateEntry(legacy, shared));
        assertEquals("save", read(new File(legacy, "slot.asd")));
    }

    @Test
    public void openTruncatingOutputStreamPrefersWtAndFallsBackOnlyOnModeErrors() throws Exception {
        Context context = RuntimeEnvironment.getApplication();

        class RecordingProvider extends ContentProvider {
            final List<String> modes = new ArrayList<>();
            final File backingFile;
            final Exception wtError;

            RecordingProvider(String authority, File backingFile, Exception wtError) {
                this.backingFile = backingFile;
                this.wtError = wtError;
                ProviderInfo info = new ProviderInfo();
                info.authority = authority;
                attachInfo(context, info);
            }

            @Override public boolean onCreate() { return true; }
            @Override public Cursor query(Uri u, String[] p, String s, String[] a, String o) { return null; }
            @Override public String getType(Uri u) { return "application/octet-stream"; }
            @Override public Uri insert(Uri u, ContentValues v) { return null; }
            @Override public int delete(Uri u, String s, String[] a) { return 0; }
            @Override public int update(Uri u, ContentValues v, String s, String[] a) { return 0; }

            @Override
            public ParcelFileDescriptor openFile(Uri uri, String mode) throws FileNotFoundException {
                modes.add(mode);
                if ("wt".equals(mode) && wtError != null) {
                    if (wtError instanceof FileNotFoundException) {
                        throw (FileNotFoundException) wtError;
                    }
                    throw (RuntimeException) wtError;
                }
                return ParcelFileDescriptor.open(backingFile, ParcelFileDescriptor.parseMode(mode));
            }
        }

        // 1. Provider supporting "wt" uses it directly and truncates existing longer content.
        File wtFile = tmp.newFile("wt_target.txt");
        write(wtFile, "old-much-longer-export-payload-1234567890");
        RecordingProvider wtProvider = new RecordingProvider("test.wt.provider", wtFile, null);
        ShadowContentResolver.registerProviderInternal("test.wt.provider", wtProvider);
        Uri wtUri = Uri.parse("content://test.wt.provider/doc/1");
        try (OutputStream out = AppStorage.INSTANCE.openTruncatingOutputStream(context.getContentResolver(), wtUri)) {
            assertTrue(out != null);
            out.write("short".getBytes(StandardCharsets.UTF_8));
        }
        assertEquals(java.util.Collections.singletonList("wt"), wtProvider.modes);
        assertEquals("short", read(wtFile));

        // 2. Custom providers rejecting "wt" with IAE / FNFE / UOE fall back to default "w".
        Exception[] modeErrors = new Exception[] {
            new IllegalArgumentException("wt unsupported"),
            new FileNotFoundException("wt mode rejected"),
            new UnsupportedOperationException("no wt"),
        };
        for (int i = 0; i < modeErrors.length; i++) {
            File fbFile = tmp.newFile("fb_target_" + i + ".txt");
            String auth = "test.fb.provider." + i;
            RecordingProvider fbProvider = new RecordingProvider(auth, fbFile, modeErrors[i]);
            ShadowContentResolver.registerProviderInternal(auth, fbProvider);
            Uri fbUri = Uri.parse("content://" + auth + "/doc/1");
            try (OutputStream out = AppStorage.INSTANCE.openTruncatingOutputStream(context.getContentResolver(), fbUri)) {
                assertTrue(out != null);
                out.write("fallback-ok".getBytes(StandardCharsets.UTF_8));
            }
            assertEquals(java.util.Arrays.asList("wt", "w"), fbProvider.modes);
            assertEquals("fallback-ok", read(fbFile));
        }

        // 3. SecurityException must NOT fall back.
        File deniedFile = tmp.newFile("denied.txt");
        RecordingProvider deniedProvider = new RecordingProvider(
            "test.denied.provider", deniedFile, new SecurityException("permission denied"));
        ShadowContentResolver.registerProviderInternal("test.denied.provider", deniedProvider);
        Uri deniedUri = Uri.parse("content://test.denied.provider/doc/1");
        assertThrows(SecurityException.class,
            () -> AppStorage.INSTANCE.openTruncatingOutputStream(context.getContentResolver(), deniedUri));
        assertEquals(java.util.Collections.singletonList("wt"), deniedProvider.modes);
    }

    @Test
    public void preparePublicStorageAndGameListAutomaticallyCreateNoMediaMarkers() throws IOException {
        Context context = RuntimeEnvironment.getApplication();
        File volume = enableSharedStorage(context);
        AppStorage storage = AppStorage.INSTANCE;

        assertTrue(storage.preparePublicStorage(context));
        File publicRoot = new File(volume, "AliceHub");
        File publicGames = new File(publicRoot, "games");
        assertTrue(new File(publicRoot, AppStorage.NOMEDIA).isFile());
        assertTrue(new File(publicGames, AppStorage.NOMEDIA).isFile());
        assertFalse(storage.ensureNoMedia(publicGames, context));

        // Simulate existing public game, existing app-private external game, and internal game
        // installed before upgrading (none have .nomedia yet).
        File publicGame = new File(publicGames, "PublicGame");
        File externalFilesRoot = context.getExternalFilesDir(null);
        ShadowEnvironment.setExternalStorageState(externalFilesRoot, Environment.MEDIA_MOUNTED);
        File externalGame = new File(externalFilesRoot, "ExternalGame");
        File internalGame = new File(context.getFilesDir(), "games/InternalGame");
        File picturesDir = context.getExternalFilesDir(Environment.DIRECTORY_PICTURES);
        File nonGameDir = new File(externalFilesRoot, "NotAGame");
        for (File dir : new File[] {publicGame, externalGame, internalGame}) {
            write(new File(dir, "System40.ini"), "GameName=Test");
        }
        write(new File(picturesDir, "screenshot_1.png"), "png");
        write(new File(nonGameDir, "photo.png"), "png");
        // Remove root .nomedia markers to verify GameList startup also repairs existing installs.
        assertTrue(new File(publicRoot, AppStorage.NOMEDIA).delete());
        assertTrue(new File(publicGames, AppStorage.NOMEDIA).delete());

        try (org.robolectric.android.controller.ActivityController<Activity> controller =
                     Robolectric.buildActivity(Activity.class).setup()) {
            GameList games = new GameList(controller.get());
            try {
                List<File> listed = new ArrayList<>();
                for (int i = 0; i < games.getSize(); i++) listed.add(games.get(i).getPath());
                assertTrue(listed.contains(publicGame));
                assertTrue(listed.contains(externalGame));
                assertTrue(listed.contains(internalGame));
            } finally {
                games.close();
            }
        }

        assertTrue(new File(publicRoot, AppStorage.NOMEDIA).isFile());
        assertTrue(new File(publicGames, AppStorage.NOMEDIA).isFile());
        assertTrue(new File(publicGame, AppStorage.NOMEDIA).isFile());
        assertTrue(new File(externalGame, AppStorage.NOMEDIA).isFile());
        // Internal app-private storage is never scanned by MediaStore.
        assertFalse(new File(internalGame, AppStorage.NOMEDIA).exists());
        // App-private external root, Pictures screenshot folder, and non-game directories must remain unmarked.
        assertFalse(new File(externalFilesRoot, AppStorage.NOMEDIA).exists());
        assertFalse(new File(picturesDir, AppStorage.NOMEDIA).exists());
        assertFalse(new File(nonGameDir, AppStorage.NOMEDIA).exists());
        assertFalse(storage.ensureNoMediaForGameDirectory(context, picturesDir));
        assertFalse(new File(picturesDir, AppStorage.NOMEDIA).exists());
    }

    @Test
    public void ensureNoMediaHandlesEdgeCasesSafely() throws IOException {
        Context context = RuntimeEnvironment.getApplication();
        AppStorage storage = AppStorage.INSTANCE;

        // Android 10+ scans the directory so ModernMediaScanner drops already-indexed siblings;
        // Android 8-9 scans the .nomedia marker path.
        File sampleDir = tmp.newFolder("scan-target");
        assertEquals(sampleDir.getAbsolutePath(), storage.noMediaScanPath(sampleDir, 29));
        assertEquals(sampleDir.getAbsolutePath(), storage.noMediaScanPath(sampleDir, 34));
        assertEquals(new File(sampleDir, AppStorage.NOMEDIA).getAbsolutePath(),
                storage.noMediaScanPath(sampleDir, 28));

        // Non-existent directory returns false without throwing.
        File missing = new File(tmp.getRoot(), "does-not-exist");
        assertFalse(storage.ensureNoMedia(missing, context));

        // Existing directory named .nomedia is left untouched without throwing.
        File dirWithCollision = tmp.newFolder("collision");
        File nomediaDir = new File(dirWithCollision, AppStorage.NOMEDIA);
        assertTrue(nomediaDir.mkdir());
        assertFalse(storage.ensureNoMedia(dirWithCollision, context));
        assertTrue(nomediaDir.isDirectory());

        // Read-only mounted volume skips creating .nomedia.
        File readOnlyGame = tmp.newFolder("ro-game");
        ShadowEnvironment.setExternalStorageState(readOnlyGame, Environment.MEDIA_MOUNTED_READ_ONLY);
        assertFalse(storage.ensureNoMediaForGameDirectory(context, readOnlyGame));
        assertFalse(new File(readOnlyGame, AppStorage.NOMEDIA).exists());

        // Checking an external game directory must NOT create an absent external Pictures/ directory.
        File extRoot = context.getExternalFilesDir(null);
        File extPictures = new File(extRoot, Environment.DIRECTORY_PICTURES);
        if (extPictures.exists()) {
            for (File child : extPictures.listFiles()) assertTrue(child.delete());
            assertTrue(extPictures.delete());
        }
        assertFalse(extPictures.exists());
        File extGame = new File(extRoot, "FreshGame");
        assertTrue(extGame.mkdirs());
        ShadowEnvironment.setExternalStorageState(extGame, Environment.MEDIA_MOUNTED);
        assertTrue(storage.ensureNoMediaForGameDirectory(context, extGame));
        assertTrue(new File(extGame, AppStorage.NOMEDIA).isFile());
        assertFalse(extPictures.exists());

        // App-external root itself and external volume root must NEVER be marked.
        assertFalse(storage.ensureNoMediaForGameDirectory(context, extRoot));
        assertFalse(new File(extRoot, AppStorage.NOMEDIA).exists());
        File volume = tmp.newFolder("vol-root");
        ShadowEnvironment.setExternalStorageDirectory(volume.toPath());
        ShadowEnvironment.setExternalStorageState(Environment.MEDIA_MOUNTED);
        assertFalse(storage.ensureNoMediaForGameDirectory(context, volume));
        assertFalse(new File(volume, AppStorage.NOMEDIA).exists());
    }

    @Test
    public void backfillMarksExistingOldUserTreesSubdirsTouchesExistingAndIsIdempotent() throws IOException {
        Context context = RuntimeEnvironment.getApplication();
        File volume = enableSharedStorage(context);
        AppStorage storage = AppStorage.INSTANCE;

        File publicRoot = new File(volume, "AliceHub");
        File publicGames = new File(publicRoot, "games");
        File publicSaves = new File(publicRoot, "saves");
        File publicBackups = new File(publicRoot, "save_backups");
        File publicHome = new File(publicRoot, ".xsystem4");
        File publicGamesHome = new File(publicGames, ".xsystem4");
        File oldPublicGame = new File(publicGames, "OldPublicGame");
        File oldPublicManualImg = new File(oldPublicGame, "Manual/img");
        File oldPublicMovie = new File(oldPublicGame, "Movie");
        File partialPublicDir = new File(publicGames, "PartialExtract/CG");
        File publicSaveSub = new File(publicSaves, "OldPublicGame/SaveData");
        File publicBackupSub = new File(publicBackups, "OldPublicGame");

        File externalRoot = context.getExternalFilesDir(null);
        ShadowEnvironment.setExternalStorageState(externalRoot, Environment.MEDIA_MOUNTED);
        File oldExtGame = new File(externalRoot, "OldExtGame");
        File oldExtSound = new File(oldExtGame, "Sound/BGM");
        File extHome = new File(externalRoot, ".xsystem4");
        File extPictures = new File(externalRoot, Environment.DIRECTORY_PICTURES);
        File extNonGame = new File(externalRoot, "NotAGame/Sub");
        File internalGame = new File(context.getFilesDir(), "games/InternalGame/Manual");

        write(new File(oldPublicGame, "System40.ini"), "GameName=OldPublic");
        write(new File(oldPublicManualImg, "page01.jpg"), "jpg");
        write(new File(oldPublicMovie, "op.mp4"), "mp4");
        write(new File(partialPublicDir, "cg01.png"), "png");
        write(new File(publicSaveSub, "slot01.asd"), "save");
        write(new File(publicBackupSub, "backup.zip"), "zip");
        assertTrue(publicHome.mkdirs());
        assertTrue(publicGamesHome.mkdirs());

        write(new File(oldExtGame, "AliceStart.ini"), "GameName=OldExt");
        write(new File(oldExtSound, "bgm01.ogg"), "ogg");
        assertTrue(extHome.mkdirs());
        write(new File(extPictures, "shot.png"), "png");
        write(new File(extNonGame, "photo.png"), "png");
        write(new File(internalGame, "img.png"), "png");

        // Simulate upgrade from PR #225 where top-level .nomedia ALREADY existed with old timestamps.
        long oldTime = System.currentTimeMillis() - 3_600_000L;
        File[] preExisting = new File[] {
                new File(publicRoot, AppStorage.NOMEDIA),
                new File(publicGames, AppStorage.NOMEDIA),
                new File(oldPublicGame, AppStorage.NOMEDIA),
                new File(oldExtGame, AppStorage.NOMEDIA)
        };
        for (File marker : preExisting) {
            assertTrue(marker.createNewFile());
            assertTrue(marker.setLastModified(oldTime));
        }

        List<List<String>> recordedBatches = new ArrayList<>();
        storage.setMediaScanInvoker$app_debug((ctx, paths) -> {
            recordedBatches.add(new ArrayList<>(Arrays.asList(paths)));
            return Unit.INSTANCE;
        });
        try {
            assertTrue(storage.backfillNoMediaIfNeeded(context));

            // Every directory under AliceHub/ (including saves, backups, .xsystem4, partial & nested subdirs) is marked.
            File[] expectedMarked = new File[] {
                    publicRoot, publicGames, publicSaves, publicBackups, publicHome, publicGamesHome,
                    oldPublicGame, new File(oldPublicGame, "Manual"), oldPublicManualImg, oldPublicMovie,
                    new File(publicGames, "PartialExtract"), partialPublicDir,
                    new File(publicSaves, "OldPublicGame"), publicSaveSub, publicBackupSub,
                    oldExtGame, new File(oldExtGame, "Sound"), oldExtSound, extHome
            };
            Set<String> scanned = new LinkedHashSet<>();
            for (List<String> batch : recordedBatches) {
                assertTrue("Scan batch should be bounded", batch.size() <= 64);
                scanned.addAll(batch);
            }
            for (File dir : expectedMarked) {
                assertTrue("Expected .nomedia in " + dir, new File(dir, AppStorage.NOMEDIA).isFile());
                assertTrue("Expected MediaStore scan for " + dir, scanned.contains(storage.noMediaScanPath(dir)));
            }

            // Pre-existing top-level markers were touched so MediaStore does not skip them as unchanged.
            for (File marker : preExisting) {
                assertTrue("Expected existing .nomedia mtime to advance: " + marker,
                        marker.lastModified() > oldTime);
            }

            // Excluded trees MUST NEVER be marked.
            assertFalse(new File(externalRoot, AppStorage.NOMEDIA).exists());
            assertFalse(new File(extPictures, AppStorage.NOMEDIA).exists());
            assertFalse(new File(externalRoot, "NotAGame/" + AppStorage.NOMEDIA).exists());
            assertFalse(new File(extNonGame, AppStorage.NOMEDIA).exists());
            assertFalse(new File(internalGame, AppStorage.NOMEDIA).exists());
            assertFalse(new File(internalGame.getParentFile(), AppStorage.NOMEDIA).exists());

            // Second run is a fast idempotent no-op: no rescans and no mtime churn.
            recordedBatches.clear();
            long afterFirstRunTime = preExisting[0].lastModified();
            assertFalse(storage.backfillNoMediaIfNeeded(context));
            assertTrue(recordedBatches.isEmpty());
            assertEquals(afterFirstRunTime, preExisting[0].lastModified());
        } finally {
            storage.resetMediaScanInvokerForTest$app_debug();
        }
    }

    @Test
    public void backfillRunsForSharedRootAfterPermissionGrantedLater() throws IOException {
        Context context = RuntimeEnvironment.getApplication();
        File volume = tmp.newFolder();
        ShadowEnvironment.setExternalStorageDirectory(volume.toPath());
        ShadowEnvironment.setExternalStorageState(Environment.MEDIA_MOUNTED);
        AppSettings.INSTANCE.setPublicStorage(context, true);
        setStorageAccess(context, AppOpsManager.MODE_IGNORED);
        AppStorage storage = AppStorage.INSTANCE;

        File sharedGameSub = new File(volume, "AliceHub/games/SharedGame/Manual/img");
        write(new File(volume, "AliceHub/games/SharedGame/System40.ini"), "GameName=Shared");
        write(new File(sharedGameSub, "cg.png"), "png");

        File externalRoot = context.getExternalFilesDir(null);
        ShadowEnvironment.setExternalStorageState(externalRoot, Environment.MEDIA_MOUNTED);
        File legacyGame = new File(externalRoot, "LegacyGame");
        File legacyMovie = new File(legacyGame, "Movie");
        write(new File(legacyGame, "System40.ini"), "GameName=Legacy");
        write(new File(legacyMovie, "intro.mp4"), "mp4");

        List<String> scanned = new ArrayList<>();
        storage.setMediaScanInvoker$app_debug((ctx, paths) -> {
            Collections.addAll(scanned, paths);
            return Unit.INSTANCE;
        });
        try {
            // Run 1 without shared storage permission: backfills legacy root only.
            assertTrue(storage.backfillNoMediaIfNeeded(context));
            assertTrue(new File(legacyGame, AppStorage.NOMEDIA).isFile());
            assertTrue(new File(legacyMovie, AppStorage.NOMEDIA).isFile());
            assertFalse(new File(volume, "AliceHub/" + AppStorage.NOMEDIA).exists());
            assertFalse(new File(sharedGameSub, AppStorage.NOMEDIA).exists());

            // Run 2 still without permission: legacy root already recorded -> no-op.
            scanned.clear();
            assertFalse(storage.backfillNoMediaIfNeeded(context));
            assertTrue(scanned.isEmpty());

            // Grant permission later -> Run 3 backfills AliceHub/ without re-scanning legacy root.
            setStorageAccess(context, AppOpsManager.MODE_ALLOWED);
            assertTrue(storage.backfillNoMediaIfNeeded(context));
            assertTrue(new File(volume, "AliceHub/" + AppStorage.NOMEDIA).isFile());
            assertTrue(new File(volume, "AliceHub/games/" + AppStorage.NOMEDIA).isFile());
            assertTrue(new File(volume, "AliceHub/games/SharedGame/" + AppStorage.NOMEDIA).isFile());
            assertTrue(new File(sharedGameSub, AppStorage.NOMEDIA).isFile());
            assertTrue(scanned.contains(storage.noMediaScanPath(sharedGameSub)));
            assertFalse(scanned.contains(storage.noMediaScanPath(legacyGame)));

            // Run 4 with permission: both roots recorded -> idempotent no-op.
            scanned.clear();
            assertFalse(storage.backfillNoMediaIfNeeded(context));
            assertTrue(scanned.isEmpty());
        } finally {
            storage.resetMediaScanInvokerForTest$app_debug();
        }
    }

    @Test
    public void prefersPublicStorageFalseStillMarksExistingAliceHubWithoutCreatingAbsentDir() throws IOException {
        Context context = RuntimeEnvironment.getApplication();
        File volume = tmp.newFolder();
        ShadowEnvironment.setExternalStorageDirectory(volume.toPath());
        ShadowEnvironment.setExternalStorageState(Environment.MEDIA_MOUNTED);
        setStorageAccess(context, AppOpsManager.MODE_ALLOWED);
        AppSettings.INSTANCE.setPublicStorage(context, false);
        AppStorage storage = AppStorage.INSTANCE;

        File aliceHub = new File(volume, "AliceHub");
        assertFalse(aliceHub.exists());
        storage.ensureNoMediaForPublicStorage(context);
        storage.backfillNoMediaIfNeeded(context);
        // Must NEVER create AliceHub/ when prefersPublicStorage is false and it does not exist.
        assertFalse(aliceHub.exists());

        // If an old user still has AliceHub/ on disk, mark it recursively even while prefersPublicStorage == false.
        File oldSharedSub = new File(aliceHub, "games/OldShared/CG/Event");
        write(new File(oldSharedSub, "ev01.png"), "png");
        assertTrue(storage.backfillNoMediaIfNeeded(context));
        assertTrue(new File(aliceHub, AppStorage.NOMEDIA).isFile());
        assertTrue(new File(aliceHub, "games/" + AppStorage.NOMEDIA).isFile());
        assertTrue(new File(aliceHub, "games/OldShared/" + AppStorage.NOMEDIA).isFile());
        assertTrue(new File(oldSharedSub, AppStorage.NOMEDIA).isFile());
    }

    @Test
    public void recursiveNoMediaNeverFollowsSymlinksOrLoopsAndBatchesLargeTrees() throws IOException {
        Context context = RuntimeEnvironment.getApplication();
        File volume = enableSharedStorage(context);
        AppStorage storage = AppStorage.INSTANCE;

        File outsideUserPhotos = tmp.newFolder("user-dcim");
        write(new File(outsideUserPhotos, "vacation.jpg"), "jpg");

        File gameDir = new File(volume, "AliceHub/games/SymlinkGame");
        File realSub = new File(gameDir, "Manual/img");
        write(new File(gameDir, "System40.ini"), "GameName=SymlinkTest");
        write(new File(realSub, "p1.png"), "png");

        Files.createSymbolicLink(new File(gameDir, "link_outside").toPath(), outsideUserPhotos.toPath());
        Files.createSymbolicLink(new File(gameDir, "self_cycle").toPath(), gameDir.toPath());

        // Add 70 real subdirectories to verify batching (MEDIA_SCAN_BATCH_SIZE = 64).
        for (int i = 0; i < 70; i++) {
            assertTrue(new File(gameDir, "sub_" + i).mkdir());
        }

        List<List<String>> batches = new ArrayList<>();
        storage.setMediaScanInvoker$app_debug((ctx, paths) -> {
            batches.add(new ArrayList<>(Arrays.asList(paths)));
            return Unit.INSTANCE;
        });
        try {
            assertTrue(storage.ensureNoMediaForGameDirectory(context, gameDir, true, false));
            assertTrue(new File(gameDir, AppStorage.NOMEDIA).isFile());
            assertTrue(new File(realSub, AppStorage.NOMEDIA).isFile());
            // Symlinked outside directory MUST NOT be touched!
            assertFalse(new File(outsideUserPhotos, AppStorage.NOMEDIA).exists());

            assertTrue("Expected multiple scan batches for >64 dirs, got " + batches.size(), batches.size() >= 2);
            Set<String> allScanned = new LinkedHashSet<>();
            for (List<String> b : batches) {
                assertTrue(b.size() <= 64);
                allScanned.addAll(b);
            }
            assertTrue(allScanned.contains(storage.noMediaScanPath(gameDir)));
            assertTrue(allScanned.contains(storage.noMediaScanPath(realSub)));
            assertFalse(allScanned.contains(storage.noMediaScanPath(outsideUserPhotos)));
        } finally {
            storage.resetMediaScanInvokerForTest$app_debug();
        }
    }

    @Test
    public void cloneStagingPreMarksSubdirsAndIgnoresModSubdirNoMedia() throws IOException {
        Context context = RuntimeEnvironment.getApplication();
        File volume = enableSharedStorage(context);
        AppStorage storage = AppStorage.INSTANCE;

        File publicGames = new File(volume, "AliceHub/games");
        File src = new File(publicGames, "SengokuRance");
        write(new File(src, "System40.ini"), "GameName = \"大战国兰斯\"\nCodeName = \"戦国ランス.ain\"\n");
        write(new File(src, "System40.ini.vanilla.bak"), "GameName = \"战国兰斯\"\nCodeName = \"AliceCN.ain\"\n");
        write(new File(src, "AliceCN.ain"), "vanilla");
        write(new File(src, "戦国ランス.ain"), "dsr");
        write(new File(src, "Manual/img/page1.png"), "png");
        write(new File(src, "NSPicDSR/cg01.qnt"), "mod-cg");
        write(new File(src, ".mod_installed_files.txt"), "戦国ランス.ain\nNSPicDSR/cg01.qnt\n");
        // Mark source recursively (including MOD-only NSPicDSR/.nomedia).
        assertTrue(storage.ensureNoMediaForGameDirectory(context, src));
        assertTrue(new File(src, "NSPicDSR/" + AppStorage.NOMEDIA).isFile());

        // Presence of NSPicDSR/.nomedia must NOT break clean-vanilla cloning!
        assertTrue(Rance10InstanceManager.INSTANCE.canCloneCleanVanilla(src));
        Rance10InstanceManager.CopyPlan plan = Rance10InstanceManager.INSTANCE.planCopy(src, true);
        assertTrue(plan.getCleanVanilla());

        boolean[] sawStagingRootNoMediaDuringCopy = {false};
        boolean[] sawStagingSubdirNoMediaDuringCopy = {false};
        File[] stagingRef = {null};
        File cloned = Rance10InstanceManager.INSTANCE.executeCopy(
                plan,
                publicGames,
                "SengokuRance-Vanilla",
                1024L * 1024L * 1024L,
                staged -> {
                    stagingRef[0] = staged;
                    storage.ensureNoMediaForStagingDirectory$app_debug(context, staged, false);
                    return Unit.INSTANCE;
                },
                () -> Unit.INSTANCE,
                (done, total, rel) -> {
                    File s = stagingRef[0];
                    if (s != null && new File(s, AppStorage.NOMEDIA).isFile()) {
                        sawStagingRootNoMediaDuringCopy[0] = true;
                    }
                    if (s != null && rel.equals("Manual/img/page1.png") &&
                            new File(s, "Manual/img/" + AppStorage.NOMEDIA).isFile()) {
                        sawStagingSubdirNoMediaDuringCopy[0] = true;
                    }
                    return Unit.INSTANCE;
                }
        );

        assertTrue("Staging root should have .nomedia before copy completes", sawStagingRootNoMediaDuringCopy[0]);
        assertTrue("Staging subdir should have .nomedia before writing image", sawStagingSubdirNoMediaDuringCopy[0]);
        assertTrue(new File(cloned, AppStorage.NOMEDIA).isFile());
        assertTrue(new File(cloned, "Manual/" + AppStorage.NOMEDIA).isFile());
        assertTrue(new File(cloned, "Manual/img/" + AppStorage.NOMEDIA).isFile());
        assertFalse("Clean vanilla clone must not resurrect MOD-only NSPicDSR",
                new File(cloned, "NSPicDSR").exists());

        // Also verify MOD restore cleanly removes NSPicDSR even when NSPicDSR/.nomedia exists.
        GameListKt.restoreVanillaFromModDir(src);
        assertFalse("restoreVanillaFromModDir must prune NSPicDSR even with .nomedia",
                new File(src, "NSPicDSR").exists());
    }

    @Test
    @Config(sdk = 28)
    public void api28BackfillScansNoMediaFilePathsForSubdirectories() throws IOException {
        Context context = RuntimeEnvironment.getApplication();
        File volume = tmp.newFolder();
        ShadowEnvironment.setExternalStorageDirectory(volume.toPath());
        ShadowEnvironment.setExternalStorageState(Environment.MEDIA_MOUNTED);
        Shadows.shadowOf(RuntimeEnvironment.getApplication())
                .grantPermissions(Manifest.permission.WRITE_EXTERNAL_STORAGE);
        AppSettings.INSTANCE.setPublicStorage(context, true);
        AppStorage storage = AppStorage.INSTANCE;

        File sub = new File(volume, "AliceHub/games/LegacyTitle/Manual/img");
        write(new File(volume, "AliceHub/games/LegacyTitle/System40.ini"), "GameName=LegacyTitle");
        write(new File(sub, "01.jpg"), "jpg");

        List<String> scanned = new ArrayList<>();
        storage.setMediaScanInvoker$app_debug((ctx, paths) -> {
            Collections.addAll(scanned, paths);
            return Unit.INSTANCE;
        });
        try {
            assertTrue(storage.backfillNoMediaIfNeeded(context));
            assertTrue(new File(sub, AppStorage.NOMEDIA).isFile());
            assertTrue(scanned.contains(new File(sub, AppStorage.NOMEDIA).getAbsolutePath()));
            assertFalse(scanned.contains(sub.getAbsolutePath()));
        } finally {
            storage.resetMediaScanInvokerForTest$app_debug();
        }
    }

    @Test
    public void gameListStartupMarksPublicSubdirsAndPartialFoldersWhileKeepingLinkedAndNonGameClean() throws IOException {
        Context context = RuntimeEnvironment.getApplication();
        File volume = enableSharedStorage(context);
        AppStorage storage = AppStorage.INSTANCE;

        File publicGames = new File(volume, "AliceHub/games");
        File publicGame = new File(publicGames, "Rance10");
        File publicManualImg = new File(publicGame, "Manual/img");
        File partialWrapper = new File(publicGames, "UnfinishedArchive/SubCG");
        write(new File(publicGame, "AliceStart.ini"), "GameName=Rance10");
        write(new File(publicManualImg, "page.png"), "png");
        write(new File(partialWrapper, "cg.jpg"), "jpg");

        // Linked user-owned folder outside AliceHub MUST remain untouched (including its subdirs).
        File userTfDir = tmp.newFolder("user-tf-game");
        File userTfSub = new File(userTfDir, "Manual/img");
        write(new File(userTfDir, "System40.ini"), "GameName=UserTf");
        write(new File(userTfDir, "UserTf.ain"), "ain");
        write(new File(userTfSub, "page.jpg"), "jpg");
        assertNull(LinkedGameStorage.linkDirectory(context, userTfDir).getError());

        // App-external root non-game folder MUST remain untouched while detected game subdirs get marked.
        File extRoot = context.getExternalFilesDir(null);
        ShadowEnvironment.setExternalStorageState(extRoot, Environment.MEDIA_MOUNTED);
        File extGameSub = new File(extRoot, "ExtRance/Movie");
        write(new File(extRoot, "ExtRance/System40.ini"), "GameName=ExtRance");
        write(new File(extGameSub, "op.mp4"), "mp4");
        File extNonGame = new File(extRoot, "RandomFolder/Sub");
        write(new File(extNonGame, "photo.jpg"), "jpg");

        try (org.robolectric.android.controller.ActivityController<Activity> controller =
                     Robolectric.buildActivity(Activity.class).setup()) {
            GameList games = new GameList(controller.get());
            games.close();
        } finally {
            LinkedGameStorage.clearAllForTest(context);
        }

        assertTrue(new File(publicGame, AppStorage.NOMEDIA).isFile());
        assertTrue(new File(publicManualImg, AppStorage.NOMEDIA).isFile());
        assertTrue(new File(partialWrapper, AppStorage.NOMEDIA).isFile());
        assertTrue(new File(extGameSub, AppStorage.NOMEDIA).isFile());
        assertFalse(new File(extNonGame, AppStorage.NOMEDIA).exists());
        assertFalse(new File(extNonGame.getParentFile(), AppStorage.NOMEDIA).exists());
        assertFalse(new File(userTfDir, AppStorage.NOMEDIA).exists());
        assertFalse(new File(userTfSub, AppStorage.NOMEDIA).exists());
    }

    @Test
    public void backfillSkipsRegisteredLinkedGamesAndLibrariesInsideInactiveSharedAliceHub() throws IOException {
        Context context = RuntimeEnvironment.getApplication();
        File volume = tmp.newFolder();
        ShadowEnvironment.setExternalStorageDirectory(volume.toPath());
        ShadowEnvironment.setExternalStorageState(Environment.MEDIA_MOUNTED);
        setStorageAccess(context, AppOpsManager.MODE_ALLOWED);
        AppSettings.INSTANCE.setPublicStorage(context, false);
        AppStorage storage = AppStorage.INSTANCE;

        File aliceHub = new File(volume, "AliceHub");
        File sharedGames = new File(aliceHub, "games");
        File linkedGame = new File(sharedGames, "LinkedGame");
        File linkedGameSub = new File(linkedGame, "Manual/img");
        File linkedGameWithMarker = new File(sharedGames, "LinkedGameExisting");
        File linkedLib = new File(sharedGames, "LinkedLibrary");
        File linkedLibGameA = new File(linkedLib, "GameA");
        File linkedLibGameB = new File(linkedLib, "GameB");
        File unlinkedOldGame = new File(sharedGames, "UnlinkedOldGame");
        File unlinkedSub = new File(unlinkedOldGame, "CG");

        write(new File(linkedGame, "System40.ini"), "GameName=LinkedGame");
        write(new File(linkedGame, "LinkedGame.ain"), "ain");
        write(new File(linkedGameSub, "page.jpg"), "jpg");

        write(new File(linkedGameWithMarker, "System40.ini"), "GameName=LinkedExisting");
        write(new File(linkedGameWithMarker, "LinkedExisting.ain"), "ain");
        File existingLinkedMarker = new File(linkedGameWithMarker, AppStorage.NOMEDIA);
        assertTrue(existingLinkedMarker.createNewFile());
        long oldMarkerTime = ((System.currentTimeMillis() - 3_600_000L) / 1000L) * 1000L;
        assertTrue(existingLinkedMarker.setLastModified(oldMarkerTime));

        write(new File(linkedLibGameA, "System40.ini"), "GameName=GameA");
        write(new File(linkedLibGameA, "GameA.ain"), "ain");
        write(new File(linkedLibGameA, "Movie/op.mp4"), "mp4");
        write(new File(linkedLibGameB, "System40.ini"), "GameName=GameB");
        write(new File(linkedLibGameB, "GameB.ain"), "ain");

        write(new File(unlinkedOldGame, "System40.ini"), "GameName=Unlinked");
        write(new File(unlinkedSub, "cg.png"), "png");

        List<String> scanned = new ArrayList<>();
        storage.setMediaScanInvoker$app_debug((ctx, paths) -> {
            Collections.addAll(scanned, paths);
            return Unit.INSTANCE;
        });
        try {
            // Private storage is active, so AliceHub/games is inactive and LinkedGameStorage accepts these links.
            assertNull(LinkedGameStorage.linkDirectory(context, linkedGame).getError());
            assertNull(LinkedGameStorage.linkDirectory(context, linkedGameWithMarker).getError());
            LinkApplyResult libRes = LinkedGameStorage.linkDirectory(context, linkedLib);
            assertNull(libRes.getError());
            assertTrue(libRes.getLibraryAdded());

            storage.ensureNoMediaForPublicStorage(context);
            assertTrue(storage.backfillNoMediaIfNeeded(context));

            // Unlinked legacy shared folders still get .nomedia recursively.
            assertTrue(new File(aliceHub, AppStorage.NOMEDIA).isFile());
            assertTrue(new File(sharedGames, AppStorage.NOMEDIA).isFile());
            assertTrue(new File(unlinkedOldGame, AppStorage.NOMEDIA).isFile());
            assertTrue(new File(unlinkedSub, AppStorage.NOMEDIA).isFile());

            // Linked game and linked library subtrees MUST remain completely untouched.
            assertFalse(new File(linkedGame, AppStorage.NOMEDIA).exists());
            assertFalse(new File(linkedGameSub, AppStorage.NOMEDIA).exists());
            assertFalse(new File(linkedLib, AppStorage.NOMEDIA).exists());
            assertFalse(new File(linkedLibGameA, AppStorage.NOMEDIA).exists());
            assertFalse(new File(linkedLibGameA, "Movie/" + AppStorage.NOMEDIA).exists());
            assertFalse(new File(linkedLibGameB, AppStorage.NOMEDIA).exists());

            // Pre-existing marker inside a linked folder must NOT be touched or rescanned.
            assertEquals(oldMarkerTime, existingLinkedMarker.lastModified());
            assertFalse(scanned.contains(storage.noMediaScanPath(linkedGameWithMarker)));
            assertFalse(scanned.contains(storage.noMediaScanPath(linkedGame)));
            assertFalse(scanned.contains(storage.noMediaScanPath(linkedLib)));
        } finally {
            storage.resetMediaScanInvokerForTest$app_debug();
            LinkedGameStorage.clearAllForTest(context);
        }
    }
}
