using System.Security.Cryptography;
using System.Text;

namespace AliceHub.Core;

public static class DisplayAudioSettings
{
    public const int DefaultTargetFps = 60;
    public static readonly int[] TargetFpsOptions = [30, 60, 90, 120];

    public const string VsyncAuto = "auto";
    public const string VsyncOn = "on";
    public const string VsyncOff = "off";
    public static readonly string[] VsyncOptions = [VsyncAuto, VsyncOn, VsyncOff];

    public const string RendererAuto = "auto";
    public const string RendererDirect3D11 = "direct3d11";
    public const string RendererDirect3D = "direct3d";
    public const string RendererOpenGL = "opengl";
    public const string RendererSoftware = "software";
    public static readonly string[] Renderer2DOptions =
        [RendererAuto, RendererDirect3D11, RendererDirect3D, RendererOpenGL, RendererSoftware];

    public const string AudioAuto = "auto";
    public const string AudioWasapi = "wasapi";
    public const string AudioDirectSound = "directsound";
    public const string AudioWinMm = "winmm";
    public const string AudioDummy = "dummy";
    public static readonly string[] AudioDriverOptions =
        [AudioAuto, AudioWasapi, AudioDirectSound, AudioWinMm, AudioDummy];

    public const string MidiAuto = "auto";
    public const string MidiSoundFont = "soundfont";
    public const string MidiDisabled = "disabled";
    public static readonly string[] MidiModeOptions = [MidiAuto, MidiSoundFont, MidiDisabled];

    public static int NormalizeTargetFps(int fps) =>
        Array.IndexOf(TargetFpsOptions, fps) >= 0 ? fps : DefaultTargetFps;

    public static string NormalizeVsync(string? raw)
    {
        if (string.IsNullOrWhiteSpace(raw))
            return VsyncAuto;
        return raw.Trim().ToLowerInvariant() switch
        {
            VsyncOn or "1" or "true" => VsyncOn,
            VsyncOff or "0" or "false" => VsyncOff,
            _ => VsyncAuto,
        };
    }

    public static string NormalizeRenderer2D(string? raw)
    {
        if (string.IsNullOrWhiteSpace(raw))
            return RendererAuto;
        return raw.Trim().ToLowerInvariant() switch
        {
            RendererDirect3D11 or "d3d11" => RendererDirect3D11,
            RendererDirect3D or "d3d" or "d3d9" => RendererDirect3D,
            RendererOpenGL or "gl" => RendererOpenGL,
            RendererSoftware or "sw" => RendererSoftware,
            _ => RendererAuto,
        };
    }

    public static string NormalizeAudioDriver(string? raw)
    {
        if (string.IsNullOrWhiteSpace(raw))
            return AudioAuto;
        return raw.Trim().ToLowerInvariant() switch
        {
            AudioWasapi => AudioWasapi,
            AudioDirectSound or "dsound" => AudioDirectSound,
            AudioWinMm or "mme" => AudioWinMm,
            AudioDummy or "silent" => AudioDummy,
            _ => AudioAuto,
        };
    }

    public static string NormalizeMidiMode(string? raw)
    {
        if (string.IsNullOrWhiteSpace(raw))
            return MidiAuto;
        return raw.Trim().ToLowerInvariant() switch
        {
            MidiSoundFont or "sf2" or "tsf" or "e" => MidiSoundFont,
            MidiDisabled or "off" or "none" or "0" => MidiDisabled,
            _ => MidiAuto,
        };
    }

    public static string? NormalizeSoundFontPath(string? raw)
    {
        if (string.IsNullOrWhiteSpace(raw))
            return null;
        return raw.Trim();
    }

    /// <summary>
    /// Computes the shared stable instance key matching the GameInstanceIdentity contract:
    /// relative forward-slash path inside dataRoot (e.g. "games/rance10-1"), or
    /// "linked/&lt;name&gt;__&lt;sha256-prefix-12&gt;" for external/linked paths.
    /// </summary>
    public static string ResolveInstanceKey(GameEntry game, string dataRoot) =>
        !string.IsNullOrWhiteSpace(game.InstanceId)
            ? game.InstanceId
            : GameInstanceIdentity.ComputeInstanceId(game.FolderPath, dataRoot, game.IsLinked);

