using System.Diagnostics;

namespace AliceHub.Core;

public interface ISaveCodec
{
    Task<SaveIdentification> IdentifyAsync(GameEntry game, string path, SaveFileInfo file, CancellationToken ct);
    Task<bool> ExportPcAsync(GameEntry game, string source, string destination, CancellationToken ct);
}

public sealed class System4SaveCodec(string? engineDirectory = null) : ISaveCodec
{
    public async Task<SaveIdentification> IdentifyAsync(GameEntry game, string path, SaveFileInfo file, CancellationToken ct)
    {
        if (new SaveImportPaths(game).IsLooseSave(file.RelativePath) && game.Engine is GameEngine.System3 or GameEngine.System35)
            return new(file, game.Engine == GameEngine.System3 ? SaveFileKind.System3 : SaveFileKind.System35);
        if (game.Engine != GameEngine.System4)
            return new(file, SaveFileKind.Unknown);

        using (var input = File.OpenRead(path))
        {
            byte[] header = new byte[64];
            int count = await input.ReadAtLeastAsync(header, header.Length, throwOnEndOfStream: false, cancellationToken: ct).ConfigureAwait(false);
            var kind = IdentifyHeader(header.AsSpan(0, count));
            if (kind != SaveFileKind.Unknown)
                return new(file, kind);
        }

        string? engine = PortablePaths.FindEngineExecutable(GameEngine.System4, engineDirectory);
        if (engine is null)
            return new(file, SaveFileKind.Unknown);
        var result = await RunAsync(engine, ["--identify-save", path], ct).ConfigureAwait(false);
        if (result.Exit != 0)
            throw new IOException($"Could not identify {file.RelativePath}: {result.Error}");
        string[] fields = result.Output.Trim().Split(' ');
        var parsed = fields[0] switch
        {
            "gsave" => SaveFileKind.Gsave,
            "rsm" => SaveFileKind.Rsm,
            "serialize-struct" => SaveFileKind.SerializeStruct,
            _ => SaveFileKind.Unknown,
        };
        return new(file, parsed, fields.Length >= 2 && int.TryParse(fields[1], out int version) ? version : null,
            fields.Length >= 3 ? fields[2] == "encrypted" : null);
    }

    private static SaveFileKind IdentifyHeader(ReadOnlySpan<byte> header)
    {
        if (header.StartsWith("X4SS"u8))
            return SaveFileKind.SerializeStruct;
        if (header.StartsWith("PSR\0"u8) || header.StartsWith("CSD\0"u8) ||
            header.StartsWith("QNT\0"u8) || header.StartsWith("XPE\0"u8))
            return SaveFileKind.EngineState;
        int start = header.StartsWith("\uFEFF"u8) ? 3 : 0;
        while (start < header.Length && header[start] is (byte)' ' or (byte)'\r' or (byte)'\n' or (byte)'\t')
            start++;
        return start < header.Length && header[start] == (byte)'{' ? SaveFileKind.JsonDebug : SaveFileKind.Unknown;
    }

    public async Task<bool> ExportPcAsync(GameEntry game, string source, string destination, CancellationToken ct)
    {
        if (await IsJsonDebugAsync(source, ct).ConfigureAwait(false))
            throw new IOException($"JSON debug saves are not PC saves: {Path.GetFileName(source)}. Use raw export.");
        string engine = PortablePaths.FindEngineExecutable(GameEngine.System4, engineDirectory)
            ?? throw new FileNotFoundException("xsystem4.exe is required to export System 4 PC saves.");
        string ain = GameLibrary.ResolveSystem4AinForSave(game.FolderPath) ?? "";
        var result = await RunAsync(engine, ["--offline-tool", "export-pc", source, destination, ain], ct).ConfigureAwait(false);
        if (result.Exit != 0 || !File.Exists(destination))
            throw new IOException($"Could not export {Path.GetFileName(source)} as a PC save: {result.Error}");
        await using var original = File.OpenRead(source);
        await using var output = File.OpenRead(destination);
        if (original.Length != output.Length)
            return true;
        byte[] buffer = new byte[65536], other = new byte[65536];
        int read;
        while ((read = await original.ReadAsync(buffer, ct).ConfigureAwait(false)) != 0)
        {
            await output.ReadExactlyAsync(other.AsMemory(0, read), ct).ConfigureAwait(false);
            if (!buffer.AsSpan(0, read).SequenceEqual(other.AsSpan(0, read)))
                return true;
        }
        return false;
    }

    internal static async Task<bool> IsJsonDebugAsync(string path, CancellationToken ct)
    {
        using var input = File.OpenRead(path);
        byte[] header = new byte[64];
        int count = await input.ReadAtLeastAsync(header, header.Length, throwOnEndOfStream: false, cancellationToken: ct).ConfigureAwait(false);
        return IdentifyHeader(header.AsSpan(0, count)) == SaveFileKind.JsonDebug;
    }

    private static async Task<(int Exit, string Output, string Error)> RunAsync(string engine, string[] args, CancellationToken ct)
    {
        var info = new ProcessStartInfo(engine)
        {
            WorkingDirectory = Path.GetDirectoryName(engine)!,
            UseShellExecute = false,
            CreateNoWindow = true,
            RedirectStandardOutput = true,
            RedirectStandardError = true,
        };
        foreach (string argument in args)
            info.ArgumentList.Add(argument);
        ct.ThrowIfCancellationRequested();
        using var process = Process.Start(info) ?? throw new IOException("Could not start the System 4 save tool.");
        using var limit = CancellationTokenSource.CreateLinkedTokenSource(ct);
        limit.CancelAfter(TimeSpan.FromSeconds(60));
        Task<string> stdout = process.StandardOutput.ReadToEndAsync(limit.Token);
        Task<string> stderr = process.StandardError.ReadToEndAsync(limit.Token);
        try
        {
            await process.WaitForExitAsync(limit.Token).ConfigureAwait(false);
            return (process.ExitCode, await stdout.ConfigureAwait(false), (await stderr.ConfigureAwait(false)).Trim());
        }
        catch (OperationCanceledException)
        {
            if (!process.HasExited)
                process.Kill(entireProcessTree: true);
            await process.WaitForExitAsync().ConfigureAwait(false);
            ct.ThrowIfCancellationRequested();
            throw new IOException("The System 4 save tool timed out.");
        }
    }
}
