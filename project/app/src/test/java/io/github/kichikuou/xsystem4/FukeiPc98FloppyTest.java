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
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import java.util.zip.CRC32;

public class FukeiPc98FloppyTest {
    @Rule
    public TemporaryFolder tmp = new TemporaryFolder();

    private static byte[] make256BytesWithCrc32(long target) {
        byte[] buf = new byte[256];
        long[] table = new long[256];
        int[] rev = new int[256];
        for (int i = 0; i < 256; i++) {
            long v = i;
            for (int j = 0; j < 8; j++) {
                v = ((v & 1L) != 0) ? ((v >>> 1) ^ 0xedb88320L) : (v >>> 1);
            }
            table[i] = v;
            rev[(int) (v >>> 24)] = i;
        }
        long forward = 0xffffffffL;
        for (int i = 0; i < 252; i++) {
            forward = (forward >>> 8) ^ table[(int) ((forward ^ (buf[i] & 0xffL)) & 0xffL)];
        }
        long r = (target ^ 0xffffffffL) & 0xffffffffL;
        int[] idx = new int[4];
        for (int i = 3; i >= 0; i--) {
            idx[i] = rev[(int) (r >>> 24)];
            r = ((r ^ table[idx[i]]) << 8) & 0xffffffffL;
        }
        for (int i = 0; i < 4; i++) {
            byte b = (byte) ((forward ^ idx[i]) & 0xffL);
            buf[252 + i] = b;
            forward = (forward >>> 8) ^ table[(int) ((forward ^ (b & 0xffL)) & 0xffL)];
        }
        CRC32 check = new CRC32();
        check.update(buf);
        assertEquals(target & 0xffffffffL, check.getValue());
        return buf;
    }

    private static void setFat12(byte[] raw, int fatOff, int cluster, int value) {
        int off = fatOff + (cluster * 3) / 2;
        int cur = (raw[off] & 0xFF) | ((raw[off + 1] & 0xFF) << 8);
        if ((cluster & 1) != 0) {
            cur = (cur & 0x000F) | ((value & 0x0FFF) << 4);
        } else {
            cur = (cur & 0xF000) | (value & 0x0FFF);
        }
        raw[off] = (byte) (cur & 0xFF);
        raw[off + 1] = (byte) ((cur >>> 8) & 0xFF);
    }

    private static void writeDirEntry(byte[] raw, int off, String name8, String ext3, int attr, int cluster, int size) {
        byte[] n = Arrays.copyOf(name8.getBytes(StandardCharsets.US_ASCII), 8);
        byte[] e = Arrays.copyOf(ext3.getBytes(StandardCharsets.US_ASCII), 3);
        for (int i = name8.length(); i < 8; i++) n[i] = ' ';
        for (int i = ext3.length(); i < 3; i++) e[i] = ' ';
        System.arraycopy(n, 0, raw, off, 8);
        System.arraycopy(e, 0, raw, off + 8, 3);
        raw[off + 11] = (byte) attr;
        raw[off + 26] = (byte) (cluster & 0xFF);
        raw[off + 27] = (byte) ((cluster >>> 8) & 0xFF);
        raw[off + 28] = (byte) (size & 0xFF);
        raw[off + 29] = (byte) ((size >>> 8) & 0xFF);
        raw[off + 30] = (byte) ((size >>> 16) & 0xFF);
        raw[off + 31] = (byte) ((size >>> 24) & 0xFF);
    }

    /** Builds a synthetic Anex86 1.2MB PC-98 2HD FDI image with IO.SYS + FUKEI/ subdirectory. */
    private static byte[] buildSyntheticFukeiFdi(byte[] adiskData, byte[] acgData) {
        final int hdrSize = 4096;
        final int bps = 1024;
        final int totSectors = 1232;
        final int fddSize = bps * totSectors;
        byte[] fdi = new byte[hdrSize + fddSize];
        ByteBuffer hdr = ByteBuffer.wrap(fdi, 0, 32).order(ByteOrder.LITTLE_ENDIAN);
        hdr.putInt(0);          // zero
        hdr.putInt(0x90);       // 2HD
        hdr.putInt(hdrSize);
        hdr.putInt(fddSize);
        hdr.putInt(bps);
        hdr.putInt(8);          // sectors
        hdr.putInt(2);          // heads
        hdr.putInt(77);         // cylinders

        byte[] raw = new byte[fddSize];
        raw[0] = (byte) 0xEB;
        raw[1] = 0x3C;
        raw[2] = (byte) 0x90;
        System.arraycopy("NEC  5.0".getBytes(StandardCharsets.US_ASCII), 0, raw, 3, 8);
        ByteBuffer bpb = ByteBuffer.wrap(raw, 11, 20).order(ByteOrder.LITTLE_ENDIAN);
        bpb.putShort((short) bps);   // +11 bps
        bpb.put((byte) 1);           // +13 spc
        bpb.putShort((short) 1);     // +14 rsv
        bpb.put((byte) 2);           // +16 nfats
        bpb.putShort((short) 192);   // +17 rootEnt
        bpb.putShort((short) totSectors); // +19 tot16
        bpb.put((byte) 0xFE);        // +21 media
        bpb.putShort((short) 2);     // +22 spf

        int fatOff = bps;
        int rootOff = (1 + 2 * 2) * bps; // sector 5
        int dataOff = rootOff + 6 * bps; // 192 * 32 = 6144 = 6 sectors

        // Cluster 2: IO.SYS (boot system file, should be skipped)
        setFat12(raw, fatOff, 2, 0xFFF);
        // Cluster 3: FUKEI/ directory
        setFat12(raw, fatOff, 3, 0xFFF);
        // Cluster 4: ADISK.DAT
        setFat12(raw, fatOff, 4, 0xFFF);
        // Cluster 5: ACG.DAT
        setFat12(raw, fatOff, 5, 0xFFF);

        writeDirEntry(raw, rootOff, "IO", "SYS", 0x27, 2, 32);
        writeDirEntry(raw, rootOff + 32, "FUKEI", "", 0x10, 3, 0);

        int fukeiDirOff = dataOff + (3 - 2) * bps;
        writeDirEntry(raw, fukeiDirOff, "ADISK", "DAT", 0x20, 4, adiskData.length);
        writeDirEntry(raw, fukeiDirOff + 32, "ACG", "DAT", 0x20, 5, acgData.length);

        System.arraycopy(adiskData, 0, raw, dataOff + (4 - 2) * bps, adiskData.length);
        System.arraycopy(acgData, 0, raw, dataOff + (5 - 2) * bps, acgData.length);

        System.arraycopy(raw, 0, fdi, hdrSize, fddSize);
        return fdi;
    }

