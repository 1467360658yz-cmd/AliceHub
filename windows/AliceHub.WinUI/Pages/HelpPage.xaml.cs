using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;

namespace AliceHub.WinUI.Pages;

public sealed partial class HelpPage : Page
{
    private sealed record LicenseEntry(string Title, string Path);

    internal static string PageTitle => App.T("帮助与关于", "Help & About", "ヘルプとバージョン情報");

    public HelpPage()
    {
        InitializeComponent();
        HeaderTitle.Text = PageTitle;
        string version = typeof(HelpPage).Assembly.GetName().Version?.ToString(3) ?? "—";
        string commit = AliceHubBuildInfo.GitCommit;
        if (commit == "unknown")
            commit = App.T("未知", "Unknown", "不明");
        BuildText.Text = App.T($"版本 {version} · WinUI 3\n提交 {commit}",
            $"Version {version} · WinUI 3\nCommit {commit}", $"バージョン {version} · WinUI 3\nコミット {commit}");
        CreditsText.Text = App.T(
            "AliceHub：TomorrowX6 与项目贡献者\nSystem 1–3 / 3.5：kichikuou（system3-sdl2、xsystem35-sdl2）\nSystem 4：Nunuhara Cabbage（xsystem4、libsys4）",
            "AliceHub: TomorrowX6 and project contributors\nSystem 1–3 / 3.5: kichikuou (system3-sdl2, xsystem35-sdl2)\nSystem 4: Nunuhara Cabbage (xsystem4, libsys4)",
            "AliceHub：TomorrowX6 とプロジェクトの貢献者\nSystem 1–3 / 3.5：kichikuou（system3-sdl2、xsystem35-sdl2）\nSystem 4：Nunuhara Cabbage（xsystem4、libsys4）");
        ContributorsLink.Content = App.T("查看贡献者", "View contributors", "貢献者を見る");
        CommunityTitle.Text = App.T("帮助与社区", "Help & Community", "ヘルプとコミュニティ");
        ManualText.Text = App.T("如果 System 4 游戏自带手册，请从游戏内的手册菜单打开；Windows 会用默认的 HTML 应用打开手册。",
            "If a System 4 game includes a manual, use the game's manual menu. Windows opens it with your default HTML app.",
            "System 4 のゲームにマニュアルが付属している場合は、ゲーム内のメニューから既定の HTML アプリで開けます。");
        GuideLink.Content = App.T("使用指南", "User guide", "ユーザーガイド");
        IssuesLink.Content = App.T("报告问题", "Report an issue", "問題を報告");
        QqText.Text = App.T("QQ 群：383917628", "QQ group: 383917628", "QQ グループ：383917628");
        LicensesTitle.Text = App.T("开源许可", "Open-source licenses", "オープンソースライセンス");
        LicenseList.PlaceholderText = App.T("选择组件", "Select a component", "コンポーネントを選択");
        LicenseList.DisplayMemberPath = nameof(LicenseEntry.Title);
        string root = AppContext.BaseDirectory;
        LicenseList.ItemsSource = new[]
        {
            Path.Combine(root, "Licenses"),
            Path.Combine(root, "engines", "share", "system3", "licenses"),
        }.Where(Directory.Exists)
            .SelectMany(dir => Directory.EnumerateFiles(dir))
            .Select(path => new LicenseEntry(Path.GetFileNameWithoutExtension(path), path))
            .OrderBy(entry => entry.Title, StringComparer.OrdinalIgnoreCase)
            .ToArray();
    }

    private void HelpViewport_SizeChanged(object sender, SizeChangedEventArgs e)
    {
        HelpContent.Width = Math.Min(e.NewSize.Width, HelpContent.MaxWidth);
    }

    private void LicenseList_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (LicenseList.SelectedItem is not LicenseEntry entry)
            return;
        try
        {
            LicenseText.Text = File.ReadAllText(entry.Path);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            LicenseText.Text = App.T("无法读取许可文件。", "Could not read the license file.", "ライセンスファイルを読み込めませんでした。");
        }
    }
}
