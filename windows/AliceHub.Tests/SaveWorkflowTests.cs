using System.IO.Compression;
using System.Text;
using AliceHub.Core;

internal static class SaveWorkflowTests
{
    private static async Task<GameEntry> LinkRecoveryFixtureAsync(string data, string source, string alias)
    {
        if (OperatingSystem.IsWindows())
            return await GameImporter.ImportFolderAsync(data, source, true);

        // The Windows importer creates an NTFS junction. Exercise the same on-disk layout on Unix.
        string link = Path.Combine(PortablePaths.GetGamesDirectory(data), alias);
        Directory.CreateSymbolicLink(link, source);
        var game = GameLibrary.ScanGames(data).Single(game => game.FolderPath == link);
        Directory.CreateDirectory(game.SaveDirectory!);
        return game;
    }

    private static async Task CheckRecoveryAsync(string root, Action<bool, string> check)
    {
        string pending = Path.Combine(root, "review-only");
        string interrupted = Path.Combine(pending, ".staging", $"reinstall-prev-game-{Guid.NewGuid():N}");
        Directory.CreateDirectory(interrupted);
        check(new SaveManagementService(pending).ListUnlinkedSaves().Count == 0 &&
            Directory.Exists(interrupted) && !Directory.Exists(Path.Combine(pending, "games")),
            "Reviewing unlinked saves does not publish a pending reinstall or create a game library");

        string data = Path.Combine(root, "legacy-recovery");
        string source = Path.Combine(root, "recovery-external", "intr");
        Directory.CreateDirectory(source);
        byte[] disk = new byte[1024];
        disk[0] = 1;
        disk[2] = 2;
        File.WriteAllBytes(Path.Combine(source, "ADISK.DAT"), disk);
        await GameImporter.ImportFolderAsync(data, source, false);
        var old = await LinkRecoveryFixtureAsync(data, source, "intr_2");
        var service = new SaveManagementService(data);
        var oldTarget = service.CreateTarget(old, "再読込-外部");
        byte[] slot = [42, 5, 2];
        byte[] other = [44, 6];
        File.WriteAllBytes(Path.Combine(oldTarget.Directory, "ASLEEP_A.DAT"), slot);
        File.WriteAllBytes(Path.Combine(oldTarget.Directory, "ASLEEP_B.DAT"), other);
        File.WriteAllBytes(Path.Combine(old.SaveDirectory!, "ASLEEP_C.DAT"), other);
        await service.CreateBackupAsync(oldTarget.Id, default);
        string originalZip = Directory.GetFiles(Path.Combine(data, "backups"), "*.zip", SearchOption.AllDirectories).Single();
        byte[] zipBytes = File.ReadAllBytes(originalZip);

        GameLibrary.UninstallGame(old);
        var relinked = await LinkRecoveryFixtureAsync(data, source, "intr_3");
        check(old.Id == "intr_2" && relinked.Id == "intr_3" && relinked.SaveIdentityKey != old.SaveIdentityKey,
            "Recovery recreates the old build's missing intr_2 and new intr_3 link without a target record");
        var destination = service.CreateTarget(relinked, "explicit destination");
        File.WriteAllBytes(Path.Combine(destination.Directory, "ASLEEP_A.DAT"), [99]);
        await service.CreateBackupAsync(destination.Id, default);
        var sources = service.ListUnlinkedSaves();
        var profile = sources.Single(item => item.Kind == SaveRecoveryKind.Profile);
        var backup = sources.Single(item => item.Kind == SaveRecoveryKind.Backup);
        var folder = sources.Single(item => item.Kind == SaveRecoveryKind.LinkedFolder);
        check(profile.StoredIdentity == backup.StoredIdentity && profile.Target == "再読込-外部" && backup.Target == profile.Target &&
            profile.SaveIdentityKey is null && profile.ExternalPath is null && profile.PcEngine == GameEngine.Unknown &&
            profile.Files.Select(f => f.Size).SequenceEqual(new long[] { 3, 2 }) && folder.StoredIdentity == "games/intr_2",
            "Recovery lists orphan profiles, default linked saves and backup metadata without guessing identity or external path");

        string outside = Path.Combine(root, "recovered-output");
        string exported = Path.Combine(outside, "slot.dat");
        await service.ExportRecoveryAsync(profile.Location, new(SaveExportLayout.File, SaveExportFormat.Raw, exported, "ASLEEP_A.DAT"), default);
        string archive = Path.Combine(outside, "archive.zip");
        await service.ExportRecoveryAsync(backup.Location, new(SaveExportLayout.Zip, SaveExportFormat.Raw, archive), default);
        string packed = Path.Combine(outside, "profile.zip");
        await service.ExportRecoveryAsync(profile.Location, new(SaveExportLayout.Zip, SaveExportFormat.Raw, packed), default);
        using (var zip = ZipFile.OpenRead(packed))
            check(zip.GetEntry("SaveData/ASLEEP_A.DAT")?.Length == 3 && zip.GetEntry("SaveData/ASLEEP_B.DAT")?.Length == 2,
                "Recovery ZIP preserves original names and sizes");
        check(File.ReadAllBytes(exported).SequenceEqual(slot) && File.ReadAllBytes(archive).SequenceEqual(zipBytes),
            "Recovery exports original file and backup ZIP bytes");
        check(await Throws<IOException>(() => service.ExportRecoveryAsync(profile.Location,
                new(SaveExportLayout.File, SaveExportFormat.Raw, exported, "ASLEEP_B.DAT"), default)) &&
            File.ReadAllBytes(exported).SequenceEqual(slot), "Recovery export never replaces an existing file");
        string unknownPc = Path.Combine(outside, "unknown-pc.zip");
        check(await Throws<IOException>(() => service.ExportRecoveryAsync(profile.Location,
                new(SaveExportLayout.Zip, SaveExportFormat.Pc, unknownPc), default)) && !File.Exists(unknownPc),
            "A matching game name does not allow PC export without the recorded save identity");
        check(await Throws<IOException>(() => service.ExportRecoveryAsync(folder.Location,
                new(SaveExportLayout.Zip, SaveExportFormat.Raw, Path.Combine(data, "unsafe.zip")), default)),
            "Recovery cannot export into the data directory");

        var plan = await service.PlanRecoveryCopyAsync(backup.Location, destination.Id, default);
        check(plan.DestinationFiles.SequenceEqual(["ASLEEP_A.DAT", "ASLEEP_B.DAT"]) &&
            plan.Conflicts.SequenceEqual(["ASLEEP_A.DAT"]) && plan.FilesToRemove == 0 &&
            !File.Exists(Path.Combine(destination.Directory, "ASLEEP_B.DAT")),
            "The preview lists all planned slots and conflicts before writing any files");
        check(await Throws<IOException>(() => service.ApplyAsync(plan, SaveConflictPolicy.Overwrite, default)),
            "Even a confirmed overwrite cannot replace a save during recovery");
        var copied = await service.ApplyAsync(plan, SaveConflictPolicy.Skip, default);
        check(copied is { Written: 1, Skipped: 1 } &&
            File.ReadAllBytes(Path.Combine(destination.Directory, "ASLEEP_A.DAT")).SequenceEqual(new byte[] { 99 }) &&
            File.ReadAllBytes(Path.Combine(destination.Directory, "ASLEEP_B.DAT")).SequenceEqual(other) &&
            File.ReadAllBytes(Path.Combine(oldTarget.Directory, "ASLEEP_A.DAT")).SequenceEqual(slot) &&
            File.ReadAllBytes(Path.Combine(oldTarget.Directory, "ASLEEP_B.DAT")).SequenceEqual(other) &&
            File.ReadAllBytes(originalZip).SequenceEqual(zipBytes),
            "Recovery copies only non-conflicting slots and leaves the orphan save and backup intact");
        var stale = await service.PlanRecoveryCopyAsync(folder.Location, destination.Id, default);
        LinkedFolders.Unlink(data, relinked.FolderPath);
        check(await Throws<IOException>(() => service.ApplyAsync(stale, SaveConflictPolicy.Skip, default)) &&
            !File.Exists(Path.Combine(destination.Directory, "ASLEEP_C.DAT")),
            "An unlinked destination invalidates the recovery preview");
        var recorded = service.ListUnlinkedSaves().Single(item => item.Kind == SaveRecoveryKind.Profile &&
            item.Target == destination.Name);
        string pc = Path.Combine(outside, "pc-slot.dat");
        await service.ExportRecoveryAsync(recorded.Location,
            new(SaveExportLayout.File, SaveExportFormat.Pc, pc, "ASLEEP_B.DAT"), default);
        check(recorded.SaveIdentityKey == relinked.SaveIdentityKey && recorded.ExternalPath == source &&
            recorded.PcEngine == GameEngine.System3 && File.ReadAllBytes(pc).SequenceEqual(other),
            "An exact recorded linked identity and detectable original game enable byte-preserving System 3 PC export");
        var installed = GameLibrary.ScanGames(data).Single();
        var local = service.ListTargets(installed).Single();
        var reconnectedPlan = await service.PlanRecoveryCopyAsync(recorded.Location, local.Id, default);
        var reconnected = await LinkRecoveryFixtureAsync(data, source, "intr_3");
        check(await Throws<IOException>(() => service.ApplyAsync(reconnectedPlan, SaveConflictPolicy.Skip, default)) &&
            !service.ListUnlinkedSaves().Any(item => item.Location == recorded.Location),
            "Reconnecting the source removes it from recovery and invalidates stale previews");

        var active = service.ListTargets(reconnected).Single(t => t.Id.Profile == "default");
        File.WriteAllBytes(Path.Combine(active.Directory, "ASLEEP_A.DAT"), slot);
        var inherited = await service.CreateBackupAsync(active.Id, default);
        LinkedFolders.Unlink(data, reconnected.FolderPath);
        Directory.CreateDirectory(reconnected.FolderPath);
        File.WriteAllBytes(Path.Combine(reconnected.FolderPath, "ADISK.DAT"), disk);
        File.WriteAllText(Path.Combine(reconnected.FolderPath, ".alicehub-online.json"),
            System.Text.Json.JsonSerializer.Serialize(new OnlineInstallMetadata("1", 0)
                { PreviousLinkedSaveIdentityKey = recorded.SaveIdentityKey }));
        var converted = GameLibrary.ScanGames(data).Single(game => game.Id == "intr_3");
        var convertedTarget = service.ListTargets(converted).Single();
        var unclaimed = service.ListUnlinkedSaves();
        check(service.ListBackups(convertedTarget.Id).Any(entry => entry.Id.Name == inherited.Id.Name) &&
            !unclaimed.Any(item => item.Location.EndsWith(inherited.Id.Name, StringComparison.Ordinal)) &&
            unclaimed.Any(item => item.Kind == SaveRecoveryKind.Backup && item.Target == destination.Name),
            "Converted installs retain their default backup history while missing custom targets remain recoverable");
    }

