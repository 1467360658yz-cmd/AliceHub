using AliceHub.Core;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Windows.Storage.Pickers;
using WinRT.Interop;

namespace AliceHub.WinUI.Pages;

public sealed partial class SavesPage : Page
{
    private static readonly HttpClient AllCgHttp = new() { Timeout = TimeSpan.FromMinutes(2) };
    private readonly ISaveManagementService saves = new SaveManagementService(App.DataRoot);
    private readonly string lang = Strings.ResolveLanguage(App.Settings.Language);
    private bool loading, busy;
    private CancellationTokenSource? identification;
    private CancellationTokenSource? batchStop;
    private AllCgSaveManifest? _allCgManifest;
    private AllCgSavePack? _selectedAllCgPack;
    private CancellationTokenSource? _allCgManifestStop;
    private CancellationTokenSource? _allCgDownloadStop;
    private GameEntry? Game => (GameBox.SelectedItem as GameRow)?.Game;
    private SaveTarget? Target => TargetBox.SelectedItem as SaveTarget;
    private SaveFileInfo? File => (FilesList.SelectedItem as FileRow)?.File;

    public sealed record GameRow(GameEntry Game, string Label);
    public sealed record FileRow(SaveFileInfo File, string Name, string Detail);
    public sealed record BackupRow(SaveBackup Backup, string Label);
    public sealed record ConflictRow(WebDavConflict Conflict, string Label);

    public SavesPage()
    {
        InitializeComponent();
        HeaderTitle.Text = T("存档管理", "Save Manager", "セーブ管理");
        GameBox.Header = T("游戏实例", "Game instance", "ゲームのインスタンス");
        GameBox.DisplayMemberPath = nameof(GameRow.Label);
        TargetBox.Header = T("存档目标", "Save target", "セーブ先");
        NewTargetButton.Content = T("新建", "New Target", "新規");
        UnlinkedButton.Content = T("找回失联存档…", "Recover unlinked saves…", "未関連付けのセーブを復旧…");
        SyncButton.Content = WebDavText.Sync;
        BatchSyncButton.Content = T("批量同步…", "Batch Sync…", "一括同期…");
        CancelBatchButton.Content = T("取消同步", "Cancel Sync", "同期をキャンセル");
        AutoSyncCheckBox.Content = WebDavText.Automatic;
        ImportButton.Label = T("导入", "Import", "インポート");
        ExportButton.Label = T("导出", "Export", "エクスポート");
        BackupButton.Label = T("备份", "Back Up", "バックアップ");
        HistoryButton.Label = T("历史", "History", "履歴");
        MigrateButton.Label = T("迁移旧版 PC 存档", "Migrate legacy PC saves", "旧PCセーブを移行");
        ClearButton.Label = T("清空存档", "Clear saves", "セーブを消去");
        OpenButton.Label = T("打开文件夹", "Open folder", "フォルダーを開く");
        RefreshButton.Label = T("刷新", "Refresh", "更新");
        FilesTitle.Text = T("存档文件", "Save files", "セーブファイル");
        CopyButton.Label = T("复制", "Copy", "コピー");
        RenameButton.Label = T("改名", "Rename", "名前を変更");
        DeleteButton.Label = T("删除", "Delete", "削除");
        FileExportButton.Label = ExportButton.Label;
        ImportButton.Flyout = Menu(
            (T("目录…", "Folder…", "フォルダー…"), ImportDirectory),
            (T("文件…", "Files…", "ファイル…"), ImportFiles),
            (T("ZIP 归档…", "ZIP archive…", "ZIP アーカイブ…"), ImportZip));
        ExportButton.Flyout = Menu(
            (T("目录…", "Folder…", "フォルダー…"), () => Export(SaveExportLayout.Directory)),
            (T("ZIP 归档…", "ZIP archive…", "ZIP アーカイブ…"), () => Export(SaveExportLayout.Zip)));

        GameBox.ItemsSource = GameLibrary.ScanGames(App.DataRoot)
            .Select(game => new GameRow(game, $"{game.GetDisplayTitle(lang)} · {game.InstanceId}")).ToArray();
        if (GameBox.Items.Count > 0)
            GameBox.SelectedIndex = 0;
        UpdateButtons();
        ApplyOnlineFeaturesState();
        Unloaded += (_, _) =>
        {
            identification?.Cancel();
            batchStop?.Cancel();
            _allCgManifestStop?.Cancel();
            _allCgDownloadStop?.Cancel();
        };
    }

    private string T(string cn, string en, string ja) => Strings.T(lang, cn, en, ja);

    private MenuFlyout Menu(params (string Label, Func<Task> Action)[] commands)
    {
        var flyout = new MenuFlyout();
        foreach (var command in commands)
        {
            var item = new MenuFlyoutItem { Text = command.Label };
            item.Click += async (_, _) => await Run(command.Action);
            flyout.Items.Add(item);
        }
        return flyout;
    }

    private async void SyncButton_Click(object sender, RoutedEventArgs e) => await RunWebDav(async () =>
    {
        if (Game is not { } game)
            return;
        ShowSyncing();
        using var timeout = new CancellationTokenSource(TimeSpan.FromMinutes(5));
        try
        {
            var result = await App.WebDav.SyncAsync(game, timeout.Token);
            ReloadFiles();
            WebDavText.ShowStatus(WebDavSyncStatus.ForResult(lang, result));
        }
        catch (WebDavAmbiguousCollectionException ex)
        {
            await ShowSyncResultsAsync(new([new(game, null) { Failure = ex }], ex.Collections, false));
        }
    });

    private void AutoSync_Click(object sender, RoutedEventArgs e)
    {
        if (Game is not { } game)
            return;
        try { App.WebDav.SetAutomatic(game, AutoSyncCheckBox.IsChecked == true); }
        catch (Exception ex)
        {
            AutoSyncCheckBox.IsChecked = App.WebDav.IsAutomatic(game);
            App.MainAppWindow?.ShowBanner(WebDavText.Failed(ex), isError: true);
        }
    }

