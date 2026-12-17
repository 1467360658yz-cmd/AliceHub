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
    public bool AbxyXboxLayout { get; set; }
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
            .Concat(AbxyXboxLayout ? new[] { 1 } : Array.Empty<int>())
            .Select(value => value.ToString(CultureInfo.InvariantCulture)));
}

public static class InputProfiles
{
    public static InputProfile Load(string dataRoot, GameEntry? game = null)
    {
        if (game is not null)
        {
            InputProfile? direct = Read(ProfilePath(dataRoot, game));
            if (direct is not null)
                return direct;
            if (!game.IsLinked &&
                GameInstanceIdentity.TryGetLegacyExternalInstanceId(InstanceId(dataRoot, game), out string legacyId))
            {
                InputProfile? legacy = Read(ProfilePathForInstanceId(dataRoot, legacyId));
                if (legacy is not null)
                    return legacy;
            }
        }
        return Read(ProfilePath(dataRoot, null)) ?? new InputProfile();
    }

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
        game is null
            ? Path.Combine(dataRoot, "windows-input", "default.json")
            : ProfilePathForInstanceId(dataRoot, InstanceId(dataRoot, game));

    private static string ProfilePathForInstanceId(string dataRoot, string instanceId) =>
        Path.Combine(dataRoot, "windows-input", Digest(instanceId.ToLowerInvariant()) + ".json");

    private static string InstanceId(string dataRoot, GameEntry game) =>
        GameInstanceIdentity.ResolveInstanceId(game, dataRoot);

    private static string Digest(string text) =>
        Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(text))).ToLowerInvariant();
}