    public static EngineDisplayAudioCapabilities GetCapabilities(GameEngine engine) =>
        EngineDisplayAudioCapabilities.ForEngine(engine);

    public static ResolvedDisplayAudioConfig ResolveForGame(
        GameEntry game,
        AppSettings settings,
        string dataRoot,
        string? baseDir = null,
        AudioEnvironmentSnapshot? audioSnapshot = null)
    {
        string instanceKey = ResolveInstanceKey(game, dataRoot);
        GameDisplayAudioOverride? ov = null;
        if (settings.GameDisplayAudioOverrides is not null &&
            settings.GameDisplayAudioOverrides.TryGetValue(instanceKey, out GameDisplayAudioOverride? found))
        {
            ov = found;
        }

        EngineDisplayAudioCapabilities caps = GetCapabilities(game.Engine);
        var fallbackReasons = new List<string>();

        bool requestedFullscreen = ov?.Fullscreen ?? settings.Fullscreen;
        bool effectiveFullscreen = caps.SupportsLaunchFullscreen && requestedFullscreen;

        int requestedTargetFps = NormalizeTargetFps(ov?.TargetFps ?? settings.TargetFps);
        int effectiveTargetFps = requestedTargetFps;

        string requestedVsync = NormalizeVsync(ov?.VsyncMode ?? settings.VsyncMode);
        string effectiveVsync = caps.SupportsVsyncOverride ? requestedVsync : VsyncAuto;

        string requestedRenderer2D = NormalizeRenderer2D(ov?.Renderer2D ?? settings.Renderer2D);
        string effectiveRenderer2D = caps.SupportsRenderer2D ? requestedRenderer2D : RendererAuto;

        string requestedAudioDriver = NormalizeAudioDriver(ov?.AudioDriver ?? settings.AudioDriver);
        bool autoFallbackToDummy = ov?.AutoFallbackToDummyAudio ?? settings.AutoFallbackToDummyAudio;
        AudioEnvironmentSnapshot env = audioSnapshot ?? AudioDiagnostics.ProbeAudioEnvironment();

        string effectiveAudioDriver = requestedAudioDriver;
        if (requestedAudioDriver != AudioDummy && autoFallbackToDummy && !env.HasAudioOutput)
        {
            effectiveAudioDriver = AudioDummy;
            fallbackReasons.Add("No Windows audio output device detected; fell back to dummy audio driver.");
        }

        string requestedMidiMode = NormalizeMidiMode(ov?.MidiMode ?? settings.MidiMode);
        string? requestedCustomSf2 = NormalizeSoundFontPath(ov?.CustomSoundFontPath ?? settings.CustomSoundFontPath);
        string? bundledSf2 = PortablePaths.FindSharedAsset(Path.Combine("soundfonts", "TimGM6mb.sf2"), null, baseDir);

        string effectiveMidiMode = caps.SupportsMidiSoundFont ? requestedMidiMode : MidiDisabled;
        string? effectiveSoundFontPath = null;
        SoundFontValidationResult? soundFontValidation = null;

        if (caps.SupportsMidiSoundFont && effectiveMidiMode != MidiDisabled)
        {
            if (!string.IsNullOrWhiteSpace(requestedCustomSf2))
            {
                SoundFontValidationResult customCheck = AudioDiagnostics.ValidateSoundFont(requestedCustomSf2);
                if (customCheck.IsValid)
                {
                    effectiveSoundFontPath = customCheck.Path;
                    soundFontValidation = customCheck;
                }
                else
                {
                    fallbackReasons.Add($"Custom SoundFont unavailable ({customCheck.StatusCode}); falling back to bundled SoundFont.");
                }
            }

            if (string.IsNullOrWhiteSpace(effectiveSoundFontPath) && !string.IsNullOrWhiteSpace(bundledSf2))
            {
                SoundFontValidationResult bundledCheck = AudioDiagnostics.ValidateSoundFont(bundledSf2);
                if (bundledCheck.IsValid)
                {
                    effectiveSoundFontPath = bundledCheck.Path;
                    soundFontValidation = bundledCheck;
                }
                else
                {
                    soundFontValidation = bundledCheck;
                    fallbackReasons.Add($"Bundled SoundFont invalid ({bundledCheck.StatusCode}); MIDI synth disabled for launch.");
                }
            }

            if (string.IsNullOrWhiteSpace(effectiveSoundFontPath))
            {
                if (effectiveMidiMode == MidiSoundFont)
                    fallbackReasons.Add("No valid SoundFont (.sf2) found; MIDI synth could not be enabled.");
                effectiveMidiMode = MidiDisabled;
            }
        }

        return new ResolvedDisplayAudioConfig
        {
            InstanceKey = instanceKey,
            Engine = game.Engine,
            Capabilities = caps,
            HasInstanceOverride = ov is not null && !ov.IsEmpty,
            RequestedFullscreen = requestedFullscreen,
            EffectiveFullscreen = effectiveFullscreen,
            RequestedTargetFps = requestedTargetFps,
            EffectiveTargetFps = effectiveTargetFps,
            RequestedVsyncMode = requestedVsync,
            EffectiveVsyncMode = effectiveVsync,
            RequestedRenderer2D = requestedRenderer2D,
            EffectiveRenderer2D = effectiveRenderer2D,
            RequestedAudioDriver = requestedAudioDriver,
            EffectiveAudioDriver = effectiveAudioDriver,
            AutoFallbackToDummyAudio = autoFallbackToDummy,
            RequestedMidiMode = requestedMidiMode,
            EffectiveMidiMode = effectiveMidiMode,
            RequestedCustomSoundFontPath = requestedCustomSf2,
            EffectiveSoundFontPath = effectiveSoundFontPath,
            SoundFontValidation = soundFontValidation,
            AudioEnvironment = env,
            FallbackReasons = fallbackReasons,
        };
    }
}

