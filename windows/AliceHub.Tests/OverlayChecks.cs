using System.Formats.Tar;
using System.IO.Compression;
using System.Net;
using System.Security.Cryptography;
using System.Text;
using AliceHub.Core;

internal static class OverlayChecks
{
    public static async Task RunAsync(string root, Action<bool, string> check)
    {
        const string catalog = """
            {"releases":[
              {"fileId":15,"version":"p3","group":"A","isPatch":true,"fileName":"patch.zip","key":"mods/patch 3.zip"},
              {"fileId":14,"version":"b2","group":"B","fileName":"base.rar","key":"mods/b.rar"},
              {"fileId":13,"version":"p2","group":"A","isPatch":true,"fileName":"patch.zip","key":"mods/patch2.zip"},
              {"fileId":12,"version":"p1","group":"A","isPatch":true,"fileName":"patch.zip","key":"mods/patch1.zip"},
              {"fileId":11,"version":"b1","group":"A","fileName":"base.zip","key":"mods/base.zip"}
            ]}
            """;
        var releases = OverlayCatalog.ParseMods(catalog, "rance10");
        var fresh = OverlayCatalog.PlanLatest(releases, "A", null);
        var incremental = OverlayCatalog.PlanLatest(releases, "a", new("p1", "A", 12, 11));
        check(fresh is { Incremental: false } && fresh.Steps.Select(r => r.Id).SequenceEqual(new[] { 11, 12, 13, 15 }),
            "MOD planner builds a full chain in ascending install order, excluding other series");
        check(incremental is { Incremental: true } && incremental.Steps.Select(r => r.Id).SequenceEqual(new[] { 13, 15 }),
            "MOD planner skips installed steps on a matching base");
        check(OverlayCatalog.PlanSelected(releases, releases[3], incremental?.Version) is null &&
            OverlayCatalog.PlanLatest(releases, "A", incremental?.Version) is null &&
            OverlayCatalog.PlanLatest(releases, "A", new("unknown newer", "A", 19, 11)) is null &&
            OverlayCatalog.PlanSelected(releases.Take(1).ToArray(), releases[0], null) is null &&
            OverlayCatalog.PlanLatest(releases, "A", new("b2", "B", 14, 14)) is { Incremental: false },
            "MOD planner rejects unsafe patch downgrades, no-op updates and missing bases, and rebuilds when switching series");
        check(releases[0].Url.EndsWith("/rance10/files/mods/patch%203.zip"), "MOD catalog uses the Android CDN path protocol");

        string parent = Directory.CreateDirectory(Path.Combine(root, "mod-test")).FullName;
        string gameDir = Directory.CreateDirectory(Path.Combine(parent, "wrapped", "game")).FullName;
        string saves = Directory.CreateDirectory(Path.Combine(gameDir, "Profiles")).FullName;
        string script = Path.Combine(gameDir, "Rance10.ain");
        string save = Path.Combine(saves, "slot.dat");
        string loose = Path.Combine(gameDir, "slot.rsm");
        string patchPath = Path.Combine(gameDir, "AliceHubUncensoredCG.afa");
        File.WriteAllText(script, "vanilla");
        File.WriteAllText(save, "legacy");
        File.WriteAllText(loose, "loose");
        var game = new GameEntry { Id = "wrapped", Title = "Rance 10", Engine = GameEngine.System4,
            FolderPath = Path.GetDirectoryName(gameDir)!, SaveDirectory = saves };
        check(OverlayCatalog.IdentifyGame(game) == "rance10", "MOD catalog classifies the effective game folder");
        var manager = new OverlayManager(game);
        string localZip = Path.Combine(parent, "local.zip");
        File.WriteAllBytes(localZip, ZipBytes(("Wrapper/Rance10.ain", "local"), ("Wrapper/local.afa", "added"),
            ("Wrapper/Profiles/slot.dat", "overwrite"), ("Wrapper/slot.rsm", "overwrite")));
        await manager.InstallLocalAsync(localZip, default);
        string stateDir = Path.Combine(gameDir, ".alicehub-overlays");
        string[] firstBackups = Directory.GetFiles(stateDir, "copy-*");
        check(File.ReadAllText(script) == "local" && manager.InstalledMod?.Version == "local.zip" &&
            File.ReadAllText(save) == "legacy" && File.ReadAllText(loose) == "loose", "Local MOD overlays its wrapper without touching saves");
        check(firstBackups.Length == 1 && File.ReadAllText(firstBackups[0]) == "vanilla" &&
            Directory.GetDirectories(stateDir, "work-*").Length == 0,
            "First-time MOD install writes exactly 1 vanilla backup per overwritten file and leaves 0 work dirs");

        byte[] patchBytes = Encoding.UTF8.GetBytes("independent");
        string sha = Convert.ToHexString(SHA256.HashData(patchBytes));
        string patchJson = $$"""
            {"gameId":"rance10","version":"1.0","fileName":"AliceHubUncensoredCG.afa",
            "key":"uncensored/AliceHubUncensoredCG.afa","size":{{patchBytes.Length}},"sha256":"{{sha}}"}
            """;
        var patch = OverlayCatalog.ParsePatch(patchJson, "rance10");
        check(await ThrowsAsync<InvalidDataException>(() => Task.FromResult(OverlayCatalog.ParsePatch(patchJson, "rance09"))),
            "Standalone patch rejects a manifest for the wrong game");
        var sources = new Dictionary<string, byte[]>
        {
            [patch.Url] = patchBytes,
            [releases[4].Url] = ZipBytes(("Rance10.ain", "online base"), ("base.afa", "base")),
            [releases[3].Url] = ZipBytes(("Rance10.ain", "online p1"), ("p1.afa", "p1")),
            [releases[2].Url] = ZipBytes(("Rance10.ain", "online p2"), ("p2.afa", "p2")),
            [releases[0].Url] = ZipBytes(("Rance10.ain", "online p3"), ("p3.afa", "p3")),
        };
        using var http = new HttpClient(new PayloadHandler(sources));
        check(await ThrowsAsync<IOException>(() => manager.InstallPatchAsync(http, patch with { Sha256 = new string('0', 64) }, default)) &&
            !File.Exists(patchPath) && manager.InstalledPatch is null, "Patch checksum failure does not commit");
        using (var stop = new CancellationTokenSource())
        using (var cancelledHttp = new HttpClient(new PayloadHandler(sources, stop)))
        {
            check(await ThrowsAsync<OperationCanceledException>(() => manager.InstallPatchAsync(cancelledHttp, patch, stop.Token)) &&
                !File.Exists(patchPath) && manager.InstalledPatch is null && File.ReadAllText(script) == "local",
                "Patch cancellation during download leaves game and MOD unchanged");
        }
        await manager.InstallPatchAsync(http, patch, default);
        var basePlan = OverlayCatalog.PlanSelected(releases, releases[3], manager.InstalledMod)!;
        await manager.InstallOnlineAsync(http, basePlan, null, default);
        check(File.ReadAllText(script) == "online p1" && !File.Exists(Path.Combine(gameDir, "local.afa")) &&
            File.ReadAllText(patchPath) == "independent", "Replacing a MOD removes old additions but leaves the standalone patch");
        await manager.InstallOnlineAsync(http, incremental!, null, default);
        check(File.ReadAllText(script) == "online p3" && File.Exists(Path.Combine(gameDir, "p2.afa")) &&
            manager.InstalledMod?.ReleaseId == 15, "Incremental steps install in sequence and persist their version");
        check(await ThrowsAsync<InvalidOperationException>(() => manager.InstallOnlineAsync(http, incremental!, null, default)),
            "Stale incremental plan cannot replay over a newer installation");
        await manager.UninstallPatchAsync(default);
        check(!File.Exists(patchPath) && File.ReadAllText(script) == "online p3", "Uninstalling the standalone patch leaves the MOD");
        await manager.InstallPatchAsync(http, patch, default);
        await manager.RestoreVanillaAsync(default);
        check(File.ReadAllText(script) == "vanilla" && manager.InstalledMod is null &&
            !File.Exists(Path.Combine(gameDir, "base.afa")) && !File.Exists(Path.Combine(gameDir, "p3.afa")) &&
            File.ReadAllText(save) == "legacy" && File.ReadAllText(loose) == "loose" && File.ReadAllText(patchPath) == "independent",
            "Restoring vanilla restores originals, removes MOD additions, and preserves saves and the independent patch");

        string unsafeZip = Path.Combine(parent, "unsafe.zip");
        File.WriteAllBytes(unsafeZip, ZipBytes(("Rance10.ain", "bad"), ("../outside.afa", "bad")));
        check(await ThrowsAsync<InvalidDataException>(() => manager.InstallLocalAsync(unsafeZip, default)) &&
            File.ReadAllText(script) == "vanilla", "Unsafe archive is rejected before writing live files");
        string overlapZip = Path.Combine(parent, "overlap.zip");
        File.WriteAllBytes(overlapZip, ZipBytes(("Rance10.ain", "mod"), ("AliceHubUncensoredCG.afa", "collision")));
        check(await ThrowsAsync<InvalidOperationException>(() => manager.InstallLocalAsync(overlapZip, default)) &&
            File.ReadAllText(patchPath) == "independent", "MOD cannot replace a managed standalone patch");

        string localFolder = Directory.CreateDirectory(Path.Combine(parent, "local-folder")).FullName;
        string payload = Directory.CreateDirectory(Path.Combine(localFolder, "Wrapper")).FullName;
        string sourceScript = Path.Combine(payload, "Rance10.ain");
        string added = Path.Combine(gameDir, "folder.afa");
        File.WriteAllText(sourceScript, "from folder");
        File.WriteAllText(Path.Combine(payload, "folder.afa"), "added by folder");
        File.WriteAllText(Path.Combine(Directory.CreateDirectory(Path.Combine(payload, "Profiles")).FullName, "slot.dat"), "overwrite");
        File.WriteAllText(Path.Combine(payload, "slot.rsm"), "overwrite");
        await manager.InstallLocalFolderAsync(localFolder, default);
        check(manager.InstalledMod is { Version: "local-folder", ReleaseId: -1 } &&
            File.ReadAllText(script) == "from folder" && File.ReadAllText(added) == "added by folder" &&
            File.ReadAllText(save) == "legacy" && File.ReadAllText(loose) == "loose",
            "Local MOD folder overlays its wrapper without touching saves");
        check(await ThrowsAsync<InvalidDataException>(() => manager.InstallLocalFolderAsync(parent, default)),
            "Local MOD folder cannot contain the game or its staging area");
        if (OperatingSystem.IsWindows())
        {
            string failedFolder = Directory.CreateDirectory(Path.Combine(parent, "failed-folder")).FullName;
            File.WriteAllText(Path.Combine(failedFolder, "a-new.afa"), "new");
            File.WriteAllText(Path.Combine(failedFolder, "Rance10.ain"), "blocked");
            string state = Path.Combine(gameDir, ".alicehub-overlays", "mod.json");
            byte[] before = File.ReadAllBytes(state);
            using var gate = File.Open(script, FileMode.Open, FileAccess.Read, FileShare.Read);
            bool failed = false;
            try { await manager.InstallLocalFolderAsync(failedFolder, default); }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException) { failed = true; }
            check(failed && before.SequenceEqual(File.ReadAllBytes(state)) && File.ReadAllText(script) == "from folder" &&
                File.ReadAllText(added) == "added by folder" && !File.Exists(Path.Combine(gameDir, "a-new.afa")),
                "A locked file rolls back a folder replacement and preserves the installed MOD manifest");
        }
        Directory.Delete(localFolder, recursive: true);
        await manager.RestoreVanillaAsync(default);
        check(manager.InstalledMod is null && File.ReadAllText(script) == "vanilla" && !File.Exists(added) &&
            File.ReadAllText(save) == "legacy" && File.ReadAllText(loose) == "loose" && File.ReadAllText(patchPath) == "independent",
            "Restoring a folder MOD does not require its source and preserves saves and the standalone patch");

