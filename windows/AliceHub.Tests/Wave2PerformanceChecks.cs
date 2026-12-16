using System.Collections.Concurrent;
using System.IO.Compression;
using System.Net;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using AliceHub.Core;

internal static class Wave2PerformanceChecks
{
    public static async Task RunAsync(string root, Action<bool, string> check)
    {
        string workRoot = Directory.CreateDirectory(Path.Combine(root, "wave2-perf")).FullName;

        await RunOnlineTransferChecksAsync(Path.Combine(workRoot, "online-transfer"), check);
        await RunVerifiedStagingChecksAsync(Path.Combine(workRoot, "verified-staging"), check);
        await RunLibraryScanAndRunningStateChecksAsync(Path.Combine(workRoot, "library-scan"), check);
        await RunOverlayHardLinkChecksAsync(Path.Combine(workRoot, "overlay-hardlink"), check);
        await RunGameImporterChecksAsync(Path.Combine(workRoot, "importer-perf"), check);

        Console.WriteLine("Completed Wave 2B performance & I/O checks (inline SHA-256, segmented Range, verified staging, catalog PE skip, overlay hard-link, importer pooling).");
    }

    private static async Task RunOnlineTransferChecksAsync(string root, Action<bool, string> check)
    {
        Directory.CreateDirectory(root);
        byte[] payload = new byte[1024 * 1024]; // 1 MiB
        for (int i = 0; i < payload.Length; i++)
            payload[i] = (byte)((i * 31 + 17) & 0xFF);
        string sha256 = Convert.ToHexString(SHA256.HashData(payload)).ToLowerInvariant();

        await using var fixture = new TransferFixture(payload);
        using var http = new HttpClient();

        // 1. Fresh single-stream download computes SHA-256 inline and throttles progress callbacks.
        {
            string target = Path.Combine(root, "inline-ok.bin");
            var file = new OnlineManifestFile("inline-ok.bin", "inline-ok", fixture.Url + "single-ok", payload.Length, sha256, false);
            var reports = new List<long>();
            OnlineTransfer.DownloadStats stats = await OnlineTransfer.DownloadCoreAsync(
                http, file, target, bytes => { lock (reports) reports.Add(bytes); }, default, _ => { }, TimeProvider.System,
                segmentedMinSizeBytes: OnlineTransfer.SegmentedMinSizeBytes);
            check(stats.UsedInlineSha256 && !stats.UsedSegmented &&
                  File.Exists(target) && (await File.ReadAllBytesAsync(target)).SequenceEqual(payload) &&
                  !File.Exists(target + ".part") && !File.Exists(target + ".etag") && !File.Exists(target + ".meta") &&
                  reports.Count > 0 && reports[^1] == payload.Length,
                "Fresh single-stream download verifies SHA-256 inline, reports final bytes, and cleans temporary files");
        }

        // 2. Fresh single-stream download rejects bad SHA-256 inline and cleans up.
        {
            string target = Path.Combine(root, "inline-bad.bin");
            var file = new OnlineManifestFile("inline-bad.bin", "inline-bad", fixture.Url + "single-ok", payload.Length, new string('0', 64), false);
            bool rejected = false;
            try
            {
                await OnlineTransfer.DownloadCoreAsync(
                    http, file, target, _ => { }, default, _ => { }, TimeProvider.System,
                    segmentedMinSizeBytes: OnlineTransfer.SegmentedMinSizeBytes);
            }
            catch (InvalidDataException ex) when (ex.Message.Contains("SHA-256 mismatch"))
            {
                rejected = true;
            }
            check(rejected && !File.Exists(target) && !File.Exists(target + ".part") && !File.Exists(target + ".etag"),
                "Inline SHA-256 mismatch rejects payload and deletes partial artifacts");
        }

        // 3. Resuming pre-existing .part falls back to disk SHA-256 verification and succeeds.
        {
            string target = Path.Combine(root, "resume-disk-sha.bin");
            int prefixLen = 256 * 1024;
            await File.WriteAllBytesAsync(target + ".part", payload.AsSpan(0, prefixLen).ToArray());
            await File.WriteAllTextAsync(target + ".etag", "\"seg-v1\"");
            var file = new OnlineManifestFile("resume-disk-sha.bin", "resume", fixture.Url + "single-resume", payload.Length, sha256, false);
            OnlineTransfer.DownloadStats stats = await OnlineTransfer.DownloadCoreAsync(
                http, file, target, _ => { }, default, _ => { }, TimeProvider.System,
                segmentedMinSizeBytes: OnlineTransfer.SegmentedMinSizeBytes);
            check(!stats.UsedInlineSha256 && !stats.UsedSegmented &&
                  (await File.ReadAllBytesAsync(target)).SequenceEqual(payload),
                "Resuming pre-existing .part falls back to full-file SHA-256 verification and completes accurately");
        }

        // 4. Segmented 4-connection HTTP Range download succeeds and cleans up .meta/.part.
        {
            string target = Path.Combine(root, "segmented-ok.bin");
            var file = new OnlineManifestFile("segmented-ok.bin", "seg", fixture.Url + "seg-ok", payload.Length, sha256, false);
            long lastReported = -1;
            OnlineTransfer.DownloadStats stats = await OnlineTransfer.DownloadCoreAsync(
                http, file, target, bytes => Interlocked.Exchange(ref lastReported, bytes), default, _ => { }, TimeProvider.System,
                segmentedMinSizeBytes: 256 * 1024, segmentCount: 4);
            var segReqs = fixture.Requests.Where(r => r.Path == "/seg-ok").ToArray();
            var rangeGets = segReqs.Where(r => r.Method == "GET" && r.Range is not null).ToArray();
            check(stats.UsedSegmented && stats.SegmentCount == 4 &&
                  segReqs.Any(r => r.Method == "HEAD") &&
                  rangeGets.Length == 4 &&
                  rangeGets.Select(r => r.Range).Distinct().Count() == 4 &&
                  lastReported == payload.Length &&
                  (await File.ReadAllBytesAsync(target)).SequenceEqual(payload) &&
                  !File.Exists(target + ".part") && !File.Exists(target + ".meta") && !File.Exists(target + ".meta.tmp"),
                "Segmented download uses HEAD probe + 4 disjoint Range GETs, verifies SHA-256, and cleans .meta/.part");
        }

        // 5. Segmented download persists .meta on pause/cancel and resumes remaining bytes accurately.
        {
            string target = Path.Combine(root, "segmented-resume.bin");
            var file = new OnlineManifestFile("segmented-resume.bin", "seg-res", fixture.Url + "seg-pause", payload.Length, sha256, false);
            using var pauseCts = new CancellationTokenSource();
            bool canceled = false;
            try
            {
                await OnlineTransfer.DownloadCoreAsync(
                    http, file, target, bytes =>
                    {
                        if (bytes >= 128 * 1024)
                            pauseCts.Cancel();
                    }, pauseCts.Token, _ => { }, TimeProvider.System,
                    segmentedMinSizeBytes: 256 * 1024, segmentCount: 4);
            }
            catch (OperationCanceledException)
            {
                canceled = true;
            }
            check(canceled && File.Exists(target + ".part") && File.Exists(target + ".meta"),
                "Canceling segmented download persists .part and .meta for resume");

            fixture.AllowFullPauseEndpoint = true;
            OnlineTransfer.DownloadStats resumedStats = await OnlineTransfer.DownloadCoreAsync(
                http, file, target, _ => { }, default, _ => { }, TimeProvider.System,
                segmentedMinSizeBytes: 256 * 1024, segmentCount: 4);
            check(resumedStats.UsedSegmented &&
                  (await File.ReadAllBytesAsync(target)).SequenceEqual(payload) &&
                  !File.Exists(target + ".meta") && !File.Exists(target + ".part"),
                "Resuming segmented download from .meta completes cleanly with exact bytes");
        }

        // 6. Server without Accept-Ranges safely falls back to single-stream download.
        {
            string target = Path.Combine(root, "segmented-no-range.bin");
            var file = new OnlineManifestFile("segmented-no-range.bin", "no-range", fixture.Url + "no-range", payload.Length, sha256, false);
            OnlineTransfer.DownloadStats stats = await OnlineTransfer.DownloadCoreAsync(
                http, file, target, _ => { }, default, _ => { }, TimeProvider.System,
                segmentedMinSizeBytes: 256 * 1024, segmentCount: 4);
            check(!stats.UsedSegmented && stats.UsedInlineSha256 &&
                  (await File.ReadAllBytesAsync(target)).SequenceEqual(payload) &&
                  !File.Exists(target + ".meta"),
                "Server without Accept-Ranges safely falls back to single-stream with inline SHA-256");
        }

        // 7. Server advertising Accept-Ranges on HEAD but returning 200 OK on Range GET safely falls back to single-stream.
        {
            string target = Path.Combine(root, "segmented-200-fallback.bin");
            var file = new OnlineManifestFile("segmented-200-fallback.bin", "bad-range", fixture.Url + "head-yes-get-200", payload.Length, sha256, false);
            OnlineTransfer.DownloadStats stats = await OnlineTransfer.DownloadCoreAsync(
                http, file, target, _ => { }, default, _ => { }, TimeProvider.System,
                segmentedMinSizeBytes: 256 * 1024, segmentCount: 4);
            check(!stats.UsedSegmented && stats.UsedInlineSha256 &&
                  (await File.ReadAllBytesAsync(target)).SequenceEqual(payload) &&
                  !File.Exists(target + ".meta") && !File.Exists(target + ".part"),
                "Server returning 200 OK to segmented Range request cleanly falls back to single-stream");
        }

        // 8. Segmented download rejects SHA-256 mismatch and deletes .part/.meta.
        {
            string target = Path.Combine(root, "segmented-bad-sha.bin");
            var file = new OnlineManifestFile("segmented-bad-sha.bin", "seg-bad", fixture.Url + "seg-ok", payload.Length, new string('f', 64), false);
            bool rejected = false;
            try
            {
                await OnlineTransfer.DownloadCoreAsync(
                    http, file, target, _ => { }, default, _ => { }, TimeProvider.System,
                    segmentedMinSizeBytes: 256 * 1024, segmentCount: 4);
            }
            catch (InvalidDataException ex) when (ex.Message.Contains("SHA-256 mismatch"))
            {
                rejected = true;
            }
            check(rejected && !File.Exists(target) && !File.Exists(target + ".part") && !File.Exists(target + ".meta"),
                "Segmented download rejects SHA-256 mismatch and removes all temporary artifacts");
        }
    }