    private static async Task CheckSystem4RecoveryAsync(string root, Action<bool, string> check)
    {
        string data = Path.Combine(root, "recovery-system4");
        string source = Path.Combine(root, "external # 日本語", "oldgame");
        Directory.CreateDirectory(source);
        File.WriteAllText(Path.Combine(source, "System40.ini"), "SaveFolder = SaveDataCN");
        var link = await LinkRecoveryFixtureAsync(data, source, "oldgame");
        var codec = new CopyCodec();
        var service = new SaveManagementService(data, codec: codec);
        var target = service.CreateTarget(link, "slot 2");
        File.WriteAllBytes(Path.Combine(target.Directory, "slot.asd"), [1, 2, 3]);
        File.WriteAllText(Path.Combine(target.Directory, "debug.rsm"), """{"debug":true}""");
        File.WriteAllText(Path.Combine(target.Directory, "slot.asd.bak"), "support");
        LinkedFolders.Unlink(data, link.FolderPath);
        var profile = service.ListUnlinkedSaves().Single(item => item.Kind == SaveRecoveryKind.Profile);
        string output = Path.Combine(root, "recovered-pc.zip");
        var bundle = await service.ExportRecoveryAsync(profile.Location, new(SaveExportLayout.Zip, SaveExportFormat.Pc, output), default);
        using (var zip = ZipFile.OpenRead(output))
            check(profile.PcEngine == GameEngine.System4 && codec.LastGame?.FolderPath == source &&
                bundle is { Files: 1, Skipped: 2 } && zip.Entries.Single().FullName == "SaveDataCN/slot.asd",
                "PC recovery uses the verified external System 4 game and SaveFolder, omitting support and debug files (test codec)");
        Directory.Move(source, source + "-offline");
        string badOutput = Path.Combine(root, "missing-game.zip");
        check(await Throws<IOException>(() => service.ExportRecoveryAsync(profile.Location,
                new(SaveExportLayout.Zip, SaveExportFormat.Pc, badOutput), default)) && !File.Exists(badOutput),
            "PC export rechecks availability even if the previously selected source was verified");
    }

