namespace AliceHub.Core;

public enum GameEngine
{
    Unknown = 0,
    System4 = 1,
    System35 = 2,
    System3 = 3,
}

public enum GameSourceKind
{
    Local = 0,
    Linked = 1,
    Online = 2,
    Cloned = 3,
}

public sealed class GameEntry
{
    private string? _instanceId;
    private string? _saveIdentityKey;

    public required string Id { get; init; }
    public required string Title { get; init; }
    public required string FolderPath { get; init; }
    public required GameEngine Engine { get; init; }
    public string? CoverPath { get; init; }
    public string? ExtractedIconPath { get; init; }
    public string? SaveDirectory { get; init; }
    public bool IsLinked { get; init; }
    public DateTime LastModifiedUtc { get; init; }
    public OnlineInstallMetadata? OnlineInstall { get; init; }

    internal bool HasExplicitInstanceId => !string.IsNullOrWhiteSpace(_instanceId);
    internal bool HasExplicitSaveIdentityKey => !string.IsNullOrWhiteSpace(_saveIdentityKey);

    /// <summary>
    /// Stable per-instance identity key shared across library, saves, engine settings, and running-state tracking.
    /// </summary>
    public string InstanceId
    {
        get => _instanceId ?? GameInstanceIdentity.ComputeInstanceId(FolderPath, null, IsLinked);
        init => _instanceId = value;
    }

    /// <summary>
    /// Matched built-in catalog ID (e.g. "rance10") or null for custom/unknown games.
    /// </summary>
    public string? CatalogGameId { get; init; }

    /// <summary>
    /// Grouping key for a title across multiple instances and favorites.
    /// </summary>
    public string TitleKey => !string.IsNullOrWhiteSpace(CatalogGameId)
        ? CatalogGameId
        : $"custom:{InstanceId}";

    public string GetDisplayTitle(string lang) => GameCatalogMetadata.GetDisplayTitle(this, lang);

    public GameSourceKind SourceKind { get; init; }

    /// <summary>
    /// Stable per-instance save/backup isolation key.
    /// </summary>
    public string SaveIdentityKey
    {
        get => _saveIdentityKey ??= GameInstanceIdentity.ComputeSaveIdentityKey(FolderPath, null, Engine, IsLinked);
        init => _saveIdentityKey = value;
    }

    /// <summary>
    /// Active persisted System 4 launch entry file name (e.g. "AliceStart.CHS", "Rance10.ain"), if explicitly selected.
    /// </summary>
    public string? SelectedBootEntry { get; init; }

    public bool HasInstalledMod { get; init; }
    public string? ModSummary { get; init; }

    public string EngineDisplayName => Engine switch
    {
        GameEngine.System4 => "System 4",
        GameEngine.System35 => "System 3.5",
        GameEngine.System3 => "System 1–3",
        _ => "Unknown",
    };

    public string BadgeText => GetBadgeText("en");
    public string GetBadgeText(string lang) =>
        IsLinked ? $"{EngineDisplayName} · {Strings.T(lang, "已链接", "Linked", "リンク済み")}" : EngineDisplayName;
}
