using System.Runtime.InteropServices;
using System.Text.Json;

namespace AliceHub.Core;

public sealed record AudioOutputDeviceInfo(int DeviceId, string Name, int Channels);

public sealed record AudioEnvironmentSnapshot(
    IReadOnlyList<AudioOutputDeviceInfo> OutputDevices,
    DateTimeOffset ProbedAtUtc,
    string? ProbeError = null)
{
    public bool HasAudioOutput => OutputDevices.Count > 0;
}

public sealed record SoundFontValidationResult(
    bool IsValid,
    string? Path,
    long FileSizeBytes,
    string StatusCode,
    string Message);

public sealed class EngineLaunchDiagnostics
{
    public DateTimeOffset RecordedAtUtc { get; set; }
    public string InstanceKey { get; set; } = "";
    public string GameTitle { get; set; } = "";
    public string Engine { get; set; } = "";
    public bool HasInstanceOverride { get; set; }

    public bool RequestedFullscreen { get; set; }
    public bool EffectiveFullscreen { get; set; }
    public int RequestedTargetFps { get; set; }
    public int EffectiveTargetFps { get; set; }
    public string RequestedVsyncMode { get; set; } = DisplayAudioSettings.VsyncAuto;
    public string EffectiveVsyncMode { get; set; } = DisplayAudioSettings.VsyncAuto;
    public string RequestedRenderer2D { get; set; } = DisplayAudioSettings.RendererAuto;
    public string EffectiveRenderer2D { get; set; } = DisplayAudioSettings.RendererAuto;

    public string RequestedAudioDriver { get; set; } = DisplayAudioSettings.AudioAuto;
    public string EffectiveAudioDriver { get; set; } = DisplayAudioSettings.AudioAuto;
    public bool AutoFallbackToDummyAudio { get; set; }
    public int DetectedAudioDeviceCount { get; set; }
    public List<string> DetectedAudioDevices { get; set; } = [];

    public string RequestedMidiMode { get; set; } = DisplayAudioSettings.MidiAuto;
    public string EffectiveMidiMode { get; set; } = DisplayAudioSettings.MidiDisabled;
    public string? EffectiveSoundFontPath { get; set; }
    public string? SoundFontStatus { get; set; }

    public List<string> AppliedArgs { get; set; } = [];
    public Dictionary<string, string> AppliedEnv { get; set; } = [];
    public List<string> FallbackReasons { get; set; } = [];

    private static readonly JsonSerializerOptions JsonOptions = new()
    {
        WriteIndented = true,
        PropertyNameCaseInsensitive = true,
    };

    public static string GetDiagnosticsPath(string dataRoot)
    {
        string logsDir = Path.Combine(dataRoot, "logs");
        Directory.CreateDirectory(logsDir);
        return Path.Combine(logsDir, "display-audio-diagnostics.json");
    }

    public void Save(string dataRoot)
    {
        try
        {
            string path = GetDiagnosticsPath(dataRoot);
            string tmp = path + ".tmp";
            string json = JsonSerializer.Serialize(this, JsonOptions);
            File.WriteAllText(tmp, json);
            File.Move(tmp, path, overwrite: true);
        }
        catch
        {
            // Diagnostics recording must never block game launch.
        }
    }

    public static EngineLaunchDiagnostics? LoadLast(string dataRoot)
    {
        try
        {
            string path = Path.Combine(dataRoot, "logs", "display-audio-diagnostics.json");
            if (!File.Exists(path))
                return null;
            string json = File.ReadAllText(path);
            return JsonSerializer.Deserialize<EngineLaunchDiagnostics>(json, JsonOptions);
        }
        catch
        {
            return null;
        }
    }

    public static EngineLaunchDiagnostics FromResolved(
        GameEntry game,
        ResolvedDisplayAudioConfig resolved,
        IEnumerable<string> appliedArgs,
        IReadOnlyDictionary<string, string> appliedEnv)
    {
        return new EngineLaunchDiagnostics
        {
            RecordedAtUtc = DateTimeOffset.UtcNow,
            InstanceKey = resolved.InstanceKey,
            GameTitle = game.Title,
            Engine = game.EngineDisplayName,
            HasInstanceOverride = resolved.HasInstanceOverride,
            RequestedFullscreen = resolved.RequestedFullscreen,
            EffectiveFullscreen = resolved.EffectiveFullscreen,
            RequestedTargetFps = resolved.RequestedTargetFps,
            EffectiveTargetFps = resolved.EffectiveTargetFps,
            RequestedVsyncMode = resolved.RequestedVsyncMode,
            EffectiveVsyncMode = resolved.EffectiveVsyncMode,
            RequestedRenderer2D = resolved.RequestedRenderer2D,
            EffectiveRenderer2D = resolved.EffectiveRenderer2D,
            RequestedAudioDriver = resolved.RequestedAudioDriver,
            EffectiveAudioDriver = resolved.EffectiveAudioDriver,
            AutoFallbackToDummyAudio = resolved.AutoFallbackToDummyAudio,
            DetectedAudioDeviceCount = resolved.AudioEnvironment.OutputDevices.Count,
            DetectedAudioDevices = resolved.AudioEnvironment.OutputDevices.Select(d => d.Name).ToList(),
            RequestedMidiMode = resolved.RequestedMidiMode,
            EffectiveMidiMode = resolved.EffectiveMidiMode,
            EffectiveSoundFontPath = resolved.EffectiveSoundFontPath,
            SoundFontStatus = resolved.SoundFontValidation?.StatusCode,
            AppliedArgs = appliedArgs.ToList(),
            AppliedEnv = new Dictionary<string, string>(appliedEnv, StringComparer.Ordinal),
            FallbackReasons = resolved.FallbackReasons.ToList(),
        };
    }

