using System.Buffers.Binary;
using System.Formats.Tar;
using System.IO.Compression;
using System.Text;
using AliceHub.Core;

static class ImportCases
{
    public static async Task RunAsync(string root, string? packagedAppDir, Action<bool, string> check)
    {
        string fixtureDir = Path.Combine(root, "media-日本語");
        Directory.CreateDirectory(fixtureDir);
        string installDir = Path.Combine(root, "media-library");
        const string jp = "日本語.ain";
        const string zh = "简体中文.ain";
        byte[] payload = "fixture"u8.ToArray();
        await File.WriteAllBytesAsync(Path.Combine(fixtureDir, jp), payload);
        var copy = await GameImporter.ImportFolderAsync(installDir, fixtureDir, false);
        check(!copy.IsLinked && File.ReadAllBytes(Path.Combine(copy.FolderPath, jp)).SequenceEqual(payload),
            "Folder copy preserves CJK filename and content");

        async Task CheckMedia(string file, string name)
        {
            var imported = await GameImporter.ImportMediaAsync(installDir, [file]);
            check(imported.Engine == GameEngine.System4 && File.ReadAllBytes(Path.Combine(imported.FolderPath, name)).SequenceEqual(payload),
                $"Import preserves filename and contents from {Path.GetFileName(file)}");
        }

        string zip = Path.Combine(fixtureDir, "legacy.zip");
        using (var output = File.Create(zip))
        using (var archive = new ZipArchive(output, ZipArchiveMode.Create, leaveOpen: false, entryNameEncoding: Encoding.GetEncoding(932)))
        using (var entry = archive.CreateEntry("包/" + jp).Open()) entry.Write(payload);
        await CheckMedia(zip, jp);

        string utf8Zip = Path.Combine(fixtureDir, "flagged.zip");
        using (var output = File.Create(utf8Zip))
        using (var archive = new ZipArchive(output, ZipArchiveMode.Create))
        {
            using (var entry = archive.CreateEntry("QA.ain").Open()) entry.Write(payload);
            using (var entry = archive.CreateEntry("資料/日本語.txt").Open()) entry.Write(payload);
        }
        var utf8 = await GameImporter.ImportMediaAsync(installDir, [utf8Zip]);
        string utf8Path = Path.Combine(utf8.FolderPath, "資料", "日本語.txt");
        check(File.Exists(utf8Path) && File.ReadAllBytes(utf8Path).SequenceEqual(payload),
            "ZIP UTF-8 flag preserves nested CJK path and contents");

        string gbkZip = Path.Combine(fixtureDir, "legacy-gbk.zip");
        using (var output = File.Create(gbkZip))
        using (var archive = new ZipArchive(output, ZipArchiveMode.Create, leaveOpen: false, entryNameEncoding: Encoding.GetEncoding(936)))
        using (var entry = archive.CreateEntry("与.ain").Open()) entry.Write(payload);
        await CheckMedia(gbkZip, "与.ain");

        string unicodeZip = Path.Combine(fixtureDir, "unicode-extra.zip");
        // Stored fallback.ain with a version-1 0x7075 path 資料/日本語.ain and a matching filename CRC.
        byte[] unicodeFixture = Convert.FromBase64String(
            "UEsDBBQAAAAAAAAAIQDuQOUFBwAAAAcAAAAMAB0AZmFsbGJhY2suYWludXAZAAGl7iyU6LOH5paZL+aXpeacrOiqni5haW5maXh0dXJlUEsBAhQAFAAAAAAAAAAhAO5A5QUHAAAABwAAAAwAHQAAAAAAAAAAAIABAAAAAGZhbGxiYWNrLmFpbnVwGQABpe4slOizh+aWmS/ml6XmnKzoqp4uYWluUEsFBgAAAAABAAEAVwAAAE4AAAAAAA==");
        File.WriteAllBytes(unicodeZip, unicodeFixture);
        await CheckMedia(unicodeZip, jp);

        string staleUnicodeZip = Path.Combine(fixtureDir, "stale-unicode-extra.zip");
        for (int i = 0; i < unicodeFixture.Length - 5; i++)
        {
            if (unicodeFixture.AsSpan(i, 5).SequenceEqual(new byte[] { 0x75, 0x70, 0x19, 0, 1 }))
                unicodeFixture[i + 5] ^= 1;
        }
        File.WriteAllBytes(staleUnicodeZip, unicodeFixture);
        await CheckMedia(staleUnicodeZip, "fallback.ain");

        string iso = Path.Combine(fixtureDir, "disc.iso");
        string mdf = Path.Combine(fixtureDir, "disc.mdf");
        File.WriteAllBytes(iso, MakeIso(2048, 0, zh, payload));
        File.WriteAllBytes(mdf, MakeIso(2448, 24, zh, payload));
        await CheckMedia(iso, zh);
        await CheckMedia(mdf, zh);

        byte[] scenario = new byte[512];
        scenario[0] = 1;
        scenario[2] = 2;
        string fdi = Path.Combine(fixtureDir, "disk1.fdi");
        string hdm = Path.Combine(fixtureDir, "disk2.hdm");
        string hdi = Path.Combine(fixtureDir, "disk3.hdi");
        File.WriteAllBytes(fdi, MakeFat(512, false, "ADISK", scenario));
        File.WriteAllBytes(hdm, MakeFat(0, false, "日本語", payload));
        File.WriteAllBytes(hdi, MakeFat(512, true, "ADISK", scenario));
        var floppy = await GameImporter.ImportMediaAsync(installDir, [hdm, fdi]);
        check(floppy.Engine == GameEngine.System3 && File.ReadAllBytes(Path.Combine(floppy.FolderPath, "ADISK.DAT")).SequenceEqual(scenario) &&
            File.ReadAllBytes(Path.Combine(floppy.FolderPath, "日本語.DAT")).SequenceEqual(payload),
            "FDI and raw HDM bundle finds boot disk and merges companion data with CP932 names");
        var hardDisk = await GameImporter.ImportMediaAsync(installDir, [hdi]);
        check(hardDisk.Engine == GameEngine.System3, "Partitioned Anex86 HDI imports a System 1–3 game");

        string invalid = Path.Combine(fixtureDir, "bad.fdi");
        File.WriteAllBytes(invalid, new byte[512]);
        int before = GameLibrary.ScanGames(installDir).Count;
        await MustReject([invalid]);
        string corruptIso = Path.Combine(fixtureDir, "corrupt.iso");
        File.WriteAllBytes(corruptIso, new byte[512]);
        string? isoDiagnostic = null;
        ImportFailure? isoFailure = null;
        try { await GameImporter.ImportMediaAsync(installDir, [corruptIso]); }
        catch (ImportFailure ex) { isoFailure = ex; isoDiagnostic = ex.Message; }
        check(isoDiagnostic == "No supported ISO 9660 data track found in corrupt.iso.",
            "Corrupt ISO returns a specific invalid-media diagnostic for the import UI");
        check(isoFailure?.Kind == ImportFailureKind.IsoTrack &&
            Strings.ImportError("zh", isoFailure) == "在「corrupt.iso」中找不到受支持的 ISO 9660 数据轨道。" &&
            Strings.ImportError("ja", isoFailure) == "「corrupt.iso」に対応する ISO 9660 データトラックが見つかりません。",
            "Corrupt ISO uses translated track errors without the original English message");
        check(GameLibrary.ScanGames(installDir).Count == before &&
            !Directory.EnumerateFileSystemEntries(PortablePaths.GetStagingDirectory(installDir)).Any(),
            "Invalid disk reports an error and leaves no staged or installed data");

        string badZip = Path.Combine(fixtureDir, "bad.zip");
        File.WriteAllBytes(badZip, new byte[512]);
        await CheckFailure(() => GameImporter.ImportMediaAsync(installDir, [badZip]), ImportFailureKind.Zip);
        await CheckFailure(() => GameImporter.ImportMediaAsync(installDir, [badZip, iso]), ImportFailureKind.Selection);
        await CheckFailure(() => GameImporter.ImportMediaAsync(installDir, [Path.ChangeExtension(badZip, ".bin")]), ImportFailureKind.UnsupportedMedia);
        await CheckFailure(() => GameImporter.ImportMediaAsync(installDir, [Path.Combine(fixtureDir, "missing.mdf")]), ImportFailureKind.SourceMissing);
        string empty = Directory.CreateDirectory(Path.Combine(fixtureDir, "empty-folder")).FullName;
        await CheckFailure(() => GameImporter.ImportFolderAsync(installDir, empty, true), ImportFailureKind.NoGame);

        foreach (ImportFailureKind kind in Enum.GetValues<ImportFailureKind>())
        {
            const string diagnostic = "Raw diagnostic from the reader";
            var original = new InvalidDataException(diagnostic);
            var error = new ImportFailure(kind, Path.Combine(fixtureDir, "資料.bin"), original);
            string[] messages = ["zh", "en", "ja"];
            string[] localized = messages.Select(lang => Strings.ImportError(lang, error)).ToArray();
            check(localized.Distinct().Count() == 3 &&
                localized.All(message => message.Contains("資料.bin") && !message.Contains(diagnostic)) &&
                localized[0].Any(c => c is >= '\u4e00' and <= '\u9fff') &&
                localized[2].Any(c => c is >= '\u3040' and <= '\u30ff') &&
                error.Message == diagnostic && error.InnerException == original,
                $"Import failure {kind} localizes the filename and preserves the original diagnostic separately");
        }
        check(!Strings.ImportError("zh", new IOException("Raw diagnostic")).Contains("Raw diagnostic"),
            "Unknown import errors retain the generic localized fallback");

        string testEngines = Path.Combine(AppContext.BaseDirectory, "engines");
        if (packagedAppDir is not null)
        {
            Directory.CreateDirectory(testEngines);
            foreach (string dll in Directory.EnumerateFiles(Path.Combine(packagedAppDir, "engines"), "*.dll"))
                File.Copy(dll, Path.Combine(testEngines, Path.GetFileName(dll)), overwrite: true);
        }
        if (packagedAppDir is not null || File.Exists(Path.Combine(testEngines, "libarchive-13.dll")))
        {
            string tar = Path.Combine(fixtureDir, "sample.tar.gz");
            using (var output = File.Create(tar))
            using (var compressed = new GZipStream(output, CompressionLevel.Fastest))
            using (var writer = new TarWriter(compressed))
                writer.WriteEntry(new PaxTarEntry(TarEntryType.RegularFile, "./" + zh) { DataStream = new MemoryStream(payload) });
            await CheckMedia(tar, zh);

            string sevenZip = Path.Combine(fixtureDir, "sample.7z");
            File.WriteAllBytes(sevenZip, Convert.FromBase64String(
                "N3q8ryccAAProoZ4CQAAAAAAAABgAAAAAAAAAAsQxP1Ly6woKS1KBQABBAYAAQkJAAcLAQABAwQBCAwHAAgKAe5A5QUAAAUBEREA5WUsZ56KLgBhAGkAbgAAABQKAQDbAT2TzIrdARIKAQDbAT2TzIrdARMKAQDbAT2TzIrdARUGAQAggLaBAAA="));
            await CheckMedia(sevenZip, jp);

            string rar = Path.Combine(fixtureDir, "sample.rar");
            File.WriteAllBytes(rar, Convert.FromBase64String(
                "UmFyIRoHAM+QcwAADQAAAAAAAACFsnQAgCgABwAAAAcAAAAC7kDlBQAAAAAUMAgAIAAAAGdhbWUuYWluZml4dHVyZQSwewAABwA="));
            await CheckMedia(rar, "game.ain");
            string badArchive = Path.Combine(fixtureDir, "unsupported-entry.tar");
            using (var output = File.Create(badArchive))
            using (var writer = new TarWriter(output))
                writer.WriteEntry(new PaxTarEntry(TarEntryType.SymbolicLink, "link") { LinkName = "target" });
            await CheckFailure(() => GameImporter.ImportMediaAsync(installDir, [badArchive]), ImportFailureKind.Archive);

            string unsafeTar = Path.Combine(fixtureDir, "unsafe.tar");
            using (var writer = new TarWriter(File.Create(unsafeTar)))
                writer.WriteEntry(new PaxTarEntry(TarEntryType.SymbolicLink, "bad") { LinkName = "../../elsewhere" });
            await MustReject([unsafeTar]);
            Console.WriteLine("Archive fixtures: RAR, 7z, TAR.GZ (native libarchive)");
        }
        else Console.WriteLine("SKIP archive fixtures: no packaged libarchive was supplied");
        Console.WriteLine("Media fixtures: folder copy, UTF-8/CP932/GBK/Unicode-extra ZIP, ISO, MDF, FDI + HDM, partitioned HDI");

        async Task MustReject(string[] source)
        {
            bool rejected = false;
            try { await GameImporter.ImportMediaAsync(installDir, source); }
            catch (ImportFailure ex) when (ex.InnerException is InvalidDataException) { rejected = true; }
            check(rejected, $"Rejects invalid media: {Path.GetFileName(source[0])}");
        }

        async Task CheckFailure(Func<Task<GameEntry>> import, ImportFailureKind expected)
        {
            ImportFailure? failure = null;
            try { await import(); }
            catch (ImportFailure ex) { failure = ex; }
            check(failure?.Kind == expected && failure.InnerException?.Message == failure.Message,
                $"Importer returns {expected} with its original diagnostic (got {failure?.Kind}: {failure?.Message})");
        }
    }