    public static async Task RunAsync(string root, string? engineDirectory, Action<bool, string> check)
    {
        await CheckRecoveryAsync(root, check);
        await CheckSystem4RecoveryAsync(root, check);
        string data = Path.Combine(root, "save-workflows");
        string gameRoot = Path.Combine(data, "games", "fixture");
        string defaultRoot = Path.Combine(gameRoot, "SaveData");
        string inbound = Path.Combine(data, "inbound");
        Directory.CreateDirectory(gameRoot);
        Directory.CreateDirectory(inbound);
        File.WriteAllText(Path.Combine(gameRoot, "PrinceSA.ald"), "scenario");

        var game = new GameEntry
        {
            Id = "fixture", InstanceId = "games/fixture", Title = "Save fixture",
            FolderPath = gameRoot, SaveDirectory = defaultRoot, Engine = GameEngine.System35,
        };
        var tracker = new TestTracker();
        var saves = new SaveManagementService(data, tracker);
        var primary = saves.ListTargets(game).Single().Id;
        var alternate = saves.CreateTarget(game, "第二部");
        saves.SelectTarget(game, alternate.Id);
        check(new SaveManagementService(data).ListTargets(game).Single(target => target.IsSelected).Id == alternate.Id,
            "Save target selection persists across service instances");
        check(SaveManagementService.ResolveSelectedDirectory(data, game) == alternate.Directory,
            "The launch and game detail resolver returns the newly selected custom directory");
        saves.SelectTarget(game, primary);
        check(SaveManagementService.ResolveSelectedDirectory(data, game) == defaultRoot,
            "The launch and game detail resolver returns to the default directory after switching back");
        check(saves.ListFiles(alternate.Id).Count == 0, "New save target starts isolated");

        string first = Path.Combine(inbound, "PRINCESA.ASD");
        File.WriteAllText(first, "old");
        await saves.ApplyAsync(await saves.PlanImportAsync(primary, new SaveImportSource.Files([first]), default),
            SaveConflictPolicy.Reject, default);
        string installed = Path.Combine(defaultRoot, "Princesa.asd");
        check(File.ReadAllText(installed) == "old", "System 3.5 slot import adopts the scenario prefix spelling");

        File.WriteAllText(first, "new");
        var plan = await saves.PlanImportAsync(primary, new SaveImportSource.Files([first]), default);
        check(plan.Conflicts.SequenceEqual(["Princesa.asd"]), "Import previews case-insensitive conflicts");
        check(await Throws<IOException>(() => saves.ApplyAsync(plan, SaveConflictPolicy.Reject, default)) &&
            File.ReadAllText(installed) == "old", "Reject policy keeps the original bytes");
        check((await saves.ApplyAsync(plan, SaveConflictPolicy.Skip, default)).Skipped == 1 &&
            File.ReadAllText(installed) == "old", "Skip policy keeps the original bytes");
        tracker.Running = true;
        check(await Throws<GameInstanceBusyException>(() => saves.ApplyAsync(plan, SaveConflictPolicy.Overwrite, default)) &&
            tracker.LastInstance == game.InstanceId && tracker.LastSaveDirectory == defaultRoot,
            "Save mutations take the shared instance/path guard even after confirmation");
        tracker.Running = false;
        await saves.ApplyAsync(plan, SaveConflictPolicy.Overwrite, default);
        check(File.ReadAllText(installed) == "new", "Confirmed overwrite updates the save");

        var stale = await saves.PlanImportAsync(primary, new SaveImportSource.Files([first]), default);
        File.WriteAllText(installed, "updated elsewhere");
        check(await Throws<IOException>(() => saves.ApplyAsync(stale, SaveConflictPolicy.Overwrite, default)),
            "An overwrite plan cannot replace an unreviewed change");

        string second = Path.Combine(inbound, "zzz.sav");
        File.WriteAllText(second, "incoming");
        string locked = Path.Combine(defaultRoot, "zzz.sav");
        File.WriteAllText(locked, "locked original");
        var failing = await saves.PlanImportAsync(primary, new SaveImportSource.Files([first, second]), default);
        using (File.Open(locked, FileMode.Open, FileAccess.Read, FileShare.Read))
        {
            if (OperatingSystem.IsWindows())
            {
                check(await Throws<IOException>(() => saves.ApplyAsync(failing, SaveConflictPolicy.Overwrite, default)),
                    "Injected second-file sharing failure rejects the transaction");
                check(File.ReadAllText(installed) == "updated elsewhere" && File.ReadAllText(locked) == "locked original",
                    "Mid-commit failure restores the earlier overwritten save byte-for-byte");
            }
        }

        string zipFile = Path.Combine(data, "android.zip");
        using (var zip = ZipFile.Open(zipFile, ZipArchiveMode.Create))
        {
            zip.CreateEntry(".alicehub-save-layout-v1");
            using var stream = new StreamWriter(zip.CreateEntry("SaveData/記録/进度.asd").Open());
            stream.Write("CJK");
        }
        await saves.ApplyAsync(await saves.PlanImportAsync(alternate.Id, new SaveImportSource.Zip(zipFile), default),
            SaveConflictPolicy.Reject, default);
        check(File.ReadAllText(Path.Combine(alternate.Directory, "記録", "进度.asd")) == "CJK",
            "Android ZIP wrapper imports a nested CJK save without changing its bytes");
        string oldZip = Path.Combine(data, "old-pc.zip");
        using (var zip = ZipFile.Open(oldZip, ZipArchiveMode.Create, Encoding.GetEncoding(936)))
        {
            using var stream = new StreamWriter(zip.CreateEntry("SaveData/王子_M1.asd").Open());
            stream.Write("legacy archive name");
        }
        await saves.ApplyAsync(await saves.PlanImportAsync(alternate.Id, new SaveImportSource.Zip(oldZip), default),
            SaveConflictPolicy.Reject, default);
        check(File.Exists(Path.Combine(alternate.Directory, "王子_M1.asd")), "Unflagged GBK ZIP paths are decoded as CJK");

        string outgoing = Path.Combine(data, "export");
        await saves.ExportAsync(alternate.Id, new(SaveExportLayout.Directory, SaveExportFormat.Raw, outgoing), default);
        var raw = await saves.PlanImportAsync(primary, new SaveImportSource.Directory(outgoing), default);
        await saves.ApplyAsync(raw, SaveConflictPolicy.Reject, default);
        string savedZip = Path.Combine(data, "win-export.zip");
        await saves.ExportAsync(alternate.Id, new(SaveExportLayout.Zip, SaveExportFormat.Raw, savedZip), default);
        using (var zip = ZipFile.OpenRead(savedZip))
            check(zip.GetEntry(".alicehub-save-layout-v1") is not null && zip.GetEntry("SaveData/記録/进度.asd") is not null,
                "Raw export uses the Android ZIP marker and preserves relative names");
        string pcm = Path.Combine(data, "pc-single.asd");
        await saves.ExportAsync(alternate.Id, new(SaveExportLayout.File, SaveExportFormat.Pc, pcm, "記録/进度.asd"), default);
        check(File.ReadAllText(pcm) == "CJK", "System 3.5 PC single-file export retains original bytes");
        string legacyExport = Path.Combine(data, "PC export");
        Directory.CreateDirectory(legacyExport);
        string system35Export = Path.Combine(legacyExport, "Princesa.asd");
        var system35Result = await saves.ExportAsync(primary,
            new(SaveExportLayout.File, SaveExportFormat.Pc, system35Export, "Princesa.asd"), default);
        check(system35Result is { Files: 1, Converted: 0 } &&
            File.ReadAllBytes(system35Export).SequenceEqual(File.ReadAllBytes(installed)),
            "System 3.5 PC export preserves the selected slot bytes at its default filename");

        string system3Root = Path.Combine(data, "games", "system3");
        string system3SaveRoot = Path.Combine(system3Root, "SaveData");
        Directory.CreateDirectory(system3SaveRoot);
        var system3 = new GameEntry
        {
            Id = "system3", InstanceId = "games/system3", Title = "System 3 fixture",
            FolderPath = system3Root, SaveDirectory = system3SaveRoot, Engine = GameEngine.System3,
        };
        string system3Save = Path.Combine(system3SaveRoot, "ASLEEP_A.DAT");
        byte[] system3Bytes = [0, 0xff, 0x0a, 0x81];
        File.WriteAllBytes(system3Save, system3Bytes);
        string system3Export = Path.Combine(legacyExport, Path.GetFileName(system3Save));
        var system3Result = await saves.ExportAsync(saves.ListTargets(system3).Single().Id,
            new(SaveExportLayout.File, SaveExportFormat.Pc, system3Export, Path.GetFileName(system3Save)), default);
        check(system3Result is { Files: 1, Converted: 0 } &&
            File.ReadAllBytes(system3Export).SequenceEqual(system3Bytes),
            "System 3 PC export writes an unchanged legacy DAT slot without a System 4 codec");

        var copy = saves.PlanFileChange(primary, new(SaveFileAction.Copy, "Princesa.asd", "copy.asd"));
        await saves.ApplyAsync(copy, SaveConflictPolicy.Reject, default);
        await saves.ApplyAsync(saves.PlanFileChange(primary, new(SaveFileAction.Rename, "copy.asd", "renamed.asd")), SaveConflictPolicy.Reject, default);
        var backup = await saves.CreateBackupAsync(primary, default);
        check(saves.ListBackups(primary).Any(item => item.Id == backup.Id) && saves.ListBackups(alternate.Id).Count == 0,
            "Backup history is scoped to the save target");
        await saves.ApplyAsync(saves.PlanFileChange(primary, new(SaveFileAction.Delete, "renamed.asd")), SaveConflictPolicy.Reject, default);
        await saves.ApplyAsync(await saves.PlanRestoreAsync(primary, backup.Id, default), SaveConflictPolicy.Overwrite, default);
        check(File.Exists(Path.Combine(defaultRoot, "renamed.asd")) && !File.Exists(Path.Combine(defaultRoot, "copy.asd")),
            "Copy, rename, delete, and backup restore use transactional save mutations");

        File.WriteAllText(Path.Combine(gameRoot, "Asleep.asd"), "legacy");
        File.WriteAllText(Path.Combine(gameRoot, "PRINCESA.ASD"), "must not overwrite");
        var migrated = await saves.MigrateLegacyPcAsync(primary, default);
        check(migrated.Written == 1 && migrated.Skipped >= 1 &&
            File.ReadAllText(Path.Combine(defaultRoot, "asleep.asd")) == "legacy" &&
            File.ReadAllText(installed) == "updated elsewhere",
            "Legacy migration normalizes loose names without overwriting active saves");
        await saves.ApplyAsync(saves.PlanFileChange(primary, new(SaveFileAction.Clear)), SaveConflictPolicy.Reject, default);
        check(saves.ListFiles(primary).Count == 0 && saves.ListFiles(alternate.Id).Count == 2 &&
            File.Exists(Path.Combine(gameRoot, "PrinceSA.ald")), "Clear does not delete other targets or game files");

        await CheckBackupRetentionAndDeleteAsync(data, check);
        await CheckSystem4Async(data, engineDirectory, check);
    }

