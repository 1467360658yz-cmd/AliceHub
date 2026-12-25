using AliceHub.Core;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Animation;

namespace AliceHub.WinUI.Pages;

public sealed partial class SaveSyncPage : Page
{
    private SyncProtocol? _editingProtocol;
    private Func<string, string>? _status;
    private Storyboard? _transitionStoryboard;
    private string Lang => Strings.ResolveLanguage(App.Settings.Language);

    public SaveSyncPage()
    {
        InitializeComponent();
        ApplyLocalization();
        RenderCurrentLevel();
    }

    private void Viewport_SizeChanged(object sender, SizeChangedEventArgs e)
    {
        PageContent.Width = Math.Min(e.NewSize.Width, PageContent.MaxWidth);
    }

    private void ApplyLocalization()
    {
        string lang = Lang;
        SyncProtocolHeader.Text = WebDavText.T("同步协议", "PROTOCOLS", "同期プロトコル");
        SyncProtoSmbDesc.Text = SyncProtocolInfo.Description(lang, SyncProtocol.Smb);
        SyncProtoSftpDesc.Text = SyncProtocolInfo.Description(lang, SyncProtocol.Sftp);
        SyncProtoWebDavDesc.Text = SyncProtocolInfo.Description(lang, SyncProtocol.WebDav);
        SyncProtoFtpDesc.Text = SyncProtocolInfo.Description(lang, SyncProtocol.Ftp);
        SyncProtoNfsDesc.Text = SyncProtocolInfo.Description(lang, SyncProtocol.Nfs);

        WebDavEnabled.Header = WebDavText.T("启用存档同步", "Enable Save Sync", "セーブ同期を有効化");
        WebDavEnabled.OnContent = Strings.T(lang, "开", "On", "オン");
        WebDavEnabled.OffContent = Strings.T(lang, "关", "Off", "オフ");
        WebDavPath.Header = WebDavText.T("远程存档目录", "Remote save folder", "リモートのセーブフォルダー");
        WebDavPath.PlaceholderText = WebDavEndpoint.DefaultRemotePath;
        WebDavSmbDomain.Header = WebDavText.T("域 / 工作组（可选）", "Domain / Workgroup (optional)", "ドメイン / ワークグループ（任意）");
        WebDavSmbDomain.PlaceholderText = "WORKGROUP";
        WebDavSshKey.Header = WebDavText.T("SSH 私钥 PEM（可选）", "SSH Private Key PEM (optional)", "SSH 秘密鍵 PEM（任意）");
        WebDavSshKey.PlaceholderText = "-----BEGIN OPENSSH PRIVATE KEY-----";
        WebDavTlsInsecure.Content = WebDavText.T(
            "允许自签名 / 未验证的 FTPS 证书",
            "Allow self-signed / unverified FTPS certificates",
            "自己署名または未検証の FTPS 証明書を許可");
        WebDavTest.Content = WebDavText.T("测试连接", "Test Connection", "接続をテスト");
        WebDavSave.Content = WebDavText.T("保存", "Save", "保存");
        WebDavStatus.Text = _status?.Invoke(lang) ?? "";
    }

    private void PlaySlideIn(UIElement target, TranslateTransform transform, int direction)
    {
        _transitionStoryboard?.Stop();
        if (direction == 0)
        {
            target.Opacity = 1;
            transform.X = 0;
            return;
        }

        target.Opacity = 0;
        transform.X = direction > 0 ? 40 : -40;

        var ease = new CubicEase { EasingMode = EasingMode.EaseOut };
        var duration = new Duration(TimeSpan.FromMilliseconds(220));

        var slide = new DoubleAnimation { To = 0, Duration = duration, EasingFunction = ease };
        Storyboard.SetTarget(slide, transform);
        Storyboard.SetTargetProperty(slide, nameof(TranslateTransform.X));

        var fade = new DoubleAnimation { From = 0, To = 1, Duration = duration, EasingFunction = ease };
        Storyboard.SetTarget(fade, target);
        Storyboard.SetTargetProperty(fade, nameof(UIElement.Opacity));

        var sb = new Storyboard();
        sb.Children.Add(slide);
        sb.Children.Add(fade);
        _transitionStoryboard = sb;
        sb.Begin();
    }

