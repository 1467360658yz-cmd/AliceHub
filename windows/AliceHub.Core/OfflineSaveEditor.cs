using System.Diagnostics;
using System.IO.Compression;
using System.Text;
using System.Text.Json;

namespace AliceHub.Core;

public enum OfflineSaveFormat { Global, Slot, Resume }

public sealed class OfflineSaveFormatException() : IOException("This save format or version cannot be edited.");

public sealed record OfflineSaveSnapshot(string TargetName, string Encoding, bool IsRance10, bool HasSaveData,
    IReadOnlyDictionary<string, byte[]> Files);

public interface IOfflineSaveEditPlan : IDisposable
{
    IReadOnlyList<string> Conflicts { get; }
    Task ApplyWithBackupAsync(bool overwriteConfirmed, CancellationToken ct);
}

public interface IOfflineSaveEditorStore
{
    event EventHandler? RunningStateChanged;
    bool IsRunning(GameEntry game);
    Task<OfflineSaveSnapshot> ReadSelectedTargetAsync(GameEntry game, CancellationToken ct);
    Task<IOfflineSaveEditPlan> PlanAsync(OfflineSaveSnapshot snapshot, IReadOnlyDictionary<string, byte[]> replacements,
        CancellationToken ct);
}

public interface IOfflineSaveCodec
{
    Task<JsonElement> ReadAsync(OfflineSaveFormat format, string path, string? collection, string encoding, CancellationToken ct);
    Task WriteAsync(OfflineSaveFormat format, string path, string? collection, string encoding, JsonElement changes, CancellationToken ct);
}

public sealed class System4OfflineSaveCodec(string? baseDirectory = null) : IOfflineSaveCodec
{
    public async Task<JsonElement> ReadAsync(OfflineSaveFormat format, string path, string? collection, string encoding, CancellationToken ct)
    {
        string json = await RunAsync(Arguments("read", format, path, collection, encoding), ct);
        try
        {
            using var document = JsonDocument.Parse(json);
            var result = document.RootElement;
            if (result.ValueKind != JsonValueKind.Object || (format switch
            {
                OfflineSaveFormat.Slot => !HasTrue(result, "valid"),
                OfflineSaveFormat.Global => !HasTrue(result, "hasGlobal") && !HasTrue(result, "hasCollection")
                    && !HasTrue(result, "hasCommonSystemData"),
                OfflineSaveFormat.Resume => !result.TryGetProperty("version", out _),
                _ => true,
            }))
                throw new OfflineSaveFormatException();
            return result.Clone();
        }
        catch (JsonException)
        {
            throw new OfflineSaveFormatException();
        }
    }

    public async Task WriteAsync(OfflineSaveFormat format, string path, string? collection, string encoding,
        JsonElement changes, CancellationToken ct)
    {
        if (changes.ValueKind != JsonValueKind.Object || !changes.EnumerateObject().Any())
            throw new ArgumentException("Expected an object with at least one edited field.", nameof(changes));
        await RunAsync([.. Arguments("write", format, path, collection, encoding), changes.GetRawText()], ct);
    }

    private static string[] Arguments(string action, OfflineSaveFormat format, string path, string? collection, string encoding) =>
        format switch
        {
            OfflineSaveFormat.Global => [$"{action}-global", path, collection ?? ""],
            OfflineSaveFormat.Slot => [$"{action}-local", path],
            OfflineSaveFormat.Resume => [$"{action}-rsm", path, encoding],
            _ => throw new ArgumentOutOfRangeException(nameof(format)),
        };

    private static bool HasTrue(JsonElement value, string key) =>
        value.TryGetProperty(key, out var property) && property.ValueKind == JsonValueKind.True;

    private async Task<string> RunAsync(string[] arguments, CancellationToken ct)
    {
        string engine = PortablePaths.FindEngineExecutable(GameEngine.System4, baseDirectory)
            ?? throw new FileNotFoundException("xsystem4.exe");
        var info = new ProcessStartInfo(engine)
        {
            WorkingDirectory = Path.GetDirectoryName(engine)!,
            UseShellExecute = false,
            CreateNoWindow = true,
            RedirectStandardOutput = true,
            RedirectStandardError = true,
            StandardOutputEncoding = Encoding.UTF8,
        };
        info.ArgumentList.Add("--offline-tool");
        foreach (string argument in arguments)
            info.ArgumentList.Add(argument);
        ct.ThrowIfCancellationRequested();
        using var process = Process.Start(info) ?? throw new IOException("Unable to start xsystem4.exe.");
        using var cancellation = ct.Register(() =>
        {
            try { process.Kill(); }
            catch (InvalidOperationException) { }
            catch (System.ComponentModel.Win32Exception) { }
        });
        var stdout = process.StandardOutput.ReadToEndAsync();
        var stderr = process.StandardError.ReadToEndAsync();
        await process.WaitForExitAsync();
        await Task.WhenAll(stdout, stderr);
        ct.ThrowIfCancellationRequested();
        if (process.ExitCode != 0)
            throw new OfflineSaveFormatException();
        return await stdout;
    }
}