    private async void BatchSync_Click(object sender, RoutedEventArgs e) => await RunWebDav(async () =>
    {
        if (GameBox.ItemsSource is not IEnumerable<GameRow> rows)
            return;
        var games = new ListView
        {
            SelectionMode = ListViewSelectionMode.Multiple,
            IsMultiSelectCheckBoxEnabled = true,
            ItemsSource = rows,
            DisplayMemberPath = nameof(GameRow.Label),
            MaxHeight = 320,
        };
        var picker = new ContentDialog
        {
            XamlRoot = XamlRoot,
            Title = WebDavText.Title,
            Content = games,
            PrimaryButtonText = T("同步所选", "Sync Selected", "選択したゲームを同期"),
            SecondaryButtonText = T("同步全库", "Sync Entire Library", "ライブラリ全体を同期"),
            CloseButtonText = T("取消", "Cancel", "キャンセル"),
            IsPrimaryButtonEnabled = false,
        };
        games.SelectionChanged += (_, _) => picker.IsPrimaryButtonEnabled = games.SelectedItems.Count > 0;
        var choice = await picker.ShowAsync();
        if (choice == ContentDialogResult.None)
        {
            WebDavText.ShowStatus(WebDavSyncStatus.Cancelled(lang));
            return;
        }
        string[]? selected = choice == ContentDialogResult.Primary
            ? games.SelectedItems.Cast<GameRow>().Select(row => row.Game.InstanceId).ToArray() : null;
        ShowSyncing();
        using var stop = new CancellationTokenSource();
        batchStop = stop;
        CancelBatchButton.IsEnabled = true;
        CancelBatchButton.Visibility = Visibility.Visible;
        WebDavBatchResult batch;
        try { batch = await App.WebDav.SyncAllAsync(selected, stop.Token); }
        finally
        {
            batchStop = null;
            CancelBatchButton.Visibility = Visibility.Collapsed;
        }
        ReloadFiles();
        await ShowSyncResultsAsync(batch);
    });

    private async Task ShowSyncResultsAsync(WebDavBatchResult batch)
    {
        var finalStatus = WebDavSyncStatus.ForBatch(lang, batch);
        WebDavText.ShowStatus(finalStatus);
        if (XamlRoot is null)
            return;
        var details = new StackPanel { Spacing = 10 };
        if (batch.Cancelled || batch.Games.Count == 0)
            details.Children.Add(new TextBlock { Text = finalStatus.Message, TextWrapping = TextWrapping.Wrap });
        foreach (var result in batch.Games)
        {
            string status = WebDavSyncStatus.ForGame(lang, result);
            details.Children.Add(new TextBlock
            {
                Text = $"{result.Game.GetDisplayTitle(lang)} · {result.Game.InstanceId}\n{status}",
                TextWrapping = TextWrapping.Wrap,
            });
        }
        if (batch.RemoteOnly.Count > 0)
            details.Children.Add(new TextBlock { Text = T("仅远端存档", "Remote-only saves", "リモートにのみあるセーブ") });
        foreach (var collection in batch.RemoteOnly)
        {
            var label = new TextBlock { Text = collection.Name, TextWrapping = TextWrapping.Wrap, IsTextSelectionEnabled = true };
            var retrieve = new Button { Content = T("取回到独立文件夹", "Retrieve to Separate Folder", "別フォルダーに取得") };
            retrieve.Click += async (_, _) =>
            {
                retrieve.IsEnabled = false;
                try
                {
                    using var timeout = new CancellationTokenSource(TimeSpan.FromMinutes(5));
                    var (summary, directory) = await App.WebDav.RetrieveAsync(collection, timeout.Token);
                    var status = WebDavSyncStatus.ForResult(lang, summary);
                    label.Text = $"{collection.Name}\n{status.Message}\n{directory}";
                    WebDavText.ShowStatus(status);
                }
                catch (Exception ex)
                {
                    label.Text = $"{collection.Name}\n{WebDavText.Failed(ex)}";
                }
                finally { retrieve.IsEnabled = true; }
            };
            var row = new StackPanel { Spacing = 4 };
            row.Children.Add(label);
            row.Children.Add(retrieve);
            details.Children.Add(row);
        }
        await new ContentDialog
        {
            XamlRoot = XamlRoot,
            Title = T("同步结果", "Sync Results", "同期結果"),
            Content = new ScrollViewer { MaxHeight = 360, Content = details },
            CloseButtonText = T("关闭", "Close", "閉じる"),
        }.ShowAsync();
    }

    private void CancelBatch_Click(object sender, RoutedEventArgs e)
    {
        CancelBatchButton.IsEnabled = false;
        batchStop?.Cancel();
        App.MainAppWindow?.ShowBanner(T("正在结束当前文件…", "Finishing the current file…", "現在のファイルを完了しています…"),
            InfoBarSeverity.Informational);
    }

    private void ShowSyncing() => App.MainAppWindow?.ShowBanner(
        T("正在同步存档…", "Synchronizing saves…", "セーブを同期しています…"), InfoBarSeverity.Informational);

    private Task RunWebDav(Func<Task> operation) => Run(async () =>
    {
        try { await operation(); }
        catch (GameInstanceBusyException) { WebDavText.ShowStatus(WebDavSyncStatus.Skipped(lang)); }
        catch (OperationCanceledException) { WebDavText.ShowStatus(WebDavSyncStatus.Cancelled(lang)); }
        catch (Exception ex) { Show(WebDavText.Failed(ex), true); }
    });