    private static async Task RunVerifiedStagingChecksAsync(string root, Action<bool, string> check)
    {
        string dataRoot = Directory.CreateDirectory(Path.Combine(root, "data")).FullName;
        string payloadDir = Directory.CreateDirectory(Path.Combine(PortablePaths.GetStagingDirectory(dataRoot), "verified-payload")).FullName;

        byte[] ainBytes = Encoding.UTF8.GetBytes("AIN-VERIFIED-PAYLOAD-0123456789");
        byte[] iniBytes = Encoding.UTF8.GetBytes("GameName = \"VerifiedGame\"\n");
        string zipLocal = Path.Combine(payloadDir, "bonus.zip");
        using (var zfs = File.Create(zipLocal))
        using (var zip = new ZipArchive(zfs, ZipArchiveMode.Create))
        {
            using var entry = zip.CreateEntry("Data/extra.txt").Open();
            entry.Write("zip-direct-extract"u8);
        }

        string ainLocal = Path.Combine(payloadDir, "game.ain");
        string iniLocal = Path.Combine(payloadDir, "AliceStart.ini");
        await File.WriteAllBytesAsync(ainLocal, ainBytes);
        await File.WriteAllBytesAsync(iniLocal, iniBytes);
        long zipLen = new FileInfo(zipLocal).Length;

        var files = new List<OnlineManifestFile>
        {
            new("game.ain", "game.ain", "https://example.invalid/game.ain", ainBytes.Length,
                Convert.ToHexString(SHA256.HashData(ainBytes)).ToLowerInvariant(), ExtractZip: false),
            new("AliceStart.ini", "AliceStart.ini", "https://example.invalid/AliceStart.ini", iniBytes.Length,
                Convert.ToHexString(SHA256.HashData(iniBytes)).ToLowerInvariant(), ExtractZip: false),
            new("bonus.zip", "bonus.zip", "https://example.invalid/bonus.zip", zipLen,
                await BinaryInstaller.ComputeSha256Async(zipLocal), ExtractZip: true),
        };
        var manifest = new OnlineManifest("verified-slug", "VerifiedGame", files, ainBytes.Length + iniBytes.Length + zipLen);

        string ResolveLocal(OnlineManifestFile f) => f.RelativePath switch
        {
            "game.ain" => ainLocal,
            "AliceStart.ini" => iniLocal,
            _ => zipLocal,
        };

        // Failure in beforePublish must preserve verified source payloads (even when read-only forces reversible File.Move fallback).
        File.SetAttributes(iniLocal, File.GetAttributes(iniLocal) | FileAttributes.ReadOnly);
        bool blocked = false;
        try
        {
            await BinaryInstaller.InstallFromVerifiedFilesAsync(
                dataRoot, manifest, ResolveLocal,
                beforePublish: () => throw new InvalidOperationException("Simulated publish block"));
        }
        catch (InvalidOperationException)
        {
            blocked = true;
        }
        finally
        {
            if (File.Exists(iniLocal))
                File.SetAttributes(iniLocal, File.GetAttributes(iniLocal) & ~FileAttributes.ReadOnly);
        }

        check(blocked && File.Exists(ainLocal) && File.Exists(iniLocal) && File.Exists(zipLocal) &&
              !Directory.Exists(Path.Combine(PortablePaths.GetGamesDirectory(dataRoot), "VerifiedGame")),
            "Verified staging failure preserves both hard-linked and reversibly moved payload files for retry");

        // Now install succeeds cleanly, extracts ZIP directly without leaving cache/*.zip, and installs exact bytes.
        GameEntry installed = await BinaryInstaller.InstallFromVerifiedFilesAsync(dataRoot, manifest, ResolveLocal);
        string cacheDir = PortablePaths.GetCacheDirectory(dataRoot);
        check(installed.Engine == GameEngine.System4 &&
              installed.Title == "VerifiedGame" &&
              (await File.ReadAllBytesAsync(Path.Combine(installed.FolderPath, "game.ain"))).SequenceEqual(ainBytes) &&
              (await File.ReadAllTextAsync(Path.Combine(installed.FolderPath, "Data", "extra.txt"))) == "zip-direct-extract" &&
              Directory.GetFiles(cacheDir, "*.zip").Length == 0 &&
              File.Exists(ainLocal) && File.Exists(zipLocal),
            "InstallFromVerifiedFilesAsync stages via same-FS hard-link/move and extracts ZIP directly without cache copy");
    }