    public static async Task CheckLinksAsync(string root, Action<bool, string> check)
    {
        string source = Path.Combine(root, "原本 %TEMP% & !");
        Directory.CreateDirectory(source);
        File.WriteAllText(Path.Combine(source, "AliceStart.ini"), "GameName = \"Links\"");
        string oldSaves = Path.Combine(source, "SaveData");
        Directory.CreateDirectory(oldSaves);
        File.WriteAllText(Path.Combine(oldSaves, "slot.asd"), "original");

        string profile = Path.Combine(root, "links-library");
        GameEntry first = await GameImporter.ImportFolderAsync(profile, source, true);
        GameEntry second = await GameImporter.ImportFolderAsync(profile, source, true);
        check(first.SaveDirectory != second.SaveDirectory && GameLibrary.ScanGames(profile).Count == 2,
            "Existing source can be linked twice without sharing save paths");
        File.WriteAllText(Path.Combine(first.SaveDirectory!, "slot.asd"), "first only");
        check(File.ReadAllText(Path.Combine(second.SaveDirectory!, "slot.asd")) == "original" &&
            File.ReadAllText(Path.Combine(oldSaves, "slot.asd")) == "original", "Linked save changes do not modify source or second link");

        string moved = Path.Combine(root, "moved source");
        Directory.Move(source, moved);
        var broken = LinkedFolders.List(profile);
        check(broken.Count == 2 && broken.All(link => !link.IsAvailable && link.Target == source),
            "Broken links remain discoverable with the former source path: " +
            string.Join(", ", broken.Select(link => $"{link.Target} (available: {link.IsAvailable})")));
        LinkedFolders.Repair(profile, first.FolderPath, moved);
        GameEntry? repaired = GameLibrary.ScanGames(profile).SingleOrDefault();
        check(repaired?.FolderPath == first.FolderPath && repaired?.SaveDirectory == first.SaveDirectory &&
            File.ReadAllText(Path.Combine(first.SaveDirectory!, "slot.asd")) == "first only",
            "Repair restores a missing source without changing the instance save directory");
        LinkedFolders.Unlink(profile, first.FolderPath);
        LinkedFolders.Unlink(profile, second.FolderPath);
        check(LinkedFolders.List(profile).Count == 0 && File.Exists(Path.Combine(moved, "AliceStart.ini")) && Directory.Exists(first.SaveDirectory),
            "Unlink removes healthy and broken junctions without deleting source or saves");
        Directory.Move(moved, source);
        GameEntry third = await GameImporter.ImportFolderAsync(profile, source, true);
        check(third.SaveDirectory == second.SaveDirectory && third.SaveDirectory != first.SaveDirectory,
            "Re-linking the former source of a broken link reclaims only that source's saves");
        GameEntry libraryLink = GameLibrary.ScanGames(profile).Single();
        bool blocked = false;
        using (RunningGameTracker.Shared.AcquireMutationLock(libraryLink.InstanceId, libraryLink.FolderPath, libraryLink.SaveDirectory))
        {
            try { LinkedFolders.Unlink(profile, libraryLink.FolderPath); }
            catch (GameInstanceBusyException) { blocked = true; }
            check(blocked && GameLibrary.IsReparsePoint(libraryLink.FolderPath),
                "Unlink leaves the junction in place while a conflicting library operation holds the lock");
        }
        LinkedFolders.Unlink(profile, libraryLink.FolderPath);
        check(GameLibrary.ScanGames(profile).Count == 0 && !GameLibrary.IsReparsePoint(libraryLink.FolderPath) &&
            File.ReadAllText(Path.Combine(oldSaves, "slot.asd")) == "original" &&
            Directory.Exists(libraryLink.SaveDirectory),
            "Library unlink removes the junction with one guard and preserves the source and isolated saves");
        await CheckRelinkSavesAsync(root, check);
        Console.WriteLine("Linked fixtures: independent saves, broken link discovery, relink and unlink");
    }