    private void UpdateButtons()
    {
        SyncButton.IsEnabled = !busy && Game is not null && App.WebDav.IntegrationAvailable;
        BatchSyncButton.IsEnabled = !busy && App.WebDav.IntegrationAvailable;
        AutoSyncCheckBox.IsEnabled = !busy && Game is not null && App.WebDav.IntegrationAvailable;
        AutoSyncCheckBox.IsChecked = Game is { } selectedGame && App.WebDav.IsAutomatic(selectedGame);
        UpdateConflictsButton();
        GameBox.IsEnabled = !busy;
        TargetBox.IsEnabled = !busy && Game is not null;
        NewTargetButton.IsEnabled = !busy && Game is not null;
        UnlinkedButton.IsEnabled = !busy;
        EditSaveButton.IsEnabled = !busy && Game is { Engine: GameEngine.System4 } game &&
            EditorStore is { } store && !store.IsRunning(game);
        UpdateAllCgSaveButton();
        TargetCommands.IsEnabled = !busy && Target is not null;
        FileCommands.IsEnabled = !busy && File is not null;
    }

    private void UpdateConflictsButton()
    {
        IReadOnlyList<WebDavConflict> conflicts = [];
        if (Game is { } game && App.WebDav.IntegrationAvailable)
        {
            try { conflicts = App.WebDav.ListConflicts(game); }
            catch (Exception) { conflicts = []; }
        }
        if (conflicts.Count == 0)
        {
            ResolveConflictsButton.Visibility = Visibility.Collapsed;
            ResolveConflictsButton.IsEnabled = false;
            return;
        }
        ResolveConflictsButton.Content = T(
            $"解决同步冲突 ({conflicts.Count})",
            $"Resolve Conflicts ({conflicts.Count})",
            $"同期競合を解決 ({conflicts.Count})");
        ResolveConflictsButton.Visibility = Visibility.Visible;
        ResolveConflictsButton.IsEnabled = !busy;
    }

    private async void ResolveConflicts_Click(object sender, RoutedEventArgs e) =>
        await RunWebDav(ShowResolveConflictsAsync);

    private async Task ShowResolveConflictsAsync()
    {
        while (Game is { } game)
        {
            var conflicts = App.WebDav.ListConflicts(game);
            if (conflicts.Count == 0)
            {
                ReloadFiles();
                return;
            }

            var rows = conflicts.Select(conflict =>
            {
                string label = string.IsNullOrWhiteSpace(conflict.ConflictCopyPath)
                    ? conflict.RelativePath
                    : $"{conflict.RelativePath}  ({Path.GetFileName(conflict.ConflictCopyPath)})";
                return new ConflictRow(conflict, label);
            }).ToArray();

            var list = new ListView
            {
                MaxHeight = 260,
                SelectedIndex = 0,
                DisplayMemberPath = nameof(ConflictRow.Label),
                ItemsSource = rows,
            };
            var body = new StackPanel { Spacing = 8 };
            body.Children.Add(new TextBlock
            {
                Text = T(
                    "选择冲突的存档文件，决定保留本地版本（覆盖云端）或保留云端版本（先自动备份本地存档再替换）。",
                    "Select a conflicted save file to keep the local version (overwrite cloud) or keep the cloud version (backs up local saves first).",
                    "競合したセーブファイルを選択し、ローカル版を保持（クラウドを上書き）するか、クラウド版を保持（ローカルを自動バックアップ後に置換）するかを選んでください。"),
                TextWrapping = TextWrapping.Wrap,
            });
            body.Children.Add(list);

            var dialog = new ContentDialog
            {
                XamlRoot = XamlRoot,
                Title = T("解决 WebDAV 同步冲突", "Resolve WebDAV Sync Conflicts", "WebDAV 同期競合の解決"),
                Content = body,
                PrimaryButtonText = T("保留本地", "Keep Local", "ローカルを保持"),
                SecondaryButtonText = T("保留云端", "Keep Cloud", "クラウドを保持"),
                CloseButtonText = T("关闭", "Close", "閉じる"),
                DefaultButton = ContentDialogButton.Close,
                IsPrimaryButtonEnabled = rows.Length > 0,
                IsSecondaryButtonEnabled = rows.Length > 0,
            };
            list.SelectionChanged += (_, _) =>
            {
                bool selected = list.SelectedItem is ConflictRow;
                dialog.IsPrimaryButtonEnabled = selected;
                dialog.IsSecondaryButtonEnabled = selected;
            };

            var choice = await dialog.ShowAsync();
            if (choice == ContentDialogResult.None || list.SelectedItem is not ConflictRow chosen)
                return;

            bool keepLocal = choice == ContentDialogResult.Primary;
            var confirm = Dialog(
                keepLocal
                    ? T("保留本地版本", "Keep Local Version", "ローカル版を保持")
                    : T("保留云端版本", "Keep Cloud Version", "クラウド版を保持"),
                new TextBlock
                {
                    Text = keepLocal
                        ? T($"将使用本地的「{chosen.Conflict.RelativePath}」覆盖云端版本，并清理冲突副本。",
                            $"Upload your local \"{chosen.Conflict.RelativePath}\" to overwrite the cloud version and remove the conflict copy.",
                            $"ローカルの「{chosen.Conflict.RelativePath}」でクラウド版を上書きし、競合コピーを削除します。")
                        : T($"将先自动备份当前本地存档，再用云端版本替换「{chosen.Conflict.RelativePath}」，并清理冲突副本。",
                            $"Automatically back up local saves first, then replace \"{chosen.Conflict.RelativePath}\" with the cloud version and remove the conflict copy.",
                            $"先にローカルのセーブを自動バックアップしてから、「{chosen.Conflict.RelativePath}」をクラウド版で置き換え、競合コピーを削除します。"),
                    TextWrapping = TextWrapping.Wrap,
                },
                keepLocal
                    ? T("确认保留本地", "Confirm Keep Local", "ローカル保持を確認")
                    : T("确认保留云端", "Confirm Keep Cloud", "クラウド保持を確認"));
            confirm.DefaultButton = ContentDialogButton.Close;
            if (await confirm.ShowAsync() != ContentDialogResult.Primary)
                continue;

            App.MainAppWindow?.ShowBanner(
                T("正在解决同步冲突…", "Resolving sync conflict…", "同期競合を解決しています…"),
                InfoBarSeverity.Informational);
            using var timeout = new CancellationTokenSource(TimeSpan.FromMinutes(2));
            if (keepLocal)
                await App.WebDav.ResolveConflictKeepLocalAsync(game, chosen.Conflict.RelativePath, timeout.Token);
            else
                await App.WebDav.ResolveConflictKeepCloudAsync(game, chosen.Conflict.RelativePath, timeout.Token);

            ReloadFiles();
            Show(T(
                $"已解决同步冲突：{chosen.Conflict.RelativePath}",
                $"Resolved sync conflict: {chosen.Conflict.RelativePath}",
                $"同期競合を解決しました：{chosen.Conflict.RelativePath}"));
        }
    }