    private void RenderCurrentLevel(int transitionDirection = 0)
    {
        string lang = Lang;
        if (_editingProtocol is null)
        {
            HeaderTitle.Text = WebDavText.Title;
            ProtocolListCard.Visibility = Visibility.Visible;
            ProtocolConfigCard.Visibility = Visibility.Collapsed;
            UpdateProtocolBadges(lang);
            PlaySlideIn(ProtocolListCard, ProtocolListSlide, transitionDirection);
            return;
        }

        SyncProtocol proto = _editingProtocol.Value;
        HeaderTitle.Text = $"{SyncProtocolInfo.DisplayName(proto)} · {WebDavText.Title}";
        ProtocolListCard.Visibility = Visibility.Collapsed;
        ProtocolConfigCard.Visibility = Visibility.Visible;
        PlaySlideIn(ProtocolConfigCard, ProtocolConfigSlide, transitionDirection);

        WebDavServer.Header = proto switch
        {
            SyncProtocol.Smb => Strings.T(lang, "SMB 共享地址", "SMB Share URL", "SMB 共有 URL"),
            SyncProtocol.Sftp => Strings.T(lang, "SFTP 服务器地址", "SFTP Server URL", "SFTP サーバー URL"),
            SyncProtocol.Ftp => Strings.T(lang, "FTP / FTPS 服务器地址", "FTP / FTPS Server URL", "FTP / FTPS サーバー URL"),
            SyncProtocol.Nfs => Strings.T(lang, "NFS 导出地址", "NFS Export URL", "NFS エクスポート URL"),
            _ => Strings.T(lang, "服务器地址", "Server URL", "サーバー URL"),
        };
        WebDavServer.PlaceholderText = SyncProtocolInfo.PlaceholderUrl(proto);

        bool isNfs = proto == SyncProtocol.Nfs;
        WebDavUser.Visibility = isNfs ? Visibility.Collapsed : Visibility.Visible;
        WebDavPassword.Visibility = isNfs ? Visibility.Collapsed : Visibility.Visible;
        WebDavSmbDomain.Visibility = proto == SyncProtocol.Smb ? Visibility.Visible : Visibility.Collapsed;
        WebDavSshKey.Visibility = proto == SyncProtocol.Sftp ? Visibility.Visible : Visibility.Collapsed;
        WebDavTlsInsecure.Visibility = proto == SyncProtocol.Ftp ? Visibility.Visible : Visibility.Collapsed;

        WebDavUser.Header = proto is SyncProtocol.Smb or SyncProtocol.Ftp
            ? Strings.T(lang, "用户名（可选，留空按访客/匿名登录）", "Username (optional, blank for guest/anonymous)", "ユーザー名（任意・空欄でゲスト/匿名）")
            : Strings.T(lang, "用户名", "Username", "ユーザー名");
        WebDavPassword.Header = proto == SyncProtocol.Sftp
            ? Strings.T(lang, "密码 / 私钥口令", "Password / Key Passphrase", "パスワード / 鍵パスフレーズ")
            : Strings.T(lang, "密码", "Password", "パスワード");
    }

    private void UpdateProtocolBadges(string lang)
    {
        var prefs = App.WebDav.Preferences;
        bool configured = !string.IsNullOrWhiteSpace(prefs.Server);
        SyncProtocol activeProto = prefs.ResolvedProtocol;
        string statusText = prefs.Enabled
            ? Strings.T(lang, "已启用", "Enabled", "有効")
            : Strings.T(lang, "已停用", "Paused", "停止中");

        (SyncProtocol Proto, Border Badge, TextBlock Label)[] rows =
        [
            (SyncProtocol.Smb, SyncProtoSmbBadge, SyncProtoSmbBadgeText),
            (SyncProtocol.Sftp, SyncProtoSftpBadge, SyncProtoSftpBadgeText),
            (SyncProtocol.WebDav, SyncProtoWebDavBadge, SyncProtoWebDavBadgeText),
            (SyncProtocol.Ftp, SyncProtoFtpBadge, SyncProtoFtpBadgeText),
            (SyncProtocol.Nfs, SyncProtoNfsBadge, SyncProtoNfsBadgeText),
        ];

        foreach (var (proto, badge, label) in rows)
        {
            bool show = configured && activeProto == proto;
            badge.Visibility = show ? Visibility.Visible : Visibility.Collapsed;
            if (show)
                label.Text = statusText;
        }
    }