    /** Builds a minimal valid 2048x2048 1bpp PC-98 FONT.bmp (optionally populated in GB2312 rows 85..87). */
    private static byte[] buildPc98FontBmp(boolean populateGb2312Ext) {
        final int dataOff = 62;
        final int planeSize = 256 * 2048;
        byte[] bmp = new byte[dataOff + planeSize];
        bmp[0] = 'B';
        bmp[1] = 'M';
        ByteBuffer h = ByteBuffer.wrap(bmp, 2, 60).order(ByteOrder.LITTLE_ENDIAN);
        h.putInt(bmp.length);
        h.putInt(0);
        h.putInt(dataOff);
        h.putInt(40);        // BITMAPINFOHEADER
        h.putInt(2048);      // width
        h.putInt(2048);      // height (bottom-up)
        h.putShort((short) 1);
        h.putShort((short) 1);
        h.putInt(0);         // BI_RGB
        h.putInt(planeSize);
        h.putInt(0);
        h.putInt(0);
        h.putInt(2);
        h.putInt(0);
        // Palette: 0 = black (ink), 1 = white (bg)
        h.putInt(0x00000000);
        h.putInt(0x00FFFFFF);

        // Fill background with white (0xFF)
        Arrays.fill(bmp, dataOff, bmp.length, (byte) 0xFF);
        if (populateGb2312Ext) {
            for (int ry = 0x21; ry < 0x21 + 40; ry++) {
                int y = ry * 16;
                int srcY = 2047 - y;
                bmp[dataOff + srcY * 256 + 85 * 2] = 0x00; // ink pixels in GB2312 zone 85
            }
        }
        return bmp;
    }

    @Test
    public void fukeiCatalogMetadataAliasesAndClassificationWork() throws Exception {
        List<String> order = GameCatalog.builtInSelectOrder();
        assertEquals(173, order.size());
        assertTrue(order.contains(GameCatalog.ID_FUKEI));

        GameDescriptor desc = GameCatalog.INSTANCE.descriptorForWithResolver(GameCatalog.ID_FUKEI, null, resId -> "fukei");
        assertEquals(GameCatalog.ID_FUKEI, desc.getId());
        assertEquals("FukeiSanVX", desc.getDefaultDirName());
        assertTrue(desc.getSupportsOnlineBaseInstall());
        assertEquals(OnlineInstaller.FUKEI_CDN_URL, desc.getOnlineBaseCdnUrl());
        assertTrue(desc.getHasChinese());
        assertEquals(AppSettings.DEFAULT_FUKEI_BYTES, AppSettings.INSTANCE.defaultBaseGameSizeForUrl(OnlineInstaller.FUKEI_CDN_URL));
        assertTrue(GameModifierBridge.INSTANCE.isNonModifierBuiltInGameDir(null, desc.getDefaultDirName(), null));

        GameSortInfo sortInfo = GameSortMetadata.INSTANCE.forGame(GameCatalog.ID_FUKEI);
        assertNotNull(sortInfo);
        assertEquals("1989-07-15", sortInfo.getReleaseDate());
        assertNull(sortInfo.getRating());

        assertTrue(GameCatalog.INSTANCE.isFukeiAlias("Fukei-san VX"));
        assertTrue(GameCatalog.INSTANCE.isFukeiAlias("婦警さんVX"));
        assertTrue(GameCatalog.INSTANCE.isFukeiAlias("妇警小姐VX"));
        assertTrue(GameCatalog.INSTANCE.isFukeiAlias("女警小姐VX"));
        assertFalse(GameCatalog.INSTANCE.isFukeiAlias("Rance10"));

        File crcDir = tmp.newFolder("OpaqueFukei");
        Files.write(new File(crcDir, "ADISK.DAT").toPath(), make256BytesWithCrc32(0x026de326L));
        Files.write(new File(crcDir, "ACG.DAT").toPath(), new byte[32]);
        assertEquals(GameCatalog.ID_FUKEI, GameCatalog.INSTANCE.classifyDirectory(crcDir, "OpaqueFukei", null, "OpaqueFukei"));
        assertFalse(GameCatalog.hasLocalChineseMarkers(crcDir));

        // Japanese FONT.bmp must NOT flip to Chinese; GB2312 FONT.bmp MUST flip to Chinese.
        File fontBmp = new File(crcDir, "FONT.bmp");
        Files.write(fontBmp.toPath(), buildPc98FontBmp(false));
        assertTrue(Pc98FloppyExtractor.INSTANCE.isValidPc98FontBmp(fontBmp));
        assertFalse(Pc98FloppyExtractor.INSTANCE.isChinesePc98FontBmp(fontBmp));
        assertFalse(GameCatalog.hasLocalChineseMarkers(crcDir));

        Files.write(fontBmp.toPath(), buildPc98FontBmp(true));
        assertTrue(Pc98FloppyExtractor.INSTANCE.isChinesePc98FontBmp(fontBmp));
        assertTrue(GameCatalog.hasLocalChineseMarkers(crcDir));
        Item item = new Item("FukeiSanVX", crcDir, crcDir, null, null, null);
        assertTrue(GameCatalog.hasChineseTranslation(desc, item, null));
    }

