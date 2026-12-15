using System.Text;
using System.Text.Json;

namespace AliceHub.Core;

public sealed record RuntimeLiveSnapshot(
    string Engine,
    string GameId,
    string RawStateJson,
    int SpeedPercent,
    bool CtrlSkipEnabled,
    bool MovieActive,
    uint MoviePlaybackSeq,
    int LockMask);

public sealed record RuntimeControlsState(
    string Engine,
    string GameId,
    int SpeedPercent,
    bool CtrlSkipEnabled,
    bool MovieActive,
    uint MoviePlaybackSeq);

public sealed record MovieSkipResult(bool Requested, bool MovieActive);

/// <summary>
/// File-based mailbox IPC client matching cmake/windows/game_modifier_win32.c
/// and macos/App/MacModifierClient.swift.
/// </summary>
public sealed class RuntimeControlClient : IDisposable
{
    public const string RequestFileName = "modifier-request.json";
    public const string ResponseFileName = "modifier-response.json";
    public const int MinFontScalePercent = 75;
    public const int MaxFontScalePercent = 160;
    public const int MinScrollbarScalePercent = 75;
    public const int MaxScrollbarScalePercent = 300;
    public const int DefaultUiScalePercent = 100;

    public static int ClampFontScale(int fontPercent) =>
        Math.Clamp(fontPercent, MinFontScalePercent, MaxFontScalePercent);

    public static int ClampScrollbarScale(int scrollbarPercent) =>
        Math.Clamp(scrollbarPercent, MinScrollbarScalePercent, MaxScrollbarScalePercent);

    private readonly string _ipcDirectory;
    private readonly string _requestPath;
    private readonly string _responsePath;
    private readonly TimeSpan _timeout;
    private readonly SemaphoreSlim _gate = new(1, 1);
    private readonly CancellationTokenSource _shutdown = new();
    private readonly object _lifetimeLock = new();
    private int _activeRequests;
    private bool _disposed;

    public RuntimeControlClient(string ipcDirectory, TimeSpan? timeout = null)
    {
        if (string.IsNullOrWhiteSpace(ipcDirectory))
            throw new ArgumentException("IPC directory is required.", nameof(ipcDirectory));

        _ipcDirectory = ipcDirectory;
        _requestPath = Path.Combine(ipcDirectory, RequestFileName);
        _responsePath = Path.Combine(ipcDirectory, ResponseFileName);
        _timeout = timeout ?? TimeSpan.FromMilliseconds(1500);
    }

    public string IpcDirectory => _ipcDirectory;

    public async Task<RuntimeLiveSnapshot?> GetStateAsync(CancellationToken ct = default)
    {
        using var doc = await SendRequestAsync("state", null, ct).ConfigureAwait(false);
        if (doc is null)
            return null;

        var root = doc.RootElement;
        return new RuntimeLiveSnapshot(
            Engine: GetString(root, "engine"),
            GameId: GetString(root, "game"),
            RawStateJson: GetString(root, "state", "{}"),
            SpeedPercent: GetInt(root, "speed", RuntimeControlPreferences.DefaultSpeedPercent),
            CtrlSkipEnabled: GetBool(root, "skip"),
            MovieActive: GetBool(root, "movieActive"),
            MoviePlaybackSeq: GetUInt(root, "movieSeq"),
            LockMask: GetInt(root, "locks"));
    }

    public async Task<RuntimeControlsState?> GetControlsAsync(CancellationToken ct = default)
    {
        using var doc = await SendRequestAsync("getControls", null, ct).ConfigureAwait(false);
        if (doc is null)
            return null;

        var root = doc.RootElement;
        return new RuntimeControlsState(
            Engine: GetString(root, "engine"),
            GameId: GetString(root, "game"),
            SpeedPercent: GetInt(root, "speed", RuntimeControlPreferences.DefaultSpeedPercent),
            CtrlSkipEnabled: GetBool(root, "skip"),
            MovieActive: GetBool(root, "movieActive"),
            MoviePlaybackSeq: GetUInt(root, "movieSeq"));
    }

    public async Task<int?> SetSpeedAsync(int speedPercent, CancellationToken ct = default)
    {
        var clamped = RuntimeControlPreferences.ClampSpeed(speedPercent);
        using var doc = await SendRequestAsync(
            "speed",
            new Dictionary<string, object?> { ["speed"] = clamped },
            ct).ConfigureAwait(false);
        if (doc is null)
            return null;
        return GetInt(doc.RootElement, "value", clamped);
    }

