using System.Diagnostics;
using System.Globalization;

namespace AliceHub.Core;

public sealed record ActiveRunningLaunch(
    GameEntry Game,
    string InstanceKey,
    int ProcessId,
    ResolvedDisplayAudioConfig LaunchConfig,
    DateTimeOffset StartedAtUtc);

public static class EngineLauncher
{
    private static readonly object RunningLock = new();
    private static ActiveRunningLaunch? _activeLaunch;
    private static Process? _activeProcess;

    public static EngineLaunchDiagnostics? LastLaunchDiagnostics { get; private set; }

    public static ActiveRunningLaunch? GetActiveRunningLaunch()
    {
        lock (RunningLock)
        {
            if (_activeLaunch is null)
                return null;
            if (_activeProcess is not null)
            {
                try
                {
                    if (_activeProcess.HasExited)
                    {
                        _activeProcess = null;
                        _activeLaunch = null;
                        return null;
                    }
                }
                catch
                {
                    _activeProcess = null;
                    _activeLaunch = null;
                    return null;
                }
            }
            return _activeLaunch;
        }
    }

    public static void RegisterRunningLaunchForPolicy(ActiveRunningLaunch launch, Process? process = null)
    {
        lock (RunningLock)
        {
            _activeLaunch = launch;
            _activeProcess = process;
        }
    }

    public static void ClearRunningLaunchForPolicy()
    {
        lock (RunningLock)
        {
            _activeLaunch = null;
            _activeProcess = null;
        }
    }

    /// <summary>
    /// Returns true when a game is currently running and its effective display/audio
    /// configuration under the current settings differs from the configuration it launched with.
    /// </summary>
    public static bool HasDisplayAudioSettingsDrift(AppSettings settings, string dataRoot, string? baseDir = null)
    {
        ActiveRunningLaunch? active = GetActiveRunningLaunch();
        if (active is null)
            return false;

        ResolvedDisplayAudioConfig current = DisplayAudioSettings.ResolveForGame(
            active.Game,
            settings,
            dataRoot,
            baseDir,
            active.LaunchConfig.AudioEnvironment);

        ResolvedDisplayAudioConfig launched = active.LaunchConfig;
        return current.EffectiveFullscreen != launched.EffectiveFullscreen ||
               current.EffectiveTargetFps != launched.EffectiveTargetFps ||
               !string.Equals(current.EffectiveVsyncMode, launched.EffectiveVsyncMode, StringComparison.OrdinalIgnoreCase) ||
               !string.Equals(current.EffectiveRenderer2D, launched.EffectiveRenderer2D, StringComparison.OrdinalIgnoreCase) ||
               !string.Equals(current.EffectiveAudioDriver, launched.EffectiveAudioDriver, StringComparison.OrdinalIgnoreCase) ||
               !string.Equals(current.EffectiveMidiMode, launched.EffectiveMidiMode, StringComparison.OrdinalIgnoreCase) ||
               !string.Equals(current.EffectiveSoundFontPath, launched.EffectiveSoundFontPath, StringComparison.OrdinalIgnoreCase);
    }

    public static ProcessStartInfo BuildLaunchInfo(
        GameEntry game,
        AppSettings settings,
        string dataRoot,
        string? baseDir = null,
        string? ipcDirectory = null,
        string? instanceId = null,
        RuntimeControlPreferences? preferences = null) =>
        BuildLaunchInfo(game, settings, dataRoot, baseDir, DeveloperConfig.Load(dataRoot), out _, ipcDirectory, instanceId, preferences);

    public static ProcessStartInfo BuildLaunchInfo(
        GameEntry game,
        AppSettings settings,
        string dataRoot,
        string? baseDir,
        DeveloperConfig? devConfig,
        string? ipcDirectory = null,
        string? instanceId = null,
        RuntimeControlPreferences? preferences = null) =>
        BuildLaunchInfo(game, settings, dataRoot, baseDir, devConfig, out _, ipcDirectory, instanceId, preferences);

