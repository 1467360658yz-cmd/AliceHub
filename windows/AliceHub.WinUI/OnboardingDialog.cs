using AliceHub.Core;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Animation;
using Windows.UI.ViewManagement;
using Windows.Storage.Pickers;
using WinRT.Interop;

namespace AliceHub.WinUI;

internal sealed class OnboardingDialog
{
    private readonly MainWindow _window;
    private readonly string _language = Strings.ResolveLanguage(App.Settings.Language);
    private readonly string _initialRoot = App.DataRoot;
    private readonly bool _environmentOverride = PortablePaths.GetEnvironmentDataRoot() is not null;
    private readonly ContentDialog _dialog;
    private readonly StackPanel _body = new() { Spacing = 16, Padding = new Thickness(0, 12, 10, 16) };
    private readonly TextBlock _status = new() { TextWrapping = TextWrapping.Wrap, Visibility = Visibility.Collapsed };
    private readonly TextBlock _stepLabel = new() { FontSize = 13, Opacity = 0.65 };
    private readonly ProgressBar _progress = new() { Minimum = 0, Maximum = 3, Height = 4 };
    private readonly Button _next = new() { MinWidth = 120, HorizontalAlignment = HorizontalAlignment.Right };
    private readonly ToggleSwitch _online = new();
    private string _selectedRoot;
    private string? _customRoot;
    private int _storageChoice;
    private int _step;
    private bool _busy;
    private bool _completed;
    private bool _requestAgreement;
    private bool _updatingOnline;
    private OnboardingLogoView? _logoView;

    public OnboardingDialog(MainWindow window, XamlRoot xamlRoot)
    {
        _window = window;
        _selectedRoot = _initialRoot;
        _storageChoice = SameRoot(_initialRoot, PortablePaths.GetDefaultPortableDataRoot()) ? 0 :
            SameRoot(_initialRoot, PortablePaths.GetDefaultAppDataRoot()) ? 1 : 2;
        if (_storageChoice == 2)
            _customRoot = _initialRoot;

        var header = new StackPanel { Spacing = 10 };
        header.Children.Add(_stepLabel);
        header.Children.Add(_progress);
        var scroll = new ScrollViewer { Content = _body, VerticalScrollBarVisibility = ScrollBarVisibility.Auto };
        var footer = new StackPanel { Spacing = 12, Padding = new Thickness(0, 16, 0, 0) };
        footer.Children.Add(_status);
        footer.Children.Add(_next);
        var content = new Grid { RowSpacing = 12 };
        content.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        content.RowDefinitions.Add(new RowDefinition { Height = new GridLength(1, GridUnitType.Star) });
        content.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        content.Children.Add(header);
        Grid.SetRow(scroll, 1);
        content.Children.Add(scroll);
        Grid.SetRow(footer, 2);
        content.Children.Add(footer);
        void FitDialog()
        {
            content.Width = Math.Clamp(xamlRoot.Size.Width - 112, 0, 480);
            content.MaxHeight = Math.Clamp(xamlRoot.Size.Height - 144, 160, 600);
        }
        FitDialog();
        _dialog = new ContentDialog
        {
            XamlRoot = xamlRoot,
            Content = content,
            RequestedTheme = (xamlRoot.Content as FrameworkElement)?.RequestedTheme ?? ElementTheme.Default,
        };
        _next.Content = T("继续", "Continue", "続ける");
        _next.Style = (Style)Application.Current.Resources["HubPrimaryButton"];
        _next.Click += async (_, _) => await AdvanceAsync();
        _dialog.Closing += (_, args) => args.Cancel = !_completed && !_requestAgreement;
        _online.Toggled += (_, _) =>
        {
            if (_updatingOnline || !_online.IsOn)
                return;
            // The agreement uses ContentDialog too: finish hiding this dialog before opening it.
            _updatingOnline = true;
            _online.IsOn = false;
            _updatingOnline = false;
            _requestAgreement = true;
            _dialog.Hide();
        };
        void RootChanged(XamlRoot _, XamlRootChangedEventArgs __) => FitDialog();
        _dialog.Opened += (_, _) =>
        {
            xamlRoot.Changed += RootChanged;
            // ContentDialog reparents content while opening, producing transient
            // Unloaded events. Own intro playback at the actual dialog boundary.
            _logoView?.Play();
        };
        _dialog.Closed += (_, _) =>
        {
            xamlRoot.Changed -= RootChanged;
            _logoView?.Stop();
        };
        RenderStep();
    }