    private static async Task RunLibraryScanAndRunningStateChecksAsync(string root, Action<bool, string> check)
    {
        string dataRoot = Directory.CreateDirectory(Path.Combine(root, "data")).FullName;
        string gamesDir = Directory.CreateDirectory(Path.Combine(dataRoot, "games")).FullName;
        byte[] fakePngIcon = [0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D];
        byte[] syntheticPe = BuildSyntheticPeWithIcon(fakePngIcon);

        // 1. Official catalog game with a valid PE icon EXE must skip PE icon extraction.
        string catalogDir = Directory.CreateDirectory(Path.Combine(gamesDir, "Rance10")).FullName;
        await File.WriteAllTextAsync(Path.Combine(catalogDir, "System40.ini"), "GameName = \"Rance 10\"\nCodeName = \"Rance10.ain\"\n");
        await File.WriteAllBytesAsync(Path.Combine(catalogDir, "Rance10.ain"), [1, 2, 3, 4]);
        await File.WriteAllBytesAsync(Path.Combine(catalogDir, "Rance10.exe"), syntheticPe);

        // 2. Unknown custom game with a valid PE icon EXE must STILL extract its PE icon.
        string customDir = Directory.CreateDirectory(Path.Combine(gamesDir, "HomebrewCustom999")).FullName;
        await File.WriteAllTextAsync(Path.Combine(customDir, "System40.ini"), "GameName = \"Homebrew Custom 999\"\n");
        await File.WriteAllBytesAsync(Path.Combine(customDir, "HomebrewCustom999.ain"), [1, 2, 3, 4]);
        await File.WriteAllBytesAsync(Path.Combine(customDir, "HomebrewCustom999.exe"), syntheticPe);

        // 3. Wrapped game directory with cover + MOD marker + SaveData must resolve accurately in single pass.
        string wrappedOuter = Directory.CreateDirectory(Path.Combine(gamesDir, "WrappedCustom")).FullName;
        string wrappedInner = Directory.CreateDirectory(Path.Combine(wrappedOuter, "GameFiles")).FullName;
        string wrappedSave = Directory.CreateDirectory(Path.Combine(wrappedInner, "SaveData")).FullName;
        await File.WriteAllTextAsync(Path.Combine(wrappedInner, "AliceStart.ini"), "GameName = \"Wrapped Title\"\n");
        await File.WriteAllBytesAsync(Path.Combine(wrappedInner, "game.ain"), [1, 2, 3, 4]);
        await File.WriteAllBytesAsync(Path.Combine(wrappedInner, "cover.png"), fakePngIcon);
        await File.WriteAllTextAsync(Path.Combine(wrappedInner, ".alicehub-mod-state.json"), "{\"modName\":\"WrapMod\"}");
        await File.WriteAllBytesAsync(Path.Combine(wrappedSave, "slot01.asd"), [9, 8, 7]);

        List<GameEntry> scanned = GameLibrary.ScanGames(dataRoot);
        GameEntry? rance10 = scanned.FirstOrDefault(g => g.Id == "Rance10");
        GameEntry? custom = scanned.FirstOrDefault(g => g.Id == "HomebrewCustom999");
        GameEntry? wrapped = scanned.FirstOrDefault(g => g.Id == "WrappedCustom");

        check(rance10 is { CatalogGameId: "rance10", ExtractedIconPath: null },
            "GameLibrary.ScanGames skips PE icon extraction when CatalogGameId is matched");
        check(custom is { CatalogGameId: null } && custom.ExtractedIconPath is not null && File.Exists(custom.ExtractedIconPath),
            "GameLibrary.ScanGames still extracts PE icon for unknown/custom games without local cover");
        string iconCacheDir = Path.Combine(PortablePaths.GetCacheDirectory(dataRoot), "exe-icons");
        check(Directory.Exists(iconCacheDir) && Directory.GetFiles(iconCacheDir, "*.ico").Length == 1,
            "Only 1 PE icon .ico is cached (catalog game skipped, unknown game extracted)");
        check(wrapped is { Engine: GameEngine.System4, Title: "Wrapped Title", HasInstalledMod: true, ModSummary: "WrapMod" } &&
              wrapped.CoverPath == Path.Combine(wrappedInner, "cover.png") &&
              wrapped.SaveDirectory == wrappedSave,
            "Single-pass ScanGames accurately resolves wrapped game title, cover, MOD summary, and save directory");

        // 4. UnifiedGameCatalog.UpdateRunningState updates items in-place without rescanning disk.
        var settings = new AppSettings();
        List<UnifiedLibraryItem> unified = UnifiedGameCatalog.BuildAll(scanned, settings, "en", RunningGameState.Idle);
        UnifiedLibraryItem ranceItem = unified.Single(i => i.TitleKey == "rance10");
        UnifiedLibraryItem customItem = unified.Single(i => i.PrimaryInstance?.Id == "HomebrewCustom999");
        check(!ranceItem.IsRunning && !customItem.IsRunning, "Unified items start idle");

        var runningRance = new RunningGameState(
            IsRunning: true,
            InstanceId: rance10!.InstanceId,
            TitleKey: "rance10",
            FolderPath: rance10.FolderPath,
            SaveDirectory: rance10.SaveDirectory,
            LaunchTarget: rance10.FolderPath,
            Engine: GameEngine.System4,
            ProcessId: 4242,
            StartedAtUtc: DateTimeOffset.UtcNow);
        bool changedToRunning = UnifiedGameCatalog.UpdateRunningState(unified, runningRance);
        bool redundantUpdate = UnifiedGameCatalog.UpdateRunningState(unified, runningRance);
        check(changedToRunning && !redundantUpdate && ranceItem.IsRunning &&
              ranceItem.RunningInstanceId == rance10.InstanceId && !customItem.IsRunning,
            "UpdateRunningState marks only the running title in-place and detects no-op updates");

        bool changedToIdle = UnifiedGameCatalog.UpdateRunningState(unified, RunningGameState.Idle);
        check(changedToIdle && !ranceItem.IsRunning && ranceItem.RunningInstanceId is null,
            "UpdateRunningState clears running state in-place on game exit");
    }