    public async Task<bool?> SetCtrlSkipAsync(bool enabled, CancellationToken ct = default)
    {
        using var doc = await SendRequestAsync(
            "skip",
            new Dictionary<string, object?> { ["enabled"] = enabled },
            ct).ConfigureAwait(false);
        if (doc is null)
            return null;
        return GetBool(doc.RootElement, "value", enabled);
    }

    public async Task<MovieSkipResult?> RequestMovieSkipAsync(CancellationToken ct = default)
    {
        using var doc = await SendRequestAsync("skipMovie", null, ct).ConfigureAwait(false);
        if (doc is null)
            return null;
        return new MovieSkipResult(
            Requested: GetBool(doc.RootElement, "value"),
            MovieActive: GetBool(doc.RootElement, "movieActive"));
    }

    public async Task<bool> SetUiScaleAsync(int fontPercent, int scrollbarPercent, CancellationToken ct = default)
    {
        int clampedFont = ClampFontScale(fontPercent);
        int clampedScrollbar = ClampScrollbarScale(scrollbarPercent);
        using var doc = await SendRequestAsync(
            "scale",
            new Dictionary<string, object?>
            {
                ["font"] = clampedFont,
                ["scrollbar"] = clampedScrollbar,
            },
            ct).ConfigureAwait(false);
        return doc is not null && GetBool(doc.RootElement, "value");
    }

    public async Task<int?> GetGameLocksAsync(string gameId, CancellationToken ct = default)
    {
        using var doc = await SendRequestAsync(
            "getGameLocks",
            new Dictionary<string, object?> { ["gameID"] = gameId },
            ct).ConfigureAwait(false);
        if (doc is null)
            return null;
        return GetInt(doc.RootElement, "value");
    }

    public async Task<int?> SetGameLocksAsync(string gameId, int mask, CancellationToken ct = default)
    {
        using var doc = await SendRequestAsync(
            "setGameLocks",
            new Dictionary<string, object?> { ["gameID"] = gameId, ["mask"] = mask },
            ct).ConfigureAwait(false);
        if (doc is null)
            return null;
        return GetInt(doc.RootElement, "value", mask);
    }

    public async Task<bool> ApplySystem4ActionAsync(
        IReadOnlyDictionary<string, object?> action,
        CancellationToken ct = default)
    {
        using var doc = await SendRequestAsync(
            "action",
            new Dictionary<string, object?> { ["action"] = action },
            ct).ConfigureAwait(false);
        return doc is not null && GetBool(doc.RootElement, "value");
    }

    public async Task<bool> ApplySystem35ActionAsync(string action, CancellationToken ct = default)
    {
        using var doc = await SendRequestAsync(
            "action35",
            new Dictionary<string, object?> { ["action"] = action },
            ct).ConfigureAwait(false);
        return doc is not null && GetBool(doc.RootElement, "value");
    }

    public async Task<bool> RestartGameAsync(CancellationToken ct = default)
    {
        using var doc = await SendRequestAsync("restart", null, ct).ConfigureAwait(false);
        return doc is not null && GetBool(doc.RootElement, "value");
    }

