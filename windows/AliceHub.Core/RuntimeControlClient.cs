using System.Globalization;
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

public sealed record AudioMixerState(
    bool Supported,
    bool Initialized,
    bool HasVoice,
    int Master,
    int Bgm,
    int Se,
    int Voice,
    int MuteMask)
{
    public const int MuteMaster = 1 << 0;
    public const int MuteBgm = 1 << 1;
    public const int MuteSe = 1 << 2;
    public const int MuteVoice = 1 << 3;
    public const int MuteAllMask = MuteMaster | MuteBgm | MuteSe | MuteVoice;

    public const int DefaultVolume = 100;
    public const int MasterMax = 150;
    public const int ChannelMax = 200;

    public bool IsMuted(int flag) => (MuteMask & flag) != 0;
}

public sealed record QuickSaveSlotInfo(
    int Slot,
    bool Exists,
    bool Compatible,
    long TimestampMs,
    long SizeBytes,
    string? ThumbnailPath);

public sealed record QuickSaveListState(
    bool Supported,
    int MaxSlots,
    string AinSignature,
    IReadOnlyList<QuickSaveSlotInfo> Slots)
{
    public const int DefaultSlot = 1;

    public QuickSaveSlotInfo? FindSlot(int slot)
    {
        foreach (var item in Slots)
        {
            if (item.Slot == slot)
                return item;
        }
        return null;
    }
}

public sealed record QuickSaveOpResult(
    bool Ok,
    int Slot,
    long TimestampMs,
    string? ThumbnailPath,
    string? Error);