    private static async Task RunOverlayHardLinkChecksAsync(string root, Action<bool, string> check)
    {
        string gameDir = Directory.CreateDirectory(Path.Combine(root, "game")).FullName;
        string afaPath = Path.Combine(gameDir, "voice.afa");
        string ainPath = Path.Combine(gameDir, "Rance10.ain");
        byte[] vanillaAfa = new byte[512 * 1024];
        for (int i = 0; i < vanillaAfa.Length; i++)
            vanillaAfa[i] = (byte)(i % 239);
        await File.WriteAllBytesAsync(afaPath, vanillaAfa);
        await File.WriteAllTextAsync(ainPath, "vanilla-ain");

        // Verify FileSystemLinks.TryCreateHardLink directly on same-volume regular file vs read-only file.
        string linkProbe = Path.Combine(root, "probe-link.afa");
        bool linked = FileSystemLinks.TryCreateHardLink(linkProbe, afaPath);
        check(linked && File.Exists(linkProbe) && (await File.ReadAllBytesAsync(linkProbe)).SequenceEqual(vanillaAfa),
            "FileSystemLinks.TryCreateHardLink creates a same-volume hard link preserving exact bytes");
        if (File.Exists(linkProbe))
            File.Delete(linkProbe);

        string roFile = Path.Combine(root, "readonly.bin");
        await File.WriteAllBytesAsync(roFile, [1, 2, 3]);
        File.SetAttributes(roFile, File.GetAttributes(roFile) | FileAttributes.ReadOnly);
        try
        {
            check(!FileSystemLinks.TryCreateHardLink(Path.Combine(root, "ro-link.bin"), roFile),
                "FileSystemLinks.TryCreateHardLink refuses read-only files so callers fall back to independent copy");
        }
        finally
        {
            File.SetAttributes(roFile, File.GetAttributes(roFile) & ~FileAttributes.ReadOnly);
        }

        // Test OverlayManager install -> replace -> restore with hard-link backup snapshots.
        var game = new GameEntry { Id = "Rance10", Title = "Rance 10", Engine = GameEngine.System4, FolderPath = gameDir };
        var manager = new OverlayManager(game);
        string modZip1 = Path.Combine(root, "mod1.zip");
        byte[] mod1Afa = Encoding.UTF8.GetBytes("mod1-voice-replacement");
        WriteZip(modZip1, ("voice.afa", mod1Afa), ("Rance10.ain", "mod1-ain"u8.ToArray()));
        await manager.InstallLocalAsync(modZip1, default);

        string stateDir = Path.Combine(gameDir, ".alicehub-overlays");
        string[] backups = Directory.GetFiles(stateDir, "copy-*");
        check((await File.ReadAllBytesAsync(afaPath)).SequenceEqual(mod1Afa) &&
              backups.Length == 2 &&
              backups.Any(b => new FileInfo(b).Length == vanillaAfa.Length && File.ReadAllBytes(b).SequenceEqual(vanillaAfa)),
            "OverlayManager hard-link backup preserves full vanilla .afa intact after atomic File.Move replacement");

        string modZip2 = Path.Combine(root, "mod2.zip");
        byte[] mod2Afa = Encoding.UTF8.GetBytes("mod2-voice-replacement");
        WriteZip(modZip2, ("voice.afa", mod2Afa));
        await manager.InstallLocalAsync(modZip2, default);
        check((await File.ReadAllBytesAsync(afaPath)).SequenceEqual(mod2Afa) &&
              (await File.ReadAllTextAsync(ainPath)) == "vanilla-ain",
            "Replacing MOD with a 2nd overlay restores unreferenced originals and updates overlaid files cleanly");

        await manager.RestoreVanillaAsync(default);
        check((await File.ReadAllBytesAsync(afaPath)).SequenceEqual(vanillaAfa) &&
              (await File.ReadAllTextAsync(ainPath)) == "vanilla-ain" &&
              Directory.GetFiles(stateDir, "copy-*").Length == 0 &&
              Directory.GetDirectories(stateDir, "work-*").Length == 0,
            "OverlayManager RestoreVanillaAsync restores exact multi-hundred-KB vanilla .afa and removes all backups");
    }