    internal void ApplyOnlineFeaturesState()
    {
        if (!AllCgSaveCatalog.IsOnlineConsentGranted(App.Settings))
        {
            _allCgManifestStop?.Cancel();
            _allCgDownloadStop?.Cancel();
            _allCgManifest = null;
            _selectedAllCgPack = null;
            UpdateAllCgSaveButton();
            return;
        }

        UpdateAllCgSaveButton();
        if (_allCgManifest is null && GameBox.Items.Count > 0)
            _ = LoadAllCgManifestAsync();
    }

    private async Task LoadAllCgManifestAsync()
    {
        if (!AllCgSaveCatalog.IsOnlineConsentGranted(App.Settings))
            return;

        _allCgManifestStop?.Cancel();
        CancellationTokenSource request = App.MainAppWindow is { } mainWindow
            ? CancellationTokenSource.CreateLinkedTokenSource(mainWindow.OnlineRequestsToken)
            : new CancellationTokenSource();
        CancellationToken ct = request.Token;
        _allCgManifestStop = request;

        try
        {
            AllCgSaveManifest manifest = await AllCgSaveCatalog.FetchManifestAsync(
                AllCgHttp,
                App.Settings,
                ct: ct,
                diskCachePath: AllCgSaveCatalog.GetDefaultManifestCachePath(App.DataRoot));
            if (!ReferenceEquals(_allCgManifestStop, request) || ct.IsCancellationRequested ||
                !AllCgSaveCatalog.IsOnlineConsentGranted(App.Settings))
            {
                return;
            }
            _allCgManifest = manifest;
            UpdateAllCgSaveButton();
        }
        catch (OperationCanceledException) when (ct.IsCancellationRequested)
        {
        }
        catch (Exception)
        {
            // Keep Save Manager fully usable offline without noisy errors on background lookup.
        }
        finally
        {
            if (ReferenceEquals(_allCgManifestStop, request))
                _allCgManifestStop = null;
            request.Dispose();
        }
    }

    private void UpdateAllCgSaveButton()
    {
        bool consent = AllCgSaveCatalog.IsOnlineConsentGranted(App.Settings);
        AllCgSavePack? pack = consent && _allCgManifest is not null && Game is { } game
            ? _allCgManifest.FindPack(AllCgSaveCatalog.ResolveGameId(game))
            : null;
        _selectedAllCgPack = pack;

        if (pack is null)
        {
            AllCgSaveButton.Visibility = Visibility.Collapsed;
            AllCgSaveButton.IsEnabled = false;
            ToolTipService.SetToolTip(AllCgSaveButton, null);
            return;
        }

        string sizeText = OnlineInstallMetadata.FormatSize(pack.Size);
        string sourceText = string.IsNullOrWhiteSpace(pack.Source) ? "2DFan" : pack.Source;
        bool running = Game is { } selected && EditorStore is { } store && store.IsRunning(selected);
        AllCgSaveButton.Content = T(
            $"在线全CG存档 · {sizeText}",
            $"Online All-CG Save · {sizeText}",
            $"オンライン全CGセーブ · {sizeText}");
        ToolTipService.SetToolTip(AllCgSaveButton, running
            ? RunningMessage()
            : T(
                $"下载并导入全CG存档（{pack.FileCount} 个文件，{sizeText}，来源：{sourceText}）",
                $"Download and import All-CG save ({pack.FileCount} file(s), {sizeText}, source: {sourceText})",
                $"全CGセーブをダウンロードしてインポート（{pack.FileCount} 件、{sizeText}、出典：{sourceText}）"));
        AllCgSaveButton.Visibility = Visibility.Visible;
        AllCgSaveButton.IsEnabled = !busy && Target is not null && !running;
    }