    public async Task<bool> ShowAsync()
    {
        do
        {
            await _dialog.ShowAsync();
            if (!_requestAgreement)
                continue;
            bool agreed = false;
            try
            {
                agreed = await OnlineInstallAgreementDialog.ShowAsync(_dialog.XamlRoot, _language);
            }
            catch (Exception ex)
            {
                SetStatus(ex.Message);
            }
            finally
            {
                _updatingOnline = true;
                _online.IsOn = agreed;
                _updatingOnline = false;
                _requestAgreement = false;
            }
        } while (!_completed);
        return _completed;
    }

    private void RenderStep()
    {
        _logoView?.Stop();
        _logoView = null;
        _body.Children.Clear();
        SetStatus("");
        _next.IsEnabled = true;
        _stepLabel.Text = T($"开始使用 · {_step + 1} / 3", $"Getting started · {_step + 1} / 3", $"はじめに · {_step + 1} / 3");
        _progress.Value = _step + 1;
        switch (_step)
        {
            case 0:
                var logo = new OnboardingLogoView { HorizontalAlignment = HorizontalAlignment.Center };
                _logoView = logo;
                _body.Children.Add(logo);
                var title = Heading(T("欢迎使用 AliceHub", "Welcome to AliceHub", "AliceHub へようこそ"), center: true);
                var intro = Paragraph(T(
                    "将 AliceSoft 游戏和存档集中在一个地方。接下来选择数据存储位置和在线安装权限。",
                    "Keep your AliceSoft games and saves in one place. Choose where to store your data and whether to allow online installs.",
                    "AliceSoft のゲームとセーブをまとめて管理できます。データの保存先とオンラインインストールの許可を選んでください。"));
                intro.TextAlignment = TextAlignment.Center;
                intro.Margin = new Thickness(12, 0, 12, 24);
                logo.Frame += time =>
                {
                    Reveal(title, time, 1110, 1510);
                    Reveal(intro, time, 1300, 1750);
                };
                _body.Children.Add(title);
                _body.Children.Add(intro);
                break;
            case 1:
                AddPageHeading(Symbol.Folder, T("存储位置", "Storage location", "保存先"), T(
                    "为游戏与存档选一个家。", "A home for your games and saves.", "ゲームとセーブの保存先を選びましょう。"));
                if (_environmentOverride)
                {
                    _body.Children.Add(Paragraph(EnvironmentOverrideMessage(_language)));
                    _body.Children.Add(Paragraph(_initialRoot));
                    break;
                }
                RenderStorageChoices();
                break;
            case 2:
                AddPageHeading(Symbol.Download, T("在线安装权限", "Online installs", "オンラインインストール"), T(
                    "由你决定如何添加游戏。", "Choose how you add your games.", "ゲームの追加方法を選びましょう。"));
                _online.Header = T("允许在线安装", "Allow online installs", "オンラインインストールを許可");
                _online.OffContent = T("关闭", "Off", "オフ");
                _online.OnContent = T("开启", "On", "オン");
                _body.Children.Add(Card(_online));
                _body.Children.Add(Paragraph(T(
                    "在线安装会从互联网下载文件。请仅安装你有权使用的内容；本地导入不需要此权限。",
                    "Online installs download files from the internet. Only install content you have permission to use. Local imports do not require this permission.",
                    "オンラインインストールはインターネットからファイルをダウンロードします。使用権のあるコンテンツのみインストールしてください。ローカルからの取り込みにこの許可は不要です。")));
                break;
        }
        if (_step != 0)
            AnimatePage();
    }