    private static async Task RunGameImporterChecksAsync(string root, Action<bool, string> check)
    {
        string dataRoot = Directory.CreateDirectory(Path.Combine(root, "data")).FullName;

        // 1. ZIP with 150 entries + 256 KB binary payload: verify exact output & throttled progress ending at 100%.
        string zipPath = Path.Combine(root, "many-entries.zip");
        byte[] bigPayload = new byte[256 * 1024];
        for (int i = 0; i < bigPayload.Length; i++)
            bigPayload[i] = (byte)(i % 251);
        long expectedZipTotal = 0;
        using (var zfs = File.Create(zipPath))
        using (var zip = new ZipArchive(zfs, ZipArchiveMode.Create))
        {
            byte[] ini = Encoding.UTF8.GetBytes("GameName = \"ManyEntriesZip\"\n");
            using (var s = zip.CreateEntry("ManyEntries/AliceStart.ini").Open()) s.Write(ini);
            expectedZipTotal += ini.Length;
            using (var s = zip.CreateEntry("ManyEntries/game.ain").Open()) s.Write(bigPayload);
            expectedZipTotal += bigPayload.Length;
            for (int i = 0; i < 150; i++)
            {
                byte[] chunk = Encoding.UTF8.GetBytes($"entry-{i:D4}-data-payload");
                using var s = zip.CreateEntry($"ManyEntries/assets/file_{i:D4}.txt").Open();
                s.Write(chunk);
                expectedZipTotal += chunk.Length;
            }
        }

        var zipReports = new List<ImportProgress>();
        var zipProgress = new SyncProgress<ImportProgress>(p => zipReports.Add(p));
        GameEntry zipGame = await GameImporter.ImportZipAsync(dataRoot, zipPath, zipProgress);
        check(zipGame.Title == "ManyEntriesZip" &&
              (await File.ReadAllBytesAsync(Path.Combine(zipGame.FolderPath, "game.ain"))).SequenceEqual(bigPayload) &&
              (await File.ReadAllTextAsync(Path.Combine(zipGame.FolderPath, "assets", "file_0149.txt"))) == "entry-0149-data-payload" &&
              zipReports.Count > 0 && zipReports.Count < 150 &&
              zipReports[^1].CompletedBytes == expectedZipTotal && zipReports[^1].TotalBytes == expectedZipTotal,
            $"GameImporter.ImportZipAsync throttles progress ({zipReports.Count} callbacks for 152 entries) and ends at 100%");

        // 2. Folder import with 80 files: verify exact output & throttled progress ending at 100%.
        string srcFolder = Directory.CreateDirectory(Path.Combine(root, "ManyFilesFolder")).FullName;
        await File.WriteAllTextAsync(Path.Combine(srcFolder, "AliceStart.ini"), "GameName = \"ManyFilesFolder\"\n");
        await File.WriteAllBytesAsync(Path.Combine(srcFolder, "game.ain"), bigPayload);
        string subDir = Directory.CreateDirectory(Path.Combine(srcFolder, "sub")).FullName;
        for (int i = 0; i < 80; i++)
            await File.WriteAllTextAsync(Path.Combine(subDir, $"f_{i:D3}.dat"), $"folder-item-{i}");

        var folderReports = new List<ImportProgress>();
        var folderProgress = new SyncProgress<ImportProgress>(p => folderReports.Add(p));
        GameEntry folderGame = await GameImporter.ImportFolderAsync(dataRoot, srcFolder, linkWithJunction: false, folderProgress);
        check(folderGame.Title == "ManyFilesFolder" &&
              (await File.ReadAllBytesAsync(Path.Combine(folderGame.FolderPath, "game.ain"))).SequenceEqual(bigPayload) &&
              (await File.ReadAllTextAsync(Path.Combine(folderGame.FolderPath, "sub", "f_079.dat"))) == "folder-item-79" &&
              folderReports.Count > 0 && folderReports.Count < 80 &&
              folderReports[^1].CompletedBytes == folderReports[^1].TotalBytes && folderReports[^1].TotalBytes > bigPayload.Length,
            $"GameImporter.ImportFolderAsync throttles progress ({folderReports.Count} callbacks for 82 files) and ends at 100%");
    }