    @Test
    public void pc98FloppyExtractorExtractsFdiAndCopiesCompanionFont() throws Exception {
        byte[] adisk = make256BytesWithCrc32(0x026de326L);
        byte[] acg = "GL3_STUB_DATA".getBytes(StandardCharsets.US_ASCII);
        File stage0 = tmp.newFolder("stage0");
        File fdiFile = new File(stage0, "FUKEI.fdi");
        Files.write(fdiFile.toPath(), buildSyntheticFukeiFdi(adisk, acg));
        File siblingFont = new File(stage0, "FONT.bmp");
        Files.write(siblingFont.toPath(), buildPc98FontBmp(true));

        assertTrue(ArchiveExtractor.INSTANCE.isSupportedArchiveName("FUKEI.fdi"));
        assertTrue(Pc98FloppyExtractor.INSTANCE.isFdiFile(fdiFile));
        assertTrue(Pc98FloppyExtractor.INSTANCE.containsGameRoot(fdiFile, null, GameCatalog.ID_FUKEI));
        assertFalse(Pc98FloppyExtractor.INSTANCE.containsGameRoot(fdiFile, null, GameCatalog.ID_TENGU));
        assertTrue(Pc98FloppyExtractor.INSTANCE.containsGameRoot(fdiFile, null, null));

        File outDir = tmp.newFolder("stage1");
        int count = Pc98FloppyExtractor.INSTANCE.extractFileToDirectory(fdiFile, outDir, rel -> false, false, null, null, null);
        assertEquals(2, count);
        assertFalse("DOS boot file IO.SYS should be skipped", new File(outDir, "IO.SYS").exists());

        File gameDir = new File(outDir, "FUKEI");
        assertTrue(gameDir.isDirectory());
        assertArrayEquals(adisk, Files.readAllBytes(new File(gameDir, "ADISK.DAT").toPath()));
        assertArrayEquals(acg, Files.readAllBytes(new File(gameDir, "ACG.DAT").toPath()));

        assertTrue(Pc98FloppyExtractor.INSTANCE.copyCompanionFontIfNeeded(Collections.singletonList(stage0), gameDir));
        assertTrue(new File(gameDir, "FONT.bmp").isFile());
        assertTrue(GameCatalog.hasLocalChineseMarkers(gameDir));
        assertEquals(GameCatalog.ID_FUKEI, GameCatalog.INSTANCE.classifyDirectory(gameDir, "FUKEI", null, "FUKEI"));
    }

    @Test
    public void pc98FloppyExtractorRejectsTruncatedChainAndZeroStartClusterForNonEmptyFile() throws Exception {
        byte[] adisk = make256BytesWithCrc32(0x026de326L);
        byte[] acg = "GL3_STUB_DATA".getBytes(StandardCharsets.US_ASCII);

        // Case 1: Declared size exceeds FAT cluster chain (2048 bytes declared, single 1024-byte cluster allocated)
        byte[] shortChainFdi = buildSyntheticFukeiFdi(adisk, acg);
        int fukeiDirOff = 4096 + (11 + (3 - 2)) * 1024;
        // ACG.DAT is the 2nd directory entry (+32); size field is at +28
        ByteBuffer.wrap(shortChainFdi).order(ByteOrder.LITTLE_ENDIAN).putInt(fukeiDirOff + 32 + 28, 2048);
        File shortFile = tmp.newFile("short_chain.fdi");
        Files.write(shortFile.toPath(), shortChainFdi);
        try {
            Pc98FloppyExtractor.INSTANCE.extractFileToDirectory(shortFile, tmp.newFolder("out_short"), rel -> false, false, null, null, null);
            fail("Expected IOException for truncated FAT chain");
        } catch (java.io.IOException expected) {
            assertTrue(expected.getMessage().contains("Truncated FAT"));
        }

        // Case 2: Non-empty file with startCluster == 0
        byte[] zeroClusterFdi = buildSyntheticFukeiFdi(adisk, acg);
        ByteBuffer.wrap(zeroClusterFdi).order(ByteOrder.LITTLE_ENDIAN).putShort(fukeiDirOff + 32 + 26, (short) 0);
        File zeroFile = tmp.newFile("zero_cluster.fdi");
        Files.write(zeroFile.toPath(), zeroClusterFdi);
        try {
            Pc98FloppyExtractor.INSTANCE.extractFileToDirectory(zeroFile, tmp.newFolder("out_zero"), rel -> false, false, null, null, null);
            fail("Expected IOException for invalid start cluster 0");
        } catch (java.io.IOException expected) {
            assertTrue(expected.getMessage().contains("Invalid starting cluster"));
        }
    }