        if (OperatingSystem.IsWindows())
        {
            string locked = Path.Combine(gameDir, "locked.afa");
            File.WriteAllText(locked, "before");
            string rollbackZip = Path.Combine(parent, "rollback.zip");
            File.WriteAllBytes(rollbackZip, ZipBytes(("a-new.afa", "new"), ("locked.afa", "after")));
            using (File.Open(locked, FileMode.Open, FileAccess.Read, FileShare.Read))
            {
                bool replacementFailed = false;
                try { await manager.InstallLocalAsync(rollbackZip, default); }
                catch (Exception e) when (e is IOException or UnauthorizedAccessException) { replacementFailed = true; }
                check(replacementFailed &&
                    File.ReadAllText(locked) == "before" && manager.InstalledMod is null &&
                    !File.Exists(Path.Combine(gameDir, "a-new.afa")) &&
                    Directory.GetFiles(stateDir, "copy-*").Length == 0 &&
                    Directory.GetDirectories(stateDir, "work-*").Length == 0,
                    "Live file replacement failure rolls back prior overlay changes without leaving orphaned backups");
            }

            string tar = Path.Combine(parent, "local.tar");
            using (var writer = new TarWriter(File.Create(tar)))
            using (var contents = new MemoryStream("from tar"u8.ToArray()))
                writer.WriteEntry(new UstarTarEntry(TarEntryType.RegularFile, "Rance10.ain") { DataStream = contents });
            await manager.InstallLocalAsync(tar, default);
            check(File.ReadAllText(script) == "from tar", "Non-ZIP local archives use the Windows archive extractor");
            await manager.RestoreVanillaAsync(default);
        }

