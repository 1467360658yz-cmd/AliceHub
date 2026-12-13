using System.Diagnostics;

namespace AliceHub.Core;

public static class EngineLauncher
{
    public static ProcessStartInfo BuildLaunchInfo(
        GameEntry game,
        AppSettings settings,
        string dataRoot,
        string? baseDir = null)
    {
        string? engineExe = PortablePaths.FindEngineExecutable(game.Engine, baseDir);
        if (string.IsNullOrWhiteSpace(engineExe))
            throw new FileNotFoundException($"Engine executable for {game.EngineDisplayName} was not found next to AliceHub.exe or in engines\\.");

        if (!GameLibrary.ValidateEngineTarget(game.Engine, game.FolderPath, out string target))
            throw new InvalidOperationException($"No valid {game.EngineDisplayName} game data found in {game.FolderPath}.");

        string effectiveGameDir = GameLibrary.ResolveEffectiveGameDirectory(game.FolderPath);
        if (game.Engine == GameEngine.System4 && GameLibrary.ReadPersistedSystem4LaunchEntry(effectiveGameDir) is null)
            target = new OverlayManager(game).GetModLaunchTarget() ?? target;
        string saveDir = Path.GetFullPath(
            !string.IsNullOrWhiteSpace(game.SaveDirectory)
                ? game.SaveDirectory
                : GameLibrary.ResolveSaveDirectory(game.FolderPath, game.Engine, dataRoot));
        if (game.IsLinked && settings.PreserveLegacyPcSaves)
            LinkedFolders.InitializeSaves(dataRoot, game.FolderPath, game.FolderPath, game.Engine);
        Directory.CreateDirectory(saveDir);

        if (game.Engine == GameEngine.System35 && settings.PreserveLegacyPcSaves)
            GameLibrary.MigrateLegacyXSystem35Saves(effectiveGameDir, saveDir);

        string? assetDir = PortablePaths.FindSharedAssetDirectory(baseDir);
        string xs4Home = Path.Combine(dataRoot, "xsystem4");
        Directory.CreateDirectory(xs4Home);
        string xs4ModCfg = Path.Combine(xs4Home, "modifier_config.json");

        string? xs4Gothic = PortablePaths.FindSharedAsset(Path.Combine("fonts", "VL-Gothic-Regular.ttf"), null, baseDir);
        string? xs4Mincho = PortablePaths.FindSharedAsset(Path.Combine("fonts", "HanaMinA.ttf"), Path.Combine("fonts", "HanaMinA.ttf.gz"), baseDir);
        string? xs4Fallback = xs4Mincho;

        string? xs35Soundfont = PortablePaths.FindSharedAsset(Path.Combine("soundfonts", "TimGM6mb.sf2"), null, baseDir);
        string? xs35Gothic = PortablePaths.FindSharedAsset(Path.Combine("fonts", "MTLc3m.ttf"), Path.Combine("fonts", "VL-Gothic-Regular.ttf"), baseDir);
        string? xs35Mincho = PortablePaths.FindSharedAsset(Path.Combine("fonts", "mincho.ttf"), Path.Combine("fonts", "HanaMinA.ttf"), baseDir);
        string? xs35Fallback = PortablePaths.FindSharedAsset(Path.Combine("fonts", "HanaMinA.ttf"), Path.Combine("fonts", "HanaMinA.ttf.gz"), baseDir);

        var psi = new ProcessStartInfo
        {
            FileName = engineExe,
            WorkingDirectory = effectiveGameDir,
            UseShellExecute = false,
        };

        // Shared environment matching cmake/switch/hub/platform_win32.c
        psi.Environment["ALICEHUB_ROOT"] = Path.GetFullPath(dataRoot);
        psi.Environment["ALICEHUB_GAME_DIR"] = Path.GetFullPath(game.FolderPath);
        if (!string.IsNullOrWhiteSpace(assetDir))
        {
            psi.Environment["ALICEHUB_ASSET_DIR"] = assetDir;
            psi.Environment["XSYS4_DATA_DIR"] = assetDir;
            psi.Environment["ALICEHUB_SYSTEM3_DATA_DIR"] = assetDir;
        }
        psi.Environment["XSYSTEM4_HOME"] = xs4Home;
        psi.Environment["XSYS4_MOD_CONFIG_FILE"] = xs4ModCfg;
        if (!string.IsNullOrWhiteSpace(xs4Gothic))
            psi.Environment["XSYSTEM4_FONT_GOTHIC"] = xs4Gothic;
        if (!string.IsNullOrWhiteSpace(xs4Mincho))
            psi.Environment["XSYSTEM4_FONT_MINCHO"] = xs4Mincho;
        if (!string.IsNullOrWhiteSpace(xs4Fallback))
            psi.Environment["XSYSTEM4_FONT_FALLBACK"] = xs4Fallback;

        if (!string.IsNullOrWhiteSpace(xs35Soundfont))
            psi.Environment["XSYSTEM35_SOUNDFONT"] = xs35Soundfont;
        if (!string.IsNullOrWhiteSpace(xs35Gothic))
            psi.Environment["XSYSTEM35_FONT_GOTHIC"] = xs35Gothic;
        if (!string.IsNullOrWhiteSpace(xs35Mincho))
            psi.Environment["XSYSTEM35_FONT_MINCHO"] = xs35Mincho;
        if (!string.IsNullOrWhiteSpace(xs35Fallback))
            psi.Environment["XSYSTEM35_FONT_FALLBACK"] = xs35Fallback;

        string? normalizedEncoding = NormalizeEncodingCli(settings.DefaultEncoding);

        switch (game.Engine)
        {
            case GameEngine.System4:
                psi.ArgumentList.Add("--save-folder");
                psi.ArgumentList.Add(saveDir);
                psi.ArgumentList.Add("--save-format=rsm");
                psi.ArgumentList.Add("--joypad");
                if (!string.IsNullOrWhiteSpace(xs4Gothic))
                {
                    psi.ArgumentList.Add("--font-gothic");
                    psi.ArgumentList.Add(xs4Gothic);
                }
                if (!string.IsNullOrWhiteSpace(xs4Mincho))
                {
                    psi.ArgumentList.Add("--font-mincho");
                    psi.ArgumentList.Add(xs4Mincho);
                }
                if (!string.IsNullOrWhiteSpace(normalizedEncoding))
                {
                    psi.ArgumentList.Add("--encoding");
                    psi.ArgumentList.Add(normalizedEncoding);
                }
                psi.ArgumentList.Add(target);
                break;

            case GameEngine.System35:
                psi.ArgumentList.Add("-gamedir");
                psi.ArgumentList.Add(target);
                psi.ArgumentList.Add("-savedir");
                psi.ArgumentList.Add(saveDir);
                string? grFile = GameLibrary.FindXSystem35Descriptor(target);
                if (!string.IsNullOrWhiteSpace(grFile))
                {
                    psi.ArgumentList.Add("-gamefile");
                    psi.ArgumentList.Add(grFile);
                }
                if (!string.IsNullOrWhiteSpace(xs35Gothic))
                {
                    psi.ArgumentList.Add("-ttfont_gothic");
                    psi.ArgumentList.Add(xs35Gothic);
                }
                if (!string.IsNullOrWhiteSpace(xs35Mincho))
                {
                    psi.ArgumentList.Add("-ttfont_mincho");
                    psi.ArgumentList.Add(xs35Mincho);
                }
                if (!string.IsNullOrWhiteSpace(normalizedEncoding))
                {
                    psi.ArgumentList.Add("-encoding");
                    psi.ArgumentList.Add(normalizedEncoding);
                }
                if (!string.IsNullOrWhiteSpace(xs35Soundfont))
                    psi.ArgumentList.Add("-Me");
                if (settings.Fullscreen)
                    psi.ArgumentList.Add("-fullscreen");
                break;

            case GameEngine.System3:
                psi.ArgumentList.Add("-gamedir");
                psi.ArgumentList.Add(target);
                psi.ArgumentList.Add("-savedir");
                string literalSave = saveDir.TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar) + "/";
                psi.ArgumentList.Add(literalSave);
                break;
        }

