using System.Diagnostics;
using System.IO.Compression;
using System.Net;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using AliceHub.Core;

Encoding.RegisterProvider(CodePagesEncodingProvider.Instance);

if (args is ["--graphics-fixture", string graphicsMode, "--check-opengl"])
    return await System4GraphicsChecks.RunFixtureAsync(graphicsMode);

if (args is ["--online-crash-worker", string workerRoot, string fixtureUrl])
{
    using var http = new HttpClient();
    var queue = new OnlineInstallQueue(workerRoot, http, 1, fixtureUrl);
    queue.Enqueue(OnlineHttpTests.Item("crash"));
    queue.Start();
    await Task.Delay(Timeout.InfiniteTimeSpan);
    return 0;
}

int failures = 0;
int checks = 0;

void Check(bool condition, string message)
{
    checks++;
    if (!condition)
    {
        Console.Error.WriteLine($"FAIL: {message}");
        failures++;
    }
}

bool portableChecks = args is ["--portable-checks"];
bool saveChecksOnly = args is ["--save-checks"];
bool updaterChecksOnly = args is ["--updater-checks"];
if (!portableChecks && !saveChecksOnly && !updaterChecksOnly &&
    args.Length > 0 && args[0].StartsWith("--", StringComparison.Ordinal))
{
    Console.Error.WriteLine($"FAIL: Unrecognized option: {string.Join(' ', args)}");
    return 1;
}
string baseTestRoot = !portableChecks && !saveChecksOnly && !updaterChecksOnly && args.Length > 0 && !string.IsNullOrWhiteSpace(args[0])
    ? Path.GetFullPath(args[0])
    : Path.Combine(Path.GetTempPath(), $"alicehub-winui-test-{Guid.NewGuid():N}");
string root = Path.Combine(baseTestRoot, $"run-{Guid.NewGuid():N}");
string expectedHeadSha = args.Length > 1 ? args[1] : "";
string? winuiDllPath = args.Length > 2 ? Path.GetFullPath(args[2]) : null;
if (winuiDllPath is not null && !File.Exists(winuiDllPath))
{
    Console.Error.WriteLine($"FAIL: Packaged WinUI DLL not found: {winuiDllPath}");
    return 1;
}
string? packagedAppDir = winuiDllPath is not null ? Path.GetDirectoryName(winuiDllPath) : null;
Directory.CreateDirectory(root);

