using AliceHub.Core;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;
using Windows.Storage.Pickers;
using WinRT.Interop;

namespace AliceHub.WinUI.Pages;

internal static class GameFontEncodingDialog
{
    public static async Task ShowAsync(GameEntry game, XamlRoot xamlRoot, nint windowHandle)
    {
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        string T(string zh, string en, string ja) => Strings.T(lang, zh, en, ja);

        AppSettings settings = App.Settings;
        string dataRoot = App.DataRoot;
        string key = GamePreferenceKey.Get(game, dataRoot);
        bool supportsFont = GameTextEncoding.SupportsCustomFont(game.Engine);
        bool supportsEncoding = GameTextEncoding.SupportsTextEncoding(game.Engine);
        bool supportsFontScale = GameTextEncoding.SupportsFontScale(game.Engine);
        bool supportsScrollbarScale = GameTextEncoding.SupportsScrollbarScale(game.Engine);
        var panel = new StackPanel { Spacing = 12 };
        panel.Children.Add(new Border
        {
            Style = (Style)Application.Current.Resources["HubBadge"],
            Child = new TextBlock { Text = game.EngineDisplayName },
        });

        if (game.Engine == GameEngine.System4)
            panel.Children.Add(Note(GameTextEncoding.HasMaiRemapTable(game.FolderPath)
                ? T("检测到 Mai 字符映射表 (mai/word.mai)", "Mai remap table detected (mai/word.mai)", "Mai 文字変換テーブルを検出しました (mai/word.mai)")
                : T("未检测到 Mai 字符映射表", "No Mai remap table found", "Mai 文字変換テーブルが見つかりません")));

        var encoding = new ComboBox
        {
            Header = T("文字编码", "Text Encoding", "文字コード"),
            IsEnabled = supportsEncoding,
            HorizontalAlignment = HorizontalAlignment.Stretch,
        };
        (string Value, string Label)[] encodings =
        [
            (GameTextEncoding.Inherit, T("跟随全局默认", "Follow Global Default", "全体設定に従う")),
            (GameTextEncoding.Auto, T("自动检测", "Auto Detect", "自動検出")),
            (GameTextEncoding.Sjis, "Shift-JIS (CP932)"),
            (GameTextEncoding.Gbk, "GBK (CP936)"),
            (GameTextEncoding.Utf8, "UTF-8"),
        ];
        foreach (var option in encodings)
            encoding.Items.Add(option.Label);
        encoding.SelectedIndex = Array.FindIndex(encodings, option => option.Value == GameTextEncoding.GetOverride(settings, game, dataRoot));
        panel.Children.Add(encoding);

        var font = new ComboBox
        {
            Header = T("字体", "Font", "フォント"),
            IsEnabled = supportsFont,
            HorizontalAlignment = HorizontalAlignment.Stretch,
        };
        var import = new Button { Content = T("导入字体", "Import Font", "フォントを追加"), IsEnabled = supportsFont };
        var remove = new Button { Content = T("移除字体", "Remove Font", "フォントを削除") };
        var resetFont = new Button { Content = T("恢复默认", "Use Default", "既定に戻す") };
        var error = Note("");
        error.Visibility = Visibility.Collapsed;
        var fontActions = new VariableSizedWrapGrid { Orientation = Orientation.Horizontal };
        fontActions.Children.Add(import);
        fontActions.Children.Add(remove);
        fontActions.Children.Add(resetFont);
        panel.Children.Add(font);
        panel.Children.Add(fontActions);

        void RefreshFonts(string? selected)
        {
            font.Items.Clear();
            font.Items.Add(new ComboBoxItem { Content = T("默认", "Default", "既定") });
            if (supportsFont)
            {
                foreach (string name in GameFontSettings.ListFonts(dataRoot))
                    font.Items.Add(new ComboBoxItem { Content = name, Tag = name });
            }
            font.SelectedItem = font.Items.OfType<ComboBoxItem>().FirstOrDefault(item =>
                string.Equals(item.Tag as string, selected, StringComparison.OrdinalIgnoreCase)) ?? font.Items[0];
        }

        font.SelectionChanged += (_, _) =>
        {
            bool hasFont = supportsFont && (font.SelectedItem as ComboBoxItem)?.Tag is string;
            remove.IsEnabled = resetFont.IsEnabled = hasFont;
        };
        RefreshFonts(settings.PerGameFonts.GetValueOrDefault(key));
        if (!supportsFont)
            panel.Children.Add(Note(T("此引擎不支持自定义字体或编码。", "This engine does not support custom fonts or encoding overrides.",
                "このエンジンはカスタムフォントや文字コードの指定に対応していません。")));
        else
            panel.Children.Add(Note(T("导入或移除的字体会立即更新共享字体库。", "Importing or removing a font immediately changes the shared font library.",
                "フォントの追加・削除は共有ライブラリにすぐ反映されます。")));

        var scales = GameUiScaleSettings.Read(settings, game, dataRoot);
        string resetLabel = T("重置", "Reset", "リセット");
        Slider fontScale = AddScale(panel, T("字体大小", "Font Size Scale", "文字サイズ"), resetLabel,
            GameUiScaleSettings.MinFontScalePct, GameUiScaleSettings.MaxFontScalePct, scales.Font,
            GameUiScaleSettings.DefaultFontScalePct, supportsFontScale);
        Slider scrollbarScale = AddScale(panel, T("滚动条大小", "Scrollbar Scale", "スクロールバーのサイズ"), resetLabel,
            GameUiScaleSettings.MinScrollbarScalePct, GameUiScaleSettings.MaxScrollbarScalePct, scales.Scrollbar,
            GameUiScaleSettings.DefaultScrollbarScalePct, supportsScrollbarScale);
        if (!supportsFontScale)
            panel.Children.Add(Note(T(
                "仅 System 3.x 与 System 4 支持字体缩放。",
                "Font scaling is available only for System 3.x and System 4.",
                "文字サイズの拡大・縮小は System 3.x と System 4 のみ対応しています。")));
        else if (!supportsScrollbarScale)
            panel.Children.Add(Note(T(
                "System 3.x 支持字体大小缩放；滚动条缩放仅适用于 System 4。",
                "System 3.x supports font size scaling; scrollbar scaling is available only for System 4.",
                "System 3.x は文字サイズの拡大・縮小に対応しています（スクロールバー倍率は System 4 のみ対応）。")));
        if (supportsEncoding)
            panel.Children.Add(Note(T("更改将在下次启动游戏时应用。", "Changes apply the next time you launch this game.",
                "変更は次回のゲーム起動時に適用されます。")));
        panel.Children.Add(error);

        var dialog = new ContentDialog
        {
            Title = $"{T("字体与编码", "Fonts & Encoding", "フォントと文字コード")} · {game.GetDisplayTitle(Strings.ResolveLanguage(App.Settings.Language))}",
            Content = new ScrollViewer { Content = panel, VerticalScrollBarVisibility = ScrollBarVisibility.Auto },
            PrimaryButtonText = T("保存", "Save", "保存"),
            CloseButtonText = T("关闭", "Close", "閉じる"),
            DefaultButton = ContentDialogButton.Primary,
            IsPrimaryButtonEnabled = supportsFont || supportsEncoding || supportsFontScale || supportsScrollbarScale,
            XamlRoot = xamlRoot,
        };

        import.Click += async (_, _) =>
        {
            import.IsEnabled = false;
            dialog.IsPrimaryButtonEnabled = false;
            error.Visibility = Visibility.Collapsed;
            try
            {
                var picker = new FileOpenPicker();
                foreach (string extension in GameFontSettings.SupportedExtensions)
                    picker.FileTypeFilter.Add(extension);
                InitializeWithWindow.Initialize(picker, windowHandle);
                var file = await picker.PickSingleFileAsync();
                if (file is not null)
                    RefreshFonts(await Task.Run(() => GameFontSettings.ImportFont(dataRoot, file.Path)));
            }
            catch (Exception ex)
            {
                ShowError(ex);
            }
            finally
            {
                import.IsEnabled = true;
                dialog.IsPrimaryButtonEnabled = true;
            }
        };
        remove.Click += (_, _) =>
        {
            if ((font.SelectedItem as ComboBoxItem)?.Tag is not string name)
                return;
            error.Visibility = Visibility.Collapsed;
            try
            {
                GameFontSettings.DeleteFont(dataRoot, name);
                foreach (string instance in settings.PerGameFonts.Where(pair =>
                    string.Equals(pair.Value, name, StringComparison.OrdinalIgnoreCase)).Select(pair => pair.Key).ToArray())
                    settings.PerGameFonts.Remove(instance);
                RefreshFonts(null);
                settings.Save(dataRoot);
            }
            catch (Exception ex)
            {
                ShowError(ex);
            }
        };
        resetFont.Click += (_, _) => font.SelectedIndex = 0;

        dialog.PrimaryButtonClick += (_, args) =>
        {
            error.Visibility = Visibility.Collapsed;
            try
            {
                if (supportsFont)
                    SetSelection(settings.PerGameFonts, key, (font.SelectedItem as ComboBoxItem)?.Tag as string);
                if (supportsEncoding)
                    SetSelection(settings.PerGameEncodings, key, encodings[encoding.SelectedIndex].Value);
                if (supportsFontScale)
                    settings.PerGameFontScales[key] = GameUiScaleSettings.ClampFontScale((int)Math.Round(fontScale.Value));
                if (supportsScrollbarScale)
                {
                    settings.PerGameScrollbarScales[key] = GameUiScaleSettings.ClampScrollbarScale((int)Math.Round(scrollbarScale.Value));
                    GameUiScaleSettings.Sync(settings, game, dataRoot);
                }
                settings.Save(dataRoot);
            }
            catch (Exception ex)
            {
                args.Cancel = true;
                ShowError(ex);
            }
        };

        void ShowError(Exception ex)
        {
            error.Text = $"{T("无法更新字体或编码设置。", "Could not update fonts or encoding settings.", "フォントまたは文字コード設定を更新できませんでした。")} {ex.Message}";
            error.Visibility = Visibility.Visible;
        }

        await dialog.ShowAsync();
    }