    private async void AllCgSave_Click(object sender, RoutedEventArgs e) => await Run(async () =>
    {
        if (!AllCgSaveCatalog.IsOnlineConsentGranted(App.Settings) ||
            Game is not { } game ||
            Target is not { } target ||
            _selectedAllCgPack is not { } pack)
        {
            return;
        }

        if (EditorStore is { } store && store.IsRunning(game))
        {
            Show(RunningMessage(), true);
            return;
        }

        string sizeText = OnlineInstallMetadata.FormatSize(pack.Size);
        string sourceText = string.IsNullOrWhiteSpace(pack.Source) ? "2DFan" : pack.Source;

        var details = new StackPanel { Spacing = 8 };
        details.Children.Add(new TextBlock
        {
            Text = $"{game.GetDisplayTitle(lang)} · {target.Name}",
            TextWrapping = TextWrapping.Wrap,
            FontWeight = Microsoft.UI.Text.FontWeights.SemiBold,
        });
        details.Children.Add(new TextBlock
        {
            Text = T(
                $"文件数量：{pack.FileCount} 个\n下载大小：{sizeText}\n存档来源：{sourceText}",
                $"Files: {pack.FileCount}\nDownload size: {sizeText}\nSource: {sourceText}",
                $"ファイル数：{pack.FileCount} 件\nダウンロードサイズ：{sizeText}\n出典：{sourceText}"),
            TextWrapping = TextWrapping.Wrap,
        });
        details.Children.Add(new TextBlock
        {
            Text = T(
                "导入前会自动备份当前存档目标中的已有存档。全CG存档会与现有存档合并，仅覆盖同名文件，其他存档槽位将保留；您可随时在「历史」中恢复原存档。",
                "Existing saves in the selected target will be backed up automatically first. Matching files will be overwritten while unrelated save slots are preserved, and you can restore the backup anytime from History.",
                "インポート前に現在のセーブ先の既存セーブを自動バックアップします。同名ファイルのみ上書きしてマージされ、他のセーブスロットは保持されます。元のセーブはいつでも「履歴」から復元できます。"),
            TextWrapping = TextWrapping.Wrap,
        });
        if (pack.Files.Count > 0)
        {
            string preview = string.Join(", ", pack.Files.Take(8));
            if (pack.Files.Count > 8)
                preview += T($" 等共 {pack.Files.Count} 个文件", $" (+{pack.Files.Count - 8} more)", $" ほか計 {pack.Files.Count} 件");
            details.Children.Add(new TextBlock
            {
                Text = T($"包含文件：{preview}", $"Includes: {preview}", $"含まれるファイル：{preview}"),
                TextWrapping = TextWrapping.Wrap,
                FontSize = 12,
                Opacity = 0.75,
            });
        }

        var confirm = Dialog(
            T("导入在线全CG存档", "Import Online All-CG Save", "オンライン全CGセーブをインポート"),
            details,
            T("备份并导入", "Back Up & Import", "バックアップしてインポート"));
        confirm.DefaultButton = ContentDialogButton.Close;

        if (await confirm.ShowAsync() != ContentDialogResult.Primary)
            return;

        if (!AllCgSaveCatalog.IsOnlineConsentGranted(App.Settings))
            return;

        if (EditorStore is { } currentStore && currentStore.IsRunning(game))
        {
            Show(RunningMessage(), true);
            return;
        }

        using CancellationTokenSource downloadCts = App.MainAppWindow is { } mainWindow
            ? CancellationTokenSource.CreateLinkedTokenSource(mainWindow.OnlineRequestsToken)
            : new CancellationTokenSource();
        CancellationToken ct = downloadCts.Token;
        _allCgDownloadStop = downloadCts;
        string tempZipPath = Path.Combine(
            PortablePaths.GetCacheDirectory(App.DataRoot),
            $"allcgsave-{pack.GameId}-{Guid.NewGuid():N}.zip");

        try
        {
            App.MainAppWindow?.ShowBanner(
                T($"正在下载全CG存档（{sizeText}）…", $"Downloading All-CG save ({sizeText})…", $"全CGセーブをダウンロード中（{sizeText}）…"),
                InfoBarSeverity.Informational);

            await AllCgSaveCatalog.DownloadAndVerifyAsync(
                AllCgHttp,
                App.Settings,
                pack,
                tempZipPath,
                ct: ct);

            App.MainAppWindow?.ShowBanner(
                T("SHA-256 校验通过，正在自动备份并导入全CG存档…",
                    "SHA-256 verified. Backing up and importing All-CG save…",
                    "SHA-256 検証完了。自動バックアップして全CGセーブをインポート中…"),
                InfoBarSeverity.Informational);

            AllCgSaveInstallResult result = await AllCgSaveCatalog.InstallVerifiedZipAsync(
                saves,
                game,
                target,
                tempZipPath,
                pack,
                ct);

            ReloadFiles();

            string successMessage = result.Backup is not null
                ? T($"已导入全CG存档（{result.ImportedFileCount} 个文件），原存档已自动备份。",
                    $"Imported All-CG save ({result.ImportedFileCount} file(s)). Existing saves were backed up automatically.",
                    $"全CGセーブをインポートしました（{result.ImportedFileCount} 件）。元のセーブは自動バックアップされました。")
                : T($"已导入全CG存档（{result.ImportedFileCount} 个文件）。",
                    $"Imported All-CG save ({result.ImportedFileCount} file(s)).",
                    $"全CGセーブをインポートしました（{result.ImportedFileCount} 件）。");
            Show(successMessage);
        }
        catch (GameInstanceBusyException ex) when (ex.IsRunning)
        {
            Show(RunningMessage(), true);
        }
        catch (OperationCanceledException) when (ct.IsCancellationRequested)
        {
            App.MainAppWindow?.ShowBanner(
                T("已取消下载全CG存档。", "All-CG save download canceled.", "全CGセーブのダウンロードをキャンセルしました。"),
                InfoBarSeverity.Informational);
        }
        finally
        {
            if (ReferenceEquals(_allCgDownloadStop, downloadCts))
                _allCgDownloadStop = null;
            try
            {
                if (System.IO.File.Exists(tempZipPath))
                    System.IO.File.Delete(tempZipPath);
            }
            catch (IOException) { }
            catch (UnauthorizedAccessException) { }
        }
    });

    private async Task Run(Func<Task> operation)
    {
        if (busy)
            return;
        busy = true;
        UpdateButtons();
        try { await operation(); }
        catch (Exception ex) { Show(ErrorMessage(ex), true); }
        finally
        {
            busy = false;
            UpdateButtons();
        }
    }

    private static void Show(string text, bool error = false) => App.MainAppWindow?.ShowBanner(text, isError: error);

    private string ErrorMessage(Exception error) => string.IsNullOrWhiteSpace(error.Message)
        ? T($"操作失败（{error.GetType().Name}，0x{error.HResult:X8}）。",
            $"The operation failed ({error.GetType().Name}, 0x{error.HResult:X8}).",
            $"操作に失敗しました（{error.GetType().Name}、0x{error.HResult:X8}）。")
        : error.Message;

    private void GameChanged(object sender, SelectionChangedEventArgs e)
    {
        if (loading)
            return;
        try { ReloadTargets(); } catch (Exception ex) { Show(ErrorMessage(ex), true); }
    }