        return psi;
    }

    public static Process LaunchGame(GameEntry game, AppSettings settings, string? dataRoot = null, string? baseDir = null)
    {
        string resolvedDataRoot = string.IsNullOrWhiteSpace(dataRoot) ? PortablePaths.ResolveDataRoot() : dataRoot;
        ProcessStartInfo psi = BuildLaunchInfo(game, settings, resolvedDataRoot, baseDir);
        return Process.Start(psi) ?? throw new InvalidOperationException($"Failed to start {Path.GetFileName(psi.FileName)}.");
    }

    public static string? NormalizeEncodingCli(string? encoding)
    {
        if (string.IsNullOrWhiteSpace(encoding))
            return null;
        string trimmed = encoding.Trim().ToLowerInvariant();
        return trimmed switch
        {
            "sjis" or "shift_jis" or "shift-jis" or "cp932" => "sjis",
            "gbk" or "gb2312" or "gb18030" or "cp936" => "gbk",
            "utf8" or "utf-8" => "utf8",
            _ => null,
        };
    }

    public static void OpenInExplorer(string path)
    {
        if (!Directory.Exists(path) && !File.Exists(path))
            return;
        Process.Start(new ProcessStartInfo
        {
            FileName = "explorer.exe",
            Arguments = $"\"{path}\"",
            UseShellExecute = true,
        });
    }

    public static void OpenUrl(string url)
    {
        Process.Start(new ProcessStartInfo
        {
            FileName = url,
            UseShellExecute = true,
        });
    }
}
