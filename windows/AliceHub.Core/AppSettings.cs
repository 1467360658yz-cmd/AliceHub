using System.Text.Json;
using System.Text.Json.Serialization;

namespace AliceHub.Core;

public sealed class AppSettings
{
    public string Language { get; set; } = "auto";
    public string Theme { get; set; } = "system";
    public string Palette { get; set; } = "default";
    public string CustomPaletteColor { get; set; } = "#3F51B5";
    public string DefaultEncoding { get; set; } = "auto";
    public bool Fullscreen { get; set; }
    public int TargetFps { get; set; } = DisplayAudioSettings.DefaultTargetFps;
    public string VsyncMode { get; set; } = DisplayAudioSettings.VsyncAuto;
    public string Renderer2D { get; set; } = DisplayAudioSettings.RendererAuto;
    public string AudioDriver { get; set; } = DisplayAudioSettings.AudioAuto;
    public bool AutoFallbackToDummyAudio { get; set; } = true;
    public string MidiMode { get; set; } = DisplayAudioSettings.MidiAuto;
    public string? CustomSoundFontPath { get; set; }
    public Dictionary<string, GameDisplayAudioOverride> GameDisplayAudioOverrides { get; set; } =
        new(StringComparer.OrdinalIgnoreCase);
    public bool PreserveLegacyPcSaves { get; set; } = true;
    [JsonInclude]
    public bool OnlineFeaturesEnabled { get; private set; }
    [JsonInclude]
    public bool OnlineInstallAgreementAccepted { get; private set; }
    public bool AutoCheckUpdates { get; set; } = true;
    public int DownloadConcurrency { get; set; } = OnlineInstallQueue.DefaultConcurrency;
    public bool OnboardingCompleted { get; set; }
    public bool OnlineInstallEnabled { get; set; }
    public string? IgnoredUpdateTag { get; set; }

    // F06: Unified library favorites, category, sorting, and default home.
    public List<string> FavoriteTitleKeys { get; set; } = [];
    public string DefaultHomeCategory { get; set; } = "all";
    public string LibrarySortMode { get; set; } = "catalog";

    // F08: Persisted active instance selection per title (TitleKey -> InstanceId).
    private Dictionary<string, string> _selectedInstancesByTitle = new(StringComparer.OrdinalIgnoreCase);

    public Dictionary<string, string> SelectedInstancesByTitle
    {
        get => _selectedInstancesByTitle;
        set => _selectedInstancesByTitle = WithInstanceComparer(value);
    }

    public bool IsFavorite(string? titleKey)
    {
        if (string.IsNullOrWhiteSpace(titleKey))
            return false;
        return FavoriteTitleKeys.Any(k => string.Equals(k, titleKey, StringComparison.OrdinalIgnoreCase));
    }

    public bool ToggleFavorite(string titleKey)
    {
        if (string.IsNullOrWhiteSpace(titleKey))
            return false;
        int idx = FavoriteTitleKeys.FindIndex(k => string.Equals(k, titleKey, StringComparison.OrdinalIgnoreCase));
        if (idx >= 0)
        {
            FavoriteTitleKeys.RemoveAt(idx);
            return false;
        }
        FavoriteTitleKeys.Add(titleKey);
        return true;
    }

    public string? GetSelectedInstanceId(string? titleKey)
    {
        if (string.IsNullOrWhiteSpace(titleKey) || SelectedInstancesByTitle is null)
            return null;
        return SelectedInstancesByTitle.TryGetValue(titleKey, out string? id) ? id : null;
    }

    public void SetSelectedInstanceId(string titleKey, string? instanceId)
    {
        if (string.IsNullOrWhiteSpace(titleKey))
            return;
        SelectedInstancesByTitle ??= new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        if (string.IsNullOrWhiteSpace(instanceId))
            SelectedInstancesByTitle.Remove(titleKey);
        else
            SelectedInstancesByTitle[titleKey] = instanceId;
    }

    private Dictionary<string, string> _perGameFonts = new(StringComparer.OrdinalIgnoreCase);
    private Dictionary<string, string> _perGameEncodings = new(StringComparer.OrdinalIgnoreCase);
    private Dictionary<string, string> _perGameUpscalers = new(StringComparer.OrdinalIgnoreCase);
    private Dictionary<string, int> _perGameFontScales = new(StringComparer.OrdinalIgnoreCase);
    private Dictionary<string, int> _perGameScrollbarScales = new(StringComparer.OrdinalIgnoreCase);
    private Dictionary<string, Dictionary<string, FontAdjustmentConfig>> _perGameFontAdjustments = new(StringComparer.OrdinalIgnoreCase);
    private Dictionary<string, AudioMixerConfig> _perGameAudioMixers = new(StringComparer.OrdinalIgnoreCase);

