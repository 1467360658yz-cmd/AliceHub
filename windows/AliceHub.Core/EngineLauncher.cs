using System.Diagnostics;
using System.Globalization;

namespace AliceHub.Core;

public static class EngineLauncher
{
    public static ProcessStartInfo BuildLaunchInfo(
        GameEntry game,
        AppSettings settings,
        string dataRoot,
        string? baseDir = null,
        string? ipcDirectory = null,
        string? instanceId = null,
        RuntimeControlPreferences? preferences = null) =>
        BuildLaunchInfo(game, settings, dataRoot, baseDir, DeveloperConfig.Load(dataRoot), ipcDirectory, instanceId, preferences);

    public static ProcessStartInfo BuildLaunchInfo(
        GameEntry game,
        AppSettings settings,
        string dataRoot,
        string? baseDir,
        DeveloperConfig? devConfig,
        string? ipcDirectory = null,
        string? instanceId = null,
        RuntimeControlPreferences? preferences = null)
    {
        string? engineExe = PortablePaths.FindEngineExecutable(game.Engine, baseDir);
        if (string.IsNullOrWhiteSpace(engineExe))
            throw new FileNotFoundException($"Engine executable for {game.EngineDisplayName} was not found next to AliceHub.exe or in engines\\.");

        if (!GameLibrary.ValidateEngineTarget(game.Engine, game.FolderPath, out string target))
            throw new InvalidOperationException($"No valid {game.EngineDisplayName} game data found in {game.FolderPath}.");

        string effectiveGameDir = GameLibrary.ResolveEffectiveGameDirectory(game.FolderPath);
        if (game.Engine == GameEngine.System4 && GameLibrary.ReadPersistedSystem4LaunchEntry(effectiveGameDir) is null)
            target = new OverlayManager(game).GetModLaunchTarget() ?? target;
        if (game.IsLinked && settings.PreserveLegacyPcSaves)
            LinkedFolders.InitializeSaves(dataRoot, game.FolderPath, game.FolderPath, game.Engine);
        string saveDir = SaveManagementService.ResolveSelectedDirectory(dataRoot, game);
        SaveManager.CheckLinks(saveDir);
        Directory.CreateDirectory(saveDir);

        if (game.Engine == GameEngine.System35 && settings.PreserveLegacyPcSaves &&
            SaveManager.SamePath(saveDir, SaveManagementService.DefaultDirectory(dataRoot, game)))
            GameLibrary.MigrateLegacyXSystem35Saves(effectiveGameDir, saveDir);

        string resolvedInstanceId = !string.IsNullOrWhiteSpace(instanceId)
            ? instanceId
            : RuntimeInstanceIdentity.ComputeInstanceId(game, dataRoot);
        RuntimeControlPreferences resolvedPrefs = preferences ?? RuntimeControlPreferences.Load(dataRoot, resolvedInstanceId);

        string? assetDir = PortablePaths.FindSharedAssetDirectory(baseDir);
        string xs4Home = Path.Combine(dataRoot, "xsystem4");
        Directory.CreateDirectory(xs4Home);
        string xs4ModCfg = RuntimeInstanceIdentity.GetInstanceModifierConfigPath(dataRoot, resolvedInstanceId);
        string? xs4ModDir = Path.GetDirectoryName(xs4ModCfg);
        if (!string.IsNullOrEmpty(xs4ModDir))
            Directory.CreateDirectory(xs4ModDir);

        string? xs4Gothic = PortablePaths.FindSharedAsset(Path.Combine("fonts", "VL-Gothic-Regular.ttf"), null, baseDir);
        string? xs4Mincho = PortablePaths.FindSharedAsset(Path.Combine("fonts", "HanaMinA.ttf"), Path.Combine("fonts", "HanaMinA.ttf.gz"), baseDir);
        string? xs4Fallback = xs4Mincho;

        string? xs35Soundfont = PortablePaths.FindSharedAsset(Path.Combine("soundfonts", "TimGM6mb.sf2"), null, baseDir);
        string? xs35Gothic = PortablePaths.FindSharedAsset(Path.Combine("fonts", "MTLc3m.ttf"), Path.Combine("fonts", "VL-Gothic-Regular.ttf"), baseDir);
        string? xs35Mincho = PortablePaths.FindSharedAsset(Path.Combine("fonts", "mincho.ttf"), Path.Combine("fonts", "HanaMinA.ttf"), baseDir);
        string? xs35Fallback = PortablePaths.FindSharedAsset(Path.Combine("fonts", "HanaMinA.ttf"), Path.Combine("fonts", "HanaMinA.ttf.gz"), baseDir);

        string? customFont = GameFontSettings.ResolveFontPath(settings, game, dataRoot);
        if (customFont is not null)
        {
            if (game.Engine == GameEngine.System4)
                xs4Gothic = xs4Mincho = customFont;
            else if (game.Engine == GameEngine.System35)
                xs35Gothic = xs35Mincho = customFont;
        }

        var psi = new ProcessStartInfo
        {
            FileName = engineExe,
            WorkingDirectory = effectiveGameDir,
            UseShellExecute = false,
        };

        // Shared environment matching cmake/switch/hub/platform_win32.c
        psi.Environment["ALICEHUB_ROOT"] = Path.GetFullPath(dataRoot);
        psi.Environment["ALICEHUB_GAME_DIR"] = Path.GetFullPath(game.FolderPath);
        psi.Environment["ALICEHUB_WINDOWS_INPUT"] = InputProfiles.Load(dataRoot, game).EnginePayload();
        psi.Environment["ALICEHUB_INSTANCE_ID"] = resolvedInstanceId;
        if (!string.IsNullOrWhiteSpace(ipcDirectory))
            psi.Environment["ALICEHUB_RUNTIME_IPC_DIR"] = Path.GetFullPath(ipcDirectory);
        psi.Environment["ALICEHUB_GAME_SPEED"] = RuntimeControlPreferences.ClampSpeed(resolvedPrefs.GameSpeedPercent).ToString();
        psi.Environment["ALICEHUB_CTRL_SKIP"] = "0";
        psi.Environment["ALICEHUB_S35_LOCK_MASK"] = resolvedPrefs.System35LockMask.ToString();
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

        string? normalizedEncoding = GameTextEncoding.ResolveEffectiveCliEncoding(settings, game, dataRoot);
        IReadOnlyList<string> extraArgs = DeveloperConfig.ParseExtraArgs(devConfig?.ExtraEngineArgs);
        if (devConfig is not null)
        {
            psi.Environment["ALICEHUB_TARGET_FPS"] = devConfig.TargetFps.ToString(CultureInfo.InvariantCulture);
            if (devConfig.VsyncOverride != "auto")
                psi.Environment["ALICEHUB_FORCE_VSYNC"] = devConfig.VsyncOverride;
            if (devConfig.ForceRgbaFbo)
                psi.Environment["ALICEHUB_FORCE_RGBA_FBO"] = "1";
            if (devConfig.GlesDebugEnabled)
                psi.Environment["ALICEHUB_GLES_DEBUG"] = "1";
            int level = devConfig.EffectiveEngineLogLevel();
            if (level > 0)
                psi.Environment["ALICEHUB_ENGINE_LOG_LEVEL"] = level.ToString(CultureInfo.InvariantCulture);
            if (devConfig.ResumeTraceEnabled)
                psi.Environment["ALICEHUB_RESUME_TRACE"] = "1";
            if (devConfig.SdlVerboseLog)
                psi.Environment["SDL_LOGGING"] = "*=verbose";
            if (devConfig.AudioDriverOverride != "auto")
                psi.Environment["SDL_AUDIODRIVER"] = devConfig.AudioDriverOverride;
            if (game.Engine == GameEngine.System35 && devConfig.Sys35RendererOverride != "auto")
                psi.Environment["SDL_RENDER_DRIVER"] = devConfig.Sys35RendererOverride;
        }

        switch (game.Engine)
        {
            case GameEngine.System4:
                psi.Environment.Remove("XSYS4_LAUNCHER_UI_SCALE");
                if (GameUiScaleSettings.Sync(settings, game, dataRoot))
                    psi.Environment["XSYS4_LAUNCHER_UI_SCALE"] = "1";
                psi.Environment["XSYS4_MOD_GAME_KEY"] = GamePreferenceKey.Get(game, dataRoot);
                psi.ArgumentList.Add("--save-folder");
                psi.ArgumentList.Add(saveDir);
                psi.ArgumentList.Add(devConfig?.Sys4SaveFormatOverride == "json" ? "--save-format=json" : "--save-format=rsm");
                psi.ArgumentList.Add("--joypad");
                if (devConfig?.Xsystem4EchoMessages == true)
                    psi.ArgumentList.Add("--echo");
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
                foreach (string arg in extraArgs)
                    psi.ArgumentList.Add(arg);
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
                if (devConfig?.EffectiveXsystem35DebugLevel() is int debugLevel && debugLevel > 0)
                {
                    psi.ArgumentList.Add("-debuglv");
                    psi.ArgumentList.Add(debugLevel.ToString(CultureInfo.InvariantCulture));
                }
                break;

            case GameEngine.System3:
                psi.ArgumentList.Add("-gamedir");
                psi.ArgumentList.Add(target);
                psi.ArgumentList.Add("-savedir");
                string literalSave = saveDir.TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar) + "/";
                psi.ArgumentList.Add(literalSave);
                break;
        }

