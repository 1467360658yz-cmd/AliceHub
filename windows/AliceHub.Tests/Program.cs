using System.Diagnostics;
using System.IO.Compression;
using System.Security.Cryptography;
using System.Text;
using AliceHub.Core;

Encoding.RegisterProvider(CodePagesEncodingProvider.Instance);

int failures = 0;

void Check(bool condition, string message)
{
    if (!condition)
    {
        Console.Error.WriteLine($"FAIL: {message}");
        failures++;
    }
}

string baseTestRoot = args.Length > 0 && !string.IsNullOrWhiteSpace(args[0])
    ? Path.GetFullPath(args[0])
    : Path.Combine(Path.GetTempPath(), $"alicehub-winui-test-{Guid.NewGuid():N}");
string root = Path.Combine(baseTestRoot, $"run-{Guid.NewGuid():N}");
string expectedHeadSha = args.Length > 1 ? args[1] : "";
string? winuiDllPath = args.Length > 2 && File.Exists(args[2]) ? Path.GetFullPath(args[2]) : null;
string? packagedAppDir = winuiDllPath is not null ? Path.GetDirectoryName(winuiDllPath) : null;
Directory.CreateDirectory(root);

try
{
    // 1. Binary install integrity (no LF->CRLF corruption, exact SHA-256 verification)
    byte[] binaryPayload =
    [
        0x00, 0x0A, 0x0A, 0x0D, 0x0A, 0x1A, 0xFF, 0x0A,
        (byte)'A', (byte)'L', (byte)'I', (byte)'C', (byte)'E', 0x0A, 0x00, 0x1A, 0x0A,
    ];
    string expectedSha = Convert.ToHexString(SHA256.HashData(binaryPayload)).ToLowerInvariant();
    string stagedFile = Path.Combine(root, "binary", "payload.ain");
    await using (var ms = new MemoryStream(binaryPayload))
    {
        await BinaryInstaller.StageAndVerifyFileAsync(ms, stagedFile, binaryPayload.Length, expectedSha);
    }
    byte[] readBack = await File.ReadAllBytesAsync(stagedFile);
    Check(readBack.SequenceEqual(binaryPayload), "BinaryInstaller preserves exact bytes (LF/CRLF/0x1A/0x00)");
    Check(await BinaryInstaller.ComputeSha256Async(stagedFile) == expectedSha, "BinaryInstaller SHA-256 matches");

    bool rejectedBadSha = false;
    try
    {
        await using var ms = new MemoryStream(binaryPayload);
        await BinaryInstaller.StageAndVerifyFileAsync(ms, Path.Combine(root, "binary", "bad.ain"), binaryPayload.Length, new string('0', 64));
    }
    catch (IOException)
    {
        rejectedBadSha = true;
    }
    Check(rejectedBadSha, "BinaryInstaller rejects mismatched SHA-256");

    // 2. Deleting a linked game (NTFS junction) must NOT touch the link target
    string targetDir = Path.Combine(root, "external_game_target");
    Directory.CreateDirectory(targetDir);
    string targetSave = Path.Combine(targetDir, "SaveData", "save01.asd");
    Directory.CreateDirectory(Path.GetDirectoryName(targetSave)!);
    await File.WriteAllBytesAsync(targetSave, binaryPayload);
    await File.WriteAllTextAsync(Path.Combine(targetDir, "AliceStart.ini"), "GameName = \"LinkedGame\"\n");

    string dataRoot = Path.Combine(root, "data");
    GameEntry linked = await GameImporter.ImportFolderAsync(dataRoot, targetDir, linkWithJunction: true);
    Check(linked.IsLinked, "Junction-imported game is detected as IsLinked=true");
    Check(GameLibrary.IsReparsePoint(linked.FolderPath), "Junction directory has FileAttributes.ReparsePoint");

    GameLibrary.SafeDeleteTree(linked.FolderPath);
    Check(!Directory.Exists(linked.FolderPath), "SafeDeleteTree removes junction entry");
    Check(Directory.Exists(targetDir), "SafeDeleteTree preserves junction target directory");
    Check(File.Exists(targetSave) && (await File.ReadAllBytesAsync(targetSave)).SequenceEqual(binaryPayload),
        "SafeDeleteTree preserves files inside junction target");

    // Nested junction inside a copied game folder
    string parentGame = Path.Combine(root, "nested_parent");
    Directory.CreateDirectory(parentGame);
    string nestedLink = Path.Combine(parentGame, "linked_sub");
    GameImporter.CreateDirectoryJunction(nestedLink, targetDir);
    GameLibrary.SafeDeleteTree(parentGame);
    Check(!Directory.Exists(parentGame), "SafeDeleteTree removes parent containing nested junction");
    Check(File.Exists(targetSave), "SafeDeleteTree does not traverse nested junction target");

    // 3. Large file (>2 GiB) support & ZIP import integrity
    string sparsePath = Path.Combine(root, "large_sparse.afa");
    const long largeSize = (2L * 1024L * 1024L * 1024L) + (128L * 1024L * 1024L);
    await using (var fs = new FileStream(sparsePath, FileMode.CreateNew, FileAccess.ReadWrite, FileShare.None))
    {
        fs.SetLength(largeSize);
        fs.Seek(largeSize - 8, SeekOrigin.Begin);
        await fs.WriteAsync("ALICE64!"u8.ToArray());
    }
    var largeInfo = new FileInfo(sparsePath);
    Check(largeInfo.Length == largeSize, $">2 GiB file FileInfo.Length is exact ({largeInfo.Length})");
    await using (var fs = new FileStream(sparsePath, FileMode.Open, FileAccess.Read, FileShare.Read))
    {
        fs.Seek(largeSize - 8, SeekOrigin.Begin);
        byte[] tail = new byte[8];
        int n = await fs.ReadAsync(tail);
        Check(n == 8 && Encoding.ASCII.GetString(tail) == "ALICE64!", ">2 GiB 64-bit seek/read succeeds");
    }
    File.Delete(sparsePath);

    string zipPath = Path.Combine(root, "sample_game.zip");
    using (var zfs = new FileStream(zipPath, FileMode.CreateNew, FileAccess.Write))
    using (var zip = new ZipArchive(zfs, ZipArchiveMode.Create))
    {
        var e1 = zip.CreateEntry("SampleGame/test.ain");
        await using (var s = e1.Open()) await s.WriteAsync(binaryPayload);
        var e2 = zip.CreateEntry("SampleGame/AliceStart.ini");
        await using (var s = e2.Open()) await s.WriteAsync(Encoding.UTF8.GetBytes("GameName = \"ZipImported\"\n"));
    }
    GameEntry imported = await GameImporter.ImportZipAsync(dataRoot, zipPath);
    Check(imported.Engine == GameEngine.System4, "ZIP import detects System 4 engine");
    Check(imported.Title == "ZipImported", $"ZIP import reads GameName (got '{imported.Title}')");
    byte[] importedAin = await File.ReadAllBytesAsync(Path.Combine(imported.FolderPath, "test.ain"));
    Check(importedAin.SequenceEqual(binaryPayload), "ZIP import preserves binary .ain bytes");

    // 4. Save backup, restore, rollback-on-failure, and legacy xsystem35 *sleep.asd migration
    string saveDir = imported.SaveDirectory!;
    Directory.CreateDirectory(saveDir);
    byte[] origSave1 = [0x53, 0x41, 0x56, 0x31, 0x00, 0x0A, 0x0D, 0x1A, 0xAA];
    byte[] origSave2 = [0x53, 0x41, 0x56, 0x32, 0x01, 0x02, 0x03, 0x04];
    string save1Path = Path.Combine(saveDir, "save01.asd");
    string save2Path = Path.Combine(saveDir, "save02.sav");
    await File.WriteAllBytesAsync(save1Path, origSave1);
    await File.WriteAllBytesAsync(save2Path, origSave2);

    string backupZip = SaveManager.BackupGameSaves(dataRoot, imported);
    Check(File.Exists(backupZip), "SaveManager.BackupGameSaves creates ZIP backup");

    // Overwrite save1 and verify normal restore brings back original bytes
    await File.WriteAllBytesAsync(save1Path, [0x99, 0x99]);
    int restoredCount = SaveManager.RestoreGameSaves(imported, backupZip);
    Check(restoredCount == 2, $"SaveManager.RestoreGameSaves restored 2 files (got {restoredCount})");
    Check((await File.ReadAllBytesAsync(save1Path)).SequenceEqual(origSave1), "RestoreGameSaves restores exact binary bytes");

    // 4a. Corrupt/truncated ZIP must fail AND preserve existing saves untouched
    string corruptZip = Path.Combine(root, "corrupt_saves.zip");
    await File.WriteAllBytesAsync(corruptZip, [0x50, 0x4B, 0x03, 0x04, 0xFF, 0xFF, 0x00]);
    bool corruptFailed = false;
    try { SaveManager.RestoreGameSaves(imported, corruptZip); } catch { corruptFailed = true; }
    Check(corruptFailed, "RestoreGameSaves fails on corrupt ZIP");
    Check((await File.ReadAllBytesAsync(save1Path)).SequenceEqual(origSave1), "Corrupt ZIP failure preserves existing save01.asd");
    Check((await File.ReadAllBytesAsync(save2Path)).SequenceEqual(origSave2), "Corrupt ZIP failure preserves existing save02.sav");

    // 4b. ZIP with valid entry 1 (modifying save01.asd) followed by unsafe traversal entry 2 must NOT overwrite save01.asd!
    string traversalZip = Path.Combine(root, "traversal_saves.zip");
    using (var zfs = new FileStream(traversalZip, FileMode.CreateNew, FileAccess.Write))
    using (var zip = new ZipArchive(zfs, ZipArchiveMode.Create))
    {
        var okEntry = zip.CreateEntry("save01.asd");
        await using (var s = okEntry.Open()) await s.WriteAsync("OVERWRITTEN_BAD_DATA"u8.ToArray());
        var badEntry = zip.CreateEntry("../escape.sav");
        await using (var s = badEntry.Open()) await s.WriteAsync("EVIL"u8.ToArray());
    }
    bool traversalFailed = false;
    try { SaveManager.RestoreGameSaves(imported, traversalZip); } catch { traversalFailed = true; }
    Check(traversalFailed, "RestoreGameSaves rejects path traversal entry");
    Check((await File.ReadAllBytesAsync(save1Path)).SequenceEqual(origSave1),
        "Failed restore (traversal after valid entry) preserves original save01.asd byte-for-byte");
    Check(!File.Exists(Path.Combine(imported.FolderPath, "escape.sav")), "Traversal file was not written");

    // 4c. Empty ZIP must fail AND preserve existing saves
    string emptyZip = Path.Combine(root, "empty_saves.zip");
    using (var zfs = new FileStream(emptyZip, FileMode.CreateNew, FileAccess.Write))
    using (var _ = new ZipArchive(zfs, ZipArchiveMode.Create)) { }
    bool emptyFailed = false;
    try { SaveManager.RestoreGameSaves(imported, emptyZip); } catch { emptyFailed = true; }
    Check(emptyFailed, "RestoreGameSaves rejects empty ZIP");
    Check((await File.ReadAllBytesAsync(save1Path)).SequenceEqual(origSave1), "Empty ZIP failure preserves existing saves");

    // 4d. Legacy xsystem35 *sleep.asd migration preserves existing destination saves
    string xs35MigGame = Path.Combine(root, "xs35_mig");
    string xs35MigSave = Path.Combine(xs35MigGame, "SaveData");
    Directory.CreateDirectory(xs35MigSave);
    await File.WriteAllBytesAsync(Path.Combine(xs35MigGame, "Asleep.asd"), origSave1);
    await File.WriteAllBytesAsync(Path.Combine(xs35MigGame, "Bsleep.asd"), [0xDE, 0xAD]);
    await File.WriteAllBytesAsync(Path.Combine(xs35MigSave, "bsleep.asd"), origSave2);
    int migCount = GameLibrary.MigrateLegacyXSystem35Saves(xs35MigGame, xs35MigSave);
    Check(migCount == 1, $"MigrateLegacyXSystem35Saves migrated 1 missing save (got {migCount})");
    Check((await File.ReadAllBytesAsync(Path.Combine(xs35MigSave, "asleep.asd"))).SequenceEqual(origSave1),
        "MigrateLegacyXSystem35Saves copied Asleep.asd -> asleep.asd");
    Check((await File.ReadAllBytesAsync(Path.Combine(xs35MigSave, "bsleep.asd"))).SequenceEqual(origSave2),
        "MigrateLegacyXSystem35Saves did NOT overwrite existing bsleep.asd");

    // 5. Game detection (System 4, System 3.5 incl. System39.ain, System 3 valid/invalid ADISK.DAT, legacy layout, Shift-JIS title)
    string detectRoot = Path.Combine(root, "detect_data");
    // 5a. System 3.5 with System39.ain (must NOT be misclassified as System 4!)
    string s35Dir = Path.Combine(detectRoot, "xsystem35", "games", "LegacyS35");
    Directory.CreateDirectory(s35Dir);
    await File.WriteAllBytesAsync(Path.Combine(s35Dir, "System39.ain"), [0x01, 0x02, 0x03, 0x04]);
    await File.WriteAllBytesAsync(Path.Combine(s35Dir, "gameSA.ALD"), [0x01, 0x02, 0x03, 0x04]);
    await File.WriteAllTextAsync(Path.Combine(s35Dir, "xsystem35.gr"), "ScenarioA gameSA.ALD\n");
    Check(GameLibrary.DetectEngine(s35Dir) == GameEngine.System35, "DetectEngine classifies System39.ain + gameSA.ALD as System35");

    // 5b. System 3 with valid ADISK.DAT header vs corrupt ADISK.DAT
    string s3ValidDir = Path.Combine(detectRoot, "system3", "games", "ValidS3");
    Directory.CreateDirectory(s3ValidDir);
    byte[] validAdisk = new byte[1024];
    validAdisk[0] = 0x01; validAdisk[1] = 0x00; // link = 1
    validAdisk[2] = 0x02; validAdisk[3] = 0x00; // data = 2 -> (2-1)*256 = 256 < 1024
    await File.WriteAllBytesAsync(Path.Combine(s3ValidDir, "ADISK.DAT"), validAdisk);
    Check(GameLibrary.DetectEngine(s3ValidDir) == GameEngine.System3, "DetectEngine validates System 3 ADISK.DAT header");

    string s3BadDir = Path.Combine(root, "InvalidS3");
    Directory.CreateDirectory(s3BadDir);
    await File.WriteAllBytesAsync(Path.Combine(s3BadDir, "ADISK.DAT"), [0x00, 0x00, 0x00, 0x00]);
    Check(GameLibrary.DetectEngine(s3BadDir) == GameEngine.Unknown, "DetectEngine rejects invalid System 3 ADISK.DAT header");

    // 5c. System 4 with Shift-JIS GameName and AliceStart.CHS
    string s4SjisDir = Path.Combine(detectRoot, "games", "SjisGame");
    Directory.CreateDirectory(s4SjisDir);
    byte[] sjisIni = Encoding.GetEncoding(932).GetBytes("GameName = \"ランス10\"\r\nCodeName = \"test.ain\"\r\n");
    await File.WriteAllBytesAsync(Path.Combine(s4SjisDir, "AliceStart.CHS"), sjisIni);
    await File.WriteAllBytesAsync(Path.Combine(s4SjisDir, "test.ain"), binaryPayload);
    Check(GameLibrary.DetectEngine(s4SjisDir) == GameEngine.System4, "DetectEngine detects AliceStart.CHS as System 4");
    Check(GameLibrary.ReadGameTitle(s4SjisDir) == "ランス10", $"ReadGameTitle decodes Shift-JIS GameName (got '{GameLibrary.ReadGameTitle(s4SjisDir)}')");

    var scanned = GameLibrary.ScanGames(detectRoot);
    Check(scanned.Count == 3, $"ScanGames finds both primary and legacy <engine>/games/ layouts (got {scanned.Count})");

    // 6. Online catalog & manifest schema + isolated InstallFromManifestAsync
    var catalog = BinaryInstaller.GetBuiltInCatalog();
    Check(catalog.Count >= 150, $"BuiltInOnlineCatalog has >= 150 real titles (got {catalog.Count})");
    Check(catalog.Any(c => c.Id == "rance10" && c.Summary == "https://alicehub.000.moe/rance10/manifest.json"),
        "BuiltInOnlineCatalog contains rance10 with alicehub.000.moe manifest URL");

    string manifestJson = $$"""
    {
      "baseName": "online_test_game",
      "files": [
        { "path": "payload.ain", "key": "payload.ain", "size": {{binaryPayload.Length}}, "sha256": "{{expectedSha}}", "extract": false },
        { "path": "AliceStart.ini", "key": "AliceStart.ini", "size": 28, "sha256": "", "extract": false }
      ]
    }
    """;
    OnlineManifest parsedManifest = BinaryInstaller.ParseManifestJson(manifestJson, "rance10");
    Check(parsedManifest.BaseName == "online_test_game" && parsedManifest.Files.Count == 2, "ParseManifestJson parses real AliceHub manifest");
    Check(parsedManifest.Files[0].DownloadUrl == "https://alicehub.000.moe/rance10/payload.ain", "Manifest download URL uses alicehub.000.moe/<slug>/<key>");

    byte[] iniBytes = Encoding.UTF8.GetBytes("GameName = \"OnlineTestGame\"\n");
    GameEntry onlineGame = await BinaryInstaller.InstallFromManifestAsync(
        dataRoot,
        parsedManifest,
        (file, _) => Task.FromResult<Stream>(new MemoryStream(file.RelativePath == "payload.ain" ? binaryPayload : iniBytes)));
    Check(onlineGame.Engine == GameEngine.System4 && onlineGame.Title == "OnlineTestGame", "InstallFromManifestAsync installs & detects game");
    Check((await File.ReadAllBytesAsync(Path.Combine(onlineGame.FolderPath, "payload.ain"))).SequenceEqual(binaryPayload),
        "InstallFromManifestAsync preserves exact binary payload");

    // 7. Engine launch args, default fonts, encoding, MIDI SoundFont, and REAL engine CLI execution
    if (!string.IsNullOrWhiteSpace(packagedAppDir))
    {
        string? assetDir = PortablePaths.FindSharedAssetDirectory(packagedAppDir);
        Check(!string.IsNullOrWhiteSpace(assetDir), $"FindSharedAssetDirectory found {assetDir}");

        string? sf2 = PortablePaths.FindSharedAsset(Path.Combine("soundfonts", "TimGM6mb.sf2"), null, packagedAppDir);
        Check(sf2 is not null && new FileInfo(sf2).Length > 1_000_000, $"Bundled MIDI SoundFont TimGM6mb.sf2 exists ({sf2})");
        if (sf2 is not null)
        {
            byte[] sfHead = new byte[12];
            await using var sfs = File.OpenRead(sf2);
            await sfs.ReadAsync(sfHead);
            Check(Encoding.ASCII.GetString(sfHead, 0, 4) == "RIFF" && Encoding.ASCII.GetString(sfHead, 8, 4) == "sfbk",
                "TimGM6mb.sf2 is a valid RIFF/sfbk SoundFont");
        }

        var gbkSettings = new AppSettings { DefaultEncoding = "gbk", Fullscreen = false, PreserveLegacyPcSaves = true };

        // 7a. xsystem4 launch info & real CLI acceptance
        var s4Entry = scanned.First(g => g.Engine == GameEngine.System4);
        ProcessStartInfo s4Psi = EngineLauncher.BuildLaunchInfo(s4Entry, gbkSettings, detectRoot, packagedAppDir);
        Check(s4Psi.ArgumentList.Contains("--save-folder"), "xsystem4 launch passes --save-folder");
        Check(s4Psi.ArgumentList.Contains("--font-gothic"), "xsystem4 launch passes --font-gothic");
        Check(s4Psi.ArgumentList.Contains("--font-mincho"), "xsystem4 launch passes --font-mincho");
        Check(s4Psi.ArgumentList.Contains("--encoding") && s4Psi.ArgumentList.Contains("gbk"), "xsystem4 launch passes --encoding gbk");
        Check(!s4Psi.ArgumentList.Contains("--text-encoding") && !s4Psi.ArgumentList.Contains("--fullscreen"),
            "xsystem4 launch does NOT pass invalid --text-encoding or --fullscreen flags");
        Check(s4Psi.Environment.ContainsKey("XSYSTEM4_FONT_GOTHIC") && File.Exists(s4Psi.Environment["XSYSTEM4_FONT_GOTHIC"]),
            "XSYSTEM4_FONT_GOTHIC points to existing bundled font");
        Check(s4Psi.Environment.ContainsKey("XSYSTEM4_FONT_MINCHO") && File.Exists(s4Psi.Environment["XSYSTEM4_FONT_MINCHO"]),
            "XSYSTEM4_FONT_MINCHO points to existing bundled font");

        // Spawn real xsystem4.exe with exact launch args (dummy SDL drivers) to confirm CLI options are accepted!
        s4Psi.RedirectStandardOutput = true;
        s4Psi.RedirectStandardError = true;
        s4Psi.Environment["SDL_VIDEODRIVER"] = "dummy";
        s4Psi.Environment["SDL_AUDIODRIVER"] = "dummy";
        using (Process p4 = Process.Start(s4Psi)!)
        {
            p4.WaitForExit(5000);
            if (!p4.HasExited) p4.Kill(entireProcessTree: true);
            string s4Out = await p4.StandardOutput.ReadToEndAsync() + await p4.StandardError.ReadToEndAsync();
            Check(!s4Out.Contains("unrecognized option", StringComparison.OrdinalIgnoreCase) &&
                  !s4Out.Contains("invalid option", StringComparison.OrdinalIgnoreCase),
                $"xsystem4.exe accepted all EngineLauncher CLI args (output: {s4Out.Trim()})");
        }

        // 7b. xsystem35 launch info (fonts + encoding + MIDI SoundFont + -Me) & real CLI acceptance
        var s35Entry = scanned.First(g => g.Engine == GameEngine.System35);
        ProcessStartInfo s35Psi = EngineLauncher.BuildLaunchInfo(s35Entry, gbkSettings, detectRoot, packagedAppDir);
        Check(s35Psi.ArgumentList.Contains("-gamedir") && s35Psi.ArgumentList.Contains("-savedir"),
            "xsystem35 launch passes -gamedir and -savedir");
        Check(s35Psi.ArgumentList.Contains("-ttfont_gothic") && s35Psi.ArgumentList.Contains("-ttfont_mincho"),
            "xsystem35 launch passes -ttfont_gothic and -ttfont_mincho");
        Check(s35Psi.ArgumentList.Contains("-encoding") && s35Psi.ArgumentList.Contains("gbk"),
            "xsystem35 launch passes -encoding gbk");
        Check(s35Psi.ArgumentList.Contains("-Me"), "xsystem35 launch passes -Me for TinySoundFont MIDI");
        Check(s35Psi.Environment.TryGetValue("XSYSTEM35_SOUNDFONT", out string? envSf2) && File.Exists(envSf2),
            "XSYSTEM35_SOUNDFONT points to existing bundled TimGM6mb.sf2");

        s35Psi.RedirectStandardOutput = true;
        s35Psi.RedirectStandardError = true;
        s35Psi.Environment["SDL_VIDEODRIVER"] = "dummy";
        s35Psi.Environment["SDL_AUDIODRIVER"] = "dummy";
        using (Process p35 = Process.Start(s35Psi)!)
        {
            p35.WaitForExit(5000);
            if (!p35.HasExited) p35.Kill(entireProcessTree: true);
            string s35Out = await p35.StandardOutput.ReadToEndAsync() + await p35.StandardError.ReadToEndAsync();
            Check(!s35Out.Contains("Invalid encoding", StringComparison.OrdinalIgnoreCase) &&
                  !s35Out.Contains("Cannot load MIDI soundfont", StringComparison.OrdinalIgnoreCase),
                $"xsystem35.exe accepted CLI args & MIDI soundfont (output: {s35Out.Trim()})");
        }

        // 7c. system3 launch info & real CLI acceptance
        var s3Entry = scanned.First(g => g.Engine == GameEngine.System3);
        ProcessStartInfo s3Psi = EngineLauncher.BuildLaunchInfo(s3Entry, gbkSettings, detectRoot, packagedAppDir);
        Check(s3Psi.ArgumentList.Contains("-gamedir") && s3Psi.ArgumentList.Contains("-savedir"),
            "system3 launch passes -gamedir and -savedir");
        int saveArgIdx = s3Psi.ArgumentList.IndexOf("-savedir");
        Check(saveArgIdx >= 0 && s3Psi.ArgumentList[saveArgIdx + 1].EndsWith('/'),
            "system3 -savedir ends with trailing '/'");
        Check(s3Psi.Environment.ContainsKey("ALICEHUB_SYSTEM3_DATA_DIR"),
            "system3 sets ALICEHUB_SYSTEM3_DATA_DIR");
    }

    // 8. Update check parsing & commit metadata
    const string releaseJson = """
    {
      "tag_name": "1234567",
      "published_at": "2026-12-13T00:00:00Z",
      "assets": [
        { "name": "AliceHub-1234567-linux-x86_64.AppImage", "size": 1000, "browser_download_url": "https://github.com/TomorrowX6/AliceHub/releases/download/1234567/AliceHub-1234567-linux-x86_64.AppImage" },
        { "name": "AliceHub-1234567-windows-x86_64.zip", "size": 23456789, "browser_download_url": "https://github.com/TomorrowX6/AliceHub/releases/download/1234567/AliceHub-1234567-windows-x86_64.zip" }
      ]
    }
    """;
    UpdateReleaseInfo? rel = UpdateChecker.ParseLatestReleaseJson(releaseJson);
    Check(rel is not null, "UpdateChecker parses GitHub release JSON");
    Check(rel?.AssetName == "AliceHub-1234567-windows-x86_64.zip", "UpdateChecker selects windows-x86_64.zip");
    Check(rel?.SizeBytes == 23456789, "UpdateChecker parses asset size");
    if (!string.IsNullOrWhiteSpace(expectedHeadSha))
    {
        Check(UpdateChecker.IsValidCommitSha(expectedHeadSha), "Expected HEAD SHA is valid 40-char hex");
        string? cmp = UpdateChecker.BuildCompareUrl(expectedHeadSha, "1234567");
        Check(cmp is not null && cmp.Contains(expectedHeadSha), "UpdateChecker builds compare URL");
        if (!string.IsNullOrWhiteSpace(winuiDllPath))
        {
            byte[] dllBytes = await File.ReadAllBytesAsync(winuiDllPath);
            byte[] shaUtf16 = Encoding.Unicode.GetBytes(expectedHeadSha);
            byte[] shaAscii = Encoding.ASCII.GetBytes(expectedHeadSha);
            bool found = dllBytes.AsSpan().IndexOf(shaUtf16) >= 0 || dllBytes.AsSpan().IndexOf(shaAscii) >= 0;
            Check(found, "AliceHub.dll embeds the real 40-char HEAD commit SHA");
        }
    }
    Check(UpdateChecker.IsCompareBehind("""{"status":"behind","behind_by":3}"""), "UpdateChecker detects behind");
    Check(!UpdateChecker.IsCompareBehind("""{"status":"identical","behind_by":0}"""), "UpdateChecker detects up-to-date");
}
finally
{
    GameLibrary.SafeDeleteTree(root);
}

if (failures > 0)
{
    Console.Error.WriteLine($"WINUI CORE TESTS FAILED: {failures} failure(s)");
    return 1;
}

Console.WriteLine("ALL WINUI CORE OPS TESTS PASSED (binary install, junction delete, >2GiB + zip, save rollback & migration, game detection, online catalog/manifest, fonts/encoding/MIDI/engine launch, update check)");
return 0;