    private async Task<JsonDocument?> SendRequestAsync(
        string op,
        Dictionary<string, object?>? extraFields,
        CancellationToken ct)
    {
        lock (_lifetimeLock)
        {
            if (_disposed)
                return null;
            _activeRequests++;
        }

        bool entered = false;
        try
        {
            using var request = CancellationTokenSource.CreateLinkedTokenSource(ct, _shutdown.Token);
            ct = request.Token;
            await _gate.WaitAsync(ct).ConfigureAwait(false);
            entered = true;
            ct.ThrowIfCancellationRequested();
            if (!Directory.Exists(_ipcDirectory))
                return null;

            var id = Guid.NewGuid().ToString("N");
            var payload = new Dictionary<string, object?>
            {
                ["id"] = id,
                ["op"] = op,
                ["expires"] = DateTimeOffset.UtcNow.ToUnixTimeMilliseconds() / 1000.0 + Math.Max(1.0, _timeout.TotalSeconds),
            };
            if (extraFields is not null)
            {
                foreach (var kv in extraFields)
                    payload[kv.Key] = kv.Value;
            }

            var json = JsonSerializer.Serialize(payload);
            WriteFileAtomic(_requestPath, json);

            var deadline = DateTime.UtcNow + _timeout;
            while (DateTime.UtcNow < deadline)
            {
                ct.ThrowIfCancellationRequested();
                var responseJson = TryReadSharedUtf8(_responsePath);
                if (!string.IsNullOrEmpty(responseJson))
                {
                    try
                    {
                        var doc = JsonDocument.Parse(responseJson);
                        if (doc.RootElement.ValueKind == JsonValueKind.Object &&
                            doc.RootElement.TryGetProperty("id", out var idProp) &&
                            string.Equals(idProp.GetString(), id, StringComparison.Ordinal))
                        {
                            if (doc.RootElement.TryGetProperty("error", out _))
                            {
                                doc.Dispose();
                                return null;
                            }
                            return doc;
                        }
                        doc.Dispose();
                    }
                    catch
                    {
                        // Writer may still be replacing; retry on next poll tick.
                    }
                }
                await Task.Delay(15, ct).ConfigureAwait(false);
            }
            return null;
        }
        catch (OperationCanceledException) when (_shutdown.IsCancellationRequested)
        {
            return null;
        }
        catch (OperationCanceledException)
        {
            throw;
        }
        catch
        {
            return null;
        }
        finally
        {
            if (entered)
                _gate.Release();
            ReleaseLifetime();
        }
    }

    private static void WriteFileAtomic(string targetPath, string content)
    {
        var tmpPath = $"{targetPath}.{Environment.ProcessId}.tmp";
        var bytes = Encoding.UTF8.GetBytes(content);
        using (var fs = new FileStream(tmpPath, FileMode.Create, FileAccess.Write, FileShare.ReadWrite | FileShare.Delete))
        {
            fs.Write(bytes, 0, bytes.Length);
            fs.Flush();
        }
        for (var attempt = 0; attempt < 5; attempt++)
        {
            try
            {
                File.Move(tmpPath, targetPath, overwrite: true);
                return;
            }
            catch (IOException) when (attempt < 4)
            {
                Thread.Sleep(5);
            }
        }
        try { File.Delete(tmpPath); } catch { }
    }

    private static string? TryReadSharedUtf8(string path)
    {
        if (!File.Exists(path))
            return null;
        try
        {
            using var fs = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
            using var reader = new StreamReader(fs, Encoding.UTF8);
            return reader.ReadToEnd();
        }
        catch
        {
            return null;
        }
    }

    private static string GetString(JsonElement root, string key, string fallback = "") =>
        root.TryGetProperty(key, out var prop) && prop.ValueKind == JsonValueKind.String
            ? prop.GetString() ?? fallback
            : fallback;

    private static int GetInt(JsonElement root, string key, int fallback = 0)
    {
        if (!root.TryGetProperty(key, out var prop))
            return fallback;
        if (prop.ValueKind == JsonValueKind.Number && prop.TryGetInt32(out var v))
            return v;
        if (prop.ValueKind == JsonValueKind.Number && prop.TryGetDouble(out var d))
            return (int)Math.Round(d);
        return fallback;
    }

    private static uint GetUInt(JsonElement root, string key, uint fallback = 0)
    {
        if (!root.TryGetProperty(key, out var prop) || prop.ValueKind != JsonValueKind.Number)
            return fallback;
        if (prop.TryGetUInt32(out var v))
            return v;
        if (prop.TryGetDouble(out var d) && d >= 0)
            return (uint)d;
        return fallback;
    }

    private static bool GetBool(JsonElement root, string key, bool fallback = false)
    {
        if (!root.TryGetProperty(key, out var prop))
            return fallback;
        if (prop.ValueKind == JsonValueKind.True) return true;
        if (prop.ValueKind == JsonValueKind.False) return false;
        if (prop.ValueKind == JsonValueKind.Number && prop.TryGetInt32(out var n)) return n != 0;
        return fallback;
    }

    public void Dispose()
    {
        lock (_lifetimeLock)
        {
            if (_disposed)
                return;
            _disposed = true;
            // Keep the cancellation source alive until Cancel and all requests have returned.
            _activeRequests++;
        }
        try { _shutdown.Cancel(); }
        finally { ReleaseLifetime(); }
    }

    private void ReleaseLifetime()
    {
        lock (_lifetimeLock)
        {
            if (--_activeRequests == 0 && _disposed)
            {
                _gate.Dispose();
                _shutdown.Dispose();
            }
        }
    }
}