    private static async Task CheckBackupRetentionAndDeleteAsync(string root, Action<bool, string> check)
    {
        string retentionData = Path.Combine(root, "backup-retention");
        string gameRoot = Path.Combine(retentionData, "games", "retention-game");
        string saveRoot = Path.Combine(gameRoot, "SaveData");
        Directory.CreateDirectory(saveRoot);
        File.WriteAllText(Path.Combine(gameRoot, "retention.ain"), "ain");
        string slotPath = Path.Combine(saveRoot, "slot01.asd");

        var game = new GameEntry
        {
            Id = "retention-game", InstanceId = "games/retention-game", Title = "Retention Game",
            FolderPath = gameRoot, SaveDirectory = saveRoot, Engine = GameEngine.System4,
        };
        var tracker = new TestTracker();
        var service = new SaveManagementService(retentionData, tracker);
        var target = service.ListTargets(game).Single();
        var otherTarget = service.CreateTarget(game, "other");
        File.WriteAllText(Path.Combine(otherTarget.Directory, "slot01.asd"), "other-target");

        bool invalidCapRejected = false;
        try { _ = new SaveManagementService(retentionData, tracker, maxRetainedBackups: 0); }
        catch (ArgumentOutOfRangeException) { invalidCapRejected = true; }
        check(invalidCapRejected, "SaveManagementService rejects backup retention cap below 1");

        // Default retention cap keeps newest 5 backups per target and prunes oldest.
        var created = new List<SaveBackup>();
        DateTime baseTime = new(2026, 12, 16, 10, 0, 0, DateTimeKind.Utc);
        for (int i = 1; i <= 7; i++)
        {
            File.WriteAllText(slotPath, $"version-{i}");
            var b = await service.CreateBackupAsync(target.Id, default);
            string zipPath = service.GetBackupPath(b);
            File.SetLastWriteTimeUtc(zipPath, baseTime.AddMinutes(i));
            created.Add(b);
        }

        var remaining = service.ListBackups(target.Id);
        var keptNames = remaining.Select(b => b.Id.Name).ToHashSet(StringComparer.OrdinalIgnoreCase);
        check(
            remaining.Count == SaveManagementService.MaxRetainedBackups &&
            !keptNames.Contains(created[0].Id.Name) &&
            !keptNames.Contains(created[1].Id.Name) &&
            created.Skip(2).All(b => keptNames.Contains(b.Id.Name)) &&
            !File.Exists(service.GetBackupPath(created[0])) &&
            !File.Exists(service.GetBackupPath(created[1])),
            "CreateBackupAsync prunes oldest backups beyond default cap of 5 and keeps newest 5");

        // Custom retention cap override works independently.
        var cappedService = new SaveManagementService(retentionData, tracker, maxRetainedBackups: 2);
        cappedService.ListTargets(game);
        File.WriteAllText(slotPath, "version-8");
        var newest = await cappedService.CreateBackupAsync(target.Id, default);
        File.SetLastWriteTimeUtc(cappedService.GetBackupPath(newest), baseTime.AddMinutes(8));
        var afterCustomCap = cappedService.ListBackups(target.Id);
        check(afterCustomCap.Count == 2 && afterCustomCap.Any(b => b.Id.Name == newest.Id.Name),
            "SaveManagementService respects custom maxRetainedBackups cap");

        // DeleteBackupAsync deletes targeted backup and leaves others intact.
        var toDelete = afterCustomCap.Last();
        string deletedPath = service.GetBackupPath(toDelete);
        await service.DeleteBackupAsync(target.Id, toDelete.Id, default);
        check(!File.Exists(deletedPath) && service.ListBackups(target.Id).Count == 1 &&
            service.ListBackups(target.Id).Single().Id.Name == newest.Id.Name,
            "DeleteBackupAsync removes the selected backup and preserves remaining backups");

        // Safety checks: missing, wrong target, traversal, non-zip, running lock, symlink.
        string outsideZip = Path.Combine(retentionData, "backups", "outside.zip");
        Directory.CreateDirectory(Path.GetDirectoryName(outsideZip)!);
        File.WriteAllText(outsideZip, "do-not-delete");

        bool rejectedMissing = await Throws<FileNotFoundException>(() =>
            service.DeleteBackupAsync(target.Id, toDelete.Id, default));
        bool rejectedWrongTarget = await Throws<IOException>(() =>
            service.DeleteBackupAsync(otherTarget.Id, newest.Id, default));
        bool rejectedTraversal = await Throws<IOException>(() =>
            service.DeleteBackupAsync(target.Id, new SaveBackupId(target.Id, "../outside.zip"), default));
        bool rejectedNested = await Throws<IOException>(() =>
            service.DeleteBackupAsync(target.Id, new SaveBackupId(target.Id, "sub/bad.zip"), default));
        bool rejectedHidden = await Throws<IOException>(() =>
            service.DeleteBackupAsync(target.Id, new SaveBackupId(target.Id, ".hidden.zip"), default));
        bool rejectedNonZip = await Throws<IOException>(() =>
            service.DeleteBackupAsync(target.Id, new SaveBackupId(target.Id, "notes.txt"), default));

        tracker.Running = true;
        bool rejectedRunning = await Throws<GameInstanceBusyException>(() =>
            service.DeleteBackupAsync(target.Id, newest.Id, default));
        tracker.Running = false;

        bool symlinkSafe = true;
        if (!OperatingSystem.IsWindows())
        {
            string externalVictim = Path.Combine(root, "backup-symlink-victim.zip");
            File.WriteAllText(externalVictim, "external-victim");
            string backupDir = Path.GetDirectoryName(service.GetBackupPath(newest))!;
            string symlinkBackup = Path.Combine(backupDir, "symlink-backup.zip");
            File.CreateSymbolicLink(symlinkBackup, externalVictim);
            bool rejectedSymlink = await Throws<IOException>(() =>
                service.DeleteBackupAsync(target.Id, new SaveBackupId(target.Id, "symlink-backup.zip"), default));
            symlinkSafe = rejectedSymlink && File.Exists(externalVictim);
            File.Delete(symlinkBackup);
        }

        check(rejectedMissing && rejectedWrongTarget && rejectedTraversal && rejectedNested &&
            rejectedHidden && rejectedNonZip && rejectedRunning && symlinkSafe &&
            File.Exists(outsideZip) && File.Exists(service.GetBackupPath(newest)),
            "DeleteBackupAsync enforces missing, target ownership, traversal, hidden, extension, running-game, and symlink guards");
    }

