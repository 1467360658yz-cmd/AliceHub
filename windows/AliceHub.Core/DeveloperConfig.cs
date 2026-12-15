using System.Text;
using System.Text.Json;

namespace AliceHub.Core;

public sealed class DeveloperConfig
{
    public const int DefaultTargetFps = 60;
    public static IReadOnlyList<int> TargetFpsOptions { get; } = Array.AsReadOnly(new[] { 30, 60, 90, 120, 144 });
    public static IReadOnlyList<string> VsyncOptions { get; } = Array.AsReadOnly(new[] { "auto", "on", "off" });
    public static IReadOnlyList<string> AudioDriverOptions { get; } = Array.AsReadOnly(new[] { "auto", "wasapi", "directsound", "winmm", "dummy" });
    public static IReadOnlyList<string> Sys35RendererOptions { get; } = Array.AsReadOnly(new[] { "auto", "direct3d", "direct3d11", "opengl", "software" });
    public static IReadOnlyList<string> Sys4SaveFormatOptions { get; } = Array.AsReadOnly(new[] { "rsm", "json" });

    public bool FullLogEnabled { get; set; }
    public bool SdlVerboseLog { get; set; }
    public bool GlesDebugEnabled { get; set; }
    public bool ResumeTraceEnabled { get; set; }
    public bool Xsystem4EchoMessages { get; set; }
    public int EngineLogLevel { get; set; }
    public bool ShowPerfHud { get; set; }
    public int TargetFps { get; set; } = DefaultTargetFps;
    public bool ForceRgbaFbo { get; set; }
    public bool GlesShaderCacheEnabled { get; set; } = true;
    public string VsyncOverride { get; set; } = "auto";
    public string AudioDriverOverride { get; set; } = "auto";
    public string Sys35RendererOverride { get; set; } = "auto";
    public string Sys4SaveFormatOverride { get; set; } = "rsm";
    public string ExtraEngineArgs { get; set; } = "";

    private static readonly JsonSerializerOptions JsonOptions = new()
    {
        WriteIndented = true,
        PropertyNameCaseInsensitive = true,
    };

    public int EffectiveEngineLogLevel() => FullLogEnabled && EngineLogLevel <= 0 ? 4 : Math.Clamp(EngineLogLevel, 0, 5);

    public int EffectiveXsystem35DebugLevel() => Math.Clamp(EngineLogLevel, 0, 5) switch
    {
        0 => FullLogEnabled ? 4 : 0,
        1 => 0,
        2 => 1,
        3 => 2,
        4 => 4,
        _ => 5,
    };

    public bool HasAnyNonDefaultOption() => ActiveOverrideTags().Count > 0;

    public IReadOnlyList<string> ActiveOverrideTags()
    {
        List<string> tags = [];
        if (FullLogEnabled) tags.Add("FULL_LOG");
        if (SdlVerboseLog) tags.Add("SDL_VERBOSE");
        if (GlesDebugEnabled) tags.Add("GLES_DEBUG");
        if (ResumeTraceEnabled) tags.Add("RESUME_TRACE");
        if (Xsystem4EchoMessages) tags.Add("SYS4_ECHO");
        if (EngineLogLevel > 0) tags.Add($"LOG_LV={Math.Min(5, EngineLogLevel)}");
        if (ShowPerfHud) tags.Add("PERF_HUD");
        if (ForceRgbaFbo) tags.Add("FORCE_RGBA_FBO");
        if (!GlesShaderCacheEnabled) tags.Add("NO_SHADER_CACHE");
        if (VsyncOverride != "auto") tags.Add($"VSYNC={VsyncOverride}");
        if (AudioDriverOverride != "auto") tags.Add($"AUDIO={AudioDriverOverride}");
        if (Sys35RendererOverride != "auto") tags.Add($"2D_RENDERER={Sys35RendererOverride}");
        if (Sys4SaveFormatOverride != "rsm") tags.Add($"SAVE_FMT={Sys4SaveFormatOverride}");
        if (!string.IsNullOrWhiteSpace(ExtraEngineArgs)) tags.Add("EXTRA_ARGS");
        return tags;
    }