    /** Builds a synthetic raw headerless PC-98 2HD .hdm floppy image (1,261,568 bytes). */
    private static byte[] buildSyntheticHdm(byte[] adiskData, byte[] acgData) {
        final int bps = 1024;
        final int totSectors = 1232;
        byte[] raw = new byte[bps * totSectors];
        raw[0] = (byte) 0xEB;
        raw[1] = 0x1C;
        raw[2] = (byte) 0x90;
        System.arraycopy("NEC 2.00".getBytes(StandardCharsets.US_ASCII), 0, raw, 3, 8);
        ByteBuffer bpb = ByteBuffer.wrap(raw, 11, 20).order(ByteOrder.LITTLE_ENDIAN);
        bpb.putShort((short) bps);        // +11 bps
        bpb.put((byte) 1);                // +13 spc
        bpb.putShort((short) 1);          // +14 rsv
        bpb.put((byte) 2);                // +16 nfats
        bpb.putShort((short) 192);        // +17 rootEnt
        bpb.putShort((short) totSectors); // +19 tot16
        bpb.put((byte) 0xFE);             // +21 media
        bpb.putShort((short) 2);          // +22 spf
        bpb.putShort((short) 8);          // +24 spt
        bpb.putShort((short) 2);          // +26 heads

        int fatOff = bps;
        int rootOff = 5 * bps;
        int dataOff = 11 * bps;
        raw[fatOff] = (byte) 0xFE;
        raw[fatOff + 1] = (byte) 0xFF;
        raw[fatOff + 2] = (byte) 0xFF;
        setFat12(raw, fatOff, 2, 0xFFF);
        setFat12(raw, fatOff, 3, 0xFFF);
        setFat12(raw, fatOff, 4, 0xFFF);

        writeDirEntry(raw, rootOff, "COMMAND", "COM", 0x20, 2, 16);
        writeDirEntry(raw, rootOff + 32, "ADISK", "DAT", 0x20, 3, adiskData.length);
        writeDirEntry(raw, rootOff + 64, "ACG", "DAT", 0x20, 4, acgData.length);
        System.arraycopy(adiskData, 0, raw, dataOff + (3 - 2) * bps, adiskData.length);
        System.arraycopy(acgData, 0, raw, dataOff + (4 - 2) * bps, acgData.length);
        return raw;
    }

    /** Builds a synthetic Anex86 .hdi hard disk image with a PC-98 partition table at sector 1. */
    private static byte[] buildSyntheticPartitionedHdi(byte[] adiskData, byte[] acgData) {
        final int hdrSize = 4096;
        final int secSize = 512;
        final int spt = 17;
        final int heads = 4;
        final int cyls = 40;
        final int hddSize = secSize * spt * heads * cyls;
        byte[] hdi = new byte[hdrSize + hddSize];
        ByteBuffer hdr = ByteBuffer.wrap(hdi, 0, 32).order(ByteOrder.LITTLE_ENDIAN);
        hdr.putInt(0);        // zero
        hdr.putInt(5);        // hddType
        hdr.putInt(hdrSize);
        hdr.putInt(hddSize);
        hdr.putInt(secSize);
        hdr.putInt(spt);
        hdr.putInt(heads);
        hdr.putInt(cyls);

        // PC-98 partition entry 0 at headerSize + secSize: starts at cylinder 1, head 0, sector 0 (LBA 68)
        int ptOff = hdrSize + secSize;
        hdi[ptOff] = 0x20;              // mid (MS-DOS)
        hdi[ptOff + 1] = (byte) 0x81;   // sid (active)
        hdi[ptOff + 8] = 0;             // st_s
        hdi[ptOff + 9] = 0;             // st_h
        hdi[ptOff + 10] = 1;            // st_c lo
        hdi[ptOff + 11] = 0;            // st_c hi
        int startLba = 1 * heads * spt; // 68
        int partOff = hdrSize + startLba * secSize;

        final int bps = 1024;
        final int spc = 2;
        final int totSectors = 1000;
        hdi[partOff] = (byte) 0xEB;
        hdi[partOff + 1] = 0x45;
        hdi[partOff + 2] = (byte) 0x90;
        ByteBuffer bpb = ByteBuffer.wrap(hdi, partOff + 11, 20).order(ByteOrder.LITTLE_ENDIAN);
        bpb.putShort((short) bps);        // +11 bps
        bpb.put((byte) spc);              // +13 spc
        bpb.putShort((short) 1);          // +14 rsv
        bpb.put((byte) 2);                // +16 nfats
        bpb.putShort((short) 512);        // +17 rootEnt
        bpb.putShort((short) totSectors); // +19 tot16
        bpb.put((byte) 0xF8);             // +21 media
        bpb.putShort((short) 4);          // +22 spf

        int fatOff = partOff + bps;
        int rootOff = partOff + (1 + 2 * 4) * bps;
        int dataOff = rootOff + (512 * 32);
        hdi[fatOff] = (byte) 0xFE;
        hdi[fatOff + 1] = (byte) 0xFF;
        hdi[fatOff + 2] = (byte) 0xFF;
        setFat12(hdi, fatOff, 2, 0xFFF);
        setFat12(hdi, fatOff, 3, 0xFFF);
        setFat12(hdi, fatOff, 4, 0xFFF);

        writeDirEntry(hdi, rootOff, "DBLSPACE", "BIN", 0x27, 2, 64);
        writeDirEntry(hdi, rootOff + 32, "ADISK", "DAT", 0x20, 3, adiskData.length);
        writeDirEntry(hdi, rootOff + 64, "ACG", "DAT", 0x20, 4, acgData.length);
        int clusterBytes = spc * bps;
        System.arraycopy(adiskData, 0, hdi, dataOff + (3 - 2) * clusterBytes, adiskData.length);
        System.arraycopy(acgData, 0, hdi, dataOff + (4 - 2) * clusterBytes, acgData.length);
        return hdi;
    }

