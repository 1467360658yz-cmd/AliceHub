using System.IO.Compression;
using System.Text;
using AliceHub.Core;

internal static class SaveWorkflowTests
{
    public static async Task RunAsync(string root, string? engineDirectory, Action<bool, string> check)
    {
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

        await CheckSystem4Async(data, engineDirectory, check);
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
        public Task<SaveIdentification> IdentifyAsync(GameEntry game, string path, SaveFileInfo file, CancellationToken ct) =>
            throw new NotSupportedException();
        public Task<bool> ExportPcAsync(GameEntry game, string source, string destination, CancellationToken ct)
        {
            File.Copy(source, destination);
            return Task.FromResult(false);
        }
    }
}