public sealed record ScreenshotResult(
    bool Ok,
    string Path,
    string Error);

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
    public static readonly TimeSpan QuickSaveTimeout = TimeSpan.FromSeconds(12);
    public static readonly TimeSpan ScreenshotTimeout = TimeSpan.FromSeconds(10);

    private static readonly HashSet<string> ReservedWindowsFileNames = new(StringComparer.OrdinalIgnoreCase)
    {
        "CON", "PRN", "AUX", "NUL",
        "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
        "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9",
    };

    public static string GetScreenshotExtension(GameEngine engine) => ".png";

    public static string SanitizeScreenshotTitle(string? title)
    {
        if (string.IsNullOrWhiteSpace(title))
            return "Game";

        var invalid = Path.GetInvalidFileNameChars();
        var sb = new StringBuilder(title.Length);
        bool prevUnderscore = false;
        foreach (char ch in title.Trim())
        {
            bool replace = char.IsWhiteSpace(ch) ||
                           char.IsControl(ch) ||
                           ch is '/' or '\\' or ':' or '*' or '?' or '"' or '<' or '>' or '|' ||
                           Array.IndexOf(invalid, ch) >= 0;
            if (replace)
            {
                if (!prevUnderscore && sb.Length > 0)
                {
                    sb.Append('_');
                    prevUnderscore = true;
                }
            }
            else
            {
                sb.Append(ch);
                prevUnderscore = false;
            }
        }

        string safe = sb.ToString().Trim('_', '.');
        if (safe.Length > 48)
            safe = safe[..48].TrimEnd('_', '.');
        if (string.IsNullOrWhiteSpace(safe) || ReservedWindowsFileNames.Contains(safe))
            return "Game";
        return safe;
    }

    public static string BuildScreenshotFileName(
        string? gameTitle,
        GameEngine engine,
        DateTimeOffset? timestamp = null)
    {
        string safeTitle = SanitizeScreenshotTitle(gameTitle);
        string stamp = (timestamp ?? DateTimeOffset.Now).ToString("yyyyMMdd_HHmmss_fff", CultureInfo.InvariantCulture);
        return $"AliceHub_{safeTitle}_{stamp}{GetScreenshotExtension(engine)}";
    }

    public static string ResolveScreenshotDirectory(string? dataRoot, string? preferredPicturesDir = null)
    {
        string picturesRoot = preferredPicturesDir is not null
            ? preferredPicturesDir
            : TryGetPicturesFolder();
        if (!string.IsNullOrWhiteSpace(picturesRoot))
        {
            string picturesTarget = Path.Combine(picturesRoot, "AliceHub");
            if (TryEnsureWritableDirectory(picturesTarget))
                return picturesTarget;
        }

        if (!string.IsNullOrWhiteSpace(dataRoot))
        {
            string fallbackTarget = Path.Combine(dataRoot, "screenshots");
            if (TryEnsureWritableDirectory(fallbackTarget))
                return fallbackTarget;
            return fallbackTarget;
        }

        string tempTarget = Path.Combine(Path.GetTempPath(), "AliceHub", "screenshots");
        TryEnsureWritableDirectory(tempTarget);
        return tempTarget;
    }

    public static string PickScreenshotFilePath(
        string? gameTitle,
        GameEngine engine,
        string? dataRoot,
        DateTimeOffset? timestamp = null,
        string? preferredPicturesDir = null)
    {
        string dir = ResolveScreenshotDirectory(dataRoot, preferredPicturesDir);
        return Path.Combine(dir, BuildScreenshotFileName(gameTitle, engine, timestamp));
    }

    public static string ResolveScreenshotsFolderToOpen(
        string? dataRoot,
        string? lastScreenshotPath = null,
        string? preferredPicturesDir = null)
    {
        if (!string.IsNullOrWhiteSpace(lastScreenshotPath))
        {
            try
            {
                string fullFile = Path.GetFullPath(lastScreenshotPath.Trim());
                if (!fullFile.Contains('"') && File.Exists(fullFile))
                {
                    string? parent = Path.GetDirectoryName(fullFile);
                    if (!string.IsNullOrWhiteSpace(parent) && Directory.Exists(parent))
                        return parent;
                }
            }
            catch
            {
                // Ignore malformed path and fall back to the resolved screenshots directory.
            }
        }

        string dir = ResolveScreenshotDirectory(dataRoot, preferredPicturesDir);
        if (!string.IsNullOrWhiteSpace(dir))
        {
            try
            {
                Directory.CreateDirectory(dir);
            }
            catch
            {
                // Best-effort directory creation before opening.
            }
        }
        return dir;
    }

    public static string BuildExplorerRevealArguments(
        string? dataRoot,
        string? lastScreenshotPath = null,
        string? preferredPicturesDir = null)
    {
        if (!string.IsNullOrWhiteSpace(lastScreenshotPath))
        {
            try
            {
                string fullFile = Path.GetFullPath(lastScreenshotPath.Trim());
                if (!fullFile.Contains('"') && File.Exists(fullFile))
                    return $"/select,\"{fullFile}\"";
            }
            catch
            {
                // Ignore malformed path and fall back to opening the screenshots directory.
            }
        }

        string dir = ResolveScreenshotsFolderToOpen(dataRoot, lastScreenshotPath: null, preferredPicturesDir);
        if (string.IsNullOrWhiteSpace(dir) || dir.Contains('"'))
            return string.Empty;
        return $"\"{dir}\"";
    }

    public static IReadOnlyList<string> BuildExplorerRevealArgumentList(string path)
    {
        if (string.IsNullOrWhiteSpace(path))
            return Array.Empty<string>();
        try
        {
            string full = Path.GetFullPath(path.Trim());
            if (File.Exists(full))
                return ["/select,", full];
            if (Directory.Exists(full))
                return [full];
            string? parent = Path.GetDirectoryName(full);
            if (!string.IsNullOrWhiteSpace(parent) && Directory.Exists(parent))
                return [parent];
        }
        catch
        {
            // Ignore malformed path.
        }
        return Array.Empty<string>();
    }

    public static IReadOnlyList<string> BuildExplorerRevealArgumentList(
        string? dataRoot,
        string? lastScreenshotPath,
        string? preferredPicturesDir = null)
    {
        if (!string.IsNullOrWhiteSpace(lastScreenshotPath))
        {
            try
            {
                string fullFile = Path.GetFullPath(lastScreenshotPath.Trim());
                if (File.Exists(fullFile))
                    return ["/select,", fullFile];
            }
            catch
            {
                // Ignore malformed path and fall back to opening the screenshots directory.
            }
        }

        string dir = ResolveScreenshotsFolderToOpen(dataRoot, lastScreenshotPath: null, preferredPicturesDir);
        if (string.IsNullOrWhiteSpace(dir))
            return Array.Empty<string>();
        return [dir];
    }

    private static string TryGetPicturesFolder()
    {
        try
        {
            return Environment.GetFolderPath(Environment.SpecialFolder.MyPictures);
        }
        catch
        {
            return string.Empty;
        }
    }

    private static bool TryEnsureWritableDirectory(string dir)
    {
        if (string.IsNullOrWhiteSpace(dir))
            return false;
        try
        {
            if (File.Exists(dir))
                return false;
            Directory.CreateDirectory(dir);
            string probe = Path.Combine(dir, $".alicehub-write-test-{Environment.ProcessId}-{Guid.NewGuid():N}.tmp");
            using (new FileStream(probe, FileMode.CreateNew, FileAccess.Write, FileShare.None))
            {
            }
            try { File.Delete(probe); } catch { }
            return true;
        }
        catch
        {
            return false;
        }
    }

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

    public async Task<bool> SetFontAdjustmentsAsync(
        int fontPercent,
        int letterSpacingPercent,
        int lineSpacingPercent,
        bool overflowGuard,
        int scrollbarPercent = DefaultUiScalePercent,
        CancellationToken ct = default)
    {
        int clampedFont = ClampFontScale(fontPercent);
        int clampedLetter = Math.Clamp(letterSpacingPercent, 50, 200);
        int clampedLine = Math.Clamp(lineSpacingPercent, 50, 200);
        int clampedScrollbar = ClampScrollbarScale(scrollbarPercent);
        using var doc = await SendRequestAsync(
            "fontAdjustments",
            new Dictionary<string, object?>
            {
                ["font"] = clampedFont,
                ["letterSpacing"] = clampedLetter,
                ["lineSpacing"] = clampedLine,
                ["overflowGuard"] = overflowGuard,
                ["scrollbar"] = clampedScrollbar,
            },
            ct).ConfigureAwait(false);
        return doc is not null && GetBool(doc.RootElement, "value");
    }

    public async Task<bool> SetUpscalerAsync(GameUpscalingConfig config, CancellationToken ct = default)
    {
        GameUpscalingConfig n = config.Normalized();
        var fields = new Dictionary<string, object?>
        {
            ["mode"] = n.Mode,
        };
        if (n.Mode != GameUpscalingSettings.Default)
        {
            if (GameUpscalingSettings.SupportsStrength(n.Mode))
                fields["strength"] = n.Strength;
            if (GameUpscalingSettings.SupportsDeblur(n.Mode))
                fields["deblur"] = n.Deblur;
            if (GameUpscalingSettings.SupportsEdgeThreshold(n.Mode))
                fields["edgeThreshold"] = n.EdgeThreshold;
            if (GameUpscalingSettings.SupportsSoftness(n.Mode))
                fields["softness"] = n.Softness;
            if (GameUpscalingSettings.SupportsAntiRinging(n.Mode))
                fields["antiRing"] = n.AntiRinging ? 1 : 0;
            fields["vibrance"] = n.Vibrance;
            fields["gamma"] = n.GammaPercent;
            fields["minScale"] = n.MinScalePercent;
        }
        using var doc = await SendRequestAsync("setUpscaler", fields, ct).ConfigureAwait(false);
        return doc is not null && GetBool(doc.RootElement, "value");
    }

    public Task<bool> SetUpscalerAsync(string mode, CancellationToken ct = default) =>
        SetUpscalerAsync(GameUpscalingConfig.ForMode(mode), ct);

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

    public async Task<bool> QuitGameAsync(CancellationToken ct = default)
    {
        using var doc = await SendRequestAsync("quit", null, ct, TimeSpan.FromMilliseconds(600)).ConfigureAwait(false);
        return doc is not null && GetBool(doc.RootElement, "value");
    }

    public async Task<AudioMixerState?> GetAudioMixerAsync(CancellationToken ct = default)
    {
        using var doc = await SendRequestAsync("getAudioMixer", null, ct).ConfigureAwait(false);
        if (doc is null)
            return null;
        return ParseAudioMixerState(doc.RootElement);
    }

    public async Task<AudioMixerState?> SetAudioMixerAsync(
        int master,
        int bgm,
        int se,
        int voice,
        int muteMask,
        CancellationToken ct = default)
    {
        int clampedMaster = Math.Clamp(master, 0, AudioMixerState.MasterMax);
        int clampedBgm = Math.Clamp(bgm, 0, AudioMixerState.ChannelMax);
        int clampedSe = Math.Clamp(se, 0, AudioMixerState.ChannelMax);
        int clampedVoice = Math.Clamp(voice, 0, AudioMixerState.ChannelMax);
        int clampedMute = muteMask & AudioMixerState.MuteAllMask;

        using var doc = await SendRequestAsync(
            "setAudioMixer",
            new Dictionary<string, object?>
            {
                ["master"] = clampedMaster,
                ["bgm"] = clampedBgm,
                ["se"] = clampedSe,
                ["voice"] = clampedVoice,
                ["muteMask"] = clampedMute,
            },
            ct).ConfigureAwait(false);
        if (doc is null)
            return null;
        return ParseAudioMixerState(
            doc.RootElement,
            clampedMaster,
            clampedBgm,
            clampedSe,
            clampedVoice,
            clampedMute);
    }

    public async Task<QuickSaveListState?> GetQuickSaveListAsync(CancellationToken ct = default)
    {
        using var doc = await SendRequestAsync("quicksaveList", null, ct).ConfigureAwait(false);
        if (doc is null)
            return null;
        return ParseQuickSaveListState(doc.RootElement);
    }

    public async Task<QuickSaveOpResult?> QuickSaveAsync(int slot, CancellationToken ct = default)
    {
        using var doc = await SendRequestAsync(
            "quicksaveSave",
            new Dictionary<string, object?> { ["slot"] = slot },
            ct,
            QuickSaveTimeout).ConfigureAwait(false);
        if (doc is null)
            return null;
        return ParseQuickSaveOpResult(doc.RootElement, slot);
    }

    public async Task<QuickSaveOpResult?> QuickLoadAsync(int slot, CancellationToken ct = default)
    {
        using var doc = await SendRequestAsync(
            "quicksaveLoad",
            new Dictionary<string, object?> { ["slot"] = slot },
            ct,
            QuickSaveTimeout).ConfigureAwait(false);
        if (doc is null)
            return null;
        return ParseQuickSaveOpResult(doc.RootElement, slot);
    }

    public async Task<QuickSaveOpResult?> DeleteQuickSaveAsync(int slot, CancellationToken ct = default)
    {
        using var doc = await SendRequestAsync(
            "quicksaveDelete",
            new Dictionary<string, object?> { ["slot"] = slot },
            ct).ConfigureAwait(false);
        if (doc is null)
            return null;
        return ParseQuickSaveOpResult(doc.RootElement, slot);
    }

    public async Task<ScreenshotResult> TakeScreenshotAsync(string path, CancellationToken ct = default)
    {
        if (string.IsNullOrWhiteSpace(path))
            return new ScreenshotResult(false, string.Empty, "invalid_path");

        using var doc = await SendRequestAsync(
            "screenshot",
            new Dictionary<string, object?> { ["path"] = path },
            ct,
            ScreenshotTimeout,
            allowTopLevelError: true).ConfigureAwait(false);
        if (doc is null)
            return new ScreenshotResult(false, string.Empty, "timeout");
        return ParseScreenshotResult(doc.RootElement, path);
    }

    private async Task<JsonDocument?> SendRequestAsync(
        string op,
        Dictionary<string, object?>? extraFields,
        CancellationToken ct,
        TimeSpan? timeoutOverride = null,
        bool allowTopLevelError = false)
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

            var effectiveTimeout = timeoutOverride is { } ov && ov > TimeSpan.Zero ? ov : _timeout;
            var id = Guid.NewGuid().ToString("N");
            var payload = new Dictionary<string, object?>
            {
                ["id"] = id,
                ["op"] = op,
                ["expires"] = DateTimeOffset.UtcNow.ToUnixTimeMilliseconds() / 1000.0 + Math.Max(1.0, effectiveTimeout.TotalSeconds),
            };
            if (extraFields is not null)
            {
                foreach (var kv in extraFields)
                    payload[kv.Key] = kv.Value;
            }

            var json = JsonSerializer.Serialize(payload);
            if (!await WriteFileAtomicAsync(_requestPath, json, ct).ConfigureAwait(false))
                return null;

            var deadline = DateTime.UtcNow + effectiveTimeout;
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
                            if (!allowTopLevelError && doc.RootElement.TryGetProperty("error", out _))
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

    private static async Task<bool> WriteFileAtomicAsync(string targetPath, string content, CancellationToken ct)
    {
        var tmpPath = $"{targetPath}.{Environment.ProcessId}.tmp";
        var bytes = Encoding.UTF8.GetBytes(content);
        bool moved = false;
        try
        {
            using (var fs = new FileStream(tmpPath, FileMode.Create, FileAccess.Write, FileShare.ReadWrite | FileShare.Delete))
            {
                fs.Write(bytes, 0, bytes.Length);
                fs.Flush();
            }
            const int maxAttempts = 20;
            for (var attempt = 0; attempt < maxAttempts; attempt++)
            {
                ct.ThrowIfCancellationRequested();
                try
                {
                    File.Move(tmpPath, targetPath, overwrite: true);
                    moved = true;
                    return true;
                }
                catch (Exception ex) when ((ex is IOException or UnauthorizedAccessException) && attempt < maxAttempts - 1)
                {
                    await Task.Delay(attempt < 5 ? 5 : attempt < 12 ? 10 : 15, ct).ConfigureAwait(false);
                }
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
                {
                    break;
                }
            }
            return false;
        }
        finally
        {
            if (!moved)
            {
                try { File.Delete(tmpPath); } catch { }
            }
        }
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

    private static AudioMixerState? ParseAudioMixerState(
        JsonElement outer,
        int fallbackMaster = AudioMixerState.DefaultVolume,
        int fallbackBgm = AudioMixerState.DefaultVolume,
        int fallbackSe = AudioMixerState.DefaultVolume,
        int fallbackVoice = AudioMixerState.DefaultVolume,
        int fallbackMuteMask = 0)
    {
        using var innerDoc = TryParseInnerJson(outer);
        if (innerDoc is null)
            return null;

        var inner = innerDoc.RootElement;
        return new AudioMixerState(
            Supported: GetBool(inner, "supported"),
            Initialized: GetBool(inner, "initialized"),
            HasVoice: GetBool(inner, "hasVoice"),
            Master: Math.Clamp(GetInt(inner, "master", fallbackMaster), 0, AudioMixerState.MasterMax),
            Bgm: Math.Clamp(GetInt(inner, "bgm", fallbackBgm), 0, AudioMixerState.ChannelMax),
            Se: Math.Clamp(GetInt(inner, "se", fallbackSe), 0, AudioMixerState.ChannelMax),
            Voice: Math.Clamp(GetInt(inner, "voice", fallbackVoice), 0, AudioMixerState.ChannelMax),
            MuteMask: GetInt(inner, "muteMask", fallbackMuteMask) & AudioMixerState.MuteAllMask);
    }

    private static QuickSaveListState? ParseQuickSaveListState(JsonElement outer)
    {
        using var innerDoc = TryParseInnerJson(outer);
        if (innerDoc is null)
            return null;

        var inner = innerDoc.RootElement;
        var slots = new List<QuickSaveSlotInfo>();
        if (inner.TryGetProperty("slots", out var slotsProp) && slotsProp.ValueKind == JsonValueKind.Array)
        {
            foreach (var item in slotsProp.EnumerateArray())
            {
                if (item.ValueKind != JsonValueKind.Object)
                    continue;
                int slot = GetInt(item, "slot");
                if (slot <= 0)
                    continue;
                slots.Add(new QuickSaveSlotInfo(
                    Slot: slot,
                    Exists: GetBool(item, "exists"),
                    Compatible: GetBool(item, "compatible"),
                    TimestampMs: Math.Max(0L, GetInt64(item, "timestampMs")),
                    SizeBytes: Math.Max(0L, GetInt64(item, "sizeBytes")),
                    ThumbnailPath: GetNullableString(item, "thumbnailPath")));
            }
        }

        return new QuickSaveListState(
            Supported: GetBool(inner, "supported"),
            MaxSlots: Math.Max(0, GetInt(inner, "maxSlots")),
            AinSignature: GetString(inner, "ainSig"),
            Slots: slots.AsReadOnly());
    }

    private static QuickSaveOpResult? ParseQuickSaveOpResult(JsonElement outer, int fallbackSlot)
    {
        using var innerDoc = TryParseInnerJson(outer);
        if (innerDoc is null)
            return null;

        var inner = innerDoc.RootElement;
        bool ok = GetBool(inner, "ok");
        return new QuickSaveOpResult(
            Ok: ok,
            Slot: GetInt(inner, "slot", fallbackSlot),
            TimestampMs: Math.Max(0L, GetInt64(inner, "timestampMs")),
            ThumbnailPath: GetNullableString(inner, "thumbnailPath"),
            Error: ok ? null : GetNullableString(inner, "error"));
    }

    private static ScreenshotResult ParseScreenshotResult(JsonElement outer, string requestedPath)
    {
        if (outer.TryGetProperty("error", out _))
            return new ScreenshotResult(false, string.Empty, GetString(outer, "error", "failed"));

        using var innerDoc = TryParseInnerJson(outer);
        if (innerDoc is null)
            return new ScreenshotResult(false, string.Empty, "invalid_response");

        var inner = innerDoc.RootElement;
        bool ok = GetBool(inner, "ok");
        return new ScreenshotResult(
            Ok: ok,
            Path: ok ? GetString(inner, "path", requestedPath) : string.Empty,
            Error: ok ? string.Empty : GetString(inner, "error", "failed"));
    }

    private static JsonDocument? TryParseInnerJson(JsonElement outer)
    {
        if (!outer.TryGetProperty("json", out var jsonProp) || jsonProp.ValueKind != JsonValueKind.String)
            return null;
        var raw = jsonProp.GetString();
        if (string.IsNullOrWhiteSpace(raw))
            return null;
        try
        {
            var doc = JsonDocument.Parse(raw);
            if (doc.RootElement.ValueKind != JsonValueKind.Object)
            {
                doc.Dispose();
                return null;
            }
            return doc;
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

    private static string? GetNullableString(JsonElement root, string key)
    {
        if (!root.TryGetProperty(key, out var prop) || prop.ValueKind != JsonValueKind.String)
            return null;
        var value = prop.GetString();
        return string.IsNullOrWhiteSpace(value) ? null : value;
    }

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

    private static long GetInt64(JsonElement root, string key, long fallback = 0)
    {
        if (!root.TryGetProperty(key, out var prop) || prop.ValueKind != JsonValueKind.Number)
            return fallback;
        if (prop.TryGetInt64(out var v))
            return v;
        if (prop.TryGetDouble(out var d) && double.IsFinite(d))
            return (long)Math.Round(d);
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