    @Test
    public void bunkasaiAndNingyoCatalogMetadataAliasesAndCrcClassificationWork() throws Exception {
        List<String> order = GameCatalog.builtInSelectOrder();
        assertEquals(173, order.size());
        assertTrue(order.contains(GameCatalog.ID_BUNKASAI));
        assertTrue(order.contains(GameCatalog.ID_NINGYO));

        // Bunkasai descriptor, sort info, aliases, and Rance III Option Set disambiguation
        GameDescriptor bunkasaiDesc = GameCatalog.INSTANCE.descriptorForWithResolver(GameCatalog.ID_BUNKASAI, null, resId -> "bunkasai");
        assertEquals("AbunaiBunkasai", bunkasaiDesc.getDefaultDirName());
        assertTrue(bunkasaiDesc.getSupportsOnlineBaseInstall());
        assertEquals(OnlineInstaller.BUNKASAI_CDN_URL, bunkasaiDesc.getOnlineBaseCdnUrl());
        assertEquals(AppSettings.DEFAULT_BUNKASAI_BYTES, AppSettings.INSTANCE.defaultBaseGameSizeForUrl(OnlineInstaller.BUNKASAI_CDN_URL));
        assertFalse(bunkasaiDesc.getHasChinese());
        assertTrue(GameModifierBridge.INSTANCE.isNonModifierBuiltInGameDir(null, bunkasaiDesc.getDefaultDirName(), null));
        GameSortInfo bunkasaiSort = GameSortMetadata.INSTANCE.forGame(GameCatalog.ID_BUNKASAI);
        assertNotNull(bunkasaiSort);
        assertEquals("1992-02-10", bunkasaiSort.getReleaseDate());
        assertNull(bunkasaiSort.getRating());

        assertTrue(GameCatalog.INSTANCE.isBunkasaiAlias("Abunai Bunkasai Zenya"));
        assertTrue(GameCatalog.INSTANCE.isBunkasaiAlias("あぶない文化祭前夜"));
        assertTrue(GameCatalog.INSTANCE.isBunkasaiAlias("危险的文化祭前夜"));
        assertTrue(GameCatalog.INSTANCE.isBunkasaiAlias("Rance III (Option Set) (Abunai Bunkasai Zenya)"));
        assertFalse(GameCatalog.INSTANCE.isRance3ClassicAlias("Rance III (Option Set) (Abunai Bunkasai Zenya)"));

        File bunkasaiDir = tmp.newFolder("OpaqueBunkasai");
        Files.write(new File(bunkasaiDir, "ADISK.DAT").toPath(), make256BytesWithCrc32(0xc80f99b8L));
        Files.write(new File(bunkasaiDir, "ACG.DAT").toPath(), new byte[32]);
        assertEquals(GameCatalog.ID_BUNKASAI, GameCatalog.INSTANCE.classifyDirectory(bunkasaiDir, "OpaqueBunkasai", null, "OpaqueBunkasai"));

        // Ningyo descriptor, sort info, aliases, and both CD (0xd491e7ab) & PC-9801 (0x00b218b3) CRCs
        GameDescriptor ningyoDesc = GameCatalog.INSTANCE.descriptorForWithResolver(GameCatalog.ID_NINGYO, null, resId -> "ningyo");
        assertEquals("NingyoTsutako", ningyoDesc.getDefaultDirName());
        assertTrue(ningyoDesc.getSupportsOnlineBaseInstall());
        assertEquals(OnlineInstaller.NINGYO_CDN_URL, ningyoDesc.getOnlineBaseCdnUrl());
        assertEquals(AppSettings.DEFAULT_NINGYO_BYTES, AppSettings.INSTANCE.defaultBaseGameSizeForUrl(OnlineInstaller.NINGYO_CDN_URL));
        assertFalse(ningyoDesc.getHasChinese());
        assertTrue(GameModifierBridge.INSTANCE.isNonModifierBuiltInGameDir(null, ningyoDesc.getDefaultDirName(), null));
        GameSortInfo ningyoSort = GameSortMetadata.INSTANCE.forGame(GameCatalog.ID_NINGYO);
        assertNotNull(ningyoSort);
        assertEquals("1996-10-01", ningyoSort.getReleaseDate());
        assertNull(ningyoSort.getRating());

        assertTrue(GameCatalog.INSTANCE.isNingyoAlias("Ningyo -Tsutako-"));
        assertTrue(GameCatalog.INSTANCE.isNingyoAlias("人魚－蘿子－"));
        assertTrue(GameCatalog.INSTANCE.isNingyoAlias("人鱼 -萝子-"));
        assertFalse(GameCatalog.INSTANCE.isNingyoAlias("Ningen Gari"));

        File ningyoPc98Dir = tmp.newFolder("OpaqueNingyoPc98");
        Files.write(new File(ningyoPc98Dir, "ADISK.DAT").toPath(), make256BytesWithCrc32(0x00b218b3L));
        Files.write(new File(ningyoPc98Dir, "ACG.DAT").toPath(), new byte[32]);
        assertEquals(GameCatalog.ID_NINGYO, GameCatalog.INSTANCE.classifyDirectory(ningyoPc98Dir, "OpaqueNingyoPc98", null, "OpaqueNingyoPc98"));

        File ningyoCdDir = tmp.newFolder("OpaqueNingyoCd");
        Files.write(new File(ningyoCdDir, "ADISK.DAT").toPath(), make256BytesWithCrc32(0xd491e7abL));
        Files.write(new File(ningyoCdDir, "ACG.DAT").toPath(), new byte[32]);
        assertEquals(GameCatalog.ID_NINGYO, GameCatalog.INSTANCE.classifyDirectory(ningyoCdDir, "OpaqueNingyoCd", null, "OpaqueNingyoCd"));
    }

