using System.Drawing;
using AliceHub.Core;

internal static class RuntimeControlChecks
{
    internal static void Run(string root, Action<bool, string> check)
    {
        string path = Path.Combine(root, "control-prefs.json");
        check(!RuntimeControlPreferences.LoadFromPath(path).FloatingControlsEnabled,
            "A new instance leaves the runtime window closed");
        File.WriteAllText(path, """{"gameSpeedPercent":150}""");
        var prefs = RuntimeControlPreferences.LoadFromPath(path);
        check(!prefs.FloatingControlsEnabled && prefs.GameSpeedPercent == 150,
            "Older preferences without an auto-open setting keep their speed and default to closed");
        prefs.FloatingControlsEnabled = true;
        prefs.SaveToPath(path);
        check(RuntimeControlPreferences.LoadFromPath(path).FloatingControlsEnabled,
            "An existing auto-open selection is preserved");
        File.WriteAllText(path, "{");
        check(!RuntimeControlPreferences.LoadFromPath(path).FloatingControlsEnabled,
            "Corrupt preferences do not cause a window to open");

        var desktop = new Rectangle(0, 0, 1920, 1032);
        check(RuntimeControlLayout.Fit(desktop, 120, 88, 96, compact: false) == new Rectangle(120, 88, 480, 720),
            "The expanded window keeps an in-bounds saved position at 100%");
        check(RuntimeControlLayout.Fit(desktop, 1768, 55, 144, compact: false) == new Rectangle(1200, 0, 720, 1032),
            "At 150% a previously clipped window fits above the taskbar");
        var leftDisplay = new Rectangle(-1920, 40, 1920, 1040);
        check(RuntimeControlLayout.Fit(leftDisplay, -810, 900, 192, compact: true) == new Rectangle(-810, 808, 800, 272),
            "Compact mode scales and keeps signed secondary-display coordinates");
        check(RuntimeControlLayout.Fit(leftDisplay, -810, 808, 192, compact: false) == new Rectangle(-960, 40, 960, 1040),
            "Expanding near the bottom edge stays on the same display");
    }
}