    private static void SetSelection(Dictionary<string, string> values, string key, string? selected)
    {
        if (string.IsNullOrEmpty(selected))
            values.Remove(key);
        else
            values[key] = selected;
    }

    private static TextBlock Note(string text) => new() { Text = text, TextWrapping = TextWrapping.Wrap };

    private static Slider AddScale(StackPanel panel, string title, string resetLabel, int min, int max, int value, int defaultValue, bool enabled)
    {
        var slider = new Slider { Minimum = min, Maximum = max, StepFrequency = 1, Value = value, IsEnabled = enabled };
        AutomationProperties.SetName(slider, title);
        var label = new TextBlock { Text = $"{title} · {value}%", VerticalAlignment = VerticalAlignment.Center };
        var reset = new Button { Content = resetLabel, IsEnabled = enabled };
        AutomationProperties.SetName(reset, $"{resetLabel} · {title}");
        reset.Click += (_, _) => slider.Value = defaultValue;
        slider.ValueChanged += (_, args) => label.Text = $"{title} · {args.NewValue:F0}%";

        var header = new Grid { ColumnSpacing = 12 };
        header.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        header.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        Grid.SetColumn(reset, 1);
        header.Children.Add(label);
        header.Children.Add(reset);
        panel.Children.Add(header);
        panel.Children.Add(slider);
        return slider;
    }
}
