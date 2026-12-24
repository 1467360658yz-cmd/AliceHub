using System.Diagnostics;
using System.Collections.Concurrent;
using System.Drawing;
using System.Text;
using System.Text.Json;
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
        check(!prefs.FloatingControlsEnabled && prefs.GameSpeedPercent == 150 && prefs.System3LockMask == 0,
            "Older preferences without an auto-open setting keep their speed and default to closed");
        prefs.FloatingControlsEnabled = true;
        prefs.System3LockMask = 0b101;
        prefs.SaveToPath(path);
        var reloaded = RuntimeControlPreferences.LoadFromPath(path);
        check(reloaded.FloatingControlsEnabled && reloaded.System3LockMask == 0b101,
            "An existing auto-open selection and System 3 lock mask are preserved");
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

        // RuntimeGameSession and GameTextEncoding capability parity across System 4 / 3.5 / 3 / Unknown
        using var s4Session = CreateDummySession(root, GameEngine.System4);
        using var s35Session = CreateDummySession(root, GameEngine.System35);
        using var s3Session = CreateDummySession(root, GameEngine.System3);
        using var unknownSession = CreateDummySession(root, GameEngine.Unknown);
        check(s4Session.SupportsRuntimeIpc && s4Session.SupportsSpeedAndSkip && s4Session.SupportsMovieSkip &&
              s4Session.SupportsFontScale && s4Session.SupportsScrollbarScale && s4Session.SupportsUiScale &&
              s4Session.SupportsLiveUpscaler && s4Session.SupportsScreenshot &&
              GameTextEncoding.SupportsFontScale(GameEngine.System4) &&
              GameTextEncoding.SupportsScrollbarScale(GameEngine.System4) &&
              GameTextEncoding.SupportsUiScale(GameEngine.System4),
            "System 4 session supports runtime IPC, speed/skip, movie skip, font scale, scrollbar scale, live upscaler, and screenshot");
        check(s35Session.SupportsRuntimeIpc && s35Session.SupportsSpeedAndSkip && !s35Session.SupportsMovieSkip &&
              s35Session.SupportsFontScale && !s35Session.SupportsScrollbarScale && s35Session.SupportsUiScale &&
              s35Session.SupportsLiveUpscaler && s35Session.SupportsScreenshot &&
              GameTextEncoding.SupportsFontScale(GameEngine.System35) &&
              !GameTextEncoding.SupportsScrollbarScale(GameEngine.System35) &&
              GameTextEncoding.SupportsUiScale(GameEngine.System35),
            "System 3.5 session supports runtime IPC, speed/skip, live font scale, live upscaler, and screenshot without movie skip or scrollbar scale");
        check(s3Session.SupportsRuntimeIpc && !s3Session.SupportsSpeedAndSkip && !s3Session.SupportsMovieSkip &&
              !s3Session.SupportsFontScale && !s3Session.SupportsScrollbarScale && !s3Session.SupportsUiScale &&
              !s3Session.SupportsLiveUpscaler && s3Session.SupportsScreenshot &&
              !GameTextEncoding.SupportsFontScale(GameEngine.System3) &&
              !GameTextEncoding.SupportsScrollbarScale(GameEngine.System3) &&
              !GameTextEncoding.SupportsUiScale(GameEngine.System3),
            "System 3 session supports runtime IPC and screenshot without speed/skip, movie skip, UI scale, or live upscaler");
        check(!unknownSession.SupportsRuntimeIpc && !unknownSession.SupportsSpeedAndSkip && !unknownSession.SupportsMovieSkip &&
              !unknownSession.SupportsFontScale && !unknownSession.SupportsScrollbarScale && !unknownSession.SupportsUiScale &&
              !unknownSession.SupportsLiveUpscaler && !unknownSession.SupportsScreenshot,
            "Unknown engine session disables all live runtime IPC capabilities including screenshot");

        // Target FPS 144 Hz support across DeveloperConfig, DisplayAudioSettings, and EngineLauncher
        check(DeveloperConfig.TargetFpsOptions.SequenceEqual(new[] { 30, 60, 90, 120, 144 }) &&
              DisplayAudioSettings.TargetFpsOptions.SequenceEqual(new[] { 30, 60, 90, 120, 144 }) &&
              DisplayAudioSettings.NormalizeTargetFps(144) == 144 &&
              DisplayAudioSettings.NormalizeTargetFps(145) == 60,
            "Target FPS options expose and validate 30, 60, 90, 120, and 144 Hz");

        string fpsRoot = Path.Combine(root, "fps144-and-sys3-locks");
        string fpsBin = Path.Combine(fpsRoot, "bin");
        Directory.CreateDirectory(fpsBin);
        foreach (string exe in new[] { "xsystem4.exe", "xsystem35.exe", "system3.exe" })
            File.WriteAllBytes(Path.Combine(fpsBin, exe), Array.Empty<byte>());

        string s4Dir = Directory.CreateDirectory(Path.Combine(fpsRoot, "games", "S4")).FullName;
        File.WriteAllBytes(Path.Combine(s4Dir, "game.ain"), new byte[] { 1, 2, 3, 4 });
        string s35Dir = Directory.CreateDirectory(Path.Combine(fpsRoot, "games", "S35")).FullName;
        File.WriteAllBytes(Path.Combine(s35Dir, "gameSA.ALD"), new byte[] { 1, 2, 3, 4 });
        string s3Dir = Directory.CreateDirectory(Path.Combine(fpsRoot, "games", "S3")).FullName;
        byte[] adisk = new byte[1024];
        adisk[0] = 0x01;
        adisk[2] = 0x02;
        File.WriteAllBytes(Path.Combine(s3Dir, "ADISK.DAT"), adisk);

        var dev144 = new DeveloperConfig { TargetFps = 144 };
        dev144.Save(fpsRoot);
        check(DeveloperConfig.Load(fpsRoot).TargetFps == 144,
            "DeveloperConfig persists and reloads 144 Hz TargetFps");

        var app144 = new AppSettings { TargetFps = 144 };
        app144.Save(fpsRoot);
        check(AppSettings.Load(fpsRoot).TargetFps == 144,
            "AppSettings persists and reloads 144 Hz TargetFps");

        var s4Game = new GameEntry { Id = "S4", Title = "S4", FolderPath = s4Dir, Engine = GameEngine.System4 };
        var s35Game = new GameEntry { Id = "S35", Title = "S35", FolderPath = s35Dir, Engine = GameEngine.System35 };
        var s3Game = new GameEntry { Id = "S3", Title = "S3", FolderPath = s3Dir, Engine = GameEngine.System3 };
        var lockPrefs = new RuntimeControlPreferences { System35LockMask = 0b1010, System3LockMask = 0b11 };

        ProcessStartInfo psiS4 = EngineLauncher.BuildLaunchInfo(s4Game, app144, fpsRoot, fpsBin, devConfig: null, preferences: lockPrefs);
        ProcessStartInfo psiS35 = EngineLauncher.BuildLaunchInfo(s35Game, new AppSettings(), fpsRoot, fpsBin, devConfig: dev144, preferences: lockPrefs);
        ProcessStartInfo psiS3 = EngineLauncher.BuildLaunchInfo(s3Game, new AppSettings(), fpsRoot, fpsBin, devConfig: dev144, preferences: lockPrefs);
        check(psiS4.Environment["ALICEHUB_TARGET_FPS"] == "144" &&
              psiS35.Environment["ALICEHUB_TARGET_FPS"] == "144" &&
              psiS3.Environment["ALICEHUB_TARGET_FPS"] == "144",
            "EngineLauncher emits ALICEHUB_TARGET_FPS=144 from AppSettings and DeveloperConfig across all engines");
        check(psiS3.Environment["ALICEHUB_SYS3_MODIFIER_LOCKS"] == "3" &&
              !psiS4.Environment.ContainsKey("ALICEHUB_SYS3_MODIFIER_LOCKS") &&
              !psiS35.Environment.ContainsKey("ALICEHUB_SYS3_MODIFIER_LOCKS") &&
              psiS35.Environment["ALICEHUB_S35_LOCK_MASK"] == "10",
            "EngineLauncher emits ALICEHUB_SYS3_MODIFIER_LOCKS only for System 3 while keeping ALICEHUB_S35_LOCK_MASK");

        // System 3.5 XSYS35_FONT_SCALE emission, clamping, stale env cleanup, and modifier_config isolation
        string? priorS35FontScale = Environment.GetEnvironmentVariable("XSYS35_FONT_SCALE");
        string? priorS4FontScale = Environment.GetEnvironmentVariable("XSYS4_FONT_SCALE");
        try
        {
            Environment.SetEnvironmentVariable("XSYS35_FONT_SCALE", "145");
            Environment.SetEnvironmentVariable("XSYS4_FONT_SCALE", "150");
            string s35Key = GamePreferenceKey.Get(s35Game, fpsRoot);
            var s35ScaleSettings = new AppSettings();
            ProcessStartInfo psiS35Default = EngineLauncher.BuildLaunchInfo(s35Game, s35ScaleSettings, fpsRoot, fpsBin, devConfig: null);
            check(!psiS35Default.Environment.ContainsKey("XSYS35_FONT_SCALE") &&
                  !psiS35Default.Environment.ContainsKey("XSYS4_FONT_SCALE"),
                "EngineLauncher clears stale XSYS35_FONT_SCALE and XSYS4_FONT_SCALE when System 3.5 font scale is 100%");

            s35ScaleSettings.PerGameFontScales[s35Key] = 135;
            s35ScaleSettings.PerGameScrollbarScales[s35Key] = 220;
            check(GameUiScaleSettings.Read(s35ScaleSettings, s35Game, fpsRoot) == (135, 100) &&
                  !GameUiScaleSettings.Sync(s35ScaleSettings, s35Game, fpsRoot) &&
                  !File.Exists(GameUiScaleSettings.GetConfigPath(fpsRoot)),
                "GameUiScaleSettings reads clamped System 3.5 font scale with default scrollbar and skips System 4 modifier_config.json");

            ProcessStartInfo psiS35Scaled = EngineLauncher.BuildLaunchInfo(s35Game, s35ScaleSettings, fpsRoot, fpsBin, devConfig: null);
            check(psiS35Scaled.Environment.TryGetValue("XSYS35_FONT_SCALE", out string? s35ScaleVal) && s35ScaleVal == "135",
                "EngineLauncher emits XSYS35_FONT_SCALE for System 3.5 when font scale != 100");

            s35ScaleSettings.PerGameFontScales[s35Key] = 999;
            ProcessStartInfo psiS35ClampedHigh = EngineLauncher.BuildLaunchInfo(s35Game, s35ScaleSettings, fpsRoot, fpsBin, devConfig: null);
            s35ScaleSettings.PerGameFontScales[s35Key] = 10;
            ProcessStartInfo psiS35ClampedLow = EngineLauncher.BuildLaunchInfo(s35Game, s35ScaleSettings, fpsRoot, fpsBin, devConfig: null);
            check(psiS35ClampedHigh.Environment["XSYS35_FONT_SCALE"] == "160" &&
                  psiS35ClampedLow.Environment["XSYS35_FONT_SCALE"] == "75",
                "EngineLauncher clamps System 3.5 XSYS35_FONT_SCALE to [75..160]");

            s35ScaleSettings.PerGameFontScales[s35Key] = 100;
            ProcessStartInfo psiS35Reset = EngineLauncher.BuildLaunchInfo(s35Game, s35ScaleSettings, fpsRoot, fpsBin, devConfig: null);
            ProcessStartInfo psiS4Clean = EngineLauncher.BuildLaunchInfo(s4Game, new AppSettings(), fpsRoot, fpsBin, devConfig: null);
            check(!psiS35Reset.Environment.ContainsKey("XSYS35_FONT_SCALE") &&
                  !psiS4Clean.Environment.ContainsKey("XSYS35_FONT_SCALE"),
                "EngineLauncher omits XSYS35_FONT_SCALE when reset to 100% or launching non-System 3.5 engines");
        }
        finally
        {
            Environment.SetEnvironmentVariable("XSYS35_FONT_SCALE", priorS35FontScale);
            Environment.SetEnvironmentVariable("XSYS4_FONT_SCALE", priorS4FontScale);
        }

        // Per-game Audio Mixer persistence (AppSettings.PerGameAudioMixers + ALICEHUB_AUDIO_MIXER env)
        string? priorAudioMixer = Environment.GetEnvironmentVariable(AudioMixerConfig.EnvAudioMixer);
        try
        {
            Environment.SetEnvironmentVariable(AudioMixerConfig.EnvAudioMixer, "50,50,50,50,1");
            var mixerSettings = new AppSettings();
            ProcessStartInfo psiS4MixerDef = EngineLauncher.BuildLaunchInfo(s4Game, mixerSettings, fpsRoot, fpsBin, devConfig: null);
            ProcessStartInfo psiS35MixerDef = EngineLauncher.BuildLaunchInfo(s35Game, mixerSettings, fpsRoot, fpsBin, devConfig: null);
            ProcessStartInfo psiS3MixerDef = EngineLauncher.BuildLaunchInfo(s3Game, mixerSettings, fpsRoot, fpsBin, devConfig: null);
            check(!psiS4MixerDef.Environment.ContainsKey(AudioMixerConfig.EnvAudioMixer) &&
                  !psiS35MixerDef.Environment.ContainsKey(AudioMixerConfig.EnvAudioMixer) &&
                  !psiS3MixerDef.Environment.ContainsKey(AudioMixerConfig.EnvAudioMixer),
                "EngineLauncher clears stale ALICEHUB_AUDIO_MIXER when per-game mixer is default");

            GameAudioMixerSettings.Set(mixerSettings, s4Game, fpsRoot, 140, 60, 110, 130, AudioMixerState.MuteBgm);
            GameAudioMixerSettings.Set(mixerSettings, s35Game, fpsRoot, 999, -5, 250, 180, 0xFF);
            GameAudioMixerSettings.Set(mixerSettings, s3Game, fpsRoot, 80, 80, 80, 80, 1);
            mixerSettings.Save(fpsRoot);

            AppSettings reloadedMixerSettings = AppSettings.Load(fpsRoot);
            AudioMixerConfig s4Mixer = GameAudioMixerSettings.Read(reloadedMixerSettings, s4Game, fpsRoot);
            AudioMixerConfig s35Mixer = GameAudioMixerSettings.Read(reloadedMixerSettings, s35Game, fpsRoot);
            AudioMixerConfig s3Mixer = GameAudioMixerSettings.Read(reloadedMixerSettings, s3Game, fpsRoot);
            check(s4Mixer.Master == 140 && s4Mixer.Bgm == 60 && s4Mixer.Se == 110 && s4Mixer.Voice == 130 &&
                  s4Mixer.MuteMask == AudioMixerState.MuteBgm &&
                  s35Mixer.Master == 150 && s35Mixer.Bgm == 0 && s35Mixer.Se == 200 && s35Mixer.Voice == 180 &&
                  s35Mixer.MuteMask == AudioMixerState.MuteAllMask &&
                  s3Mixer.IsDefault,
                "Per-game AudioMixerConfig persists, clamps ranges, and ignores unsupported System 3");

            ProcessStartInfo psiS4Mixer = EngineLauncher.BuildLaunchInfo(s4Game, reloadedMixerSettings, fpsRoot, fpsBin, devConfig: null);
            ProcessStartInfo psiS35Mixer = EngineLauncher.BuildLaunchInfo(s35Game, reloadedMixerSettings, fpsRoot, fpsBin, devConfig: null);
            ProcessStartInfo psiS3Mixer = EngineLauncher.BuildLaunchInfo(s3Game, reloadedMixerSettings, fpsRoot, fpsBin, devConfig: null);
            check(psiS4Mixer.Environment[AudioMixerConfig.EnvAudioMixer] == "140,60,110,130,2" &&
                  psiS35Mixer.Environment[AudioMixerConfig.EnvAudioMixer] == "150,0,200,180,15" &&
                  !psiS3Mixer.Environment.ContainsKey(AudioMixerConfig.EnvAudioMixer),
                "EngineLauncher emits ALICEHUB_AUDIO_MIXER for System 4 and System 3.5 when non-default");

            GameAudioMixerSettings.Set(reloadedMixerSettings, s4Game, fpsRoot, 100, 100, 100, 100, 0);
            reloadedMixerSettings.Save(fpsRoot);
            AppSettings resetMixerSettings = AppSettings.Load(fpsRoot);
            ProcessStartInfo psiS4MixerReset = EngineLauncher.BuildLaunchInfo(s4Game, resetMixerSettings, fpsRoot, fpsBin, devConfig: null);
            check(!resetMixerSettings.PerGameAudioMixers.ContainsKey(GamePreferenceKey.Get(s4Game, fpsRoot)) &&
                  resetMixerSettings.PerGameAudioMixers.ContainsKey(GamePreferenceKey.Get(s35Game, fpsRoot)) &&
                  !psiS4MixerReset.Environment.ContainsKey(AudioMixerConfig.EnvAudioMixer),
                "Resetting per-game audio mixer to defaults removes the entry and omits ALICEHUB_AUDIO_MIXER");
        }
        finally
        {
            Environment.SetEnvironmentVariable(AudioMixerConfig.EnvAudioMixer, priorAudioMixer);
        }

        // AI translation 15 provider presets + Temperature + PrefetchCount + TransparentSubtitles + ParsePrefetchLines
        (string Id, string Label, string Endpoint, string Model, bool RequiresKey)[] expectedPresets =
        [
            ("deepseek", "DeepSeek", "https://api.deepseek.com/v1", "deepseek-flash", true),
            ("gemini", "Gemini", "https://generativelanguage.googleapis.com/v1beta/openai", "gemini-3.8-flash", true),
            ("openai", "OpenAI", "https://api.openai.com/v1", "gpt-6-luna", true),
            ("claude", "Claude", "https://api.anthropic.com/v1", "claude-haiku-5-5", true),
            ("qwen", "通义千问", "https://dashscope.aliyuncs.com/compatible-mode/v1", "qwen3.8-flash", true),
            ("zhipu", "智谱 GLM", "https://open.bigmodel.cn/api/paas/v4", "glm-5.3-flash", true),
            ("kimi", "Kimi", "https://api.moonshot.cn/v1", "kimi-k3.1-pro-highspeed", true),
            ("doubao", "火山方舟", "https://ark.cn-beijing.volces.com/api/v3", "doubao-seed-2-1-lite-260915", true),
            ("minimax", "MiniMax", "https://api.minimaxi.com/v1", "MiniMax-M3.1-Flash", true),
            ("siliconflow", "硅基流动", "https://api.siliconflow.cn/v1", "Qwen/Qwen3.8-27B", true),
            ("openrouter", "OpenRouter", "https://openrouter.ai/api/v1", "google/gemini-3.8-flash", true),
            ("groq", "Groq", "https://api.groq.com/openai/v1", "qwen/qwen3.8-27b", true),
            ("xai", "xAI Grok", "https://api.x.ai/v1", "grok-4.7", true),
            ("sakura", "SakuraLLM", "http://127.0.0.1:8080/v1", "sakura", false),
            ("ollama", "Ollama", "http://127.0.0.1:11434/v1", "qwen3.5:9b", false),
        ];
        bool allPresetsMatch = TranslationProviderPresets.All.Count == expectedPresets.Length;
        for (int i = 0; allPresetsMatch && i < expectedPresets.Length; i++)
        {
            var actual = TranslationProviderPresets.All[i];
            var exp = expectedPresets[i];
            var testClient = new TranslationClient(root, "preset-check", new TranslationSettings { Endpoint = actual.Endpoint, Model = actual.DefaultModel }, new(), "");
            bool validUri = testClient.GetEndpoint().AbsolutePath.EndsWith("/chat/completions", StringComparison.Ordinal);
            allPresetsMatch = actual.Id == exp.Id && actual.Label == exp.Label &&
                actual.Endpoint == exp.Endpoint && actual.DefaultModel == exp.Model &&
                actual.RequiresApiKey == exp.RequiresKey && validUri &&
                TranslationProviderPresets.FindById(exp.Id) == actual &&
                TranslationProviderPresets.MatchEndpoint(exp.Endpoint + "/") == actual;
        }
        check(allPresetsMatch, "All 15 Android AI translation provider presets match ID, label, endpoint, model, key requirement, and URI validation");

        var defaultTs = new TranslationSettings();
        check(defaultTs.Temperature == 0.2 && defaultTs.PrefetchCount == 16 && !defaultTs.TransparentSubtitles &&
              TranslationSettings.ClampTemperature(-0.5) == 0.0 &&
              TranslationSettings.ClampTemperature(1.5) == 1.0 &&
              TranslationSettings.ClampTemperature(double.NaN) == 0.2 &&
              TranslationSettings.ClampPrefetchCount(-1) == 0 &&
              TranslationSettings.ClampPrefetchCount(64) == 32,
            "TranslationSettings defaults and clamping cover Temperature [0.0..1.0], PrefetchCount [0..32], and TransparentSubtitles");

        string tsDir = Path.Combine(root, "translation-settings-roundtrip");
        new TranslationSettings
        {
            Temperature = 0.75,
            PrefetchCount = 24,
            TransparentSubtitles = true,
        }.Save(tsDir);
        var loadedTs = TranslationSettings.Load(tsDir);
        check(loadedTs.Temperature == 0.75 && loadedTs.PrefetchCount == 24 && loadedTs.TransparentSubtitles,
            "TranslationSettings persists Temperature, PrefetchCount, and TransparentSubtitles");

        var parsedPrefetch = TranslationClient.ParsePrefetchLines("line1\u001e  \u001eline2\u001eline1\u001ebad\0line\u001eline3", maxLines: 2);
        check(parsedPrefetch.SequenceEqual(new[] { "line1", "line2" }),
            "ParsePrefetchLines splits 0x1e records, drops blank/null lines, deduplicates, and honors maxLines");

        // 58-game modifier catalog + verified charGroups & stateKey mappings
        check(ModifierGameCatalog.All.Count >= 58,
            "ModifierGameCatalog covers all 58 games across System 4, System 3.5, and System 3");
        var ddDef = ModifierGameCatalog.All.FirstOrDefault(g => g.GameId == "dohnadohna");
        var srDef = ModifierGameCatalog.All.FirstOrDefault(g => g.GameId == "sengokurance");
        var evDef = ModifierGameCatalog.All.FirstOrDefault(g => g.GameId == "evenicle");
        var r02Def = ModifierGameCatalog.All.FirstOrDefault(g => g.GameId == "rance02");
        check(ddDef is not null &&
              ddDef.ResourceFields.Any(r => r.Key == "ddMoney" && r.EffectiveStateKey == "money") &&
              ddDef.EffectiveCharGroups.Count == 2 &&
              ddDef.EffectiveCharGroups[0].EditKey == "ddPlayerEdit" &&
              ddDef.EffectiveCharGroups[0].IndexKey == "target" &&
              ddDef.EffectiveCharGroups[0].Fields.Any(f => f.Key == "level") &&
              ddDef.EffectiveCharGroups[0].Fields.Any(f => f.Key == "alterPow") &&
              !ddDef.EffectiveCharGroups[0].Fields.Any(f => f.Key == "lv" || f.Key == "atk" || f.Key == "def") &&
              ddDef.EffectiveCharGroups[1].EditKey == "ddWorkerEdit" &&
              ddDef.EffectiveCharGroups[1].IndexKey == "index" &&
              ddDef.EffectiveCharGroups[1].ScopeKey == "scope" &&
              ddDef.EffectiveCharGroups[1].Fields.Any(f => f.Key == "rarity"),
            "Dohna Dohna catalog exposes money stateKey and verified ddPlayerEdit/ddWorkerEdit fields");
        check(srDef is not null &&
              srDef.ResourceFields.Any(r => r.Key == "srGold" && r.EffectiveStateKey == "gold") &&
              srDef.EffectiveCharGroups.Count == 1 &&
              srDef.EffectiveCharGroups[0].EditKey == "srCharEdit" &&
              srDef.EffectiveCharGroups[0].IndexKey == "charIdx",
            "Sengoku Rance catalog exposes srGold->gold stateKey and srCharEdit charIdx group");
        check(evDef is not null &&
              evDef.ResourceFields.Any(r => r.Key == "evMoney" && r.EffectiveStateKey == "money") &&
              evDef.EffectiveCharGroups.Count == 1 &&
              evDef.EffectiveCharGroups[0].EditKey == "evCharEdit",
            "Evenicle catalog exposes evMoney->money stateKey and evCharEdit group");
        check(r02Def is not null &&
              r02Def.ResourceFields.Any(r => r.Key == "r02EncountRate" && r.EffectiveStateKey == "encountRate") &&
              r02Def.EffectiveCharGroups.Count == 1 &&
              r02Def.EffectiveCharGroups[0].EditKey == "r02CharEdit",
            "Rance 02 catalog exposes r02EncountRate->encountRate and r02CharEdit group");

        // 4-item per-game + per-font MD5 typography adjustments and env var emission
        string fontSrcA = Path.Combine(fpsRoot, "fontA.ttf");
        string fontSrcB = Path.Combine(fpsRoot, "fontB.ttf");
        File.WriteAllBytes(fontSrcA, Encoding.ASCII.GetBytes("FONT_A_BYTES"));
        File.WriteAllBytes(fontSrcB, Encoding.ASCII.GetBytes("FONT_B_BYTES"));
        string fontNameA = GameFontSettings.ImportFont(fpsRoot, fontSrcA);
        string fontNameB = GameFontSettings.ImportFont(fpsRoot, fontSrcB);
        string fontIdA = GameFontSettings.ComputeFontId(fontSrcA);
        string fontIdB = GameFontSettings.ComputeFontId(fontSrcB);
        check(fontIdA != "default" && fontIdB != "default" && fontIdA != fontIdB &&
              GameFontSettings.ComputeFontId(null) == "default",
            "GameFontSettings.ComputeFontId computes distinct MD5 hashes per font file and 'default' for null");

        var adjSettings = new AppSettings();
        string s4PrefKey = GamePreferenceKey.Get(s4Game, fpsRoot);
        adjSettings.PerGameFonts[s4PrefKey] = fontNameA;
        GameUiScaleSettings.WriteFontAdjustments(adjSettings, s4Game, fpsRoot,
            new FontAdjustmentConfig { FontSizePercent = 120, LetterSpacingPercent = 95, LineSpacingPercent = 115, OverflowGuard = false });
        adjSettings.PerGameFonts[s4PrefKey] = fontNameB;
        GameUiScaleSettings.WriteFontAdjustments(adjSettings, s4Game, fpsRoot,
            new FontAdjustmentConfig { FontSizePercent = 105, LetterSpacingPercent = 100, LineSpacingPercent = 100, OverflowGuard = true });

        adjSettings.PerGameFonts[s4PrefKey] = fontNameA;
        var readA = GameUiScaleSettings.ReadFontAdjustments(adjSettings, s4Game, fpsRoot);
        adjSettings.PerGameFonts[s4PrefKey] = fontNameB;
        var readB = GameUiScaleSettings.ReadFontAdjustments(adjSettings, s4Game, fpsRoot);
        check(readA.FontSizePercent == 120 && readA.LetterSpacingPercent == 95 && readA.LineSpacingPercent == 115 && !readA.OverflowGuard &&
              readB.FontSizePercent == 105 && readB.LetterSpacingPercent == 100 && readB.LineSpacingPercent == 100 && readB.OverflowGuard,
            "GameUiScaleSettings isolates 4-item typography adjustments per font MD5 within the same game");

        adjSettings.PerGameFonts[s4PrefKey] = fontNameA;
        ProcessStartInfo psiS4Adj = EngineLauncher.BuildLaunchInfo(s4Game, adjSettings, fpsRoot, fpsBin, devConfig: null);
        check(psiS4Adj.Environment.TryGetValue("XSYS4_FONT_SCALE", out string? s4Fs) && s4Fs == "120" &&
              psiS4Adj.Environment.TryGetValue("XSYS4_LETTER_SPACING", out string? s4Ls) && s4Ls == "95" &&
              psiS4Adj.Environment.TryGetValue("XSYS4_LINE_SPACING", out string? s4Ln) && s4Ln == "115" &&
              psiS4Adj.Environment.TryGetValue("XSYS4_OVERFLOW_GUARD", out string? s4Og) && s4Og == "0",
            "EngineLauncher emits all 4 XSYS4 typography env vars for the active per-font MD5 profile");

        GameUiScaleSettings.WriteFontAdjustments(adjSettings, s35Game, fpsRoot,
            new FontAdjustmentConfig { FontSizePercent = 115, LetterSpacingPercent = 90, LineSpacingPercent = 125, OverflowGuard = false });
        ProcessStartInfo psiS35Adj = EngineLauncher.BuildLaunchInfo(s35Game, adjSettings, fpsRoot, fpsBin, devConfig: null);
        check(psiS35Adj.Environment.TryGetValue("XSYS35_FONT_SCALE", out string? s35Fs) && s35Fs == "115" &&
              psiS35Adj.Environment.TryGetValue("XSYS35_LETTER_SPACING", out string? s35Ls) && s35Ls == "90" &&
              psiS35Adj.Environment.TryGetValue("XSYS35_LINE_SPACING", out string? s35Ln) && s35Ln == "125" &&
              psiS35Adj.Environment.TryGetValue("XSYS35_OVERFLOW_GUARD", out string? s35Og) && s35Og == "0",
            "EngineLauncher emits all 4 XSYS35 typography env vars when customized");

        // Reorderable runtime menu section order normalization & persistence
        var normOrder = RuntimeControlPreferences.NormalizeMenuSectionOrder(["mixer", "quicksave", "unknown_id", "mixer"]);
        check(normOrder.Count == RuntimeControlPreferences.DefaultMenuSectionOrder.Count &&
              normOrder[0] == "mixer" && normOrder[1] == "quicksave" &&
              normOrder.Distinct().Count() == normOrder.Count,
            "RuntimeControlPreferences.NormalizeMenuSectionOrder deduplicates, drops invalid keys, and appends missing sections");
        prefs.MenuSectionOrder = normOrder;
        prefs.SaveToPath(path);
        var reloadedOrder = RuntimeControlPreferences.LoadFromPath(path).MenuSectionOrder;
        check(reloadedOrder is not null && reloadedOrder.SequenceEqual(normOrder),
            "RuntimeControlPreferences persists custom MenuSectionOrder across reload");

        RunAudioMixerAndQuickSaveChecksAsync(root, check).GetAwaiter().GetResult();
    }

    private static async Task RunAudioMixerAndQuickSaveChecksAsync(string root, Action<bool, string> check)
    {
        string ipcDir = Path.Combine(root, "runtime-control-mixer-quicksave");
        Directory.CreateDirectory(ipcDir);

        const int quickSaveMaxSlots = 10;
        int simMaster = 100;
        int simBgm = 100;
        int simSe = 100;
        int simVoice = 100;
        int simMuteMask = 0;
        bool simSlot3Exists = false;
        long simSlot3Timestamp = 0;
        string? simSlot3Thumb = null;
        bool simSlot10Exists = false;
        long simSlot10Timestamp = 0;
        string? simSlot10Thumb = null;
        bool simulateUnsupported = false;
        bool simulateTopLevelError = false;
        int quickLoadDelayMs = 0;

        var observedTtlByOp = new ConcurrentDictionary<string, double>(StringComparer.Ordinal);
        int lastReceivedMaster = -1;
        int lastReceivedBgm = -1;
        int lastReceivedSe = -1;
        int lastReceivedVoice = -1;
        int lastReceivedMute = -1;

        string BuildMixerJson() => JsonSerializer.Serialize(new
        {
            supported = true,
            initialized = true,
            hasVoice = true,
            master = simMaster,
            bgm = simBgm,
            se = simSe,
            voice = simVoice,
            muteMask = simMuteMask,
        });

        string BuildQuickSaveListJson()
        {
            var slots = new List<object>(quickSaveMaxSlots)
            {
                new
                {
                    slot = 1,
                    exists = true,
                    compatible = true,
                    timestampMs = 1700000000000L,
                    sizeBytes = 12345L,
                    thumbnailPath = @"C:\saves\qs1.png",
                },
                new
                {
                    slot = 2,
                    exists = true,
                    compatible = false,
                    timestampMs = 1700000005000L,
                    sizeBytes = 23456L,
                },
                simSlot3Exists
                    ? (object)new
                    {
                        slot = 3,
                        exists = true,
                        compatible = true,
                        timestampMs = simSlot3Timestamp,
                        sizeBytes = 4096L,
                        thumbnailPath = simSlot3Thumb,
                    }
                    : new
                    {
                        slot = 3,
                        exists = false,
                        compatible = false,
                        timestampMs = 0L,
                    },
            };
            for (int slotNum = 4; slotNum <= 9; slotNum++)
            {
                slots.Add(new
                {
                    slot = slotNum,
                    exists = false,
                    compatible = false,
                    timestampMs = 0L,
                });
            }
            slots.Add(simSlot10Exists
                ? (object)new
                {
                    slot = 10,
                    exists = true,
                    compatible = true,
                    timestampMs = simSlot10Timestamp,
                    sizeBytes = 8192L,
                    thumbnailPath = simSlot10Thumb,
                }
                : new
                {
                    slot = 10,
                    exists = false,
                    compatible = false,
                    timestampMs = 0L,
                });
            return JsonSerializer.Serialize(new
            {
                supported = true,
                maxSlots = quickSaveMaxSlots,
                ainSig = "0123456789abcdef",
                slots,
            });
        }

        using var cts = new CancellationTokenSource(TimeSpan.FromSeconds(15));
        string reqPath = Path.Combine(ipcDir, RuntimeControlClient.RequestFileName);
        string respPath = Path.Combine(ipcDir, RuntimeControlClient.ResponseFileName);

        var workerTask = Task.Run(async () =>
        {
            string? lastId = null;
            while (!cts.IsCancellationRequested)
            {
                if (File.Exists(reqPath))
                {
                    try
                    {
                        string raw;
                        using (var fs = new FileStream(reqPath, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete))
                        using (var sr = new StreamReader(fs, Encoding.UTF8))
                            raw = sr.ReadToEnd();

                        using var doc = JsonDocument.Parse(raw);
                        var r = doc.RootElement;
                        string id = r.GetProperty("id").GetString() ?? string.Empty;
                        string op = r.GetProperty("op").GetString() ?? string.Empty;
                        if (!string.IsNullOrEmpty(id) && id != lastId)
                        {
                            if (r.TryGetProperty("expires", out var expProp) && expProp.TryGetDouble(out double expires))
                            {
                                double nowSec = DateTimeOffset.UtcNow.ToUnixTimeMilliseconds() / 1000.0;
                                observedTtlByOp[op] = expires - nowSec;
                            }

                            object reply;
                            if (Volatile.Read(ref simulateTopLevelError))
                            {
                                reply = new { id, error = "Request expired" };
                            }
                            else if (Volatile.Read(ref simulateUnsupported))
                            {
                                reply = op switch
                                {
                                    "getAudioMixer" => new { id, json = """{"supported":false}""" },
                                    "setAudioMixer" => new { id, value = false, json = """{"supported":false}""" },
                                    "quicksaveList" => new { id, json = """{"supported":false,"maxSlots":0,"slots":[]}""" },
                                    "quicksaveSave" or "quicksaveLoad" or "quicksaveDelete" => new { id, json = """{"ok":false,"error":"unsupported"}""" },
                                    _ => new { id, error = "Unsupported operation" },
                                };
                            }
                            else
                            {
                                switch (op)
                                {
                                    case "getAudioMixer":
                                        reply = new { id, json = BuildMixerJson() };
                                        break;
                                    case "setAudioMixer":
                                        simMaster = r.GetProperty("master").GetInt32();
                                        simBgm = r.GetProperty("bgm").GetInt32();
                                        simSe = r.GetProperty("se").GetInt32();
                                        simVoice = r.GetProperty("voice").GetInt32();
                                        simMuteMask = r.GetProperty("muteMask").GetInt32();
                                        Volatile.Write(ref lastReceivedMaster, simMaster);
                                        Volatile.Write(ref lastReceivedBgm, simBgm);
                                        Volatile.Write(ref lastReceivedSe, simSe);
                                        Volatile.Write(ref lastReceivedVoice, simVoice);
                                        Volatile.Write(ref lastReceivedMute, simMuteMask);
                                        reply = new { id, value = true, json = BuildMixerJson() };
                                        break;
                                    case "quicksaveList":
                                        reply = new { id, json = BuildQuickSaveListJson() };
                                        break;
                                    case "quicksaveSave":
                                    {
                                        int slot = r.GetProperty("slot").GetInt32();
                                        if (slot == 3)
                                        {
                                            simSlot3Exists = true;
                                            simSlot3Timestamp = 1700000010000L;
                                            simSlot3Thumb = @"C:\saves\qs3.png";
                                            reply = new
                                            {
                                                id,
                                                json = JsonSerializer.Serialize(new
                                                {
                                                    ok = true,
                                                    slot = 3,
                                                    timestampMs = simSlot3Timestamp,
                                                    thumbnailPath = simSlot3Thumb,
                                                }),
                                            };
                                        }
                                        else if (slot == 10)
                                        {
                                            simSlot10Exists = true;
                                            simSlot10Timestamp = 1700000020000L;
                                            simSlot10Thumb = @"C:\saves\qs10.png";
                                            reply = new
                                            {
                                                id,
                                                json = JsonSerializer.Serialize(new
                                                {
                                                    ok = true,
                                                    slot = 10,
                                                    timestampMs = simSlot10Timestamp,
                                                    thumbnailPath = simSlot10Thumb,
                                                }),
                                            };
                                        }
                                        else if (slot < 1 || slot > quickSaveMaxSlots)
                                        {
                                            reply = new
                                            {
                                                id,
                                                json = JsonSerializer.Serialize(new
                                                {
                                                    ok = false,
                                                    slot,
                                                    error = "invalid_slot",
                                                }),
                                            };
                                        }
                                        else
                                        {
                                            reply = new
                                            {
                                                id,
                                                json = JsonSerializer.Serialize(new
                                                {
                                                    ok = false,
                                                    slot,
                                                    error = "movie_playing",
                                                }),
                                            };
                                        }
                                        break;
                                    }
                                    case "quicksaveLoad":
                                    {
                                        int delay = Volatile.Read(ref quickLoadDelayMs);
                                        if (delay > 0)
                                            await Task.Delay(delay, cts.Token);
                                        int slot = r.GetProperty("slot").GetInt32();
                                        if (slot == 1 || (slot == 10 && simSlot10Exists))
                                            reply = new { id, json = JsonSerializer.Serialize(new { ok = true, slot }) };
                                        else if (slot < 1 || slot > quickSaveMaxSlots)
                                            reply = new { id, json = JsonSerializer.Serialize(new { ok = false, slot, error = "invalid_slot" }) };
                                        else
                                            reply = new { id, json = JsonSerializer.Serialize(new { ok = false, slot, error = "ain_mismatch" }) };
                                        break;
                                    }
                                    case "quicksaveDelete":
                                    {
                                        int slot = r.GetProperty("slot").GetInt32();
                                        if (slot == 3)
                                        {
                                            simSlot3Exists = false;
                                            simSlot3Timestamp = 0;
                                            simSlot3Thumb = null;
                                            reply = new { id, json = JsonSerializer.Serialize(new { ok = true, slot = 3 }) };
                                        }
                                        else if (slot == 10)
                                        {
                                            simSlot10Exists = false;
                                            simSlot10Timestamp = 0;
                                            simSlot10Thumb = null;
                                            reply = new { id, json = JsonSerializer.Serialize(new { ok = true, slot = 10 }) };
                                        }
                                        else
                                        {
                                            reply = new { id, json = JsonSerializer.Serialize(new { ok = false, slot, error = "invalid_slot" }) };
                                        }
                                        break;
                                    }
                                    default:
                                        reply = new { id, error = "Unsupported operation" };
                                        break;
                                }
                            }

                            string respJson = JsonSerializer.Serialize(reply);
                            if (WriteResponseAtomic(respPath, respJson))
                                lastId = id;
                        }
                    }
                    catch (OperationCanceledException)
                    {
                        break;
                    }
                    catch
                    {
                        // Retry on concurrent write.
                    }
                }
                try { await Task.Delay(10, cts.Token); } catch (OperationCanceledException) { break; }
            }
        });

        try
        {
            using (var client = new RuntimeControlClient(ipcDir, TimeSpan.FromSeconds(2)))
            {
                var mixer = await client.GetAudioMixerAsync();
                check(mixer is not null &&
                      mixer.Supported &&
                      mixer.Initialized &&
                      mixer.HasVoice &&
                      mixer.Master == 100 &&
                      mixer.Bgm == 100 &&
                      mixer.Se == 100 &&
                      mixer.Voice == 100 &&
                      mixer.MuteMask == 0,
                    "RuntimeControlClient.GetAudioMixerAsync parses mixer state");

                check(observedTtlByOp.TryGetValue("getAudioMixer", out double mixerTtl) &&
                      mixerTtl is >= 0.5 and <= 5.0,
                    "Normal IPC requests keep the default client TTL");

                int muteBits = AudioMixerState.MuteBgm | AudioMixerState.MuteVoice;
                var updatedMixer = await client.SetAudioMixerAsync(135, 75, 160, 190, muteBits);
                check(updatedMixer is not null &&
                      updatedMixer.Supported &&
                      updatedMixer.Master == 135 &&
                      updatedMixer.Bgm == 75 &&
                      updatedMixer.Se == 160 &&
                      updatedMixer.Voice == 190 &&
                      updatedMixer.MuteMask == muteBits &&
                      updatedMixer.IsMuted(AudioMixerState.MuteBgm) &&
                      updatedMixer.IsMuted(AudioMixerState.MuteVoice) &&
                      !updatedMixer.IsMuted(AudioMixerState.MuteMaster),
                    "RuntimeControlClient.SetAudioMixerAsync updates channels and mute mask");

                var clampedMixer = await client.SetAudioMixerAsync(999, -20, 350, 250, 0xFF);
                check(clampedMixer is not null &&
                      Volatile.Read(ref lastReceivedMaster) == 150 &&
                      Volatile.Read(ref lastReceivedBgm) == 0 &&
                      Volatile.Read(ref lastReceivedSe) == 200 &&
                      Volatile.Read(ref lastReceivedVoice) == 200 &&
                      Volatile.Read(ref lastReceivedMute) == AudioMixerState.MuteAllMask &&
                      clampedMixer.Master == 150 &&
                      clampedMixer.Bgm == 0 &&
                      clampedMixer.Se == 200 &&
                      clampedMixer.Voice == 200 &&
                      clampedMixer.MuteMask == AudioMixerState.MuteAllMask,
                    "RuntimeControlClient.SetAudioMixerAsync clamps out-of-range volumes and mute bits");

                var resetMixer = await client.SetAudioMixerAsync(100, 100, 100, 100, 0);
                check(resetMixer is not null &&
                      resetMixer.Master == 100 &&
                      resetMixer.Bgm == 100 &&
                      resetMixer.Se == 100 &&
                      resetMixer.Voice == 100 &&
                      resetMixer.MuteMask == 0,
                    "RuntimeControlClient.SetAudioMixerAsync resets mixer to defaults");

                var qsList = await client.GetQuickSaveListAsync();
                check(qsList is not null &&
                      qsList.Supported &&
                      qsList.MaxSlots == 10 &&
                      qsList.AinSignature == "0123456789abcdef" &&
                      qsList.Slots.Count == 10 &&
                      qsList.Slots[0] == new QuickSaveSlotInfo(1, true, true, 1700000000000L, 12345L, @"C:\saves\qs1.png") &&
                      qsList.Slots[1] == new QuickSaveSlotInfo(2, true, false, 1700000005000L, 23456L, null) &&
                      qsList.Slots[2] == new QuickSaveSlotInfo(3, false, false, 0L, 0L, null) &&
                      qsList.Slots[9] == new QuickSaveSlotInfo(10, false, false, 0L, 0L, null) &&
                      QuickSaveListState.DefaultSlot == 1 &&
                      qsList.FindSlot(QuickSaveListState.DefaultSlot) == qsList.Slots[0] &&
                      qsList.FindSlot(2) == qsList.Slots[1] &&
                      qsList.FindSlot(99) is null,
                    "RuntimeControlClient.GetQuickSaveListAsync parses 10 slots including compatible, incompatible, and empty slots");

                var saveOk = await client.QuickSaveAsync(3);
                check(saveOk is not null &&
                      saveOk.Ok &&
                      saveOk.Slot == 3 &&
                      saveOk.TimestampMs == 1700000010000L &&
                      saveOk.ThumbnailPath == @"C:\saves\qs3.png" &&
                      saveOk.Error is null,
                    "RuntimeControlClient.QuickSaveAsync saves slot and parses result metadata");

                check(observedTtlByOp.TryGetValue("quicksaveSave", out double saveTtl) &&
                      saveTtl is >= 9.5 and <= 14.5,
                    "RuntimeControlClient.QuickSaveAsync uses a 12-second request expires TTL");

                var saveErr = await client.QuickSaveAsync(4);
                check(saveErr is not null &&
                      !saveErr.Ok &&
                      saveErr.Slot == 4 &&
                      saveErr.Error == "movie_playing",
                    "RuntimeControlClient.QuickSaveAsync propagates engine error codes");

                var loadOk = await client.QuickLoadAsync(1);
                check(loadOk is not null &&
                      loadOk.Ok &&
                      loadOk.Slot == 1 &&
                      loadOk.Error is null,
                    "RuntimeControlClient.QuickLoadAsync loads a compatible slot");

                check(observedTtlByOp.TryGetValue("quicksaveLoad", out double loadTtl) &&
                      loadTtl is >= 9.5 and <= 14.5,
                    "RuntimeControlClient.QuickLoadAsync uses a 12-second request expires TTL");

                var loadErr = await client.QuickLoadAsync(2);
                check(loadErr is not null &&
                      !loadErr.Ok &&
                      loadErr.Slot == 2 &&
                      loadErr.Error == "ain_mismatch",
                    "RuntimeControlClient.QuickLoadAsync propagates incompatibility errors");

                var deleteOk = await client.DeleteQuickSaveAsync(3);
                var afterDeleteList = await client.GetQuickSaveListAsync();
                check(deleteOk is not null &&
                      deleteOk.Ok &&
                      deleteOk.Slot == 3 &&
                      deleteOk.Error is null &&
                      afterDeleteList is not null &&
                      !afterDeleteList.Slots[2].Exists,
                    "RuntimeControlClient.DeleteQuickSaveAsync removes the slot cleanly");

                var save10Ok = await client.QuickSaveAsync(10);
                var afterSave10List = await client.GetQuickSaveListAsync();
                var load10Ok = await client.QuickLoadAsync(10);
                var delete10Ok = await client.DeleteQuickSaveAsync(10);
                var afterDelete10List = await client.GetQuickSaveListAsync();
                check(save10Ok is { Ok: true, Slot: 10, TimestampMs: 1700000020000L, ThumbnailPath: @"C:\saves\qs10.png", Error: null } &&
                      afterSave10List is not null &&
                      afterSave10List.Slots[9] == new QuickSaveSlotInfo(10, true, true, 1700000020000L, 8192L, @"C:\saves\qs10.png") &&
                      load10Ok is { Ok: true, Slot: 10, Error: null } &&
                      delete10Ok is { Ok: true, Slot: 10, Error: null } &&
                      afterDelete10List is not null &&
                      !afterDelete10List.Slots[9].Exists,
                    "RuntimeControlClient supports full save/load/delete round-trip on slot 10");

                var save11Err = await client.QuickSaveAsync(11);
                var deleteErr = await client.DeleteQuickSaveAsync(11);
                check(save11Err is { Ok: false, Slot: 11, Error: "invalid_slot" } &&
                      deleteErr is { Ok: false, Slot: 11, Error: "invalid_slot" },
                    "RuntimeControlClient propagates invalid_slot errors for out-of-range slot 11");

                Volatile.Write(ref simulateUnsupported, true);
                var unsupMixer = await client.GetAudioMixerAsync();
                var unsupList = await client.GetQuickSaveListAsync();
                var unsupSave = await client.QuickSaveAsync(1);
                check(unsupMixer is not null && !unsupMixer.Supported &&
                      unsupList is not null && !unsupList.Supported && unsupList.MaxSlots == 0 && unsupList.Slots.Count == 0 &&
                      unsupSave is not null && !unsupSave.Ok && unsupSave.Error == "unsupported",
                    "Unsupported engine responses decode cleanly without errors");
                Volatile.Write(ref simulateUnsupported, false);

                Volatile.Write(ref simulateTopLevelError, true);
                check(await client.GetAudioMixerAsync() is null &&
                      await client.QuickSaveAsync(1) is null,
                    "Top-level mailbox errors return null");
                Volatile.Write(ref simulateTopLevelError, false);
            }

            // Verify 12s timeoutOverride extends the polling deadline beyond a short default client timeout.
            Volatile.Write(ref quickLoadDelayMs, 450);
            using (var shortTimeoutClient = new RuntimeControlClient(ipcDir, TimeSpan.FromMilliseconds(250)))
            {
                var delayedLoad = await shortTimeoutClient.QuickLoadAsync(1);
                check(delayedLoad is not null && delayedLoad.Ok && delayedLoad.Slot == 1,
                    "RuntimeControlClient.QuickLoadAsync extends polling deadline beyond default timeout");
            }
            Volatile.Write(ref quickLoadDelayMs, 0);
        }
        finally
        {
            cts.Cancel();
            try { await workerTask; } catch { }
        }
    }

    private static bool WriteResponseAtomic(string targetPath, string content)
    {
        string tmpPath = $"{targetPath}.test.tmp";
        byte[] bytes = Encoding.UTF8.GetBytes(content);
        using (var fs = new FileStream(tmpPath, FileMode.Create, FileAccess.Write, FileShare.ReadWrite | FileShare.Delete))
        {
            fs.Write(bytes, 0, bytes.Length);
            fs.Flush();
        }
        const int maxAttempts = 20;
        for (int attempt = 0; attempt < maxAttempts; attempt++)
        {
            try
            {
                File.Move(tmpPath, targetPath, overwrite: true);
                return true;
            }
            catch (Exception ex) when ((ex is IOException or UnauthorizedAccessException) && attempt < maxAttempts - 1)
            {
                Thread.Sleep(attempt < 5 ? 5 : attempt < 12 ? 10 : 15);
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
            {
                break;
            }
        }
        try { File.Delete(tmpPath); } catch { }
        return false;
    }

    internal static async Task RunAsync(string root, Action<bool, string> check)
    {
        // 1. Live UI Scale (op="scale") with clamping [75..160] / [75..300]
        string s4Ipc = Directory.CreateDirectory(Path.Combine(root, "ipc-scale")).FullName;
        int lastFont = 0;
        int lastScrollbar = 0;
        using (var cts = new CancellationTokenSource(TimeSpan.FromSeconds(10)))
        {
            var worker = RunMailboxWorkerAsync(s4Ipc, (op, r, id) =>
            {
                if (op == "scale")
                {
                    lastFont = r.GetProperty("font").GetInt32();
                    lastScrollbar = r.GetProperty("scrollbar").GetInt32();
                    return new { id, value = true };
                }
                return new { id, error = "Unsupported" };
            }, cts.Token);

            using var client = new RuntimeControlClient(s4Ipc, TimeSpan.FromSeconds(2));
            bool ok1 = await client.SetUiScaleAsync(125, 180);
            check(ok1 && lastFont == 125 && lastScrollbar == 180,
                "RuntimeControlClient.SetUiScaleAsync delivers op=\"scale\" font and scrollbar values");

            bool okLow = await client.SetUiScaleAsync(10, 20);
            check(okLow && lastFont == 75 && lastScrollbar == 75,
                "RuntimeControlClient.SetUiScaleAsync clamps low values to (75, 75)");

            bool okHigh = await client.SetUiScaleAsync(999, 999);
            check(okHigh && lastFont == 160 && lastScrollbar == 300,
                "RuntimeControlClient.SetUiScaleAsync clamps high values to (160, 300)");

            await cts.CancelAsync();
            try { await worker; } catch { }
        }

        // 2. System 3.5 speed, Ctrl-skip, font scale, and getControls IPC
        string s35Ipc = Directory.CreateDirectory(Path.Combine(root, "ipc-s35")).FullName;
        int s35Speed = 100;
        bool s35Skip = false;
        int s35FontScale = 100;
        using (var cts = new CancellationTokenSource(TimeSpan.FromSeconds(10)))
        {
            var worker = RunMailboxWorkerAsync(s35Ipc, (op, r, id) => op switch
            {
                "speed" => new { id, value = s35Speed = r.GetProperty("speed").GetInt32() },
                "skip" => new { id, value = s35Skip = r.GetProperty("enabled").GetBoolean() },
                "scale" => new { id, value = true, font = s35FontScale = RuntimeControlClient.ClampFontScale(r.GetProperty("font").GetInt32()) },
                "getControls" => new { id, engine = "system35", game = "escalayer", speed = s35Speed, skip = s35Skip, movieActive = false, movieSeq = 0 },
                _ => new { id, error = "Unsupported" },
            }, cts.Token);

            using var client = new RuntimeControlClient(s35Ipc, TimeSpan.FromSeconds(2));
            int? appliedSpeed = await client.SetSpeedAsync(200);
            bool? appliedSkip = await client.SetCtrlSkipAsync(true);
            bool appliedScale = await client.SetUiScaleAsync(130, 100);
            RuntimeControlsState? controls = await client.GetControlsAsync();
            check(appliedSpeed == 200 && appliedSkip == true && appliedScale && s35FontScale == 130 &&
                  controls is { Engine: "system35", GameId: "escalayer", SpeedPercent: 200, CtrlSkipEnabled: true, MovieActive: false },
                "System 3.5 RuntimeControlClient supports live speed, Ctrl-skip, font scale, and getControls");

            await cts.CancelAsync();
            try { await worker; } catch { }
        }

        // 3. System 3 live modifier gameID lock IPC
        string s3Ipc = Directory.CreateDirectory(Path.Combine(root, "ipc-s3")).FullName;
        int s3Locks = 0;
        string? s3ObservedGameId = null;
        using (var cts = new CancellationTokenSource(TimeSpan.FromSeconds(10)))
        {
            var worker = RunMailboxWorkerAsync(s3Ipc, (op, r, id) => op switch
            {
                "setGameLocks" => SetS3(r, id),
                "getGameLocks" => new { id, value = s3Locks },
                _ => new { id, error = "Unsupported" },
            }, cts.Token);

            object SetS3(JsonElement r, string id)
            {
                s3ObservedGameId = r.GetProperty("gameID").GetString();
                s3Locks = r.GetProperty("mask").GetInt32();
                return new { id, value = s3Locks };
            }

            using var client = new RuntimeControlClient(s3Ipc, TimeSpan.FromSeconds(2));
            int? setMask = await client.SetGameLocksAsync("rance41", 0b11);
            int? readMask = await client.GetGameLocksAsync("rance41");
            check(setMask == 3 && readMask == 3 && s3ObservedGameId == "rance41",
                "System 3 RuntimeControlClient sends gameID and reads/writes live lock mask");

            await cts.CancelAsync();
            try { await worker; } catch { }
        }

        // 4. Clean Screenshot naming, directory fallback, IPC protocol, and RuntimeSessionManager across all 3 engines
        var fixedTimestamp = new DateTimeOffset(2026, 12, 15, 18, 30, 45, 123, TimeSpan.Zero);
        check(RuntimeControlClient.GetScreenshotExtension(GameEngine.System4) == ".png" &&
              RuntimeControlClient.GetScreenshotExtension(GameEngine.System35) == ".png" &&
              RuntimeControlClient.GetScreenshotExtension(GameEngine.System3) == ".png",
            "Screenshot extension selects unified .png across System 4, System 3.5, and System 3");

        check(RuntimeControlClient.BuildScreenshotFileName("Rance 10: Kessen / Act?", GameEngine.System4, fixedTimestamp) ==
              "AliceHub_Rance_10_Kessen_Act_20261215_183045_123.png" &&
              RuntimeControlClient.BuildScreenshotFileName("鬼畜王ランス", GameEngine.System35, fixedTimestamp) ==
              "AliceHub_鬼畜王ランス_20261215_183045_123.png" &&
              RuntimeControlClient.BuildScreenshotFileName("CON", GameEngine.System3, fixedTimestamp) ==
              "AliceHub_Game_20261215_183045_123.png",
            "BuildScreenshotFileName sanitizes titles, preserves Unicode, handles reserved names, and formats timestamps with .png");

        string shotDataRoot = Path.Combine(root, "shot-data");
        string shotPictures = Path.Combine(root, "shot-pictures");
        string blockedPictures = Path.Combine(root, "shot-pictures-blocked");
        Directory.CreateDirectory(shotPictures);
        File.WriteAllText(blockedPictures, "blocking file");

        string preferredShotPath = RuntimeControlClient.PickScreenshotFilePath(
            "Rance X", GameEngine.System4, shotDataRoot, fixedTimestamp, preferredPicturesDir: shotPictures);
        string fallbackEmptyPath = RuntimeControlClient.PickScreenshotFilePath(
            "Kichikuou", GameEngine.System35, shotDataRoot, fixedTimestamp, preferredPicturesDir: "");
        string fallbackBlockedPath = RuntimeControlClient.PickScreenshotFilePath(
            "Rance 1", GameEngine.System3, shotDataRoot, fixedTimestamp, preferredPicturesDir: blockedPictures);
        check(Path.GetDirectoryName(preferredShotPath) == Path.Combine(shotPictures, "AliceHub") &&
              Directory.Exists(Path.Combine(shotPictures, "AliceHub")) &&
              preferredShotPath.EndsWith(".png", StringComparison.Ordinal) &&
              Path.GetDirectoryName(fallbackEmptyPath) == Path.Combine(shotDataRoot, "screenshots") &&
              fallbackEmptyPath.EndsWith(".png", StringComparison.Ordinal) &&
              Path.GetDirectoryName(fallbackBlockedPath) == Path.Combine(shotDataRoot, "screenshots") &&
              fallbackBlockedPath.EndsWith(".png", StringComparison.Ordinal),
            "PickScreenshotFilePath prefers Pictures/AliceHub and falls back to <dataRoot>/screenshots with .png for all engines");

        string shotIpc = Directory.CreateDirectory(Path.Combine(root, "ipc-screenshot")).FullName;
        string? observedShotPath = null;
        double observedShotTtl = 0;
        int shotMode = 0; // 0=ok, 1=inner error, 2=top-level error
        using (var cts = new CancellationTokenSource(TimeSpan.FromSeconds(10)))
        {
            var worker = RunMailboxWorkerAsync(shotIpc, (op, r, id) =>
            {
                if (op == "screenshot")
                {
                    observedShotPath = r.TryGetProperty("path", out var p) ? p.GetString() : null;
                    if (r.TryGetProperty("expires", out var exp) && exp.TryGetDouble(out double expSec))
                        observedShotTtl = expSec - (DateTimeOffset.UtcNow.ToUnixTimeMilliseconds() / 1000.0);
                    int mode = Volatile.Read(ref shotMode);
                    if (mode == 2)
                        return new { id, error = "Missing path" };
                    if (mode == 1)
                        return new { id, json = JsonSerializer.Serialize(new { ok = false, error = "capture_failed" }) };
                    return new { id, json = JsonSerializer.Serialize(new { ok = true, path = observedShotPath }) };
                }
                return new { id, error = "Unsupported" };
            }, cts.Token);

            using var client = new RuntimeControlClient(shotIpc, TimeSpan.FromSeconds(2));
            string samplePath = Path.Combine(shotPictures, "AliceHub", "sample.png");
            ScreenshotResult shotOk = await client.TakeScreenshotAsync(samplePath);
            check(shotOk.Ok && shotOk.Path == samplePath && string.IsNullOrEmpty(shotOk.Error) &&
                  observedShotPath == samplePath && observedShotTtl is >= 7.5 and <= 12.5,
                "RuntimeControlClient.TakeScreenshotAsync sends op=\"screenshot\" with path and parses success payload");

            Volatile.Write(ref shotMode, 1);
            ScreenshotResult shotFail = await client.TakeScreenshotAsync(samplePath);
            check(!shotFail.Ok && string.IsNullOrEmpty(shotFail.Path) && shotFail.Error == "capture_failed",
                "RuntimeControlClient.TakeScreenshotAsync parses inner failure payload");

            Volatile.Write(ref shotMode, 2);
            ScreenshotResult shotTopErr = await client.TakeScreenshotAsync(samplePath);
            check(!shotTopErr.Ok && string.IsNullOrEmpty(shotTopErr.Path) && shotTopErr.Error == "Missing path",
                "RuntimeControlClient.TakeScreenshotAsync propagates top-level mailbox errors");

            ScreenshotResult shotBlank = await client.TakeScreenshotAsync("   ");
            check(!shotBlank.Ok && shotBlank.Error == "invalid_path",
                "RuntimeControlClient.TakeScreenshotAsync rejects blank output paths");

            // RuntimeGameSession + RuntimeSessionManager across System 4 (.png), System 3.5 (.png), System 3 (.png)
            Volatile.Write(ref shotMode, 0);
            var manager = new RuntimeSessionManager();
            ScreenshotResult noSessionRes = await manager.TakeCleanScreenshotAsync();
            check(!noSessionRes.Ok && noSessionRes.Error == "no_active_session",
                "RuntimeSessionManager.TakeCleanScreenshotAsync reports no_active_session when idle");

            foreach (var (eng, expectedExt) in new[]
            {
                (GameEngine.System4, ".png"),
                (GameEngine.System35, ".png"),
                (GameEngine.System3, ".png"),
            })
            {
                string engDataRoot = Path.Combine(root, $"shot-session-{eng}");
                string engIpc = Directory.CreateDirectory(Path.Combine(root, $"shot-session-ipc-{eng}")).FullName;
                string? capturedPath = null;
                bool parentExistedAtIpc = false;
                using var engCts = new CancellationTokenSource(TimeSpan.FromSeconds(10));
                var engWorker = RunMailboxWorkerAsync(engIpc, (op, r, id) =>
                {
                    if (op == "screenshot")
                    {
                        capturedPath = r.GetProperty("path").GetString();
                        string? dir = capturedPath is not null ? Path.GetDirectoryName(capturedPath) : null;
                        parentExistedAtIpc = !string.IsNullOrEmpty(dir) && Directory.Exists(dir);
                        return new { id, json = JsonSerializer.Serialize(new { ok = true, path = capturedPath }) };
                    }
                    return new { id, error = "Unsupported" };
                }, engCts.Token);

                using var session = new RuntimeGameSession(
                    launchId: $"launch-{eng}",
                    instanceId: $"inst-{eng}",
                    game: new GameEntry { Id = eng.ToString(), Title = $"Title {eng}", FolderPath = engDataRoot, Engine = eng },
                    dataRoot: engDataRoot,
                    ipcDirectory: engIpc,
                    modifierConfigPath: Path.Combine(engDataRoot, "mod.json"),
                    preferences: new RuntimeControlPreferences(),
                    process: null);

                ScreenshotResult res = await session.TakeCleanScreenshotAsync(preferredPicturesDir: "");
                check(res.Ok && parentExistedAtIpc &&
                      res.Path == capturedPath &&
                      session.LastScreenshotPath == capturedPath &&
                      res.Path.StartsWith(Path.Combine(engDataRoot, "screenshots"), StringComparison.Ordinal) &&
                      Path.GetFileName(res.Path).StartsWith($"AliceHub_Title_{eng}_", StringComparison.Ordinal) &&
                      res.Path.EndsWith(expectedExt, StringComparison.Ordinal),
                    $"RuntimeGameSession.TakeCleanScreenshotAsync creates parent dir, tracks LastScreenshotPath, and writes {expectedExt} for {eng}");

                File.WriteAllBytes(res.Path, new byte[] { 0x89, (byte)'P', (byte)'N', (byte)'G' });
                string revealArgs = session.BuildOpenScreenshotsArguments(preferredPicturesDir: "");
                string revealDir = session.GetScreenshotsDirectory(preferredPicturesDir: "");
                check(revealDir == Path.Combine(engDataRoot, "screenshots") &&
                      revealArgs == $"/select,\"{Path.GetFullPath(res.Path)}\"",
                    $"RuntimeGameSession builds Explorer /select arguments when captured PNG exists for {eng}");

                await engCts.CancelAsync();
                try { await engWorker; } catch { }
            }

            // Open Screenshots Folder & Explorer reveal helpers (existing file, deleted/missing file, directory path, Pictures vs fallback)
            string revealDataRoot = Path.Combine(root, "reveal-data");
            string revealPicsRoot = Directory.CreateDirectory(Path.Combine(root, "reveal-pictures")).FullName;
            string customShotDir = Directory.CreateDirectory(Path.Combine(root, "custom-shots")).FullName;
            string existingShotFile = Path.Combine(customShotDir, "AliceHub_Rance_X_20261215.png");
            File.WriteAllBytes(existingShotFile, new byte[] { 0x89, (byte)'P', (byte)'N', (byte)'G' });
            string missingShotFile = Path.Combine(customShotDir, "deleted_shot.png");

            string folderForExisting = RuntimeControlClient.ResolveScreenshotsFolderToOpen(revealDataRoot, existingShotFile, revealPicsRoot);
            string argsForExisting = RuntimeControlClient.BuildExplorerRevealArguments(revealDataRoot, existingShotFile, revealPicsRoot);
            string folderForMissing = RuntimeControlClient.ResolveScreenshotsFolderToOpen(revealDataRoot, missingShotFile, revealPicsRoot);
            string argsForMissing = RuntimeControlClient.BuildExplorerRevealArguments(revealDataRoot, missingShotFile, revealPicsRoot);
            string folderForFallback = RuntimeControlClient.ResolveScreenshotsFolderToOpen(revealDataRoot, lastScreenshotPath: null, preferredPicturesDir: "");
            string argsForFallback = RuntimeControlClient.BuildExplorerRevealArguments(revealDataRoot, lastScreenshotPath: customShotDir, preferredPicturesDir: "");
            string expectedPicsAliceHub = Path.Combine(revealPicsRoot, "AliceHub");
            string expectedDataFallback = Path.Combine(revealDataRoot, "screenshots");

            check(folderForExisting == Path.GetFullPath(customShotDir) &&
                  argsForExisting == $"/select,\"{Path.GetFullPath(existingShotFile)}\"" &&
                  folderForMissing == expectedPicsAliceHub &&
                  Directory.Exists(expectedPicsAliceHub) &&
                  argsForMissing == $"\"{expectedPicsAliceHub}\"" &&
                  folderForFallback == expectedDataFallback &&
                  Directory.Exists(expectedDataFallback) &&
                  argsForFallback == $"\"{expectedDataFallback}\"",
                "ResolveScreenshotsFolderToOpen and BuildExplorerRevealArguments select existing PNGs and fall back to creating/opening the screenshots directory");

            // ArgumentList-based Explorer reveal helpers (no shell quoting/concatenation)
            IReadOnlyList<string> listForExistingPath = RuntimeControlClient.BuildExplorerRevealArgumentList(existingShotFile);
            IReadOnlyList<string> listForDirPath = RuntimeControlClient.BuildExplorerRevealArgumentList(customShotDir);
            IReadOnlyList<string> listForMissingParent = RuntimeControlClient.BuildExplorerRevealArgumentList(missingShotFile);
            IReadOnlyList<string> listForEmptyPath = RuntimeControlClient.BuildExplorerRevealArgumentList("   ");
            IReadOnlyList<string> listForExistingCtx = RuntimeControlClient.BuildExplorerRevealArgumentList(revealDataRoot, existingShotFile, revealPicsRoot);
            IReadOnlyList<string> listForMissingCtx = RuntimeControlClient.BuildExplorerRevealArgumentList(revealDataRoot, missingShotFile, revealPicsRoot);
            IReadOnlyList<string> listForFallbackCtx = RuntimeControlClient.BuildExplorerRevealArgumentList(revealDataRoot, customShotDir, preferredPicturesDir: "");
            check(listForExistingPath.SequenceEqual(new[] { "/select,", Path.GetFullPath(existingShotFile) }) &&
                  listForDirPath.SequenceEqual(new[] { Path.GetFullPath(customShotDir) }) &&
                  listForMissingParent.SequenceEqual(new[] { Path.GetFullPath(customShotDir) }) &&
                  listForEmptyPath.Count == 0 &&
                  listForExistingCtx.SequenceEqual(new[] { "/select,", Path.GetFullPath(existingShotFile) }) &&
                  listForMissingCtx.SequenceEqual(new[] { expectedPicsAliceHub }) &&
                  listForFallbackCtx.SequenceEqual(new[] { expectedDataFallback }),
                "BuildExplorerRevealArgumentList emits structured /select, and directory arguments for both path and screenshots-context overloads");

            // External URL scheme validation (http/https only; rejects shell/file/script/relative inputs)
            bool okHttps = EngineLauncher.TryValidateExternalUrl("https://github.com/alicesoft/AliceHub/releases", out Uri? httpsUri);
            bool okHttp = EngineLauncher.TryValidateExternalUrl("  http://example.com/path?a=1#frag  ", out Uri? httpUri);
            bool okUpper = EngineLauncher.TryValidateExternalUrl("HTTPS://dlsite.com/maniax/", out Uri? upperUri);
            bool badFile = EngineLauncher.TryValidateExternalUrl("file:///C:/Windows/System32/calc.exe", out Uri? u1);
            bool badJs = EngineLauncher.TryValidateExternalUrl("javascript:alert(1)", out Uri? u2);
            bool badCmd = EngineLauncher.TryValidateExternalUrl("cmd.exe", out Uri? u3);
            bool badCmdArgs = EngineLauncher.TryValidateExternalUrl("cmd.exe /c calc", out Uri? u4);
            bool badRel = EngineLauncher.TryValidateExternalUrl("/relative/path", out Uri? u5);
            bool badRel2 = EngineLauncher.TryValidateExternalUrl("relative/page.html", out Uri? u6);
            bool badEmpty = EngineLauncher.TryValidateExternalUrl("", out Uri? u7);
            bool badNull = EngineLauncher.TryValidateExternalUrl(null, out Uri? u8);
            bool badMsdt = EngineLauncher.TryValidateExternalUrl("ms-msdt:/id PCWDiagnostic", out Uri? u9);
            bool badFtp = EngineLauncher.TryValidateExternalUrl("ftp://example.com/file.zip", out Uri? u10);
            check(okHttps && httpsUri is not null && httpsUri.AbsoluteUri == "https://github.com/alicesoft/AliceHub/releases" &&
                  okHttp && httpUri is not null && httpUri.Scheme == Uri.UriSchemeHttp &&
                  okUpper && upperUri is not null && upperUri.Scheme == Uri.UriSchemeHttps &&
                  !badFile && u1 is null &&
                  !badJs && u2 is null &&
                  !badCmd && u3 is null &&
                  !badCmdArgs && u4 is null &&
                  !badRel && u5 is null &&
                  !badRel2 && u6 is null &&
                  !badEmpty && u7 is null &&
                  !badNull && u8 is null &&
                  !badMsdt && u9 is null &&
                  !badFtp && u10 is null,
                "EngineLauncher.TryValidateExternalUrl allows http/https and rejects file://, javascript:, cmd.exe, relative paths, and empty values");

            await cts.CancelAsync();
            try { await worker; } catch { }
        }

        // 5. System 4 & System 3.5 Live Upscaling Hot-Reload (op="setUpscaler") via Client, Session, and SessionManager (System 3 rejected)
        string upIpc = Directory.CreateDirectory(Path.Combine(root, "ipc-upscaler")).FullName;
        int observedUpCount = 0;
        string? observedUpMode = null;
        int observedUpStrength = -1;
        int observedUpDeblur = -1;
        int observedUpEdge = -1;
        int observedUpSoftness = -1;
        int observedUpAntiRing = -1;
        int observedUpVibrance = -999;
        int observedUpGamma = -1;
        int observedUpMinScale = -1;
        bool observedHasTuningFields = false;
        using (var cts = new CancellationTokenSource(TimeSpan.FromSeconds(10)))
        {
            var worker = RunMailboxWorkerAsync(upIpc, (op, r, id) =>
            {
                if (op == "setUpscaler")
                {
                    observedUpCount++;
                    observedUpMode = r.TryGetProperty("mode", out var m) ? m.GetString() : null;
                    observedUpStrength = r.TryGetProperty("strength", out var st) ? st.GetInt32() : -1;
                    observedUpDeblur = r.TryGetProperty("deblur", out var db) ? db.GetInt32() : -1;
                    observedUpEdge = r.TryGetProperty("edgeThreshold", out var ed) ? ed.GetInt32() : -1;
                    observedUpSoftness = r.TryGetProperty("softness", out var sf) ? sf.GetInt32() : -1;
                    observedUpAntiRing = r.TryGetProperty("antiRing", out var ar) ? ar.GetInt32() : -1;
                    observedUpVibrance = r.TryGetProperty("vibrance", out var vb) ? vb.GetInt32() : -999;
                    observedUpGamma = r.TryGetProperty("gamma", out var gm) ? gm.GetInt32() : -1;
                    observedUpMinScale = r.TryGetProperty("minScale", out var ms) ? ms.GetInt32() : -1;
                    observedHasTuningFields = r.TryGetProperty("strength", out _) || r.TryGetProperty("gamma", out _);
                    return new { id, value = true };
                }
                return new { id, error = "Unsupported" };
            }, cts.Token);

            using var client = new RuntimeControlClient(upIpc, TimeSpan.FromSeconds(2));
            var animeCfg = new GameUpscalingConfig(GameUpscalingSettings.Anime4K, 130, 45, 20, 10, true, 15, 105, 140);
            bool okAnime = await client.SetUpscalerAsync(animeCfg);
            check(okAnime &&
                  observedUpMode == "anime4k" &&
                  observedUpStrength == 130 &&
                  observedUpDeblur == 45 &&
                  observedUpEdge == 20 &&
                  observedUpSoftness == 10 &&
                  observedUpAntiRing == 1 &&
                  observedUpVibrance == 15 &&
                  observedUpGamma == 105 &&
                  observedUpMinScale == 140,
                "RuntimeControlClient.SetUpscalerAsync sends op=\"setUpscaler\" with mode and full tuning fields");

            bool okDefault = await client.SetUpscalerAsync(GameUpscalingConfig.Default);
            check(okDefault && observedUpMode == "default" && !observedHasTuningFields,
                "RuntimeControlClient.SetUpscalerAsync sends mode=\"default\" cleanly without tuning overrides");

            string upDataRoot = Path.Combine(root, "up-session-data");
            string upGameDir = Directory.CreateDirectory(Path.Combine(upDataRoot, "games", "RanceX")).FullName;
            string upS35GameDir = Directory.CreateDirectory(Path.Combine(upDataRoot, "games", "Kichikuou")).FullName;
            string upS3GameDir = Directory.CreateDirectory(Path.Combine(upDataRoot, "games", "AliceYakata3")).FullName;
            var upGame = new GameEntry { Id = "RanceX", Title = "Rance X", FolderPath = upGameDir, Engine = GameEngine.System4 };
            var s35UpGame = new GameEntry { Id = "Kichikuou", Title = "Kichikuou", FolderPath = upS35GameDir, Engine = GameEngine.System35 };
            var s3UpGame = new GameEntry { Id = "AliceYakata3", Title = "AliceYakata3", FolderPath = upS3GameDir, Engine = GameEngine.System3 };
            string upInstId = RuntimeInstanceIdentity.ComputeInstanceId(upGame, upDataRoot);
            string upS35InstId = RuntimeInstanceIdentity.ComputeInstanceId(s35UpGame, upDataRoot);
            string upS3InstId = RuntimeInstanceIdentity.ComputeInstanceId(s3UpGame, upDataRoot);
            var upManager = new RuntimeSessionManager();
            using var upSession = new RuntimeGameSession(
                launchId: "launch-up-s4",
                instanceId: upInstId,
                game: upGame,
                dataRoot: upDataRoot,
                ipcDirectory: upIpc,
                modifierConfigPath: Path.Combine(upDataRoot, "mod.json"),
                preferences: new RuntimeControlPreferences(),
                process: null);
            using var upSession35 = new RuntimeGameSession(
                launchId: "launch-up-s35",
                instanceId: upS35InstId,
                game: s35UpGame,
                dataRoot: upDataRoot,
                ipcDirectory: upIpc,
                modifierConfigPath: Path.Combine(upDataRoot, "mod-s35.json"),
                preferences: new RuntimeControlPreferences(),
                process: null);
            using var upSession3 = new RuntimeGameSession(
                launchId: "launch-up-s3",
                instanceId: upS3InstId,
                game: s3UpGame,
                dataRoot: upDataRoot,
                ipcDirectory: upIpc,
                modifierConfigPath: Path.Combine(upDataRoot, "mod-s3.json"),
                preferences: new RuntimeControlPreferences(),
                process: null);
            upManager.RegisterSession(upSession);
            upManager.RegisterSession(upSession35);
            upManager.RegisterSession(upSession3);

            var fsrCfg = new GameUpscalingConfig(GameUpscalingSettings.Fsr, 95, 0, 15, 5, false, -10, 110, 120);
            bool mgrApplied = await upManager.TryApplyUpscalerForGameAsync(upGame, upDataRoot, fsrCfg);
            check(mgrApplied &&
                  observedUpMode == "fsr" &&
                  observedUpStrength == 95 &&
                  observedUpDeblur == -1 &&
                  observedUpEdge == 15 &&
                  observedUpSoftness == 5 &&
                  observedUpAntiRing == 0 &&
                  observedUpVibrance == -10 &&
                  observedUpGamma == 110 &&
                  observedUpMinScale == 120,
                "RuntimeSessionManager.TryApplyUpscalerForGameAsync hot-reloads running System 4 sessions with full upscaler payload");

            var s35AnimeCfg = new GameUpscalingConfig(GameUpscalingSettings.Anime4K, 125, 35, 25, 15, true, 10, 105, 130);
            bool mgrAppliedS35 = await upManager.TryApplyUpscalerForGameAsync(s35UpGame, upDataRoot, s35AnimeCfg);
            check(mgrAppliedS35 &&
                  observedUpMode == "anime4k" &&
                  observedUpStrength == 125 &&
                  observedUpDeblur == 35 &&
                  observedUpEdge == 25 &&
                  observedUpSoftness == 15 &&
                  observedUpAntiRing == 1 &&
                  observedUpVibrance == 10 &&
                  observedUpGamma == 105 &&
                  observedUpMinScale == 130,
                "RuntimeSessionManager.TryApplyUpscalerForGameAsync hot-reloads running System 3.5 sessions with full upscaler payload");

            int countBeforeS3 = observedUpCount;
            bool mgrRejectedS3 = await upManager.TryApplyUpscalerForGameAsync(s3UpGame, upDataRoot, fsrCfg);
            bool directRejectedS3 = await upSession3.SetUpscalerAsync(fsrCfg);
            check(!mgrRejectedS3 && !directRejectedS3 && observedUpCount == countBeforeS3,
                "RuntimeSessionManager.TryApplyUpscalerForGameAsync and RuntimeGameSession.SetUpscalerAsync still reject System 3 sessions");

            await cts.CancelAsync();
            try { await worker; } catch { }
        }
    }

    private static RuntimeGameSession CreateDummySession(string root, GameEngine engine) =>
        new(
            launchId: $"test-{engine}",
            instanceId: $"inst-{engine}",
            game: new GameEntry { Id = engine.ToString(), Title = engine.ToString(), FolderPath = root, Engine = engine },
            dataRoot: root,
            ipcDirectory: string.Empty,
            modifierConfigPath: Path.Combine(root, $"{engine}-mod.json"),
            preferences: new RuntimeControlPreferences(),
            process: null);

    private static Task RunMailboxWorkerAsync(
        string ipcDir,
        Func<string, JsonElement, string, object> handle,
        CancellationToken ct) => Task.Run(async () =>
    {
        string reqPath = Path.Combine(ipcDir, RuntimeControlClient.RequestFileName);
        string respPath = Path.Combine(ipcDir, RuntimeControlClient.ResponseFileName);
        string? lastId = null;
        while (!ct.IsCancellationRequested)
        {
            if (File.Exists(reqPath))
            {
                try
                {
                    string raw;
                    using (var fs = new FileStream(reqPath, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete))
                    using (var sr = new StreamReader(fs, Encoding.UTF8))
                        raw = sr.ReadToEnd();
                    using var doc = JsonDocument.Parse(raw);
                    var r = doc.RootElement;
                    string id = r.GetProperty("id").GetString() ?? "";
                    string op = r.GetProperty("op").GetString() ?? "";
                    if (!string.IsNullOrEmpty(id) && id != lastId)
                    {
                        object reply = handle(op, r, id);
                        string respJson = JsonSerializer.Serialize(reply);
                        if (WriteResponseAtomic(respPath, respJson))
                            lastId = id;
                    }
                }
                catch
                {
                    // Retry on concurrent write or cancellation.
                }
            }
            try { await Task.Delay(10, ct); }
            catch (OperationCanceledException) { break; }
        }
    }, CancellationToken.None);
}