    private static async Task CheckRelinkSavesAsync(string root, Action<bool, string> check)
    {
        string library = Path.Combine(root, "relink-library");
        string firstSource = CreateSource("source-one", "original one");
        string secondSource = CreateSource("source-two", "original two");
        GameEntry local = await GameImporter.ImportFolderAsync(library, firstSource, false);
        GameEntry first = await GameImporter.ImportFolderAsync(library, firstSource, true);
        var service = new SaveManagementService(library);
        var target = service.CreateTarget(first, "再読込");
        service.SelectTarget(first, target.Id);
        Directory.CreateDirectory(target.Directory);
        File.WriteAllText(Path.Combine(target.Directory, "slot.asd"), "first custom");
        var backup = await service.CreateBackupAsync(target.Id, default);

        LinkedFolders.Unlink(library, first.FolderPath);
        GameEntry other = await GameImporter.ImportFolderAsync(library, secondSource, true);
        GameEntry relinked = await GameImporter.ImportFolderAsync(library, firstSource, true);
        service = new SaveManagementService(library);
        var selected = service.ListTargets(relinked).Single(entry => entry.IsSelected);
        check(local.Id == "intr" && first.Id == "intr_2" && relinked.FolderPath == first.FolderPath &&
            relinked.InstanceId == first.InstanceId && relinked.SaveIdentityKey == first.SaveIdentityKey,
            "Re-linking the same external path reuses intr_2 and preserves its instance and save identity");
        check(other.FolderPath != first.FolderPath && other.InstanceId != first.InstanceId &&
            other.SaveIdentityKey != first.SaveIdentityKey &&
            File.ReadAllText(Path.Combine(other.SaveDirectory!, "slot.asd")) == "original two",
            "A different external path with the same leaf cannot claim the removed link's saves");
        check(selected.Id == target.Id && service.ListFiles(selected.Id).SingleOrDefault()?.RelativePath == "slot.asd" &&
            service.ListBackups(selected.Id).Any(entry => entry.Id == backup.Id),
            "Re-link retains the selected custom target, its saves and its backup history");
        if (selected.Id == target.Id)
        {
            string slot = Path.Combine(selected.Directory, "slot.asd");
            File.Delete(slot);
            var restore = await service.PlanRestoreAsync(selected.Id, backup.Id, default);
            await service.ApplyAsync(restore, SaveConflictPolicy.Reject, default);
            check(File.ReadAllText(slot) == "first custom", "A backup created before unlink restores to the re-linked instance");
        }

        LinkedFolders.Unlink(library, relinked.FolderPath);
        GameLibrary.UninstallGame(local);
        GameEntry afterFreeingBaseName = await GameImporter.ImportFolderAsync(library, firstSource, true);
        check(afterFreeingBaseName.FolderPath == first.FolderPath,
            "Re-link prefers the saved alias even after the unsuffixed folder name becomes free");

        string CreateSource(string parent, string save)
        {
            string source = Path.Combine(root, parent, "intr");
            string saveDir = Path.Combine(source, "SaveData");
            Directory.CreateDirectory(saveDir);
            File.WriteAllText(Path.Combine(source, "AliceStart.ini"), "GameName = \"Links\"");
            File.WriteAllText(Path.Combine(saveDir, "slot.asd"), save);
            return source;
        }
    }