    public static IReadOnlyList<string> ParseExtraArgs(string? raw)
    {
        List<string> args = [];
        if (string.IsNullOrWhiteSpace(raw))
            return args;

        StringBuilder token = new();
        char quote = '\0';
        bool started = false;
        for (int i = 0; i < raw.Length; i++)
        {
            char ch = raw[i];
            if (ch == '\\' && quote != '\'' && i + 1 < raw.Length &&
                (raw[i + 1] == '\\' || raw[i + 1] == '"' ||
                 (quote == '\0' && (raw[i + 1] == '\'' || char.IsWhiteSpace(raw[i + 1])))))
            {
                token.Append(raw[++i]);
            }
            else if (quote != '\0')
            {
                if (ch == quote)
                    quote = '\0';
                else
                    token.Append(ch);
            }
            else if (ch is '\'' or '"')
            {
                quote = ch;
            }
            else if (char.IsWhiteSpace(ch))
            {
                if (started)
                    args.Add(token.ToString());
                token.Clear();
                started = false;
                continue;
            }
            else
            {
                token.Append(ch);
            }
            started = true;
        }
        if (started)
            args.Add(token.ToString());
        return args;
    }

    public static DeveloperConfig Load(string dataRoot)
    {
        try
        {
            var config = JsonSerializer.Deserialize<DeveloperConfig>(
                File.ReadAllText(PortablePaths.GetDeveloperSettingsPath(dataRoot)), JsonOptions) ?? new();
            config.Normalize();
            return config;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException)
        {
            return new();
        }
    }

    public void Save(string dataRoot)
    {
        Normalize();
        Directory.CreateDirectory(dataRoot);
        string path = PortablePaths.GetDeveloperSettingsPath(dataRoot);
        string temporary = path + $".{Guid.NewGuid():N}.tmp";
        try
        {
            File.WriteAllText(temporary, JsonSerializer.Serialize(this, JsonOptions));
            File.Move(temporary, path, overwrite: true);
        }
        finally
        {
            File.Delete(temporary);
        }
    }

    public static DeveloperConfig Reset(string dataRoot)
    {
        DeveloperConfig config = new() { TargetFps = Load(dataRoot).TargetFps };
        config.Save(dataRoot);
        return config;
    }

    public static ShaderCacheStats GetShaderCacheStats(string dataRoot)
    {
        string dir = PortablePaths.GetShaderCacheDirectory(dataRoot);
        if (!Directory.Exists(dir))
            return new(dir, 0, 0);
        int count = 0;
        long bytes = 0;
        try
        {
            foreach (string file in Directory.EnumerateFiles(dir, "*.bin"))
            {
                try
                {
                    bytes += new FileInfo(file).Length;
                    count++;
                }
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
                {
                }
            }
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
        }
        return new(dir, count, bytes);
    }

    public static int ClearShaderCache(string dataRoot)
    {
        string dir = PortablePaths.GetShaderCacheDirectory(dataRoot);
        if (!Directory.Exists(dir))
            return 0;
        int removed = 0;
        try
        {
            foreach (string file in Directory.GetFiles(dir))
            {
                string name = Path.GetFileName(file);
                bool isBinary = name.EndsWith(".bin", StringComparison.OrdinalIgnoreCase);
                if (!isBinary && !string.Equals(name, "driver.sig", StringComparison.OrdinalIgnoreCase) &&
                    !name.Contains(".tmp.", StringComparison.OrdinalIgnoreCase))
                    continue;
                try
                {
                    File.Delete(file);
                    if (isBinary)
                        removed++;
                }
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
                {
                }
            }
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
        }
        return removed;
    }

    private void Normalize()
    {
        EngineLogLevel = Math.Clamp(EngineLogLevel, 0, 5);
        if (!TargetFpsOptions.Contains(TargetFps))
            TargetFps = DefaultTargetFps;
        VsyncOverride = VsyncOverride?.Trim().ToLowerInvariant() switch
        {
            "1" or "true" or "on" => "on",
            "0" or "false" or "off" => "off",
            _ => "auto",
        };
        AudioDriverOverride = NormalizeOption(AudioDriverOverride, AudioDriverOptions);
        Sys35RendererOverride = NormalizeOption(Sys35RendererOverride, Sys35RendererOptions);
        Sys4SaveFormatOverride = NormalizeOption(Sys4SaveFormatOverride, Sys4SaveFormatOptions);
        ExtraEngineArgs = ExtraEngineArgs?.Trim() ?? "";
    }

    private static string NormalizeOption(string? value, IReadOnlyList<string> options) =>
        options.FirstOrDefault(option => string.Equals(option, value?.Trim(), StringComparison.OrdinalIgnoreCase)) ?? options[0];
}

public readonly record struct ShaderCacheStats(string DirectoryPath, int FileCount, long TotalBytes);