        if (game.Engine != GameEngine.System4)
            foreach (string arg in extraArgs)
                psi.ArgumentList.Add(arg);

        return psi;
    }

    public static Process LaunchGame(GameEntry game, AppSettings settings, string? dataRoot = null, string? baseDir = null,
        Action<ProcessStartInfo>? configureLaunch = null)
    {
        string resolvedDataRoot = string.IsNullOrWhiteSpace(dataRoot) ? PortablePaths.ResolveDataRoot() : dataRoot;
        if (configureLaunch is null)
            return RunningGameTracker.Shared.LaunchProcessInternal(game, settings, resolvedDataRoot, baseDir);

        ProcessStartInfo psi = BuildLaunchInfo(game, settings, resolvedDataRoot, baseDir);
        psi.Environment.Remove(TranslationSession.PipeVariable);
        psi.Environment.Remove(TranslationSession.ModeVariable);
        configureLaunch(psi);
        return RunningGameTracker.Shared.LaunchProcessInternal(game, settings, resolvedDataRoot, baseDir, psi);
    }

    public static Process LaunchGame(GameEntry game, AppSettings settings, string? dataRoot, string? baseDir,
        DeveloperConfig? devConfig, DeveloperLogger? logger = null)
    {
        string resolvedDataRoot = string.IsNullOrWhiteSpace(dataRoot) ? PortablePaths.ResolveDataRoot() : dataRoot;
        if (devConfig is not { FullLogEnabled: true } && devConfig is not { SdlVerboseLog: true })
            return RunningGameTracker.Shared.LaunchProcessInternal(game, settings, resolvedDataRoot, baseDir);

        ProcessStartInfo psi = BuildLaunchInfo(game, settings, resolvedDataRoot, baseDir, devConfig);
        DeveloperLogger captureLogger = logger ?? new(resolvedDataRoot);
        psi.RedirectStandardOutput = true;
        psi.RedirectStandardError = true;
        var process = new Process { StartInfo = psi };
        process.OutputDataReceived += (_, e) =>
        {
            if (e.Data is not null)
                captureLogger.AppendEngineOutput("stdout", e.Data);
        };
        process.ErrorDataReceived += (_, e) =>
        {
            if (e.Data is not null)
                captureLogger.AppendEngineOutput("stderr", e.Data);
        };
        try
        {
            if (!process.Start())
                throw new InvalidOperationException($"Failed to start {Path.GetFileName(psi.FileName)}.");
            captureLogger.BeginEngineCapture(Path.GetFileName(psi.FileName));
            process.BeginOutputReadLine();
            process.BeginErrorReadLine();
            return process;
        }
        catch
        {
            process.Dispose();
            throw;
        }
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
