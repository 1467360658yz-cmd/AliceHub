using AliceHub.Core;

internal static class GameFontLaunchChecks
{
    internal static void Run(string root, Action<bool, string> check)
    {
        string data = Path.Combine(root, "font-launch");
        string fonts = Directory.CreateDirectory(Path.Combine(data, "share", "alicehub", "fonts")).FullName;
        foreach (string file in new[] { "VL-Gothic-Regular.ttf", "HanaMinA.ttf", "MTLc3m.ttf", "mincho.ttf" })
            File.WriteAllBytes(Path.Combine(fonts, file), []);
        string fallback = Path.Combine(fonts, "HanaMinA.ttf");
        string custom = Path.Combine(PortablePaths.GetFontsDirectory(data), "custom.ttf");
        File.WriteAllText(custom, "fixture");

        foreach (var engine in new[] { GameEngine.System4, GameEngine.System35 })
        {
            bool system4 = engine == GameEngine.System4;
            string id = engine.ToString();
            string folder = Directory.CreateDirectory(Path.Combine(data, "games", id)).FullName;
            File.WriteAllText(Path.Combine(folder, system4 ? "game.ain" : "gameSA.ALD"), "fixture");
            File.WriteAllBytes(Path.Combine(data, system4 ? "xsystem4.exe" : "xsystem35.exe"), []);
            var game = new GameEntry { Engine = engine, Id = id, Title = id, FolderPath = folder };
            var settings = new AppSettings();
            string gothic = system4 ? "--font-gothic" : "-ttfont_gothic";
            string mincho = system4 ? "--font-mincho" : "-ttfont_mincho";
            string prefix = system4 ? "XSYSTEM4_FONT_" : "XSYSTEM35_FONT_";

            var launch = EngineLauncher.BuildLaunchInfo(game, settings, data, data);
            check(!launch.ArgumentList.Contains(gothic) && !launch.ArgumentList.Contains(mincho) &&
                  launch.Environment[prefix + "FALLBACK"] == fallback,
                $"{engine} auto detection can select a common Chinese face without a forced font");
            if (system4)
            {
                string? face = launch.Environment["XSYSTEM4_FONT_GOTHIC_SC"];
                check(File.Exists(face) && face == launch.Environment["XSYSTEM4_FONT_MINCHO_SC"] &&
                      face != launch.Environment["XSYSTEM4_FONT_GOTHIC"],
                    "System 4 supplies a single Chinese default distinct from Japanese Gothic");
            }

            settings.PerGameFonts[GamePreferenceKey.Get(game, data)] = Path.GetFileName(custom);
            var selected = EngineLauncher.BuildLaunchInfo(game, settings, data, data);
            check(selected.ArgumentList.Contains(gothic) && selected.ArgumentList.Contains(mincho) &&
                  selected.ArgumentList.Count(arg => arg == custom) == 2 &&
                  selected.Environment[prefix + "FALLBACK"] == fallback,
                $"{engine} still prioritizes an explicitly selected font and keeps a glyph fallback");
        }
    }
}