    private void RenderStorageChoices()
    {
        string portable = PortablePaths.GetDefaultPortableDataRoot();
        string appData = PortablePaths.GetDefaultAppDataRoot();
        var choices = new RadioButtons
        {
            ItemsSource = new[]
            {
                T("便携模式（程序旁）", "Portable (next to the app)", "ポータブル（アプリと同じ場所）"),
                T("用户应用数据", "User AppData", "ユーザーの AppData"),
                T("自定义文件夹", "Custom folder", "カスタムフォルダー"),
            },
            SelectedIndex = _storageChoice,
        };
        var path = Paragraph(_selectedRoot);
        var browse = new Button { Content = T("选择文件夹…", "Choose folder…", "フォルダーを選択…") };
        void UpdateChoice()
        {
            _selectedRoot = _storageChoice switch { 0 => portable, 1 => appData, _ => _customRoot ?? "" };
            path.Text = _selectedRoot;
            browse.Visibility = _storageChoice == 2 ? Visibility.Visible : Visibility.Collapsed;
            _next.IsEnabled = !string.IsNullOrWhiteSpace(_selectedRoot);
            SetStatus("");
        }
        choices.SelectionChanged += (_, _) =>
        {
            _storageChoice = choices.SelectedIndex;
            UpdateChoice();
        };
        browse.Click += async (_, _) =>
        {
            SetBusy(true);
            choices.IsEnabled = false;
            browse.IsEnabled = false;
            try
            {
                string? folder = await PickFolderAsync(_window);
                if (folder is not null)
                    _customRoot = folder;
                UpdateChoice();
            }
            catch (Exception ex)
            {
                SetStatus(ex.Message);
            }
            finally
            {
                choices.IsEnabled = true;
                browse.IsEnabled = true;
                SetBusy(false);
                _next.IsEnabled = !string.IsNullOrWhiteSpace(_selectedRoot);
            }
        };
        var storage = new StackPanel { Spacing = 12 };
        storage.Children.Add(choices);
        storage.Children.Add(browse);
        path.FontSize = 12;
        path.IsTextSelectionEnabled = true;
        storage.Children.Add(path);
        _body.Children.Add(Card(storage));
        _body.Children.Add(Paragraph(T(
            "更改位置会复制现有游戏、存档和设置，保留原有文件。",
            "Changing the location copies existing games, saves and settings and leaves the originals in place.",
            "保存先を変更すると、ゲーム、セーブ、設定がコピーされ、元のファイルは残ります。")));
        UpdateChoice();
    }

    private async Task AdvanceAsync()
    {
        if (_busy)
            return;
        if (_step < 2)
        {
            if (_step == 1 && !SameRoot(_initialRoot, _selectedRoot))
            {
                try { StorageMigration.ValidateTarget(_initialRoot, _selectedRoot); }
                catch (Exception ex)
                {
                    SetStatus(ex.Message);
                    return;
                }
            }
            _step++;
            RenderStep();
            return;
        }

        SetBusy(true);
        _online.IsEnabled = false;
        try
        {
            long skipped = 0;
            if (!SameRoot(_initialRoot, _selectedRoot))
            {
                App.EnsureDownloadQueueIdle();
                SetStatus(T("正在复制数据…", "Copying data…", "データをコピー中…"));
                StorageMigrationResult result = await Task.Run(() => StorageMigration.MigrateDataRootAsync(_initialRoot, _selectedRoot));
                if (!result.Success)
                    throw new IOException(result.ErrorMessage);
                skipped = result.SkippedExisting;
            }
            AppSettings settings = AppSettings.Load(_selectedRoot);
            settings.OnboardingCompleted = true;
            settings.OnlineInstallEnabled = _online.IsOn;
            OnlineInstallConsent.ApplyDecision(settings, _selectedRoot, _online.IsOn);
            App.UpdateDataRoot(_selectedRoot, persistBootstrap: !_environmentOverride);
            _window.ApplyOnlineFeaturesState();
            if (skipped > 0)
                _window.ShowBanner(T(
                    $"保留了目标中已有的 {skipped} 项；原文件未删除。",
                    $"Kept {skipped} existing items at the destination. Originals were not deleted.",
                    $"保存先にあった {skipped} 件はそのまま残しました。元のファイルは削除していません。"));
            _completed = true;
            _dialog.Hide();
        }
        catch (Exception ex)
        {
            SetStatus(ex.Message);
        }
        finally
        {
            _online.IsEnabled = true;
            SetBusy(false);
        }
    }