        // Cross-platform verification: single-write vanilla backups on first-time MOD install & zero orphaned backups on rollback.
        string backupGameDir = Directory.CreateDirectory(Path.Combine(parent, "backup-io-test")).FullName;
        string backupAin = Path.Combine(backupGameDir, "Rance10.ain");
        string backupVoice = Path.Combine(backupGameDir, "voice.afa");
        string backupAdded = Path.Combine(backupGameDir, "added.afa");
        string backupBlocker = Path.Combine(backupGameDir, "blocker");
        File.WriteAllText(backupAin, "vanilla-ain");
        File.WriteAllText(backupVoice, "vanilla-voice");
        File.WriteAllText(backupBlocker, "regular-file");
        var backupGame = new GameEntry { Id = "backup-io-test", Title = "Rance 10", Engine = GameEngine.System4, FolderPath = backupGameDir };
        var backupManager = new OverlayManager(backupGame);
        string backupStateDir = Path.Combine(backupGameDir, ".alicehub-overlays");

        string multiOverwriteZip = Path.Combine(parent, "multi-overwrite.zip");
        File.WriteAllBytes(multiOverwriteZip, ZipBytes(
            ("Rance10.ain", "mod-ain"),
            ("voice.afa", "mod-voice"),
            ("added.afa", "mod-added")));
        await backupManager.InstallLocalAsync(multiOverwriteZip, default);
        string[] multiBackups = Directory.GetFiles(backupStateDir, "copy-*");
        string[] multiBackupContents = multiBackups.Select(File.ReadAllText).OrderBy(x => x, StringComparer.Ordinal).ToArray();
        check(File.ReadAllText(backupAin) == "mod-ain" && File.ReadAllText(backupVoice) == "mod-voice" &&
            File.ReadAllText(backupAdded) == "mod-added" &&
            multiBackups.Length == 2 &&
            multiBackupContents.SequenceEqual(new[] { "vanilla-ain", "vanilla-voice" }) &&
            Directory.GetDirectories(backupStateDir, "work-*").Length == 0,
            "First-time multi-file MOD install stores exactly 1 copy-* backup per overwritten vanilla file and 0 work-* dirs");
        await backupManager.RestoreVanillaAsync(default);
        check(backupManager.InstalledMod is null &&
            File.ReadAllText(backupAin) == "vanilla-ain" && File.ReadAllText(backupVoice) == "vanilla-voice" &&
            !File.Exists(backupAdded) &&
            Directory.GetFiles(backupStateDir, "copy-*").Length == 0 &&
            Directory.GetDirectories(backupStateDir, "work-*").Length == 0,
            "Restoring vanilla removes all copy-* backups and leaves 0 work-* dirs");