    private static async Task CheckSystem4Async(string root, string? engineDirectory, Action<bool, string> check)
    {
        string gameRoot = Path.Combine(root, "system4", "日本語");
        Directory.CreateDirectory(gameRoot);
        var game = new GameEntry
        {
            Id = "s4", InstanceId = "games/s4", Title = "System 4 fixture", FolderPath = gameRoot, Engine = GameEngine.System4,
        };
        var codec = new System4SaveCodec(engineDirectory);
        var saves = new SaveManagementService(root, codec: codec);
        SaveTarget target = saves.ListTargets(game).Single();
        Directory.CreateDirectory(target.Directory);
        string incoming = Path.Combine(root, "愴崙儔儞僗_Sys.ASD");
        File.WriteAllText(incoming, "legacy Japanese name");
        await saves.ApplyAsync(await saves.PlanImportAsync(target.Id, new SaveImportSource.Files([incoming]), default),
            SaveConflictPolicy.Reject, default);
        check(File.Exists(Path.Combine(target.Directory, "戦国ランス_Sys.ASD")),
            "Legacy Shift-JIS names previously decoded as GBK are repaired without touching save bytes");
        string debug = Path.Combine(target.Directory, "debug.rsm");
        File.WriteAllText(debug, """{"debug":true}""");
        var kind = await saves.IdentifyAsync(target.Id, "debug.rsm", default);
        check(kind.Kind == SaveFileKind.JsonDebug && await Throws<IOException>(() => saves.ExportAsync(target.Id,
            new(SaveExportLayout.File, SaveExportFormat.Pc, Path.Combine(root, "pc-debug.rsm"), "debug.rsm"), default)),
            "JSON debug files are identified and cannot be exported as original PC saves");
        var bundleService = new SaveManagementService(root, codec: new CopyCodec());
        bundleService.ListTargets(game);
        string pcBundle = Path.Combine(root, "pc-bundle.zip");
        var bundle = await bundleService.ExportAsync(target.Id,
            new(SaveExportLayout.Zip, SaveExportFormat.Pc, pcBundle), default);
        using (var zip = ZipFile.OpenRead(pcBundle))
            check(bundle.Files == 1 && bundle.Skipped == 1 && zip.GetEntry("SaveData/debug.rsm") is null,
                "Bulk PC export omits JSON debug files and reports them as skipped");

        if (engineDirectory is null || PortablePaths.FindEngineExecutable(GameEngine.System4, engineDirectory) is null)
            return;
        static void Fixture(string path, Action<BinaryWriter> fill)
        {
            using var payload = new MemoryStream();
            using (var writer = new BinaryWriter(payload, Encoding.ASCII, leaveOpen: true))
                fill(writer);
            using var output = File.Create(path);
            using var header = new BinaryWriter(output, Encoding.ASCII, leaveOpen: true);
            header.Write("GD\u0001\u0001"u8);
            header.Write((int)payload.Length);
            using var zlib = new ZLibStream(output, CompressionLevel.Fastest, leaveOpen: true);
            payload.WriteTo(zlib);
        }
        Fixture(Path.Combine(target.Directory, "global.asd"), writer =>
        {
            writer.Write("KEY\0"u8);
            foreach (int word in new[] { 1000, 8, 64, 0 })
                writer.Write(word);
            for (int table = 0; table < 6; table++)
            {
                writer.Write(table == 5 ? 73 : 69);
                writer.Write(0);
            }
            writer.Write((byte)0);
            writer.Write(0);
        });
        Fixture(Path.Combine(target.Directory, "slot.rsm"), writer =>
        {
            writer.Write("RSM\0"u8);
            writer.Write(7);
            writer.Write("KEY\0"u8);
            writer.Write(0);
        });
        var global = await saves.IdentifyAsync(target.Id, "global.asd", default);
        var resume = await saves.IdentifyAsync(target.Id, "slot.rsm", default);
        check(global.Kind == SaveFileKind.Gsave && global.Version == 8 &&
            resume.Kind == SaveFileKind.Rsm && resume.Version == 7, "Windows offline tool identifies gsave v8 and RSM in a CJK directory");
        await saves.ExportAsync(target.Id, new(SaveExportLayout.File, SaveExportFormat.Pc,
            Path.Combine(root, "pc-global.asd"), "global.asd"), default);
        check(File.Exists(Path.Combine(root, "pc-global.asd")), "Windows offline tool exports the gsave fixture");

        string recoveryData = Path.Combine(root, "recovery-offline-tool");
        File.WriteAllText(Path.Combine(gameRoot, "System40.ini"), "SaveFolder = SaveData");
        var linked = await LinkRecoveryFixtureAsync(recoveryData, gameRoot, Path.GetFileName(gameRoot));
        var recovery = new SaveManagementService(recoveryData, codec: codec);
        var profile = recovery.CreateTarget(linked, "recorded");
        File.Copy(Path.Combine(target.Directory, "global.asd"), Path.Combine(profile.Directory, "global.asd"));
        LinkedFolders.Unlink(recoveryData, linked.FolderPath);
        var source = recovery.ListUnlinkedSaves().Single(item => item.Kind == SaveRecoveryKind.Profile);
        string pcRecovered = Path.Combine(root, "pc-recovered-global.asd");
        var result = await recovery.ExportRecoveryAsync(source.Location,
            new(SaveExportLayout.File, SaveExportFormat.Pc, pcRecovered, "global.asd"), default);
        check(result.Files == 1 && new FileInfo(pcRecovered).Length > 0 && source.ExternalPath == gameRoot,
            "Windows offline tool exports a recovered System 4 gsave with recorded external path metadata");
    }