    private static void WriteZip(string path, params (string Name, byte[] Data)[] entries)
    {
        using var fs = File.Create(path);
        using var zip = new ZipArchive(fs, ZipArchiveMode.Create);
        foreach ((string name, byte[] data) in entries)
        {
            using var s = zip.CreateEntry(name).Open();
            s.Write(data, 0, data.Length);
        }
    }

    private static byte[] BuildSyntheticPeWithIcon(byte[] iconBlob)
    {
        const int peOff = 0x80;
        const int rsrcFileOff = 0x200;
        const int rsrcRva = 0x2000;

        using var rsrc = new MemoryStream();
        using (var bw = new BinaryWriter(rsrc, Encoding.ASCII, leaveOpen: true))
        {
            void WriteDir(params (int id, bool isDir, int target)[] ents)
            {
                bw.Write(0u); bw.Write(0u); bw.Write((ushort)0); bw.Write((ushort)0);
                bw.Write((ushort)0); bw.Write((ushort)ents.Length);
                foreach (var (id, isDir, target) in ents)
                {
                    bw.Write(id);
                    bw.Write(isDir ? unchecked((int)((uint)target | 0x80000000u)) : target);
                }
            }
            WriteDir((PEResourceExtractor.RtIcon, true, 0x20), (PEResourceExtractor.RtGroupIcon, true, 0x38));
            WriteDir((1, true, 0x50));
            WriteDir((1, true, 0x68));
            WriteDir((0x0409, false, 0x80));
            WriteDir((0x0409, false, 0x90));

            const int grpOff = 0xA0;
            const int iconOff = 0xB4;
            bw.Write((uint)(rsrcRva + iconOff)); bw.Write((uint)iconBlob.Length); bw.Write(0u); bw.Write(0u);
            bw.Write((uint)(rsrcRva + grpOff)); bw.Write((uint)20); bw.Write(0u); bw.Write(0u);

            bw.Write((ushort)0); bw.Write((ushort)1); bw.Write((ushort)1);
            bw.Write((byte)32); bw.Write((byte)32); bw.Write((byte)0); bw.Write((byte)0);
            bw.Write((ushort)1); bw.Write((ushort)32); bw.Write(iconBlob.Length); bw.Write((ushort)1);
            bw.Write(iconBlob);
        }

        byte[] rsrcBytes = rsrc.ToArray();
        byte[] pe = new byte[rsrcFileOff + rsrcBytes.Length];
        pe[0] = (byte)'M'; pe[1] = (byte)'Z';
        BitConverter.GetBytes(peOff).CopyTo(pe, 0x3C);
        pe[peOff] = (byte)'P'; pe[peOff + 1] = (byte)'E';
        BitConverter.GetBytes((ushort)1).CopyTo(pe, peOff + 6);
        BitConverter.GetBytes((ushort)0xE0).CopyTo(pe, peOff + 20);

        int optOff = peOff + 24;
        BitConverter.GetBytes((ushort)0x010B).CopyTo(pe, optOff);
        BitConverter.GetBytes(16u).CopyTo(pe, optOff + 92);
        BitConverter.GetBytes((uint)rsrcRva).CopyTo(pe, optOff + 96 + 16);
        BitConverter.GetBytes((uint)rsrcBytes.Length).CopyTo(pe, optOff + 96 + 20);

        int secOff = optOff + 0xE0;
        Encoding.ASCII.GetBytes(".rsrc\0\0\0").CopyTo(pe, secOff);
        BitConverter.GetBytes((uint)rsrcBytes.Length).CopyTo(pe, secOff + 8);
        BitConverter.GetBytes((uint)rsrcRva).CopyTo(pe, secOff + 12);
        BitConverter.GetBytes((uint)rsrcBytes.Length).CopyTo(pe, secOff + 16);
        BitConverter.GetBytes((uint)rsrcFileOff).CopyTo(pe, secOff + 20);
        Buffer.BlockCopy(rsrcBytes, 0, pe, rsrcFileOff, rsrcBytes.Length);
        return pe;
    }