public sealed record EngineDisplayAudioCapabilities(
    GameEngine Engine,
    bool SupportsLaunchFullscreen,
    bool SupportsTargetFps,
    bool SupportsVsyncOverride,
    bool SupportsRenderer2D,
    bool SupportsAudioDriver,
    bool SupportsMidiSoundFont)
{
    public static EngineDisplayAudioCapabilities ForEngine(GameEngine engine) => engine switch
    {
        GameEngine.System4 => new EngineDisplayAudioCapabilities(
            Engine: GameEngine.System4,
            SupportsLaunchFullscreen: false,
            SupportsTargetFps: true,
            SupportsVsyncOverride: true,
            SupportsRenderer2D: false,
            SupportsAudioDriver: true,
            SupportsMidiSoundFont: false),
        GameEngine.System35 => new EngineDisplayAudioCapabilities(
            Engine: GameEngine.System35,
            SupportsLaunchFullscreen: true,
            SupportsTargetFps: true,
            SupportsVsyncOverride: true,
            SupportsRenderer2D: true,
            SupportsAudioDriver: true,
            SupportsMidiSoundFont: true),
        GameEngine.System3 => new EngineDisplayAudioCapabilities(
            Engine: GameEngine.System3,
            SupportsLaunchFullscreen: false,
            SupportsTargetFps: true,
            SupportsVsyncOverride: false,
            SupportsRenderer2D: true,
            SupportsAudioDriver: true,
            SupportsMidiSoundFont: false),
        _ => new EngineDisplayAudioCapabilities(
            Engine: engine,
            SupportsLaunchFullscreen: true,
            SupportsTargetFps: true,
            SupportsVsyncOverride: true,
            SupportsRenderer2D: true,
            SupportsAudioDriver: true,
            SupportsMidiSoundFont: true),
    };

    public string GetUnsupportedReason(string settingKey, string lang) => (Engine, settingKey) switch
    {
        (GameEngine.System4, "fullscreen") => Strings.T(
            lang,
            "System 4 无启动全屏参数，运行中可按 Alt+Enter 切换全屏",
            "System 4 has no launch fullscreen flag; press Alt+Enter while playing",
            "System 4 には起動時フルスクリーン引数がありません（プレイ中に Alt+Enter で切替）"),
        (GameEngine.System3, "fullscreen") => Strings.T(
            lang,
            "System 3 无启动全屏参数，运行中可按 Alt+Enter 切换全屏",
            "System 3 has no launch fullscreen flag; press Alt+Enter while playing",
            "System 3 には起動時フルスクリーン引数がありません（プレイ中に Alt+Enter で切替）"),
        (GameEngine.System3, "vsync") => Strings.T(
            lang,
            "System 3 Windows 渲染器固定开启 VSync",
            "System 3 Windows renderer uses fixed VSync",
            "System 3 Windows レンダラーは VSync 固定です"),
        (GameEngine.System4, "renderer2d") => Strings.T(
            lang,
            "System 4 直接使用 OpenGL，不使用 SDL 2D 渲染器",
            "System 4 renders via OpenGL directly (SDL 2D renderer not used)",
            "System 4 は OpenGL を直接使用するため SDL 2D レンダラーは対象外です"),
        (GameEngine.System4, "midi") => Strings.T(
            lang,
            "仅 System 3.5 使用 SoundFont MIDI 合成器",
            "SoundFont MIDI synthesis applies to System 3.5 only",
            "SoundFont MIDI シンセは System 3.5 専用です"),
        (GameEngine.System3, "midi") => Strings.T(
            lang,
            "System 3 使用内置 FM/MIDI 音源，不使用 System 3.5 SoundFont",
            "System 3 uses its built-in FM/MIDI synth, not System 3.5 SoundFont",
            "System 3 は内蔵 FM/MIDI 音源を使用するため対象外です"),
        _ => "",
    };
}