    private static async Task<bool> Throws<T>(Func<Task> operation) where T : Exception
    {
        try { await operation(); return false; }
        catch (T) { return true; }
    }

    private sealed class TestTracker : IRunningGameTracker
    {
        public bool Running { get; set; }
        public string? LastInstance { get; private set; }
        public string? LastSaveDirectory { get; private set; }
        public RunningGameState GetState() => throw new NotSupportedException();
        public bool IsInstanceRunning(string instanceId) => Running;
        public bool IsPathRunning(string folderOrSavePath) => Running;
        public event EventHandler<RunningGameState>? StateChanged { add { } remove { } }
        public RunningGameState LaunchOrFocus(GameEntry game, AppSettings settings, string? dataRoot = null, string? baseDir = null) =>
            throw new NotSupportedException();
        public bool TryFocusRunningWindow() => false;
        public Task<bool> StopRunningAsync(TimeSpan? timeout = null, CancellationToken ct = default) => throw new NotSupportedException();
        public IDisposable AcquireMutationLock(string instanceId, string? folderPath = null, string? saveDirectory = null, string? operation = null)
        {
            LastInstance = instanceId;
            LastSaveDirectory = saveDirectory;
            return Running ? throw new GameInstanceBusyException(instanceId, true, operation, "Game running") : new MemoryStream();
        }
        public bool TryAcquireMutationLock(string instanceId, out IDisposable? guard, string? folderPath = null,
            string? saveDirectory = null, string? operation = null)
        {
            guard = Running ? null : new MemoryStream();
            return guard is not null;
        }
        public bool IsMutating(string instanceId) => false;
    }

    private sealed class CopyCodec : ISaveCodec
    {
        public GameEntry? LastGame { get; private set; }
        public Task<SaveIdentification> IdentifyAsync(GameEntry game, string path, SaveFileInfo file, CancellationToken ct) =>
            throw new NotSupportedException();
        public Task<bool> ExportPcAsync(GameEntry game, string source, string destination, CancellationToken ct)
        {
            LastGame = game;
            File.Copy(source, destination);
            return Task.FromResult(false);
        }
    }
}