    @Test
    public void pc98ExtractorSupportsRawHdmAndPartitionedHdiAndRejectsNonFat() throws Exception {
        // 1. Raw headerless .hdm (Abunai Bunkasai Zenya)
        byte[] bunkasaiAdisk = make256BytesWithCrc32(0xc80f99b8L);
        byte[] bunkasaiAcg = "BUNKASAI_VSP_DATA".getBytes(StandardCharsets.US_ASCII);
        File hdmFile = tmp.newFile("AbunaiBunkasai.hdm");
        Files.write(hdmFile.toPath(), buildSyntheticHdm(bunkasaiAdisk, bunkasaiAcg));

        assertTrue(ArchiveExtractor.INSTANCE.isSupportedArchiveName("AbunaiBunkasai.hdm"));
        assertTrue(Pc98FloppyExtractor.INSTANCE.isFdiName("AbunaiBunkasai.hdm"));
        assertTrue(Pc98FloppyExtractor.INSTANCE.isFdiFile(hdmFile));
        assertTrue(Pc98FloppyExtractor.INSTANCE.containsGameRoot(hdmFile, null, GameCatalog.ID_BUNKASAI));
        assertFalse(Pc98FloppyExtractor.INSTANCE.containsGameRoot(hdmFile, null, GameCatalog.ID_NINGYO));

        File hdmOut = tmp.newFolder("hdm_out");
        assertEquals(2, Pc98FloppyExtractor.INSTANCE.extractFileToDirectory(hdmFile, hdmOut, rel -> false, false, null, null, null));
        assertFalse("COMMAND.COM should be skipped", new File(hdmOut, "COMMAND.COM").exists());
        assertArrayEquals(bunkasaiAdisk, Files.readAllBytes(new File(hdmOut, "ADISK.DAT").toPath()));
        assertArrayEquals(bunkasaiAcg, Files.readAllBytes(new File(hdmOut, "ACG.DAT").toPath()));

        // 2. Partitioned Anex86 .hdi (Ningyo -Tsutako- PC-9801)
        byte[] ningyoAdisk = make256BytesWithCrc32(0x00b218b3L);
        byte[] ningyoAcg = "NINGYO_VSP_DATA".getBytes(StandardCharsets.US_ASCII);
        File hdiFile = tmp.newFile("Ningyo.hdi");
        Files.write(hdiFile.toPath(), buildSyntheticPartitionedHdi(ningyoAdisk, ningyoAcg));

        assertTrue(ArchiveExtractor.INSTANCE.isSupportedArchiveName("Ningyo.hdi"));
        assertTrue(Pc98FloppyExtractor.INSTANCE.isFdiName("Ningyo.hdi"));
        assertTrue(Pc98FloppyExtractor.INSTANCE.isFdiFile(hdiFile));
        assertTrue(Pc98FloppyExtractor.INSTANCE.containsGameRoot(hdiFile, null, GameCatalog.ID_NINGYO));
        assertFalse(Pc98FloppyExtractor.INSTANCE.containsGameRoot(hdiFile, null, GameCatalog.ID_BUNKASAI));

        File hdiOut = tmp.newFolder("hdi_out");
        assertEquals(2, Pc98FloppyExtractor.INSTANCE.extractFileToDirectory(hdiFile, hdiOut, rel -> false, false, null, null, null));
        assertFalse("DBLSPACE.BIN should be skipped", new File(hdiOut, "DBLSPACE.BIN").exists());
        assertArrayEquals(ningyoAdisk, Files.readAllBytes(new File(hdiOut, "ADISK.DAT").toPath()));
        assertArrayEquals(ningyoAcg, Files.readAllBytes(new File(hdiOut, "ACG.DAT").toPath()));

        // 3. Random / ZIP-header binary must NOT be falsely recognized as a raw .hdm
        File fakeZip = tmp.newFile("not_a_disk.bin");
        byte[] zipBytes = new byte[4096];
        zipBytes[0] = 'P';
        zipBytes[1] = 'K';
        zipBytes[2] = 3;
        zipBytes[3] = 4;
        Files.write(fakeZip.toPath(), zipBytes);
        assertFalse(Pc98FloppyExtractor.INSTANCE.isFdiFile(fakeZip));
    }