    public string FormatSummary(string lang)
    {
        string fs = EffectiveFullscreen
            ? Strings.T(lang, "全屏", "Fullscreen", "フルスクリーン")
            : Strings.T(lang, "窗口", "Windowed", "ウィンドウ");
        string sf = string.IsNullOrWhiteSpace(EffectiveSoundFontPath)
            ? "-"
            : Path.GetFileName(EffectiveSoundFontPath);
        string core = $"{GameTitle} ({Engine}) · {EffectiveTargetFps} FPS · VSync={EffectiveVsyncMode} · 2D={EffectiveRenderer2D} · {fs} · Audio={EffectiveAudioDriver} ({DetectedAudioDeviceCount}) · MIDI={EffectiveMidiMode} ({sf})";
        if (FallbackReasons.Count > 0)
            return $"{core}\n{Strings.T(lang, "回退", "Fallback", "フォールバック")}: {string.Join(" | ", FallbackReasons)}";
        return core;
    }
}

public static class AudioDiagnostics
{
    /// <summary>
    /// Optional test/override hook for deterministic audio-device probing (e.g. headless/hot-plug tests).
    /// </summary>
    public static Func<AudioEnvironmentSnapshot>? ProbeOverride { get; set; }

    public static AudioEnvironmentSnapshot ProbeAudioEnvironment()
    {
        Func<AudioEnvironmentSnapshot>? hook = ProbeOverride;
        if (hook is not null)
            return hook();

        var devices = new List<AudioOutputDeviceInfo>();
        if (!OperatingSystem.IsWindows())
            return new AudioEnvironmentSnapshot(devices, DateTimeOffset.UtcNow, "Non-Windows platform");

        try
        {
            uint count = waveOutGetNumDevs();
            uint capsSize = (uint)Marshal.SizeOf<WaveOutCapsW>();
            for (uint i = 0; i < count; i++)
            {
                if (waveOutGetDevCapsW((nuint)i, out WaveOutCapsW caps, capsSize) == 0)
                {
                    string name = string.IsNullOrWhiteSpace(caps.szPname)
                        ? $"Audio Device #{i}"
                        : caps.szPname.Trim();
                    devices.Add(new AudioOutputDeviceInfo((int)i, name, caps.wChannels));
                }
            }
            return new AudioEnvironmentSnapshot(devices, DateTimeOffset.UtcNow);
        }
        catch (Exception ex)
        {
            return new AudioEnvironmentSnapshot(devices, DateTimeOffset.UtcNow, ex.Message);
        }
    }

    public static SoundFontValidationResult ValidateSoundFont(string? path)
    {
        if (string.IsNullOrWhiteSpace(path))
            return new SoundFontValidationResult(false, null, 0, "unset", "No SoundFont path configured.");

        string fullPath;
        try
        {
            fullPath = Path.GetFullPath(path.Trim());
        }
        catch (Exception ex)
        {
            return new SoundFontValidationResult(false, path, 0, "invalid_path", ex.Message);
        }

        if (!File.Exists(fullPath))
            return new SoundFontValidationResult(false, fullPath, 0, "missing", "SoundFont file does not exist.");

        try
        {
            var info = new FileInfo(fullPath);
            if (info.Length < 12)
                return new SoundFontValidationResult(false, fullPath, info.Length, "too_small", "File is too small to be a valid SF2 SoundFont.");

            Span<byte> header = stackalloc byte[12];
            using (var fs = new FileStream(fullPath, FileMode.Open, FileAccess.Read, FileShare.ReadWrite))
            {
                int read = fs.Read(header);
                if (read < 12)
                    return new SoundFontValidationResult(false, fullPath, info.Length, "unreadable", "Unable to read SF2 header.");
            }

            bool isRiff = header[0] == (byte)'R' && header[1] == (byte)'I' && header[2] == (byte)'F' && header[3] == (byte)'F';
            bool isSfbk = header[8] == (byte)'s' && header[9] == (byte)'f' && header[10] == (byte)'b' && header[11] == (byte)'k';
            if (!isRiff || !isSfbk)
                return new SoundFontValidationResult(false, fullPath, info.Length, "invalid_header", "File does not start with a valid RIFF/sfbk SoundFont header.");

            return new SoundFontValidationResult(true, fullPath, info.Length, "ok", $"Valid SF2 ({info.Length / 1024.0:F0} KB)");
        }
        catch (Exception ex)
        {
            return new SoundFontValidationResult(false, fullPath, 0, "io_error", ex.Message);
        }
    }

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    private struct WaveOutCapsW
    {
        public ushort wMid;
        public ushort wPid;
        public uint vDriverVersion;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)]
        public string szPname;
        public uint dwFormats;
        public ushort wChannels;
        public ushort wReserved1;
        public uint dwSupport;
    }

    [DllImport("winmm.dll", CharSet = CharSet.Unicode)]
    private static extern uint waveOutGetNumDevs();

    [DllImport("winmm.dll", CharSet = CharSet.Unicode)]
    private static extern uint waveOutGetDevCapsW(nuint uDeviceID, out WaveOutCapsW pwoc, uint cbwoc);
}
