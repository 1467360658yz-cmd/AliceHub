using System.Text;

namespace AliceHub.Core;

public sealed record LogSummary(int FileCount, long TotalBytes, string? LatestCrashFile);

public sealed class DeveloperLogger(string dataRoot)
{
    private static readonly object Gate = new();
    private const long RotateBytes = 2 * 1024 * 1024;
    private string DirectoryPath => PortablePaths.GetLogsDirectory(dataRoot);

    public void Log(string level, string tag, string message, Exception? ex = null) =>
        TryWrite(() => Append("alicehub.log", $"[{DateTimeOffset.Now:O}] [{level}] [{tag}] {message}" +
            (ex is null ? "" : $"{Environment.NewLine}{ex}")));

    public void LogCrash(string source, Exception ex) => TryWrite(() =>
    {
        DateTimeOffset now = DateTimeOffset.Now;
        string text = $"[{now:O}] [ERROR] [{source}]{Environment.NewLine}{ex}";
        string crash = Path.Combine(DirectoryPath, $"crash-{now:yyyyMMdd-HHmmss}.log");
        File.AppendAllText(crash, text + Environment.NewLine);
        Append("alicehub.log", text);
    });

    public void AppendEngineOutput(string stream, string line) =>
        TryWrite(() => Append("engine-latest.log", $"[{DateTimeOffset.Now:O}] [{stream}] {line}"));

    internal void BeginEngineCapture(string engine) => TryWrite(() =>
        File.WriteAllText(Path.Combine(DirectoryPath, "engine-latest.log"), $"[{DateTimeOffset.Now:O}] {engine}{Environment.NewLine}"));

    public string ReadRecentLogs(int maxBytes = 65536)
    {
        if (maxBytes <= 0)
            return "";
        lock (Gate)
        {
            List<string> sections = [];
            foreach (FileInfo file in GetLogFiles().OrderByDescending(file => file.LastWriteTimeUtc))
            {
                string header = $"--- {file.Name} ---{Environment.NewLine}";
                int headerBytes = Encoding.UTF8.GetByteCount(header);
                if (maxBytes <= headerBytes)
                    break;
                using FileStream input = file.Open(FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
                int length = (int)Math.Min(maxBytes - headerBytes, input.Length);
                input.Seek(-length, SeekOrigin.End);
                byte[] bytes = new byte[length];
                input.ReadExactly(bytes);
                int start = 0;
                while (start < length && (bytes[start] & 0xc0) == 0x80)
                    start++;
                sections.Add(header + Encoding.UTF8.GetString(bytes, start, length - start));
                maxBytes -= headerBytes + length;
            }
            sections.Reverse();
            return string.Concat(sections);
        }
    }

    public LogSummary GetSummary()
    {
        lock (Gate)
        {
            FileInfo[] files = GetLogFiles();
            string? latestCrash = files.Where(file => file.Name.StartsWith("crash-", StringComparison.Ordinal))
                .OrderByDescending(file => file.LastWriteTimeUtc).FirstOrDefault()?.Name;
            return new(files.Length, files.Sum(file => file.Length), latestCrash);
        }
    }

    public void ClearLogs()
    {
        lock (Gate)
            foreach (FileInfo file in GetLogFiles())
                file.Delete();
    }

    private FileInfo[] GetLogFiles() => new DirectoryInfo(DirectoryPath).GetFiles("*.log");

    private void Append(string name, string text)
    {
        string path = Path.Combine(DirectoryPath, name);
        if (File.Exists(path) && new FileInfo(path).Length >= RotateBytes)
        {
            if (name == "alicehub.log")
                File.Move(path, Path.Combine(DirectoryPath, "alicehub.prev.log"), overwrite: true);
            else
                File.Delete(path);
        }
        File.AppendAllText(path, text + Environment.NewLine);
    }

    private static void TryWrite(Action write)
    {
        lock (Gate)
        {
            try
            {
                write();
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
            {
                System.Diagnostics.Trace.TraceError(ex.ToString());
            }
        }
    }
}
