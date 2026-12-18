using System.Globalization;
using AliceHub.Core;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;

namespace AliceHub.WinUI.Pages;

internal static class GameUpscalingDialog
{
    public static string FormatShortSummary(GameUpscalingConfig config, string lang)
    {
        GameUpscalingConfig n = config.Normalized();
        string modeLabel = FormatModeLabel(n.Mode, lang);
        return n.Mode switch
        {
            GameUpscalingSettings.Anime4K when n.Deblur > 0 => $"{modeLabel} {n.Strength}% · +{n.Deblur}%",
            GameUpscalingSettings.Anime4K => $"{modeLabel} {n.Strength}%",
            GameUpscalingSettings.Fsr or GameUpscalingSettings.Cas or GameUpscalingSettings.Xbrz => $"{modeLabel} {n.Strength}%",
            GameUpscalingSettings.Lanczos or GameUpscalingSettings.CatmullRom when n.Strength > 0 => $"{modeLabel} +{n.Strength}%",
            GameUpscalingSettings.SharpBilinear => $"{modeLabel} {n.Softness}%",
            _ => modeLabel,
        };
    }

    public static string FormatModeLabel(string mode, string lang) => GameUpscalingSettings.NormalizeMode(mode) switch
    {
        GameUpscalingSettings.Anime4K => "Anime4K",
        GameUpscalingSettings.Fsr => "AMD FSR 1.0",
        GameUpscalingSettings.Cas => "FidelityFX CAS",
        GameUpscalingSettings.Lanczos => "Lanczos",
        GameUpscalingSettings.CatmullRom => "Catmull-Rom",
        GameUpscalingSettings.Xbrz => Strings.T(lang, "xBR 矢量化", "xBR Vector", "xBR ベクター"),
        GameUpscalingSettings.SharpBilinear => Strings.T(lang, "锐利像素", "Sharp Bilinear", "シャープバイリニア"),
        GameUpscalingSettings.Nearest => Strings.T(lang, "最近邻", "Nearest Neighbor", "最近傍補間"),
        _ => Strings.T(lang, "默认", "Default", "既定"),
    };

    private static string FormatModeDescription(string mode, string lang) => GameUpscalingSettings.NormalizeMode(mode) switch
    {
        GameUpscalingSettings.Anime4K => Strings.T(lang,
            "面向二次元立绘与 CG 的边缘重建超分，强化线条轮廓与清晰度。",
            "Edge-aware DoG line reconstruction tuned for anime sprites, CGs and cel shading.",
            "立ち絵・CG 向けのエッジ再構成アップスケーリング。線画をくっきり整えます。"),
        GameUpscalingSettings.Fsr => Strings.T(lang,
            "边缘自适应空间超分（EASU）配合 RCAS 锐化，适合高倍率高清放大。",
            "Edge-adaptive spatial upsampling (EASU) with integrated RCAS sharpening for crisp high-res CGs.",
            "エッジ適応型の空間超解像（EASU）と RCAS シャープ化を組み合わせた高倍率向け拡大。"),
        GameUpscalingSettings.Cas => Strings.T(lang,
            "轻量级对比度自适应锐化，有效提升对话框文字与背景细节锐度。",
            "Lightweight contrast-adaptive sharpening that clarifies dialogue text and fine artwork.",
            "軽量なコントラスト適応シャープ化。テキストや細部の視認性を高めます。"),
        GameUpscalingSettings.Lanczos => Strings.T(lang,
            "4×4 Sinc 高精度重采样，兼顾色彩过渡自然与边缘轮廓还原。",
            "4x4 sinc resampling that preserves smooth gradients and crisp contours.",
            "4×4 Sinc 高精度リサンプリング。滑らかな階調と輪郭再現を両立します。"),
        GameUpscalingSettings.CatmullRom => Strings.T(lang,
            "4×4 双三次样条插值，渐变柔和且过冲极小，适合厚涂与渐变 CG。",
            "4x4 Catmull-Rom bicubic spline for silky gradients and painterly CGs with minimal ringing.",
            "4×4 Catmull-Rom バイキュービック補間。リンギングを抑えた滑らかな階調描写向け。"),
        GameUpscalingSettings.Xbrz => Strings.T(lang,
            "基于 YUV 感知色差的斜线边缘矢量化，显著抚平经典低分辨率立绘锯齿。",
            "Perceptual YUV diagonal edge vectorization that smooths jagged outlines on classic low-res art.",
            "YUV 色差ベースの斜線エッジ平滑化。低解像度ドット絵や旧作 CG のジャギーを軽減。"),
        GameUpscalingSettings.SharpBilinear => Strings.T(lang,
            "亚像素级锐利双线性缩放，在非整数倍屏幕上兼顾像素锐度与比例均匀。",
            "Subpixel-aware sharp scaling that keeps pixels crisp with uniform geometry on non-integer displays.",
            "サブピクセル単位のシャープ拡大。非整数倍画面でもドット形状を均一かつ鮮明に保ちます。"),
        GameUpscalingSettings.Nearest => Strings.T(lang,
            "保留原始像素硬边缘，适合原汁原味复古像素画风。",
            "Keeps hard pixel boundaries for raw retro visuals and pixel art.",
            "ピクセル境界をそのまま維持。原画のドット感をそのまま楽しみたい方向け。"),
        _ => Strings.T(lang,
            "引擎默认双线性缩放，无额外显卡或处理器开销。",
            "Engine default bilinear scaling with zero extra GPU/CPU overhead.",
            "エンジン標準のバイリニア拡大。追加負荷なしで描画します。"),
    };