    private void ReloadTargets()
    {
        loading = true;
        try
        {
            var targets = Game is { } game
                ? saves.ListTargets(game).Select(target => target.Id.Profile == "default"
                    ? target with { Name = T("默认", "Default", "既定") }
                    : target).ToArray()
                : [];
            TargetBox.ItemsSource = targets;
            TargetBox.SelectedItem = targets.FirstOrDefault(target => target.IsSelected);
        }
        finally { loading = false; }
        ReloadFiles();
    }

    private void TargetChanged(object sender, SelectionChangedEventArgs e)
    {
        if (loading || Game is not { } game || Target is not { } target)
            return;
        try
        {
            saves.SelectTarget(game, target.Id);
            ReloadFiles();
        }
        catch (Exception ex)
        {
            Show(ErrorMessage(ex), true);
            try { ReloadTargets(); } catch (Exception refreshError) { Show(ErrorMessage(refreshError), true); }
        }
    }

    private void ReloadFiles()
    {
        identification?.Cancel();
        FileInfo.Text = "";
        TargetPath.Text = Target?.Directory ?? T("没有可用的游戏实例。", "No game instances available.", "ゲームがありません。");
        FilesList.ItemsSource = Target is { } target ? saves.ListFiles(target.Id).Select(file =>
            new FileRow(file, file.RelativePath, $"{file.Size:N0} B  ·  {file.LastModifiedUtc.ToLocalTime():g}")).ToArray() : [];
        UpdateButtons();
    }

    private async void FileChanged(object sender, SelectionChangedEventArgs e)
    {
        identification?.Cancel();
        UpdateButtons();
        FileInfo.Text = "";
        if (Target is not { } target || File is not { } file)
            return;
        using var request = new CancellationTokenSource();
        identification = request;
        try
        {
            var result = await saves.IdentifyAsync(target.Id, file.RelativePath, request.Token);
            if (request.IsCancellationRequested)
                return;
            string kind = result.Kind switch
            {
                SaveFileKind.Unknown => T("未知格式", "Unknown format", "不明な形式"),
                SaveFileKind.Gsave => "gsave",
                SaveFileKind.Rsm => "RSM",
                SaveFileKind.JsonDebug => T("JSON 调试存档（不是 PC 存档）", "JSON debug save (not a PC save)", "JSON デバッグセーブ（PC 形式ではありません）"),
                SaveFileKind.SerializeStruct => "SerializeStruct",
                SaveFileKind.System3 => "System 3",
                SaveFileKind.System35 => "System 3.5",
                _ => T("引擎状态", "Engine state", "エンジン状態"),
            };
            FileInfo.Text = kind + (result.Version is { } version ? $" v{version}" : "") +
                (result.Encrypted == true ? " · " + T("已加密", "Encrypted", "暗号化") : "");
        }
        catch (OperationCanceledException) when (request.IsCancellationRequested) { }
        catch (Exception ex) { if (!request.IsCancellationRequested) FileInfo.Text = ErrorMessage(ex); }
        finally { if (identification == request) identification = null; }
    }

    private ContentDialog Dialog(string title, object content, string primary) => new()
    {
        XamlRoot = XamlRoot, Title = title, Content = content, PrimaryButtonText = primary,
        CloseButtonText = T("取消", "Cancel", "キャンセル"),
    };

    private async Task<bool> Confirm(string title, string detail, string action) =>
        await Dialog(title, new TextBlock { Text = detail, TextWrapping = TextWrapping.Wrap }, action).ShowAsync() == ContentDialogResult.Primary;

    private async void NewTarget_Click(object sender, RoutedEventArgs e) => await Run(async () =>
    {
        if (Game is not { } game)
            return;
        var name = new TextBox { Header = T("目标名称", "Target name", "セーブ先の名前") };
        if (await Dialog(T("新建存档目标", "New save target", "セーブ先を作成"), name, T("创建", "Create", "作成")).ShowAsync() != ContentDialogResult.Primary)
            return;
        saves.SelectTarget(game, saves.CreateTarget(game, name.Text).Id);
        ReloadTargets();
    });

    private static TPicker Initialize<TPicker>(TPicker picker) where TPicker : class
    {
        var window = App.MainAppWindow ?? throw new InvalidOperationException("The main window is unavailable.");
        InitializeWithWindow.Initialize(picker, window.WindowHandle);
        return picker;
    }

    private static FolderPicker Folder()
    {
        var picker = Initialize(new FolderPicker());
        picker.FileTypeFilter.Add("*");
        return picker;
    }

    private async Task ImportDirectory()
    {
        if (await Folder().PickSingleFolderAsync() is { } path)
            await Import(new SaveImportSource.Directory(path.Path));
    }

    private async Task ImportFiles()
    {
        var picker = Initialize(new FileOpenPicker());
        picker.FileTypeFilter.Add("*");
        var files = await picker.PickMultipleFilesAsync();
        if (files.Count > 0)
            await Import(new SaveImportSource.Files(files.Select(file => file.Path).ToArray()));
    }

    private async Task ImportZip()
    {
        var picker = Initialize(new FileOpenPicker());
        picker.FileTypeFilter.Add(".zip");
        if (await picker.PickSingleFileAsync() is { } file)
            await Import(new SaveImportSource.Zip(file.Path));
    }

    private async Task Import(SaveImportSource source)
    {
        if (Target is { } target)
            await Apply(await saves.PlanImportAsync(target.Id, source, default));
    }

    private async Task Apply(SaveChangePlan plan)
    {
        var policy = SaveConflictPolicy.Reject;
        if (plan.Conflicts.Count > 0)
        {
            string detail = string.Join(Environment.NewLine, plan.Conflicts.Take(12));
            if (plan.Conflicts.Count > 12)
                detail += $"\n… ({plan.Conflicts.Count})";
            var dialog = Dialog(T("处理同名存档", "Resolve save conflicts", "同名セーブの処理"),
                new TextBlock { Text = detail, TextWrapping = TextWrapping.Wrap },
                T("覆盖", "Overwrite", "上書き"));
            dialog.SecondaryButtonText = T("跳过冲突", "Skip conflicts", "競合をスキップ");
            var answer = await dialog.ShowAsync();
            if (answer == ContentDialogResult.None)
                return;
            policy = answer == ContentDialogResult.Primary ? SaveConflictPolicy.Overwrite : SaveConflictPolicy.Skip;
        }
        ShowResult(await saves.ApplyAsync(plan, policy, default));
    }

