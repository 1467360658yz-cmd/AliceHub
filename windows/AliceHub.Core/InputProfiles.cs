using System.Globalization;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

namespace AliceHub.Core;

public sealed record TouchControl(int Action, int Column, int Row);

public sealed class InputProfile
{
    public const int Columns = 16, Rows = 9, ButtonCount = 16, TouchCount = 8;
    public const int Unbound = 16, Stick = 17, Keyboard = 18;

    public bool TouchEnabled { get; set; }
    public int Deadzone { get; set; } = 18;
    public int Sensitivity { get; set; } = 100;
    public int[] Bindings { get; init; } = Enumerable.Range(0, ButtonCount).ToArray();
    public TouchControl[] Touch { get; init; } =
    [
        new(Stick, 2, 6), new(Keyboard, 7, 8), new(3, 4, 6), new(2, 0, 6),
        new(4, 14, 6), new(5, 13, 7), new(6, 13, 5), new(7, 12, 6)
    ];

    public void MoveTouch(int index, int column, int row)
    {
        if ((uint)index >= TouchCount || (uint)column >= Columns || (uint)row >= Rows)
            throw new ArgumentOutOfRangeException();
        TouchControl selected = Touch[index];
        int occupied = Array.FindIndex(Touch, item => item.Column == column && item.Row == row);
        if (occupied >= 0)
            Touch[occupied] = Touch[occupied] with { Column = selected.Column, Row = selected.Row };
        Touch[index] = selected with { Column = column, Row = row };
    }

    internal bool IsValid() =>
        Deadzone is >= 0 and <= 90 && Sensitivity is >= 25 and <= 300 &&
        Bindings is { Length: ButtonCount } && Bindings.All(action => (uint)action <= Unbound) &&
        Touch is { Length: TouchCount } &&
        Touch.All(item => item is not null && (uint)item.Action <= Keyboard &&
                         (uint)item.Column < Columns && (uint)item.Row < Rows) &&
        Touch.Select(item => (item.Column, item.Row)).Distinct().Count() == TouchCount;

    internal string EnginePayload() =>
        string.Join(' ', new[] { 1, TouchEnabled ? 1 : 0, Deadzone, Sensitivity }.Concat(Bindings)
            .Concat(Touch.SelectMany(item => new[] { item.Action, item.Column, item.Row }))
            .Select(value => value.ToString(CultureInfo.InvariantCulture)));
}

public static class InputProfiles
{
    private static readonly System.Reflection.PropertyInfo? SharedInstanceId = typeof(GameEntry).GetProperty("InstanceId");

    public static InputProfile Load(string dataRoot, GameEntry? game = null) =>
        (game is not null ? Read(ProfilePath(dataRoot, game)) : null) ??
        Read(ProfilePath(dataRoot, null)) ?? new InputProfile();

    public static void Save(string dataRoot, InputProfile profile, GameEntry? game = null)
    {
        if (!profile.IsValid())
            throw new ArgumentException("Invalid controller profile.", nameof(profile));
        string path = ProfilePath(dataRoot, game);
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        string temporary = path + "." + Guid.NewGuid().ToString("N") + ".tmp";
        try
        {
            File.WriteAllText(temporary, JsonSerializer.Serialize(profile));
            File.Move(temporary, path, overwrite: true);
        }
        finally
        {
            if (File.Exists(temporary))
                File.Delete(temporary);
        }
    }

    public static void Reset(string dataRoot, GameEntry? game = null) =>
        ResetFile(ProfilePath(dataRoot, game));

    private static void ResetFile(string path)
    {
        try { File.Delete(path); }
        catch (DirectoryNotFoundException) { }
    }

    private static InputProfile? Read(string path)
    {
        try
        {
            InputProfile? profile = JsonSerializer.Deserialize<InputProfile>(File.ReadAllText(path));
            return profile?.IsValid() == true ? profile : null;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException)
        {
            return null;
        }
    }

    private static string ProfilePath(string dataRoot, GameEntry? game) =>
        Path.Combine(dataRoot, "windows-input",
            game is null ? "default.json" : Digest(InstanceId(dataRoot, game)) + ".json");

    private static string InstanceId(string dataRoot, GameEntry game)
    {
        if (SharedInstanceId?.GetValue(game) is string { Length: > 0 } shared)
            return shared;

        string path = Path.TrimEndingDirectorySeparator(Path.GetFullPath(game.FolderPath));
        string relative = Path.GetRelativePath(dataRoot, path).Replace('\\', '/');
        if (!game.IsLinked && !Path.IsPathRooted(relative) && relative is not "." and not ".." &&
            !relative.StartsWith("../", StringComparison.Ordinal))
            return relative.ToLowerInvariant();

        string target = path;
        if (game.IsLinked)
        {
            try { target = new DirectoryInfo(path).ResolveLinkTarget(returnFinalTarget: true)?.FullName ?? path; }
            catch (IOException) { }
            catch (UnauthorizedAccessException) { }
        }
        return $"linked/{Path.GetFileName(path).ToLowerInvariant()}__{Digest(target.ToLowerInvariant())[..12]}";
    }

    private static string Digest(string text) =>
        Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(text))).ToLowerInvariant();
}
