using System.Diagnostics;

namespace AliceHub.Core;

public static class EngineLauncher
{
    public static Process LaunchGame(GameEntry game, AppSettings settings, string? baseDir = null)
    {
        string? engineExe = PortablePaths.FindEngineExecutable(game.Engine, baseDir);
        if (string.IsNullOrWhiteSpace(engineExe))
            throw new FileNotFoundException($"Engine executable for {game.EngineDisplayName} was not found next to AliceHub.exe or in engines\\.");

        var psi = new ProcessStartInfo
        {
            FileName = engineExe,
            WorkingDirectory = game.FolderPath,
            UseShellExecute = false,
        };

        switch (game.Engine)
        {
            case GameEngine.System4:
                if (settings.Fullscreen)
                    psi.ArgumentList.Add("--fullscreen");
                if (settings.DefaultEncoding.Equals("gbk", StringComparison.OrdinalIgnoreCase))
                {
                    psi.ArgumentList.Add("--text-encoding");
                    psi.ArgumentList.Add("gbk");
                }
                else if (settings.DefaultEncoding.Equals("sjis", StringComparison.OrdinalIgnoreCase))
                {
                    psi.ArgumentList.Add("--text-encoding");
                    psi.ArgumentList.Add("sjis");
                }
                psi.ArgumentList.Add(game.FolderPath);
                break;

            case GameEngine.System35:
                if (settings.Fullscreen)
                    psi.ArgumentList.Add("-fullscreen");
                psi.ArgumentList.Add(game.FolderPath);
                break;

            case GameEngine.System3:
                psi.ArgumentList.Add(game.FolderPath);
                break;
        }

        // Preserve existing Windows PC saves by passing the resolved save directory if needed.
        if (settings.PreserveLegacyPcSaves && !string.IsNullOrWhiteSpace(game.SaveDirectory))
            psi.Environment["ALICEHUB_SAVE_DIR"] = game.SaveDirectory;

        return Process.Start(psi) ?? throw new InvalidOperationException($"Failed to start {Path.GetFileName(engineExe)}.");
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