    private static byte[] MakeIso(int stride, int offset, string name, byte[] payload)
    {
        byte[] bytes = new byte[stride * 24];
        var primary = bytes.AsSpan(16 * stride + offset, 2048);
        Descriptor(primary, 1);
        var joliet = bytes.AsSpan(17 * stride + offset, 2048);
        Descriptor(joliet, 2);
        "%/E"u8.CopyTo(joliet[88..]);
        Record(joliet[156..], [0], 20, 2048, 2);
        Descriptor(bytes.AsSpan(18 * stride + offset, 2048), 255);
        var directory = bytes.AsSpan(20 * stride + offset, 2048);
        int next = Record(directory, [0], 20, 2048, 2);
        next += Record(directory[next..], [1], 20, 2048, 2);
        Record(directory[next..], Encoding.BigEndianUnicode.GetBytes(name + ";1"), 21, payload.Length, 0);
        payload.CopyTo(bytes.AsSpan(21 * stride + offset));
        return bytes;

        static void Descriptor(Span<byte> sector, byte type)
        {
            sector[0] = type;
            "CD001"u8.CopyTo(sector[1..]);
            sector[6] = 1;
        }
        static int Record(Span<byte> dest, byte[] id, int lba, int size, byte flags)
        {
            int len = 33 + id.Length + (1 - id.Length % 2);
            dest[0] = (byte)len;
            Put32(dest[2..], lba);
            Put32(dest[10..], size);
            dest[25] = flags;
            dest[32] = (byte)id.Length;
            id.CopyTo(dest[33..]);
            return len;
        }
    }

