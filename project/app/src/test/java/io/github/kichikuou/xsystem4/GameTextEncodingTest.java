package io.github.kichikuou.xsystem4;

import android.app.ActivityManager;
import android.app.AlertDialog;
import android.content.Context;
import android.content.Intent;
import android.os.Environment;
import android.view.View;
import android.widget.TextView;

import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.Shadows;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowAlertDialog;
import org.robolectric.shadows.ShadowToast;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.Arrays;
import java.util.Collections;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
public class GameTextEncodingTest {
    @Rule
    public final TemporaryFolder tmp = new TemporaryFolder();

    private static void writeUtf8(File file, String content) throws Exception {
        File parent = file.getParentFile();
        if (parent != null && !parent.exists()) {
            assertTrue(parent.mkdirs());
        }
        Files.write(file.toPath(), content.getBytes(StandardCharsets.UTF_8));
    }

    private static void deleteRecursively(File file) {
        if (file == null || !file.exists()) return;
        File[] children = file.listFiles();
        if (children != null) {
            for (File c : children) {
                deleteRecursively(c);
            }
        }
        file.delete();
    }

    @Test
    public void normalizesAliasesAndBuildsEngineArguments() {
        assertEquals(GameTextEncoding.AUTO, GameTextEncoding.normalize(null));
        assertEquals(GameTextEncoding.AUTO, GameTextEncoding.normalize(""));
        assertEquals(GameTextEncoding.AUTO, GameTextEncoding.normalize("auto"));
        assertEquals(GameTextEncoding.AUTO, GameTextEncoding.normalize("unknown"));
        assertEquals(GameTextEncoding.SJIS, GameTextEncoding.normalize("sjis"));
        assertEquals(GameTextEncoding.SJIS, GameTextEncoding.normalize("Shift-JIS"));
        assertEquals(GameTextEncoding.SJIS, GameTextEncoding.normalize("CP932"));
        assertEquals(GameTextEncoding.GBK, GameTextEncoding.normalize("gbk"));
        assertEquals(GameTextEncoding.GBK, GameTextEncoding.normalize("CP936"));
        assertEquals(GameTextEncoding.GBK, GameTextEncoding.normalize("gb18030"));
        assertEquals(GameTextEncoding.UTF8, GameTextEncoding.normalize("utf8"));
        assertEquals(GameTextEncoding.UTF8, GameTextEncoding.normalize("UTF-8"));

        assertEquals("auto", GameTextEncoding.runningMarkerValue(null));
        assertEquals("sjis", GameTextEncoding.runningMarkerValue("shift_jis"));
        assertEquals("gbk", GameTextEncoding.runningMarkerValue("GBK"));
        assertEquals("utf8", GameTextEncoding.runningMarkerValue("UTF-8"));

        assertArrayEquals(
                new String[]{"--save-folder", "/saves", "--save-format=rsm", "/game"},
                GameTextEncoding.applySystem4Args(
                        Arrays.asList("--save-folder", "/saves", "--save-format=rsm", "/game"),
                        GameTextEncoding.AUTO
                )
        );
        assertArrayEquals(
                new String[]{"--save-folder", "/saves", "--save-format=rsm", "--encoding", "gbk", "/game"},
                GameTextEncoding.applySystem4Args(
                        Arrays.asList("--save-folder", "/saves", "--save-format=rsm", "/game"),
                        "GBK"
                )
        );
        assertArrayEquals(
                new String[]{"-gamedir", "/game", "-savedir", "/saves"},
                GameTextEncoding.applySystem35Args(
                        Arrays.asList("-gamedir", "/game", "-savedir", "/saves"),
                        GameTextEncoding.AUTO
                )
        );
        assertArrayEquals(
                new String[]{"--save-folder", "/saves", "--save-format=rsm", "--encoding", "utf8", "/game"},
                GameTextEncoding.applySystem4Args(
                        Arrays.asList("--save-folder", "/saves", "--save-format=rsm", "/game"),
                        "UTF-8"
                )
        );
        assertArrayEquals(
                new String[]{"-gamedir", "/game", "-savedir", "/saves", "-encoding", "utf8"},
                GameTextEncoding.applySystem35Args(
                        Arrays.asList("-gamedir", "/game", "-savedir", "/saves"),
                        "utf-8"
                )
        );
    }

