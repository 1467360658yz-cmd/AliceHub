package io.github.kichikuou.xsystem4;

import android.app.AppOpsManager;
import android.content.Context;
import android.net.Uri;
import android.os.Environment;

import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;
import org.junit.runner.RunWith;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.Shadows;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowEnvironment;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
public class CustomPublicStorageDirectoryTest {
    @Rule
    public final TemporaryFolder tmp = new TemporaryFolder();

    private static void setStorageAccess(Context context) {
        Shadows.shadowOf(context.getSystemService(AppOpsManager.class)).setMode(
                "android:manage_external_storage",
                context.getApplicationInfo().uid, context.getPackageName(), AppOpsManager.MODE_ALLOWED);
    }

    @Test
    public void customDirectoryDrivesGamesSavesAndBackups() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        File volume = tmp.newFolder("volume");
        ShadowEnvironment.setExternalStorageDirectory(volume.toPath());
        ShadowEnvironment.setExternalStorageState(Environment.MEDIA_MOUNTED);
        setStorageAccess(context);

        File custom = new File(volume, "MyGames/AliceHub");
        AppSettings.INSTANCE.setPublicStorage(context, true);
        AppSettings.INSTANCE.setPublicStorageDirectory(context, custom.getAbsolutePath());

        AppStorage storage = AppStorage.INSTANCE;
        assertEquals(custom.getAbsoluteFile(), storage.publicRoot(context).getAbsoluteFile());
        assertEquals(custom.getAbsolutePath(), storage.sharedStoragePath(context));
        assertFalse(storage.isUsingDefaultSharedStorageDirectory(context));
        assertTrue(storage.preparePublicStorage(context));

        File games = new File(custom, "games");
        assertTrue(games.isDirectory());
        assertEquals(games.getAbsoluteFile(), storage.publicGamesRoot(context).getAbsoluteFile());
        assertEquals(games.getAbsoluteFile(), storage.gameRoots(context).get(0).getAbsoluteFile());
        assertEquals(new File(custom, "saves/Game").getAbsoluteFile(),
                storage.saveDir(context, "Game").getAbsoluteFile());
        assertEquals(new File(custom, "save_backups/Game").getAbsoluteFile(),
                storage.backupDir(context, "Game").getAbsoluteFile());
        assertFalse(new File(volume, "AliceHub").exists());

        File save = new File(custom, "saves/Game/slot.asd");
        Files.createDirectories(save.getParentFile().toPath());
        Files.write(save.toPath(), "save".getBytes(StandardCharsets.UTF_8));
        assertTrue(storage.isSharedSaveDocument(context,
                Uri.parse("content://com.android.externalstorage.documents/tree/primary%3AMyGames%2FAliceHub%2Fsaves"),
                true));
        assertTrue(storage.isSharedSaveDocument(context,
                Uri.parse("content://com.android.externalstorage.documents/tree/primary%3Amygames%2Falicehub%2Fsaves"),
                true));
        assertFalse(storage.isSharedSaveDocument(context,
                Uri.parse("content://com.android.externalstorage.documents/tree/primary%3AAliceHub%2Fsaves"),
                true));

        File symlinkVolume = new File(tmp.getRoot(), "sdcard_alias");
        Files.createSymbolicLink(symlinkVolume.toPath(), volume.toPath());
        assertTrue(storage.isSharedSaveDocument(context,
                Uri.fromFile(new File(symlinkVolume, "MyGames/AliceHub/saves/Game/slot.asd")),
                false));

        // Setting the default path explicitly clears the override key to null.
        AppSettings.INSTANCE.setPublicStorageDirectory(context,
                storage.defaultSharedStorageDirectory().getAbsolutePath());
        assertNull(AppSettings.INSTANCE.getPublicStorageDirectory(context));
        assertTrue(storage.isUsingDefaultSharedStorageDirectory(context));
        assertEquals(new File(volume, "AliceHub").getAbsoluteFile(),
                storage.publicRoot(context).getAbsoluteFile());
    }

    @Test
    public void ejectedRemovableVolumeIsNotReportedAsMounted() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        File primary = tmp.newFolder("primary");
        ShadowEnvironment.setExternalStorageDirectory(primary.toPath());
        ShadowEnvironment.setExternalStorageState(Environment.MEDIA_MOUNTED);
        setStorageAccess(context);

        File ejectedSdPath = new File("/storage/1234-5678/AliceHub");
        AppSettings.INSTANCE.setPublicStorage(context, true);
        AppSettings.INSTANCE.setPublicStorageDirectory(context, ejectedSdPath.getAbsolutePath());
        assertTrue(AppStorage.INSTANCE.hasPermission(context));
        assertNull(AppStorage.INSTANCE.publicRoot(context));
    }

    @Test
    public void customDirectoryNoMediaOnlyMarksManagedSubtreesNotSiblingUserFolders() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        File volume = tmp.newFolder("nomedia-volume");
        ShadowEnvironment.setExternalStorageDirectory(volume.toPath());
        ShadowEnvironment.setExternalStorageState(Environment.MEDIA_MOUNTED);
        setStorageAccess(context);

        File custom = new File(volume, "SharedFolder");
        File unrelatedPhotos = new File(custom, "Photos/Vacation");
        assertTrue(unrelatedPhotos.mkdirs());
        AppSettings.INSTANCE.setPublicStorage(context, true);
        AppSettings.INSTANCE.setPublicStorageDirectory(context, custom.getAbsolutePath());

        AppStorage storage = AppStorage.INSTANCE;
        assertTrue(storage.preparePublicStorage(context));
        assertTrue(storage.preparePublicStorage(context));
        storage.ensureNoMediaForPublicStorage(context);
        storage.backfillNoMediaIfNeeded(context, true);

        assertTrue(new File(custom, "games/.nomedia").isFile());
        assertTrue(new File(custom, "saves/.nomedia").isFile());
        assertTrue(new File(custom, "save_backups/.nomedia").isFile());
        assertFalse("custom root itself should not receive .nomedia", new File(custom, ".nomedia").exists());
        assertFalse("unrelated sibling folder must never receive .nomedia",
                new File(custom, "Photos/.nomedia").exists());
        assertFalse("unrelated nested folder must never receive .nomedia",
                new File(unrelatedPhotos, ".nomedia").exists());
    }
}
