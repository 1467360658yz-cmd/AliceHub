package io.github.kichikuou.xsystem4;

import static org.junit.Assert.*;

import java.io.File;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.concurrent.CancellationException;
import kotlin.Unit;
import kotlin.jvm.functions.Function0;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;

public class Iso9660ExtractorTest {
    @Rule public TemporaryFolder temp = new TemporaryFolder();

    private File image(int... links) throws IOException {
        byte[] bytes = new byte[24 * 2048];
        ByteBuffer buffer = ByteBuffer.wrap(bytes).order(ByteOrder.LITTLE_ENDIAN);
        bytes[16 * 2048] = 1;
        System.arraycopy("CD001".getBytes(StandardCharsets.US_ASCII), 0, bytes, 16 * 2048 + 1, 5);
        buffer.putInt(16 * 2048 + 158, 20);
        buffer.putInt(16 * 2048 + 166, 2048);
        for (int i = 0; i < links.length; i += 2) {
            int offset = links[i] * 2048;
            bytes[offset] = 38;
            buffer.putInt(offset + 2, links[i + 1]);
            buffer.putInt(offset + 10, 2048);
            bytes[offset + 25] = 2;
            bytes[offset + 32] = 4;
            System.arraycopy("LOOP".getBytes(StandardCharsets.US_ASCII), 0, bytes, offset + 33, 4);
        }
        File file = temp.newFile();
        Files.write(file.toPath(), bytes);
        return file;
    }

    private int extract(File iso, Function0<Unit> checkCancelled) throws IOException {
        return Iso9660Extractor.INSTANCE.extractFileToDirectory(
                iso, temp.newFolder(), path -> false, false, checkCancelled, null, null);
    }

    @Test(timeout = 2000) public void cyclicDirectoriesAreRejected() throws IOException {
        for (File iso : new File[]{image(20, 20), image(20, 21, 21, 20)}) {
            assertFalse(Iso9660Extractor.INSTANCE.containsGameRoot(iso));
            IOException error = assertThrows(IOException.class, () -> extract(iso, null));
            assertTrue(error.getMessage().contains("Cyclic or repeated ISO directory extent"));
        }
    }

    @Test(timeout = 2000) public void scanCancellationIsNotSwallowed() throws IOException {
        File iso = image(20, 21);
        int[] checks = {0};
        CancellationException cancelled = new CancellationException("cancel scan");
        CancellationException error = assertThrows(CancellationException.class, () ->
                Iso9660Extractor.INSTANCE.containsGameRoot(iso, null, null, () -> {
                    if (++checks[0] == 4) throw cancelled;
                    return Unit.INSTANCE;
                }));
        assertSame(cancelled, error);
        assertEquals(4, checks[0]);
    }

    @Test(timeout = 2000) public void extractionScanHonorsCancellation() throws IOException {
        File iso = image(20, 21);
        int[] checks = {0};
        assertThrows(CancellationException.class, () -> extract(iso, () -> {
            if (++checks[0] == 2) throw new CancellationException();
            return Unit.INSTANCE;
        }));
        assertEquals(2, checks[0]);
    }

    @Test public void emptyAndAcyclicDirectoriesTerminateNormally() throws IOException {
        for (File iso : new File[]{image(), image(20, 21)}) {
            assertFalse(Iso9660Extractor.INSTANCE.containsGameRoot(iso));
            assertEquals(0, extract(iso, null));
        }
    }

