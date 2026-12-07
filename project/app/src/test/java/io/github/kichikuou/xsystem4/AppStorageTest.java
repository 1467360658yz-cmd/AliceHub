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
import java.util.List;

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
        File staging = new File(volume, "AliceHub/games/.alicehub-migration-abandoned");
        write(new File(staging, "data/partial.ain"), "partial");
        context.getSharedPreferences("public_storage_paths", Context.MODE_PRIVATE).edit()
                .putString("active_staging", staging.getAbsolutePath()).commit();
        File unrelated = new File(volume, "AliceHub/games/.alicehub-migration-user-copy/data/backup.ain");
        write(unrelated, "keep");

        assertEquals(sharedSave, storage.saveDir(context, "Game"));
        assertTrue(storage.preparePublicStorage(context));
        assertFalse(staging.exists());
        assertEquals("keep", read(unrelated));
        assertFalse(legacySave.exists());
        assertEquals("shared", read(new File(storage.saveDir(context, "Game"), "slot.asd")));
    }

    @Test
    public void sharedSaveDocumentCheckUsesProviderVolumeAndPathBoundaries() throws IOException {
        ShadowEnvironment.setExternalStorageDirectory(tmp.newFolder().toPath());
        String provider = "content://com.android.externalstorage.documents/";
        AppStorage storage = AppStorage.INSTANCE;
        assertTrue(storage.isSharedSaveDocument(Uri.parse(provider + "tree/primary%3AAliceHub%2Fsaves"), true));
        assertTrue(storage.isSharedSaveDocument(Uri.parse(provider +
                "tree/primary%3AAliceHub/document/primary%3AAliceHub%2Fsaves%2FGame%2Fslot.asd"), false));
        assertFalse(storage.isSharedSaveDocument(Uri.parse(provider + "tree/primary%3AAliceHub%2Fsaves-copy"), true));
        assertFalse(storage.isSharedSaveDocument(Uri.parse(provider + "tree/AB12-3456%3AAliceHub%2Fsaves"), true));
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
    }
}