    private void BackButton_Click(object sender, RoutedEventArgs e)
    {
        if (_editingProtocol is not null)
        {
            _editingProtocol = null;
            _status = null;
            WebDavStatus.Text = "";
            RenderCurrentLevel(-1);
        }
        else
        {
            App.MainAppWindow?.NavigateToSettings();
        }
    }

    private async void SyncProtocolButton_Click(object sender, RoutedEventArgs e)
    {
        if (sender is not FrameworkElement { Tag: string tag })
            return;
        await OpenProtocolAsync(SyncProtocolInfo.FromWireName(tag));
    }

    private async Task OpenProtocolAsync(SyncProtocol proto)
    {
        var prefs = App.WebDav.Preferences;
        bool same = !string.IsNullOrWhiteSpace(prefs.Server) && prefs.ResolvedProtocol == proto;

        _editingProtocol = proto;
        _status = null;
        WebDavStatus.Text = "";
        WebDavEnabled.IsOn = same ? prefs.Enabled : true;
        WebDavServer.Text = same ? prefs.Server : "";
        WebDavPath.Text = string.IsNullOrWhiteSpace(prefs.RemotePath) ? WebDavEndpoint.DefaultRemotePath : prefs.RemotePath;
        WebDavUser.Text = same ? prefs.User : "";
        WebDavPassword.Password = "";
        WebDavSmbDomain.Text = same ? (prefs.SmbDomain ?? "") : "";
        WebDavSshKey.Text = "";
        WebDavTlsInsecure.IsChecked = same && prefs.TlsInsecure;
        RenderCurrentLevel(1);

        WebDavSave.IsEnabled = WebDavTest.IsEnabled = false;
        try
        {
            if (same)
            {
                WebDavPassword.Password = await App.WebDav.PasswordAsync();
                WebDavSshKey.Text = await App.WebDav.SshPrivateKeyAsync();
            }
            if (!App.WebDav.IntegrationAvailable)
                SetStatus(WebDavText.UnavailableMessage);
        }
        catch (Exception ex) { SetStatus(lang => WebDavSyncStatus.FailureMessage(lang, ex)); }
        finally { WebDavSave.IsEnabled = WebDavTest.IsEnabled = true; }
    }

    private WebDavEndpoint DraftEndpoint()
    {
        SyncProtocol proto = _editingProtocol ?? SyncProtocol.WebDav;
        return new(
            WebDavServer.Text,
            proto == SyncProtocol.Nfs ? "" : WebDavUser.Text,
            proto == SyncProtocol.Nfs ? "" : WebDavPassword.Password,
            WebDavPath.Text,
            proto,
            proto == SyncProtocol.Smb ? WebDavSmbDomain.Text : "",
            proto == SyncProtocol.Sftp ? WebDavSshKey.Text : "",
            proto == SyncProtocol.Ftp && WebDavTlsInsecure.IsChecked == true);
    }

    private async void WebDavTest_Click(object sender, RoutedEventArgs e)
    {
        WebDavTest.IsEnabled = false;
        try
        {
            using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(30));
            await App.WebDav.TestAsync(DraftEndpoint(), timeout.Token);
            SetStatus(lang => Strings.T(lang, "连接成功。", "Connection successful.", "接続しました。"));
        }
        catch (Exception ex) { SetStatus(lang => WebDavSyncStatus.FailureMessage(lang, ex)); }
        finally { WebDavTest.IsEnabled = true; }
    }

    private async void WebDavSave_Click(object sender, RoutedEventArgs e)
    {
        WebDavSave.IsEnabled = false;
        try
        {
            await App.WebDav.SaveAsync(DraftEndpoint(), WebDavEnabled.IsOn);
            _editingProtocol = null;
            _status = null;
            WebDavStatus.Text = "";
            RenderCurrentLevel(-1);
            App.MainAppWindow?.ShowBanner(Strings.T(Lang, "存档同步设置已保存。", "Save sync settings saved.", "セーブ同期設定を保存しました。"));
        }
        catch (Exception ex) { SetStatus(lang => WebDavSyncStatus.FailureMessage(lang, ex)); }
        finally { WebDavSave.IsEnabled = true; }
    }

    private void SetStatus(Func<string, string> status)
    {
        _status = status;
        WebDavStatus.Text = status(Lang);
    }
}