public sealed class OfflineSaveEditor(string stagingRoot, IOfflineSaveCodec codec)
{
    internal static readonly string[] UnlockFiles = ["AFBGMMode.asd", "AFCGMode.asd", "Collection.asd", "GlobalSave.asd"];

    public async Task<JsonElement> InspectAsync(OfflineSaveFormat format, string path, string? collection,
        IReadOnlyDictionary<string, byte[]> originals, string encoding, CancellationToken ct)
    {
        using var stage = new EditStaging(stagingRoot);
        var args = await StageAsync(stage, path, collection, originals, ct);
        return await codec.ReadAsync(format, args.Path, args.Collection, encoding, ct);
    }

    public async Task<IReadOnlyDictionary<string, byte[]>> EditAsync(OfflineSaveFormat format, string path, string? collection,
        IReadOnlyDictionary<string, byte[]> originals, string encoding, JsonElement changes, CancellationToken ct)
    {
        using var stage = new EditStaging(stagingRoot);
        var args = await StageAsync(stage, path, collection, originals, ct);
        await codec.WriteAsync(format, args.Path, args.Collection, encoding, changes, ct);
        if (originals.Keys.Any(relative => !File.Exists(stage.Resolve(relative))))
            throw new OfflineSaveFormatException();
        var edited = new Dictionary<string, byte[]>(StringComparer.OrdinalIgnoreCase);
        foreach (string file in Directory.EnumerateFiles(stage.Root, "*", SearchOption.AllDirectories))
        {
            string relative = Path.GetRelativePath(stage.Root, file).Replace('\\', '/');
            if (relative.EndsWith(".bak", StringComparison.OrdinalIgnoreCase) && originals.ContainsKey(relative[..^4]))
                continue;
            if (!originals.ContainsKey(relative) && (format != OfflineSaveFormat.Global ||
                !Path.GetFileName(relative).Equals("CommonSystemData.sav", StringComparison.OrdinalIgnoreCase)))
                throw new OfflineSaveFormatException();
            byte[] data = await File.ReadAllBytesAsync(file, ct);
            if (!originals.TryGetValue(relative, out var before) || !data.AsSpan().SequenceEqual(before))
                edited.Add(relative, data);
        }
        return edited;
    }

    public static async Task<IReadOnlyDictionary<string, byte[]>> LoadUnlockAsync(Stream resource, bool includeSaveData,
        CancellationToken ct)
    {
        using var zip = new ZipArchive(resource, ZipArchiveMode.Read, leaveOpen: true);
        var files = new Dictionary<string, byte[]>(StringComparer.OrdinalIgnoreCase);
        foreach (var entry in zip.Entries)
        {
            if (!UnlockFiles.Contains(entry.FullName, StringComparer.Ordinal) || entry.Length is <= 0 or > 16 * 1024 * 1024)
                throw new OfflineSaveFormatException();
            using Stream input = entry.Open();
            using var output = new MemoryStream();
            await input.CopyToAsync(output, ct);
            if (!files.TryAdd(entry.FullName, output.ToArray()))
                throw new OfflineSaveFormatException();
        }
        if (files.Count != UnlockFiles.Length)
            throw new OfflineSaveFormatException();
        if (includeSaveData)
            foreach (string name in UnlockFiles)
                files.Add($"SaveData/{name}", files[name]);
        return files;
    }

    private static async Task<(string Path, string? Collection)> StageAsync(EditStaging stage, string path,
        string? collection, IReadOnlyDictionary<string, byte[]> originals, CancellationToken ct)
    {
        foreach ((string relative, byte[] data) in originals)
        {
            string destination = stage.Resolve(relative);
            Directory.CreateDirectory(Path.GetDirectoryName(destination)!);
            await File.WriteAllBytesAsync(destination, data, ct);
        }
        string primary = stage.Resolve(path);
        Directory.CreateDirectory(Path.GetDirectoryName(primary)!);
        return (primary, collection is null ? null : stage.Resolve(collection));
    }

    private sealed class EditStaging : IDisposable
    {
        public string Root { get; }

        public EditStaging(string parent)
        {
            Root = Path.GetFullPath(Path.Combine(parent, $"save-editor-{Guid.NewGuid():N}"));
            Directory.CreateDirectory(Root);
        }

        public string Resolve(string relative)
        {
            string[] parts = relative.Replace('\\', '/').Split('/');
            if (parts.Any(part => part.Length == 0 || part is "." or ".." ||
                part.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0 || part.EndsWith('.') || part.EndsWith(' ')))
                throw new OfflineSaveFormatException();
            return Path.Combine(Root, Path.Combine(parts));
        }

        public void Dispose()
        {
            try { Directory.Delete(Root, recursive: true); }
            catch (IOException) { }
            catch (UnauthorizedAccessException) { }
        }
    }
}