    private static byte[] MakeFat(int headerSize, bool partitioned, string name, byte[] content)
    {
        const int sectorBytes = 512;
        int sectors = partitioned ? 64 : 32;
        byte[] bytes = new byte[headerSize + sectors * sectorBytes];
        int volumeOffset = headerSize;
        if (headerSize != 0)
        {
            Put32(bytes.AsSpan(8), headerSize);
            Put32(bytes.AsSpan(12), sectors * sectorBytes);
            Put32(bytes.AsSpan(16), sectorBytes);
            Put32(bytes.AsSpan(20), 16);
            Put32(bytes.AsSpan(24), 2);
            Put32(bytes.AsSpan(28), sectors / 32);
        }
        if (partitioned)
        {
            bytes[headerSize + sectorBytes] = 0xA0;
            bytes[headerSize + sectorBytes + 8] = 2;
            volumeOffset += 2 * sectorBytes;
        }
        Span<byte> boot = bytes.AsSpan(volumeOffset, sectorBytes);
        boot[0] = 0xEB;
        Put16(boot[11..], sectorBytes);
        boot[13] = 1;
        Put16(boot[14..], 1);
        boot[16] = 1;
        Put16(boot[17..], 16);
        Put16(boot[19..], 32);
        boot[21] = 0xF0;
        Put16(boot[22..], 1);
        Put16(boot[24..], 16);
        Put16(boot[26..], 2);
        new byte[] { 0xF0, 0xFF, 0xFF, 0xFF, 0x0F }.CopyTo(bytes, volumeOffset + sectorBytes);
        Span<byte> entry = bytes.AsSpan(volumeOffset + sectorBytes * 2, 32);
        entry[..11].Fill((byte)' ');
        Encoding.GetEncoding(932).GetBytes(name).CopyTo(entry);
        "DAT"u8.CopyTo(entry[8..]);
        Put16(entry[26..], 2);
        Put32(entry[28..], content.Length);
        content.CopyTo(bytes.AsSpan(volumeOffset + sectorBytes * 3));
        return bytes;
    }

    private static void Put32(Span<byte> bytes, int value) => BinaryPrimitives.WriteInt32LittleEndian(bytes, value);
    private static void Put16(Span<byte> bytes, int value) => BinaryPrimitives.WriteUInt16LittleEndian(bytes, (ushort)value);
}