    private static string FormatPresetLabel(string id, string lang) => id switch
    {
        "anime_balanced" => Strings.T(lang, "动漫均衡", "Anime Balanced", "アニメ標準"),
        "anime_crisp" => Strings.T(lang, "线条极清", "Crisp Lines", "線画くっきり"),
        "fsr_ultra" => Strings.T(lang, "FSR 超清", "FSR Ultra", "FSR 高精細"),
        "sharp_text" => Strings.T(lang, "锐利文字", "Sharp Text", "文字シャープ"),
        "soft_hd" => Strings.T(lang, "柔润高清", "Soft HD", "ソフト HD"),
        "pixel_vector" => Strings.T(lang, "像素矢量", "Pixel Vector", "ドットベクター"),
        "retro_sharp" => Strings.T(lang, "复古锐利", "Retro Sharp", "レトロシャープ"),
        _ => Strings.T(lang, "默认原画", "Original", "標準原画"),
    };

    public static async Task<bool> ShowAsync(GameEntry game, XamlRoot xamlRoot)
    {
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        string T(string zh, string en, string ja) => Strings.T(lang, zh, en, ja);

        GameUpscalingConfig working = GameUpscalingSettings.ReadConfig(App.Settings, game, App.DataRoot);
        bool suppressEvents = false;
        bool saved = false;

        var panel = new StackPanel { Spacing = 14, MinWidth = 440 };

        var headerRow = new Grid { ColumnSpacing = 10 };
        headerRow.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        headerRow.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        var engineBadge = new Border
        {
            Style = (Style)Application.Current.Resources["HubBadge"],
            HorizontalAlignment = HorizontalAlignment.Left,
            Child = new TextBlock { Text = game.EngineDisplayName },
        };
        var summaryText = new TextBlock
        {
            VerticalAlignment = VerticalAlignment.Center,
            Style = TryResourceStyle("BodyStrongTextBlockStyle"),
        };
        Grid.SetColumn(summaryText, 1);
        headerRow.Children.Add(engineBadge);
        headerRow.Children.Add(summaryText);
        panel.Children.Add(headerRow);

        // Quick scene presets (2 rows x 4 columns)
        panel.Children.Add(new TextBlock
        {
            Text = T("场景预设", "Scene Presets", "プリセット"),
            Style = TryResourceStyle("BodyStrongTextBlockStyle"),
        });
        var presetGrid = new Grid { ColumnSpacing = 8, RowSpacing = 8 };
        for (int c = 0; c < 4; c++)
            presetGrid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        presetGrid.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        presetGrid.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });

        var presetButtons = new List<(GameUpscalingPreset Preset, Button Button)>();
        for (int i = 0; i < GameUpscalingSettings.Presets.Count; i++)
        {
            GameUpscalingPreset preset = GameUpscalingSettings.Presets[i];
            var btn = new Button
            {
                Content = FormatPresetLabel(preset.Id, lang),
                HorizontalAlignment = HorizontalAlignment.Stretch,
            };
            Grid.SetRow(btn, i / 4);
            Grid.SetColumn(btn, i % 4);
            presetGrid.Children.Add(btn);
            presetButtons.Add((preset, btn));
        }
        panel.Children.Add(presetGrid);

        // Algorithm selector
        var modeCombo = new ComboBox
        {
            Header = T("超分算法", "Algorithm", "アルゴリズム"),
            HorizontalAlignment = HorizontalAlignment.Stretch,
        };
        foreach (string mode in GameUpscalingSettings.Options)
        {
            modeCombo.Items.Add(new ComboBoxItem
            {
                Tag = mode,
                Content = FormatModeLabel(mode, lang),
            });
        }
        var modeDescText = new TextBlock
        {
            TextWrapping = TextWrapping.Wrap,
            Style = TryResourceStyle("CaptionTextBlockStyle"),
        };
        panel.Children.Add(modeCombo);
        panel.Children.Add(modeDescText);

        // Algorithm fine-tuning container
        var tuningPanel = new StackPanel { Spacing = 12 };

        var strengthGroup = new StackPanel { Spacing = 4 };
        var strengthLabel = new TextBlock();
        var strengthSlider = new Slider { Minimum = 0, Maximum = 200, StepFrequency = 5 };
        AutomationProperties.SetName(strengthSlider, T("锐化增强强度", "Enhancement Strength", "シャープ強調強度"));
        strengthGroup.Children.Add(strengthLabel);
        strengthGroup.Children.Add(strengthSlider);
        strengthGroup.Children.Add(Caption(T(
            "控制边缘清晰度、锐化或矢量融合幅度（0%–200%）。",
            "Controls edge clarity, sharpening or vector blend intensity (0%–200%).",
            "輪郭の鮮鋭度やベクター補間の強調量を調整します（0%–200%）。")));
        tuningPanel.Children.Add(strengthGroup);

        var deblurGroup = new StackPanel { Spacing = 4 };
        var deblurLabel = new TextBlock();
        var deblurSlider = new Slider { Minimum = 0, Maximum = 100, StepFrequency = 5 };
        AutomationProperties.SetName(deblurSlider, T("边缘去模糊 / 线条收细", "Line Deblur & Thinning", "エッジ復元 / 線細化"));
        deblurGroup.Children.Add(deblurLabel);
        deblurGroup.Children.Add(deblurSlider);
        deblurGroup.Children.Add(Caption(T(
            "收紧 Anime4K 暗部描边与发丝模糊，同时保持色块柔和。",
            "Tightens soft dark outlines in Anime4K without crushing flat fills.",
            "Anime4K でぼやけた輪郭線を引き締め、色面の自然さを保ちます。")));
        tuningPanel.Children.Add(deblurGroup);

        var edgeGroup = new StackPanel { Spacing = 4 };
        var edgeLabel = new TextBlock();
        var edgeSlider = new Slider { Minimum = 0, Maximum = 100, StepFrequency = 5 };
        AutomationProperties.SetName(edgeSlider, T("边缘检测阈值 / 噪点抑制", "Edge Threshold & Denoise", "エッジ検出閾値 / ノイズ抑制"));
        edgeGroup.Children.Add(edgeLabel);
        edgeGroup.Children.Add(edgeSlider);
        edgeGroup.Children.Add(Caption(T(
            "忽略低于阈值的平滑渐变与杂色噪点，避免肤色起噪（0%–100%）。",
            "Ignores low-contrast noise and smooth gradients below this threshold (0%–100%).",
            "閾値未満の滑らかな階調やノイズを除外し、肌の荒れを抑えます（0%–100%）。")));
        tuningPanel.Children.Add(edgeGroup);

        var softnessGroup = new StackPanel { Spacing = 4 };
        var softnessLabel = new TextBlock();
        var softnessSlider = new Slider { Minimum = 0, Maximum = 100, StepFrequency = 5 };
        AutomationProperties.SetName(softnessSlider, T("画面柔和度 / 柔化混合", "Softness Blend", "ソフトブレンド / 柔らかさ"));
        softnessGroup.Children.Add(softnessLabel);
        softnessGroup.Children.Add(softnessSlider);
        softnessGroup.Children.Add(Caption(T(
            "适度混入平滑插值或放宽像素边界，减轻生硬感与抖动（0%–100%）。",
            "Blends gently toward bilinear or widens pixel transitions to reduce harshness (0%–100%).",
            "バイリニア成分を適度に混ぜ、硬さやちらつきを和らげます（0%–100%）。")));
        tuningPanel.Children.Add(softnessGroup);

        var antiRingGroup = new StackPanel { Spacing = 2 };
        var antiRingToggle = new ToggleSwitch
        {
            Header = T("抗振铃保护", "Anti-Ringing Clamp", "アンチリンギング保護"),
        };
        antiRingGroup.Children.Add(antiRingToggle);
        antiRingGroup.Children.Add(Caption(T(
            "限制局部亮度过冲，避免人物发丝与文字边缘出现白边光晕。",
            "Clamps local overshoot to prevent bright halos around hairlines and text.",
            "局所的な白飛び・黒潰れを抑え、髪や文字周囲の偽輪郭を防ぎます。")));
        tuningPanel.Children.Add(antiRingGroup);

        var minScaleGroup = new StackPanel { Spacing = 4 };
        var minScaleLabel = new TextBlock();
        var minScaleSlider = new Slider { Minimum = 100, Maximum = 200, StepFrequency = 5 };
        AutomationProperties.SetName(minScaleSlider, T("最低生效倍率", "Minimum Scale Threshold", "最小適用倍率"));
        minScaleGroup.Children.Add(minScaleLabel);
        minScaleGroup.Children.Add(minScaleSlider);
        minScaleGroup.Children.Add(Caption(T(
            "仅当实际显示尺寸超过原分辨率此倍率时才启用超分滤镜。",
            "Only activates when display output exceeds the native size by this factor.",
            "出力解像度が原画のこの倍率を超える場合のみ超解像を適用します。")));
        tuningPanel.Children.Add(minScaleGroup);

        // Color & Tone controls
        tuningPanel.Children.Add(new TextBlock
        {
            Text = T("色彩与明暗微调", "Color & Tone", "色彩・トーン調整"),
            Style = TryResourceStyle("BodyStrongTextBlockStyle"),
            Margin = new Thickness(0, 4, 0, 0),
        });

        var vibranceGroup = new StackPanel { Spacing = 4 };
        var vibranceLabel = new TextBlock();
        var vibranceSlider = new Slider { Minimum = -50, Maximum = 50, StepFrequency = 5 };
        AutomationProperties.SetName(vibranceSlider, T("色彩鲜艳度", "Color Vibrance", "自然な彩度"));
        vibranceGroup.Children.Add(vibranceLabel);
        vibranceGroup.Children.Add(vibranceSlider);
        vibranceGroup.Children.Add(Caption(T(
            "优先增强或柔和低饱和色彩，保护肤色不溢出（-50% 至 +50%）。",
            "Smart saturation that boosts or calms muted colors while protecting skin tones (-50% to +50%).",
            "肌色を保護しつつ、くすんだ色調を自然に補正します（-50%〜+50%）。")));
        tuningPanel.Children.Add(vibranceGroup);

        var gammaGroup = new StackPanel { Spacing = 4 };
        var gammaLabel = new TextBlock();
        var gammaSlider = new Slider { Minimum = 70, Maximum = 130, StepFrequency = 5 };
        AutomationProperties.SetName(gammaSlider, T("画面伽马", "Display Gamma", "表示ガンマ"));
        gammaGroup.Children.Add(gammaLabel);
        gammaGroup.Children.Add(gammaSlider);
        gammaGroup.Children.Add(Caption(T(
            "微调暗部提亮与整体层次感（0.70–1.30，1.00 为原画）。",
            "Adjusts shadow lift and midtone contrast (0.70–1.30; 1.00 = neutral).",
            "暗部の持ち上げやコントラストを微調整します（0.70–1.30、1.00 が標準）。")));
        tuningPanel.Children.Add(gammaGroup);

        panel.Children.Add(tuningPanel);

        // Reset actions
        var resetRow = new Grid { ColumnSpacing = 10 };
        resetRow.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        resetRow.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        var resetParamsBtn = new Button
        {
            Content = T("重置算法参数", "Reset Algorithm Defaults", "アルゴリズム既定に戻す"),
            HorizontalAlignment = HorizontalAlignment.Stretch,
        };
        var restoreDefaultBtn = new Button
        {
            Content = T("恢复默认原画", "Restore Default", "標準に戻す"),
            HorizontalAlignment = HorizontalAlignment.Stretch,
        };
        Grid.SetColumn(restoreDefaultBtn, 1);
        resetRow.Children.Add(resetParamsBtn);
        resetRow.Children.Add(restoreDefaultBtn);
        panel.Children.Add(resetRow);

        string instanceId = RuntimeInstanceIdentity.ComputeInstanceId(game, App.DataRoot);
        bool supportsLiveUpscaler = game.Engine is GameEngine.System4 or GameEngine.System35;
        bool isRunningLiveUpscaler = supportsLiveUpscaler &&
            RuntimeSessionManager.Shared.GetSessionForInstance(instanceId) is { SupportsLiveUpscaler: true, IsAlive: true };
        string engineName = game.EngineDisplayName;
        string applyNotice = supportsLiveUpscaler
            ? (isRunningLiveUpscaler
                ? T($"仅用于当前实例，{engineName} 支持运行中实时生效，保存后无需重启游戏。",
                    $"Applies to this instance immediately — {engineName} hot-reloads upscaling live without restarting.",
                    $"このインスタンスに即時適用されます。{engineName} は再起動なしでリアルタイム反映に対応しています。")
                : T($"仅用于当前实例，{engineName} 支持游戏运行中实时热切换（无需重启），未运行时将在下次启动生效。",
                    $"Applies to this instance. {engineName} supports live hot-reload while running (no restart needed).",
                    $"このインスタンスに適用されます。{engineName} は実行中でも再起動なしで即時切替できます。"))
            : T("仅用于当前实例，更改将在下次启动游戏时生效。",
                "Applies to this instance on next launch.",
                "このインスタンスの次回起動時に適用されます。");
        panel.Children.Add(Caption(applyNotice));

        var errorText = new TextBlock
        {
            TextWrapping = TextWrapping.Wrap,
            Visibility = Visibility.Collapsed,
        };
        panel.Children.Add(errorText);

        void SyncUi()
        {
            suppressEvents = true;
            try
            {
                GameUpscalingConfig n = working.Normalized();
                working = n;
                summaryText.Text = FormatShortSummary(n, lang);
                modeDescText.Text = FormatModeDescription(n.Mode, lang);

                foreach (ComboBoxItem item in modeCombo.Items.OfType<ComboBoxItem>())
                {
                    if (string.Equals(item.Tag as string, n.Mode, StringComparison.Ordinal))
                    {
                        modeCombo.SelectedItem = item;
                        break;
                    }
                }

                Style primaryBtnStyle = (Style)Application.Current.Resources["HubPrimaryButton"];
                Style secondaryBtnStyle = (Style)Application.Current.Resources["HubSecondaryButton"];
                foreach (var (preset, btn) in presetButtons)
                    btn.Style = preset.Config.Normalized() == n ? primaryBtnStyle : secondaryBtnStyle;

                bool active = n.Mode != GameUpscalingSettings.Default;
                tuningPanel.Visibility = active ? Visibility.Visible : Visibility.Collapsed;
                if (active)
                {
                    bool hasStrength = GameUpscalingSettings.SupportsStrength(n.Mode);
                    strengthGroup.Visibility = hasStrength ? Visibility.Visible : Visibility.Collapsed;
                    if (hasStrength)
                    {
                        string title = n.Mode switch
                        {
                            GameUpscalingSettings.Lanczos or GameUpscalingSettings.CatmullRom => T("后置微锐化", "Post-Sharpening", "後処理シャープ化"),
                            GameUpscalingSettings.Xbrz => T("边缘平滑强度", "Edge Smoothing Strength", "エッジ平滑化強度"),
                            _ => T("锐化增强强度", "Enhancement Strength", "シャープ強調強度"),
                        };
                        strengthLabel.Text = $"{title} · {n.Strength}%";
                        strengthSlider.Value = n.Strength;
                    }

                    bool hasDeblur = GameUpscalingSettings.SupportsDeblur(n.Mode);
                    deblurGroup.Visibility = hasDeblur ? Visibility.Visible : Visibility.Collapsed;
                    if (hasDeblur)
                    {
                        deblurLabel.Text = $"{T("边缘去模糊 / 线条收细", "Line Deblur & Thinning", "エッジ復元 / 線細化")} · {n.Deblur}%";
                        deblurSlider.Value = n.Deblur;
                    }

                    bool hasEdge = GameUpscalingSettings.SupportsEdgeThreshold(n.Mode);
                    edgeGroup.Visibility = hasEdge ? Visibility.Visible : Visibility.Collapsed;
                    if (hasEdge)
                    {
                        edgeLabel.Text = $"{T("边缘检测阈值 / 噪点抑制", "Edge Threshold & Denoise", "エッジ検出閾値 / ノイズ抑制")} · {n.EdgeThreshold}%";
                        edgeSlider.Value = n.EdgeThreshold;
                    }

                    bool hasSoftness = GameUpscalingSettings.SupportsSoftness(n.Mode);
                    softnessGroup.Visibility = hasSoftness ? Visibility.Visible : Visibility.Collapsed;
                    if (hasSoftness)
                    {
                        string softTitle = n.Mode == GameUpscalingSettings.SharpBilinear
                            ? T("像素边缘过渡柔度", "Pixel Edge Softness", "ドット境界の柔らかさ")
                            : T("画面柔和度 / 柔化混合", "Softness Blend", "ソフトブレンド / 柔らかさ");
                        softnessLabel.Text = $"{softTitle} · {n.Softness}%";
                        softnessSlider.Value = n.Softness;
                    }

                    bool hasAntiRing = GameUpscalingSettings.SupportsAntiRinging(n.Mode);
                    antiRingGroup.Visibility = hasAntiRing ? Visibility.Visible : Visibility.Collapsed;
                    if (hasAntiRing)
                        antiRingToggle.IsOn = n.AntiRinging;

                    minScaleLabel.Text = $"{T("最低生效倍率", "Minimum Scale Threshold", "最小適用倍率")} · {(n.MinScalePercent / 100.0).ToString("0.00", CultureInfo.InvariantCulture)}×";
                    minScaleSlider.Value = n.MinScalePercent;

                    string vibText = n.Vibrance > 0 ? $"+{n.Vibrance}%" : $"{n.Vibrance}%";
                    vibranceLabel.Text = $"{T("色彩鲜艳度（自然饱和度）", "Color Vibrance", "自然な彩度（バイブランス）")} · {vibText}";
                    vibranceSlider.Value = n.Vibrance;

                    gammaLabel.Text = $"{T("画面伽马 / 明暗对比", "Display Gamma", "表示ガンマ / 明暗バランス")} · {(n.GammaPercent / 100.0).ToString("0.00", CultureInfo.InvariantCulture)}";
                    gammaSlider.Value = n.GammaPercent;
                }

                resetParamsBtn.IsEnabled = active && !n.IsModeDefaults;
                restoreDefaultBtn.IsEnabled = active;
            }
            finally
            {
                suppressEvents = false;
            }
        }

        foreach (var (preset, btn) in presetButtons)
        {
            btn.Click += (_, _) =>
            {
                working = preset.Config;
                SyncUi();
            };
        }

        modeCombo.SelectionChanged += (_, _) =>
        {
            if (suppressEvents || modeCombo.SelectedItem is not ComboBoxItem { Tag: string mode })
                return;
            if (!string.Equals(mode, working.Mode, StringComparison.Ordinal))
            {
                working = GameUpscalingConfig.ForMode(mode);
                SyncUi();
            }
        };

        strengthSlider.ValueChanged += (_, args) =>
        {
            if (suppressEvents) return;
            working = working with { Strength = (int)Math.Round(args.NewValue) };
            SyncUi();
        };

        deblurSlider.ValueChanged += (_, args) =>
        {
            if (suppressEvents) return;
            working = working with { Deblur = (int)Math.Round(args.NewValue) };
            SyncUi();
        };

        edgeSlider.ValueChanged += (_, args) =>
        {
            if (suppressEvents) return;
            working = working with { EdgeThreshold = (int)Math.Round(args.NewValue) };
            SyncUi();
        };

        softnessSlider.ValueChanged += (_, args) =>
        {
            if (suppressEvents) return;
            working = working with { Softness = (int)Math.Round(args.NewValue) };
            SyncUi();
        };

        antiRingToggle.Toggled += (_, _) =>
        {
            if (suppressEvents) return;
            working = working with { AntiRinging = antiRingToggle.IsOn };
            SyncUi();
        };

        minScaleSlider.ValueChanged += (_, args) =>
        {
            if (suppressEvents) return;
            working = working with { MinScalePercent = (int)Math.Round(args.NewValue) };
            SyncUi();
        };

        vibranceSlider.ValueChanged += (_, args) =>
        {
            if (suppressEvents) return;
            working = working with { Vibrance = (int)Math.Round(args.NewValue) };
            SyncUi();
        };

        gammaSlider.ValueChanged += (_, args) =>
        {
            if (suppressEvents) return;
            working = working with { GammaPercent = (int)Math.Round(args.NewValue) };
            SyncUi();
        };

        resetParamsBtn.Click += (_, _) =>
        {
            working = GameUpscalingConfig.ForMode(working.Mode);
            SyncUi();
        };

        restoreDefaultBtn.Click += (_, _) =>
        {
            working = GameUpscalingConfig.Default;
            SyncUi();
        };

        SyncUi();

        var dialog = new ContentDialog
        {
            Title = $"{T("画面超分", "Upscaling", "アップスケーリング")} · {game.GetDisplayTitle(lang)}",
            Content = new ScrollViewer { Content = panel, VerticalScrollBarVisibility = ScrollBarVisibility.Auto },
            PrimaryButtonText = T("保存", "Save", "保存"),
            CloseButtonText = T("关闭", "Close", "閉じる"),
            DefaultButton = ContentDialogButton.Primary,
            XamlRoot = xamlRoot,
        };

        dialog.PrimaryButtonClick += (_, args) =>
        {
            errorText.Visibility = Visibility.Collapsed;
            try
            {
                GameUpscalingSettings.SetConfig(App.Settings, game, App.DataRoot, working);
                App.Settings.Save(App.DataRoot);
                saved = true;
            }
            catch (Exception ex)
            {
                args.Cancel = true;
                errorText.Text = $"{T("无法保存超分设置。", "Could not save the upscaling setting.", "アップスケーリング設定を保存できませんでした。")} {ex.Message}";
                errorText.Visibility = Visibility.Visible;
            }
        };

        await dialog.ShowAsync();
        if (saved && game.Engine is GameEngine.System4 or GameEngine.System35)
        {
            App.RefreshRuntimeControlUpscaler(instanceId);
            bool appliedLive = await RuntimeSessionManager.Shared.TryApplyUpscalerForGameAsync(game, App.DataRoot, working);
            if (appliedLive)
            {
                App.MainAppWindow?.ShowBanner(T(
                    $"已实时应用画面超分（无需重启）：{FormatShortSummary(working, lang)}",
                    $"Applied upscaling live (no restart needed): {FormatShortSummary(working, lang)}",
                    $"アップスケーリングを即時適用しました（再起動不要）：{FormatShortSummary(working, lang)}"));
            }
        }
        return saved;
    }

    private static TextBlock Caption(string text) => new()
    {
        Text = text,
        TextWrapping = TextWrapping.Wrap,
        Style = TryResourceStyle("CaptionTextBlockStyle"),
    };

    private static Style? TryResourceStyle(string key) =>
        Application.Current.Resources.TryGetValue(key, out object? value) ? value as Style : null;
}
