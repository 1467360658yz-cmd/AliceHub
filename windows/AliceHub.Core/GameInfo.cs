namespace AliceHub.Core;

public enum GameEngine
{
    Unknown = 0,
    System4 = 1,
    System35 = 2,
    System3 = 3,
}

public sealed class GameEntry
{
    public required string Id { get; init; }
    public required string Title { get; init; }
    public required string FolderPath { get; init; }
    public required GameEngine Engine { get; init; }
    public string? CoverPath { get; init; }
    public string? SaveDirectory { get; init; }
    public bool IsLinked { get; init; }
    public DateTime LastModifiedUtc { get; init; }

    public string EngineDisplayName => Engine switch
    {
        GameEngine.System4 => "System 4",
        GameEngine.System35 => "System 3.5",
        GameEngine.System3 => "System 3",
        _ => "Unknown",
    };

    public string BadgeText => GetBadgeText("en");
    public string GetBadgeText(string lang) =>
        IsLinked ? $"{EngineDisplayName} · {Strings.T(lang, "已链接", "Linked", "リンク済み")}" : EngineDisplayName;
}