    private void ShowResult(SaveChangeResult result)
    {
        ReloadFiles();
        Show(T($"写入 {result.Written}，移除 {result.Removed}，跳过 {result.Skipped}。",
            $"Written: {result.Written}; removed: {result.Removed}; skipped: {result.Skipped}.",
            $"書き込み {result.Written}、削除 {result.Removed}、スキップ {result.Skipped}。"));
    }

    private async Task Export(SaveExportLayout layout)
    {
        string? relativePath = layout == SaveExportLayout.File ? File?.RelativePath : null;
        if (Target is not { } target || (layout == SaveExportLayout.File && relativePath is null))
            return;
        var formatDialog = Dialog(T("导出格式", "Export format", "エクスポート形式"),
            T("原样导出保留 AliceHub 存档。PC 格式用于原版游戏。", "Raw preserves AliceHub saves. PC format is for original games.", "そのまま出力は AliceHub 形式、PC 形式はオリジナル用です。"),
            T("原样", "Raw", "そのまま"));
        formatDialog.SecondaryButtonText = T("PC 格式", "PC format", "PC 形式");
        var format = await formatDialog.ShowAsync();
        if (format == ContentDialogResult.None)
            return;

        string? destination;
        bool overwrite = false;
        if (layout == SaveExportLayout.Directory)
        {
            destination = (await Folder().PickSingleFolderAsync())?.Path;
            if (destination is not null && Directory.EnumerateFileSystemEntries(destination).Any())
            {
                overwrite = await Confirm(T("导出到现有目录", "Export to an existing folder", "既存フォルダーに出力"),
                    T("若有同名文件，将被覆盖。", "Files with the same name will be overwritten.", "同名ファイルは上書きされます。"),
                    T("继续", "Continue", "続行"));
                if (!overwrite)
                    return;
            }
        }
        else
        {
            string name = layout == SaveExportLayout.Zip ? "saves.zip" : Path.GetFileName(relativePath!);
            string? folder = (await Folder().PickSingleFolderAsync())?.Path;
            if (folder is null)
                return;
            var input = new TextBox { Text = name, Header = T("文件名", "File name", "ファイル名") };
            if (await Dialog(ExportButton.Label, input, ExportButton.Label).ShowAsync() != ContentDialogResult.Primary)
                return;
            name = input.Text;
            if (string.IsNullOrWhiteSpace(name) || name.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0 ||
                name.Contains('/') || name.Contains('\\') || name is "." or "..")
                throw new IOException(T("无效的文件名。", "Invalid file name.", "ファイル名が無効です。"));
            if (layout == SaveExportLayout.Zip && !name.EndsWith(".zip", StringComparison.OrdinalIgnoreCase))
                name += ".zip";
            destination = Path.Combine(folder, name);
            if (System.IO.File.Exists(destination))
            {
                overwrite = await Confirm(T("覆盖", "Overwrite", "上書き"), name, T("覆盖", "Overwrite", "上書き"));
                if (!overwrite)
                    return;
            }
        }
        if (destination is null)
            return;

        var request = new SaveExportRequest(layout, format == ContentDialogResult.Primary ? SaveExportFormat.Raw : SaveExportFormat.Pc,
            destination, relativePath, overwrite);
        ShowExportResult(await Task.Run(() => saves.ExportAsync(target.Id, request, default)));
    }

    private void ShowExportResult(SaveExportResult result)
    {
        Show(T($"已导出 {result.Files} 个文件，转换 {result.Converted} 个，跳过 {result.Skipped} 个。",
            $"Exported {result.Files} file(s); converted {result.Converted}; skipped {result.Skipped}.",
            $"{result.Files} ファイルをエクスポート（変換 {result.Converted}、スキップ {result.Skipped}）。"));
    }

    private async void FileExport_Click(object sender, RoutedEventArgs e) => await Run(() => Export(SaveExportLayout.File));

    private async void Backup_Click(object sender, RoutedEventArgs e) => await Run(async () =>
    {
        if (Target is { } target)
        {
            await saves.CreateBackupAsync(target.Id, default);
            Show(T("已创建备份。", "Backup created.", "バックアップを作成しました。"));
        }
    });

    private async void History_Click(object sender, RoutedEventArgs e) => await Run(ShowBackupHistoryAsync);

