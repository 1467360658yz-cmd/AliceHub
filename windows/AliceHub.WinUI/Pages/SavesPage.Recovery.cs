using AliceHub.Core;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;

namespace AliceHub.WinUI.Pages;

public sealed partial class SavesPage
{
    private async void Unlinked_Click(object sender, RoutedEventArgs e) => await Run(async () =>
    {
        string title = T("失联存档", "Unlinked saves", "未関連付けのセーブ");
        var sources = await Task.Run(saves.ListUnlinkedSaves);
        if (sources.Count == 0)
        {
            Show(T("未找到失联存档。", "No unlinked saves found.", "未関連付けのセーブはありません。"));
            return;
        }

        var selector = new ComboBox { HorizontalAlignment = HorizontalAlignment.Stretch };
        foreach (var item in sources)
        {
            string kind = item.Kind switch
            {
                SaveRecoveryKind.Backup => T("备份", "Backup", "バックアップ"),
                SaveRecoveryKind.Profile => T("自定义目标", "Custom target", "カスタムセーブ先"),
                _ => T("原联接目录", "Former linked folder", "以前のリンク先"),
            };
            selector.Items.Add(new ComboBoxItem { Content = $"{kind} · {item.Target} · {item.Location}", Tag = item });
        }
        var detail = new TextBlock { TextWrapping = TextWrapping.Wrap, IsTextSelectionEnabled = true };
        var list = new ListView { SelectionMode = ListViewSelectionMode.Single, MaxHeight = 220 };
        var content = new StackPanel { Spacing = 8, Children =
        {
            new TextBlock
            {
                TextWrapping = TextWrapping.Wrap,
                Text = T("来源只读。选中文件可单独导出，未选择时导出整个 ZIP。导入会预览全部文件并跳过冲突。",
                    "Sources are read-only. Select a file to export it, or leave the list unselected to export a ZIP. Import previews all files and skips conflicts.",
                    "元データは読み取り専用です。選択したファイルのみ、または未選択で全体を ZIP に出力します。インポート前に全件を確認し、競合はスキップします。"),
            }, selector, detail, list,
        } };
        var dialog = Dialog(title, new ScrollViewer { Content = content, MaxHeight = 420 },
            T("导出…", "Export…", "エクスポート…"));
        dialog.SecondaryButtonText = T("导入副本…", "Import a copy…", "コピーをインポート…");
        dialog.IsSecondaryButtonEnabled = GameBox.Items.Count != 0;
        selector.SelectionChanged += (_, _) =>
        {
            if ((selector.SelectedItem as ComboBoxItem)?.Tag is not SaveRecoveryItem item)
                return;
            string unknown = T("未记录", "Not recorded", "記録なし");
            detail.Text = item.Location + "\n" + T("存档标识", "Save identity", "セーブ識別子") + $": {item.SaveIdentityKey ?? unknown}\n" +
                T("磁盘标识", "On-disk identifier", "ディスク上の識別子") + $": {item.StoredIdentity}\n" +
                T("上次记录的外部路径", "Last recorded external path", "最後に記録された外部パス") + $": {item.ExternalPath ?? unknown}";
            list.Items.Clear();
            foreach (var file in item.Files)
                list.Items.Add(new ListViewItem
                {
                    Content = $"{file.RelativePath} · {file.Size:N0} B · {file.LastModifiedUtc.ToLocalTime():g}", Tag = file,
                });
        };
        selector.SelectedIndex = 0;
        var action = await dialog.ShowAsync();
        if ((selector.SelectedItem as ComboBoxItem)?.Tag is not SaveRecoveryItem selected)
            return;
        if (action == ContentDialogResult.Primary)
            await ExportRecoveryAsync(selected, (list.SelectedItem as ListViewItem)?.Tag as SaveFileInfo);
        else if (action == ContentDialogResult.Secondary)
            await CopyRecoveryAsync(selected);
    });