    private void SetBusy(bool busy)
    {
        _busy = busy;
        _next.IsEnabled = !busy;
    }

    private void SetStatus(string text)
    {
        _status.Text = text;
        _status.Visibility = string.IsNullOrEmpty(text) ? Visibility.Collapsed : Visibility.Visible;
        AutomationProperties.SetLiveSetting(_status, Microsoft.UI.Xaml.Automation.Peers.AutomationLiveSetting.Polite);
    }

    private static Border Card(UIElement child) => new()
    {
        Child = child, Padding = new Thickness(16), CornerRadius = new CornerRadius(12),
        // Resolve ThemeResource setters at the dialog, not at the application
        // (which can still be light while the window explicitly requests dark).
        Style = (Style)Application.Current.Resources["HubCard"],
    };

    private void AddPageHeading(Symbol symbol, string title, string subtitle)
    {
        _body.Children.Add(new Border
        {
            Child = new SymbolIcon(symbol),
            Style = (Style)Application.Current.Resources["HubBadge"], Padding = new Thickness(0),
            Width = 56, Height = 56, CornerRadius = new CornerRadius(16), HorizontalAlignment = HorizontalAlignment.Left,
        });
        _body.Children.Add(Heading(title));
        _body.Children.Add(Paragraph(subtitle));
    }

    private static TextBlock Heading(string text, bool center = false) => new()
    {
        Text = text, FontSize = 26, FontWeight = Microsoft.UI.Text.FontWeights.SemiBold,
        TextWrapping = TextWrapping.Wrap, TextAlignment = center ? TextAlignment.Center : TextAlignment.Left,
    };

    private static void Reveal(FrameworkElement element, double time, double start, double end)
    {
        double phase = Math.Clamp((time - start) / (end - start), 0, 1);
        double eased = 1 - (1 - phase) * (1 - phase);
        element.Opacity = eased;
        element.RenderTransform = new TranslateTransform { Y = 16 * (1 - eased) };
    }

    private void AnimatePage()
    {
        if (!new UISettings().AnimationsEnabled)
            return;
        _body.RenderTransform = new TranslateTransform();
        var storyboard = new Storyboard();
        var fade = new DoubleAnimation { From = 0, To = 1, Duration = new Duration(TimeSpan.FromMilliseconds(220)) };
        Storyboard.SetTarget(fade, _body);
        Storyboard.SetTargetProperty(fade, "Opacity");
        var slide = new DoubleAnimation
        {
            From = 20, To = 0, Duration = fade.Duration,
            EasingFunction = new QuadraticEase { EasingMode = EasingMode.EaseOut },
        };
        Storyboard.SetTarget(slide, _body.RenderTransform);
        Storyboard.SetTargetProperty(slide, "X");
        storyboard.Children.Add(fade);
        storyboard.Children.Add(slide);
        storyboard.Begin();
    }

    internal static bool SameRoot(string first, string second) =>
        first.Length > 0 && second.Length > 0 &&
        string.Equals(Path.TrimEndingDirectorySeparator(Path.GetFullPath(first)),
            Path.TrimEndingDirectorySeparator(Path.GetFullPath(second)), StringComparison.OrdinalIgnoreCase);

    internal static async Task<string?> PickFolderAsync(MainWindow window)
    {
        var picker = new FolderPicker();
        picker.FileTypeFilter.Add("*");
        InitializeWithWindow.Initialize(picker, window.WindowHandle);
        return (await picker.PickSingleFolderAsync())?.Path;
    }

    internal static string EnvironmentOverrideMessage(string lang) => Strings.T(lang,
        "存储位置由环境变量指定。",
        "The storage location is set by an environment variable.",
        "保存先は環境変数で指定されています。");

    private string T(string zh, string en, string ja) => Strings.T(_language, zh, en, ja);
    private static TextBlock Paragraph(string text) => new() { Text = text, FontSize = 14, LineHeight = 23, Opacity = 0.75, TextWrapping = TextWrapping.Wrap };
}