    /** Writes a minimal valid 1024-byte-sector FAT12 volume at [volOff] inside [img]. */
    private static void writeFat12Partition(byte[] img, int volOff, int totSectors, byte[] adiskData, byte[] acgData) {
        final int bps = 1024;
        final int spc = 2;
        img[volOff] = (byte) 0xEB;
        img[volOff + 1] = 0x45;
        img[volOff + 2] = (byte) 0x90;
        ByteBuffer bpb = ByteBuffer.wrap(img, volOff + 11, 20).order(ByteOrder.LITTLE_ENDIAN);
        bpb.putShort((short) bps);
        bpb.put((byte) spc);
        bpb.putShort((short) 1);
        bpb.put((byte) 2);
        bpb.putShort((short) 64);
        bpb.putShort((short) totSectors);
        bpb.put((byte) 0xF8);
        bpb.putShort((short) 2);
        int fatOff = volOff + bps;
        int rootOff = volOff + (1 + 2 * 2) * bps;
        int dataOff = rootOff + (64 * 32);
        img[fatOff] = (byte) 0xF8;
        img[fatOff + 1] = (byte) 0xFF;
        img[fatOff + 2] = (byte) 0xFF;
        if (adiskData != null && acgData != null) {
            setFat12(img, fatOff, 2, 0xFFF);
            setFat12(img, fatOff, 3, 0xFFF);
            writeDirEntry(img, rootOff, "ADISK", "DAT", 0x20, 2, adiskData.length);
            writeDirEntry(img, rootOff + 32, "ACG", "DAT", 0x20, 3, acgData.length);
            int clusterBytes = spc * bps;
            System.arraycopy(adiskData, 0, img, dataOff + (2 - 2) * clusterBytes, adiskData.length);
            System.arraycopy(acgData, 0, img, dataOff + (3 - 2) * clusterBytes, acgData.length);
        } else {
            setFat12(img, fatOff, 2, 0xFFF);
            writeDirEntry(img, rootOff, "COMMAND", "COM", 0x20, 2, 16);
        }
    }

    @Test
    public void mbrExtendedLogicalDriveAndMultiGamePartitionSelectionWork() throws Exception {
        // Build an MBR-formatted Anex86 .hdi where:
        // - Primary partition 0 (C:) has Bunkasai
        // - Extended partition (type 0x05) contains an EBR -> logical drive (D:) with Ningyo
        final int hdrSize = 4096;
        final int secSize = 512;
        final int spt = 17;
        final int heads = 4;
        final int cyls = 60;
        final int hddSize = secSize * spt * heads * cyls;
        byte[] hdi = new byte[hdrSize + hddSize];
        ByteBuffer hdr = ByteBuffer.wrap(hdi, 0, 32).order(ByteOrder.LITTLE_ENDIAN);
        hdr.putInt(0);
        hdr.putInt(5);
        hdr.putInt(hdrSize);
        hdr.putInt(hddSize);
        hdr.putInt(secSize);
        hdr.putInt(spt);
        hdr.putInt(heads);
        hdr.putInt(cyls);

        // MBR at headerSize (512 bytes)
        hdi[hdrSize + 510] = 0x55;
        hdi[hdrSize + 511] = (byte) 0xAA;
        ByteBuffer mbr = ByteBuffer.wrap(hdi, hdrSize + 446, 32).slice().order(ByteOrder.LITTLE_ENDIAN);
        // Primary 0: type 0x06, start LBA 64, count 1024
        mbr.put(4, (byte) 0x06);
        mbr.putInt(8, 64);
        mbr.putInt(12, 1024);
        // Extended 1: type 0x05, start LBA 1200, count 1500
        mbr.put(16 + 4, (byte) 0x05);
        mbr.putInt(16 + 8, 1200);
        mbr.putInt(16 + 12, 1500);

        // EBR at LBA 1200 pointing to logical drive at relative LBA 64 (absolute LBA 1264)
        int ebrOff = hdrSize + 1200 * secSize;
        hdi[ebrOff + 510] = 0x55;
        hdi[ebrOff + 511] = (byte) 0xAA;
        ByteBuffer ebr = ByteBuffer.wrap(hdi, ebrOff + 446, 16).slice().order(ByteOrder.LITTLE_ENDIAN);
        ebr.put(4, (byte) 0x06);
        ebr.putInt(8, 64);
        ebr.putInt(12, 1024);

        byte[] bunkasaiAdisk = make256BytesWithCrc32(0xc80f99b8L);
        byte[] bunkasaiAcg = "BUNKASAI_PRIMARY".getBytes(StandardCharsets.US_ASCII);
        byte[] ningyoAdisk = make256BytesWithCrc32(0x00b218b3L);
        byte[] ningyoAcg = "NINGYO_LOGICAL".getBytes(StandardCharsets.US_ASCII);

        writeFat12Partition(hdi, hdrSize + 64 * secSize, 400, bunkasaiAdisk, bunkasaiAcg);
        writeFat12Partition(hdi, hdrSize + 1264 * secSize, 400, ningyoAdisk, ningyoAcg);

        File mbrHdi = tmp.newFile("mbr_multi_logical.hdi");
        Files.write(mbrHdi.toPath(), hdi);

        assertTrue(Pc98FloppyExtractor.INSTANCE.isFdiFile(mbrHdi));
        assertTrue(Pc98FloppyExtractor.INSTANCE.containsGameRoot(mbrHdi, null, GameCatalog.ID_BUNKASAI));
        assertTrue(Pc98FloppyExtractor.INSTANCE.containsGameRoot(mbrHdi, null, GameCatalog.ID_NINGYO));

        File outDir = tmp.newFolder("mbr_out");
        assertEquals(4, Pc98FloppyExtractor.INSTANCE.extractFileToDirectory(mbrHdi, outDir, rel -> false, false, null, null, null));

        // Verify targeted folder selection picks the matching partition even when another game is in part0!
        List<File> orderedForNingyo = NativeGameImport.orderExtractedFloppyGameDirs(outDir, null, GameCatalog.ID_NINGYO);
        assertEquals(2, orderedForNingyo.size());
        assertEquals(GameCatalog.ID_NINGYO, GameCatalog.INSTANCE.classifyDirectory(orderedForNingyo.get(0), orderedForNingyo.get(0).getName(), null, orderedForNingyo.get(0).getName()));
        assertArrayEquals(ningyoAcg, Files.readAllBytes(new File(orderedForNingyo.get(0), "ACG.DAT").toPath()));

        List<File> orderedForBunkasai = NativeGameImport.orderExtractedFloppyGameDirs(outDir, null, GameCatalog.ID_BUNKASAI);
        assertEquals(GameCatalog.ID_BUNKASAI, GameCatalog.INSTANCE.classifyDirectory(orderedForBunkasai.get(0), orderedForBunkasai.get(0).getName(), null, orderedForBunkasai.get(0).getName()));

        // Also test DOS-only primary C: + game ONLY on logical drive D:
        byte[] logicalOnlyHdi = Arrays.copyOf(hdi, hdi.length);
        Arrays.fill(logicalOnlyHdi, hdrSize + 64 * secSize, hdrSize + (64 + 800) * secSize, (byte) 0);
        writeFat12Partition(logicalOnlyHdi, hdrSize + 64 * secSize, 400, null, null);
        File logicalOnlyFile = tmp.newFile("mbr_logical_only.hdi");
        Files.write(logicalOnlyFile.toPath(), logicalOnlyHdi);
        assertTrue(Pc98FloppyExtractor.INSTANCE.containsGameRoot(logicalOnlyFile, null, GameCatalog.ID_NINGYO));
        assertFalse(Pc98FloppyExtractor.INSTANCE.containsGameRoot(logicalOnlyFile, null, GameCatalog.ID_BUNKASAI));
    }