    private async Task ShowBackupHistoryAsync()
    {
        while (Target is { } target)
        {
            var entries = saves.ListBackups(target.Id);
            if (entries.Count == 0)
            {
                Show(T("没有备份。", "No backups yet.", "バックアップがありません。"));
                return;
            }
            var list = new ListView
            {
                MaxHeight = 260,
                SelectedIndex = 0,
                DisplayMemberPath = nameof(BackupRow.Label),
                ItemsSource = entries.Select(backup => new BackupRow(backup,
                    $"{backup.CreatedUtc.ToLocalTime():g} · {backup.Size:N0} B")).ToArray(),
            };
            var dialog = Dialog(T("备份历史", "Backup history", "バックアップ履歴"), list, T("恢复", "Restore", "復元"));
            dialog.SecondaryButtonText = T("删除", "Delete", "削除");
            dialog.DefaultButton = ContentDialogButton.Close;
            list.SelectionChanged += (_, _) =>
            {
                bool selected = list.SelectedItem is BackupRow;
                dialog.IsPrimaryButtonEnabled = selected;
                dialog.IsSecondaryButtonEnabled = selected;
            };
            var choice = await dialog.ShowAsync();
            if (choice == ContentDialogResult.None || list.SelectedItem is not BackupRow entry)
                return;

            if (choice == ContentDialogResult.Secondary)
            {
                var deleteConfirm = Dialog(
                    T("删除备份", "Delete backup", "バックアップを削除"),
                    new TextBlock
                    {
                        Text = T(
                            $"确定要永久删除备份「{entry.Label}」吗？此操作无法撤销。",
                            $"Permanently delete backup \"{entry.Label}\"? This cannot be undone.",
                            $"バックアップ「{entry.Label}」を完全に削除しますか？この操作は元に戻せません。"),
                        TextWrapping = TextWrapping.Wrap,
                    },
                    T("删除", "Delete", "削除"));
                deleteConfirm.DefaultButton = ContentDialogButton.Close;
                if (await deleteConfirm.ShowAsync() != ContentDialogResult.Primary)
                    continue;
                await saves.DeleteBackupAsync(target.Id, entry.Backup.Id, default);
                Show(T("已删除备份。", "Backup deleted.", "バックアップを削除しました。"));
                if (saves.ListBackups(target.Id).Count == 0)
                    return;
                continue;
            }

            var plan = await saves.PlanRestoreAsync(target.Id, entry.Backup.Id, default);
            if (plan.FilesToRemove == 0)
            {
                await Apply(plan);
                return;
            }
            var confirm = Dialog(T("恢复原始存档", "Restore Original Saves", "元のセーブを復元"),
                new TextBlock { Text = T($"将覆盖 {plan.Conflicts.Count} 个文件并移除备份中不存在的 {plan.FilesToRemove} 个文件。",
                    $"This replaces {plan.Conflicts.Count} file(s) and removes {plan.FilesToRemove} file(s) absent from this backup.",
                    $"{plan.Conflicts.Count} ファイルを上書きし、バックアップにない {plan.FilesToRemove} ファイルを削除します。"), TextWrapping = TextWrapping.Wrap },
                T("确认恢复", "Confirm Restore", "復元を確認"));
            if (await confirm.ShowAsync() == ContentDialogResult.Primary)
                ShowResult(await saves.ApplyAsync(plan, SaveConflictPolicy.Overwrite, default));
            return;
        }
    }

    private async Task ChangeFile(SaveFileAction action)
    {
        if (Target is not { } target || File is not { } file)
            return;
        string? name = null;
        if (action is SaveFileAction.Copy or SaveFileAction.Rename)
        {
            string label = action == SaveFileAction.Copy ? CopyButton.Label : RenameButton.Label;
            var input = new TextBox { Text = file.RelativePath, Header = T("目标相对路径", "Destination relative path", "保存先の相対パス") };
            if (await Dialog(label, input, label).ShowAsync() != ContentDialogResult.Primary)
                return;
            name = input.Text;
        }
        else if (!await Confirm(DeleteButton.Label, file.RelativePath, DeleteButton.Label))
            return;
        await Apply(saves.PlanFileChange(target.Id, new(action, file.RelativePath, name)));
    }

    private async void Copy_Click(object sender, RoutedEventArgs e) => await Run(() => ChangeFile(SaveFileAction.Copy));
    private async void Rename_Click(object sender, RoutedEventArgs e) => await Run(() => ChangeFile(SaveFileAction.Rename));
    private async void Delete_Click(object sender, RoutedEventArgs e) => await Run(() => ChangeFile(SaveFileAction.Delete));

    private async void Clear_Click(object sender, RoutedEventArgs e) => await Run(async () =>
    {
        if (Target is not { } target)
            return;
        var plan = saves.PlanFileChange(target.Id, new(SaveFileAction.Clear));
        if (plan.FilesToRemove == 0)
        {
            Show(T("没有可清空的存档。", "No saves to clear.", "消去するセーブがありません。"));
            return;
        }
        var confirm = Dialog(
            ClearButton.Label,
            new TextBlock
            {
                Text = $"{target.Name} · {plan.FilesToRemove} " + T(
                    "个文件将被删除。清空前会自动创建备份。",
                    "file(s) will be deleted. A backup will be created automatically before clearing.",
                    "ファイルが削除されます。消去前に自動バックアップを作成します。"),
                TextWrapping = TextWrapping.Wrap,
            },
            ClearButton.Label);
        confirm.DefaultButton = ContentDialogButton.Close;
        if (await confirm.ShowAsync() != ContentDialogResult.Primary)
            return;
        if (saves.ListFiles(target.Id).Count > 0)
            await saves.CreateBackupAsync(target.Id, default);
        var result = await saves.ApplyAsync(plan, SaveConflictPolicy.Reject, default);
        ReloadFiles();
        Show(T(
            $"已自动备份并清空 {result.Removed} 个存档文件。",
            $"Backed up and cleared {result.Removed} save file(s).",
            $"自動バックアップを作成し、{result.Removed} 件のセーブを消去しました。"));
    });

    private async void Migrate_Click(object sender, RoutedEventArgs e) => await Run(async () =>
    {
        if (Target is { } target && await Confirm(MigrateButton.Label,
            T("复制游戏目录中的旧存档并规范化文件名，保留同名存档。",
                "Copy legacy saves from the game folder and normalize names without overwriting saves.",
                "ゲームフォルダーから旧セーブをコピーして名前を正規化します。同名セーブは上書きしません。"), MigrateButton.Label))
            ShowResult(await saves.MigrateLegacyPcAsync(target.Id, default));
    });

    private async void Open_Click(object sender, RoutedEventArgs e) => await Run(() =>
    {
        if (Target is { } target)
        {
            if (!Directory.Exists(target.Directory))
                throw new DirectoryNotFoundException(target.Directory);
            EngineLauncher.OpenInExplorer(target.Directory);
        }
        return Task.CompletedTask;
    });

    private async void Refresh_Click(object sender, RoutedEventArgs e) => await Run(() =>
    {
        ReloadTargets();
        if (AllCgSaveCatalog.IsOnlineConsentGranted(App.Settings) && _allCgManifest is null && GameBox.Items.Count > 0)
            _ = LoadAllCgManifestAsync();
        return Task.CompletedTask;
    });
}