public sealed class GameDisplayAudioOverride
{
    public bool? Fullscreen { get; set; }
    public int? TargetFps { get; set; }
    public string? VsyncMode { get; set; }
    public string? Renderer2D { get; set; }
    public string? AudioDriver { get; set; }
    public bool? AutoFallbackToDummyAudio { get; set; }
    public string? MidiMode { get; set; }
    public string? CustomSoundFontPath { get; set; }

    public bool IsEmpty =>
        Fullscreen is null &&
        TargetFps is null &&
        string.IsNullOrWhiteSpace(VsyncMode) &&
        string.IsNullOrWhiteSpace(Renderer2D) &&
        string.IsNullOrWhiteSpace(AudioDriver) &&
        AutoFallbackToDummyAudio is null &&
        string.IsNullOrWhiteSpace(MidiMode) &&
        string.IsNullOrWhiteSpace(CustomSoundFontPath);

    public void Normalize()
    {
        if (TargetFps.HasValue)
            TargetFps = DisplayAudioSettings.NormalizeTargetFps(TargetFps.Value);
        if (!string.IsNullOrWhiteSpace(VsyncMode))
            VsyncMode = DisplayAudioSettings.NormalizeVsync(VsyncMode);
        if (!string.IsNullOrWhiteSpace(Renderer2D))
            Renderer2D = DisplayAudioSettings.NormalizeRenderer2D(Renderer2D);
        if (!string.IsNullOrWhiteSpace(AudioDriver))
            AudioDriver = DisplayAudioSettings.NormalizeAudioDriver(AudioDriver);
        if (!string.IsNullOrWhiteSpace(MidiMode))
            MidiMode = DisplayAudioSettings.NormalizeMidiMode(MidiMode);
        CustomSoundFontPath = DisplayAudioSettings.NormalizeSoundFontPath(CustomSoundFontPath);
    }
}

public sealed class ResolvedDisplayAudioConfig
{
    public required string InstanceKey { get; init; }
    public required GameEngine Engine { get; init; }
    public required EngineDisplayAudioCapabilities Capabilities { get; init; }
    public bool HasInstanceOverride { get; init; }

    public bool RequestedFullscreen { get; init; }
    public bool EffectiveFullscreen { get; init; }

    public int RequestedTargetFps { get; init; }
    public int EffectiveTargetFps { get; init; }

    public required string RequestedVsyncMode { get; init; }
    public required string EffectiveVsyncMode { get; init; }

    public required string RequestedRenderer2D { get; init; }
    public required string EffectiveRenderer2D { get; init; }

    public required string RequestedAudioDriver { get; init; }
    public required string EffectiveAudioDriver { get; init; }
    public bool AutoFallbackToDummyAudio { get; init; }

    public required string RequestedMidiMode { get; init; }
    public required string EffectiveMidiMode { get; init; }
    public string? RequestedCustomSoundFontPath { get; init; }
    public string? EffectiveSoundFontPath { get; init; }
    public SoundFontValidationResult? SoundFontValidation { get; init; }

    public required AudioEnvironmentSnapshot AudioEnvironment { get; init; }
    public required IReadOnlyList<string> FallbackReasons { get; init; }

    public bool HasFallbacks => FallbackReasons.Count > 0;
}
