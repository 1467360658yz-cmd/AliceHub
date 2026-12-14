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
            GameUpscalingSettings.Cas => $"{modeLabel} {n.Strength}%",
            GameUpscalingSettings.Lanczos when n.Strength > 0 => $"{modeLabel} +{n.Strength}%",
            _ => modeLabel,
        };
    }

    public static string FormatModeLabel(string mode, string lang) => GameUpscalingSettings.NormalizeMode(mode) switch
    {
        GameUpscalingSettings.Anime4K => "Anime4K",
        GameUpscalingSettings.Cas => "FidelityFX CAS",
        GameUpscalingSettings.Lanczos => "Lanczos",
        GameUpscalingSettings.Nearest => Strings.T(lang, "最近邻", "Nearest Neighbor", "最近傍補間"),
        _ => Strings.T(lang, "默认", "Default", "既定"),
    };

    private static string FormatModeDescription(string mode, string lang) => GameUpscalingSettings.NormalizeMode(mode) switch
    {
        GameUpscalingSettings.Anime4K => Strings.T(lang,
            "面向二次元立绘与 CG 的边缘重建超分，强化线条轮廓与清晰度。",
            "Edge-aware DoG line reconstruction tuned for anime sprites, CGs and cel shading.",
            "立ち絵・CG 向けのエッジ再構成アップスケーリング。線画をくっきり整えます。"),
        GameUpscalingSettings.Cas => Strings.T(lang,
            "轻量级对比度自适应锐化，有效提升对话框文字与背景细节锐度。",
            "Lightweight contrast-adaptive sharpening that clarifies dialogue text and fine artwork.",
            "軽量なコントラスト適応シャープ化。テキストや細部の視認性を高めます。"),
        GameUpscalingSettings.Lanczos => Strings.T(lang,
            "4×4 Sinc 高精度重采样，兼顾色彩过渡自然与边缘轮廓还原。",
            "4x4 sinc resampling that preserves smooth gradients and crisp contours.",
            "4×4 Sinc 高精度リサンプリング。滑らかな階調と輪郭再現を両立します。"),
        GameUpscalingSettings.Nearest => Strings.T(lang,
            "保留原始像素硬边缘，适合低分辨率像素与复古 CG。",
            "Keeps hard pixel boundaries for crisp retro visuals and pixel art.",
            "ピクセル境界をそのまま維持。低解像度ドット絵・レトロ CG 向け。"),
        _ => Strings.T(lang,
            "引擎默认双线性缩放，无额外显卡或处理器开销。",
            "Engine default bilinear scaling with zero extra GPU/CPU overhead.",
            "エンジン標準のバイリニア拡大。追加負荷なしで描画します。"),
    };

    private static string FormatPresetLabel(string id, string lang) => id switch
    {
        "anime_balanced" => Strings.T(lang, "动漫均衡", "Anime Balanced", "アニメ標準"),
        "anime_crisp" => Strings.T(lang, "线条极清", "Crisp Lines", "線画くっきり"),
        "sharp_text" => Strings.T(lang, "锐利文字", "Sharp Text", "文字シャープ"),
        "hd_smooth" => Strings.T(lang, "高清平滑", "HD Smooth", "HD スムーズ"),
        "retro_pixel" => Strings.T(lang, "复古像素", "Retro Pixel", "レトロドット"),
        _ => Strings.T(lang, "默认原画", "Original", "標準原画"),
    };

    public static async Task<bool> ShowAsync(GameEntry game, XamlRoot xamlRoot)
    {
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        string T(string zh, string en, string ja) => Strings.T(lang, zh, en, ja);

        GameUpscalingConfig working = GameUpscalingSettings.ReadConfig(App.Settings, game, App.DataRoot);
        bool suppressEvents = false;
        bool saved = false;

        var panel = new StackPanel { Spacing = 14, MinWidth = 420 };

        // Header badge + active summary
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

        // Quick scene presets (2 rows x 3 columns)
        panel.Children.Add(new TextBlock
        {
            Text = T("场景预设", "Scene Presets", "プリセット"),
            Style = TryResourceStyle("BodyStrongTextBlockStyle"),
        });
        var presetGrid = new Grid { ColumnSpacing = 8, RowSpacing = 8 };
        for (int c = 0; c < 3; c++)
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
            Grid.SetRow(btn, i / 3);
            Grid.SetColumn(btn, i % 3);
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

        // Fine-tuning controls container
        var tuningPanel = new StackPanel { Spacing = 12 };

        // Strength slider
        var strengthGroup = new StackPanel { Spacing = 4 };
        var strengthLabel = new TextBlock();
        var strengthSlider = new Slider { Minimum = 0, Maximum = 200, StepFrequency = 5 };
        AutomationProperties.SetName(strengthSlider, T("锐化增强强度", "Enhancement Strength", "シャープ強調強度"));
        var strengthHint = new TextBlock
        {
            Text = T("控制边缘清晰度与局部对比度增强幅度（0%–200%）。",
                "Controls edge clarity and local contrast boost (0%–200%).",
                "輪郭の鮮鋭度と局所コントラストの強調量を調整します（0%–200%）。"),
            TextWrapping = TextWrapping.Wrap,
            Style = TryResourceStyle("CaptionTextBlockStyle"),
        };
        strengthGroup.Children.Add(strengthLabel);
        strengthGroup.Children.Add(strengthSlider);
        strengthGroup.Children.Add(strengthHint);
        tuningPanel.Children.Add(strengthGroup);

        // Deblur slider (Anime4K only)
        var deblurGroup = new StackPanel { Spacing = 4 };
        var deblurLabel = new TextBlock();
        var deblurSlider = new Slider { Minimum = 0, Maximum = 100, StepFrequency = 5 };
        AutomationProperties.SetName(deblurSlider, T("边缘去模糊 / 线条收细", "Line Deblur & Thinning", "エッジ復元 / 線細化"));
        var deblurHint = new TextBlock
        {
            Text = T("收紧 Anime4K 暗部描边与发丝模糊，同时保持色块柔和。",
                "Tightens soft dark outlines in Anime4K without crushing flat fills.",
                "Anime4K でぼやけた輪郭線を引き締め、色面の自然さを保ちます。"),
            TextWrapping = TextWrapping.Wrap,
            Style = TryResourceStyle("CaptionTextBlockStyle"),
        };
        deblurGroup.Children.Add(deblurLabel);
        deblurGroup.Children.Add(deblurSlider);
        deblurGroup.Children.Add(deblurHint);
        tuningPanel.Children.Add(deblurGroup);

        // Anti-ringing switch
        var antiRingGroup = new StackPanel { Spacing = 2 };
        var antiRingToggle = new ToggleSwitch
        {
            Header = T("抗振铃保护", "Anti-Ringing Clamp", "アンチリンギング保護"),
        };
        var antiRingHint = new TextBlock
        {
            Text = T("限制局部亮度过冲，避免人物发丝与文字边缘出现白边光晕。",
                "Clamps local overshoot to prevent bright halos around hairlines and text.",
                "局所的な白飛び・黒潰れを抑え、髪や文字周囲の偽輪郭を防ぎます。"),
            TextWrapping = TextWrapping.Wrap,
            Style = TryResourceStyle("CaptionTextBlockStyle"),
        };
        antiRingGroup.Children.Add(antiRingToggle);
        antiRingGroup.Children.Add(antiRingHint);
        tuningPanel.Children.Add(antiRingGroup);

        // Min-scale activation threshold
        var minScaleGroup = new StackPanel { Spacing = 4 };
        var minScaleLabel = new TextBlock();
        var minScaleSlider = new Slider { Minimum = 100, Maximum = 200, StepFrequency = 5 };
        AutomationProperties.SetName(minScaleSlider, T("最低生效倍率", "Minimum Scale Threshold", "最小適用倍率"));
        var minScaleHint = new TextBlock
        {
            Text = T("仅当实际显示尺寸超过原分辨率此倍率时才启用超分滤镜。",
                "Only activates when display output exceeds the native size by this factor.",
                "出力解像度が原画のこの倍率を超える場合のみ超解像を適用します。"),
            TextWrapping = TextWrapping.Wrap,
            Style = TryResourceStyle("CaptionTextBlockStyle"),
        };
        minScaleGroup.Children.Add(minScaleLabel);
        minScaleGroup.Children.Add(minScaleSlider);
        minScaleGroup.Children.Add(minScaleHint);
        tuningPanel.Children.Add(minScaleGroup);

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

        panel.Children.Add(new TextBlock
        {
            Text = T("仅用于当前实例，更改将在下次启动游戏时生效。",
                "Applies to this instance on next launch.",
                "このインスタンスの次回起動時に適用されます。"),
            TextWrapping = TextWrapping.Wrap,
            Style = TryResourceStyle("CaptionTextBlockStyle"),
        });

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
                        string title = n.Mode == GameUpscalingSettings.Lanczos
                            ? T("后置微锐化", "Post-Sharpening", "後処理シャープ化")
                            : T("锐化增强强度", "Enhancement Strength", "シャープ強調強度");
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

                    bool hasAntiRing = GameUpscalingSettings.SupportsAntiRinging(n.Mode);
                    antiRingGroup.Visibility = hasAntiRing ? Visibility.Visible : Visibility.Collapsed;
                    if (hasAntiRing)
                        antiRingToggle.IsOn = n.AntiRinging;

                    minScaleLabel.Text = $"{T("最低生效倍率", "Minimum Scale Threshold", "最小適用倍率")} · {(n.MinScalePercent / 100.0).ToString("0.00", CultureInfo.InvariantCulture)}×";
                    minScaleSlider.Value = n.MinScalePercent;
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
        return saved;
    }

    private static Style? TryResourceStyle(string key) =>
        Application.Current.Resources.TryGetValue(key, out object? value) ? value as Style : null;
}
