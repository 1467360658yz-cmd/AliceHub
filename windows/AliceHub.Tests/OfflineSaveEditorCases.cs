using System.Diagnostics;
using System.IO.Compression;
using System.Text.Json;
using AliceHub.Core;

internal static class OfflineSaveEditorCases
{
    internal static async Task RunAsync(string root, Action<bool, string> check)
    {
        string stage = Path.Combine(root, "editor-stage");
        var codec = new TestCodec();
        var editor = new OfflineSaveEditor(stage, codec);
        var originals = new Dictionary<string, byte[]>(StringComparer.OrdinalIgnoreCase)
        {
            ["SaveData/GlobalSave.asd"] = [1],
            ["SaveData/Collection.asd"] = [2],
        };
        var changes = JsonSerializer.SerializeToElement(new { totalClearPoint = 999 });
        var rewrites = await editor.EditAsync(OfflineSaveFormat.Global, "SaveData/GlobalSave.asd",
            "SaveData/Collection.asd", originals, "sjis", changes, default);
        check(rewrites.Count == 2 && rewrites["SaveData/GlobalSave.asd"].SequenceEqual(new byte[] { 3 }) &&
              rewrites["SaveData/CommonSystemData.sav"].SequenceEqual(new byte[] { 4 }),
            "Offline editor collects only changed global and newly created CSD files; does not apply codec backup sidecars");
        check(originals["SaveData/GlobalSave.asd"].SequenceEqual(new byte[] { 1 }) && !Directory.EnumerateFileSystemEntries(stage).Any(),
            "Offline editor does not mutate input saves and discards staged files");

        codec.Reject = true;
        try
        {
            await editor.EditAsync(OfflineSaveFormat.Slot, "SaveData/GlobalSave.asd", null, originals, "sjis", changes, default);
            check(false, "Unsupported offline save must fail without replacements");
        }
        catch (OfflineSaveFormatException)
        {
            check(!Directory.EnumerateFileSystemEntries(stage).Any(), "Unsupported offline save discards partial codec writes");
        }
        try
        {
            await editor.InspectAsync(OfflineSaveFormat.Slot, "../escape.asd", null, originals, "sjis", default);
            check(false, "Offline save staging must reject paths outside its root");
        }
        catch (OfflineSaveFormatException)
        {
            check(!Directory.EnumerateFileSystemEntries(stage).Any(), "Unsafe offline save paths discard staging");
        }

        using var unlock = UnlockArchive("GlobalSave.asd");
        var files = await OfflineSaveEditor.LoadUnlockAsync(unlock, includeSaveData: true, default);
        check(files.Count == 8 && files["GlobalSave.asd"].SequenceEqual(files["SaveData/GlobalSave.asd"]),
            "Full unlock stages the four Android files and mirrors them in an existing SaveData directory");
        using var invalidUnlock = UnlockArchive("../GlobalSave.asd");
        try
        {
            await OfflineSaveEditor.LoadUnlockAsync(invalidUnlock, includeSaveData: false, default);
            check(false, "Unlock staging must reject unexpected paths");
        }
        catch (OfflineSaveFormatException)
        {
            check(true, "Unlock staging rejects unexpected paths");
        }
        await CheckSelectedTargetAsync(root, files, check);
    }