    public Dictionary<string, string> PerGameFonts
    {
        get => _perGameFonts;
        set => _perGameFonts = WithInstanceComparer(value);
    }

    public Dictionary<string, string> PerGameEncodings
    {
        get => _perGameEncodings;
        set => _perGameEncodings = WithInstanceComparer(value);
    }

    public Dictionary<string, string> PerGameUpscalers
    {
        get => _perGameUpscalers;
        set => _perGameUpscalers = WithInstanceComparer(value);
    }

    public Dictionary<string, int> PerGameFontScales
    {
        get => _perGameFontScales;
        set => _perGameFontScales = WithInstanceComparer(value);
    }

    public Dictionary<string, int> PerGameScrollbarScales
    {
        get => _perGameScrollbarScales;
        set => _perGameScrollbarScales = WithInstanceComparer(value);
    }

    public Dictionary<string, Dictionary<string, FontAdjustmentConfig>> PerGameFontAdjustments
    {
        get => _perGameFontAdjustments;
        set => _perGameFontAdjustments = WithInstanceComparer(value);
    }

    public Dictionary<string, AudioMixerConfig> PerGameAudioMixers
    {
        get => _perGameAudioMixers;
        set => _perGameAudioMixers = WithInstanceComparer(value);
    }

    private static Dictionary<string, T> WithInstanceComparer<T>(Dictionary<string, T>? values)
    {
        var result = new Dictionary<string, T>(StringComparer.OrdinalIgnoreCase);
        if (values is not null)
            foreach (var (key, value) in values)
                result[key] = value;
        return result;
    }

    private static readonly JsonSerializerOptions JsonOptions = new()
    {
        WriteIndented = true,
        PropertyNameCaseInsensitive = true,
    };