    private async Task ExportRecoveryAsync(SaveRecoveryItem item, SaveFileInfo? file)
    {
        SaveExportFormat format = SaveExportFormat.Raw;
        bool archive = item.Kind == SaveRecoveryKind.Backup || file is null;
        if (item.PcEngine != GameEngine.Unknown)
        {
            var choice = Dialog(ExportButton.Label,
                T("原样导出保留现有格式。PC 格式用于原版游戏，可能跳过辅助文件。",
                    "Raw keeps the current format. PC format is for the original game and may skip support files.",
                    "そのまま出力すると現在の形式を保持します。PC 形式はオリジナル用で、補助ファイルを除外する場合があります。"),
                T("原样", "Raw", "そのまま"));
            choice.SecondaryButtonText = T("PC 格式", "PC format", "PC 形式");
            var answer = await choice.ShowAsync();
            if (answer == ContentDialogResult.None)
                return;
            if (answer == ContentDialogResult.Secondary)
                format = SaveExportFormat.Pc;
        }
        string name = item.Kind == SaveRecoveryKind.Backup ? item.Files[0].RelativePath :
            (archive ? "recovered-saves.zip" : Path.GetFileName(file!.RelativePath));
        string? folder = (await Folder().PickSingleFolderAsync())?.Path;
        if (folder is null)
            return;
        var input = new TextBox { Text = name, Header = T("新文件名", "New file name", "新しいファイル名") };
        if (await Dialog(ExportButton.Label, input, ExportButton.Label).ShowAsync() != ContentDialogResult.Primary)
            return;
        name = input.Text;
        if (string.IsNullOrWhiteSpace(name) || name.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0 || name is "." or "..")
            throw new IOException(T("无效的文件名。", "Invalid file name.", "ファイル名が無効です。"));
        if (archive && !name.EndsWith(".zip", StringComparison.OrdinalIgnoreCase))
            name += ".zip";
        var request = new SaveExportRequest(archive ? SaveExportLayout.Zip : SaveExportLayout.File,
            format, Path.Combine(folder, name), file?.RelativePath);
        ShowExportResult(await Task.Run(() => saves.ExportRecoveryAsync(item.Location, request, default)));
    }

    private async Task CopyRecoveryAsync(SaveRecoveryItem item)
    {
        var gameBox = new ComboBox { Header = T("目标实例", "Destination instance", "宛先インスタンス"), DisplayMemberPath = nameof(GameRow.Label) };
        var targetBox = new ComboBox { Header = T("目标存档目录", "Destination save target", "宛先セーブ先"), DisplayMemberPath = nameof(SaveTarget.Name) };
        gameBox.ItemsSource = GameBox.ItemsSource;
        var error = new TextBlock { TextWrapping = TextWrapping.Wrap };
        var dialog = Dialog(T("导入存档副本", "Import a save copy", "セーブのコピーをインポート"),
            new StackPanel { Spacing = 8, Children = { gameBox, targetBox, error } }, T("检查冲突", "Check conflicts", "競合を確認"));
        dialog.IsPrimaryButtonEnabled = false;
        gameBox.SelectionChanged += (_, _) =>
        {
            dialog.IsPrimaryButtonEnabled = false;
            targetBox.ItemsSource = null;
            error.Text = "";
            if (gameBox.SelectedItem is not GameRow row)
                return;
            try
            {
                targetBox.ItemsSource = saves.ListTargets(row.Game).Select(target => target.Id.Profile == "default"
                    ? target with { Name = T("默认", "Default", "既定") } : target).ToArray();
                targetBox.SelectedIndex = -1;
            }
            catch (Exception ex) { error.Text = ErrorMessage(ex); }
        };
        targetBox.SelectionChanged += (_, _) => dialog.IsPrimaryButtonEnabled = targetBox.SelectedItem is SaveTarget;
        if (await dialog.ShowAsync() != ContentDialogResult.Primary || targetBox.SelectedItem is not SaveTarget target)
            return;
        var plan = await saves.PlanRecoveryCopyAsync(item.Location, target.Id, default);
        var conflicts = plan.Conflicts.ToHashSet(StringComparer.OrdinalIgnoreCase);
        int count = plan.FilesToWrite - conflicts.Count;
        string copy = T("复制", "Copy", "コピー");
        string skip = T("跳过", "Skip", "スキップ");
        var preview = new StackPanel { Spacing = 8, Children =
        {
            new TextBlock { Text = plan.DestinationDirectory, TextWrapping = TextWrapping.Wrap, IsTextSelectionEnabled = true },
            new TextBlock
            {
                TextWrapping = TextWrapping.Wrap,
                Text = T($"将复制 {count} 个文件，跳过 {conflicts.Count} 个冲突。",
                    $"Copy {count} files and skip {conflicts.Count} conflicts.",
                    $"{count} 件をコピーし、{conflicts.Count} 件の競合をスキップします。"),
            },
            new ListView
            {
                MaxHeight = 240,
                SelectionMode = ListViewSelectionMode.None,
                ItemsSource = plan.DestinationFiles.Select(path => $"{(conflicts.Contains(path) ? skip : copy)} · {path}").ToArray(),
            },
        } };
        var confirm = Dialog(T("确认复制", "Confirm copy", "コピーを確認"), preview,
            T("复制，不覆盖", "Copy without overwriting", "上書きせずにコピー"));
        confirm.IsPrimaryButtonEnabled = count > 0;
        if (await confirm.ShowAsync() != ContentDialogResult.Primary)
            return;
        ShowResult(await saves.ApplyAsync(plan, SaveConflictPolicy.Skip, default));
    }
}
