package io.github.kichikuou.xsystem4;

import static org.junit.Assert.*;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.Calendar;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;

public class Rance10UidManagerTest {
    @Rule public TemporaryFolder temp = new TemporaryFolder();

    private static void writeText(File file, String content) throws IOException {
        Files.write(file.toPath(), content.getBytes(StandardCharsets.UTF_8));
    }

    private static String readText(File file) throws IOException {
        return new String(Files.readAllBytes(file.toPath()), StandardCharsets.UTF_8);
    }

    @Test public void normalizeUidAcceptsRawDigitsAndPrefixAndRejectsInvalid() {
        assertEquals("604922342518", Rance10UidManager.normalizeUidInput("604922342518"));
        assertEquals("604922342518", Rance10UidManager.normalizeUidInput("  DKuid:604922342518\r\n"));
        assertEquals("114514", Rance10UidManager.normalizeUidInput("dkuid: 114514 "));
        assertNull(Rance10UidManager.normalizeUidInput(""));
        assertNull(Rance10UidManager.normalizeUidInput("DKuid:"));
        assertNull(Rance10UidManager.normalizeUidInput("12345abc"));
        assertNull(Rance10UidManager.normalizeUidInput("123456789012345678901234567890123")); // 33 digits
    }

    @Test public void generateRandomUidMatchesRibuluoFormula() {
        Calendar cal = Calendar.getInstance();
        cal.set(2026, Calendar.DECEMBER, 24, 15, 30, 0); // month=12->22, day=24->34, hour=15->25
        String uid = Rance10UidManager.generateRandomUid(cal, new int[]{6, 7, 8});
        assertEquals("607492234258", uid);
        assertEquals(12, uid.length());
    }

    @Test public void writeReadBindCacheAndClearLifecycle() throws Exception {
        File dir = temp.newFolder();
        Rance10UidState empty = Rance10UidManager.readState(dir);
        assertNull(empty.getUid());
        assertFalse(empty.getHasUidFile());
        assertFalse(empty.getHasBoundFile());
        assertFalse(empty.isBoundLocally());
        assertFalse(empty.isLaunchConfigConflict());

        Rance10UidWriteResult res = Rance10UidManager.writeUid(dir, "DKuid:604922342518");
        assertTrue(res instanceof Rance10UidWriteResult.Success);
        Rance10UidState afterWrite = ((Rance10UidWriteResult.Success) res).getState();
        assertEquals("604922342518", afterWrite.getUid());
        assertTrue(afterWrite.getHasUidFile());
        assertFalse(afterWrite.isBoundLocally());
        assertEquals("DKuid:604922342518", readText(new File(dir, "AsraTest.ini")));

        writeText(new File(dir, "AsraBound.ini"), "bound:604922342518\r\n");
        Rance10UidState bound = Rance10UidManager.readState(dir);
        assertTrue(bound.isBoundLocally());
        assertEquals("604922342518", bound.getBoundUid());

        // Writing a different UID automatically clears stale AsraBound.ini
        Rance10UidWriteResult changed = Rance10UidManager.writeUid(dir, "114514");
        assertTrue(changed instanceof Rance10UidWriteResult.Success);
        Rance10UidState afterChange = ((Rance10UidWriteResult.Success) changed).getState();
        assertEquals("114514", afterChange.getUid());
        assertFalse(afterChange.getHasBoundFile());
        assertFalse(afterChange.isBoundLocally());

        // Re-create bind cache and reset only bind cache
        writeText(new File(dir, "AsraBound.ini"), "bound:114514");
        assertTrue(Rance10UidManager.readState(dir).isBoundLocally());
        Rance10UidWriteResult resetRes = Rance10UidManager.clearBoundCache(dir);
        assertTrue(resetRes instanceof Rance10UidWriteResult.Success);
        assertEquals("114514", ((Rance10UidWriteResult.Success) resetRes).getState().getUid());
        assertFalse(((Rance10UidWriteResult.Success) resetRes).getState().getHasBoundFile());

        // Clear all UID files
        writeText(new File(dir, "AsraBound.ini"), "bound:114514");
        Rance10UidWriteResult clearRes = Rance10UidManager.clearUid(dir);
        assertTrue(clearRes instanceof Rance10UidWriteResult.Success);
        assertFalse(new File(dir, "AsraTest.ini").exists());
        assertFalse(new File(dir, "AsraBound.ini").exists());
    }

    @Test public void launchConfigConflictIsProtectedFromWriteAndClear() throws Exception {
        File dir = temp.newFolder();
        String ini = "CodeName = \"Rance10.ain\"\r\nGameName = \"Rance 10\"\r\n";
        File iniFile = new File(dir, "AsraTest.ini");
        writeText(iniFile, ini);

        Rance10UidState state = Rance10UidManager.readState(dir);
        assertTrue(state.isLaunchConfigConflict());
        assertNull(state.getUid());

        assertTrue(Rance10UidManager.writeUid(dir, "604922342518") instanceof Rance10UidWriteResult.LaunchConfigConflict);
        assertTrue(Rance10UidManager.clearUid(dir) instanceof Rance10UidWriteResult.LaunchConfigConflict);
        assertEquals(ini, readText(iniFile));
    }

    @Test public void bomAndTrailingNewlinesAreParsedCorrectly() throws Exception {
        File dir = temp.newFolder();
        writeText(new File(dir, "AsraTest.ini"), "\uFEFFDKuid:909492234259\r\n");
        writeText(new File(dir, "AsraBound.ini"), "\uFEFFbound:909492234259\n");

        Rance10UidState state = Rance10UidManager.readState(dir);
        assertEquals("909492234259", state.getUid());
        assertEquals("909492234259", state.getBoundUid());
        assertTrue(state.isBoundLocally());
    }
}