    private sealed class SyncProgress<T>(Action<T> handler) : IProgress<T>
    {
        public void Report(T value) => handler(value);
    }

    private sealed record ReqLog(string Method, string Path, string? Range, string? IfRange);

    private sealed class TransferFixture : IAsyncDisposable
    {
        private const string ETag = "\"seg-v1\"";
        private readonly byte[] _payload;
        private readonly HttpListener _listener = new();
        private readonly CancellationTokenSource _stop = new();
        private readonly ConcurrentBag<Task> _handlers = [];
        private readonly Task _loop;

        public ConcurrentQueue<ReqLog> Requests { get; } = new();
        public string Url { get; }
        public volatile bool AllowFullPauseEndpoint;

        public TransferFixture(byte[] payload)
        {
            _payload = payload;
            var probe = new TcpListener(IPAddress.Loopback, 0);
            probe.Start();
            int port = ((IPEndPoint)probe.LocalEndpoint).Port;
            probe.Stop();
            Url = $"http://127.0.0.1:{port}/";
            _listener.Prefixes.Add(Url);
            _listener.Start();
            _loop = ListenAsync();
        }

        private async Task ListenAsync()
        {
            try
            {
                while (!_stop.IsCancellationRequested)
                    _handlers.Add(ServeAsync(await _listener.GetContextAsync()));
            }
            catch (HttpListenerException) when (_stop.IsCancellationRequested) { }
            catch (ObjectDisposedException) when (_stop.IsCancellationRequested) { }
        }