    private File nestedFileIso(byte[] payload) throws IOException {
        byte[] bytes = new byte[25 * 2048];
        ByteBuffer buffer = ByteBuffer.wrap(bytes).order(ByteOrder.LITTLE_ENDIAN);
        // Primary Volume Descriptor at sector 16 -> root dir at sector 20
        bytes[16 * 2048] = 1;
        System.arraycopy("CD001".getBytes(StandardCharsets.US_ASCII), 0, bytes, 16 * 2048 + 1, 5);
        buffer.putInt(16 * 2048 + 158, 20);
        buffer.putInt(16 * 2048 + 166, 2048);

        // Sector 20 (root): directory "MANUAL" at sector 21
        int off = 20 * 2048;
        byte[] name = "MANUAL".getBytes(StandardCharsets.US_ASCII);
        bytes[off] = (byte) (34 + name.length);
        buffer.putInt(off + 2, 21);
        buffer.putInt(off + 10, 2048);
        bytes[off + 25] = 2; // directory
        bytes[off + 32] = (byte) name.length;
        System.arraycopy(name, 0, bytes, off + 33, name.length);

        // Sector 21 (MANUAL): directory "IMG" at sector 22
        off = 21 * 2048;
        name = "IMG".getBytes(StandardCharsets.US_ASCII);
        bytes[off] = (byte) (34 + name.length);
        buffer.putInt(off + 2, 22);
        buffer.putInt(off + 10, 2048);
        bytes[off + 25] = 2; // directory
        bytes[off + 32] = (byte) name.length;
        System.arraycopy(name, 0, bytes, off + 33, name.length);

        // Sector 22 (MANUAL/IMG): file "PAGE.JPG;1" at sector 23
        off = 22 * 2048;
        name = "PAGE.JPG;1".getBytes(StandardCharsets.US_ASCII);
        bytes[off] = (byte) (34 + name.length);
        buffer.putInt(off + 2, 23);
        buffer.putInt(off + 10, payload.length);
        bytes[off + 25] = 0; // regular file
        bytes[off + 32] = (byte) name.length;
        System.arraycopy(name, 0, bytes, off + 33, name.length);

        System.arraycopy(payload, 0, bytes, 23 * 2048, payload.length);
        File file = temp.newFile("nested.iso");
        Files.write(file.toPath(), bytes);
        return file;
    }

    @Test public void extractionMarksNestedSubdirsWithNoMediaBeforeWritingFilesWhenStagingRootIsMarked()
            throws IOException {
        byte[] payload = "FAKE_JPG_DATA".getBytes(StandardCharsets.US_ASCII);
        File iso = nestedFileIso(payload);

        // When staging root has .nomedia, nested subdirectories get .nomedia BEFORE payload files are written.
        File markedOut = temp.newFolder("iso-marked");
        assertTrue(new File(markedOut, AppStorage.NOMEDIA).createNewFile());
        boolean[] sawNoMediaBeforeFileWrite = {false};
        int count = Iso9660Extractor.INSTANCE.extractFileToDirectory(
                iso,
                markedOut,
                path -> false,
                false,
                null,
                (outFile, relPath) -> {
                    assertFalse("Payload file should not exist before write begins", outFile.exists());
                    assertTrue("Parent MANUAL/.nomedia must exist before write",
                            new File(markedOut, "MANUAL/" + AppStorage.NOMEDIA).isFile());
                    assertTrue("Parent MANUAL/IMG/.nomedia must exist before write",
                            new File(markedOut, "MANUAL/IMG/" + AppStorage.NOMEDIA).isFile());
                    sawNoMediaBeforeFileWrite[0] = true;
                    return Unit.INSTANCE;
                },
                null
        );
        assertEquals(1, count);
        assertTrue(sawNoMediaBeforeFileWrite[0]);
        assertArrayEquals(payload, Files.readAllBytes(new File(markedOut, "MANUAL/IMG/PAGE.JPG").toPath()));

        // Without staging root .nomedia, no .nomedia markers are added.
        File unmarkedOut = temp.newFolder("iso-unmarked");
        assertEquals(1, Iso9660Extractor.INSTANCE.extractFileToDirectory(
                iso, unmarkedOut, path -> false, false, null, null, null));
        assertFalse(new File(unmarkedOut, "MANUAL/" + AppStorage.NOMEDIA).exists());
        assertFalse(new File(unmarkedOut, "MANUAL/IMG/" + AppStorage.NOMEDIA).exists());
    }
}