    @Test
    public void persistsPerDirectoryAndPassesExtraToXSystem4Activity() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        File gameA = tmp.newFolder("EncodingGameA");
        File gameB = tmp.newFolder("EncodingGameB");
        writeUtf8(new File(gameA, "System40.ini"), "GameName = \"Test A\"\nCodeName = \"TestA.ain\"\n");
        writeUtf8(new File(gameA, "TestA.ain"), "x");

        try {
            assertEquals(GameTextEncoding.AUTO, GameTextEncoding.get(context, gameA));
            GameTextEncoding.set(context, gameA, GameTextEncoding.GBK);
            assertEquals(GameTextEncoding.GBK, GameTextEncoding.get(context, gameA));
            assertEquals(GameTextEncoding.AUTO, GameTextEncoding.get(context, gameB));

            Item itemA = Item.Companion.fromDirectory(gameA, tmp.getRoot(), context);
            GameHubActivity activity = Robolectric.buildActivity(GameHubActivity.class).create().get();
            GameCatalog.INSTANCE.launchGameItem(activity, itemA);
            Intent launched = Shadows.shadowOf(activity).getNextStartedActivity();
            assertNotNull(launched);
            assertEquals(GameTextEncoding.GBK, launched.getStringExtra(XSystem4Activity.EXTRA_TEXT_ENCODING));

            GameTextEncoding.set(context, gameA, GameTextEncoding.AUTO);
            assertEquals(GameTextEncoding.AUTO, GameTextEncoding.get(context, gameA));
            GameCatalog.INSTANCE.launchGameItem(activity, itemA);
            Intent launchedAuto = Shadows.shadowOf(activity).getNextStartedActivity();
            assertNotNull(launchedAuto);
            assertNull(launchedAuto.getStringExtra(XSystem4Activity.EXTRA_TEXT_ENCODING));
        } finally {
            GameTextEncoding.clear(context, gameA);
            GameTextEncoding.clear(context, gameB);
        }
    }

    @Test
    public void gameHubShowsTextEncodingRowForSystem4AndHidesForLegacySystem3() throws Exception {
        Context context = RuntimeEnvironment.getApplication();
        File extRoot = context.getExternalFilesDir(null);
        File storageRoot = (extRoot != null && Environment.MEDIA_MOUNTED.equals(Environment.getExternalStorageState(extRoot)))
                ? extRoot
                : new File(context.getFilesDir(), "games");
        File sys4Dir = new File(storageRoot, "EncodingUiTestSys4");
        File sys3Dir = new File(storageRoot, "EncodingUiTestSys3");
        assertTrue(sys4Dir.exists() || sys4Dir.mkdirs());
        assertTrue(sys3Dir.exists() || sys3Dir.mkdirs());
        try {
            writeUtf8(new File(sys4Dir, "System40.ini"), "GameName = \"Encoding UI Test\"\nCodeName = \"Test.ain\"\n");
            writeUtf8(new File(sys4Dir, "Test.ain"), "x");
            // Minimal valid ADISK.DAT header for Legacy System 3 recognition
            byte[] adisk = new byte[512];
            adisk[0] = 1;
            adisk[2] = 2;
            Files.write(new File(sys3Dir, "ADISK.DAT").toPath(), adisk);
            GameTextEncoding.clear(context, sys4Dir);
            GameTextEncoding.clear(context, sys3Dir);

            GameHubActivity seed = Robolectric.buildActivity(GameHubActivity.class).create().get();
            GameList list = LauncherActivity.Companion.obtainGameList(seed, true);
            String sys4Id = null;
            String sys3Id = null;
            for (int i = 0; i < list.getSize(); i++) {
                Item it = list.get(i);
                if (it.getPath().getPath().equals(sys4Dir.getPath())) {
                    sys4Id = GameCatalog.INSTANCE.classifyItem(it);
                } else if (it.getPath().getPath().equals(sys3Dir.getPath())) {
                    sys3Id = GameCatalog.INSTANCE.classifyItem(it);
                }
            }
            assertNotNull(sys4Id);
            assertNotNull(sys3Id);

            // 1. System 4 shows encoding row and persists dialog selection.
            Intent sys4Intent = new Intent(context, GameHubActivity.class);
            sys4Intent.putExtra(GameHubActivity.EXTRA_GAME_ID, sys4Id);
            sys4Intent.putExtra(GameHubActivity.EXTRA_GAME_PATH, sys4Dir.getPath());
            GameHubActivity sys4Act = Robolectric.buildActivity(GameHubActivity.class, sys4Intent).create().resume().get();

            View encRow = sys4Act.findViewById(R.id.hub_text_encoding_row);
            TextView encLabel = sys4Act.findViewById(R.id.hub_text_encoding_label);
            TextView encValue = sys4Act.findViewById(R.id.btn_hub_text_encoding);
            assertEquals(View.VISIBLE, encRow.getVisibility());
            assertEquals("setting name stays on the left", sys4Act.getString(R.string.hub_text_encoding), encLabel.getText().toString());
            assertEquals("setting value is shown in the right pill", sys4Act.getString(R.string.hub_text_encoding_auto), encValue.getText().toString());

            ActivityManager manager = sys4Act.getSystemService(ActivityManager.class);
            Shadows.shadowOf(manager).setProcesses(Collections.singletonList(
                    new ActivityManager.RunningAppProcessInfo(
                            sys4Act.getPackageName() + ":game", 9131,
                            new String[]{sys4Act.getPackageName()})));
            GameCatalog.INSTANCE.writeRunningGameRoot(sys4Act, sys4Dir.getPath());
            ShadowToast.reset();

            sys4Act.findViewById(R.id.btn_hub_text_encoding).performClick();
            AlertDialog dialog = ShadowAlertDialog.getLatestAlertDialog();
            assertNotNull(dialog);
            // Index 0 = Auto, 1 = Shift-JIS, 2 = GBK, 3 = UTF-8
            Shadows.shadowOf(dialog).clickOnItem(2);
            assertEquals(GameTextEncoding.GBK, GameTextEncoding.get(context, sys4Dir));
            assertEquals("GBK", encValue.getText().toString());
            assertEquals("editing the running game's encoding must warn about a restart",
                    sys4Act.getString(R.string.game_restart_required_toast),
                    ShadowToast.getTextOfLatestToast());
            assertFalse(dialog.isShowing());

            sys4Act.findViewById(R.id.btn_hub_text_encoding).performClick();
            AlertDialog utf8Dialog = ShadowAlertDialog.getLatestAlertDialog();
            assertNotNull(utf8Dialog);
            Shadows.shadowOf(utf8Dialog).clickOnItem(3);
            assertEquals(GameTextEncoding.UTF8, GameTextEncoding.get(context, sys4Dir));
            assertEquals("UTF-8", encValue.getText().toString());
            assertFalse(utf8Dialog.isShowing());

            GameCatalog.INSTANCE.clearRunningGameRoot(sys4Act);
            Shadows.shadowOf(manager).setProcesses(Collections.emptyList());

            // 2. Legacy System 3 hides the encoding row.
            Intent sys3Intent = new Intent(context, GameHubActivity.class);
            sys3Intent.putExtra(GameHubActivity.EXTRA_GAME_ID, sys3Id);
            sys3Intent.putExtra(GameHubActivity.EXTRA_GAME_PATH, sys3Dir.getPath());
            GameHubActivity sys3Act = Robolectric.buildActivity(GameHubActivity.class, sys3Intent).create().resume().get();
            assertEquals(View.GONE, sys3Act.findViewById(R.id.hub_text_encoding_row).getVisibility());
        } finally {
            GameCatalog.INSTANCE.clearRunningGameRoot(context);
            ActivityManager manager = context.getSystemService(ActivityManager.class);
            if (manager != null) {
                Shadows.shadowOf(manager).setProcesses(Collections.emptyList());
            }
            GameTextEncoding.clear(context, sys4Dir);
            GameTextEncoding.clear(context, sys3Dir);
            deleteRecursively(sys4Dir);
            deleteRecursively(sys3Dir);
        }
    }
}