    @Test
    public void pc98FloppyExtractionMarksSubdirsWithNoMediaBeforeWritingFilesWhenStagingRootIsMarked()
            throws Exception {
        byte[] adisk = make256BytesWithCrc32(0xc4d4f100L);
        byte[] acg = "PC98_CG_BYTES".getBytes(StandardCharsets.US_ASCII);
        File fdi = tmp.newFile("fukei_nomedia.fdi");
        Files.write(fdi.toPath(), buildSyntheticFukeiFdi(adisk, acg));

        File markedOut = tmp.newFolder("fdi-marked");
        assertTrue(new File(markedOut, AppStorage.NOMEDIA).createNewFile());
        boolean[] sawSubdirNoMediaBeforeAnyFileWritten = {false};
        int extracted = Pc98FloppyExtractor.INSTANCE.extractFileToDirectory(
                fdi,
                markedOut,
                rel -> false,
                false,
                () -> {
                    File subNoMedia = new File(markedOut, "FUKEI/" + AppStorage.NOMEDIA);
                    File targetAdisk = new File(markedOut, "FUKEI/ADISK.DAT");
                    File targetAcg = new File(markedOut, "FUKEI/ACG.DAT");
                    if (subNoMedia.isFile() && !targetAdisk.exists() && !targetAcg.exists()) {
                        sawSubdirNoMediaBeforeAnyFileWritten[0] = true;
                    }
                    return kotlin.Unit.INSTANCE;
                },
                (outFile, relPath) -> {
                    assertTrue("Subdirectory .nomedia must exist during PC-98 extraction",
                            new File(outFile.getParentFile(), AppStorage.NOMEDIA).isFile());
                    return kotlin.Unit.INSTANCE;
                },
                null
        );
        assertEquals(2, extracted);
        assertTrue("Expected FUKEI/.nomedia to exist before payload files are written",
                sawSubdirNoMediaBeforeAnyFileWritten[0]);
        assertTrue(new File(markedOut, "FUKEI/" + AppStorage.NOMEDIA).isFile());
        assertArrayEquals(acg, Files.readAllBytes(new File(markedOut, "FUKEI/ACG.DAT").toPath()));

        // Without staging root .nomedia, subdirectories remain unmarked.
        File unmarkedOut = tmp.newFolder("fdi-unmarked");
        assertEquals(2, Pc98FloppyExtractor.INSTANCE.extractFileToDirectory(
                fdi, unmarkedOut, rel -> false, false, null, null, null));
        assertFalse(new File(unmarkedOut, "FUKEI/" + AppStorage.NOMEDIA).exists());
    }
}