    public void Normalize()
    {
        SetOnlineInstallConsent(OnlineFeaturesEnabled && OnlineInstallAgreementAccepted);
        TargetFps = DisplayAudioSettings.NormalizeTargetFps(TargetFps);
        VsyncMode = DisplayAudioSettings.NormalizeVsync(VsyncMode);
        Renderer2D = DisplayAudioSettings.NormalizeRenderer2D(Renderer2D);
        AudioDriver = DisplayAudioSettings.NormalizeAudioDriver(AudioDriver);
        MidiMode = DisplayAudioSettings.NormalizeMidiMode(MidiMode);
        CustomSoundFontPath = DisplayAudioSettings.NormalizeSoundFontPath(CustomSoundFontPath);

        _perGameFonts = MigrateLegacyInstanceMap(_perGameFonts);
        _perGameEncodings = MigrateLegacyInstanceMap(_perGameEncodings);
        _perGameFontScales = MigrateLegacyInstanceMap(_perGameFontScales);
        _perGameScrollbarScales = MigrateLegacyInstanceMap(_perGameScrollbarScales);
        _perGameFontAdjustments = MigrateLegacyInstanceMap(_perGameFontAdjustments);

        if (_perGameAudioMixers is not null && _perGameAudioMixers.Count > 0)
        {
            var cleanedMixers = new Dictionary<string, AudioMixerConfig>(StringComparer.OrdinalIgnoreCase);
            foreach ((string key, AudioMixerConfig? value) in _perGameAudioMixers)
            {
                if (string.IsNullOrWhiteSpace(key) || value is null)
                    continue;
                AudioMixerConfig normalized = value.NormalizedCopy();
                if (normalized.IsDefault)
                    continue;
                string migratedKey = GameInstanceIdentity.NormalizeLegacyInstanceId(key);
                if (string.Equals(key.Trim(), migratedKey, StringComparison.OrdinalIgnoreCase) ||
                    !cleanedMixers.ContainsKey(migratedKey))
                {
                    cleanedMixers[migratedKey] = normalized;
                }
            }
            _perGameAudioMixers = cleanedMixers;
        }
        else
        {
            _perGameAudioMixers = new Dictionary<string, AudioMixerConfig>(StringComparer.OrdinalIgnoreCase);
        }

        if (FavoriteTitleKeys is not null && FavoriteTitleKeys.Count > 0)
        {
            var migratedFavorites = new List<string>(FavoriteTitleKeys.Count);
            foreach (string raw in FavoriteTitleKeys)
            {
                if (string.IsNullOrWhiteSpace(raw))
                    continue;
                string migrated = MigrateLegacyTitleKey(raw);
                if (!migratedFavorites.Any(k => string.Equals(k, migrated, StringComparison.OrdinalIgnoreCase)))
                    migratedFavorites.Add(migrated);
            }
            FavoriteTitleKeys = migratedFavorites;
        }

        if (_selectedInstancesByTitle.Count > 0)
        {
            var migratedSelected = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
            foreach ((string rawTitleKey, string rawInstanceId) in _selectedInstancesByTitle)
            {
                if (string.IsNullOrWhiteSpace(rawTitleKey) || string.IsNullOrWhiteSpace(rawInstanceId))
                    continue;
                string titleKey = MigrateLegacyTitleKey(rawTitleKey);
                string instanceId = GameInstanceIdentity.NormalizeLegacyInstanceId(rawInstanceId);
                if (string.Equals(rawTitleKey.Trim(), titleKey, StringComparison.OrdinalIgnoreCase) ||
                    !migratedSelected.ContainsKey(titleKey))
                {
                    migratedSelected[titleKey] = instanceId;
                }
            }
            _selectedInstancesByTitle = migratedSelected;
        }

        if (GameDisplayAudioOverrides is null)
        {
            GameDisplayAudioOverrides = new Dictionary<string, GameDisplayAudioOverride>(StringComparer.OrdinalIgnoreCase);
            return;
        }

        var cleaned = new Dictionary<string, GameDisplayAudioOverride>(StringComparer.OrdinalIgnoreCase);
        foreach ((string key, GameDisplayAudioOverride? value) in GameDisplayAudioOverrides)
        {
            if (string.IsNullOrWhiteSpace(key) || value is null)
                continue;
            value.Normalize();
            if (value.IsEmpty)
                continue;
            string migratedKey = GameInstanceIdentity.NormalizeLegacyInstanceId(key);
            if (string.Equals(key.Trim(), migratedKey, StringComparison.OrdinalIgnoreCase) ||
                !cleaned.ContainsKey(migratedKey))
            {
                cleaned[migratedKey] = value;
            }
        }
        GameDisplayAudioOverrides = cleaned;
    }

    private static string MigrateLegacyTitleKey(string rawKey)
    {
        string trimmed = rawKey.Trim();
        if (trimmed.StartsWith("custom:", StringComparison.OrdinalIgnoreCase))
            return "custom:" + GameInstanceIdentity.NormalizeLegacyInstanceId(trimmed[7..]);
        return trimmed;
    }

    private static Dictionary<string, T> MigrateLegacyInstanceMap<T>(Dictionary<string, T>? source)
    {
        var result = new Dictionary<string, T>(StringComparer.OrdinalIgnoreCase);
        if (source is null)
            return result;
        foreach ((string key, T value) in source)
        {
            if (string.IsNullOrWhiteSpace(key))
                continue;
            string migratedKey = GameInstanceIdentity.NormalizeLegacyInstanceId(key);
            if (string.Equals(key.Trim(), migratedKey, StringComparison.OrdinalIgnoreCase) ||
                !result.ContainsKey(migratedKey))
            {
                result[migratedKey] = value;
            }
        }
        return result;
    }

    internal void SetOnlineInstallConsent(bool agreed)
    {
        OnlineFeaturesEnabled = agreed;
        OnlineInstallAgreementAccepted = agreed;
    }

    public static AppSettings Load(string dataRoot)
    {
        string path = PortablePaths.GetSettingsPath(dataRoot);
        if (!File.Exists(path))
            return new AppSettings();
        try
        {
            string json = File.ReadAllText(path);
            AppSettings loaded = JsonSerializer.Deserialize<AppSettings>(json, JsonOptions) ?? new AppSettings();
            loaded.Normalize();
            return loaded;
        }
        catch
        {
            return new AppSettings();
        }
    }

    public void Save(string dataRoot)
    {
        Normalize();
        string path = PortablePaths.GetSettingsPath(dataRoot);
        string tmp = path + ".tmp";
        string json = JsonSerializer.Serialize(this, JsonOptions);
        File.WriteAllText(tmp, json);
        File.Move(tmp, path, overwrite: true);
    }
}