try
{
    if (saveChecksOnly)
    {
        await WebDavSyncChecks.RunAsync(root, Check);
        await OfflineSaveEditorCases.RunAsync(root, Check);
        await AllCgSaveCatalogTests.RunAsync(root, Check);
        await SaveWorkflowTests.RunAsync(root, packagedAppDir, Check);
        Console.WriteLine($"Save workflow checks: {checks - failures}/{checks} passed.");
        return failures == 0 ? 0 : 1;
    }
    if (updaterChecksOnly)
    {
        await TestAppUpdaterAsync();
        Console.WriteLine($"Updater checks: {checks - failures}/{checks} passed.");
        return failures == 0 ? 0 : 1;
    }

    await ArtworkLoadChecks.RunAsync(Check);
    await System4GraphicsChecks.RunAsync(root, packagedAppDir, Check);
    InputProfileChecks.Run(root, Check);
    GameFontLaunchChecks.Run(root, Check);
    OfficialStoreCatalogChecks.Run(Check);
    RuntimeControlChecks.Run(root, Check);
    await RuntimeControlChecks.RunAsync(root, Check);
    await RuntimeControlShutdownChecks.RunAsync(root, Check);

    // GBK System40.ini GameName must not be mangled as Shift-JIS halfwidth-katakana mojibake,
    // while authentic Shift-JIS System40.ini titles remain intact.
    System.Text.Encoding.RegisterProvider(System.Text.CodePagesEncodingProvider.Instance);
    string gbkIniDir = Path.Combine(root, "gbk-ini-game");
    Directory.CreateDirectory(gbkIniDir);
    File.WriteAllBytes(
        Path.Combine(gbkIniDir, "System40.ini"),
        System.Text.Encoding.GetEncoding(936).GetBytes("GameName = \"《兰斯1》摘要版/Rance 1 Digest\"\r\n"));
    Check(
        GameLibrary.ReadGameTitle(gbkIniDir) == "《兰斯1》摘要版/Rance 1 Digest",
        "GBK System40.ini GameName decodes cleanly without Shift-JIS halfwidth-katakana mojibake");
    string sjisIniDir = Path.Combine(root, "sjis-ini-game");
    Directory.CreateDirectory(sjisIniDir);
    File.WriteAllBytes(
        Path.Combine(sjisIniDir, "System40.ini"),
        System.Text.Encoding.GetEncoding(932).GetBytes("GameName = \"ランス０２ －反逆の少女たち－\"\r\n"));
    Check(
        GameLibrary.ReadGameTitle(sjisIniDir) == "ランス０２ －反逆の少女たち－",
        "Shift-JIS System40.ini GameName decodes cleanly");

    await ImportCases.RunAsync(root, packagedAppDir, Check);
    if (!portableChecks)
        await ImportCases.CheckLinksAsync(root, Check);
    await OverlayChecks.RunAsync(root, Check);
    await WebDavSyncChecks.RunAsync(root, Check);
    await OfflineSaveEditorCases.RunAsync(root, Check);
    await AllCgSaveCatalogTests.RunAsync(root, Check);
    await SaveWorkflowTests.RunAsync(root, packagedAppDir, Check);
    await Wave2PerformanceChecks.RunAsync(root, Check);

    // 1. Binary install integrity (no LF->CRLF corruption, optional SHA-256 verification, size enforcement)
    byte[] binaryPayload =
    [
        0x00, 0x0A, 0x0A, 0x0D, 0x0A, 0x1A, 0xFF, 0x0A,
        (byte)'A', (byte)'L', (byte)'I', (byte)'C', (byte)'E', 0x0A, 0x00, 0x1A, 0x0A,
    ];
    string expectedSha = Convert.ToHexString(SHA256.HashData(binaryPayload)).ToLowerInvariant();
    string binaryDir = Path.Combine(root, "binary");
    string stagedFile = Path.Combine(binaryDir, "payload.ain");
    await using (var ms = new MemoryStream(binaryPayload))
    {
        await BinaryInstaller.StageAndVerifyFileAsync(ms, stagedFile, binaryPayload.Length, expectedSha);
    }
    byte[] readBack = await File.ReadAllBytesAsync(stagedFile);
    Check(readBack.SequenceEqual(binaryPayload), "BinaryInstaller preserves exact bytes (LF/CRLF/0x1A/0x00)");
    Check(await BinaryInstaller.ComputeSha256Async(stagedFile) == expectedSha, "BinaryInstaller SHA-256 matches");

    string trimmedShaFile = Path.Combine(binaryDir, "payload-trimmed-sha.ain");
    await using (var ms = new MemoryStream(binaryPayload))
    {
        await BinaryInstaller.StageAndVerifyFileAsync(ms, trimmedShaFile, binaryPayload.Length, $"  {expectedSha.ToUpperInvariant()}  ");
    }
    Check((await File.ReadAllBytesAsync(trimmedShaFile)).SequenceEqual(binaryPayload),
        "BinaryInstaller trims and matches case-insensitive SHA-256");

    string nullShaFile = Path.Combine(binaryDir, "payload-null-sha.ain");
    await using (var ms = new MemoryStream(binaryPayload))
    {
        await BinaryInstaller.StageAndVerifyFileAsync(ms, nullShaFile, binaryPayload.Length, expectedSha256: null);
    }
    Check((await File.ReadAllBytesAsync(nullShaFile)).SequenceEqual(binaryPayload),
        "BinaryInstaller with expectedSha256: null preserves exact bytes");

    string whitespaceShaFile = Path.Combine(binaryDir, "payload-whitespace-sha.ain");
    await using (var ms = new MemoryStream(binaryPayload))
    {
        await BinaryInstaller.StageAndVerifyFileAsync(ms, whitespaceShaFile, binaryPayload.Length, expectedSha256: "   ");
    }
    Check((await File.ReadAllBytesAsync(whitespaceShaFile)).SequenceEqual(binaryPayload),
        "BinaryInstaller with whitespace expectedSha256 preserves exact bytes");

    bool rejectedBadSha = false;
    string badShaFile = Path.Combine(binaryDir, "bad.ain");
    try
    {
        await using var ms = new MemoryStream(binaryPayload);
        await BinaryInstaller.StageAndVerifyFileAsync(ms, badShaFile, binaryPayload.Length, new string('0', 64));
    }
    catch (IOException)
    {
        rejectedBadSha = true;
    }
    Check(rejectedBadSha && !File.Exists(badShaFile), "BinaryInstaller rejects mismatched SHA-256");

    bool rejectedBadSizeNullSha = false;
    string badSizeNullFile = Path.Combine(binaryDir, "bad-size-null-sha.ain");
    try
    {
        await using var ms = new MemoryStream(binaryPayload);
        await BinaryInstaller.StageAndVerifyFileAsync(ms, badSizeNullFile, binaryPayload.Length + 1, expectedSha256: null);
    }
    catch (IOException)
    {
        rejectedBadSizeNullSha = true;
    }
    Check(rejectedBadSizeNullSha && !File.Exists(badSizeNullFile),
        "BinaryInstaller with expectedSha256: null still rejects mismatched expectedSize");

    bool rejectedBadSizeWhitespaceSha = false;
    string badSizeWhitespaceFile = Path.Combine(binaryDir, "bad-size-whitespace-sha.ain");
    try
    {
        await using var ms = new MemoryStream(binaryPayload);
        await BinaryInstaller.StageAndVerifyFileAsync(ms, badSizeWhitespaceFile, binaryPayload.Length - 1, expectedSha256: "   ");
    }
    catch (IOException)
    {
        rejectedBadSizeWhitespaceSha = true;
    }
    Check(rejectedBadSizeWhitespaceSha && !File.Exists(badSizeWhitespaceFile) &&
        Directory.GetFiles(binaryDir, "*.stage-*").Length == 0,
        "BinaryInstaller with whitespace expectedSha256 still rejects mismatched expectedSize and cleans temp files");

    if (portableChecks)
    {
        Console.WriteLine("Portable subset skips NTFS junctions, Windows translation pipes and the packaged app checks.");
        await TestAppUpdaterAsync();
        await TranslationTests.RunPortableAsync(root, Check);
        await OnlineHttpTests.RunAsync(Path.Combine(root, "http-installs"), Check);
        Console.WriteLine($"Portable workflow checks: {checks - failures}/{checks} passed (excludes Windows-only tests).");
        return failures == 0 ? 0 : 1;
    }

    await TranslationTests.RunAsync(root, Check);

    string appearanceRoot = Path.Combine(root, "appearance");
    Directory.CreateDirectory(appearanceRoot);
    File.WriteAllText(PortablePaths.GetSettingsPath(appearanceRoot), """{"Language":"ja","Theme":"light"}""");
    var oldAppearance = AppSettings.Load(appearanceRoot);
    Check(oldAppearance.Palette == "default" && oldAppearance.Language == "ja" && oldAppearance.Theme == "light",
        "Legacy settings without palette fields retain language and theme");
    oldAppearance.Palette = "custom";
    oldAppearance.CustomPaletteColor = "#AA33CC";
    oldAppearance.Theme = "dark";
    oldAppearance.Language = "zh";
    oldAppearance.Save(appearanceRoot);
    var savedAppearance = AppSettings.Load(appearanceRoot);
    Check(savedAppearance.Palette == "custom" && savedAppearance.CustomPaletteColor == "#AA33CC" &&
        savedAppearance.Theme == "dark" && savedAppearance.Language == "zh", "Custom appearance and language persist together");
    Check(AppearancePalette.TryParseColor(" #A3C ", out uint color) && color == 0xAA33CC &&
        !AppearancePalette.TryParseColor("#G00000", out _), "Custom palette parses RGB shorthand and rejects invalid input");
    var darkCustom = AppearancePalette.Resolve(savedAppearance.Palette, savedAppearance.CustomPaletteColor, true);
    var lightCustom = AppearancePalette.Resolve(savedAppearance.Palette, savedAppearance.CustomPaletteColor, false);
    var darkDefault = AppearancePalette.Resolve("default", null, true);
    Check(darkCustom.Primary != lightCustom.Primary && darkCustom.Primary != darkDefault.Primary &&
        AppearancePalette.Resolve("rose", null, false) != AppearancePalette.Resolve("jade", null, false),
        "Custom and preset palettes generate distinct light and dark colors");
    Check(AppearancePalette.Resolve("custom", "invalid", true) == darkDefault,
        "Malformed saved custom color falls back to the default palette");
    var updateStatus = await UpdateChecker.CheckForUpdatesAsync(new HttpClient(), "unknown");
    Check(updateStatus.Status == UpdateCheckStatus.MissingCommit && updateStatus.GetMessage("zh") != updateStatus.Message &&
        updateStatus.GetMessage("ja") != updateStatus.Message && updateStatus.GetMessage("zh") != updateStatus.GetMessage("ja"),
        "Update check statuses are localized independently in Chinese, English and Japanese");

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

    string bootstrap = Path.Combine(root, "bootstrap", "storage-location.json");
    string sourceRoot = Path.Combine(root, "migration-source");
    string destinationRoot = Path.Combine(root, "migration-destination");
    Directory.CreateDirectory(sourceRoot);
    Check(PortablePaths.ReadConfiguredDataRoot(bootstrap) is null, "Missing bootstrap has no configured root");
    File.WriteAllText(Path.Combine(root, "invalid-bootstrap.json"), "{broken");
    Check(PortablePaths.ReadConfiguredDataRoot(Path.Combine(root, "invalid-bootstrap.json")) is null,
        "Malformed bootstrap has no configured root");
    PortablePaths.SaveConfiguredDataRoot(sourceRoot, bootstrap);
    Check(PortablePaths.ReadConfiguredDataRoot(bootstrap) == sourceRoot, "Bootstrap persists the selected root");
    string? priorData = Environment.GetEnvironmentVariable("ALICEHUB_DATA_DIR");
    string? priorRoot = Environment.GetEnvironmentVariable("ALICEHUB_ROOT");
    try
    {
        Environment.SetEnvironmentVariable("ALICEHUB_DATA_DIR", null);
        Environment.SetEnvironmentVariable("ALICEHUB_ROOT", null);
        Check(PortablePaths.ResolveDataRoot(bootstrapConfigPath: bootstrap) == sourceRoot, "Configured root is used without overrides");
        string envRoot = Path.Combine(root, "env-root");
        string envData = Path.Combine(root, "env-data");
        Environment.SetEnvironmentVariable("ALICEHUB_ROOT", envRoot);
        Check(PortablePaths.ResolveDataRoot(bootstrapConfigPath: bootstrap) == envRoot, "ALICEHUB_ROOT overrides bootstrap");
        Environment.SetEnvironmentVariable("ALICEHUB_DATA_DIR", envData);
        Check(PortablePaths.ResolveDataRoot(bootstrapConfigPath: bootstrap) == envData, "ALICEHUB_DATA_DIR overrides ALICEHUB_ROOT");
        Check(PortablePaths.ResolveDataRoot(sourceRoot, bootstrap) == sourceRoot, "Explicit root overrides environment");
        PortablePaths.SaveConfiguredDataRoot(null, bootstrap);
        PortablePaths.SaveConfiguredDataRoot(null, bootstrap);
        Check(!File.Exists(bootstrap) && PortablePaths.ReadConfiguredDataRoot(bootstrap) is null,
            "Selecting portable clears any previous profile-wide storage pointer and can be repeated");
    }
    finally
    {
        Environment.SetEnvironmentVariable("ALICEHUB_DATA_DIR", priorData);
        Environment.SetEnvironmentVariable("ALICEHUB_ROOT", priorRoot);
    }

    AppSettings initialSettings = AppSettings.Load(sourceRoot);
    Check(!initialSettings.OnboardingCompleted && !initialSettings.OnlineInstallEnabled, "Onboarding and online permission default off");
    initialSettings.OnboardingCompleted = true;
    initialSettings.OnlineInstallEnabled = true;
    initialSettings.Save(sourceRoot);
    AppSettings reloadedOnboardingSettings = AppSettings.Load(sourceRoot);
    Check(reloadedOnboardingSettings.OnboardingCompleted && reloadedOnboardingSettings.OnlineInstallEnabled, "Onboarding and online permission round-trip");

    string blockingFile = Path.Combine(root, "blocked-migration-target");
    File.WriteAllText(blockingFile, "not a directory");
    foreach (string invalid in new[] { "", sourceRoot.ToUpperInvariant(), root, Path.Combine(sourceRoot, "nested"), blockingFile })
    {
        bool rejected = false;
        try { StorageMigration.ValidateTarget(sourceRoot, invalid); }
        catch (Exception ex) when (ex is ArgumentException or IOException) { rejected = true; }
        Check(rejected, $"Migration rejects invalid destination: {invalid}");
    }
    StorageMigrationResult failedMigration = await StorageMigration.MigrateDataRootAsync(sourceRoot, blockingFile, deleteSourceAfterSuccess: true);
    Check(!failedMigration.Success && failedMigration.ErrorMessage is not null && File.Exists(PortablePaths.GetSettingsPath(sourceRoot)),
        "Failed migration reports an error and retains source settings");

    string[] sourceFiles = ["games/Copied/Game.ain", "games/Copied/SaveData/save01.asd", "backups/save.zip",
        ".cache/artwork/icon.png", ".staging/download.bin", "custom.dat", "games/Copied/conflict.dat"];
    foreach (string relative in sourceFiles)
    {
        string file = Path.Combine(sourceRoot, relative);
        Directory.CreateDirectory(Path.GetDirectoryName(file)!);
        File.WriteAllBytes(file, binaryPayload);
    }
    GameImporter.CreateDirectoryJunction(Path.Combine(sourceRoot, "games", "Linked"), targetDir);
    string destinationConflict = Path.Combine(destinationRoot, "games", "Copied", "conflict.dat");
    Directory.CreateDirectory(Path.GetDirectoryName(destinationConflict)!);
    File.WriteAllText(destinationConflict, "existing");
    StorageMigrationResult migrated = await StorageMigration.MigrateDataRootAsync(sourceRoot, destinationRoot, deleteSourceAfterSuccess: true);
    Check(migrated.Success && migrated.CopiedFiles == 5 && migrated.PreservedJunctions == 1 && migrated.SkippedExisting == 1 &&
          migrated.MigratedBytes == 4L * binaryPayload.Length + new FileInfo(PortablePaths.GetSettingsPath(destinationRoot)).Length,
        $"Migration counts files, bytes, links and conflicts: {migrated}");
    Check(sourceFiles.Where(relative => !relative.StartsWith('.') && !relative.EndsWith("conflict.dat")).All(relative =>
            File.ReadAllBytes(Path.Combine(destinationRoot, relative)).SequenceEqual(binaryPayload) && !File.Exists(Path.Combine(sourceRoot, relative))) &&
          AppSettings.Load(destinationRoot).OnboardingCompleted, "Migration preserves game, legacy PC save, backup, settings and other data");
    Check(File.ReadAllText(destinationConflict) == "existing" &&
          File.Exists(Path.Combine(sourceRoot, "games", "Copied", "conflict.dat")), "Migration keeps both versions of a conflicting file");
    Check(!Directory.Exists(Path.Combine(destinationRoot, ".cache")) && !Directory.Exists(Path.Combine(destinationRoot, ".staging")) &&
          Directory.Exists(Path.Combine(sourceRoot, ".cache")) && Directory.Exists(Path.Combine(sourceRoot, ".staging")),
        "Migration does not copy or delete rebuildable directories");
    string destinationLink = Path.Combine(destinationRoot, "games", "Linked");
    Check(GameLibrary.IsReparsePoint(destinationLink) && File.Exists(Path.Combine(destinationLink, "SaveData", "save01.asd")) &&
          !Directory.Exists(Path.Combine(sourceRoot, "games", "Linked")) && File.ReadAllBytes(targetSave).SequenceEqual(binaryPayload),
        "Migration recreates the NTFS junction and source cleanup preserves its external PC save");
    string emptyRoot = Path.Combine(root, "empty-migration-source");
    Directory.CreateDirectory(emptyRoot);
    Check(await StorageMigration.MigrateDataRootAsync(emptyRoot, Path.Combine(root, "empty-migration-target")) ==
          new StorageMigrationResult(0, 0, 0, 0, true, null), "Empty data root migrates without data copies");

    string cacheLink = Path.Combine(sourceRoot, ".cache", "linked");
    GameImporter.CreateDirectoryJunction(cacheLink, targetDir);
    CacheScanResult cacheScan = CacheCleaner.Scan(sourceRoot);
    Check(cacheScan.RoutineBytes == binaryPayload.Length && cacheScan.StagingBytes == binaryPayload.Length &&
          cacheScan.TotalBytes == 2 * binaryPayload.Length && cacheScan.FileCount == 2, "Cache scan counts only rebuildable regular files");
    CacheCleanResult cacheClear = CacheCleaner.Clear(sourceRoot, includeStaging: false);
    Check(cacheClear == new CacheCleanResult(binaryPayload.Length, 1, 1) &&
          Directory.Exists(Path.Combine(sourceRoot, ".staging")), "Routine-only cleanup does not remove staging");
    cacheClear = CacheCleaner.Clear(sourceRoot);
    Check(cacheClear == new CacheCleanResult(binaryPayload.Length, 1, 1) && CacheCleaner.Scan(sourceRoot).TotalBytes == 0 &&
          GameLibrary.IsReparsePoint(cacheLink) && File.Exists(targetSave), "Cache cleanup skips linked targets and removes staged files");
    Check(CacheCleaner.Clear(destinationRoot) == new CacheCleanResult(0, 0, 0) &&
          File.Exists(Path.Combine(destinationRoot, "backups", "save.zip")) &&
          File.Exists(Path.Combine(destinationRoot, "games", "Copied", "SaveData", "save01.asd")) &&
          File.Exists(PortablePaths.GetSettingsPath(destinationRoot)), "Cache cleanup leaves games, backups and settings alone");
    Check(CacheCleaner.FormatBytes(0) == "0 B" && CacheCleaner.FormatBytes(1024) == "1 KiB", "Cache size formatting");
    bool rejectedEmptyCacheRoot = false;
    try { CacheCleaner.Clear(""); }
    catch (ArgumentException) { rejectedEmptyCacheRoot = true; }
    Check(rejectedEmptyCacheRoot, "Cache cleanup rejects a blank root instead of targeting the current directory");

    string queueSource = Path.Combine(root, "queue-migration-source");
    string queueTarget = Path.Combine(root, "queue-migration-target");
    using var queueHttp = new HttpClient();
    var sourceQueue = new OnlineInstallQueue(queueSource, queueHttp, 1);
    Guid pausedId = sourceQueue.Enqueue(new OnlineCatalogItem("fixture", "Offline fixture", "", "System4", binaryPayload.Length * 2));
    sourceQueue.Pause(pausedId);
    string queueStage = PortablePaths.GetStagingDirectory(queueSource);
    string jobPath = Path.Combine("download-tasks", pausedId.ToString("N"));
    string partialPath = Path.Combine(jobPath, "payload", "fixture.part");
    string journalPath = Path.Combine(jobPath, "task.json");
    Directory.CreateDirectory(Path.GetDirectoryName(Path.Combine(queueStage, partialPath))!);
    File.WriteAllBytes(Path.Combine(queueStage, partialPath), binaryPayload);
    string rollbackPath = Path.Combine($"reinstall-prev-Fixture-{Guid.NewGuid():N}", "SaveData", "save01.asd");
    Directory.CreateDirectory(Path.GetDirectoryName(Path.Combine(queueStage, rollbackPath))!);
    File.WriteAllBytes(Path.Combine(queueStage, rollbackPath), binaryPayload);
    File.WriteAllBytes(Path.Combine(queueStage, "temporary.bin"), binaryPayload);
    string orphan = Path.Combine(queueStage, "download-tasks", Guid.NewGuid().ToString("N"));
    Directory.CreateDirectory(orphan);
    File.WriteAllText(Path.Combine(orphan, "task.json"), "not a valid journal");

    StorageMigrationResult queueMigration = await StorageMigration.MigrateDataRootAsync(queueSource, queueTarget);
    string targetStage = PortablePaths.GetStagingDirectory(queueTarget);
    Check(queueMigration.Success && !File.Exists(Path.Combine(targetStage, "temporary.bin")) &&
          !Directory.Exists(Path.Combine(targetStage, "download-tasks", Path.GetFileName(orphan))) &&
          File.Exists(Path.Combine(queueStage, partialPath)) && File.Exists(Path.Combine(queueStage, rollbackPath)),
        "Migration copies only recoverable staging data and leaves the previous data root intact");
    var targetQueue = new OnlineInstallQueue(queueTarget, queueHttp, 1);
    targetQueue.Start();
    Check(targetQueue.Snapshot().SingleOrDefault() == sourceQueue.Snapshot().Single() && !targetQueue.HasActiveWork &&
          File.ReadAllBytes(Path.Combine(targetStage, partialPath)).SequenceEqual(binaryPayload) &&
          File.ReadAllBytes(Path.Combine(targetStage, rollbackPath)).SequenceEqual(binaryPayload),
        "Destination queue reloads the same paused task, partial payload and recoverable legacy save");

    File.WriteAllText(Path.Combine(targetStage, partialPath), "destination payload");
    StorageMigrationResult conflictingQueue = await StorageMigration.MigrateDataRootAsync(queueSource, queueTarget);
    Check(conflictingQueue.Success && conflictingQueue.SkippedExisting == 2 &&
          File.ReadAllText(Path.Combine(targetStage, partialPath)) == "destination payload",
        "Existing destination tasks and recovery folders are not overwritten or merged");
    string blockedQueueTarget = Path.Combine(root, "blocked-queue-target");
    Directory.CreateDirectory(blockedQueueTarget);
    GameImporter.CreateDirectoryJunction(Path.Combine(blockedQueueTarget, ".staging"), targetDir);
    Check(!(await StorageMigration.MigrateDataRootAsync(queueSource, blockedQueueTarget, deleteSourceAfterSuccess: true)).Success &&
          File.Exists(Path.Combine(queueStage, journalPath)) && File.Exists(targetSave),
        "Migration rejects a linked destination staging folder without deleting source journals or touching its target");

    Check(CacheCleaner.Scan(queueSource).StagingBytes == binaryPayload.Length &&
          CacheCleaner.Clear(queueSource).FreedBytes == binaryPayload.Length &&
          !File.Exists(Path.Combine(queueStage, "temporary.bin")) &&
          File.ReadAllBytes(Path.Combine(queueStage, partialPath)).SequenceEqual(binaryPayload) &&
          File.Exists(Path.Combine(queueStage, rollbackPath)) &&
          new OnlineInstallQueue(queueSource, queueHttp, 1).Snapshot().SingleOrDefault() == sourceQueue.Snapshot().Single() &&
          CacheCleaner.Scan(queueSource).StagingBytes == 0,
        "Cache scan and cleanup exclude paused journals, partial payloads and reinstall recovery data");

    // 3. Large file (>2 GiB) support & ZIP import integrity
    string sparsePath = Path.Combine(root, "large_sparse.afa");
    const long largeSize = (2L * 1024L * 1024L * 1024L) + (128L * 1024L * 1024L);
    await using (var fs = new FileStream(sparsePath, FileMode.CreateNew, FileAccess.ReadWrite, FileShare.None))
    {
        NtfsSparseHelper.TrySetSparse(fs.SafeFileHandle);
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
    string artworkDirectory = Path.Combine(packagedAppDir ?? AppContext.BaseDirectory, "Artwork");
    foreach (var game in catalog)
    {
        string artworkPath = Path.Combine(artworkDirectory, GameArtwork.GetBundledFileName(game.Id));
        Check(File.Exists(artworkPath), $"Game artwork exists for {game.Id}: {artworkPath}");
    }
    Check(GameArtwork.GetBundledFileName("Escalayer Reboot") == "ic_game_escalayer_reboot.webp",
        "Library folder names normalize to the shared artwork key");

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
    Check(parsedManifest.Files[0].DownloadUrl == "https://alicehub.000.moe/rance10/files/payload.ain", "Manifest download URL uses alicehub.000.moe/<slug>/files/<key>");

    byte[] iniBytes = Encoding.UTF8.GetBytes("GameName = \"OnlineTestGame\"\n");
    GameEntry onlineGame = await BinaryInstaller.InstallFromManifestAsync(
        dataRoot,
        parsedManifest,
        (file, _) => Task.FromResult<Stream>(new MemoryStream(file.RelativePath == "payload.ain" ? binaryPayload : iniBytes)));
    Check(onlineGame.Engine == GameEngine.System4 && onlineGame.Title == "OnlineTestGame", "InstallFromManifestAsync installs & detects game");
    Check((await File.ReadAllBytesAsync(Path.Combine(onlineGame.FolderPath, "payload.ain"))).SequenceEqual(binaryPayload),
        "InstallFromManifestAsync preserves exact binary payload");

    await OnlineHttpTests.RunAsync(Path.Combine(root, "http-installs"), Check);

    // Per-installation fonts, text encoding, and native System 4 scale settings.
    string preferencesRoot = Path.Combine(root, "preferences");
    string fontSources = Path.Combine(root, "font_sources");
    string fontLibrary = PortablePaths.GetFontsDirectory(preferencesRoot);
    Check(GameFontSettings.ListFonts(preferencesRoot).Count == 0, "New font library is empty");
    Check(GameFontSettings.SanitizeFontFileName(@"C:\dir\Bad:Fo?nt.TTC") == "BadFont.TTC" &&
          GameFontSettings.SanitizeFontFileName("face\u0001.otc") == "face.otc", "Font names are sanitized");
    Check(new string?[] { null, "", ".hidden.ttf", "not-a-font.zip", "CON.ttf", new string('a', 117) + ".ttf" }
        .All(name => GameFontSettings.SanitizeFontFileName(name) is null), "Unsafe font names are rejected");

    string firstSource = Path.Combine(fontSources, "first", "Face.TTF");
    string secondSource = Path.Combine(fontSources, "second", "Face.TTF");
    string duplicateSource = Path.Combine(fontSources, "second", "Copy.otf");
    Directory.CreateDirectory(Path.GetDirectoryName(firstSource)!);
    Directory.CreateDirectory(Path.GetDirectoryName(secondSource)!);
    File.WriteAllBytes(firstSource, [1, 2, 3]);
    File.WriteAllBytes(secondSource, [4, 5, 6]);
    File.Copy(secondSource, duplicateSource);
    string firstFont = GameFontSettings.ImportFont(preferencesRoot, firstSource);
    string secondFont = GameFontSettings.ImportFont(preferencesRoot, secondSource);
    Check(firstFont == "Face.TTF" && secondFont == "Face (1).TTF", "Distinct font contents get separate collision names");
    Check(GameFontSettings.ImportFont(preferencesRoot, firstSource) == firstFont &&
          GameFontSettings.ImportFont(preferencesRoot, duplicateSource) == secondFont &&
          GameFontSettings.ListFonts(preferencesRoot).SequenceEqual(new[] { secondFont, firstFont }),
        "Font import reuses identical contents and lists only published files");
    string emptyFont = Path.Combine(fontSources, "empty.otc");
    File.WriteAllBytes(emptyFont, []);
    bool emptyFontRejected = false;
    try { GameFontSettings.ImportFont(preferencesRoot, emptyFont); } catch (IOException) { emptyFontRejected = true; }
    bool invalidFontRejected = false;
    try { GameFontSettings.ImportFont(preferencesRoot, Path.Combine(fontSources, "invalid.bin")); } catch (ArgumentException) { invalidFontRejected = true; }
    Check(emptyFontRejected && invalidFontRejected && Directory.GetFiles(fontLibrary).Length == 2,
        "Empty and unsupported imports fail without leaving temporary files");
    string outsideFont = Path.Combine(preferencesRoot, "outside.ttf");
    File.Copy(firstSource, outsideFont);
    Check(!GameFontSettings.DeleteFont(preferencesRoot, "../outside.ttf") &&
          !GameFontSettings.DeleteFont(preferencesRoot, "absent.ttf") && File.Exists(outsideFont),
        "Deletion rejects traversal and nonexistent library files");

    var local4 = scanned.Single(game => game.Engine == GameEngine.System4);
    var local35 = scanned.Single(game => game.Engine == GameEngine.System35);
    var local3 = scanned.Single(game => game.Engine == GameEngine.System3);
    string localKey = GamePreferenceKey.Get(local4, detectRoot);
    Check(localKey == "games/SjisGame", "Managed game preference key is relative to the portable root");
    var externalA = new GameEntry { Id = "Game", Title = "A", FolderPath = Path.Combine(root, "a", "Game"), Engine = GameEngine.System4, IsLinked = true };
    var externalB = new GameEntry { Id = "Game", Title = "B", FolderPath = Path.Combine(root, "b", "Game"), Engine = GameEngine.System4 };
    string externalKeyA = GamePreferenceKey.Get(externalA, preferencesRoot);
    string externalKeyB = GamePreferenceKey.Get(externalB, preferencesRoot);
    Check(externalKeyA.StartsWith("linked/Game__") && externalKeyA.Length == "linked/Game__".Length + 12 &&
          externalKeyB.StartsWith("linked/Game__") && externalKeyA != externalKeyB,
        "Linked and external instances with the same folder name get different stable keys");
    Check(GamePreferenceKey.Get(new GameEntry
        { Id = "Game", Title = "A", FolderPath = externalA.FolderPath + Path.DirectorySeparatorChar, Engine = GameEngine.System4, IsLinked = true },
        preferencesRoot) == externalKeyA, "Trailing directory separator does not change the linked instance key");

    var preferences = new AppSettings { DefaultEncoding = "cp936" };
    Check(GameFontSettings.ResolveFontPath(preferences, externalA, preferencesRoot) is null &&
          GameTextEncoding.ResolveEffectiveCliEncoding(preferences, externalA, preferencesRoot) == "gbk",
        "Unset preferences use the default font and global encoding");
    preferences.PerGameFonts[externalKeyA] = firstFont;
    preferences.PerGameFonts[externalKeyB] = secondFont;
    preferences.PerGameEncodings[externalKeyA] = GameTextEncoding.Auto;
    preferences.PerGameEncodings[externalKeyB] = GameTextEncoding.Utf8;
    preferences.PerGameFontScales[externalKeyA] = 135;
    preferences.PerGameScrollbarScales[externalKeyB] = 240;
    GameUpscalingSettings.Set(preferences, externalA, preferencesRoot, GameUpscalingSettings.Anime4K);
    GameUpscalingSettings.Set(preferences, externalB, preferencesRoot, GameUpscalingSettings.Lanczos);
    preferences.Save(preferencesRoot);
    preferences = AppSettings.Load(preferencesRoot);
    Check(preferences.PerGameFonts.ContainsKey(externalKeyA.ToUpperInvariant()) &&
          preferences.PerGameEncodings.ContainsKey(externalKeyB.ToUpperInvariant()) &&
          preferences.PerGameFontScales.ContainsKey(externalKeyA.ToUpperInvariant()) &&
          preferences.PerGameScrollbarScales.ContainsKey(externalKeyB.ToUpperInvariant()),
        "All persisted preference maps retain case-insensitive instance keys");
    Check(GameFontSettings.ResolveFontPath(preferences, externalA, preferencesRoot) == Path.Combine(fontLibrary, firstFont) &&
          GameFontSettings.ResolveFontPath(preferences, externalB, preferencesRoot) == Path.Combine(fontLibrary, secondFont) &&
          GameTextEncoding.ResolveEffectiveCliEncoding(preferences, externalA, preferencesRoot) is null &&
          GameTextEncoding.ResolveEffectiveCliEncoding(preferences, externalB, preferencesRoot) == "utf8",
        "Same-name instances resolve independent font and encoding overrides");
    Check(preferences.PerGameUpscalers.ContainsKey(externalKeyA.ToUpperInvariant()) &&
          GameUpscalingSettings.Read(preferences, externalA, preferencesRoot) == GameUpscalingSettings.Anime4K &&
          GameUpscalingSettings.Read(preferences, externalB, preferencesRoot) == GameUpscalingSettings.Lanczos,
        "Same-name instances keep distinct upscaling modes across settings reloads");
    GameUpscalingSettings.Set(preferences, externalA, preferencesRoot, GameUpscalingSettings.Default);
    Check(!preferences.PerGameUpscalers.ContainsKey(externalKeyA) &&
          GameUpscalingSettings.Read(preferences, externalB, preferencesRoot) == GameUpscalingSettings.Lanczos,
        "Resetting the selected instance leaves other upscaling settings intact");
    Check(GameFontSettings.DeleteFont(preferencesRoot, secondFont) &&
          GameFontSettings.ResolveFontPath(preferences, externalB, preferencesRoot) is null &&
          File.Exists(Path.Combine(fontLibrary, firstFont)), "Removing a font falls back to default without removing other fonts");

    string maiWrapper = Path.Combine(root, "mai_wrapper");
    string maiGame = Path.Combine(maiWrapper, "game");
    string maiDir = Path.Combine(maiGame, "MaI");
    Directory.CreateDirectory(maiDir);
    File.Copy(Path.Combine(s4SjisDir, "test.ain"), Path.Combine(maiGame, "test.ain"));
    Check(!GameTextEncoding.HasMaiRemapTable(maiWrapper), "Missing Mai table is not detected");
    Directory.CreateDirectory(Path.Combine(maiDir, "WORD.MAI"));
    Check(!GameTextEncoding.HasMaiRemapTable(maiWrapper), "A directory named WORD.MAI is not a Mai table");
    Directory.Delete(Path.Combine(maiDir, "WORD.MAI"));
    File.WriteAllText(Path.Combine(maiDir, "WORD.MAI"), "fixture");
    Check(GameTextEncoding.HasMaiRemapTable(maiWrapper), "Mai detection is case-insensitive and searches the effective game folder");

    string fixtureEngineDir = Path.Combine(root, "launch_fixtures");
    string fixtureFonts = Path.Combine(fixtureEngineDir, "share", "alicehub", "fonts");
    Directory.CreateDirectory(fixtureFonts);
    foreach (string engine in new[] { "xsystem4.exe", "xsystem35.exe", "system3.exe" })
        File.WriteAllBytes(Path.Combine(fixtureEngineDir, engine), []);
    string bundledFallback = Path.Combine(fixtureFonts, "HanaMinA.ttf");
    File.Copy(firstSource, bundledFallback);
    string launchFontName = GameFontSettings.ImportFont(detectRoot, firstSource);
    string launchFont = Path.Combine(PortablePaths.GetFontsDirectory(detectRoot), launchFontName);
    var launchSettings = new AppSettings { DefaultEncoding = "gbk" };
    foreach (GameEntry game in new[] { local4, local35, local3 })
    {
        string key = GamePreferenceKey.Get(game, detectRoot);
        launchSettings.PerGameFonts[key] = launchFontName;
        launchSettings.PerGameEncodings[key] = GameTextEncoding.Utf8;
    }

    string? inheritedUpscaler = Environment.GetEnvironmentVariable("ALICEHUB_UPSCALER");
    string? inheritedStrength = Environment.GetEnvironmentVariable("ALICEHUB_UPSCALER_STRENGTH");
    try
    {
        Environment.SetEnvironmentVariable("ALICEHUB_UPSCALER", "inherited");
        Environment.SetEnvironmentVariable("ALICEHUB_UPSCALER_STRENGTH", "199");
        var upscalingSettings = new AppSettings();
        foreach (var (game, config) in new[]
                 {
                     (local4, new GameUpscalingConfig(GameUpscalingSettings.Fsr, 110, 0, 20, 10, true, 15, 110, 110)),
                     (local35, new GameUpscalingConfig(GameUpscalingSettings.CatmullRom, 25, 0, 0, 15, true, -10, 95, 100)),
                     (local3, GameUpscalingConfig.ForMode(GameUpscalingSettings.Xbrz)),
                 })
        {
            var defaultEnv = EngineLauncher.BuildLaunchInfo(game, upscalingSettings, detectRoot, fixtureEngineDir).Environment;
            Check(!defaultEnv.ContainsKey("ALICEHUB_UPSCALER") && !defaultEnv.ContainsKey("ALICEHUB_UPSCALER_STRENGTH"),
                $"{game.Engine} default clears inherited upscaler env vars");
            GameUpscalingSettings.SetConfig(upscalingSettings, game, detectRoot, config);
            Check(GameUpscalingSettings.ReadConfig(upscalingSettings, game, detectRoot) == config.Normalized(),
                $"{game.Engine} detailed upscaling config round-trips");
            var configuredEnv = EngineLauncher.BuildLaunchInfo(game, upscalingSettings, detectRoot, fixtureEngineDir).Environment;
            Check(configuredEnv["ALICEHUB_UPSCALER"] == config.Mode,
                $"{game.Engine} launches with its configured upscaler");
            if (config.Mode == GameUpscalingSettings.Fsr)
            {
                Check(configuredEnv["ALICEHUB_UPSCALER_STRENGTH"] == "110" &&
                      configuredEnv["ALICEHUB_UPSCALER_EDGE_THRESHOLD"] == "20" &&
                      configuredEnv["ALICEHUB_UPSCALER_SOFTNESS"] == "10" &&
                      configuredEnv["ALICEHUB_UPSCALER_ANTI_RING"] == "1" &&
                      configuredEnv["ALICEHUB_UPSCALER_VIBRANCE"] == "15" &&
                      configuredEnv["ALICEHUB_UPSCALER_GAMMA"] == "110" &&
                      configuredEnv["ALICEHUB_UPSCALER_MIN_SCALE"] == "110",
                    "FSR exports detailed strength, edge threshold, softness, anti-ringing, vibrance, gamma, and min-scale env vars");
            }
            else if (config.Mode == GameUpscalingSettings.CatmullRom)
            {
                Check(configuredEnv["ALICEHUB_UPSCALER_STRENGTH"] == "25" &&
                      configuredEnv["ALICEHUB_UPSCALER_SOFTNESS"] == "15" &&
                      configuredEnv["ALICEHUB_UPSCALER_VIBRANCE"] == "-10" &&
                      configuredEnv["ALICEHUB_UPSCALER_GAMMA"] == "95" &&
                      !configuredEnv.ContainsKey("ALICEHUB_UPSCALER_DEBLUR"),
                    "Catmull-Rom exports strength, softness, and tone without Anime4K-only deblur env var");
            }
        }

        upscalingSettings.PerGameUpscalers[localKey] = "unknown";
        Check(!EngineLauncher.BuildLaunchInfo(local4, upscalingSettings, detectRoot, fixtureEngineDir)
                  .Environment.ContainsKey("ALICEHUB_UPSCALER"),
            "An unrecognized mode clears the inherited upscaler");
    }
    finally
    {
        Environment.SetEnvironmentVariable("ALICEHUB_UPSCALER", inheritedUpscaler);
        Environment.SetEnvironmentVariable("ALICEHUB_UPSCALER_STRENGTH", inheritedStrength);
    }

    string modifierPath = Path.Combine(detectRoot, "xsystem4", "modifier_config.json");
    Directory.CreateDirectory(Path.GetDirectoryName(modifierPath)!);
    File.WriteAllText(modifierPath, """{"lock_mask":42,"custom":{"enabled":true},"game_font_scale_pct":{"games/SjisGame":125,"games/Other":110},"game_scrollbar_scale_pct":{"games/Other":175}}""");
    Check(GameUiScaleSettings.Read(launchSettings, local4, detectRoot) == (125, 100), "System 4 reads existing scale config and defaults");
    launchSettings.PerGameFontScales[localKey] = 999;
    launchSettings.PerGameScrollbarScales[localKey] = 999;
    ProcessStartInfo custom4 = EngineLauncher.BuildLaunchInfo(local4, launchSettings, detectRoot, fixtureEngineDir);
    Check(ArgumentValue(custom4, "--font-gothic") == launchFont && ArgumentValue(custom4, "--font-mincho") == launchFont &&
          custom4.Environment["XSYSTEM4_FONT_GOTHIC"] == launchFont && custom4.Environment["XSYSTEM4_FONT_MINCHO"] == launchFont &&
          custom4.Environment["XSYSTEM4_FONT_FALLBACK"] == bundledFallback && ArgumentValue(custom4, "--encoding") == "utf8",
        "System 4 launches with the custom font, bundled fallback and explicit UTF-8 override");
    Check(custom4.Environment["XSYS4_MOD_GAME_KEY"] == localKey && custom4.Environment["XSYS4_MOD_CONFIG_FILE"] == modifierPath &&
          custom4.Environment["XSYS4_LAUNCHER_UI_SCALE"] == "1" &&
          custom4.ArgumentList.Contains("--save-format=rsm") && ArgumentValue(custom4, "--save-folder") == local4.SaveDirectory,
        "System 4 launch selects the exact native modifier key without changing its PC save format or path");
    using (JsonDocument updated = JsonDocument.Parse(File.ReadAllText(modifierPath)))
    {
        JsonElement config = updated.RootElement;
        Check(config.GetProperty("lock_mask").GetInt32() == 42 && config.GetProperty("custom").GetProperty("enabled").GetBoolean() &&
              config.GetProperty("game_font_scale_pct").GetProperty("games/Other").GetInt32() == 110 &&
              config.GetProperty("game_scrollbar_scale_pct").GetProperty("games/Other").GetInt32() == 175 &&
              config.GetProperty("game_font_scale_pct").GetProperty(localKey).GetInt32() == 160 &&
              config.GetProperty("game_scrollbar_scale_pct").GetProperty(localKey).GetInt32() == 300,
            "Scale sync clamps settings and preserves unrelated JSON and other games");
    }
    launchSettings.PerGameEncodings[localKey] = GameTextEncoding.Auto;
    Check(ArgumentValue(EngineLauncher.BuildLaunchInfo(local4, launchSettings, detectRoot, fixtureEngineDir), "--encoding") is null,
        "Explicit System 4 auto-detect does not inherit a forced global encoding");
    launchSettings.PerGameFontScales[localKey] = 100;
    launchSettings.PerGameScrollbarScales[localKey] = 100;
    GameUiScaleSettings.Sync(launchSettings, local4, detectRoot);
    Check(EngineLauncher.BuildLaunchInfo(local4, launchSettings, detectRoot, fixtureEngineDir).Environment["XSYS4_LAUNCHER_UI_SCALE"] == "1" &&
          !EngineLauncher.BuildLaunchInfo(local4, new AppSettings(), detectRoot, fixtureEngineDir).Environment.ContainsKey("XSYS4_LAUNCHER_UI_SCALE"),
        "An explicit reset still takes priority over legacy display settings; an unset override does not");
    using (JsonDocument resetDoc = JsonDocument.Parse(File.ReadAllText(modifierPath)))
        Check(!resetDoc.RootElement.GetProperty("game_font_scale_pct").TryGetProperty(localKey, out _) &&
              !resetDoc.RootElement.GetProperty("game_scrollbar_scale_pct").TryGetProperty(localKey, out _),
            "Resetting scale removes only the current game's entries");
    Check(GameUiScaleSettings.ClampFontScale(0) == 75 && GameUiScaleSettings.ClampScrollbarScale(0) == 100,
        "Windows scale settings enforce Android's slider minimums");

    string local35Key = GamePreferenceKey.Get(local35, detectRoot);
    string preSystem35Config = File.ReadAllText(modifierPath);
    launchSettings.PerGameFontScales[local35Key] = 125;
    ProcessStartInfo custom35 = EngineLauncher.BuildLaunchInfo(local35, launchSettings, detectRoot, fixtureEngineDir);
    Check(ArgumentValue(custom35, "-ttfont_gothic") == launchFont && ArgumentValue(custom35, "-ttfont_mincho") == launchFont &&
          custom35.Environment["XSYSTEM35_FONT_GOTHIC"] == launchFont && custom35.Environment["XSYSTEM35_FONT_MINCHO"] == launchFont &&
          custom35.Environment["XSYSTEM35_FONT_FALLBACK"] == bundledFallback && ArgumentValue(custom35, "-encoding") == "utf8" &&
          ArgumentValue(custom35, "-savedir") == local35.SaveDirectory &&
          custom35.Environment["XSYS35_FONT_SCALE"] == "125" &&
          File.ReadAllText(modifierPath) == preSystem35Config,
        "System 3.5 launches with custom font, XSYS35_FONT_SCALE, bundled fallback and encoding without touching System 4 modifier_config.json");
    launchSettings.PerGameFontScales[local35Key] = 100;
    Check(!EngineLauncher.BuildLaunchInfo(local35, launchSettings, detectRoot, fixtureEngineDir).Environment.ContainsKey("XSYS35_FONT_SCALE"),
        "System 3.5 omits XSYS35_FONT_SCALE when font scale is 100%");
    launchSettings.PerGameFontScales.Remove(local35Key);
    string preSystem3Config = File.ReadAllText(modifierPath);
    ProcessStartInfo unchanged3 = EngineLauncher.BuildLaunchInfo(local3, launchSettings, detectRoot, fixtureEngineDir);
    Check(!unchanged3.ArgumentList.Any(arg => arg.Contains("font") || arg.Contains("encoding")) &&
          !unchanged3.Environment.Values.Contains(launchFont) && File.ReadAllText(modifierPath) == preSystem3Config &&
          ArgumentValue(unchanged3, "-savedir") == local3.SaveDirectory + "/",
        "System 3 ignores unsupported settings and keeps its legacy save argument");
    File.WriteAllText(modifierPath, "{ invalid JSON");
    bool malformedScaleConfigRejected = false;
    try { GameUiScaleSettings.Sync(launchSettings, local4, detectRoot); } catch (JsonException) { malformedScaleConfigRejected = true; }
    Check(malformedScaleConfigRejected && File.ReadAllText(modifierPath) == "{ invalid JSON",
        "Malformed native modifier files are not overwritten");
    File.Delete(modifierPath);

    static string? ArgumentValue(ProcessStartInfo launch, string name)
    {
        int index = launch.ArgumentList.IndexOf(name);
        return index >= 0 && index + 1 < launch.ArgumentList.Count ? launch.ArgumentList[index + 1] : null;
    }

    // 7. Engine launch args, default fonts, encoding, MIDI SoundFont, and REAL engine CLI execution
    if (!string.IsNullOrWhiteSpace(packagedAppDir))
    {
        foreach (string license in new[] { "AliceHub", "xsystem4", "xsystem35", "libsys4", "SDL", "libsmb2", "libnfs", "libssh2", "mbedtls" })
            Check(File.Exists(Path.Combine(packagedAppDir, "Licenses", license + ".txt")),
                $"Help can read packaged license: {license}");
        Check(File.Exists(Path.Combine(packagedAppDir, "engines", "alicehub_sync_transport.dll")),
            "Packaged Windows distribution includes alicehub_sync_transport.dll");
        Check(File.Exists(Path.Combine(packagedAppDir, "engines", "share", "system3", "licenses", "system3-sdl2")),
            "Help can read the packaged System 1–3 license");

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
        Check(!s4Psi.ArgumentList.Contains("--font-gothic") && !s4Psi.ArgumentList.Contains("--font-mincho"),
            "Default xsystem4 fonts leave the engine's language detection in control");
        Check(s4Psi.Environment.TryGetValue("XSYSTEM4_FONT_GOTHIC_SC", out string? chineseFace) &&
              File.Exists(chineseFace) && s4Psi.Environment["XSYSTEM4_FONT_MINCHO_SC"] == chineseFace,
            "Both xsystem4 simplified Chinese defaults use the same available font");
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
        Check(!s35Psi.ArgumentList.Contains("-ttfont_gothic") && !s35Psi.ArgumentList.Contains("-ttfont_mincho") &&
              File.Exists(s35Psi.Environment["XSYSTEM35_FONT_GOTHIC"]) &&
              File.Exists(s35Psi.Environment["XSYSTEM35_FONT_MINCHO"]) &&
              File.Exists(s35Psi.Environment["XSYSTEM35_FONT_FALLBACK"]),
            "Default xsystem35 fonts allow the engine to promote its Chinese fallback");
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

    string devRoot = Path.Combine(root, "developer");
    Check(!DeveloperConfig.Load(devRoot).HasAnyNonDefaultOption(), "Missing developer settings return defaults");
    Check(DeveloperConfig.ParseExtraArgs(null).Count == 0 && DeveloperConfig.ParseExtraArgs("   ").Count == 0,
        "Empty extra engine arguments return no tokens");
    string cli = """--overlay "C:\Game Files\overlay" 'two words' escaped\ space "" "say \"hi\"" """;
    Check(DeveloperConfig.ParseExtraArgs(cli).SequenceEqual(
        new[] { "--overlay", @"C:\Game Files\overlay", "two words", "escaped space", "", "say \"hi\"" }),
        "Extra arguments preserve Windows paths, quoted tokens, escapes, and empty arguments");
    var dev = new DeveloperConfig
    {
        FullLogEnabled = true, SdlVerboseLog = true, GlesDebugEnabled = true, ResumeTraceEnabled = true,
        Xsystem4EchoMessages = true, TargetFps = 120, ShowPerfHud = true, ForceRgbaFbo = true,
        VsyncOverride = "false", AudioDriverOverride = "WASAPI", Sys35RendererOverride = "direct3d11",
        Sys4SaveFormatOverride = "JSON", ExtraEngineArgs = "--option 'extra value'",
    };
    dev.Save(devRoot);
    dev = DeveloperConfig.Load(devRoot);
    Check(dev.EffectiveEngineLogLevel() == 4 && dev.EffectiveXsystem35DebugLevel() == 4 &&
          dev.TargetFps == 120 && dev.ActiveOverrideTags().Contains("SAVE_FMT=json"),
        "Developer settings persist normalized options and enable debug logging in Full Log mode");
    Check(Enumerable.Range(0, 6).Select(level => new DeveloperConfig { EngineLogLevel = level }.EffectiveXsystem35DebugLevel())
        .SequenceEqual(new[] { 0, 0, 1, 2, 4, 5 }), "System 3.5 debug levels map from the unified engine level");
    dev.EngineLogLevel = 3;
    dev.Save(devRoot);

    string fixtureApp = Path.Combine(devRoot, "app");
    string fixtureEngines = Path.Combine(fixtureApp, "engines");
    Directory.CreateDirectory(fixtureEngines);
    File.WriteAllText(Path.Combine(fixtureEngines, "xsystem4.exe"), "");
    File.WriteAllText(Path.Combine(fixtureEngines, "xsystem35.exe"), "");
    File.WriteAllText(Path.Combine(fixtureEngines, "system3.exe"), "");
    foreach (GameEngine engine in new[] { GameEngine.System4, GameEngine.System35, GameEngine.System3 })
    {
        GameEntry entry = scanned.First(game => game.Engine == engine);
        ProcessStartInfo launch = EngineLauncher.BuildLaunchInfo(entry, new AppSettings(), devRoot, fixtureApp);
        Check(launch.Environment["ALICEHUB_PERF_TELEMETRY_FILE"] == Path.Combine(devRoot, "logs", "perf_telemetry.json"),
            $"{engine} launch directs native frame measurements to the launcher");
        Check(launch.Environment["ALICEHUB_TARGET_FPS"] == "120" && launch.Environment["ALICEHUB_FORCE_VSYNC"] == "off" &&
              launch.Environment["ALICEHUB_FORCE_RGBA_FBO"] == "1" && launch.Environment["ALICEHUB_GLES_DEBUG"] == "1" &&
              launch.Environment["ALICEHUB_ENGINE_LOG_LEVEL"] == "3" && launch.Environment["ALICEHUB_RESUME_TRACE"] == "1" &&
              launch.Environment["SDL_LOGGING"] == "*=verbose" && launch.Environment["SDL_AUDIODRIVER"] == "wasapi",
            $"{engine} launch uses persisted developer environment");
        int extraIndex = launch.ArgumentList.IndexOf("--option");
        Check(extraIndex >= 0 && launch.ArgumentList[extraIndex + 1] == "extra value", $"{engine} launch applies parsed extra args");
        if (engine == GameEngine.System4)
            Check(launch.ArgumentList.Contains("--save-format=json") && !launch.ArgumentList.Contains("--save-format=rsm") &&
                  launch.ArgumentList.Contains("--echo") && extraIndex == launch.ArgumentList.Count - 3 &&
                  launch.Environment["ALICEHUB_SHADER_CACHE"] == "1" &&
                  launch.Environment["ALICEHUB_SHADER_CACHE_DIR"] == PortablePaths.GetShaderCacheDirectory(devRoot),
                "System 4 launch applies save format, echo, shader cache dir, and puts extra arguments before the game target");
        else if (engine == GameEngine.System35)
        {
            int index = launch.ArgumentList.IndexOf("-debuglv");
            Check(index >= 0 && launch.ArgumentList[index + 1] == "2" && launch.Environment["SDL_RENDER_DRIVER"] == "direct3d11",
                "System 3.5 launch applies renderer and mapped debug level");
        }
        else
            Check(extraIndex == launch.ArgumentList.Count - 2 && !launch.ArgumentList.Contains("-debuglv"),
                "System 3 launch appends extra arguments without a System 3.5 debug flag");
    }
    GameEntry system4 = scanned.First(game => game.Engine == GameEngine.System4);
    ProcessStartInfo system4Default = EngineLauncher.BuildLaunchInfo(system4, new(), devRoot, fixtureApp, devConfig: null);
    Check(system4Default.ArgumentList.Contains("--save-format=rsm") &&
          system4Default.Environment["ALICEHUB_SHADER_CACHE"] == "1" &&
          system4Default.Environment["ALICEHUB_SHADER_CACHE_DIR"] == PortablePaths.GetShaderCacheDirectory(devRoot),
        "An explicit null developer config leaves System 4 save format default and shader binary cache enabled");

    DeveloperConfig shaderOff = new() { GlesShaderCacheEnabled = false };
    shaderOff.Save(devRoot);
    DeveloperConfig reloadedShaderOff = DeveloperConfig.Load(devRoot);
    Check(!reloadedShaderOff.GlesShaderCacheEnabled &&
          reloadedShaderOff.HasAnyNonDefaultOption() &&
          reloadedShaderOff.ActiveOverrideTags().Contains("NO_SHADER_CACHE"),
        "Disabling shader binary cache persists and exposes NO_SHADER_CACHE tag");
    ProcessStartInfo shaderOffLaunch = EngineLauncher.BuildLaunchInfo(system4, new(), devRoot, fixtureApp, reloadedShaderOff);
    Check(shaderOffLaunch.Environment["ALICEHUB_SHADER_CACHE"] == "0" &&
          !shaderOffLaunch.Environment.ContainsKey("ALICEHUB_SHADER_CACHE_DIR"),
        "Disabling shader binary cache exports ALICEHUB_SHADER_CACHE=0 without cache dir");
    string shaderCacheDir = PortablePaths.GetShaderCacheDirectory(devRoot);
    Directory.CreateDirectory(shaderCacheDir);
    File.WriteAllBytes(Path.Combine(shaderCacheDir, "0123456789abcdef0123456789abcdef.bin"), new byte[128]);
    File.WriteAllBytes(Path.Combine(shaderCacheDir, "fedcba9876543210fedcba9876543210.bin"), new byte[256]);
    File.WriteAllText(Path.Combine(shaderCacheDir, "driver.sig"), "0123456789abcdef\n");
    File.WriteAllBytes(Path.Combine(shaderCacheDir, "stale.bin.tmp.42"), new byte[16]);
    ShaderCacheStats scStats = DeveloperConfig.GetShaderCacheStats(devRoot);
    Check(scStats.FileCount == 2 && scStats.TotalBytes == 384, "Shader cache stats count .bin entries accurately");
    int scCleared = DeveloperConfig.ClearShaderCache(devRoot);
    Check(scCleared == 2 && DeveloperConfig.GetShaderCacheStats(devRoot).FileCount == 0 &&
          !File.Exists(Path.Combine(shaderCacheDir, "driver.sig")) &&
          !File.Exists(Path.Combine(shaderCacheDir, "stale.bin.tmp.42")),
        "ClearShaderCache deletes shader binaries, driver.sig, and temp files");
    Check(DeveloperConfig.Reset(devRoot).GlesShaderCacheEnabled, "DeveloperConfig.Reset restores shader cache enabled");
    dev.Save(devRoot);

    foreach (string mode in new[] { "full", "tracker-full", "verbose", "off", "failed" })
    {
        string captureRoot = Path.Combine(devRoot, mode);
        new DeveloperConfig { FullLogEnabled = mode is "full" or "tracker-full" or "failed", SdlVerboseLog = mode == "verbose" }.Save(captureRoot);
        string captureLog = Path.Combine(captureRoot, "logs", "engine-latest.log");
        void ConfigureOutputFixture(ProcessStartInfo psi)
        {
            psi.FileName = mode == "failed" ? Path.Combine(captureRoot, "missing.exe") : "cmd.exe";
            psi.ArgumentList.Clear();
            psi.Arguments = "/d /c echo game-out & echo game-err 1>&2";
            psi.CreateNoWindow = true;
        }

        if (mode is "full" or "failed")
        {
            try
            {
                EngineLauncher.LaunchGame(system4, new(), captureRoot, fixtureApp, ConfigureOutputFixture);
                Check(mode != "failed", "An engine start failure is propagated");
            }
            catch (System.ComponentModel.Win32Exception) when (mode == "failed")
            {
                Check(!File.Exists(captureLog), "A failed engine start does not create a capture log");
            }
        }
        else
        {
            bool redirected = false;
            var captureTracker = new RunningGameTracker(processStarter: psi =>
            {
                redirected = psi.RedirectStandardOutput || psi.RedirectStandardError;
                ConfigureOutputFixture(psi);
                return Process.Start(psi)!;
            });
            captureTracker.LaunchOrFocus(system4, new(), captureRoot, fixtureApp);
            Check(redirected == (mode != "off"), $"LaunchOrFocus applies output capture in {mode} mode");
            for (int i = 0; i < 100 && captureTracker.GetState().IsRunning; i++)
                await Task.Delay(20);
        }
        if (mode is "full" or "tracker-full" or "verbose")
        {
            string log = "";
            for (int i = 0; i < 100; i++)
            {
                if (File.Exists(captureLog))
                    log = File.ReadAllText(captureLog);
                if (log.Contains("[stdout] game-out") && log.Contains("[stderr] game-err"))
                    break;
                await Task.Delay(20);
            }
            Check(log.Contains("[stdout] game-out") && log.Contains("[stderr] game-err"),
                $"Normal engine launch captures both streams in {mode} mode, including output just before exit");
        }
        else
            Check(!File.Exists(captureLog), $"No engine output log is created in {mode} mode");
    }

    var logger = new DeveloperLogger(devRoot);
    Check(logger.GetSummary() == new LogSummary(0, 0, null) && logger.ReadRecentLogs() == "", "Log summary and viewer handle no logs");
    logger.Log("DEBUG", "DeveloperTest", new string('a', 2 * 1024 * 1024));
    logger.Log("INFO", "DeveloperTest", "After rotation");
    Parallel.For(0, 12, i => logger.AppendEngineOutput("stdout", $"输出 {i:D2}"));
    var testError = new InvalidOperationException("diagnostic test error");
    logger.LogCrash("DeveloperTest", testError);
    LogSummary devLogSummary = logger.GetSummary();
    string logDir = PortablePaths.GetLogsDirectory(devRoot);
    string telemetryPath = Path.Combine(logDir, "perf_telemetry.json");
    ProcessPerfSnapshot[] activeEngine = [new(123, "xsystem35", 1, 1, TimeSpan.FromMinutes(2))];
    LiveEngineTelemetry? ReadTelemetry() => PerformanceBenchmark.ReadLiveTelemetry(devRoot, activeProcesses: activeEngine);
    Check(ReadTelemetry() is null, "Missing telemetry is not reported as live");
    string TelemetryJson(DateTimeOffset updated) => $$"""
        {"engine":"xsystem35","pid":123,"renderer":"direct3d11","fps":50,"avg_frame_ms":20,
        "one_percent_low_fps":40,"p95_frame_ms":25,"max_frame_ms":25,"total_frames":3,
        "updated_at_ms":{{updated.ToUnixTimeMilliseconds()}},"recent_frame_times_ms":[15,25]}
        """;
    File.WriteAllText(telemetryPath, TelemetryJson(DateTimeOffset.UtcNow));
    Check(ReadTelemetry() is { Pid: 123, Fps: 50, Renderer: "direct3d11" } sample &&
          sample.RecentFrameTimesMs.SequenceEqual(new double[] { 15, 25 }), "Reads fresh native rolling frame measurements");
    Check(PerformanceBenchmark.ReadLiveTelemetry(devRoot, activeProcesses: []) is null,
        "A just-exited process's fresh telemetry is not reported as live");
    Check(PerformanceBenchmark.ReadLiveTelemetry(devRoot, activeProcesses: [activeEngine[0] with { Pid = 124 }]) is null,
        "Switching to another game does not show the previous process's fresh telemetry");
    File.WriteAllText(telemetryPath, TelemetryJson(DateTimeOffset.UtcNow.AddSeconds(-1)));
    Check(PerformanceBenchmark.ReadLiveTelemetry(devRoot, activeProcesses: [activeEngine[0] with { Uptime = TimeSpan.Zero }]) is null,
        "A reused process ID cannot report telemetry written before it started");
    File.WriteAllText(telemetryPath, TelemetryJson(DateTimeOffset.UtcNow.AddMinutes(-1)));
    Check(ReadTelemetry() is null, "Ignores stale telemetry");
    File.WriteAllText(telemetryPath, "{broken");
    Check(ReadTelemetry() is null, "Ignores corrupt telemetry");
    Check(devLogSummary.FileCount == 4 && devLogSummary.TotalBytes > 2 * 1024 * 1024 &&
          devLogSummary.LatestCrashFile is not null && File.Exists(Path.Combine(logDir, "alicehub.prev.log")),
        "Developer logger rotates, records crashes, and summarizes its files");
    Check(Enumerable.Range(0, 12).All(i => File.ReadAllText(Path.Combine(logDir, "engine-latest.log")).Contains($"输出 {i:D2}")) &&
          Encoding.UTF8.GetByteCount(logger.ReadRecentLogs(512)) <= 512 && logger.ReadRecentLogs().Contains("diagnostic test error"),
        "Developer logger accepts concurrent output and reads a byte-bounded UTF-8 tail");

    var devSettings = new AppSettings { Language = "zh" };
    string environment = DiagnosticBundle.BuildEnvironmentSnapshot(devRoot, devSettings, dev, fixtureApp, "test-commit");
    Check(environment.Contains("xsystem4.exe: present") && environment.Contains("Build commit: test-commit") &&
          environment.Contains("Game count: 0") && environment.Contains("SAVE_FMT=json"),
        "Environment records engine paths, build commit, library count, and overrides");
    Check(DiagnosticBundle.FormatErrorReport("DeveloperTest", testError, devRoot, devSettings, dev).Contains("diagnostic test error"),
        "Error report includes exception details");
    FrameStats frameStats = PerformanceBenchmark.ComputeFrameStats([10, 20, 30, 40, double.NaN, 0], 60);
    Check(frameStats.SampleCount == 4 && frameStats.AvgFps == 40 && frameStats.OnePercentLowFps == 25 &&
          frameStats.P95FrameMs == 40 && frameStats.P99FrameMs == 40 && frameStats.DroppedFrames == 3,
        "Frame statistics ignore invalid samples and calculate percentiles, 1% low, and frames over budget");
    Check(PerformanceBenchmark.ComputeFrameStats([]).SampleCount == 0 && PerformanceBenchmark.LoadLatest(devRoot) is null,
        "Frame statistics and persisted benchmark handle empty inputs");
    using (var cancellation = new CancellationTokenSource())
    {
        cancellation.Cancel();
        try
        {
            await PerformanceBenchmark.RunBenchmarkAsync(BenchmarkPreset.Quick480p, 60, ct: cancellation.Token);
            Check(false, "Benchmark should honor cancellation");
        }
        catch (OperationCanceledException) { }
    }
    BenchmarkResult benchmark = await PerformanceBenchmark.RunBenchmarkAsync(BenchmarkPreset.Quick480p, 60,
        null, default, baseDir: Path.Combine(devRoot, "empty"));
    Check(benchmark.Score > 0 && benchmark.DurationMs > 0 && benchmark.Stats.SampleCount == 90 &&
          benchmark.FrameTimesMs.Count == 90 && benchmark.Backend == "Software Fallback (xsystem4.exe not found)",
          "Missing xsystem4 uses the explicitly labeled software fallback");
    string nativeJson = $$"""
        {"engine":"xsystem4","backend":"native-opengl","renderer":"Test renderer","preset":"quick",
        "width":854,"height":480,"frames":90,"duration_ms":1800,"frame_times_ms":[{{string.Join(",", Enumerable.Repeat(20, 90))}}]}
        """;
    var nativeResult = PerformanceBenchmark.ParseNativeBenchmarkOutput(nativeJson, BenchmarkPreset.Quick480p, 60);
    Check(nativeResult is { Backend: "native-opengl", RendererName: "Test renderer", Stats.AvgFps: 50 } &&
          nativeResult.FrameTimesMs.Count == 90, "Native benchmark parser reports the renderer and measured timings");
    try
    {
        PerformanceBenchmark.ParseNativeBenchmarkOutput(nativeJson.Replace("\"frames\":90", "\"frames\":89"), BenchmarkPreset.Quick480p, 60);
        Check(false, "Native benchmark parser should reject a partial result");
    }
    catch (InvalidDataException) { }
    try
    {
        await PerformanceBenchmark.RunBenchmarkAsync(BenchmarkPreset.Quick480p, 60, null, default, fixtureApp, devRoot);
        Check(false, "An existing invalid xsystem4 executable must not silently become a CPU benchmark");
    }
    catch (System.ComponentModel.Win32Exception) { }
    if (Environment.GetEnvironmentVariable("ALICEHUB_TEST_UNSUPPORTED_OPENGL_APP_DIR") is { Length: > 0 } unsupportedGlAppDir)
    {
        try
        {
            await PerformanceBenchmark.RunBenchmarkAsync(BenchmarkPreset.Quick480p, 60, null, default, unsupportedGlAppDir, devRoot);
            Check(false, "Unsupported OpenGL must not report successful native or fallback timings");
        }
        catch (InvalidOperationException ex)
        {
            Check(ex.Message.Contains("exit code 1", StringComparison.Ordinal) &&
                  ex.Message.Contains("GDI Generic", StringComparison.Ordinal) &&
                  ex.Message.Contains("OpenGL version: 1.1", StringComparison.Ordinal) &&
                  ex.Message.Contains("opengl32.dll (llvmpipe)", StringComparison.Ordinal),
                "The benchmark preserves the actionable GDI Generic OpenGL error");
        }
    }
    if (!string.IsNullOrEmpty(Environment.GetEnvironmentVariable("ALICEHUB_TEST_NATIVE_RENDER")))
    {
        var measured = await PerformanceBenchmark.RunBenchmarkAsync(BenchmarkPreset.Quick480p, 60, null, default,
            packagedAppDir, devRoot, new DeveloperConfig { VsyncOverride = "off", ForceRgbaFbo = true });
        Check(measured.Backend == "native-opengl" && measured.RendererName?.Length > 0 &&
              measured.Stats.SampleCount == 90 && measured.Stats.AvgFrameMs > 0,
            "Packaged xsystem4 measures 90 actual OpenGL render-and-swap frames");
        Console.WriteLine($"NATIVE BENCHMARK: {measured.Backend} • {measured.RendererName} • {measured.Stats.SampleCount} frames • {measured.Stats.AvgFrameMs:F2} ms avg");
    }
    PerformanceBenchmark.SaveLatest(devRoot, benchmark);
    Check(PerformanceBenchmark.LoadLatest(devRoot)?.FrameTimesMs.SequenceEqual(benchmark.FrameTimesMs) == true,
        "Latest benchmark result persists and reloads all frame samples");
    string bundle = Path.Combine(logDir, "diagnostic.zip");
    string[] excluded = ["slot.asd", "slot.sav", "slot.rsm", "slot.gsave", "slot.dat", "old.zip",
        "webdav_credentials.json", "api-token.log", "key.pem", "other.log"];
    foreach (string name in excluded)
        File.WriteAllText(Path.Combine(logDir, name), "must-not-export");
    logger.Log("INFO", "DeveloperTest", "ordinary line\nAuthorization: Basic fixture-auth\nBearer fixture-bearer\n" +
        "password=\"fixture password with spaces\"; api_key=fixture-key; sk-fixture-api");
    dev.ExtraEngineArgs = "--header X-Foo:fixture-cli-secret";
    devSettings.Language = "password=fixture-setting";
    DiagnosticBundle.ExportBundleZip(devRoot, bundle, devSettings, dev, baseDir: fixtureApp, gitCommit: "test-commit");
    using (ZipArchive zip = ZipFile.OpenRead(bundle))
    {
        Check(new[] { "environment.txt", "settings.json", "developer_settings.json", "benchmark_latest.json",
                       "logs/alicehub.log", "logs/alicehub.prev.log", "logs/engine-latest.log" }
            .All(name => zip.GetEntry(name) is not null) && zip.GetEntry($"logs/{devLogSummary.LatestCrashFile}") is not null &&
            zip.GetEntry("logs/diagnostic.zip") is null, "Diagnostic ZIP includes environment, settings, benchmark and logs, not itself");
        Check(excluded.All(name => zip.GetEntry($"logs/{name}") is null), "Diagnostic ZIP never copies saves, credential files or unrelated logs");
        string ReadEntry(string name)
        {
            using var reader = new StreamReader(zip.GetEntry(name)!.Open());
            return reader.ReadToEnd();
        }
        string cleanLog = ReadEntry("logs/alicehub.log");
        Check(cleanLog.Contains("ordinary line") && cleanLog.Contains("[REDACTED]") &&
              !cleanLog.Contains("fixture-") && !cleanLog.Contains("fixture password"),
            "Export redacts credentials in log headers, bearer values, passwords and API keys");
        Check(!ReadEntry("settings.json").Contains("fixture-setting") &&
              !ReadEntry("developer_settings.json").Contains("fixture-cli-secret"),
            "Export redacts settings values and omits arbitrary extra engine args");
    }
    foreach (string name in excluded)
        File.Delete(Path.Combine(logDir, name));
    logger.ClearLogs();
    Check(logger.GetSummary().FileCount == 0 && File.Exists(bundle), "Clearing logs preserves the exported archive");
    DeveloperConfig resetDevConfig = DeveloperConfig.Reset(devRoot);
    Check(!resetDevConfig.HasAnyNonDefaultOption() && DeveloperConfig.Load(devRoot).TargetFps == 120, "Reset retains only the target FPS");
    File.WriteAllText(PortablePaths.GetDeveloperSettingsPath(devRoot), "malformed");
    Check(DeveloperConfig.Load(devRoot).TargetFps == 60, "Corrupt settings load safely");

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
    await TestAppUpdaterAsync();

    // 9. Compatibility regressions (online URL escaping & reinstall save preservation,
    //    duplicate/case-alias save rollback, root-save overwrite protection, System 3 root saves,
    //    wrapped games after launch, translated System 4 directory launch, SaveFolder INI, legacy Hub saves)

    // 9a. Online manifest URL uses /files/ prefix and escapes reserved key characters
    const string escapedManifestJson = """
    {
      "baseName": "OnlineReinstallGame",
      "files": [
        { "path": "AliceStart.ini", "key": "sub dir/AliceStart #1.ini", "size": 26, "sha256": "" },
        { "path": "game.ain", "key": "game.ain", "size": 4, "sha256": "" }
      ]
    }
    """;
    OnlineManifest escapedManifest = BinaryInstaller.ParseManifestJson(escapedManifestJson, "rance10");
    Check(escapedManifest.Files[0].DownloadUrl == "https://alicehub.000.moe/rance10/files/sub%20dir/AliceStart%20%231.ini",
        $"Online manifest payload URL includes /files/ and escapes key (got '{escapedManifest.Files[0].DownloadUrl}')");

    // 9b. Online reinstall preserves local saves (subdirectory SaveData)
    string reinstallRoot = Path.Combine(root, "reinstall_test");
    byte[] iniV1 = Encoding.UTF8.GetBytes("GameName = \"Online V1\"\n");
    byte[] iniV2 = Encoding.UTF8.GetBytes("GameName = \"Online V2\"\n");
    byte[] ainBytes = [0x41, 0x49, 0x4E, 0x34];
    string reinstallManifestV1 = $$"""
    {
      "baseName": "OnlineReinstallGame",
      "files": [
        { "path": "AliceStart.ini", "key": "AliceStart.ini", "size": {{iniV1.Length}}, "sha256": "" },
        { "path": "game.ain", "key": "game.ain", "size": {{ainBytes.Length}}, "sha256": "" }
      ]
    }
    """;
    OnlineManifest rm1 = BinaryInstaller.ParseManifestJson(reinstallManifestV1, "demo");
    GameEntry installedV1 = await BinaryInstaller.InstallFromManifestAsync(reinstallRoot, rm1, (f, _) =>
        Task.FromResult<Stream>(new MemoryStream(f.RelativePath == "AliceStart.ini" ? iniV1 : ainBytes)));
    string localSaveDir = installedV1.SaveDirectory!;
    Directory.CreateDirectory(localSaveDir);
    byte[] localProgress = [0xDE, 0xAD, 0xBE, 0xEF, 0x01, 0x02];
    string localSaveFile = Path.Combine(localSaveDir, "slot01.asd");
    await File.WriteAllBytesAsync(localSaveFile, localProgress);

    string reinstallManifestV2 = $$"""
    {
      "baseName": "OnlineReinstallGame",
      "files": [
        { "path": "AliceStart.ini", "key": "AliceStart.ini", "size": {{iniV2.Length}}, "sha256": "" },
        { "path": "game.ain", "key": "game.ain", "size": {{ainBytes.Length}}, "sha256": "" }
      ]
    }
    """;
    OnlineManifest rm2 = BinaryInstaller.ParseManifestJson(reinstallManifestV2, "demo");
    GameEntry installedV2 = await BinaryInstaller.InstallFromManifestAsync(reinstallRoot, rm2, (f, _) =>
        Task.FromResult<Stream>(new MemoryStream(f.RelativePath == "AliceStart.ini" ? iniV2 : ainBytes)));
    Check(installedV2.Title == "Online V2", $"Online reinstall updated game files (title '{installedV2.Title}')");
    string preservedSavePath = Path.Combine(installedV2.SaveDirectory!, "slot01.asd");
    Check(File.Exists(preservedSavePath) && (await File.ReadAllBytesAsync(preservedSavePath)).SequenceEqual(localProgress),
        "Online reinstall preserved existing local saves byte-for-byte");

    // 9b-linked. Store reinstall replacing a linked game (NTFS junction) carries over progress from linked-saves/
    string linkedReinstallRoot = Path.Combine(root, "online_reinstall_linked");
    string linkedExternalSrc = Path.Combine(root, "external_linked_reinstall", "LinkedStoreGame");
    Directory.CreateDirectory(Path.Combine(linkedExternalSrc, "SaveData"));
    await File.WriteAllBytesAsync(Path.Combine(linkedExternalSrc, "AliceStart.ini"), iniV1);
    await File.WriteAllBytesAsync(Path.Combine(linkedExternalSrc, "game.ain"), ainBytes);
    byte[] staleExternalSave = [0x10, 0x20, 0x30];
    await File.WriteAllBytesAsync(Path.Combine(linkedExternalSrc, "SaveData", "slot01.asd"), staleExternalSave);
    GameEntry linkedBeforeReinstall = await GameImporter.ImportFolderAsync(linkedReinstallRoot, linkedExternalSrc, linkWithJunction: true);
    string linkedActiveSaveDir = GameLibrary.ResolveSaveDirectory(linkedBeforeReinstall.FolderPath, GameEngine.System4, linkedReinstallRoot);
    Directory.CreateDirectory(linkedActiveSaveDir);
    byte[] linkedProgress = [0xCA, 0xFE, 0xBA, 0xBE, 0x09, 0x08];
    await File.WriteAllBytesAsync(Path.Combine(linkedActiveSaveDir, "slot01.asd"), linkedProgress);
    string linkedManifest = $$"""
    {
      "baseName": "LinkedStoreGame",
      "files": [
        { "path": "AliceStart.ini", "key": "AliceStart.ini", "size": {{iniV2.Length}}, "sha256": "" },
        { "path": "game.ain", "key": "game.ain", "size": {{ainBytes.Length}}, "sha256": "" }
      ]
    }
    """;
    OnlineManifest linkedRm = BinaryInstaller.ParseManifestJson(linkedManifest, "linked_demo");
    var linkedSaves = new SaveManagementService(linkedReinstallRoot);
    var oldTarget = linkedSaves.ListTargets(linkedBeforeReinstall).Single(target => target.IsSelected);
    var oldBackup = await linkedSaves.CreateBackupAsync(oldTarget.Id, CancellationToken.None);
    GameEntry replacedFromLink = await BinaryInstaller.InstallFromManifestAsync(linkedReinstallRoot, linkedRm, (f, _) =>
        Task.FromResult<Stream>(new MemoryStream(f.RelativePath == "AliceStart.ini" ? iniV2 : ainBytes)),
        linkedReinstallConsent: LinkedReinstall.Inspect(linkedBeforeReinstall.FolderPath)!.Consent);
    string replacedSavePath = Path.Combine(replacedFromLink.SaveDirectory!, "slot01.asd");
    Check(!GameLibrary.IsReparsePoint(replacedFromLink.FolderPath) &&
          File.Exists(replacedSavePath) &&
          (await File.ReadAllBytesAsync(replacedSavePath)).SequenceEqual(linkedProgress),
        "Store reinstall replacing a linked game carries over active linked-saves progress over stale external saves");
    Check(Directory.Exists(linkedExternalSrc) &&
          (await File.ReadAllBytesAsync(Path.Combine(linkedExternalSrc, "SaveData", "slot01.asd"))).SequenceEqual(staleExternalSave) &&
          (await File.ReadAllBytesAsync(Path.Combine(linkedExternalSrc, "AliceStart.ini"))).SequenceEqual(iniV1),
        "Store reinstall replacing a live linked game leaves the external target folder and original files untouched");
    var scannedCopy = GameLibrary.ScanGames(linkedReinstallRoot).Single();
    var newTarget = linkedSaves.ListTargets(scannedCopy).Single(target => target.IsSelected);
    Check(File.ReadAllBytes(Path.Combine(linkedActiveSaveDir, "slot01.asd")).SequenceEqual(linkedProgress) &&
          linkedSaves.ListBackups(newTarget.Id).Any(backup => backup.Id.Name == oldBackup.Id.Name),
        "Reopening the library copy still exposes linked save history and retains the original linked saves");

    // 9b-broken-link. Store reinstall replacing a broken NTFS junction still carries over linked-saves progress
    string brokenLinkRoot = Path.Combine(root, "online_reinstall_broken_link");
    string brokenExternalSrc = Path.Combine(root, "external_broken_reinstall", "BrokenLinkedGame");
    Directory.CreateDirectory(brokenExternalSrc);
    await File.WriteAllBytesAsync(Path.Combine(brokenExternalSrc, "AliceStart.ini"), iniV1);
    await File.WriteAllBytesAsync(Path.Combine(brokenExternalSrc, "game.ain"), ainBytes);
    GameEntry brokenLinkedBefore = await GameImporter.ImportFolderAsync(brokenLinkRoot, brokenExternalSrc, linkWithJunction: true);
    string brokenActiveSaveDir = GameLibrary.ResolveSaveDirectory(brokenLinkedBefore.FolderPath, GameEngine.System4, brokenLinkRoot);
    Directory.CreateDirectory(brokenActiveSaveDir);
    byte[] brokenLinkedProgress = [0xAA, 0xBB, 0xCC, 0xDD, 0x42];
    await File.WriteAllBytesAsync(Path.Combine(brokenActiveSaveDir, "slot02.asd"), brokenLinkedProgress);
    Directory.Delete(brokenExternalSrc, recursive: true);
    string brokenManifest = $$"""
    {
      "baseName": "BrokenLinkedGame",
      "files": [
        { "path": "AliceStart.ini", "key": "AliceStart.ini", "size": {{iniV2.Length}}, "sha256": "" },
        { "path": "game.ain", "key": "game.ain", "size": {{ainBytes.Length}}, "sha256": "" }
      ]
    }
    """;
    OnlineManifest brokenRm = BinaryInstaller.ParseManifestJson(brokenManifest, "broken_demo");
    GameEntry replacedFromBrokenLink = await BinaryInstaller.InstallFromManifestAsync(brokenLinkRoot, brokenRm, (f, _) =>
        Task.FromResult<Stream>(new MemoryStream(f.RelativePath == "AliceStart.ini" ? iniV2 : ainBytes)),
        linkedReinstallConsent: LinkedReinstall.Inspect(brokenLinkedBefore.FolderPath)!.Consent);
    string replacedBrokenSavePath = Path.Combine(replacedFromBrokenLink.SaveDirectory!, "slot02.asd");
    Check(!GameLibrary.IsReparsePoint(replacedFromBrokenLink.FolderPath) &&
          File.Exists(replacedBrokenSavePath) &&
          (await File.ReadAllBytesAsync(replacedBrokenSavePath)).SequenceEqual(brokenLinkedProgress),
        "Store reinstall replacing a broken NTFS junction succeeds and preserves linked-saves progress");

    // 9c. Duplicate & case-only alias entries in save ZIP are rejected without touching existing save
    string dupSaveZip = Path.Combine(root, "dup_same_name.zip");
    using (var zfs = new FileStream(dupSaveZip, FileMode.CreateNew, FileAccess.Write))
    using (var zip = new ZipArchive(zfs, ZipArchiveMode.Create))
    {
        var d1 = zip.CreateEntry("slot01.asd");
        await using (var s = d1.Open()) await s.WriteAsync(new byte[] { 0x11, 0x11 });
        var d2 = zip.CreateEntry("slot01.asd");
        await using (var s = d2.Open()) await s.WriteAsync(new byte[] { 0x22, 0x22 });
    }
    bool dupRejected = false;
    try { SaveManager.RestoreGameSaves(installedV2, dupSaveZip); } catch { dupRejected = true; }
    Check(dupRejected, "Save restore rejects duplicate same-name archive entries");
    Check((await File.ReadAllBytesAsync(preservedSavePath)).SequenceEqual(localProgress),
        "Duplicate same-name restore failure leaves existing save byte-for-byte intact");

    string caseAliasZip = Path.Combine(root, "dup_case_alias.zip");
    using (var zfs = new FileStream(caseAliasZip, FileMode.CreateNew, FileAccess.Write))
    using (var zip = new ZipArchive(zfs, ZipArchiveMode.Create))
    {
        var c1 = zip.CreateEntry("Slot01.asd");
        await using (var s = c1.Open()) await s.WriteAsync(new byte[] { 0x33, 0x33 });
        var c2 = zip.CreateEntry("slot01.asd");
        await using (var s = c2.Open()) await s.WriteAsync(new byte[] { 0x44, 0x44 });
    }
    bool caseRejected = false;
    try { SaveManager.RestoreGameSaves(installedV2, caseAliasZip); } catch { caseRejected = true; }
    Check(caseRejected, "Save restore rejects case-only alias archive entries");
    Check((await File.ReadAllBytesAsync(preservedSavePath)).SequenceEqual(localProgress),
        "Case-alias restore failure leaves existing save byte-for-byte intact");

    // 9d. System 3 root saves (ASLEEP_A.DAT / PSLEEP.DAT) detected, backed up, restored, and game files protected
    string s3RootGame = Path.Combine(root, "s3_root_saves", "games", "Patton");
    Directory.CreateDirectory(s3RootGame);
    byte[] adiskBytes = new byte[1024];
    adiskBytes[0] = 1; adiskBytes[1] = 0; adiskBytes[2] = 2; adiskBytes[3] = 0;
    await File.WriteAllBytesAsync(Path.Combine(s3RootGame, "ADISK.DAT"), adiskBytes);
    byte[] asleepBytes = [0x50, 0x41, 0x54, 0x31, 0x01];
    byte[] psleepBytes = [0x50, 0x41, 0x54, 0x32, 0x02];
    await File.WriteAllBytesAsync(Path.Combine(s3RootGame, "ASLEEP_A.DAT"), asleepBytes);
    await File.WriteAllBytesAsync(Path.Combine(s3RootGame, "PSLEEP.DAT"), psleepBytes);

    string s3ResolvedSave = GameLibrary.ResolveSaveDirectory(s3RootGame, GameEngine.System3);
    Check(string.Equals(Path.GetFullPath(s3ResolvedSave), Path.GetFullPath(s3RootGame), StringComparison.OrdinalIgnoreCase),
        $"System 3 root saves resolve to game root (got '{s3ResolvedSave}')");
    var s3RootEntry = new GameEntry
    {
        Id = "Patton",
        Title = "Patton",
        FolderPath = s3RootGame,
        Engine = GameEngine.System3,
        SaveDirectory = s3ResolvedSave,
    };
    string s3BackupZip = SaveManager.BackupGameSaves(Path.Combine(root, "s3_root_saves"), s3RootEntry);
    using (var zfs = new FileStream(s3BackupZip, FileMode.Open, FileAccess.Read))
    using (var zip = new ZipArchive(zfs, ZipArchiveMode.Read))
    {
        var names = zip.Entries.Select(e => e.FullName).ToHashSet(StringComparer.OrdinalIgnoreCase);
        Check(names.Contains("ASLEEP_A.DAT") && names.Contains("PSLEEP.DAT") && !names.Contains("ADISK.DAT"),
            "System 3 root backup includes ASLEEP_A.DAT & PSLEEP.DAT and excludes ADISK.DAT");
    }
    string overwriteGameZip = Path.Combine(root, "overwrite_game_file.zip");
    using (var zfs = new FileStream(overwriteGameZip, FileMode.CreateNew, FileAccess.Write))
    using (var zip = new ZipArchive(zfs, ZipArchiveMode.Create))
    {
        var bad = zip.CreateEntry("ADISK.DAT");
        await using (var s = bad.Open()) await s.WriteAsync(new byte[] { 0xFF, 0xFF });
    }
    bool gameFileProtected = false;
    try { SaveManager.RestoreGameSaves(s3RootEntry, overwriteGameZip); } catch { gameFileProtected = true; }
    Check(gameFileProtected, "Root-save restore refuses to overwrite game file ADISK.DAT");
    Check((await File.ReadAllBytesAsync(Path.Combine(s3RootGame, "ADISK.DAT"))).SequenceEqual(adiskBytes),
        "ADISK.DAT remains intact after rejected root-save restore");

    // 9e. Wrapped game stays discoverable & launchable even after sibling SaveData exists
    string wrappedRoot = Path.Combine(root, "wrapped_test");
    string wrappedBundle = Path.Combine(wrappedRoot, "games", "WrappedBundle");
    string wrappedInner = Path.Combine(wrappedBundle, "Release");
    Directory.CreateDirectory(wrappedInner);
    await File.WriteAllTextAsync(Path.Combine(wrappedInner, "AliceStart.ini"), "GameName = \"WrappedGame\"\n");
    Directory.CreateDirectory(Path.Combine(wrappedBundle, "SaveData")); // sibling created on launch
    Check(GameLibrary.DetectEngine(wrappedBundle) == GameEngine.System4,
        "Wrapped game stays detected even with sibling SaveData folder");
    Check(GameLibrary.ValidateEngineTarget(GameEngine.System4, wrappedBundle, out string wrappedTarget) &&
          string.Equals(Path.GetFullPath(wrappedTarget), Path.GetFullPath(wrappedInner), StringComparison.OrdinalIgnoreCase),
        "Wrapped game validates to inner game directory");
    Check(GameLibrary.ScanGames(wrappedRoot).Any(g => g.Id == "WrappedBundle" && g.Title == "WrappedGame"),
        "ScanGames still lists wrapped game after SaveData sibling exists");

    // 9f. Translated System 4 launchers pass directory (so xsystem4 config_init_with_dir picks Chinese launcher)
    string chsDualDir = Path.Combine(root, "chs_dual");
    Directory.CreateDirectory(chsDualDir);
    await File.WriteAllTextAsync(Path.Combine(chsDualDir, "AliceStart.ini"), "GameName = \"JPOrig\"\n");
    await File.WriteAllTextAsync(Path.Combine(chsDualDir, "AliceStart.CHS"), "GameName = \"OyakorankanCN\"\nSaveFolder = \"SaveDataCN\"\n");
    await File.WriteAllBytesAsync(Path.Combine(chsDualDir, "CHS.TBL"), [0x01, 0x02]);
    Check(GameLibrary.ValidateEngineTarget(GameEngine.System4, chsDualDir, out string chsTarget) &&
          string.Equals(Path.GetFullPath(chsTarget), Path.GetFullPath(chsDualDir), StringComparison.OrdinalIgnoreCase),
        "Dual-launcher AliceStart.CHS + CHS.TBL passes game directory to xsystem4");
    Check(GameLibrary.ReadGameTitle(chsDualDir) == "OyakorankanCN",
        "SelectSystem4Ini prefers AliceStart.CHS when CHS.TBL is present");
    string chsSaveDir = GameLibrary.ResolveSaveDirectory(chsDualDir, GameEngine.System4);
    Check(chsSaveDir.EndsWith("SaveDataCN", StringComparison.OrdinalIgnoreCase),
        $"Configured SaveFolder='SaveDataCN' is respected (got '{chsSaveDir}')");

    string haruDualDir = Path.Combine(root, "haru_dual");
    Directory.CreateDirectory(haruDualDir);
    await File.WriteAllTextAsync(Path.Combine(haruDualDir, "AliceStart.ini"), "GameName = \"HaruJP\"\n");
    await File.WriteAllTextAsync(Path.Combine(haruDualDir, "AliceStart2.ini"), "GameName = \"HaruCN\"\n");
    await File.WriteAllBytesAsync(Path.Combine(haruDualDir, "haru_c.ain"), [0x41, 0x49, 0x4E]);
    Check(GameLibrary.ValidateEngineTarget(GameEngine.System4, haruDualDir, out string haruTarget) &&
          string.Equals(Path.GetFullPath(haruTarget), Path.GetFullPath(haruDualDir), StringComparison.OrdinalIgnoreCase),
        "Dual-launcher AliceStart2.ini + haru_c.ain passes game directory to xsystem4");
    Check(GameLibrary.ReadGameTitle(haruDualDir) == "HaruCN",
        "SelectSystem4Ini prefers AliceStart2.ini when haru_c.ain is present");

    string standaloneAinDir = Path.Combine(root, "standalone_ain");
    Directory.CreateDirectory(standaloneAinDir);
    await File.WriteAllBytesAsync(Path.Combine(standaloneAinDir, "only.ain"), [0x41, 0x49, 0x4E]);
    Check(GameLibrary.ValidateEngineTarget(GameEngine.System4, standaloneAinDir, out string ainTarget) &&
          ainTarget.EndsWith("only.ain", StringComparison.OrdinalIgnoreCase),
        "Standalone .ain without INI still passes explicit .ain file target");

    // 9g. Legacy C Hub save tree (<dataRoot>/<engine>/saves/<key>) respected by ScanGames
    string legacyHubRoot = Path.Combine(root, "legacy_hub");
    string legacyS3Game = Path.Combine(legacyHubRoot, "system3", "games", "Ningyo");
    string legacyS3Save = Path.Combine(legacyHubRoot, "system3", "saves", "Ningyo");
    Directory.CreateDirectory(legacyS3Game);
    Directory.CreateDirectory(legacyS3Save);
    await File.WriteAllBytesAsync(Path.Combine(legacyS3Game, "ADISK.DAT"), adiskBytes);
    await File.WriteAllBytesAsync(Path.Combine(legacyS3Save, "ASLEEP_A.DAT"), asleepBytes);

    string legacyDsrGame = Path.Combine(legacyHubRoot, "xsystem4", "games", "RanceDSR");
    Directory.CreateDirectory(legacyDsrGame);
    await File.WriteAllTextAsync(Path.Combine(legacyDsrGame, "AliceStart.ini"), "GameName = \"RanceDSR\"\nSaveFolder = \"SaveDataDSR\"\n");

    var legacyScanned = GameLibrary.ScanGames(legacyHubRoot);
    var legacyNingyo = legacyScanned.FirstOrDefault(g => g.Id == "Ningyo");
    var legacyDsr = legacyScanned.FirstOrDefault(g => g.Id == "RanceDSR");
    Check(legacyNingyo is not null &&
          string.Equals(Path.GetFullPath(legacyNingyo.SaveDirectory!), Path.GetFullPath(legacyS3Save), StringComparison.OrdinalIgnoreCase),
        $"Legacy Hub System 3 game resolves saves to system3/saves/Ningyo (got '{legacyNingyo?.SaveDirectory}')");
    string expectedDsrSave = Path.GetFullPath(Path.Combine(legacyHubRoot, "xsystem4", "saves", "RanceDSR__SaveDataDSR"));
    Check(legacyDsr is not null &&
          string.Equals(Path.GetFullPath(legacyDsr.SaveDirectory!), expectedDsrSave, StringComparison.OrdinalIgnoreCase),
        $"Legacy Hub System 4 DSR game resolves saves to xsystem4/saves/RanceDSR__SaveDataDSR (got '{legacyDsr?.SaveDirectory}')");

    // 9h. Inline INI comments stripped for SaveFolder (quoted & unquoted)
    string commentIniDir = Path.Combine(root, "comment_ini");
    Directory.CreateDirectory(commentIniDir);
    await File.WriteAllTextAsync(Path.Combine(commentIniDir, "AliceStart.ini"), "GameName = \"CommentTest\" ; inline\nSaveFolder = SaveDataCN ; translated saves\n");
    Check(GameLibrary.ReadSystem4SaveFolder(commentIniDir) == "SaveDataCN",
        $"Unquoted SaveFolder with semicolon comment strips comment (got '{GameLibrary.ReadSystem4SaveFolder(commentIniDir)}')");
    await File.WriteAllTextAsync(Path.Combine(commentIniDir, "AliceStart.ini"), "GameName = \"CommentTest\"\nSaveFolder = \"SaveDataCN\" ; quoted comment\n");
    Check(GameLibrary.ReadSystem4SaveFolder(commentIniDir) == "SaveDataCN",
        $"Quoted SaveFolder with trailing comment strips comment (got '{GameLibrary.ReadSystem4SaveFolder(commentIniDir)}')");

    // 9i. Separate primary & legacy installations with same name do NOT share saves
    string dualInstallRoot = Path.Combine(root, "dual_install_saves");
    string legacyPattonDir = Path.Combine(dualInstallRoot, "system3", "games", "Patton");
    string legacyPattonSaves = Path.Combine(dualInstallRoot, "system3", "saves", "Patton");
    string primaryPattonDir = Path.Combine(dualInstallRoot, "games", "Patton");
    Directory.CreateDirectory(legacyPattonDir);
    Directory.CreateDirectory(legacyPattonSaves);
    Directory.CreateDirectory(primaryPattonDir);
    await File.WriteAllBytesAsync(Path.Combine(legacyPattonDir, "ADISK.DAT"), adiskBytes);
    await File.WriteAllBytesAsync(Path.Combine(legacyPattonSaves, "PSLEEP.DAT"), psleepBytes);
    await File.WriteAllBytesAsync(Path.Combine(primaryPattonDir, "ADISK.DAT"), adiskBytes);
    var dualScanned = GameLibrary.ScanGames(dualInstallRoot);
    var dualLegacy = dualScanned.First(g => g.FolderPath.Contains("system3"));
    var dualPrimary = dualScanned.First(g => !g.FolderPath.Contains("system3"));
    Check(!string.Equals(Path.GetFullPath(dualLegacy.SaveDirectory!), Path.GetFullPath(dualPrimary.SaveDirectory!), StringComparison.OrdinalIgnoreCase),
        $"Separate primary and legacy installations keep independent save paths ('{dualLegacy.SaveDirectory}' vs '{dualPrimary.SaveDirectory}')");

    // 9j. Loose root saves carried over into configured SaveDataCN subfolder on reinstall
    string looseReinstallRoot = Path.Combine(root, "loose_reinstall");
    string looseGameDir = Path.Combine(looseReinstallRoot, "games", "LooseUpgrade");
    Directory.CreateDirectory(looseGameDir);
    await File.WriteAllTextAsync(Path.Combine(looseGameDir, "AliceStart.ini"), "GameName = \"LooseV1\"\n");
    await File.WriteAllBytesAsync(Path.Combine(looseGameDir, "game.ain"), ainBytes);
    await File.WriteAllBytesAsync(Path.Combine(looseGameDir, "slot01.asd"), localProgress);
    byte[] iniCn = Encoding.UTF8.GetBytes("GameName = \"LooseV2\"\nSaveFolder = \"SaveDataCN\"\n");
    string looseManifestJson = $$"""
    {
      "baseName": "LooseUpgrade",
      "files": [
        { "path": "AliceStart.ini", "key": "AliceStart.ini", "size": {{iniCn.Length}}, "sha256": "" },
        { "path": "game.ain", "key": "game.ain", "size": {{ainBytes.Length}}, "sha256": "" }
      ]
    }
    """;
    OnlineManifest looseManifest = BinaryInstaller.ParseManifestJson(looseManifestJson, "demo");
    GameEntry upgradedLoose = await BinaryInstaller.InstallFromManifestAsync(looseReinstallRoot, looseManifest, (f, _) =>
        Task.FromResult<Stream>(new MemoryStream(f.RelativePath == "AliceStart.ini" ? iniCn : ainBytes)));
    string carriedCnSave = Path.Combine(upgradedLoose.SaveDirectory!, "slot01.asd");
    Check(upgradedLoose.SaveDirectory!.EndsWith("SaveDataCN", StringComparison.OrdinalIgnoreCase) &&
          File.Exists(carriedCnSave) && (await File.ReadAllBytesAsync(carriedCnSave)).SequenceEqual(localProgress),
        "Loose root saves are carried over into replacement's configured SaveDataCN subfolder");

    // 9k. Persisted legacy .alicehub-launch-entry honored for both launch target and save key
    string modLegacyRoot = Path.Combine(root, "mod_legacy_boot");
    string modLegacyDir = Path.Combine(modLegacyRoot, "xsystem4", "games", "SengokuMod");
    Directory.CreateDirectory(modLegacyDir);
    await File.WriteAllTextAsync(Path.Combine(modLegacyDir, "AliceStart.ini"), "GameName = \"Base\"\nSaveFolder = \"SaveData\"\n");
    await File.WriteAllTextAsync(Path.Combine(modLegacyDir, "ModAlt.ini"), "GameName = \"ModAlt\"\nSaveFolder = \"SaveDataDSR\"\n");
    await File.WriteAllTextAsync(Path.Combine(modLegacyDir, ".alicehub-launch-entry"), "ModAlt.ini\n");
    Check(GameLibrary.ValidateEngineTarget(GameEngine.System4, modLegacyDir, out string modTarget) &&
          modTarget.EndsWith("ModAlt.ini", StringComparison.OrdinalIgnoreCase),
        $"Persisted .alicehub-launch-entry selects ModAlt.ini for launch (got '{modTarget}')");
    var modEntry = GameLibrary.ScanGames(modLegacyRoot).First(g => g.Id == "SengokuMod");
    string expectedModSave = Path.GetFullPath(Path.Combine(modLegacyRoot, "xsystem4", "saves", "SengokuMod__SaveDataDSR"));
    Check(string.Equals(Path.GetFullPath(modEntry.SaveDirectory!), expectedModSave, StringComparison.OrdinalIgnoreCase),
        $"Persisted .alicehub-launch-entry drives legacy save key (got '{modEntry.SaveDirectory}')");

    // 9l. Repeated SaveFolder takes last value, embedded '#' preserved, stale mod CodeName ignored, direct .ain script uses plain save key
    string iniEdgeDir = Path.Combine(root, "ini_edge");
    Directory.CreateDirectory(iniEdgeDir);
    await File.WriteAllTextAsync(Path.Combine(iniEdgeDir, "AliceStart.ini"), "SaveFolder = SaveBase\nSaveFolder = Saves#2\n");
    Check(GameLibrary.ReadSystem4SaveFolder(iniEdgeDir) == "Saves#2",
        $"Repeated SaveFolder takes last value and preserves '#' (got '{GameLibrary.ReadSystem4SaveFolder(iniEdgeDir)}')");

    string staleModDir = Path.Combine(root, "stale_mod");
    Directory.CreateDirectory(staleModDir);
    await File.WriteAllTextAsync(Path.Combine(staleModDir, "AliceStart.ini"), "GameName = \"DefaultOK\"\n");
    await File.WriteAllTextAsync(Path.Combine(staleModDir, "BrokenMod.ini"), "CodeName = \"missing_mod.ain\"\n");
    await File.WriteAllTextAsync(Path.Combine(staleModDir, ".alicehub-launch-entry"), "BrokenMod.ini\n");
    Check(GameLibrary.ValidateEngineTarget(GameEngine.System4, staleModDir, out string staleTarget) &&
          string.Equals(Path.GetFullPath(staleTarget), Path.GetFullPath(staleModDir), StringComparison.OrdinalIgnoreCase),
        "Stale mod INI with missing CodeName script falls back to default game directory");

    string scriptBootRoot = Path.Combine(root, "script_boot");
    string scriptBootDir = Path.Combine(scriptBootRoot, "xsystem4", "games", "ScriptGame");
    Directory.CreateDirectory(scriptBootDir);
    await File.WriteAllTextAsync(Path.Combine(scriptBootDir, "AliceStart.ini"), "SaveFolder = \"SaveDataDSR\"\n");
    await File.WriteAllBytesAsync(Path.Combine(scriptBootDir, "alt.ain"), ainBytes);
    await File.WriteAllTextAsync(Path.Combine(scriptBootDir, ".alicehub-launch-entry"), "alt.ain\n");
    var scriptEntry = GameLibrary.ScanGames(scriptBootRoot).First(g => g.Id == "ScriptGame");
    string expectedPlainSave = Path.GetFullPath(Path.Combine(scriptBootRoot, "xsystem4", "saves", "ScriptGame"));
    Check(string.Equals(Path.GetFullPath(scriptEntry.SaveDirectory!), expectedPlainSave, StringComparison.OrdinalIgnoreCase),
        $"Directly selected .ain script uses plain legacy save key (got '{scriptEntry.SaveDirectory}')");

    // 9m. Reinstall preserves base saves when selected mod SaveFolder doesn't exist yet,
    //     preserves coexisting root loose saves alongside SaveData, and ignores log-only folders
    string reinstallEdgeRoot = Path.Combine(root, "reinstall_edge");
    string reinstallEdgeGame = Path.Combine(reinstallEdgeRoot, "games", "ReinstallEdge");
    Directory.CreateDirectory(Path.Combine(reinstallEdgeGame, "SaveData"));
    await File.WriteAllTextAsync(Path.Combine(reinstallEdgeGame, "AliceStart.ini"), "GameName = \"EdgeBase\"\nSaveFolder = \"SaveData\"\n");
    await File.WriteAllTextAsync(Path.Combine(reinstallEdgeGame, "Mod.ini"), "CodeName = \"./mod.ain\"\nSaveFolder = \"ModSaves\"\n");
    await File.WriteAllBytesAsync(Path.Combine(reinstallEdgeGame, "mod.ain"), ainBytes);
    await File.WriteAllTextAsync(Path.Combine(reinstallEdgeGame, ".alicehub-launch-entry"), "Mod.ini\n");
    await File.WriteAllBytesAsync(Path.Combine(reinstallEdgeGame, "SaveData", "base01.asd"), new byte[] { 0xBA, 0x5E });
    await File.WriteAllBytesAsync(Path.Combine(reinstallEdgeGame, "classic01.asd"), new byte[] { 0xC1, 0xA5 });
    byte[] edgePayloadBytes = Encoding.UTF8.GetBytes("GameName = \"EdgeBaseV2\"\nSaveFolder = \"SaveData\"\n");
    OnlineManifest edgeManifest = BinaryInstaller.ParseManifestJson($$"""
    {
      "baseName": "ReinstallEdge",
      "files": [
        { "path": "AliceStart.ini", "key": "AliceStart.ini", "size": {{edgePayloadBytes.Length}}, "sha256": "" },
        { "path": "game.ain", "key": "game.ain", "size": {{ainBytes.Length}}, "sha256": "" }
      ]
    }
    """, "edge");
    await BinaryInstaller.InstallFromManifestAsync(reinstallEdgeRoot, edgeManifest, (f, _) =>
        Task.FromResult<Stream>(new MemoryStream(f.RelativePath == "AliceStart.ini" ? edgePayloadBytes : ainBytes)));
    Check(File.Exists(Path.Combine(reinstallEdgeGame, "SaveData", "base01.asd")) &&
          (await File.ReadAllBytesAsync(Path.Combine(reinstallEdgeGame, "SaveData", "base01.asd"))).SequenceEqual(new byte[] { 0xBA, 0x5E }),
        "Reinstall preserves base SaveData even when selected mod SaveFolder does not exist yet");
    Check(File.Exists(Path.Combine(reinstallEdgeGame, "classic01.asd")) &&
          (await File.ReadAllBytesAsync(Path.Combine(reinstallEdgeGame, "classic01.asd"))).SequenceEqual(new byte[] { 0xC1, 0xA5 }),
        "Reinstall preserves coexisting root loose saves alongside SaveData subfolder");

    // Log-only alternate folder must not block active save migration into replacement SaveFolder
    string logEdgeRoot = Path.Combine(root, "reinstall_log_edge");
    string logEdgeGame = Path.Combine(logEdgeRoot, "games", "LogEdge");
    Directory.CreateDirectory(Path.Combine(logEdgeGame, "ModSaves"));
    Directory.CreateDirectory(Path.Combine(logEdgeGame, "NewSaves"));
    await File.WriteAllTextAsync(Path.Combine(logEdgeGame, "AliceStart.ini"), "SaveFolder = \"NewSaves\"\n");
    await File.WriteAllTextAsync(Path.Combine(logEdgeGame, "Mod.ini"), "CodeName = \"./mod.ain\"\nSaveFolder = \"ModSaves\"\n");
    await File.WriteAllBytesAsync(Path.Combine(logEdgeGame, "mod.ain"), ainBytes);
    await File.WriteAllTextAsync(Path.Combine(logEdgeGame, ".alicehub-launch-entry"), "Mod.ini\n");
    await File.WriteAllBytesAsync(Path.Combine(logEdgeGame, "ModSaves", "slot01.asd"), new byte[] { 0x5A, 0x01 });
    await File.WriteAllTextAsync(Path.Combine(logEdgeGame, "NewSaves", "crash.log"), "not a save\n");
    byte[] logNewIniBytes = Encoding.UTF8.GetBytes("GameName = \"LogEdgeV2\"\nSaveFolder = \"NewSaves\"\n");
    OnlineManifest logManifest = BinaryInstaller.ParseManifestJson($$"""
    {
      "baseName": "LogEdge",
      "files": [
        { "path": "AliceStart.ini", "key": "AliceStart.ini", "size": {{logNewIniBytes.Length}}, "sha256": "" },
        { "path": "game.ain", "key": "game.ain", "size": {{ainBytes.Length}}, "sha256": "" }
      ]
    }
    """, "logedge");
    await BinaryInstaller.InstallFromManifestAsync(logEdgeRoot, logManifest, (f, _) =>
        Task.FromResult<Stream>(new MemoryStream(f.RelativePath == "AliceStart.ini" ? logNewIniBytes : ainBytes)));
    Check(File.Exists(Path.Combine(logEdgeGame, "NewSaves", "slot01.asd")) &&
          (await File.ReadAllBytesAsync(Path.Combine(logEdgeGame, "NewSaves", "slot01.asd"))).SequenceEqual(new byte[] { 0x5A, 0x01 }),
        "Log-only alternate SaveFolder does not block migrating active ModSaves into replacement NewSaves");

    // 9n. Wrapped game outer loose save preserved on reinstall, local loose save wins over bundled save,
    //     and nested replacement SaveFolder preserves its own carried-over local save
    string wrapReinstallRoot = Path.Combine(root, "wrap_reinstall");
    string wrapReinstallGame = Path.Combine(wrapReinstallRoot, "games", "WrapOuter");
    string wrapInner = Path.Combine(wrapReinstallGame, "Release");
    Directory.CreateDirectory(wrapInner);
    await File.WriteAllTextAsync(Path.Combine(wrapInner, "AliceStart.ini"), "GameName = \"WrapOuter\"\n");
    await File.WriteAllBytesAsync(Path.Combine(wrapReinstallGame, "outer01.asd"), new byte[] { 0x0A, 0x0B, 0x0C });
    byte[] wrapIniBytes = Encoding.UTF8.GetBytes("GameName = \"WrapOuterV2\"\nSaveFolder = \"SaveDataCN\"\n");
    byte[] bundledSaveBytes = new byte[] { 0xDE, 0xAD };
    OnlineManifest wrapManifest = BinaryInstaller.ParseManifestJson($$"""
    {
      "baseName": "WrapOuter",
      "files": [
        { "path": "AliceStart.ini", "key": "AliceStart.ini", "size": {{wrapIniBytes.Length}}, "sha256": "" },
        { "path": "game.ain", "key": "game.ain", "size": {{ainBytes.Length}}, "sha256": "" },
        { "path": "SaveDataCN/outer01.asd", "key": "SaveDataCN/outer01.asd", "size": {{bundledSaveBytes.Length}}, "sha256": "" }
      ]
    }
    """, "wrap");
    await BinaryInstaller.InstallFromManifestAsync(wrapReinstallRoot, wrapManifest, (f, _) =>
        Task.FromResult<Stream>(new MemoryStream(
            f.RelativePath == "AliceStart.ini" ? wrapIniBytes :
            f.RelativePath.EndsWith(".asd", StringComparison.OrdinalIgnoreCase) ? bundledSaveBytes : ainBytes)));
    Check(File.Exists(Path.Combine(wrapReinstallGame, "SaveDataCN", "outer01.asd")) &&
          (await File.ReadAllBytesAsync(Path.Combine(wrapReinstallGame, "SaveDataCN", "outer01.asd"))).SequenceEqual(new byte[] { 0x0A, 0x0B, 0x0C }),
        "Wrapped game outer loose save is preserved and overwrites bundled save in replacement SaveDataCN");

    string nestedSaveRoot = Path.Combine(root, "nested_save_reinstall");
    string nestedSaveGame = Path.Combine(nestedSaveRoot, "games", "NestedSave");
    Directory.CreateDirectory(Path.Combine(nestedSaveGame, "ModSaves"));
    Directory.CreateDirectory(Path.Combine(nestedSaveGame, "SaveData", "Default"));
    await File.WriteAllTextAsync(Path.Combine(nestedSaveGame, "AliceStart.ini"), "SaveFolder = \"SaveData/Default\"\n");
    await File.WriteAllTextAsync(Path.Combine(nestedSaveGame, "Mod.ini"), "CodeName = \"./mod.ain\"\nSaveFolder = \"ModSaves\"\n");
    await File.WriteAllBytesAsync(Path.Combine(nestedSaveGame, "mod.ain"), ainBytes);
    await File.WriteAllTextAsync(Path.Combine(nestedSaveGame, ".alicehub-launch-entry"), "Mod.ini\n");
    await File.WriteAllBytesAsync(Path.Combine(nestedSaveGame, "ModSaves", "slot01.asd"), new byte[] { 0xAA, 0xAA });
    await File.WriteAllBytesAsync(Path.Combine(nestedSaveGame, "SaveData", "Default", "slot01.asd"), new byte[] { 0xBB, 0xBB });
    byte[] nestedIniBytes = Encoding.UTF8.GetBytes("GameName = \"NestedV2\"\nSaveFolder = \"SaveData/Default\"\n");
    OnlineManifest nestedManifest = BinaryInstaller.ParseManifestJson($$"""
    {
      "baseName": "NestedSave",
      "files": [
        { "path": "AliceStart.ini", "key": "AliceStart.ini", "size": {{nestedIniBytes.Length}}, "sha256": "" },
        { "path": "game.ain", "key": "game.ain", "size": {{ainBytes.Length}}, "sha256": "" }
      ]
    }
    """, "nested");
    await BinaryInstaller.InstallFromManifestAsync(nestedSaveRoot, nestedManifest, (f, _) =>
        Task.FromResult<Stream>(new MemoryStream(f.RelativePath == "AliceStart.ini" ? nestedIniBytes : ainBytes)));
    Check((await File.ReadAllBytesAsync(Path.Combine(nestedSaveGame, "SaveData", "Default", "slot01.asd"))).SequenceEqual(new byte[] { 0xBB, 0xBB }),
        "Nested replacement SaveFolder preserves its own carried-over local save without ModSaves overwriting it");

    // Moving SaveFolder from child (Profiles/Classic) to parent (Profiles) migrates slot to parent while keeping child copy
    string parentSaveRoot = Path.Combine(root, "parent_save_reinstall");
    string parentSaveGame = Path.Combine(parentSaveRoot, "games", "ParentSave");
    Directory.CreateDirectory(Path.Combine(parentSaveGame, "Profiles", "Classic"));
    await File.WriteAllTextAsync(Path.Combine(parentSaveGame, "AliceStart.ini"), "SaveFolder = \"Profiles/Classic\"\n");
    await File.WriteAllBytesAsync(Path.Combine(parentSaveGame, "Profiles", "Classic", "slot01.asd"), new byte[] { 0xCC, 0x01 });
    byte[] parentIniBytes = Encoding.UTF8.GetBytes("GameName = \"ParentV2\"\nSaveFolder = \"Profiles\"\n");
    OnlineManifest parentManifest = BinaryInstaller.ParseManifestJson($$"""
    {
      "baseName": "ParentSave",
      "files": [
        { "path": "AliceStart.ini", "key": "AliceStart.ini", "size": {{parentIniBytes.Length}}, "sha256": "" },
        { "path": "game.ain", "key": "game.ain", "size": {{ainBytes.Length}}, "sha256": "" }
      ]
    }
    """, "parent");
    await BinaryInstaller.InstallFromManifestAsync(parentSaveRoot, parentManifest, (f, _) =>
        Task.FromResult<Stream>(new MemoryStream(f.RelativePath == "AliceStart.ini" ? parentIniBytes : ainBytes)));
    Check(File.Exists(Path.Combine(parentSaveGame, "Profiles", "slot01.asd")) &&
          (await File.ReadAllBytesAsync(Path.Combine(parentSaveGame, "Profiles", "slot01.asd"))).SequenceEqual(new byte[] { 0xCC, 0x01 }) &&
          File.Exists(Path.Combine(parentSaveGame, "Profiles", "Classic", "slot01.asd")),
        "Reinstall changing SaveFolder from Profiles/Classic to Profiles migrates slot to parent while preserving child copy");

    // Switching SaveFolder from parent (Profiles) to populated child (Profiles/Classic) keeps profiles unmixed
    // AND preserves original parent saves on disk + writes a recoverable pre-reinstall backup ZIP
    // excluding both the target child profile (Profiles/Classic) and any other independent child profiles (Profiles/Alt)
    string childSwitchRoot = Path.Combine(root, "child_switch_reinstall");
    string childSwitchGame = Path.Combine(childSwitchRoot, "games", "ChildSwitch");
    Directory.CreateDirectory(Path.Combine(childSwitchGame, "Profiles", "Classic"));
    Directory.CreateDirectory(Path.Combine(childSwitchGame, "Profiles", "Alt"));
    await File.WriteAllTextAsync(Path.Combine(childSwitchGame, "AliceStart.ini"), "SaveFolder = \"Profiles\"\n");
    await File.WriteAllTextAsync(Path.Combine(childSwitchGame, "AliceStart_Alt.ini"), "SaveFolder = \"Profiles/Alt\"\n");
    await File.WriteAllBytesAsync(Path.Combine(childSwitchGame, "Profiles", "slot01.asd"), new byte[] { 0x11, 0x22 });
    await File.WriteAllBytesAsync(Path.Combine(childSwitchGame, "Profiles", "slot02.asd"), new byte[] { 0x33, 0x44 });
    await File.WriteAllBytesAsync(Path.Combine(childSwitchGame, "Profiles", "Classic", "slot01.asd"), new byte[] { 0x99, 0x99 });
    await File.WriteAllBytesAsync(Path.Combine(childSwitchGame, "Profiles", "Alt", "alt01.asd"), new byte[] { 0xAA, 0xBB });
    byte[] childIniBytes = Encoding.UTF8.GetBytes("GameName = \"ChildSwitchV2\"\nSaveFolder = \"Profiles/Classic\"\n");
    OnlineManifest childManifest = BinaryInstaller.ParseManifestJson($$"""
    {
      "baseName": "ChildSwitch",
      "files": [
        { "path": "AliceStart.ini", "key": "AliceStart.ini", "size": {{childIniBytes.Length}}, "sha256": "" },
        { "path": "game.ain", "key": "game.ain", "size": {{ainBytes.Length}}, "sha256": "" }
      ]
    }
    """, "childswitch");
    GameEntry childInstalled = await BinaryInstaller.InstallFromManifestAsync(childSwitchRoot, childManifest, (f, _) =>
        Task.FromResult<Stream>(new MemoryStream(f.RelativePath == "AliceStart.ini" ? childIniBytes : ainBytes)));
    Check((await File.ReadAllBytesAsync(Path.Combine(childSwitchGame, "Profiles", "Classic", "slot01.asd"))).SequenceEqual(new byte[] { 0x99, 0x99 }) &&
          !File.Exists(Path.Combine(childSwitchGame, "Profiles", "Classic", "slot02.asd")),
        "Parent-to-child SaveFolder switch keeps child profile unmixed");
    Check((await File.ReadAllBytesAsync(Path.Combine(childSwitchGame, "Profiles", "slot02.asd"))).SequenceEqual(new byte[] { 0x33, 0x44 }) &&
          (await File.ReadAllBytesAsync(Path.Combine(childSwitchGame, "Profiles", "Alt", "alt01.asd"))).SequenceEqual(new byte[] { 0xAA, 0xBB }),
        "Parent-to-child SaveFolder switch preserves original parent and sibling child profiles on disk");
    string? preReinstallZip = Directory.EnumerateFiles(PortablePaths.GetSavesBackupDirectory(childSwitchRoot), "ChildSwitch-pre-reinstall-*.zip").FirstOrDefault();
    Check(preReinstallZip is not null && SaveManager.RestoreGameSaves(childInstalled, preReinstallZip) >= 2 &&
          (await File.ReadAllBytesAsync(Path.Combine(childSwitchGame, "Profiles", "Classic", "slot02.asd"))).SequenceEqual(new byte[] { 0x33, 0x44 }) &&
          !File.Exists(Path.Combine(childSwitchGame, "Profiles", "Classic", "Alt", "alt01.asd")),
        "Parent-to-child SaveFolder switch writes a recoverable pre-reinstall backup ZIP excluding sibling child profiles");
    // Interrupted reinstall recovery (mid-swap crash leaves reinstall-prev-<game>-<guid> in staging while target is missing)
    string crashRoot = Path.Combine(root, "crash_reinstall_recovery");
    string crashStaging = PortablePaths.GetStagingDirectory(crashRoot);
    string crashPrevDir = Path.Combine(crashStaging, $"reinstall-prev-CrashGame-{Guid.NewGuid():N}");
    string crashOrphanStage = Path.Combine(crashStaging, $"online-CrashGame-{Guid.NewGuid():N}");
    Directory.CreateDirectory(Path.Combine(crashPrevDir, "SaveData"));
    Directory.CreateDirectory(crashOrphanStage);
    await File.WriteAllBytesAsync(Path.Combine(crashPrevDir, "game.ain"), ainBytes);
    await File.WriteAllBytesAsync(Path.Combine(crashPrevDir, "SaveData", "slot01.asd"), new byte[] { 0xDE, 0xAD });
    await File.WriteAllTextAsync(Path.Combine(crashOrphanStage, "partial.tmp"), "incomplete");
    Check(CacheCleaner.Scan(crashRoot).StagingBytes == new FileInfo(Path.Combine(crashOrphanStage, "partial.tmp")).Length,
        "Cache scan excludes the only recoverable copy of an interrupted reinstall's game and saves");
    Check(CacheCleaner.Clear(crashRoot).DeletedFiles == 1 && File.Exists(Path.Combine(crashPrevDir, "SaveData", "slot01.asd")),
        "Cache cleanup removes staged downloads but preserves interrupted reinstall recovery data");
    Directory.CreateDirectory(crashOrphanStage);
    await File.WriteAllTextAsync(Path.Combine(crashOrphanStage, "partial.tmp"), "incomplete");
    List<GameEntry> recoveredGames = GameLibrary.ScanGames(crashRoot);
    string recoveredGameDir = Path.Combine(PortablePaths.GetGamesDirectory(crashRoot), "CrashGame");
    Check(recoveredGames.Any(g => g.Id == "CrashGame") &&
          File.Exists(Path.Combine(recoveredGameDir, "SaveData", "slot01.asd")) &&
          (await File.ReadAllBytesAsync(Path.Combine(recoveredGameDir, "SaveData", "slot01.asd"))).SequenceEqual(new byte[] { 0xDE, 0xAD }) &&
          !Directory.Exists(crashPrevDir) &&
          !Directory.Exists(crashOrphanStage),
        "ScanGames automatically recovers interrupted reinstalls and cleans up orphaned staging directories");

    // 10. F05–F09: Catalog matching, PE EXE icon extraction, unified library/favorites/sorting,
    //     shared instance identity & running-state mutation lock, multi-instance cloning, System 4 boot entries.
    string f59Root = Path.Combine(root, "f05_f09_suite");
    string f59Games = PortablePaths.GetGamesDirectory(f59Root);
    Directory.CreateDirectory(f59Games);

    // 10a. F05: Catalog matching (KichikuRance -> kichikuou + bundled artwork + zh title, ALD match, unknown game)
    string kichikuDir = Path.Combine(f59Games, "KichikuRance");
    Directory.CreateDirectory(kichikuDir);
    await File.WriteAllBytesAsync(Path.Combine(kichikuDir, "KichikuRanceSA.ALD"), [0x01, 0x02, 0x03, 0x04]);

    string kichikuCustomFolder = Path.Combine(f59Games, "MyCustomFolderKR");
    Directory.CreateDirectory(kichikuCustomFolder);
    await File.WriteAllBytesAsync(Path.Combine(kichikuCustomFolder, "KichikuRanceSA.ALD"), [0x01, 0x02, 0x03, 0x04]);

    string unknownDir = Path.Combine(f59Games, "UnknownHomebrewTitle");
    Directory.CreateDirectory(unknownDir);
    await File.WriteAllBytesAsync(Path.Combine(unknownDir, "homebrew.ain"), ainBytes);

    // Build a synthetic minimal PE32 executable with RT_GROUP_ICON (14) + RT_ICON (3) in .rsrc
    static byte[] BuildSyntheticPeWithIcon(byte[] iconBlob)
    {
        // DOS header (0x40) + PE/COFF (0x18) + Optional header PE32 (0xE0) + 1 Section header (0x28) = 0x160 -> pad to 0x200
        const int rsrcFileOff = 0x200;
        const int rsrcRva = 0x1000;
        using var rsrc = new MemoryStream();
        using var rw = new BinaryWriter(rsrc, Encoding.ASCII, leaveOpen: true);

        // Layout inside .rsrc:
        // 0x00: Root Dir (16 + 2*8 = 32 bytes): RT_ICON (3) -> 0x20, RT_GROUP_ICON (14) -> 0x38
        // 0x20: RT_ICON Name Dir (16 + 1*8 = 24 bytes): ID 1 -> 0x50
        // 0x38: RT_GROUP_ICON Name Dir (16 + 1*8 = 24 bytes): ID 1 -> 0x68
        // 0x50: RT_ICON Lang Dir (16 + 1*8 = 24 bytes): Lang 0 -> DataEntry at 0x80
        // 0x68: RT_GROUP_ICON Lang Dir (16 + 1*8 = 24 bytes): Lang 0 -> DataEntry at 0x90
        // 0x80: RT_ICON DataEntry (16 bytes) -> data at 0xB8 (RVA rsrcRva + 0xB8)
        // 0x90: RT_GROUP_ICON DataEntry (16 bytes) -> data at 0xA0 (20 bytes: 6 hdr + 14 entry)
        // 0xA0: GRPICONDIR (20 bytes) -> padded to 0xB8 (24 bytes)
        // 0xB8: iconBlob
        void WriteDir(params (int Id, bool IsDir, int Off)[] entries)
        {
            rw.Write(new byte[12]); // Characteristics, TimeDateStamp, Major/MinorVersion
            rw.Write((ushort)0);    // NumberOfNamedEntries
            rw.Write((ushort)entries.Length);
            foreach (var (id, isDir, off) in entries)
            {
                rw.Write(id);
                rw.Write(isDir ? (off | unchecked((int)0x80000000)) : off);
            }
        }

        WriteDir((PEResourceExtractor.RtIcon, true, 0x20), (PEResourceExtractor.RtGroupIcon, true, 0x38));
        WriteDir((1, true, 0x50));
        WriteDir((1, true, 0x68));
        WriteDir((0, false, 0x80));
        WriteDir((0, false, 0x90));

        // 0x80: RT_ICON DataEntry
        rw.Write(rsrcRva + 0xB8);
        rw.Write(iconBlob.Length);
        rw.Write(0);
        rw.Write(0);

        // 0x90: RT_GROUP_ICON DataEntry
        rw.Write(rsrcRva + 0xA0);
        rw.Write(20);
        rw.Write(0);
        rw.Write(0);

        // 0xA0: GRPICONDIR (6 bytes) + GRPICONDIRENTRY (14 bytes)
        rw.Write((ushort)0); // reserved
        rw.Write((ushort)1); // type = icon
        rw.Write((ushort)1); // count = 1
        rw.Write((byte)16);  // width
        rw.Write((byte)16);  // height
        rw.Write((byte)0);   // colorCount
        rw.Write((byte)0);   // reserved
        rw.Write((ushort)1); // planes
        rw.Write((ushort)32);// bitCount
        rw.Write(iconBlob.Length); // bytesInRes
        rw.Write((ushort)1); // nID = 1
        rw.Write(new byte[4]); // pad to 0xB8

        rw.Write(iconBlob);
        byte[] rsrcBytes = rsrc.ToArray();

        byte[] pe = new byte[rsrcFileOff + rsrcBytes.Length];
        // DOS Header
        pe[0] = (byte)'M'; pe[1] = (byte)'Z';
        BitConverter.GetBytes(0x40).CopyTo(pe, 0x3C);
        // PE signature + COFF
        pe[0x40] = (byte)'P'; pe[0x41] = (byte)'E';
        BitConverter.GetBytes((ushort)1).CopyTo(pe, 0x46);     // NumberOfSections = 1
        BitConverter.GetBytes((ushort)0xE0).CopyTo(pe, 0x54);  // SizeOfOptionalHeader = 224
        // Optional header (PE32)
        const int optOff = 0x58;
        BitConverter.GetBytes((ushort)0x010B).CopyTo(pe, optOff);
        BitConverter.GetBytes(16u).CopyTo(pe, optOff + 92);    // NumberOfRvaAndSizes
        BitConverter.GetBytes((uint)rsrcRva).CopyTo(pe, optOff + 96 + 2 * 8);
        BitConverter.GetBytes((uint)rsrcBytes.Length).CopyTo(pe, optOff + 96 + 2 * 8 + 4);
        // Section header ".rsrc"
        const int secOff = optOff + 0xE0;
        Encoding.ASCII.GetBytes(".rsrc").CopyTo(pe, secOff);
        BitConverter.GetBytes((uint)rsrcBytes.Length).CopyTo(pe, secOff + 8);   // VirtualSize
        BitConverter.GetBytes((uint)rsrcRva).CopyTo(pe, secOff + 12);           // VirtualAddress
        BitConverter.GetBytes((uint)rsrcBytes.Length).CopyTo(pe, secOff + 16);  // SizeOfRawData
        BitConverter.GetBytes((uint)rsrcFileOff).CopyTo(pe, secOff + 20);       // PointerToRawData

        Buffer.BlockCopy(rsrcBytes, 0, pe, rsrcFileOff, rsrcBytes.Length);
        return pe;
    }

    byte[] fakePngIcon = [0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D];
    await File.WriteAllBytesAsync(Path.Combine(unknownDir, "UnknownHomebrewTitle.exe"), BuildSyntheticPeWithIcon(fakePngIcon));
    await File.WriteAllBytesAsync(Path.Combine(unknownDir, "notape.exe"), Encoding.ASCII.GetBytes("not-a-pe"));

    // Rance 10 source for F08 + F09
    string rance10Dir = Path.Combine(f59Games, "Rance10");
    Directory.CreateDirectory(Path.Combine(rance10Dir, "SaveData"));
    await File.WriteAllTextAsync(Path.Combine(rance10Dir, "System40.ini"),
        "GameName = \"Rance 10\"\nCodeName = \"Rance10.ain\"\nSaveFolder = \"SaveData\"\n");
    await File.WriteAllTextAsync(Path.Combine(rance10Dir, "AliceStart_Mod.ini"),
        "GameName = \"Rance 10 Mod\"\nCodeName = \"Rance10_Mod.ain\"\nSaveFolder = \"SaveDataMod\"\n");
    await File.WriteAllTextAsync(Path.Combine(rance10Dir, "StaleMod.ini"),
        "GameName = \"Stale\"\nCodeName = \"Missing.ain\"\n");
    await File.WriteAllBytesAsync(Path.Combine(rance10Dir, "Rance10.ain"), ainBytes);
    await File.WriteAllBytesAsync(Path.Combine(rance10Dir, "Rance10_Mod.ain"), ainBytes);
    await File.WriteAllBytesAsync(Path.Combine(rance10Dir, "SaveData", "slot01.rsm"), [0x01, 0x02, 0x03]);
    await File.WriteAllTextAsync(Path.Combine(rance10Dir, ".alicehub-mod-state.json"), "{\"modName\":\"BalanceMod\"}");

    List<GameEntry> f59Scanned = GameLibrary.ScanGames(f59Root);
    GameEntry? kichikuEntry = f59Scanned.FirstOrDefault(g => g.Id == "KichikuRance");
    GameEntry? kichikuAldEntry = f59Scanned.FirstOrDefault(g => g.Id == "MyCustomFolderKR");
    GameEntry? unknownEntry = f59Scanned.FirstOrDefault(g => g.Id == "UnknownHomebrewTitle");
    GameEntry? rance10Entry = f59Scanned.FirstOrDefault(g => g.Id == "Rance10");

    Check(kichikuEntry is not null && kichikuEntry.CatalogGameId == "kichikuou" &&
          GameArtwork.GetBundledFileName(kichikuEntry.CatalogGameId!) == "ic_game_kichikuou.webp",
        $"F05: KichikuRance maps to catalog ID 'kichikuou' & bundled artwork (got '{kichikuEntry?.CatalogGameId}')");
    Check(kichikuAldEntry is not null && kichikuAldEntry.CatalogGameId == "kichikuou",
        $"F05: Custom folder with KichikuRanceSA.ALD matches 'kichikuou' (got '{kichikuAldEntry?.CatalogGameId}')");
    Check(GameCatalogMetadata.FindById("kichikuou")?.GetLocalizedTitle("zh") == "鬼畜王兰斯",
        "F05: Built-in catalog provides localized Chinese title for kichikuou");
    Check(unknownEntry is not null && unknownEntry.CatalogGameId is null && unknownEntry.TitleKey.StartsWith("custom:"),
        "F05: Unknown game stays distinct with custom TitleKey");
    Check(unknownEntry?.ExtractedIconPath is not null && File.Exists(unknownEntry.ExtractedIconPath) &&
          new FileInfo(unknownEntry.ExtractedIconPath).Length == 6 + 16 + fakePngIcon.Length,
        $"F05: PE EXE icon extracted and cached as valid .ico (path '{unknownEntry?.ExtractedIconPath}')");
    Check(PEResourceExtractor.ExtractIconBytes(Path.Combine(unknownDir, "notape.exe")) is null,
        "F05: Non-PE executable returns null safely");

    // 10b. F06: Unified catalog, favorites, category filter, sorting, default home
    var f59Settings = new AppSettings { DefaultHomeCategory = "favorites", LibrarySortMode = "rating_desc" };
    Check(f59Settings.ToggleFavorite("kichikuou") && f59Settings.IsFavorite("kichikuou"),
        "F06: ToggleFavorite adds favorite");
    f59Settings.Save(f59Root);
    AppSettings f59ReloadedSettings = AppSettings.Load(f59Root);
    Check(f59ReloadedSettings.IsFavorite("kichikuou") &&
          f59ReloadedSettings.DefaultHomeCategory == "favorites" &&
          f59ReloadedSettings.LibrarySortMode == "rating_desc",
        "F06: Favorites, default home category, and sort mode persist across reload");

    List<UnifiedLibraryItem> unifiedAll = UnifiedGameCatalog.BuildAll(f59Scanned, f59ReloadedSettings, "zh");
    Check(unifiedAll.Count == GameCatalogMetadata.All.Count + 1,
        $"F06: Unified catalog combines all {GameCatalogMetadata.All.Count} built-in titles + 1 unknown game (got {unifiedAll.Count})");
    LibraryCategoryCounts counts = UnifiedGameCatalog.ComputeCounts(unifiedAll);
    Check(counts.Favorites == 1 && counts.Installed == 3,
        $"F06: Category counts accurate (fav={counts.Favorites}, installed={counts.Installed})");
    List<UnifiedLibraryItem> favOnly = UnifiedGameCatalog.FilterAndSort(unifiedAll, LibraryCategoryFilter.Favorites, GameSortMode.Catalog);
    Check(favOnly.Count == 1 && favOnly[0].TitleKey == "kichikuou" && favOnly[0].DisplayTitle == "鬼畜王兰斯" && favOnly[0].Instances.Count == 2,
        "F06: Favorites filter returns kichikuou with localized zh title and grouped instances");
    List<UnifiedLibraryItem> byRating = UnifiedGameCatalog.FilterAndSort(unifiedAll, LibraryCategoryFilter.All, GameSortMode.RatingDesc);
    Check(byRating[0].Rating.HasValue && byRating[1].Rating.HasValue && byRating[0].Rating >= byRating[1].Rating &&
          byRating[^1].Rating is null,
        "F06: RatingDesc puts highest-rated first and unrated last");
    List<UnifiedLibraryItem> byReleaseAsc = UnifiedGameCatalog.FilterAndSort(unifiedAll, LibraryCategoryFilter.All, GameSortMode.ReleaseAsc);
    List<UnifiedLibraryItem> byReleaseDesc = UnifiedGameCatalog.FilterAndSort(unifiedAll, LibraryCategoryFilter.All, GameSortMode.ReleaseDesc);
    Check(!string.IsNullOrEmpty(byReleaseAsc[0].ReleaseDate) && !string.IsNullOrEmpty(byReleaseDesc[0].ReleaseDate) &&
          string.Compare(byReleaseAsc[0].ReleaseDate, byReleaseDesc[0].ReleaseDate, StringComparison.Ordinal) < 0,
        "F06: ReleaseAsc / ReleaseDesc order titles chronologically");

    // 10c. F07: Shared RunningGameTracker mutation lock & uninstall protection
    var tracker = new RunningGameTracker();
    Check(rance10Entry is not null &&
          string.Equals(rance10Entry.InstanceId, "games/Rance10", StringComparison.OrdinalIgnoreCase) &&
          string.Equals(rance10Entry.SaveIdentityKey, "s4:games/Rance10", StringComparison.OrdinalIgnoreCase),
        $"F07/F08: Stable dataRoot-relative InstanceId and SaveIdentityKey (got '{rance10Entry?.InstanceId}', '{rance10Entry?.SaveIdentityKey}')");
    using (IDisposable lockGuard = tracker.AcquireMutationLock(rance10Entry!.InstanceId, rance10Entry.FolderPath, rance10Entry.SaveDirectory, "save-restore"))
    {
        Check(tracker.IsMutating(rance10Entry.InstanceId), "F07: IsMutating reports active mutation lock");
        bool blockedUninstall = false;
        try
        {
            GameLibrary.UninstallGame(rance10Entry, tracker);
        }
        catch (GameInstanceBusyException)
        {
            blockedUninstall = true;
        }
        Check(blockedUninstall, "F07: UninstallGame is blocked while shared mutation lock is held");
    }
    Check(!tracker.IsMutating(rance10Entry.InstanceId), "F07: Mutation lock releases cleanly on Dispose");

    // 10d. F08: Multi-instance cloning (isolated saves, stripped MOD markers, distinct identity, active instance persistence)
    Check(rance10Entry.HasInstalledMod && rance10Entry.ModSummary == "BalanceMod",
        "F08: Detected installed MOD marker on source instance");
    CloneInstanceResult cloneRes = await GameInstanceManager.CloneInstanceAsync(
        rance10Entry,
        f59Root,
        new CloneInstanceOptions(CopySaves: false, StripModMarkers: true),
        tracker: tracker);
    Check(Path.GetFileName(cloneRes.FolderPath) == "Rance10-2" &&
          string.Equals(cloneRes.InstanceId, "games/Rance10-2", StringComparison.OrdinalIgnoreCase) &&
          string.Equals(cloneRes.SaveIdentityKey, "s4:games/Rance10-2", StringComparison.OrdinalIgnoreCase) &&
          cloneRes.InstanceId != rance10Entry.InstanceId &&
          !Directory.Exists(Path.Combine(cloneRes.FolderPath, "SaveData")) &&
          !File.Exists(Path.Combine(cloneRes.FolderPath, ".alicehub-mod-state.json")),
        "F08: CloneInstanceAsync creates isolated Rance10-2 without saves or MOD markers and with distinct identity");

    List<GameEntry> afterClone = GameLibrary.ScanGames(f59Root);
    GameEntry? clonedEntry = afterClone.FirstOrDefault(g => string.Equals(g.InstanceId, "games/Rance10-2", StringComparison.OrdinalIgnoreCase));
    Check(clonedEntry is not null && clonedEntry.CatalogGameId == "rance10" && clonedEntry.SourceKind == GameSourceKind.Cloned && !clonedEntry.HasInstalledMod,
        "F08: Cloned instance carries SourceKind=Cloned, CatalogGameId=rance10, and clean MOD state");

    f59ReloadedSettings.SetSelectedInstanceId("rance10", clonedEntry!.InstanceId);
    f59ReloadedSettings.Save(f59Root);
    UnifiedLibraryItem? r10Unified = UnifiedGameCatalog.BuildAll(afterClone, AppSettings.Load(f59Root), "en")
        .FirstOrDefault(i => i.TitleKey == "rance10");
    Check(r10Unified is not null && r10Unified.Instances.Count == 2 &&
          string.Equals(r10Unified.PrimaryInstance?.InstanceId, "games/Rance10-2", StringComparison.OrdinalIgnoreCase),
        "F08: Persisted active instance selection drives PrimaryInstance in unified catalog");

    // 10e. F09: System 4 multi-INI / multi-AIN boot entry listing, selection, persistence, and reset
    IReadOnlyList<System4BootEntryOption> bootEntries = System4BootEntryManager.ListEntries(rance10Entry.FolderPath);
    Check(bootEntries.Count == 4 &&
          bootEntries.Any(b => b.FileName == "System40.ini" && b.IsDefault) &&
          bootEntries.Any(b => b.FileName == "AliceStart_Mod.ini") &&
          bootEntries.Any(b => b.FileName == "Rance10_Mod.ain") &&
          !bootEntries.Any(b => b.FileName == "StaleMod.ini"),
        $"F09: ListEntries discovers valid INI/AIN options and skips stale INI (count={bootEntries.Count})");

    System4BootEntryManager.SetSelectedEntry(rance10Entry, "Rance10_Mod.ain", tracker);
    Check(GameLibrary.ValidateEngineTarget(GameEngine.System4, rance10Entry.FolderPath, out string selectedAinTarget) &&
          Path.GetFileName(selectedAinTarget) == "Rance10_Mod.ain",
        $"F09: Selected .ain persists and resolves in ValidateEngineTarget (got '{selectedAinTarget}')");

    System4BootEntryManager.SetSelectedEntry(rance10Entry, "AliceStart_Mod.ini", tracker);
    Check(GameLibrary.ValidateEngineTarget(GameEngine.System4, rance10Entry.FolderPath, out string selectedIniTarget) &&
          Path.GetFileName(selectedIniTarget) == "AliceStart_Mod.ini" &&
          Path.GetFileName(GameLibrary.ResolveSaveDirectory(rance10Entry.FolderPath, GameEngine.System4, f59Root)) == "SaveDataMod",
        "F09: Selected mod INI persists and resolves its configured SaveFolder");

    System4BootEntryManager.SetSelectedEntry(rance10Entry, null, tracker);
    Check(GameLibrary.ReadPersistedSystem4LaunchEntry(rance10Entry.FolderPath) is null,
        "F09: Resetting boot entry clears .alicehub-launch-entry override");

    // Clean uninstall of cloned instance succeeds when unlocked
    GameLibrary.UninstallGame(clonedEntry, tracker);
    Check(!Directory.Exists(clonedEntry.FolderPath) && Directory.Exists(rance10Entry.FolderPath),
        "F07/F08: Uninstalling cloned instance removes only the clone and leaves original intact");

    // 14. F23 Runtime Controls: per-instance isolation, preferences persistence, EngineLauncher IPC env,
    // mailbox IPC round-trip (live locks, Ctrl fast-forward, game speed, movie skip, VM feedback, restart),
    // and exit/reopen cleanup.
    string f23Root = Path.Combine(root, "f23_runtime");
    string f23InternalA = Path.Combine(f23Root, "games", "Rance10-A");
    string f23InternalB = Path.Combine(f23Root, "games", "Rance10-B");
    string f23LinkedA = Path.Combine(root, "external_a", "Rance10");
    string f23LinkedB = Path.Combine(root, "external_b", "Rance10");
    foreach (string d in new[] { f23InternalA, f23InternalB, f23LinkedA, f23LinkedB })
    {
        Directory.CreateDirectory(d);
        await File.WriteAllBytesAsync(Path.Combine(d, "game.ain"), ainBytes);
    }

    var instA = new GameEntry { Id = "Rance10-A", Title = "Rance 10 A", FolderPath = f23InternalA, Engine = GameEngine.System4, IsLinked = false };
    var instB = new GameEntry { Id = "Rance10-B", Title = "Rance 10 B", FolderPath = f23InternalB, Engine = GameEngine.System4, IsLinked = false };
    var linkA = new GameEntry { Id = "Rance10", Title = "Rance 10 Link A", FolderPath = f23LinkedA, Engine = GameEngine.System4, IsLinked = true };
    var linkB = new GameEntry { Id = "Rance10", Title = "Rance 10 Link B", FolderPath = f23LinkedB, Engine = GameEngine.System4, IsLinked = true };

    string idIntA = RuntimeInstanceIdentity.ComputeInstanceId(instA, f23Root);
    string idIntB = RuntimeInstanceIdentity.ComputeInstanceId(instB, f23Root);
    string idLinkA = RuntimeInstanceIdentity.ComputeInstanceId(linkA, f23Root);
    string idLinkB = RuntimeInstanceIdentity.ComputeInstanceId(linkB, f23Root);
    Check(idIntA == "games/Rance10-A" && idIntB == "games/Rance10-B",
        $"Internal instance IDs use relative paths ({idIntA}, {idIntB})");
    Check(idLinkA.StartsWith("linked/Rance10__", StringComparison.Ordinal) &&
          idLinkB.StartsWith("linked/Rance10__", StringComparison.Ordinal) &&
          idLinkA != idLinkB,
        "Same-name linked folders get distinct stable instance IDs");
    Check(RuntimeInstanceIdentity.GetInstanceModifierConfigPath(f23Root, idIntA) !=
          RuntimeInstanceIdentity.GetInstanceModifierConfigPath(f23Root, idIntB),
        "Distinct instances get isolated XSYS4_MOD_CONFIG_FILE paths");

    // Per-instance preference persistence & clamping
    var prefsA = new RuntimeControlPreferences
    {
        FloatingControlsEnabled = true,
        GameSpeedPercent = 999, // should clamp to 500
        System35LockMask = 0b1011,
        OverlayLeft = 120,
        OverlayTop = 88,
    };
    prefsA.Save(f23Root, idIntA);
    var reloadedA = RuntimeControlPreferences.Load(f23Root, idIntA);
    var reloadedB = RuntimeControlPreferences.Load(f23Root, idIntB);
    Check(reloadedA.FloatingControlsEnabled && reloadedA.GameSpeedPercent == 500 &&
          reloadedA.System35LockMask == 0b1011 && reloadedA.OverlayLeft == 120 && reloadedA.OverlayTop == 88,
        "Per-instance RuntimeControlPreferences persist and clamp speed to [50, 500]");
    Check(!reloadedB.FloatingControlsEnabled && reloadedB.GameSpeedPercent == 100 && reloadedB.System35LockMask == 0,
        "Instance B preferences remain isolated from Instance A");

    // EngineLauncher wires per-instance modifier config & runtime IPC env while preserving save/engine args
    string fakeBinDir = Path.Combine(root, "f23_fake_bin");
    Directory.CreateDirectory(fakeBinDir);
    await File.WriteAllBytesAsync(Path.Combine(fakeBinDir, "xsystem4.exe"), Array.Empty<byte>());
    string launchIpcDir = RuntimeInstanceIdentity.CreateLaunchIpcDirectory(f23Root, "test-launch-1");
    ProcessStartInfo f23Psi = EngineLauncher.BuildLaunchInfo(
        instA,
        new AppSettings(),
        f23Root,
        baseDir: fakeBinDir,
        ipcDirectory: launchIpcDir,
        instanceId: idIntA,
        preferences: reloadedA);
    Check(f23Psi.Environment["ALICEHUB_INSTANCE_ID"] == idIntA &&
          f23Psi.Environment["ALICEHUB_RUNTIME_IPC_DIR"] == Path.GetFullPath(launchIpcDir) &&
          f23Psi.Environment["XSYS4_MOD_CONFIG_FILE"] == RuntimeInstanceIdentity.GetInstanceModifierConfigPath(f23Root, idIntA) &&
          f23Psi.Environment["ALICEHUB_GAME_SPEED"] == "500" &&
          f23Psi.ArgumentList.Contains("--save-folder") &&
          f23Psi.ArgumentList.Contains("--save-format=rsm"),
        "EngineLauncher.BuildLaunchInfo wires per-instance runtime IPC & modifier config while keeping save compatibility");

    // Mailbox IPC round-trip with simulated engine worker
    using var ipcCts = new CancellationTokenSource(TimeSpan.FromSeconds(10));
    int simSpeed = 100;
    bool simSkip = false;
    bool simMovieActive = true;
    uint simMovieSeq = 7;
    int simLocks = 0;
    bool simRestarted = false;
    string? simLastAction = null;

    var simEngineTask = Task.Run(async () =>
    {
        string reqPath = Path.Combine(launchIpcDir, RuntimeControlClient.RequestFileName);
        string respPath = Path.Combine(launchIpcDir, RuntimeControlClient.ResponseFileName);
        string? lastId = null;
        while (!ipcCts.IsCancellationRequested)
        {
            if (File.Exists(reqPath))
            {
                try
                {
                    string raw;
                    using (var fs = new FileStream(reqPath, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete))
                    using (var sr = new StreamReader(fs, Encoding.UTF8))
                        raw = sr.ReadToEnd();
                    using var doc = System.Text.Json.JsonDocument.Parse(raw);
                    var r = doc.RootElement;
                    string id = r.GetProperty("id").GetString() ?? "";
                    string op = r.GetProperty("op").GetString() ?? "";
                    if (!string.IsNullOrEmpty(id) && id != lastId)
                    {
                        lastId = id;
                        object reply = op switch
                        {
                            "state" => new
                            {
                                id,
                                engine = "system4",
                                game = "rance10",
                                state = "{\"inGame\":true,\"turn\":3}",
                                speed = simSpeed,
                                skip = simSkip,
                                movieActive = simMovieActive,
                                movieSeq = simMovieSeq,
                                locks = simLocks,
                            },
                            "getControls" => new
                            {
                                id,
                                engine = "system4",
                                game = "rance10",
                                speed = simSpeed,
                                skip = simSkip,
                                movieActive = simMovieActive,
                                movieSeq = simMovieSeq,
                            },
                            "speed" => new { id, value = simSpeed = r.GetProperty("speed").GetInt32() },
                            "skip" => new { id, value = simSkip = r.GetProperty("enabled").GetBoolean() },
                            "skipMovie" => new { id, value = simMovieActive, movieActive = simMovieActive = false },
                            "getGameLocks" => new { id, value = simLocks },
                            "setGameLocks" => new { id, value = simLocks = r.GetProperty("mask").GetInt32() },
                            "action" => new { id, value = (simLastAction = r.GetProperty("action").GetRawText()) is not null },
                            "restart" => new { id, value = simRestarted = true },
                            _ => new { id, error = "Unsupported" },
                        };
                        string respJson = System.Text.Json.JsonSerializer.Serialize(reply);
                        string tmpResp = respPath + ".tmp";
                        await File.WriteAllTextAsync(tmpResp, respJson, Encoding.UTF8);
                        File.Move(tmpResp, respPath, overwrite: true);
                    }
                }
                catch
                {
                    // Retry on concurrent write.
                }
            }
            await Task.Delay(10);
        }
    });

    using (var client = new RuntimeControlClient(launchIpcDir, TimeSpan.FromSeconds(2)))
    {
        var snap1 = await client.GetStateAsync();
        Check(snap1 is not null && snap1.GameId == "rance10" && snap1.MovieActive && snap1.MoviePlaybackSeq == 7 && snap1.RawStateJson.Contains("\"turn\":3"),
            "RuntimeControlClient.GetStateAsync returns live VM feedback & movie state");

        var newSpeed = await client.SetSpeedAsync(250);
        Check(newSpeed == 250, "RuntimeControlClient.SetSpeedAsync updates game speed");

        var newSkip = await client.SetCtrlSkipAsync(true);
        Check(newSkip == true, "RuntimeControlClient.SetCtrlSkipAsync enables Ctrl fast-forward");

        var newLocks = await client.SetGameLocksAsync("rance10", (1 << 0) | (1 << 4));
        var readLocks = await client.GetGameLocksAsync("rance10");
        Check(newLocks == ((1 << 0) | (1 << 4)) && readLocks == ((1 << 0) | (1 << 4)),
            "RuntimeControlClient sets and reads live lock masks");

        var skipRes = await client.RequestMovieSkipAsync();
        Check(skipRes is not null && skipRes.Requested && !skipRes.MovieActive,
            "RuntimeControlClient.RequestMovieSkipAsync skips active movie");

        bool actionOk = await client.ApplySystem4ActionAsync(new Dictionary<string, object?> { ["cheatCode"] = "血量全满" });
        Check(actionOk && simLastAction is not null && simLastAction.Contains("cheatCode"),
            "RuntimeControlClient.ApplySystem4ActionAsync delivers live action payload");

        bool restartOk = await client.RestartGameAsync();
        Check(restartOk && simRestarted, "RuntimeControlClient.RestartGameAsync delivers restart request");

        // Disable all locks
        var clearedLocks = await client.SetGameLocksAsync("rance10", 0);
        Check(clearedLocks == 0, "RuntimeControlClient disables all locks cleanly");
    }

    ipcCts.Cancel();
    try { await simEngineTask; } catch { }

    // RuntimeSessionManager lifecycle: exit cleans up IPC dir & triggers SessionEnded
    var mgr = new RuntimeSessionManager();
    string? endedLaunchId = null;
    mgr.SessionEnded += (_, s) => endedLaunchId = s.LaunchId;
    var simSession = new RuntimeGameSession(
        "test-launch-1",
        idIntA,
        instA,
        f23Root,
        launchIpcDir,
        RuntimeInstanceIdentity.GetInstanceModifierConfigPath(f23Root, idIntA),
        reloadedA,
        process: null);
    mgr.RegisterSession(simSession);
    Check(mgr.GetSessionForInstance(idIntA)?.LaunchId == "test-launch-1" &&
          mgr.GetSessionForInstance(idIntB) is null,
        "RuntimeSessionManager tracks active sessions per instance without cross-instance bleed");

    Check(mgr.EndSession("test-launch-1") && endedLaunchId == "test-launch-1" &&
          !Directory.Exists(launchIpcDir) && mgr.ActiveSession is null,
        "RuntimeSessionManager cleans up stale IPC directory and clears active session on exit");

    // Catalog lookup check (core + GenericModifierRegistry System 4 / 3.5 / 3)
    Check(ModifierGameCatalog.FindByGameId("rance10")?.Locks.Count == 11 &&
          ModifierGameCatalog.FindByGameId("dohnadohna")?.Locks.Count == 8 &&
          ModifierGameCatalog.FindByGameId("evenicle")?.Locks.Count == 6 &&
          ModifierGameCatalog.FindByGameId("escalayer")?.Engine == GameEngine.System35 &&
          ModifierGameCatalog.FindByGameId("escalayer_reboot")?.Engine == GameEngine.System4 &&
          ModifierGameCatalog.FindByGameId("escalayerreboot")?.GameId == "escalayer_reboot",
        "ModifierGameCatalog covers core and extended System 4 / System 3.5 games and aliases");

    var r06Def = ModifierGameCatalog.FindByGameId("rance06");
    var ev2Def = ModifierGameCatalog.FindByGameId("evenicle2");
    var daDef = ModifierGameCatalog.FindByGameId("daiakuji");
    var r41Def = ModifierGameCatalog.FindByGameId("rance41");
    Check(ModifierGameCatalog.All.Count >= 57 &&
          r06Def is { Engine: GameEngine.System4 } && r06Def.ResourceFields.Count == 2 && r06Def.CharacterFields.Count == 13 && r06Def.CharacterBoost.Count > 0 &&
          ev2Def is { Engine: GameEngine.System4 } && ev2Def.QuickActions.Any(a => a.System4Action?.ContainsKey("exCharEdit") == true) &&
          daDef is { Engine: GameEngine.System35, UsesStringActions: true } && daDef.QuickActions.Any(a => a.System35Action == "da_gold_max") &&
          r41Def is { Engine: GameEngine.System3, UsesStringActions: true } && r41Def.QuickActions.Any(a => a.System35Action == "r41_heal"),
        "ModifierGameCatalog includes GenericModifierRegistry runtime fields, presets, and System 3/3.5/4 definitions");

    Check(ModifierGameCatalog.All.SelectMany(g => g.Locks).All(l =>
              !string.IsNullOrWhiteSpace(l.GetTitle("zh")) &&
              !string.IsNullOrWhiteSpace(l.GetTitle("en")) &&
              !string.IsNullOrWhiteSpace(l.GetTitle("ja"))) &&
          ModifierGameCatalog.All.SelectMany(g => g.QuickActions).All(a =>
              !string.IsNullOrWhiteSpace(a.GetTitle("zh")) &&
              !string.IsNullOrWhiteSpace(a.GetTitle("en")) &&
              !string.IsNullOrWhiteSpace(a.GetTitle("ja")) &&
              !string.IsNullOrWhiteSpace(a.GetDone("zh")) &&
              !string.IsNullOrWhiteSpace(a.GetDone("en")) &&
              !string.IsNullOrWhiteSpace(a.GetDone("ja"))) &&
          ModifierGameCatalog.All.SelectMany(g => g.ResourceFields.Concat(g.CharacterFields).Concat(g.SummarySpecFields)).All(f =>
              !string.IsNullOrWhiteSpace(f.GetLabel("zh")) &&
              !string.IsNullOrWhiteSpace(f.GetLabel("en")) &&
              !string.IsNullOrWhiteSpace(f.GetLabel("ja"))),
        "ModifierGameCatalog provides trilingual zh/en/ja labels for all locks, actions, and runtime fields");

    // Unified launch path: RunningGameTracker + RuntimeSessionManager + configureLaunch + refocus + busy guard
    {
        int startCalls = 0;
        int focusCalls = 0;
        string? capturedIpcEnv = null;
        string? capturedCustomEnv = null;
        Process? spawnedStub = null;
        var unifiedTracker = new RunningGameTracker(
            processStarter: psi =>
            {
                startCalls++;
                psi.Environment.TryGetValue("ALICEHUB_RUNTIME_IPC_DIR", out capturedIpcEnv);
                psi.Environment.TryGetValue("ALICEHUB_TRANSLATION_TEST", out capturedCustomEnv);
                spawnedStub = Process.Start(new ProcessStartInfo
                {
                    FileName = "cmd.exe",
                    Arguments = "/c ping -n 10 127.0.0.1 >nul",
                    UseShellExecute = false,
                    CreateNoWindow = true,
                })!;
                return spawnedStub;
            },
            windowFocuser: _ => { focusCalls++; return true; });
        var unifiedSessions = new RuntimeSessionManager();

        try
        {
            var firstLaunch = EngineLauncher.LaunchWithRuntimeSession(
                instA,
                new AppSettings(),
                f23Root,
                fakeBinDir,
                configureLaunch: psi => psi.Environment["ALICEHUB_TRANSLATION_TEST"] = "enabled",
                tracker: unifiedTracker,
                sessionManager: unifiedSessions);

            Check(!firstLaunch.FocusedExisting &&
                  startCalls == 1 &&
                  firstLaunch.RunningState.IsRunning &&
                  firstLaunch.RuntimeSession is not null &&
                  !string.IsNullOrWhiteSpace(capturedIpcEnv) &&
                  Directory.Exists(capturedIpcEnv) &&
                  capturedCustomEnv == "enabled" &&
                  unifiedSessions.GetSessionForInstance(firstLaunch.RuntimeSession.InstanceId)?.LaunchId == firstLaunch.RuntimeSession.LaunchId,
                "Unified launch registers RuntimeGameSession, injects runtime IPC dir, and preserves configureLaunch hooks");

            Check(RuntimeInstanceIdentity.ComputeInstanceId(instA, f23Root) == idIntA,
                "Recording the custom game's title key at launch preserves its data-root-relative instance ID");

            var refocusLaunch = EngineLauncher.LaunchWithRuntimeSession(
                instA,
                new AppSettings(),
                f23Root,
                fakeBinDir,
                tracker: unifiedTracker,
                sessionManager: unifiedSessions);

            Check(refocusLaunch.FocusedExisting &&
                  startCalls == 1 &&
                  focusCalls == 1 &&
                  refocusLaunch.RuntimeSession?.LaunchId == firstLaunch.RuntimeSession?.LaunchId,
                "Re-launching an already running instance focuses it without starting a second process or session");

            bool busyThrown = false;
            try
            {
                EngineLauncher.LaunchWithRuntimeSession(
                    instB,
                    new AppSettings(),
                    f23Root,
                    fakeBinDir,
                    tracker: unifiedTracker,
                    sessionManager: unifiedSessions);
            }
            catch (GameInstanceBusyException)
            {
                busyThrown = true;
            }
            Check(busyThrown && startCalls == 1,
                "Launching a different instance while another is running throws GameInstanceBusyException");

            await unifiedTracker.StopRunningAsync(TimeSpan.FromSeconds(5));
            for (int w = 0; w < 30 && unifiedSessions.ActiveSession is not null; w++)
                await Task.Delay(50);

            Check(!unifiedTracker.GetState().IsRunning &&
                  unifiedSessions.ActiveSession is null &&
                  !Directory.Exists(capturedIpcEnv!),
                "Stopping the unified process clears RunningGameTracker, RuntimeSessionManager, and IPC directory");
            Check(EngineLauncher.TryFocusRunningGame(instA, f23Root, unifiedTracker, unifiedSessions) is null &&
                  startCalls == 1 && focusCalls == 1,
                "A stale return-to-game request does not launch an unconfigured replacement after exit");
        }
        finally
        {
            try { if (spawnedStub is not null && !spawnedStub.HasExited) spawnedStub.Kill(entireProcessTree: true); } catch { }
        }
    }

    static bool HasThreeLabels(Func<string, string> label)
    {
        string[] texts = ["zh", "en", "ja"];
        return texts.Select(label).All(text => !string.IsNullOrWhiteSpace(text)) &&
            texts.Select(label).Distinct(StringComparer.Ordinal).Count() == texts.Length;
    }

    Check(ModifierGameCatalog.All.SelectMany(game => game.Locks).All(item => HasThreeLabels(item.GetTitle)) &&
          ModifierGameCatalog.All.SelectMany(game => game.QuickActions).All(item =>
              HasThreeLabels(item.GetTitle) && HasThreeLabels(item.GetDone)),
        "Every runtime lock, action and confirmation has distinct Chinese, English and Japanese text");

    var localizedSnapshot = new RuntimeLiveSnapshot("system4", "rance10",
        """{"isRance10":true,"inBattle":false,"turn":3}""", 150, true, false, 0, 0);
    Check(RuntimeControlText.FormatLiveStateSummary(localizedSnapshot, "zh").Contains("战斗中: 否") &&
          RuntimeControlText.FormatLiveStateSummary(localizedSnapshot, "en").Contains("In battle: No") &&
          RuntimeControlText.FormatLiveStateSummary(localizedSnapshot, "ja").Contains("ターン: 3") &&
          !RuntimeControlText.FormatLiveStateSummary(localizedSnapshot, "ja").Contains("isRance10") &&
          RuntimeControlText.FormatLiveStateSummary(localizedSnapshot with { RawStateJson = "invalid" }, "ja")
              .Contains("Ctrl 早送り：オン"),
        "Runtime summaries localize state, fallback and values rather than showing raw IPC keys");

    // 11. F29 & F30: Display/Rendering, Engine Capabilities, Per-Instance Overrides, Running Policy, Audio/MIDI Fallback & Diagnostics
    string f2930Root = Path.Combine(root, "f29_f30_data");
    string f2930BaseDir = Path.Combine(root, "f29_f30_app");
    string f2930EnginesDir = Path.Combine(f2930BaseDir, "engines");
    string f2930SfDir = Path.Combine(f2930EnginesDir, "share", "alicehub", "soundfonts");
    Directory.CreateDirectory(f2930Root);
    Directory.CreateDirectory(f2930SfDir);

    // Create stub engine executables and a valid bundled RIFF/sfbk SoundFont
    await File.WriteAllBytesAsync(Path.Combine(f2930EnginesDir, "xsystem4.exe"), [0x4D, 0x5A]);
    await File.WriteAllBytesAsync(Path.Combine(f2930EnginesDir, "xsystem35.exe"), [0x4D, 0x5A]);
    await File.WriteAllBytesAsync(Path.Combine(f2930EnginesDir, "system3.exe"), [0x4D, 0x5A]);
    byte[] validSf2Header = "RIFF\x24\x00\x00\x00sfbkLIST\x10\x00\x00\x00INFO"u8.ToArray();
    string bundledSf2Path = Path.Combine(f2930SfDir, "TimGM6mb.sf2");
    await File.WriteAllBytesAsync(bundledSf2Path, validSf2Header);
    string customSf2Path = Path.Combine(root, "custom_piano.sf2");
    await File.WriteAllBytesAsync(customSf2Path, validSf2Header);
    string corruptSf2Path = Path.Combine(root, "corrupt.sf2");
    await File.WriteAllBytesAsync(corruptSf2Path, "NOT_A_SOUNDFONT_FILE"u8.ToArray());

    // Create stub games for all 3 engines + two identically named external linked folders
    string f29S4Dir = Path.Combine(PortablePaths.GetGamesDirectory(f2930Root), "Sys4Game");
    string f29S35Dir = Path.Combine(PortablePaths.GetGamesDirectory(f2930Root), "Sys35Game");
    string f29S3Dir = Path.Combine(PortablePaths.GetGamesDirectory(f2930Root), "Sys3Game");
    string extA = Path.Combine(root, "extA", "SameName");
    string extB = Path.Combine(root, "extB", "SameName");
    Directory.CreateDirectory(f29S4Dir);
    Directory.CreateDirectory(f29S35Dir);
    Directory.CreateDirectory(f29S3Dir);
    Directory.CreateDirectory(extA);
    Directory.CreateDirectory(extB);
    await File.WriteAllBytesAsync(Path.Combine(f29S4Dir, "game.ain"), binaryPayload);
    await File.WriteAllTextAsync(Path.Combine(f29S35Dir, "gameSA.ald"), "ald");
    byte[] validSys3Disk = new byte[512];
    validSys3Disk[0] = 0x01;
    validSys3Disk[2] = 0x02;
    await File.WriteAllBytesAsync(Path.Combine(f29S3Dir, "ADISK.DAT"), validSys3Disk);
    await File.WriteAllBytesAsync(Path.Combine(extA, "game.ain"), binaryPayload);
    await File.WriteAllBytesAsync(Path.Combine(extB, "game.ain"), binaryPayload);

    var f29Sys4 = new GameEntry { Id = "Sys4Game", Title = "Sys4Game", FolderPath = f29S4Dir, Engine = GameEngine.System4 };
    var f29Sys35 = new GameEntry { Id = "Sys35Game", Title = "Sys35Game", FolderPath = f29S35Dir, Engine = GameEngine.System35 };
    var f29Sys3 = new GameEntry { Id = "Sys3Game", Title = "Sys3Game", FolderPath = f29S3Dir, Engine = GameEngine.System3 };
    var f29LinkedA = new GameEntry { Id = "SameName", Title = "SameName A", FolderPath = extA, Engine = GameEngine.System4, IsLinked = true };
    var f29LinkedB = new GameEntry { Id = "SameName", Title = "SameName B", FolderPath = extB, Engine = GameEngine.System4, IsLinked = true };

    // 11a. Engine capabilities matrix & unsupported item reasons
    EngineDisplayAudioCapabilities capS4 = DisplayAudioSettings.GetCapabilities(GameEngine.System4);
    EngineDisplayAudioCapabilities capS35 = DisplayAudioSettings.GetCapabilities(GameEngine.System35);
    EngineDisplayAudioCapabilities capS3 = DisplayAudioSettings.GetCapabilities(GameEngine.System3);
    Check(capS4.SupportsLaunchFullscreen && capS4.SupportsTargetFps && capS4.SupportsVsyncOverride && !capS4.SupportsRenderer2D && capS4.SupportsAudioDriver && !capS4.SupportsMidiSoundFont,
        "F29/F30 capabilities for System 4 enable launch fullscreen/FPS/VSync/audio and disable 2D renderer and MIDI/SoundFont");
    Check(capS35.SupportsLaunchFullscreen && capS35.SupportsTargetFps && capS35.SupportsVsyncOverride && capS35.SupportsRenderer2D && capS35.SupportsAudioDriver && capS35.SupportsMidiSoundFont,
        "F29/F30 capabilities for System 3.5 enable fullscreen, FPS, VSync, 2D renderer, audio, and MIDI/SoundFont");
    Check(capS3.SupportsLaunchFullscreen && capS3.SupportsTargetFps && !capS3.SupportsVsyncOverride && capS3.SupportsRenderer2D && capS3.SupportsAudioDriver && !capS3.SupportsMidiSoundFont,
        "F29/F30 capabilities for System 3 enable launch fullscreen/FPS/2D renderer/audio and disable VSync override and MIDI/SoundFont");
    Check(!string.IsNullOrWhiteSpace(capS4.GetUnsupportedReason("renderer2d", "zh")) &&
          !string.IsNullOrWhiteSpace(capS3.GetUnsupportedReason("vsync", "en")) &&
          !string.IsNullOrWhiteSpace(capS4.GetUnsupportedReason("midi", "ja")),
        "F29/F30 unsupported capability reasons are localized in zh/en/ja");

    // 11b. Shared InstanceId isolation (local vs same-name linked folders)
    string f29LocalKey = DisplayAudioSettings.ResolveInstanceKey(f29Sys4, f2930Root);
    string linkedKeyA = DisplayAudioSettings.ResolveInstanceKey(f29LinkedA, f2930Root);
    string linkedKeyB = DisplayAudioSettings.ResolveInstanceKey(f29LinkedB, f2930Root);
    Check(f29LocalKey == "games/Sys4Game", $"Local InstanceKey uses relative path (got '{f29LocalKey}')");
    Check(linkedKeyA.StartsWith("linked/SameName__", StringComparison.Ordinal) &&
          linkedKeyB.StartsWith("linked/SameName__", StringComparison.Ordinal) &&
          linkedKeyA != linkedKeyB,
        "Same-name linked folders get distinct linked/<name>__<sha256-12> InstanceKeys");

    // 11c. Settings persistence & normalization across Save/Load
    var f29Settings = new AppSettings
    {
        TargetFps = 90,
        VsyncMode = "off",
        Renderer2D = "direct3d11",
        Fullscreen = true,
        AudioDriver = "wasapi",
        AutoFallbackToDummyAudio = true,
        MidiMode = "soundfont",
        CustomSoundFontPath = customSf2Path,
    };
    f29Settings.GameDisplayAudioOverrides[f29LocalKey] = new GameDisplayAudioOverride
    {
        TargetFps = 120,
        VsyncMode = "on",
        AudioDriver = "directsound",
    };
    f29Settings.Save(f2930Root);
    AppSettings f29Reloaded = AppSettings.Load(f2930Root);
    Check(f29Reloaded.TargetFps == 90 &&
          f29Reloaded.VsyncMode == "off" &&
          f29Reloaded.Renderer2D == "direct3d11" &&
          f29Reloaded.Fullscreen &&
          f29Reloaded.AudioDriver == "wasapi" &&
          f29Reloaded.MidiMode == "soundfont" &&
          f29Reloaded.CustomSoundFontPath == customSf2Path &&
          f29Reloaded.GameDisplayAudioOverrides.TryGetValue(f29LocalKey, out GameDisplayAudioOverride? s4Ov) &&
          s4Ov.TargetFps == 120 && s4Ov.VsyncMode == "on" && s4Ov.AudioDriver == "directsound",
        "F29/F30 global and per-instance settings persist cleanly across Save/Load");

    // Corrupt/invalid values normalize safely
    var badSettings = new AppSettings
    {
        TargetFps = 777,
        VsyncMode = "bogus",
        Renderer2D = "vulkan-invalid",
        AudioDriver = "invalid-drv",
        MidiMode = "invalid-midi",
    };
    badSettings.Normalize();
    Check(badSettings.TargetFps == 60 && badSettings.VsyncMode == "auto" &&
          badSettings.Renderer2D == "auto" && badSettings.AudioDriver == "auto" && badSettings.MidiMode == "auto",
        "Invalid F29/F30 setting values normalize safely to defaults");

    try
    {
        // 11d. Launch args & env with active audio device present
        AudioDiagnostics.ProbeOverride = () => new AudioEnvironmentSnapshot(
            [new AudioOutputDeviceInfo(0, "Speakers (Realtek Audio)", 2)],
            DateTimeOffset.UtcNow);

        ProcessStartInfo psiS4 = EngineLauncher.BuildLaunchInfo(f29Sys4, f29Reloaded, f2930Root, f2930BaseDir, out ResolvedDisplayAudioConfig resS4);
        Check(psiS4.Environment["ALICEHUB_TARGET_FPS"] == "120" &&
              psiS4.Environment["ALICEHUB_FORCE_VSYNC"] == "on" &&
              psiS4.Environment["ALICEHUB_FULLSCREEN"] == "1" &&
              psiS4.Environment["SDL_AUDIODRIVER"] == "directsound" &&
              !psiS4.Environment.ContainsKey("ALICEHUB_2D_RENDERER") &&
              !psiS4.Environment.ContainsKey("SDL_RENDER_DRIVER") &&
              psiS4.ArgumentList.Contains("--fullscreen") &&
              !psiS4.ArgumentList.Contains("-fullscreen") &&
              !psiS4.ArgumentList.Contains("-Me") &&
              resS4.EffectiveFullscreen &&
              resS4.HasInstanceOverride,
            "System 4 applies launch fullscreen (--fullscreen + ALICEHUB_FULLSCREEN=1) and per-instance FPS/VSync/AudioDriver while omitting 2D-renderer/MIDI");

        ProcessStartInfo psiS35 = EngineLauncher.BuildLaunchInfo(f29Sys35, f29Reloaded, f2930Root, f2930BaseDir, out ResolvedDisplayAudioConfig resS35);
        Check(psiS35.Environment["ALICEHUB_TARGET_FPS"] == "90" &&
              psiS35.Environment["ALICEHUB_FORCE_VSYNC"] == "off" &&
              psiS35.Environment["SDL_RENDER_VSYNC"] == "0" &&
              psiS35.Environment["ALICEHUB_FULLSCREEN"] == "1" &&
              psiS35.Environment["ALICEHUB_2D_RENDERER"] == "direct3d11" &&
              psiS35.Environment["SDL_RENDER_DRIVER"] == "direct3d11" &&
              psiS35.Environment["SDL_AUDIODRIVER"] == "wasapi" &&
              psiS35.Environment["XSYSTEM35_SOUNDFONT"] == Path.GetFullPath(customSf2Path) &&
              psiS35.ArgumentList.Contains("-renderer") && psiS35.ArgumentList.Contains("direct3d11") &&
              psiS35.ArgumentList.Contains("-fullscreen") &&
              psiS35.ArgumentList.Contains("-Me") &&
              !resS35.HasFallbacks,
            "System 3.5 applies FPS, VSync, 2D renderer, fullscreen, WASAPI audio, and custom RIFF/sfbk SoundFont (-Me)");

        ProcessStartInfo psiS3 = EngineLauncher.BuildLaunchInfo(f29Sys3, f29Reloaded, f2930Root, f2930BaseDir, out ResolvedDisplayAudioConfig resS3);
        Check(psiS3.Environment["ALICEHUB_TARGET_FPS"] == "90" &&
              psiS3.Environment["ALICEHUB_FULLSCREEN"] == "1" &&
              psiS3.Environment["ALICEHUB_2D_RENDERER"] == "direct3d11" &&
              psiS3.Environment["SDL_RENDER_DRIVER"] == "direct3d11" &&
              psiS3.Environment["SDL_AUDIODRIVER"] == "wasapi" &&
              !psiS3.Environment.ContainsKey("ALICEHUB_FORCE_VSYNC") &&
              !psiS3.ArgumentList.Contains("-fullscreen") &&
              !psiS3.ArgumentList.Contains("-Me") &&
              resS3.EffectiveFullscreen,
            "System 3 applies launch fullscreen (ALICEHUB_FULLSCREEN=1), FPS, 2D renderer, and audio driver while omitting unsupported VSync/MIDI overrides");

        // Verify disabling fullscreen per-instance suppresses fullscreen flags/env on System 4 and System 3
        f29Reloaded.GameDisplayAudioOverrides[f29LocalKey] = new GameDisplayAudioOverride { Fullscreen = false };
        ProcessStartInfo psiS4Windowed = EngineLauncher.BuildLaunchInfo(f29Sys4, f29Reloaded, f2930Root, f2930BaseDir, out ResolvedDisplayAudioConfig resS4Win);
        Check(!resS4Win.EffectiveFullscreen &&
              !psiS4Windowed.ArgumentList.Contains("--fullscreen") &&
              !psiS4Windowed.Environment.ContainsKey("ALICEHUB_FULLSCREEN"),
            "System 4 per-instance Fullscreen=false override omits --fullscreen and ALICEHUB_FULLSCREEN");
        f29Reloaded.Fullscreen = false;
        ProcessStartInfo psiS3Windowed = EngineLauncher.BuildLaunchInfo(f29Sys3, f29Reloaded, f2930Root, f2930BaseDir, out ResolvedDisplayAudioConfig resS3Win);
        Check(!resS3Win.EffectiveFullscreen &&
              !psiS3Windowed.Environment.ContainsKey("ALICEHUB_FULLSCREEN"),
            "System 3 with Fullscreen=false omits ALICEHUB_FULLSCREEN");
        f29Reloaded.Fullscreen = true;
        f29Reloaded.GameDisplayAudioOverrides[f29LocalKey] = new GameDisplayAudioOverride
        {
            TargetFps = 120,
            VsyncMode = "on",
            AudioDriver = "directsound",
        };

        // 11e. F29 Running-game policy: detects settings drift while game is running
        EngineLauncher.RegisterRunningLaunchForPolicy(
            new ActiveRunningLaunch(f29Sys35, resS35.InstanceKey, 4242, resS35, DateTimeOffset.UtcNow));
        Check(!EngineLauncher.HasDisplayAudioSettingsDrift(f29Reloaded, f2930Root, f2930BaseDir),
            "Running-game policy reports no drift before settings change");
        f29Reloaded.TargetFps = 30;
        Check(EngineLauncher.HasDisplayAudioSettingsDrift(f29Reloaded, f2930Root, f2930BaseDir),
            "Running-game policy detects TargetFps change while game is running");
        f29Reloaded.TargetFps = 90;
        Check(!EngineLauncher.HasDisplayAudioSettingsDrift(f29Reloaded, f2930Root, f2930BaseDir),
            "Running-game policy clears drift when settings match launched config");
        EngineLauncher.ClearRunningLaunchForPolicy();

        // 11f. F30 No-sound-card fallback + corrupt custom SF2 fallback + diagnostics persistence
        AudioDiagnostics.ProbeOverride = () => new AudioEnvironmentSnapshot([], DateTimeOffset.UtcNow);
        f29Reloaded.CustomSoundFontPath = corruptSf2Path;
        ProcessStartInfo psiFallback = EngineLauncher.BuildLaunchInfo(f29Sys35, f29Reloaded, f2930Root, f2930BaseDir, out ResolvedDisplayAudioConfig resFallback);
        Check(psiFallback.Environment["SDL_AUDIODRIVER"] == "dummy" &&
              psiFallback.Environment["XSYSTEM35_SOUNDFONT"] == Path.GetFullPath(bundledSf2Path) &&
              psiFallback.ArgumentList.Contains("-Me") &&
              resFallback.HasFallbacks &&
              resFallback.FallbackReasons.Count >= 2,
            "No-sound-card falls back to dummy audio driver and corrupt custom SF2 falls back to bundled TimGM6mb.sf2");

        EngineLaunchDiagnostics? savedDiag = EngineLaunchDiagnostics.LoadLast(f2930Root);
        Check(savedDiag is not null &&
              savedDiag.EffectiveAudioDriver == "dummy" &&
              savedDiag.RequestedAudioDriver == "wasapi" &&
              savedDiag.DetectedAudioDeviceCount == 0 &&
              savedDiag.EffectiveSoundFontPath == Path.GetFullPath(bundledSf2Path) &&
              savedDiag.FallbackReasons.Count >= 2,
            "EngineLaunchDiagnostics persists and reloads recorded effective config and fallback reasons");

        // 11g. F30 Device hot-plug recovery & MIDI disabled (-M0)
        AudioDiagnostics.ProbeOverride = () => new AudioEnvironmentSnapshot(
            [new AudioOutputDeviceInfo(0, "USB DAC Headset", 2)],
            DateTimeOffset.UtcNow);
        f29Reloaded.MidiMode = DisplayAudioSettings.MidiDisabled;
        f29Reloaded.CustomSoundFontPath = null;
        ProcessStartInfo psiHotplug = EngineLauncher.BuildLaunchInfo(f29Sys35, f29Reloaded, f2930Root, f2930BaseDir, out ResolvedDisplayAudioConfig resHotplug);
        Check(psiHotplug.Environment["SDL_AUDIODRIVER"] == "wasapi" &&
              !psiHotplug.Environment.ContainsKey("XSYSTEM35_SOUNDFONT") &&
              psiHotplug.ArgumentList.Contains("-M0") &&
              !psiHotplug.ArgumentList.Contains("-Me") &&
              !resHotplug.HasFallbacks,
            "Device hot-plug restores requested WASAPI driver and MIDI disabled passes -M0 without XSYSTEM35_SOUNDFONT");
    }
    finally
    {
        AudioDiagnostics.ProbeOverride = null;
        EngineLauncher.ClearRunningLaunchForPolicy();
    }
    // 12. Legacy ext/<name>__<hash> -> linked/<name>__<hash> local upgrade compatibility & junction real-path lock
    string upgradeRoot = Path.Combine(root, "upgrade-compat");
    string upgradeExternal = Path.Combine(root, "upgrade-external", "RanceX");
    Directory.CreateDirectory(upgradeExternal);
    File.WriteAllText(Path.Combine(upgradeExternal, "System40.ini"), "GameName = \"RanceX\"\n");
    File.WriteAllBytes(Path.Combine(upgradeExternal, "RanceX.ain"), [0x41, 0x49, 0x4E, 0x30]);
    Directory.CreateDirectory(Path.Combine(upgradeExternal, "SaveData"));
    File.WriteAllBytes(Path.Combine(upgradeExternal, "SaveData", "slot01.asd"), [1, 2, 3, 4]);

    GameEntry linkedUpgrade = await GameImporter.ImportFolderAsync(upgradeRoot, upgradeExternal, linkWithJunction: true);
    string newLinkedId = GameInstanceIdentity.ResolveInstanceId(linkedUpgrade, upgradeRoot);
    Check(GameInstanceIdentity.TryGetLegacyExternalInstanceId(newLinkedId, out string legacyExtId) &&
          legacyExtId.StartsWith("ext/", StringComparison.OrdinalIgnoreCase),
        "Upgrade compat computes matching legacy ext/ alias for linked instance");

    var legacySettings = new AppSettings();
    legacySettings.SetSelectedInstanceId("rancex", legacyExtId);
    legacySettings.PerGameEncodings[legacyExtId] = "gbk";
    legacySettings.PerGameFontScales[legacyExtId] = 135;
    legacySettings.Save(upgradeRoot);
    AppSettings migratedSettings = AppSettings.Load(upgradeRoot);
    Check(string.Equals(migratedSettings.GetSelectedInstanceId("rancex"), newLinkedId, StringComparison.OrdinalIgnoreCase) &&
          migratedSettings.PerGameEncodings.TryGetValue(newLinkedId, out string? migratedEnc) && migratedEnc == "gbk" &&
          migratedSettings.PerGameFontScales.TryGetValue(newLinkedId, out int migratedScale) && migratedScale == 135,
        "Upgrade compat migrates legacy ext/ selection, encoding, and font scale to linked/ key without losing settings");

    // Junction and its real target directory must mutually exclude mutations in RunningGameTracker
    var junctionTracker = new RunningGameTracker();
    using (IDisposable jLock = junctionTracker.AcquireMutationLock(newLinkedId, linkedUpgrade.FolderPath, null, "save-restore"))
    {
        bool realPathBlocked = !junctionTracker.TryAcquireMutationLock(
            "other-instance", out IDisposable? conflicting, upgradeExternal, null, "mod-install");
        conflicting?.Dispose();
        Check(realPathBlocked, "RunningGameTracker enforces mutual exclusion between a junction and its real target path");
    }

    // Read-only library without .staging must not throw in RecoverInterruptedReinstalls
    string noStagingRoot = Path.Combine(root, "no-staging-lib");
    Directory.CreateDirectory(noStagingRoot);
    Check(BinaryInstaller.RecoverInterruptedReinstalls(noStagingRoot) == 0 &&
          !Directory.Exists(Path.Combine(noStagingRoot, ".staging")),
        "RecoverInterruptedReinstalls does not create .staging when absent");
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

Console.WriteLine("ALL WINUI CORE OPS TESTS PASSED (binary install, junction delete, >2GiB + zip, save rollback & migration, game detection, online catalog/manifest, fonts/encoding/MIDI/engine launch, update check, WebDAV sync)");
return 0;

async Task TestAppUpdaterAsync()
{
    string updateRoot = Path.Combine(root, "app_update");
    string installDir = Path.Combine(updateRoot, "Alice Hub");
    string dataRoot = Path.Combine(installDir, "Profiles", "アリス's Data");
    Directory.CreateDirectory(dataRoot);
    File.WriteAllText(PortablePaths.GetSettingsPath(dataRoot), """{"theme":"dark"}""");
    AppSettings settings = AppSettings.Load(dataRoot);
    Check(!settings.OnlineFeaturesEnabled && settings.AutoCheckUpdates && settings.IgnoredUpdateTag is null,
        "Old settings require online consent and keep startup update defaults");
    File.WriteAllText(PortablePaths.GetSettingsPath(dataRoot), """{"onlineFeaturesEnabled":true}""");
    settings = AppSettings.Load(dataRoot);
    Check(!settings.OnlineFeaturesEnabled, "Legacy online preference is not agreement");
    Check(!OnlineInstallConsent.ApplyDecision(settings, dataRoot, agreed: false) &&
        !AppSettings.Load(dataRoot).OnlineFeaturesEnabled, "Dismissal leaves online features off");
    Check(OnlineInstallConsent.ApplyDecision(settings, dataRoot, agreed: true) &&
        AppSettings.Load(dataRoot).OnlineFeaturesEnabled, "Explicit agreement enables and persists online features");
    try
    {
        OnlineInstallConsent.ApplyDecision(settings, Path.Combine(dataRoot, "missing"), agreed: false);
        Check(false, "Consent save failure surfaced");
    }
    catch (DirectoryNotFoundException)
    {
        Check(settings.OnlineFeaturesEnabled, "Consent save failure restores the previous decision");
    }
    Check(!OnlineInstallConsent.ApplyDecision(settings, dataRoot, agreed: false) &&
        !AppSettings.Load(dataRoot).OnlineFeaturesEnabled, "Turning off revokes consent");
    foreach (var (language, title, agree, cancel, heading) in new[]
    {
        ("en", "Disclaimer & Terms of Use", "Read & Agree", "Cancel", "Article 1"),
        ("zh", "免责声明与使用条款", "已阅读并同意", "取消", "第一条"),
        ("ja", "免責事項および利用規約", "同意して有効化", "キャンセル", "第1条"),
    })
    {
        OnlineInstallAgreementContent agreement = OnlineInstallConsent.GetAgreementContent(language);
        Check(agreement.Title == title && agreement.AgreeButtonText == agree &&
            agreement.DeclineButtonText == cancel && agreement.Body.Contains(heading),
            $"Android online agreement copy in {language}");
    }
    Check(OnlineInstallConsent.GetAgreementContent(null) ==
        OnlineInstallConsent.GetAgreementContent(Strings.ResolveLanguage(null)), "Missing language uses application language resolution");
    settings.AutoCheckUpdates = false;
    settings.IgnoredUpdateTag = "v2";
    settings.Save(dataRoot);
    settings = AppSettings.Load(dataRoot);
    Check(!settings.OnlineFeaturesEnabled && !settings.AutoCheckUpdates && settings.IgnoredUpdateTag == "v2",
        "Online, auto-check and ignored version settings round-trip");

    byte[] zip = CreateUpdateZip(
        ("AliceHub/AliceHub.exe", "new launcher"),
        ("AliceHub/engines/xsystem4.exe", "new engine"),
        ("AliceHub/AliceHub-data/settings.json", "must not overwrite"),
        ("AliceHub/AliceHub-data/games/injected.ain", "must not install"),
        ("AliceHub/SaveData/new.asd", "must not install"),
        ("AliceHub/GAMES/manual.ain", "must not overwrite"),
        ("AliceHub/Profiles/アリス's Data/account.txt", "must not overwrite"),
        ("AliceHub/Profiles/a.dat", "unprotected sibling"));
    string sha = Convert.ToHexString(SHA256.HashData(zip));
    const string assetName = "AliceHub-v2-windows-x86_64.zip";
    const string notes = "\r\n## What’s new\r\n\r\n\r\n - [Engine fixes](https://example.test)\r\n* More\n ";
    string MakeReleaseJson(string asset, string? title = "AliceHub 2.0", string? body = notes, string? digest = null, string? downloadUrl = null) =>
        JsonSerializer.Serialize(new
        {
            tag_name = "v2", name = title, body,
            assets = new[]
            {
                new
                {
                    name = asset,
                    size = zip.Length,
                    browser_download_url = downloadUrl ?? $"https://github.com/TomorrowX6/AliceHub/releases/download/v2/{assetName}",
                    digest,
                }
            },
        });

    UpdateReleaseInfo release = UpdateChecker.ParseLatestReleaseJson(MakeReleaseJson(assetName, digest: $"sha256:{sha}"))!;
    Check(release.Title == "AliceHub 2.0" && release.Notes == notes.Trim() && release.Sha256 == sha,
        "Update release parses name, trimmed notes and SHA-256");
    UpdateReleaseInfo fallback = UpdateChecker.ParseLatestReleaseJson(MakeReleaseJson(assetName, null, null, "sha256:invalid"))!;
    Check(fallback.Title == "AliceHub v2" && fallback.Notes == "" && fallback.Sha256 is null,
        "Update release handles missing metadata and invalid digest");
    foreach (string unsafeName in new[] { "../" + assetName, "dir\\" + assetName, ".." + assetName, "/" + assetName })
        Check(UpdateChecker.ParseLatestReleaseJson(MakeReleaseJson(unsafeName)) is null, $"Unsafe release asset is rejected: {unsafeName}");
    var available = new UpdateCheckResult(true, new string('a', 40), release, UpdateCheckStatus.UpdateAvailable);
    Check(UpdateChecker.ShouldNotifyUpdate(available, null)
        && !UpdateChecker.ShouldNotifyUpdate(available, "V2")
        && !UpdateChecker.ShouldNotifyUpdate(available with { LatestRelease = null }, null)
        && !UpdateChecker.ShouldNotifyUpdate(available with { UpdateAvailable = false }, null),
        "Update notification respects availability, release metadata and case-insensitive ignored tag");
    Check(UpdateChecker.FormatReleaseNotes(notes) == "What’s new\n\n• Engine fixes\n• More"
        && UpdateChecker.FormatReleaseNotes(null) == "" && UpdateChecker.FormatReleaseNotes("  \r\n") == "",
        "Release notes are formatted for plain-text display");

    using var http = new HttpClient(new TestUpdateHandler(zip, request =>
        Check(request.Headers.UserAgent.ToString() == "AliceHub-WinUI/1.0", "Update request sends the AliceHub user agent")));
    const string setupName = "AliceHub-v2-windows-x86_64-setup.exe";
    var setupAsset = new
    {
        name = setupName, size = zip.Length, digest = $"sha256:{sha}",
        browser_download_url = $"https://github.com/TomorrowX6/AliceHub/releases/download/v2/{setupName}",
    };
    string SetupJson(params object[] assets) => JsonSerializer.Serialize(new { tag_name = "v2", assets });
    var setup = UpdateChecker.ParseLatestReleaseJson(SetupJson(setupAsset))!;
    Check(setup.AssetName == setupName && UpdateChecker.ParseLatestReleaseJson(SetupJson(
        new { name = assetName, browser_download_url = release.DownloadUrl }, setupAsset))?.AssetName == setupName,
        "EXE-only and mixed releases select the Windows installer");
    string downloaded = await AppUpdater.DownloadInstallerAsync(http, setup);
    Check(File.ReadAllBytes(downloaded).SequenceEqual(zip), "Verified installer is staged without ZIP extraction");
    Directory.Delete(Path.GetDirectoryName(downloaded)!, true);
    foreach (var invalid in new[] { setup with { Sha256 = null }, setup with { Sha256 = "" }, setup with { Sha256 = new string('0', 64) },
        setup with { SizeBytes = zip.Length + 1 }, setup with { DownloadUrl = release.DownloadUrl } })
    {
        bool rejected = false;
        try { await AppUpdater.DownloadInstallerAsync(http, invalid); }
        catch (InvalidDataException) { rejected = true; }
        Check(rejected, "Reject installer with missing or incorrect digest, size, or URL");
    }
    StagedAppUpdate staged = await AppUpdater.DownloadAndStageUpdateAsync(http, release, dataRoot);
    Check(File.ReadAllBytes(staged.ZipPath).SequenceEqual(zip) && !File.Exists(staged.ZipPath + ".part")
        && staged.ExtractedRoot == Path.Combine(staged.StagingRoot, "extracted", "AliceHub"),
        "ZIP is published and a wrapped payload root resolved");
    byte[] flatZip = CreateUpdateZip(("AliceHub.exe", "flat launcher"));
    string flatSha = Convert.ToHexString(SHA256.HashData(flatZip));
    using var flatHttp = new HttpClient(new TestUpdateHandler(flatZip));
    StagedAppUpdate flat = await AppUpdater.DownloadAndStageUpdateAsync(flatHttp,
        release with
        {
            TagName = "flat",
            DownloadUrl = $"https://store.000.moe/releases/{assetName}",
            SizeBytes = 0,
            Sha256 = flatSha,
        }, dataRoot);
    Check(flat.ExtractedRoot == Path.Combine(flat.StagingRoot, "extracted"), "Flat update payload is resolved from trusted store mirror with verified SHA-256");
    await CheckRejectedAsync("missing-sha", zip, explicitSha256: null, useExplicitSha: true);
    await CheckRejectedAsync("blank-sha", zip, explicitSha256: "   ", useExplicitSha: true);
    await CheckRejectedAsync("bad-sha", zip, explicitSha256: new string('0', 64), useExplicitSha: true);
    await CheckRejectedAsync("untrusted-host", zip, downloadUrl: $"https://example.test/{assetName}");
    await CheckRejectedAsync("untrusted-repo", zip, downloadUrl: $"https://github.com/EvilOrg/AliceHub/releases/download/v2/{assetName}");
    await CheckRejectedAsync("http-downgrade", zip, downloadUrl: $"http://github.com/TomorrowX6/AliceHub/releases/download/v2/{assetName}");
    await CheckRejectedAsync("mirror-lookalike", zip, downloadUrl: $"https://store.000.moe.evil.test/releases/{assetName}");
    await CheckRejectedAsync("bad-size", zip, size: zip.Length + 1);
    await CheckRejectedAsync("empty", []);
    await CheckRejectedAsync("zip-slip", CreateUpdateZip(("AliceHub.exe", "launcher"), ("dir/../../escaped.txt", "bad")));
    await CheckRejectedAsync("rooted-zip", CreateUpdateZip(("C:/outside.txt", "bad")));
    await CheckRejectedAsync("no-launcher", CreateUpdateZip(("engines/xsystem4.exe", "engine only")));

    string[] protectedFiles =
    [
        "AliceHub-data/settings.json", "AliceHub-data/games/local/SaveData/slot.0", "AliceHub-data/backups/local.zip",
        "games/manual.ain", "backups/manual.zip", "saves/old.0", "SaveData/old.asd", "settings.json",
        "Profiles/アリス's Data/account.txt",
    ];
    foreach (string path in protectedFiles)
        WriteInstallFile(path, path);
    WriteInstallFile("AliceHub.exe", "old launcher");
    WriteInstallFile("engines/xsystem4.exe", "old engine");
    WriteInstallFile("legacy-notes.txt", "unrelated file");
    AppUpdater.ApplyStagedUpdateToDirectory(staged.ExtractedRoot, installDir, dataRoot);
    Check(File.ReadAllText(Path.Combine(installDir, "AliceHub.exe")) == "new launcher"
        && File.ReadAllText(Path.Combine(installDir, "engines", "xsystem4.exe")) == "new engine"
        && File.ReadAllText(Path.Combine(installDir, "Profiles", "a.dat")) == "unprotected sibling"
        && File.ReadAllText(Path.Combine(installDir, "legacy-notes.txt")) == "unrelated file",
        "Apply updates the launcher and native engine, adds assets and leaves unrelated files");
    Check(protectedFiles.All(path => File.ReadAllText(Path.Combine(installDir, path)) == path)
        && !File.Exists(Path.Combine(installDir, "AliceHub-data", "games", "injected.ain"))
        && !File.Exists(Path.Combine(installDir, "SaveData", "new.asd")),
        "Apply preserves all protected settings, games, saves, backups and the custom data root");

    File.WriteAllText(Path.Combine(flat.ExtractedRoot, "z-conflict"), "cannot replace directory");
    Directory.CreateDirectory(Path.Combine(installDir, "z-conflict"));
    bool rolledBack = false;
    try { AppUpdater.ApplyStagedUpdateToDirectory(flat.ExtractedRoot, installDir, dataRoot); }
    catch (IOException) { rolledBack = true; }
    Check(rolledBack && File.ReadAllText(Path.Combine(installDir, "AliceHub.exe")) == "new launcher"
        && !Directory.EnumerateDirectories(installDir, ".alicehub-rollback-*").Any(),
        "Copy conflict rolls back and preserves the installed launcher");

    string scriptPath = AppUpdater.CreateWindowsUpdateScript(staged, installDir, dataRoot, Environment.ProcessId);
    string script = File.ReadAllText(scriptPath);
    int catchIndex = script.IndexOf("catch {", StringComparison.Ordinal);
    int throwIndex = catchIndex >= 0 ? script.IndexOf("throw $failure", catchIndex, StringComparison.Ordinal) : -1;
    string catchBody = catchIndex >= 0 && throwIndex > catchIndex ? script[catchIndex..throwIndex] : "";
    Check(Path.GetDirectoryName(scriptPath) == staged.StagingRoot
        && new[] { "AliceHub-data", "games", "backups", "saves", "SaveData", "settings.json" }.All(n => script.Contains($"'{n}'"))
        && script.Contains(Path.GetRelativePath(installDir, dataRoot).Replace("'", "''"))
        && script.Contains("WaitForExit(30000)") && script.Contains("Start-Process -FilePath (Join-Path $installDir 'AliceHub.exe')")
        && catchBody.Contains("Start-Process -FilePath $exePath -WorkingDirectory $installDir")
        && catchBody.Contains("update-error.log"),
        "PowerShell updater contains preserved paths, process wait, relaunch, and rollback recovery relaunch");

    async Task CheckRejectedAsync(string tag, byte[] body, long size = 0, string? explicitSha256 = null, bool useExplicitSha = false, string? downloadUrl = null)
    {
        using var invalidHttp = new HttpClient(new TestUpdateHandler(body));
        bool rejected = false;
        string? sha256 = useExplicitSha ? explicitSha256 : Convert.ToHexString(SHA256.HashData(body));
        try
        {
            await AppUpdater.DownloadAndStageUpdateAsync(invalidHttp,
                release with { TagName = tag, SizeBytes = size, Sha256 = sha256, DownloadUrl = downloadUrl ?? release.DownloadUrl }, dataRoot);
        }
        catch (InvalidDataException)
        {
            rejected = true;
        }
        Check(rejected && !Directory.Exists(Path.Combine(dataRoot, ".staging", "app-update", tag)),
            $"Updater rejects {tag} and removes the incomplete stage");
    }

    void WriteInstallFile(string path, string contents)
    {
        string file = Path.Combine(installDir, path);
        Directory.CreateDirectory(Path.GetDirectoryName(file)!);
        File.WriteAllText(file, contents);
    }
}

static byte[] CreateUpdateZip(params (string Path, string Contents)[] files)
{
    using var destination = new MemoryStream();
    using (var archive = new ZipArchive(destination, ZipArchiveMode.Create, leaveOpen: true))
    {
        foreach (var (path, contents) in files)
        {
            using var writer = new StreamWriter(archive.CreateEntry(path).Open());
            writer.Write(contents);
        }
    }
    return destination.ToArray();
}

sealed class TestUpdateHandler(byte[] body, Action<HttpRequestMessage>? inspect = null) : HttpMessageHandler
{
    protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken)
    {
        inspect?.Invoke(request);
        return Task.FromResult(new HttpResponseMessage(HttpStatusCode.OK) { Content = new ByteArrayContent(body) });
    }
}

static class NtfsSparseHelper
{
    private const uint FsctlSetSparse = 0x000900C4;

    [System.Runtime.InteropServices.DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool DeviceIoControl(
        Microsoft.Win32.SafeHandles.SafeFileHandle hDevice,
        uint dwIoControlCode,
        nint lpInBuffer,
        uint nInBufferSize,
        nint lpOutBuffer,
        uint nOutBufferSize,
        out uint lpBytesReturned,
        nint lpOverlapped);

    public static void TrySetSparse(Microsoft.Win32.SafeHandles.SafeFileHandle handle)
    {
        if (!OperatingSystem.IsWindows())
            return;
        _ = DeviceIoControl(handle, FsctlSetSparse, 0, 0, 0, 0, out _, 0);
    }
}