        private async Task ServeAsync(HttpListenerContext ctx)
        {
            var req = ctx.Request;
            var res = ctx.Response;
            string path = req.Url!.AbsolutePath;
            string? range = req.Headers["Range"];
            string? ifRange = req.Headers["If-Range"];
            Requests.Enqueue(new ReqLog(req.HttpMethod, path, range, ifRange));
            try
            {
                if (req.HttpMethod == "HEAD")
                {
                    res.StatusCode = 200;
                    res.ContentLength64 = _payload.Length;
                    res.AddHeader("ETag", ETag);
                    if (path is "/seg-ok" or "/seg-pause" or "/head-yes-get-200")
                        res.AddHeader("Accept-Ranges", "bytes");
                    return;
                }

                if (path is "/no-range" or "/head-yes-get-200" or "/single-ok")
                {
                    res.StatusCode = 200;
                    res.AddHeader("ETag", ETag);
                    res.ContentLength64 = _payload.Length;
                    await res.OutputStream.WriteAsync(_payload, _stop.Token);
                    return;
                }

                if (TryParseRange(range, _payload.Length, out int from, out int to))
                {
                    int len = to - from + 1;
                    res.StatusCode = 206;
                    res.AddHeader("ETag", ETag);
                    res.AddHeader("Accept-Ranges", "bytes");
                    res.AddHeader("Content-Range", $"bytes {from}-{to}/{_payload.Length}");
                    res.ContentLength64 = len;
                    if (path == "/seg-pause" && !AllowFullPauseEndpoint)
                    {
                        int partial = Math.Min(64 * 1024, len);
                        await res.OutputStream.WriteAsync(_payload.AsMemory(from, partial), _stop.Token);
                        await res.OutputStream.FlushAsync(_stop.Token);
                        await Task.Delay(Timeout.InfiniteTimeSpan, _stop.Token);
                        return;
                    }
                    await res.OutputStream.WriteAsync(_payload.AsMemory(from, len), _stop.Token);
                    return;
                }

                res.StatusCode = 200;
                res.AddHeader("ETag", ETag);
                res.ContentLength64 = _payload.Length;
                await res.OutputStream.WriteAsync(_payload, _stop.Token);
            }
            catch (Exception ex) when (ex is HttpListenerException or IOException or ObjectDisposedException or OperationCanceledException)
            {
                try { res.Abort(); } catch { }
            }
            finally
            {
                try { res.Close(); } catch { }
            }
        }

        private static bool TryParseRange(string? range, int totalLen, out int from, out int to)
        {
            from = 0;
            to = totalLen - 1;
            if (string.IsNullOrWhiteSpace(range) || !range.StartsWith("bytes=", StringComparison.Ordinal))
                return false;
            string[] parts = range[6..].Split('-');
            if (parts.Length != 2 || !int.TryParse(parts[0], out from))
                return false;
            if (string.IsNullOrEmpty(parts[1]))
                to = totalLen - 1;
            else if (!int.TryParse(parts[1], out to))
                return false;
            return from >= 0 && to >= from && to < totalLen;
        }

        public async ValueTask DisposeAsync()
        {
            _stop.Cancel();
            _listener.Close();
            await _loop;
            await Task.WhenAll(_handlers);
            _stop.Dispose();
        }
    }
}