    public static ProcessStartInfo BuildLaunchInfo(
        GameEntry game,
        AppSettings settings,
        string dataRoot,
        string? baseDir,
        out ResolvedDisplayAudioConfig resolvedConfig) =>
        BuildLaunchInfo(game, settings, dataRoot, baseDir, DeveloperConfig.Load(dataRoot), out resolvedConfig);

    public static ProcessStartInfo BuildLaunchInfo(
        GameEntry game,
        AppSettings settings,
        string dataRoot,
        string? baseDir,
        DeveloperConfig? devConfig,
        out ResolvedDisplayAudioConfig resolvedConfig,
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
        resolvedConfig = DisplayAudioSettings.ResolveForGame(game, settings, dataRoot, baseDir);
        string? assetDir = PortablePaths.FindSharedAssetDirectory(baseDir);
        string xs4Home = Path.Combine(dataRoot, "xsystem4");
        Directory.CreateDirectory(xs4Home);
        bool useRuntimeInstanceModConfig =
            !string.IsNullOrWhiteSpace(ipcDirectory) ||
            !string.IsNullOrWhiteSpace(instanceId) ||
            preferences is not null;
        string xs4ModCfg = useRuntimeInstanceModConfig
            ? RuntimeInstanceIdentity.GetInstanceModifierConfigPath(dataRoot, resolvedInstanceId)
            : GameUiScaleSettings.GetConfigPath(dataRoot);
        string? xs4ModDir = Path.GetDirectoryName(xs4ModCfg);
        if (!string.IsNullOrEmpty(xs4ModDir))
            Directory.CreateDirectory(xs4ModDir);

        string? xs4Gothic = PortablePaths.FindSharedAsset(Path.Combine("fonts", "VL-Gothic-Regular.ttf"), null, baseDir);
        string? xs4Mincho = PortablePaths.FindSharedAsset(Path.Combine("fonts", "HanaMinA.ttf"), Path.Combine("fonts", "HanaMinA.ttf.gz"), baseDir);
        string? xs4Fallback = xs4Mincho;

        string? xs35Soundfont = resolvedConfig.EffectiveSoundFontPath;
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
        psi.Environment["ALICEHUB_PERF_TELEMETRY_FILE"] = Path.Combine(PortablePaths.GetLogsDirectory(dataRoot), PerformanceBenchmark.TelemetryFileName);
        psi.Environment["ALICEHUB_WINDOWS_INPUT"] = InputProfiles.Load(dataRoot, game).EnginePayload();
        psi.Environment["ALICEHUB_INSTANCE_ID"] = resolvedInstanceId;
        if (!string.IsNullOrWhiteSpace(ipcDirectory))
            psi.Environment["ALICEHUB_RUNTIME_IPC_DIR"] = Path.GetFullPath(ipcDirectory);
        psi.Environment["ALICEHUB_GAME_SPEED"] = RuntimeControlPreferences.ClampSpeed(resolvedPrefs.GameSpeedPercent).ToString(CultureInfo.InvariantCulture);
        psi.Environment["ALICEHUB_CTRL_SKIP"] = "0";
        psi.Environment["ALICEHUB_S35_LOCK_MASK"] = resolvedPrefs.System35LockMask.ToString(CultureInfo.InvariantCulture);
        if (game.Engine == GameEngine.System3)
            psi.Environment["ALICEHUB_SYS3_MODIFIER_LOCKS"] = resolvedPrefs.System3LockMask.ToString(CultureInfo.InvariantCulture);
        else
            psi.Environment.Remove("ALICEHUB_SYS3_MODIFIER_LOCKS");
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
        else
            psi.Environment.Remove("XSYSTEM35_SOUNDFONT");

        if (!string.IsNullOrWhiteSpace(xs35Gothic))
            psi.Environment["XSYSTEM35_FONT_GOTHIC"] = xs35Gothic;
        if (!string.IsNullOrWhiteSpace(xs35Mincho))
            psi.Environment["XSYSTEM35_FONT_MINCHO"] = xs35Mincho;
        if (!string.IsNullOrWhiteSpace(xs35Fallback))
            psi.Environment["XSYSTEM35_FONT_FALLBACK"] = xs35Fallback;

        // Track display/audio environment overrides for diagnostics.
        var appliedDisplayAudioEnv = new Dictionary<string, string>(StringComparer.Ordinal);
        void SetTrackedEnv(string key, string value)
        {
            psi.Environment[key] = value;
            appliedDisplayAudioEnv[key] = value;
        }

        // F29: Target FPS (all engines)
        SetTrackedEnv("ALICEHUB_TARGET_FPS", resolvedConfig.EffectiveTargetFps.ToString(CultureInfo.InvariantCulture));

        foreach (string envKey in GameUpscalingSettings.AllEnvironmentKeys)
            psi.Environment.Remove(envKey);
        GameUpscalingConfig upscaling = GameUpscalingSettings.ReadConfig(settings, game, dataRoot);
        foreach (KeyValuePair<string, string> pair in upscaling.BuildEnvironment())
            SetTrackedEnv(pair.Key, pair.Value);

        // F29: Launch fullscreen (all three engines via ALICEHUB_FULLSCREEN + engine-specific CLI flags)
        if (resolvedConfig.EffectiveFullscreen)
        {
            SetTrackedEnv("ALICEHUB_FULLSCREEN", "1");
        }
        else
        {
            psi.Environment.Remove("ALICEHUB_FULLSCREEN");
        }

        // F29: VSync override (System 4 and System 3.5)
        if (resolvedConfig.Capabilities.SupportsVsyncOverride &&
            resolvedConfig.EffectiveVsyncMode != DisplayAudioSettings.VsyncAuto)
        {
            SetTrackedEnv("ALICEHUB_FORCE_VSYNC", resolvedConfig.EffectiveVsyncMode);
            if (game.Engine == GameEngine.System35)
            {
                string sdlVsync = resolvedConfig.EffectiveVsyncMode == DisplayAudioSettings.VsyncOn ? "1" : "0";
                SetTrackedEnv("SDL_RENDER_VSYNC", sdlVsync);
            }
        }
        else
        {
            psi.Environment.Remove("ALICEHUB_FORCE_VSYNC");
            psi.Environment.Remove("SDL_RENDER_VSYNC");
        }

        // F29: 2D Renderer override (System 3.5 and System 3 only)
        if (resolvedConfig.Capabilities.SupportsRenderer2D &&
            resolvedConfig.EffectiveRenderer2D != DisplayAudioSettings.RendererAuto)
        {
            SetTrackedEnv("ALICEHUB_2D_RENDERER", resolvedConfig.EffectiveRenderer2D);
            SetTrackedEnv("SDL_RENDER_DRIVER", resolvedConfig.EffectiveRenderer2D);
        }
        else
        {
            psi.Environment.Remove("ALICEHUB_2D_RENDERER");
            psi.Environment.Remove("SDL_RENDER_DRIVER");
        }

        // F30: SDL Audio Driver override / headless fallback (all engines)
        if (resolvedConfig.EffectiveAudioDriver != DisplayAudioSettings.AudioAuto)
            SetTrackedEnv("SDL_AUDIODRIVER", resolvedConfig.EffectiveAudioDriver);
        else
            psi.Environment.Remove("SDL_AUDIODRIVER");

        psi.Environment.Remove(AudioMixerConfig.EnvAudioMixer);
        if (GameAudioMixerSettings.BuildEnvironmentValue(settings, game, dataRoot) is string audioMixerEnv)
            SetTrackedEnv(AudioMixerConfig.EnvAudioMixer, audioMixerEnv);

        if (!string.IsNullOrWhiteSpace(xs35Soundfont))
            appliedDisplayAudioEnv["XSYSTEM35_SOUNDFONT"] = xs35Soundfont;

        string? normalizedEncoding = GameTextEncoding.ResolveEffectiveCliEncoding(settings, game, dataRoot);
        IReadOnlyList<string> extraArgs = DeveloperConfig.ParseExtraArgs(devConfig?.ExtraEngineArgs);
        if (devConfig is not null)
        {
            int devTargetFps = DisplayAudioSettings.NormalizeTargetFps(devConfig.TargetFps);
            if (devTargetFps != DeveloperConfig.DefaultTargetFps)
                SetTrackedEnv("ALICEHUB_TARGET_FPS", devTargetFps.ToString(CultureInfo.InvariantCulture));
            if (devConfig.VsyncOverride != "auto")
                SetTrackedEnv("ALICEHUB_FORCE_VSYNC", devConfig.VsyncOverride);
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
                SetTrackedEnv("SDL_AUDIODRIVER", devConfig.AudioDriverOverride);
            if (game.Engine == GameEngine.System35 && devConfig.Sys35RendererOverride != "auto")
                SetTrackedEnv("SDL_RENDER_DRIVER", devConfig.Sys35RendererOverride);
        }

        psi.Environment.Remove("XSYS35_FONT_SCALE");
        psi.Environment.Remove("XSYS35_LETTER_SPACING");
        psi.Environment.Remove("XSYS35_LINE_SPACING");
        psi.Environment.Remove("XSYS35_OVERFLOW_GUARD");
        psi.Environment.Remove("XSYS4_LETTER_SPACING");
        psi.Environment.Remove("XSYS4_LINE_SPACING");
        psi.Environment.Remove("XSYS4_OVERFLOW_GUARD");
        FontAdjustmentConfig fontAdj = GameUiScaleSettings.ReadFontAdjustments(settings, game, dataRoot);

        switch (game.Engine)
        {
            case GameEngine.System4:
                bool shaderCacheEnabled = devConfig?.GlesShaderCacheEnabled ?? true;
                psi.Environment["ALICEHUB_SHADER_CACHE"] = shaderCacheEnabled ? "1" : "0";
                if (shaderCacheEnabled)
                    psi.Environment["ALICEHUB_SHADER_CACHE_DIR"] = PortablePaths.GetShaderCacheDirectory(dataRoot);
                else
                    psi.Environment.Remove("ALICEHUB_SHADER_CACHE_DIR");
                psi.Environment.Remove("XSYS4_LAUNCHER_UI_SCALE");
                if (GameUiScaleSettings.Sync(settings, game, dataRoot, xs4ModCfg))
                    psi.Environment["XSYS4_LAUNCHER_UI_SCALE"] = "1";
                if (fontAdj.FontSizePercent != FontAdjustmentConfig.DefaultFontSizePercent)
                    psi.Environment["XSYS4_FONT_SCALE"] = fontAdj.FontSizePercent.ToString(CultureInfo.InvariantCulture);
                if (fontAdj.LetterSpacingPercent != FontAdjustmentConfig.DefaultSpacingPercent)
                    psi.Environment["XSYS4_LETTER_SPACING"] = fontAdj.LetterSpacingPercent.ToString(CultureInfo.InvariantCulture);
                if (fontAdj.LineSpacingPercent != FontAdjustmentConfig.DefaultSpacingPercent)
                    psi.Environment["XSYS4_LINE_SPACING"] = fontAdj.LineSpacingPercent.ToString(CultureInfo.InvariantCulture);
                if (!fontAdj.OverflowGuard)
                    psi.Environment["XSYS4_OVERFLOW_GUARD"] = "0";
                psi.Environment["XSYS4_MOD_GAME_KEY"] = GamePreferenceKey.Get(game, dataRoot);
                psi.ArgumentList.Add("--save-folder");
                psi.ArgumentList.Add(saveDir);
                psi.ArgumentList.Add(devConfig?.Sys4SaveFormatOverride == "json" ? "--save-format=json" : "--save-format=rsm");
                psi.ArgumentList.Add("--joypad");
                if (devConfig?.Xsystem4EchoMessages == true)
                    psi.ArgumentList.Add("--echo");
                // CLI font options mean a user override and bypass the engine's GBK/Mai
                // font selection. Keep packaged defaults in the environment instead.
                if (customFont is not null)
                {
                    psi.ArgumentList.Add("--font-gothic");
                    psi.ArgumentList.Add(customFont);
                    psi.ArgumentList.Add("--font-mincho");
                    psi.ArgumentList.Add(customFont);
                }
                else
                {
                    // Use one face across Simplified Chinese text, including shared JP/CN glyphs.
                    string fonts = Environment.GetFolderPath(Environment.SpecialFolder.Fonts);
                    string yaHei = Path.Combine(fonts, "msyh.ttc");
                    string? chinese = fonts.Length > 0 && File.Exists(yaHei) ? yaHei : xs4Fallback;
                    if (chinese is not null)
                    {
                        psi.Environment["XSYSTEM4_FONT_GOTHIC_SC"] = chinese;
                        psi.Environment["XSYSTEM4_FONT_MINCHO_SC"] = chinese;
                    }
                }
                if (!string.IsNullOrWhiteSpace(normalizedEncoding))
                {
                    psi.ArgumentList.Add("--encoding");
                    psi.ArgumentList.Add(normalizedEncoding);
                }
                if (resolvedConfig.EffectiveFullscreen)
                    psi.ArgumentList.Add("--fullscreen");
                foreach (string arg in extraArgs)
                    psi.ArgumentList.Add(arg);
                psi.ArgumentList.Add(target);
                break;

            case GameEngine.System35:
                psi.Environment.Remove("XSYS4_FONT_SCALE");
                int s35FontScale = fontAdj.FontSizePercent;
                if (s35FontScale != GameUiScaleSettings.DefaultFontScalePct)
                    psi.Environment["XSYS35_FONT_SCALE"] = s35FontScale.ToString(CultureInfo.InvariantCulture);
                else
                    psi.Environment.Remove("XSYS35_FONT_SCALE");
                if (fontAdj.LetterSpacingPercent != FontAdjustmentConfig.DefaultSpacingPercent)
                    psi.Environment["XSYS35_LETTER_SPACING"] = fontAdj.LetterSpacingPercent.ToString(CultureInfo.InvariantCulture);
                if (fontAdj.LineSpacingPercent != FontAdjustmentConfig.DefaultSpacingPercent)
                    psi.Environment["XSYS35_LINE_SPACING"] = fontAdj.LineSpacingPercent.ToString(CultureInfo.InvariantCulture);
                if (!fontAdj.OverflowGuard)
                    psi.Environment["XSYS35_OVERFLOW_GUARD"] = "0";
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
                // xsystem35 likewise promotes its Chinese fallback only for default fonts.
                if (customFont is not null)
                {
                    psi.ArgumentList.Add("-ttfont_gothic");
                    psi.ArgumentList.Add(customFont);
                    psi.ArgumentList.Add("-ttfont_mincho");
                    psi.ArgumentList.Add(customFont);
                }
                if (!string.IsNullOrWhiteSpace(normalizedEncoding))
                {
                    psi.ArgumentList.Add("-encoding");
                    psi.ArgumentList.Add(normalizedEncoding);
                }
                if (resolvedConfig.EffectiveRenderer2D != DisplayAudioSettings.RendererAuto)
                {
                    psi.ArgumentList.Add("-renderer");
                    psi.ArgumentList.Add(resolvedConfig.EffectiveRenderer2D);
                }
                if (resolvedConfig.EffectiveMidiMode == DisplayAudioSettings.MidiDisabled)
                {
                    psi.ArgumentList.Add("-M0");
                }
                else if (!string.IsNullOrWhiteSpace(xs35Soundfont))
                {
                    psi.ArgumentList.Add("-Me");
                }
                if (resolvedConfig.EffectiveFullscreen)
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

        EngineLaunchDiagnostics diag = EngineLaunchDiagnostics.FromResolved(
            game,
            resolvedConfig,
            psi.ArgumentList,
            appliedDisplayAudioEnv);
        LastLaunchDiagnostics = diag;
        diag.Save(dataRoot);
        return psi;
    }

    public sealed record EngineLaunchResult(
        Process Process,
        RuntimeGameSession? RuntimeSession,
        RunningGameState RunningState,
        bool FocusedExisting);

    public static EngineLaunchResult? TryFocusRunningGame(
        GameEntry game,
        string dataRoot,
        RunningGameTracker? tracker = null,
        RuntimeSessionManager? sessionManager = null)
    {
        if (!(tracker ?? RunningGameTracker.Shared).TryFocusSameInstance(game, out Process? process, out RunningGameState state, dataRoot) ||
            process is null)
            return null;

        string instanceId = RuntimeInstanceIdentity.ComputeInstanceId(game, dataRoot);
        var session = (sessionManager ?? RuntimeSessionManager.Shared).GetSessionForInstance(instanceId);
        return new EngineLaunchResult(process, session, state, FocusedExisting: true);
    }

    public static EngineLaunchResult LaunchWithRuntimeSession(
        GameEntry game,
        AppSettings settings,
        string? dataRoot = null,
        string? baseDir = null,
        Action<ProcessStartInfo>? configureLaunch = null,
        RunningGameTracker? tracker = null,
        RuntimeSessionManager? sessionManager = null) =>
        LaunchWithRuntimeSessionCore(game, settings, dataRoot, baseDir, configureLaunch, tracker, sessionManager, null, null);

    private static EngineLaunchResult LaunchWithRuntimeSessionCore(
        GameEntry game, AppSettings settings, string? dataRoot, string? baseDir,
        Action<ProcessStartInfo>? configureLaunch, RunningGameTracker? tracker,
        RuntimeSessionManager? sessionManager, DeveloperConfig? devConfig, DeveloperLogger? logger)
    {
        string resolvedDataRoot = string.IsNullOrWhiteSpace(dataRoot) ? PortablePaths.ResolveDataRoot() : dataRoot;
        RunningGameTracker effectiveTracker = tracker ?? RunningGameTracker.Shared;
        RuntimeSessionManager effectiveSessions = sessionManager ?? RuntimeSessionManager.Shared;
        string instanceId = RuntimeInstanceIdentity.ComputeInstanceId(game, resolvedDataRoot);

        if (TryFocusRunningGame(game, resolvedDataRoot, effectiveTracker, effectiveSessions) is { } focused)
            return focused;

        RuntimeControlPreferences prefs = RuntimeControlPreferences.Load(resolvedDataRoot, instanceId);
        string launchId = $"{DateTimeOffset.UtcNow.ToUnixTimeMilliseconds()}-{Guid.NewGuid().ToString("N")[..8]}";
        bool needsIpc = game.Engine is GameEngine.System4 or GameEngine.System35 or GameEngine.System3;
        string ipcDir = needsIpc
            ? RuntimeInstanceIdentity.CreateLaunchIpcDirectory(resolvedDataRoot, launchId)
            : string.Empty;
        string modConfigPath = RuntimeInstanceIdentity.GetInstanceModifierConfigPath(resolvedDataRoot, instanceId);

        Process proc;
        bool focusedExisting;
        ResolvedDisplayAudioConfig resolvedConfig;
        try
        {
            devConfig ??= DeveloperConfig.Load(resolvedDataRoot);
            ProcessStartInfo psi = BuildLaunchInfo(
                game,
                settings,
                resolvedDataRoot,
                baseDir,
                devConfig,
                out resolvedConfig,
                ipcDirectory: needsIpc ? ipcDir : null,
                instanceId: instanceId,
                preferences: prefs);
            if (configureLaunch is not null)
            {
                psi.Environment.Remove(TranslationSession.PipeVariable);
                psi.Environment.Remove(TranslationSession.ModeVariable);
                configureLaunch(psi);
            }
            DeveloperLogger? capture = devConfig.FullLogEnabled || devConfig.SdlVerboseLog
                ? logger ?? new DeveloperLogger(resolvedDataRoot)
                : null;
            proc = effectiveTracker.LaunchProcessInternal(game, settings, resolvedDataRoot, baseDir, psi, capture, out focusedExisting);
        }
        catch
        {
            TryDeleteDirectory(ipcDir);
            throw;
        }

        if (focusedExisting)
        {
            TryDeleteDirectory(ipcDir);
            RuntimeGameSession? existingSession = effectiveSessions.GetSessionForInstance(instanceId);
            return new EngineLaunchResult(proc, existingSession, effectiveTracker.GetState(), FocusedExisting: true);
        }

        int? pid = TryGetProcessId(proc);
        if (pid.HasValue)
        {
            RegisterRunningLaunchForPolicy(
                new ActiveRunningLaunch(game, resolvedConfig.InstanceKey, pid.Value, resolvedConfig, DateTimeOffset.UtcNow),
                proc);
        }

        RuntimeGameSession session = new(
            launchId,
            instanceId,
            game,
            resolvedDataRoot,
            ipcDir,
            modConfigPath,
            prefs,
            proc);
        effectiveSessions.RegisterSession(session);

        return new EngineLaunchResult(proc, session, effectiveTracker.GetState(), FocusedExisting: false);
    }

    private static int? TryGetProcessId(Process process)
    {
        try { return process.Id; } catch { return null; }
    }

    private static void TryDeleteDirectory(string? dir)
    {
        if (string.IsNullOrWhiteSpace(dir))
            return;
        try
        {
            if (Directory.Exists(dir))
                Directory.Delete(dir, recursive: true);
        }
        catch
        {
        }
    }

    public static Process LaunchGame(GameEntry game, AppSettings settings, string? dataRoot = null, string? baseDir = null,
        Action<ProcessStartInfo>? configureLaunch = null) =>
        LaunchWithRuntimeSession(game, settings, dataRoot, baseDir, configureLaunch).Process;

    public static Process LaunchGame(GameEntry game, AppSettings settings, string? dataRoot, string? baseDir,
        DeveloperConfig? devConfig, DeveloperLogger? logger = null) =>
        LaunchWithRuntimeSessionCore(game, settings, dataRoot, baseDir, null, null, null, devConfig, logger).Process;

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

    public static string ResolveExplorerExecutablePath()
    {
        string windowsDir = Environment.GetFolderPath(Environment.SpecialFolder.Windows);
        if (!string.IsNullOrWhiteSpace(windowsDir))
        {
            string candidate = Path.Combine(windowsDir, "explorer.exe");
            if (File.Exists(candidate))
                return candidate;
        }
        return "explorer.exe";
    }

    public static bool TryValidateExternalUrl(string? url, out Uri? uri)
    {
        uri = null;
        if (string.IsNullOrWhiteSpace(url))
            return false;
        if (!Uri.TryCreate(url.Trim(), UriKind.Absolute, out Uri? parsed))
            return false;
        if (parsed.Scheme != Uri.UriSchemeHttps && parsed.Scheme != Uri.UriSchemeHttp)
            return false;
        if (string.IsNullOrEmpty(parsed.Host))
            return false;
        uri = parsed;
        return true;
    }

    public static void OpenInExplorer(string path)
    {
        if (string.IsNullOrWhiteSpace(path) || (!Directory.Exists(path) && !File.Exists(path)))
            return;
        string full = Path.GetFullPath(path);
        var psi = new ProcessStartInfo
        {
            FileName = ResolveExplorerExecutablePath(),
            UseShellExecute = false,
        };
        psi.ArgumentList.Add(full);
        using Process? _ = Process.Start(psi);
    }

    public static void OpenUrl(string url)
    {
        if (!TryValidateExternalUrl(url, out Uri? uri) || uri is null)
            return;
        using Process? _ = Process.Start(new ProcessStartInfo
        {
            FileName = uri.AbsoluteUri,
            UseShellExecute = true,
        });
    }
}