        string applyRollbackZip = Path.Combine(parent, "apply-rollback.zip");
        File.WriteAllBytes(applyRollbackZip, ZipBytes(
            ("Rance10.ain", "mod-ain"),
            ("voice.afa", "mod-voice"),
            ("added.afa", "mod-added"),
            ("blocker/nested.afa", "blocked-by-regular-file")));
        check(await ThrowsAsync<IOException>(() => backupManager.InstallLocalAsync(applyRollbackZip, default)) &&
            backupManager.InstalledMod is null &&
            File.ReadAllText(backupAin) == "vanilla-ain" &&
            File.ReadAllText(backupVoice) == "vanilla-voice" &&
            File.ReadAllText(backupBlocker) == "regular-file" &&
            !File.Exists(backupAdded) &&
            Directory.GetFiles(backupStateDir, "copy-*").Length == 0 &&
            Directory.GetDirectories(backupStateDir, "work-*").Length == 0,
            "Apply-phase rollback restores overwritten vanilla files and leaves 0 orphaned copy-* files and 0 work-* dirs");

        string conflictDir = Directory.CreateDirectory(Path.Combine(backupGameDir, "conflict.afa")).FullName;
        string prepareRollbackZip = Path.Combine(parent, "prepare-rollback.zip");
        File.WriteAllBytes(prepareRollbackZip, ZipBytes(
            ("Rance10.ain", "mod-ain"),
            ("voice.afa", "mod-voice"),
            ("conflict.afa", "blocked-by-directory")));
        check(await ThrowsAsync<IOException>(() => backupManager.InstallLocalAsync(prepareRollbackZip, default)) &&
            backupManager.InstalledMod is null &&
            File.ReadAllText(backupAin) == "vanilla-ain" &&
            File.ReadAllText(backupVoice) == "vanilla-voice" &&
            Directory.Exists(conflictDir) &&
            Directory.GetFiles(backupStateDir, "copy-*").Length == 0 &&
            Directory.GetDirectories(backupStateDir, "work-*").Length == 0,
            "Prepare-phase failure rolls back and leaves 0 orphaned copy-* files and 0 work-* dirs");
    }

    private static byte[] ZipBytes(params (string Path, string Contents)[] files)
    {
        using var bytes = new MemoryStream();
        using (var zip = new ZipArchive(bytes, ZipArchiveMode.Create, leaveOpen: true))
        {
            foreach (var file in files)
            {
                using var entry = new StreamWriter(zip.CreateEntry(file.Path).Open(), new UTF8Encoding(false));
                entry.Write(file.Contents);
            }
        }
        return bytes.ToArray();
    }

    private static async Task<bool> ThrowsAsync<T>(Func<Task> work) where T : Exception
    {
        try { await work(); }
        catch (T) { return true; }
        return false;
    }

    private sealed class PayloadHandler(Dictionary<string, byte[]> payloads, CancellationTokenSource? cancel = null) : HttpMessageHandler
    {
        protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken)
        {
            cancel?.Cancel();
            cancellationToken.ThrowIfCancellationRequested();
            return Task.FromResult(new HttpResponseMessage(HttpStatusCode.OK)
            {
                Content = new ByteArrayContent(payloads[request.RequestUri!.AbsoluteUri]),
            });
        }
    }
}
