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
        await manager.InstallLocalAsync(overlapZip, default);
        check(File.ReadAllText(script) == "mod" && File.ReadAllText(patchPath) == "independent",
            "Regular MOD skips reserved AliceHubUncensoredCG overlay without touching a managed standalone patch");
        await manager.RestoreVanillaAsync(default);
        check(File.ReadAllText(script) == "vanilla" && File.ReadAllText(patchPath) == "independent",
            "Restoring MOD after skipping reserved uncensored overlay leaves standalone patch intact");

        string customPatchName = "Rance10Uncensored.afa";
        string customPatchPath = Path.Combine(gameDir, customPatchName);
        string customPatchJson = $$"""
            {"gameId":"rance10","version":"1.0","fileName":"{{customPatchName}}",
            "key":"uncensored/{{customPatchName}}","size":{{patchBytes.Length}},"sha256":"{{sha}}"}
            """;
        var customPatch = OverlayCatalog.ParsePatch(customPatchJson, "rance10");
        sources[customPatch.Url] = patchBytes;
        await manager.UninstallPatchAsync(default);
        await manager.InstallPatchAsync(http, customPatch, default);
        string customOverlapZip = Path.Combine(parent, "custom-overlap.zip");
        File.WriteAllBytes(customOverlapZip, ZipBytes(("Rance10.ain", "mod"), (customPatchName, "collision")));
        check(await ThrowsAsync<InvalidOperationException>(() => manager.InstallLocalAsync(customOverlapZip, default)) &&
            File.ReadAllText(customPatchPath) == "independent", "MOD cannot replace a managed standalone patch");
        await manager.UninstallPatchAsync(default);
        await manager.InstallPatchAsync(http, patch, default);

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

        await RunMultiEngineModChecksAsync(parent, check);
    }

    private static async Task RunMultiEngineModChecksAsync(string parent, Action<bool, string> check)
    {
        string multiRoot = Directory.CreateDirectory(Path.Combine(parent, "multi-engine")).FullName;
        string gamesDir = Directory.CreateDirectory(Path.Combine(multiRoot, "games")).FullName;

        // 1. System 3.5 game (GameSA.ALD) + loose save (asleep.asd)
        string s35Dir = Directory.CreateDirectory(Path.Combine(gamesDir, "S35Custom")).FullName;
        string s35Sa = Path.Combine(s35Dir, "GameSA.ALD");
        string s35Save = Path.Combine(s35Dir, "asleep.asd");
        File.WriteAllText(s35Sa, "s35-vanilla-sa");
        File.WriteAllText(Path.Combine(s35Dir, "GameGA.ALD"), "s35-vanilla-ga");
        File.WriteAllText(s35Save, "s35-save");

        GameEntry? s35Entry = GameLibrary.ScanGames(multiRoot).FirstOrDefault(g => g.Id == "S35Custom");
        check(s35Entry is { Engine: GameEngine.System35, HasInstalledMod: false, ModSummary: null } &&
            OverlayCatalog.IdentifyGame(s35Entry) is null,
            "System 3.5 custom game is detected with no initial MOD marker");
        var s35Manager = new OverlayManager(s35Entry!);

        string s35Zip = Path.Combine(parent, "s35-mod.zip");
        File.WriteAllBytes(s35Zip, ZipBytes(
            ("S35Wrap/GameSA.ALD", "s35-zip-sa"),
            ("S35Wrap/Data/Bonus.alk", "s35-zip-alk"),
            ("S35Wrap/asleep.asd", "overwrite-save"),
            ("S35Wrap/AliceHubUncensoredCG.ald", "stray-uncensored")));
        await s35Manager.InstallLocalAsync(s35Zip, default);
        GameEntry? s35AfterZip = GameLibrary.ScanGames(multiRoot).FirstOrDefault(g => g.Id == "S35Custom");
        check(File.ReadAllText(s35Sa) == "s35-zip-sa" &&
            File.ReadAllText(Path.Combine(s35Dir, "Data", "Bonus.alk")) == "s35-zip-alk" &&
            File.ReadAllText(s35Save) == "s35-save" &&
            !File.Exists(Path.Combine(s35Dir, "AliceHubUncensoredCG.ald")) && !s35Manager.HasUnmanagedPatch &&
            s35AfterZip is { HasInstalledMod: true, ModSummary: "s35-mod.zip" },
            "System 3.5 local archive MOD unwraps cleanly, preserves loose save, skips uncensored ALD, and reports MOD summary");

        await s35Manager.RestoreVanillaAsync(default);
        GameEntry? s35AfterZipRestore = GameLibrary.ScanGames(multiRoot).FirstOrDefault(g => g.Id == "S35Custom");
        check(File.ReadAllText(s35Sa) == "s35-vanilla-sa" &&
            !Directory.Exists(Path.Combine(s35Dir, "Data")) &&
            File.ReadAllText(s35Save) == "s35-save" &&
            s35Manager.InstalledMod is null &&
            s35AfterZipRestore is { HasInstalledMod: false, ModSummary: null },
            "System 3.5 archive MOD restore restores GameSA.ALD, prunes empty Data dir, and clears MOD badge");

        string s35Folder = Directory.CreateDirectory(Path.Combine(parent, "s35-folder-mod")).FullName;
        string s35Wrap = Directory.CreateDirectory(Path.Combine(s35Folder, "PatchDir")).FullName;
        File.WriteAllText(Path.Combine(s35Wrap, "System39.ini"), "s35-ini");
        File.WriteAllText(Path.Combine(s35Wrap, "GameSA.ALD"), "s35-folder-sa");
        string s35Bgm = Directory.CreateDirectory(Path.Combine(s35Wrap, "bgm")).FullName;
        File.WriteAllText(Path.Combine(s35Bgm, "track01.ogg"), "s35-bgm");
        await s35Manager.InstallLocalFolderAsync(s35Folder, default);
        GameEntry? s35AfterFolder = GameLibrary.ScanGames(multiRoot).FirstOrDefault(g => g.Id == "S35Custom");
        check(File.ReadAllText(s35Sa) == "s35-folder-sa" &&
            File.ReadAllText(Path.Combine(s35Dir, "System39.ini")) == "s35-ini" &&
            File.ReadAllText(Path.Combine(s35Dir, "bgm", "track01.ogg")) == "s35-bgm" &&
            File.ReadAllText(s35Save) == "s35-save" &&
            s35AfterFolder is { HasInstalledMod: true, ModSummary: "s35-folder-mod" },
            "System 3.5 local folder MOD installs wrapped payload and reports folder MOD summary");

        await s35Manager.RestoreVanillaAsync(default);
        GameEntry? s35AfterFolderRestore = GameLibrary.ScanGames(multiRoot).FirstOrDefault(g => g.Id == "S35Custom");
        check(File.ReadAllText(s35Sa) == "s35-vanilla-sa" &&
            !File.Exists(Path.Combine(s35Dir, "System39.ini")) &&
            !Directory.Exists(Path.Combine(s35Dir, "bgm")) &&
            File.ReadAllText(s35Save) == "s35-save" &&
            s35AfterFolderRestore is { HasInstalledMod: false, ModSummary: null },
            "System 3.5 folder MOD restore is lossless and prunes empty bgm dir");

        // 2. System 1-3 game (ADISK.DAT + wrapped MyMod/ADISK.DAT + ACG.DAT + loose save ASLEEP.DAT preserved)
        string s3Dir = Directory.CreateDirectory(Path.Combine(gamesDir, "S3Classic")).FullName;
        string s3Adisk = Path.Combine(s3Dir, "ADISK.DAT");
        string s3Acg = Path.Combine(s3Dir, "ACG.DAT");
        string s3Save = Path.Combine(s3Dir, "ASLEEP.DAT");
        byte[] vanillaAdisk = MakeSystem3DiskBytes("vanilla-adisk");
        byte[] zipAdisk = MakeSystem3DiskBytes("zip-adisk");
        byte[] folderAdisk = MakeSystem3DiskBytes("folder-adisk");
        File.WriteAllBytes(s3Adisk, vanillaAdisk);
        File.WriteAllText(s3Acg, "vanilla-acg");
        File.WriteAllText(s3Save, "s3-save-slot");

        GameEntry? s3Entry = GameLibrary.ScanGames(multiRoot).FirstOrDefault(g => g.Id == "S3Classic");
        check(s3Entry is { Engine: GameEngine.System3, HasInstalledMod: false, ModSummary: null } &&
            OverlayCatalog.IdentifyGame(s3Entry) is null,
            "System 1-3 game with ADISK.DAT and loose ASLEEP.DAT is detected cleanly");
        var s3Manager = new OverlayManager(s3Entry!);

        string s3Zip = Path.Combine(parent, "s3-mod.zip");
        File.WriteAllBytes(s3Zip, ZipBinaryBytes(
            ("MyMod/ADISK.DAT", zipAdisk),
            ("MyMod/ACG.DAT", Encoding.UTF8.GetBytes("zip-acg")),
            ("MyMod/Extra/sub.sco", Encoding.UTF8.GetBytes("zip-sco")),
            ("MyMod/ASLEEP.DAT", Encoding.UTF8.GetBytes("overwrite-s3-save"))));
        await s3Manager.InstallLocalAsync(s3Zip, default);
        GameEntry? s3AfterZip = GameLibrary.ScanGames(multiRoot).FirstOrDefault(g => g.Id == "S3Classic");
        check(File.ReadAllBytes(s3Adisk).SequenceEqual(zipAdisk) &&
            File.ReadAllText(s3Acg) == "zip-acg" &&
            File.ReadAllText(Path.Combine(s3Dir, "Extra", "sub.sco")) == "zip-sco" &&
            File.ReadAllText(s3Save) == "s3-save-slot" &&
            s3AfterZip is { HasInstalledMod: true, ModSummary: "s3-mod.zip" },
            "System 1-3 archive MOD unwraps MyMod/ADISK.DAT + ACG.DAT, preserves ASLEEP.DAT, and updates MOD badge");

        await s3Manager.RestoreVanillaAsync(default);
        GameEntry? s3AfterZipRestore = GameLibrary.ScanGames(multiRoot).FirstOrDefault(g => g.Id == "S3Classic");
        check(File.ReadAllBytes(s3Adisk).SequenceEqual(vanillaAdisk) &&
            File.ReadAllText(s3Acg) == "vanilla-acg" &&
            !Directory.Exists(Path.Combine(s3Dir, "Extra")) &&
            File.ReadAllText(s3Save) == "s3-save-slot" &&
            s3AfterZipRestore is { HasInstalledMod: false, ModSummary: null },
            "System 1-3 archive MOD restore restores ADISK.DAT/ACG.DAT, prunes Extra dir, and preserves ASLEEP.DAT");

        string s3Folder = Directory.CreateDirectory(Path.Combine(parent, "s3-folder-mod")).FullName;
        string s3MyMod = Directory.CreateDirectory(Path.Combine(s3Folder, "MyMod")).FullName;
        File.WriteAllBytes(Path.Combine(s3MyMod, "ADISK.DAT"), folderAdisk);
        File.WriteAllText(Path.Combine(s3MyMod, "ACG.DAT"), "folder-acg");
        File.WriteAllText(Path.Combine(s3MyMod, "ASLEEP.DAT"), "overwrite-s3-save-folder");
        await s3Manager.InstallLocalFolderAsync(s3Folder, default);
        GameEntry? s3AfterFolder = GameLibrary.ScanGames(multiRoot).FirstOrDefault(g => g.Id == "S3Classic");
        check(File.ReadAllBytes(s3Adisk).SequenceEqual(folderAdisk) &&
            File.ReadAllText(s3Acg) == "folder-acg" &&
            File.ReadAllText(s3Save) == "s3-save-slot" &&
            s3AfterFolder is { HasInstalledMod: true, ModSummary: "s3-folder-mod" },
            "System 1-3 local folder MOD unwraps MyMod/, updates ADISK.DAT/ACG.DAT, preserves ASLEEP.DAT, and reports MOD summary");

        await s3Manager.RestoreVanillaAsync(default);
        GameEntry? s3AfterFolderRestore = GameLibrary.ScanGames(multiRoot).FirstOrDefault(g => g.Id == "S3Classic");
        check(File.ReadAllBytes(s3Adisk).SequenceEqual(vanillaAdisk) &&
            File.ReadAllText(s3Acg) == "vanilla-acg" &&
            File.ReadAllText(s3Save) == "s3-save-slot" &&
            s3AfterFolderRestore is { HasInstalledMod: false, ModSummary: null },
            "System 1-3 local folder MOD restore is lossless and clears MOD badge");

        // 3. Non-catalog custom System 4 game (subdir-only MOD NSPic/cg001.qnt, Data/Event.alk, existing subdir, AliceHubUncensoredCG.afa skipped)
        string customS4Dir = Directory.CreateDirectory(Path.Combine(gamesDir, "MyCustomS4")).FullName;
        string customS4Ain = Path.Combine(customS4Dir, "MyCustomS4.ain");
        string existingSubdir = Directory.CreateDirectory(Path.Combine(customS4Dir, "ExistingAssets")).FullName;
        string existingOrig = Path.Combine(existingSubdir, "orig.txt");
        File.WriteAllText(customS4Ain, "custom-vanilla-ain");
        File.WriteAllText(Path.Combine(customS4Dir, "AliceStart.ini"), "GameName = MyCustomS4\n");
        File.WriteAllText(existingOrig, "orig-existing");

        GameEntry? customS4Entry = GameLibrary.ScanGames(multiRoot).FirstOrDefault(g => g.Id == "MyCustomS4");
        check(customS4Entry is { Engine: GameEngine.System4, HasInstalledMod: false, ModSummary: null } &&
            OverlayCatalog.IdentifyGame(customS4Entry) is null,
            "Non-catalog custom System 4 game is detected with null catalog ID");
        var customS4Manager = new OverlayManager(customS4Entry!);

        string nspicZip = Path.Combine(parent, "nspic-mod.zip");
        File.WriteAllBytes(nspicZip, ZipBytes(
            ("NSPic/cg001.qnt", "qnt-bytes"),
            ("AliceHubUncensoredCG.afa", "stray-uncensored")));
        await customS4Manager.InstallLocalAsync(nspicZip, default);
        GameEntry? customAfterZip = GameLibrary.ScanGames(multiRoot).FirstOrDefault(g => g.Id == "MyCustomS4");
        check(File.ReadAllText(Path.Combine(customS4Dir, "NSPic", "cg001.qnt")) == "qnt-bytes" &&
            !File.Exists(Path.Combine(customS4Dir, "cg001.qnt")) &&
            !File.Exists(Path.Combine(customS4Dir, "AliceHubUncensoredCG.afa")) &&
            !customS4Manager.HasUnmanagedPatch &&
            customAfterZip is { HasInstalledMod: true, ModSummary: "nspic-mod.zip" },
            "Non-catalog System 4 subdir-only MOD preserves NSPic/, skips AliceHubUncensoredCG.afa, and reports MOD summary");

        await customS4Manager.RestoreVanillaAsync(default);
        GameEntry? customAfterZipRestore = GameLibrary.ScanGames(multiRoot).FirstOrDefault(g => g.Id == "MyCustomS4");
        check(!File.Exists(Path.Combine(customS4Dir, "NSPic", "cg001.qnt")) &&
            !Directory.Exists(Path.Combine(customS4Dir, "NSPic")) &&
            File.ReadAllText(customS4Ain) == "custom-vanilla-ain" &&
            customAfterZipRestore is { HasInstalledMod: false, ModSummary: null },
            "Non-catalog System 4 restore deletes NSPic/cg001.qnt, prunes empty NSPic dir, and clears MOD badge");

        string customFolder = Directory.CreateDirectory(Path.Combine(parent, "custom-folder-mod")).FullName;
        string customWrap = Directory.CreateDirectory(Path.Combine(customFolder, "OuterWrap")).FullName;
        string customNspicNested = Directory.CreateDirectory(Path.Combine(customWrap, "NSPic", "nested")).FullName;
        File.WriteAllText(Path.Combine(customNspicNested, "cg002.qnt"), "qnt-folder-bytes");
        File.WriteAllText(Path.Combine(customWrap, "alicehubuncensoredcg.afa"), "stray-case-insensitive");
        await customS4Manager.InstallLocalFolderAsync(customFolder, default);
        GameEntry? customAfterFolder = GameLibrary.ScanGames(multiRoot).FirstOrDefault(g => g.Id == "MyCustomS4");
        check(File.ReadAllText(Path.Combine(customS4Dir, "NSPic", "nested", "cg002.qnt")) == "qnt-folder-bytes" &&
            !File.Exists(Path.Combine(customS4Dir, "alicehubuncensoredcg.afa")) &&
            !File.Exists(Path.Combine(customS4Dir, "AliceHubUncensoredCG.afa")) &&
            !customS4Manager.HasUnmanagedPatch &&
            customAfterFolder is { HasInstalledMod: true, ModSummary: "custom-folder-mod" },
            "Non-catalog System 4 local folder MOD strips single outer wrapper while preserving NSPic/nested/ and skipping uncensored CG");

        await customS4Manager.RestoreVanillaAsync(default);
        check(!Directory.Exists(Path.Combine(customS4Dir, "NSPic")) &&
            GameLibrary.ScanGames(multiRoot).First(g => g.Id == "MyCustomS4") is { HasInstalledMod: false, ModSummary: null },
            "Non-catalog System 4 folder restore prunes nested empty NSPic directories cleanly");

        string dataSubdirZip = Path.Combine(parent, "data-subdir.zip");
        File.WriteAllBytes(dataSubdirZip, ZipBytes(("Data/Event.alk", "alk-in-data")));
        await customS4Manager.InstallLocalAsync(dataSubdirZip, default);
        check(File.ReadAllText(Path.Combine(customS4Dir, "Data", "Event.alk")) == "alk-in-data" &&
            !File.Exists(Path.Combine(customS4Dir, "Event.alk")),
            "Known asset subdir Data/ is not unwrapped even when it holds recognized .alk assets");
        await customS4Manager.RestoreVanillaAsync(default);
        check(!Directory.Exists(Path.Combine(customS4Dir, "Data")),
            "Empty Data/ directory added by MOD is pruned on restore");

        string existingSubdirZip = Path.Combine(parent, "existing-subdir.zip");
        File.WriteAllBytes(existingSubdirZip, ZipBytes(("ExistingAssets/added.alk", "alk-in-existing")));
        await customS4Manager.InstallLocalAsync(existingSubdirZip, default);
        check(File.ReadAllText(Path.Combine(existingSubdir, "added.alk")) == "alk-in-existing" &&
            !File.Exists(Path.Combine(customS4Dir, "added.alk")) &&
            File.ReadAllText(existingOrig) == "orig-existing",
            "Existing game subdir is never stripped when locating MOD assets");
        await customS4Manager.RestoreVanillaAsync(default);
        check(!File.Exists(Path.Combine(existingSubdir, "added.alk")) &&
            Directory.Exists(existingSubdir) && File.ReadAllText(existingOrig) == "orig-existing",
            "Restore removes MOD-added file from existing game subdir without pruning non-empty subdir");

        // 4. Haruka catalog markers (BeatBladesHaruka.ain / ChoukouSenninHaruka.ain + CN/JP variants)
        foreach (string marker in new[] { "BeatBladesHaruka.ain", "ChoukouSenninHaruka.ain", "超昂闪忍遥.ain", "超昂閃忍遥.ain" })
        {
            string hDir = Directory.CreateDirectory(Path.Combine(parent, "haruka-" + Guid.NewGuid().ToString("N"))).FullName;
            File.WriteAllText(Path.Combine(hDir, marker), "haruka");
            var hGame = new GameEntry { Id = "haruka", Title = "Haruka", Engine = GameEngine.System4, FolderPath = hDir };
            check(OverlayCatalog.IdentifyGame(hGame) == "haruka",
                $"OverlayCatalog identifies Haruka via {marker}");
        }

        // 5. ZIP entry encoding: GBK (CP936) and Info-ZIP 0x7075 Unicode Path Extra Field in MOD ZIPs
        Encoding.RegisterProvider(CodePagesEncodingProvider.Instance);
        string gbkModZip = Path.Combine(parent, "gbk-mod.zip");
        using (var output = File.Create(gbkModZip))
        using (var archive = new ZipArchive(output, ZipArchiveMode.Create, leaveOpen: false, entryNameEncoding: Encoding.GetEncoding(936)))
        {
            using (var e1 = archive.CreateEntry("MyCustomS4.ain").Open()) e1.Write("gbk-ain"u8);
            using (var e2 = archive.CreateEntry("与.afa").Open()) e2.Write("gbk-afa"u8);
            using (var e3 = archive.CreateEntry("兰斯10.ain").Open()) e3.Write("gbk-rance10"u8);
            using (var e4 = archive.CreateEntry("中文.afa").Open()) e4.Write("gbk-zh"u8);
        }
        await customS4Manager.InstallLocalAsync(gbkModZip, default);
        check(File.ReadAllText(customS4Ain) == "gbk-ain" &&
            File.ReadAllText(Path.Combine(customS4Dir, "与.afa")) == "gbk-afa" &&
            File.ReadAllText(Path.Combine(customS4Dir, "兰斯10.ain")) == "gbk-rance10" &&
            File.ReadAllText(Path.Combine(customS4Dir, "中文.afa")) == "gbk-zh",
            "MOD ZIP decodes CP936 (GBK) filenames cleanly including CP932 halfwidth-katakana collisions (兰斯10.ain / 中文.afa)");
        await customS4Manager.RestoreVanillaAsync(default);
        check(File.ReadAllText(customS4Ain) == "custom-vanilla-ain" &&
            !File.Exists(Path.Combine(customS4Dir, "与.afa")) &&
            !File.Exists(Path.Combine(customS4Dir, "兰斯10.ain")) &&
            !File.Exists(Path.Combine(customS4Dir, "中文.afa")),
            "Restoring GBK MOD ZIP removes all added GBK-named files cleanly");

        // 6. ZIP entry dot-segment normalization: strips '.' while still rejecting '..', leading '/', empty segments, and empty normalized paths
        string dotSegZip = Path.Combine(parent, "dot-segments.zip");
        using (var output = File.Create(dotSegZip))
        using (var archive = new ZipArchive(output, ZipArchiveMode.Create, leaveOpen: false))
        {
            archive.CreateEntry("./");
            archive.CreateEntry("./Data/");
            using (var e1 = archive.CreateEntry("./MyCustomS4.ain").Open()) e1.Write("dot-ain"u8);
            using (var e2 = archive.CreateEntry("./Data/./dot.afa").Open()) e2.Write("dot-afa"u8);
        }
        await customS4Manager.InstallLocalAsync(dotSegZip, default);
        check(File.ReadAllText(customS4Ain) == "dot-ain" &&
            File.ReadAllText(Path.Combine(customS4Dir, "Data", "dot.afa")) == "dot-afa",
            "MOD ZIP strips '.' path segments cleanly before CheckedPath");
        await customS4Manager.RestoreVanillaAsync(default);
        check(File.ReadAllText(customS4Ain) == "custom-vanilla-ain" &&
            !File.Exists(Path.Combine(customS4Dir, "Data", "dot.afa")),
            "Restoring dot-segment MOD ZIP removes added files cleanly");

        foreach (string badEntry in new[] { "./../escape.afa", "/leading.afa", "Data//empty.afa", "." })
        {
            string badZip = Path.Combine(parent, "bad-dot-" + Guid.NewGuid().ToString("N") + ".zip");
            File.WriteAllBytes(badZip, ZipBytes((badEntry, "bad")));
            check(await ThrowsAsync<InvalidDataException>(() => customS4Manager.InstallLocalAsync(badZip, default)),
                $"MOD ZIP still rejects unsafe path '{badEntry}' after dot-segment normalization");
        }

        string unicodeExtraModZip = Path.Combine(parent, "unicode-extra-mod.zip");
        // Stored fallback.ain with a version-1 0x7075 path 資料/日本語.ain and matching filename CRC.
        byte[] unicodeExtraFixture = Convert.FromBase64String(
            "UEsDBBQAAAAAAAAAIQDuQOUFBwAAAAcAAAAMAB0AZmFsbGJhY2suYWludXAZAAGl7iyU6LOH5paZL+aXpeacrOiqni5haW5maXh0dXJlUEsBAhQAFAAAAAAAAAAhAO5A5QUHAAAABwAAAAwAHQAAAAAAAAAAAIABAAAAAGZhbGxiYWNrLmFpbnVwGQABpe4slOizh+aWmS/ml6XmnKzoqp4uYWluUEsFBgAAAAABAAEAVwAAAE4AAAAAAA==");
        File.WriteAllBytes(unicodeExtraModZip, unicodeExtraFixture);
        await customS4Manager.InstallLocalAsync(unicodeExtraModZip, default);
        check(File.ReadAllText(Path.Combine(customS4Dir, "日本語.ain")) == "fixture" &&
            !File.Exists(Path.Combine(customS4Dir, "fallback.ain")),
            "MOD ZIP honors Info-ZIP 0x7075 Unicode path extra field");
        await customS4Manager.RestoreVanillaAsync(default);
        check(!File.Exists(Path.Combine(customS4Dir, "日本語.ain")),
            "Restoring Info-ZIP 0x7075 MOD ZIP removes extracted Unicode file cleanly");

        // Rance 10 MOD UID Manager checks
        check(Rance10UidManager.NormalizeUidInput("604922342518") == "604922342518" &&
            Rance10UidManager.NormalizeUidInput("  DKuid:604922342518\r\n") == "604922342518" &&
            Rance10UidManager.NormalizeUidInput("dkuid: 114514 ") == "114514" &&
            Rance10UidManager.NormalizeUidInput("") is null &&
            Rance10UidManager.NormalizeUidInput("123abc") is null &&
            Rance10UidManager.NormalizeUidInput(new string('9', 33)) is null,
            "Rance10UidManager normalizes valid UIDs and rejects invalid input");
        check(Rance10UidManager.GenerateRandomUid(new DateTime(2026, 12, 24, 15, 0, 0), [6, 7, 8]) == "607492234258",
            "Rance10UidManager generates 12-digit Ribuluo MOD UIDs matching SceneTitle formula");

        string uidDir = Directory.CreateDirectory(Path.Combine(parent, "r10-uid")).FullName;
        Rance10UidState emptyUid = Rance10UidManager.ReadState(uidDir);
        check(emptyUid.Uid is null && !emptyUid.HasUidFile && !emptyUid.IsBoundLocally,
            "Rance10UidManager reports unset state on empty game directory");
        Rance10UidState savedUid = Rance10UidManager.WriteUid(uidDir, "DKuid:604922342518");
        check(savedUid.Uid == "604922342518" && File.ReadAllText(Path.Combine(uidDir, "AsraTest.ini")) == "DKuid:604922342518",
            "Rance10UidManager writes canonical DKuid:<digits> file");
        File.WriteAllText(Path.Combine(uidDir, "AsraBound.ini"), "\uFEFFbound:604922342518\r\n");
        check(Rance10UidManager.ReadState(uidDir).IsBoundLocally,
            "Rance10UidManager detects local bind cache with BOM and CRLF");
        Rance10UidState updatedUid = Rance10UidManager.WriteUid(uidDir, "114514");
        check(updatedUid.Uid == "114514" && !updatedUid.HasBoundFile && !updatedUid.IsBoundLocally,
            "Rance10UidManager clears stale AsraBound.ini when UID changes");
        File.WriteAllText(Path.Combine(uidDir, "AsraBound.ini"), "bound:114514");
        Rance10UidState resetBind = Rance10UidManager.ClearBoundCache(uidDir);
        check(resetBind.Uid == "114514" && !resetBind.HasBoundFile,
            "Rance10UidManager resets local bind cache without removing UID");
        File.WriteAllText(Path.Combine(uidDir, "AsraBound.ini"), "bound:114514");
        Rance10UidState clearedUid = Rance10UidManager.ClearUid(uidDir);
        check(clearedUid.Uid is null && !clearedUid.HasUidFile && !clearedUid.HasBoundFile,
            "Rance10UidManager clears AsraTest.ini and AsraBound.ini");

        string conflictDir = Directory.CreateDirectory(Path.Combine(parent, "r10-uid-conflict")).FullName;
        string iniContent = "CodeName = \"Rance10.ain\"\r\nGameName = \"Rance 10\"\r\n";
        File.WriteAllText(Path.Combine(conflictDir, "AsraTest.ini"), iniContent);
        check(Rance10UidManager.ReadState(conflictDir).IsLaunchConfigConflict,
            "Rance10UidManager detects CodeName= System 4 launch config conflict");
        bool writeBlocked = false;
        try { Rance10UidManager.WriteUid(conflictDir, "604922342518"); }
        catch (Rance10UidConflictException) { writeBlocked = true; }
        bool clearBlocked = false;
        try { Rance10UidManager.ClearUid(conflictDir); }
        catch (Rance10UidConflictException) { clearBlocked = true; }
        check(writeBlocked && clearBlocked && File.ReadAllText(Path.Combine(conflictDir, "AsraTest.ini")) == iniContent,
            "Rance10UidManager refuses to overwrite or delete System 4 launch config AsraTest.ini");
    }

    private static byte[] MakeSystem3DiskBytes(string tag)
    {
        byte[] bytes = new byte[512];
        bytes[0] = 1; // link sector = 1
        bytes[1] = 0;
        bytes[2] = 2; // data sector = 2 (> link, (2 - 1) * 256 < 512)
        bytes[3] = 0;
        byte[] tagBytes = Encoding.UTF8.GetBytes(tag);
        Array.Copy(tagBytes, 0, bytes, 16, Math.Min(tagBytes.Length, bytes.Length - 16));
        return bytes;
    }

    private static byte[] ZipBinaryBytes(params (string Path, byte[] Contents)[] files)
    {
        using var bytes = new MemoryStream();
        using (var zip = new ZipArchive(bytes, ZipArchiveMode.Create, leaveOpen: true))
        {
            foreach (var file in files)
            {
                using var entry = zip.CreateEntry(file.Path).Open();
                entry.Write(file.Contents, 0, file.Contents.Length);
            }
        }
        return bytes.ToArray();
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
