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
