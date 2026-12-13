using AliceHub.Core;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media.Imaging;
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
    private readonly StackPanel _body = new() { Spacing = 12, MinWidth = 300 };
    private readonly TextBlock _status = new() { TextWrapping = TextWrapping.Wrap };
    private readonly ToggleSwitch _online = new();
    private string _selectedRoot;
    private string? _customRoot;
    private int _storageChoice;
    private int _step;
    private bool _busy;

    public OnboardingDialog(MainWindow window, XamlRoot xamlRoot)
    {
        _window = window;
        _selectedRoot = _initialRoot;
        _storageChoice = SameRoot(_initialRoot, PortablePaths.GetDefaultPortableDataRoot()) ? 0 :
            SameRoot(_initialRoot, PortablePaths.GetDefaultAppDataRoot()) ? 1 : 2;
        if (_storageChoice == 2)
            _customRoot = _initialRoot;

        _dialog = new ContentDialog
        {
            XamlRoot = xamlRoot,
            Content = _body,
            DefaultButton = ContentDialogButton.Primary,
            CloseButtonText = T("稍后", "Not now", "後で"),
        };
        _dialog.PrimaryButtonClick += Advance;
        _dialog.SecondaryButtonClick += (_, args) =>
        {
            args.Cancel = true;
            _step--;
            RenderStep();
        };
        _dialog.Closing += (_, args) => args.Cancel = _busy;
        RenderStep();
    }

    public async Task<bool> ShowAsync()
    {
        if (await _dialog.ShowAsync() != ContentDialogResult.Primary)
            return false;

        if (_online.IsOn && !App.Settings.OnlineFeaturesEnabled)
        {
            try { await OnlineInstallAgreementDialog.PromptAndApplyAsync(_dialog.XamlRoot); }
            catch (Exception ex) { _window.ShowBanner(ex.Message, isError: true); }
        }
        return true;
    }

    private void RenderStep()
    {
        _body.Children.Clear();
        _status.Text = "";
        _body.Children.Add(new TextBlock { Text = $"{_step + 1} / 3", Opacity = 0.7 });
        _dialog.SecondaryButtonText = _step == 0 ? "" : T("上一步", "Back", "戻る");
        _dialog.PrimaryButtonText = _step == 2 ? T("完成", "Finish", "完了") : T("继续", "Continue", "続ける");
        switch (_step)
        {
            case 0:
                _dialog.Title = T("欢迎使用 AliceHub", "Welcome to AliceHub", "AliceHub へようこそ");
                string icon = Path.Combine(AppContext.BaseDirectory, "Assets", "AliceHub.png");
                if (File.Exists(icon))
                    _body.Children.Add(new Image
                    {
                        Source = new BitmapImage(new Uri(icon)), Width = 72, Height = 72,
                        HorizontalAlignment = HorizontalAlignment.Left,
                    });
                _body.Children.Add(Paragraph(T(
                    "将 AliceSoft 游戏和存档集中在一个地方。接下来选择数据存储位置和在线安装权限。",
                    "Keep your AliceSoft games and saves in one place. Choose where to store your data and whether to allow online installs.",
                    "AliceSoft のゲームとセーブをまとめて管理できます。データの保存先とオンラインインストールの許可を選んでください。")));
                break;
            case 1:
                _dialog.Title = T("存储位置", "Storage location", "保存先");
                if (_environmentOverride)
                {
                    _body.Children.Add(Paragraph(EnvironmentOverrideMessage(_language)));
                    _body.Children.Add(Paragraph(_initialRoot));
                    break;
                }
                RenderStorageChoices();
                break;
            case 2:
                _dialog.Title = T("在线安装权限", "Online install permission", "オンラインインストールの許可");
                _online.Header = T("允许在线安装", "Allow online installs", "オンラインインストールを許可");
                _online.OffContent = T("关闭", "Off", "オフ");
                _online.OnContent = T("开启", "On", "オン");
                _body.Children.Add(_online);
                _body.Children.Add(Paragraph(T(
                    "在线安装会从互联网下载文件。请仅安装你有权使用的内容；本地导入不需要此权限。",
                    "Online installs download files from the internet. Only install content you have permission to use. Local imports do not require this permission.",
                    "オンラインインストールはインターネットからファイルをダウンロードします。使用権のあるコンテンツのみインストールしてください。ローカルからの取り込みにこの許可は不要です。")));
                break;
        }
        _body.Children.Add(_status);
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
            _dialog.IsPrimaryButtonEnabled = !string.IsNullOrWhiteSpace(_selectedRoot);
            _status.Text = "";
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
                _status.Text = ex.Message;
            }
            finally
            {
                choices.IsEnabled = true;
                browse.IsEnabled = true;
                SetBusy(false);
                _dialog.IsPrimaryButtonEnabled = !string.IsNullOrWhiteSpace(_selectedRoot);
            }
        };
        _body.Children.Add(choices);
        _body.Children.Add(browse);
        _body.Children.Add(path);
        _body.Children.Add(Paragraph(T(
            "更改位置会复制现有游戏、存档和设置，保留原有文件。",
            "Changing the location copies existing games, saves and settings and leaves the originals in place.",
            "保存先を変更すると、ゲーム、セーブ、設定がコピーされ、元のファイルは残ります。")));
        UpdateChoice();
    }

    private async void Advance(ContentDialog sender, ContentDialogButtonClickEventArgs args)
    {
        if (_step < 2)
        {
            args.Cancel = true;
            if (_step == 1 && !SameRoot(_initialRoot, _selectedRoot))
            {
                try { StorageMigration.ValidateTarget(_initialRoot, _selectedRoot); }
                catch (Exception ex)
                {
                    _status.Text = ex.Message;
                    return;
                }
            }
            _step++;
            RenderStep();
            return;
        }

        var deferral = args.GetDeferral();
        SetBusy(true);
        _online.IsEnabled = false;
        try
        {
            long skipped = 0;
            if (!SameRoot(_initialRoot, _selectedRoot))
            {
                App.EnsureDownloadQueueIdle();
                _status.Text = T("正在复制数据…", "Copying data…", "データをコピー中…");
                StorageMigrationResult result = await Task.Run(() => StorageMigration.MigrateDataRootAsync(_initialRoot, _selectedRoot));
                if (!result.Success)
                    throw new IOException(result.ErrorMessage);
                skipped = result.SkippedExisting;
            }
            AppSettings settings = AppSettings.Load(_selectedRoot);
            settings.OnboardingCompleted = true;
            settings.Save(_selectedRoot);
            App.UpdateDataRoot(_selectedRoot, persistBootstrap: !_environmentOverride);
            if (skipped > 0)
                _window.ShowBanner(T(
                    $"保留了目标中已有的 {skipped} 项；原文件未删除。",
                    $"Kept {skipped} existing items at the destination. Originals were not deleted.",
                    $"保存先にあった {skipped} 件はそのまま残しました。元のファイルは削除していません。"));
        }
        catch (Exception ex)
        {
            args.Cancel = true;
            _status.Text = ex.Message;
        }
        finally
        {
            _online.IsEnabled = true;
            SetBusy(false);
            deferral.Complete();
        }
    }

    private void SetBusy(bool busy)
    {
        _busy = busy;
        _dialog.IsPrimaryButtonEnabled = !busy;
        _dialog.IsSecondaryButtonEnabled = !busy;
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
    private static TextBlock Paragraph(string text) => new() { Text = text, TextWrapping = TextWrapping.Wrap };
}