    private static async Task CheckSelectedTargetAsync(string root, IReadOnlyDictionary<string, byte[]> replacements,
        Action<bool, string> check)
    {
        string data = Path.Combine(root, "editor-workflow");
        string folder = Path.Combine(data, "game");
        Directory.CreateDirectory(folder);
        File.WriteAllText(Path.Combine(folder, "fixture.ain"), "fixture");
        string baseDir = Path.Combine(data, "test-engines");
        Directory.CreateDirectory(baseDir);
        File.WriteAllBytes(Path.Combine(baseDir, "xsystem4.exe"), []);
        using var child = new Process
        {
            StartInfo = OperatingSystem.IsWindows()
                ? new ProcessStartInfo("ping.exe", "-n 120 127.0.0.1") { CreateNoWindow = true }
                : new ProcessStartInfo("sleep", "120"),
        };
        var tracker = new RunningGameTracker(processStarter: _ => { child.Start(); return child; });
        var disposed = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
        child.Disposed += (_, _) => disposed.TrySetResult(
            Task.Run(tracker.GetState).Wait(TimeSpan.FromSeconds(5)));
        using var store = new OfflineSaveEditorStore(data, tracker);
        var game = new GameEntry
        {
            Id = "fixture", CatalogGameId = "rance10", Title = "Renamed fixture",
            FolderPath = folder, Engine = GameEngine.System4,
        };
        var saves = new SaveManagementService(data, tracker);
        var primary = saves.ListTargets(game).Single();
        var selected = saves.CreateTarget(game, "Selected");
        saves.SelectTarget(game, selected.Id);
        string nested = Path.Combine(selected.Directory, "SaveData");
        Directory.CreateDirectory(nested);
        string original = Path.Combine(nested, "GlobalSave.asd");
        byte[] before = [8, 9, 10];
        File.WriteAllBytes(original, before);
        var snapshot = await store.ReadSelectedTargetAsync(game, default);
        check(snapshot.IsRance10 && snapshot.HasSaveData && snapshot.TargetName == selected.Name,
            "Offline editor resolves catalog identity and the selected save target");

        using var plan = await store.PlanAsync(snapshot, replacements, default);
        check(plan.Conflicts.SequenceEqual(["SaveData/GlobalSave.asd"]) && File.ReadAllBytes(original).SequenceEqual(before),
            "Offline editor previews exact nested paths without changing the original");
        try
        {
            tracker.LaunchOrFocus(game, new AppSettings(), data, baseDir);
            check(store.IsRunning(game) && await ThrowsAsync<GameInstanceBusyException>(() =>
                plan.ApplyWithBackupAsync(true, default)) && saves.ListBackups(selected.Id).Count == 0,
                "Offline editor refuses a confirmed write while the shared tracker has a live process");
        }
        finally
        {
            await tracker.StopRunningAsync().WaitAsync(TimeSpan.FromSeconds(15));
            check(await disposed.Task.WaitAsync(TimeSpan.FromSeconds(10)),
                "Process disposal allows concurrent exit callbacks to query the tracker");
        }
        check(await ThrowsAsync<IOException>(() => plan.ApplyWithBackupAsync(false, default)) &&
            saves.ListBackups(selected.Id).Count == 0, "Unconfirmed offline editor conflicts are rejected before backing up");
        File.WriteAllBytes(original, [1, 2, 3]);
        using (var stale = await store.PlanAsync(snapshot, replacements, default))
            check(await ThrowsAsync<IOException>(() => stale.ApplyWithBackupAsync(true, default)) &&
                File.ReadAllBytes(original).SequenceEqual(new byte[] { 1, 2, 3 }) &&
                saves.ListBackups(selected.Id).Count == 0, "An offline edit cannot overwrite changes made before planning");
        File.WriteAllBytes(original, before);
        snapshot = await store.ReadSelectedTargetAsync(game, default);
        using (var fresh = await store.PlanAsync(snapshot, replacements, default))
            await fresh.ApplyWithBackupAsync(true, default);
        check(replacements.All(pair => File.ReadAllBytes(Path.Combine(selected.Directory, pair.Key)).SequenceEqual(pair.Value)) &&
            saves.ListFiles(primary.Id).Count == 0, "Offline editor applies and reads back all unlock files only in the selected target");
        var backup = saves.ListBackups(selected.Id).Single();
        string unrelated = Path.Combine(selected.Directory, "new-slot.rsm");
        File.WriteAllBytes(unrelated, [7]);
        var restore = await saves.PlanRestoreAsync(selected.Id, backup.Id, default);
        await saves.ApplyAsync(restore, SaveConflictPolicy.Overwrite, default);
        check(restore.FilesToRemove == 7 && File.ReadAllBytes(original).SequenceEqual(before) &&
            saves.ListFiles(selected.Id).Count == 2 && File.Exists(unrelated),
            "Restoring an offline-edit backup returns original bytes and removes only files introduced by the edit");

        var otherGame = new GameEntry
        {
            Id = "rance03", CatalogGameId = "rance03", Title = "Rance 03",
            FolderPath = Path.Combine(data, "other-game"), Engine = GameEngine.System4,
        };
        var other = saves.ListTargets(otherGame).Single();
        Directory.CreateDirectory(other.Directory);
        string otherResume = Path.Combine(other.Directory, "slot.rsm");
        File.WriteAllBytes(otherResume, [7]);
        var unsupported = await store.ReadSelectedTargetAsync(otherGame, default);
        check(await ThrowsAsync<OfflineSaveFormatException>(() => store.PlanAsync(unsupported,
                new Dictionary<string, byte[]> { ["slot.rsm"] = [8] }, default)) &&
            File.ReadAllBytes(otherResume).SequenceEqual(new byte[] { 7 }) && saves.ListBackups(other.Id).Count == 0,
            "The offline editor refuses any write plan, including RSM, for a title other than Rance 10");
    }

    private static async Task<bool> ThrowsAsync<T>(Func<Task> action) where T : Exception
    {
        try { await action(); return false; }
        catch (T) { return true; }
    }

    private static MemoryStream UnlockArchive(string global)
    {
        var stream = new MemoryStream();
        using (var zip = new ZipArchive(stream, ZipArchiveMode.Create, leaveOpen: true))
            foreach (var name in new[] { global, "Collection.asd", "AFCGMode.asd", "AFBGMMode.asd" })
                using (var entry = zip.CreateEntry(name).Open())
                    entry.WriteByte(1);
        stream.Position = 0;
        return stream;
    }

    private sealed class TestCodec : IOfflineSaveCodec
    {
        public bool Reject { get; set; }

        public Task<JsonElement> ReadAsync(OfflineSaveFormat format, string path, string? collection, string encoding,
            CancellationToken ct) => Task.FromResult(JsonSerializer.SerializeToElement(new { valid = true }));

        public async Task WriteAsync(OfflineSaveFormat format, string path, string? collection, string encoding,
            JsonElement changes, CancellationToken ct)
        {
            byte[] before = await File.ReadAllBytesAsync(path, ct);
            await File.WriteAllBytesAsync(path, new byte[] { 3 }, ct);
            if (Reject)
                throw new OfflineSaveFormatException();
            await File.WriteAllBytesAsync(path + ".bak", before, ct);
            await File.WriteAllBytesAsync(Path.Combine(Path.GetDirectoryName(path)!, "CommonSystemData.sav"), new byte[] { 4 }, ct);
        }
    }
}
