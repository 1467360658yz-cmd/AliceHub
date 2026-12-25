import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Dialogs
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.alicehub.app

// Multi-protocol cloud save sync configuration page (SMB, SFTP, WebDAV, FTP/FTPS, NFS).
// Two-level navigation: Level 1 selects a protocol, Level 2 configures connection & sync options.
Kirigami.ScrollablePage {
    id: page
    globalToolBarStyle: Kirigami.ApplicationHeaderStyle.ToolBar
    title: editingProto === ""
        ? I18n.tr("存档云同步", "Cloud Save Sync", "クラウドセーブ同期")
        : I18n.tr("%1 存档同步", "%1 Save Sync", "%1 セーブ同期").arg(protoDisplayName(selectedProto))

    function protoDisplayName(id) {
        return id === "webdav" ? "WebDAV" : (id || "").toUpperCase()
    }

    property string editingProto: ""
    property string selectedProto: "webdav"
    property string savedProto: "webdav"
    property bool savedConfigured: false
    property bool savedEnabled: false

    readonly property var protocols: [
        {
            id: "smb",
            name: "SMB",
            color: "#007AFF",
            icon: "network-server-database",
            desc: I18n.tr("Windows 共享、macOS 文件共享、Samba 与大多数 NAS 设备。",
                          "Windows shares, Mac File Sharing, Samba and most NAS drives.",
                          "Windows 共有、Mac ファイル共有、Samba、多くの NAS に対応。")
        },
        {
            id: "sftp",
            name: "SFTP",
            color: "#34C759",
            icon: "lock",
            desc: I18n.tr("SSH 文件传输：Linux 服务器、NAS、开启远程登录的 Mac。",
                          "SSH file transfer: Linux servers, NAS, Macs with Remote Login.",
                          "SSH ファイル転送：Linux サーバー、NAS、リモートログイン有効の Mac。")
        },
        {
            id: "webdav",
            name: "WebDAV",
            color: "#FF9500",
            icon: "globe",
            desc: I18n.tr("群晖、威联通、坚果云及其他 WebDAV 服务。",
                          "Synology, QNAP and other WebDAV servers.",
                          "Synology、QNAP などの WebDAV サーバー。")
        },
        {
            id: "ftp",
            name: "FTP",
            color: "#AF52DE",
            icon: "folder-remote",
            desc: I18n.tr("FTP 与 FTPS 服务器、NAS 设备与主机空间。",
                          "FTP and FTPS servers, NAS devices and web hosts.",
                          "FTP・FTPS サーバー、NAS デバイス、Web ホスト。")
        },
        {
            id: "nfs",
            name: "NFS",
            color: "#32ADE6",
            icon: "drive-harddisk",
            desc: I18n.tr("Linux、NAS 与 Unix 服务器的网络文件系统导出。",
                          "Network File System exports on Linux, NAS and Unix servers.",
                          "Linux・NAS・Unix サーバーの NFS エクスポート。")
        }
    ]

    function loadSummary() {
        const c = WebDav.config || ({})
        const proto = (c.protocol || "webdav").toLowerCase()
        savedProto = ["smb", "sftp", "webdav", "ftp", "nfs"].indexOf(proto) >= 0 ? proto : "webdav"
        savedConfigured = ((c.serverUrl || "").trim().length > 0)
        savedEnabled = !!c.enabled
    }

    function openProtocol(proto) {
        const c = WebDav.config || ({})
        loadSummary()
        selectedProto = proto
        const same = savedConfigured && savedProto === proto
        syncEnabled.checked = same ? !!c.enabled : true
        syncAuto.checked = c.autoSync !== undefined ? !!c.autoSync : true
        remotePathField.text = c.remotePath || "/AliceHub/Saves"
        userField.text = same ? (c.username || "") : ""
        passField.text = ""
        smbDomainField.text = same ? (c.smbDomain || "") : ""
        tlsInsecureCheck.checked = same ? !!c.tlsInsecure : false

        const url = same ? (c.serverUrl || "").trim() : ""
        davUrlField.text = selectedProto === "webdav" ? url : ""
        hostField.text = ""
        portField.text = ""
        smbShareField.text = ""
        sftpBaseField.text = ""
        nfsExportField.text = ""
        ftpSecurityBox.currentIndex = 0

        if (same && selectedProto !== "webdav" && url.length > 0) {
            const m = url.match(/^([a-zA-Z0-9+.-]+):\/\/(?:\[([^\]]+)\]|([^\/:]+))(?::(\d+))?(\/.*)?$/)
            if (m) {
                const scheme = (m[1] || "").toLowerCase()
                hostField.text = m[2] || m[3] || ""
                portField.text = m[4] || ""
                const rest = m[5] || ""
                if (selectedProto === "smb") {
                    const segs = rest.split("/").filter(s => s.length > 0)
                    smbShareField.text = segs.length > 0 ? segs[0] : ""
                } else if (selectedProto === "nfs") {
                    nfsExportField.text = rest || ""
                } else if (selectedProto === "sftp") {
                    sftpBaseField.text = rest || ""
                } else if (selectedProto === "ftp") {
                    ftpSecurityBox.currentIndex = scheme === "ftpes" ? 1 : (scheme === "ftps" ? 2 : 0)
                }
            }
        }
        editingProto = proto
        playLevelTransition(true)
    }

    function playLevelTransition(forward) {
        levelTransition.stop()
        contentSlide.x = forward ? Kirigami.Units.gridUnit * 2.5 : -Kirigami.Units.gridUnit * 2.5
        contentColumn.opacity = 0
        levelTransition.start()
    }

    function assembleServerUrl() {
        if (selectedProto === "webdav")
            return davUrlField.text.trim()
        const rawHost = hostField.text.trim()
        if (!rawHost)
            return ""
        const ipv6 = rawHost.indexOf(":") >= 0 && rawHost[0] !== "["
        const hostFmt = ipv6 ? ("[" + rawHost + "]") : rawHost
        const portStr = portField.text.trim()
        const hostPort = portStr.length > 0 ? (hostFmt + ":" + portStr) : hostFmt

        if (selectedProto === "smb") {
            const share = smbShareField.text.trim().replace(/^\/+|\/+$/g, "")
            return share.length > 0 ? ("smb://" + hostPort + "/" + share) : ("smb://" + hostPort)
        }
        if (selectedProto === "sftp") {
            let base = sftpBaseField.text.trim().replace(/\/+$/g, "")
            if (base.length > 0 && base[0] !== "/") base = "/" + base
            return "sftp://" + hostPort + base
        }
        if (selectedProto === "ftp") {
            const scheme = ftpSecurityBox.currentValue || "ftp"
            return scheme + "://" + hostPort
        }
        if (selectedProto === "nfs") {
            let exp = nfsExportField.text.trim().replace(/\/+$/g, "")
            if (exp.length > 0 && exp[0] !== "/") exp = "/" + exp
            return "nfs://" + hostPort + exp
        }
        return ""
    }

    function saveSettings() {
        const url = assembleServerUrl()
        const err = WebDav.save({
            protocol: selectedProto,
            enabled: syncEnabled.checked,
            autoSync: syncAuto.checked,
            serverUrl: url,
            username: selectedProto === "nfs" ? "" : userField.text.trim(),
            smbDomain: selectedProto === "smb" ? smbDomainField.text.trim() : "",
            tlsInsecure: selectedProto === "ftp" ? tlsInsecureCheck.checked : false,
            remotePath: remotePathField.text.trim() || "/AliceHub/Saves"
        })
        if (!err) {
            if (selectedProto !== "nfs" && passField.text.length > 0) {
                WebDav.setPassword(passField.text)
                passField.text = ""
            }
            loadSummary()
        }
        return err
    }

    Component.onCompleted: loadSummary()

    actions: [
        Kirigami.Action {
            text: I18n.tr("返回", "Back", "戻る")
            icon.name: "go-previous"
            displayHint: Kirigami.DisplayHint.KeepVisible
            onTriggered: {
                if (page.editingProto !== "") {
                    page.editingProto = ""
                    page.loadSummary()
                    page.playLevelTransition(false)
                } else {
                    applicationWindow().pageStack.layers.pop()
                }
            }
        }
    ]

    ParallelAnimation {
        id: levelTransition
        NumberAnimation {
            target: contentSlide
            property: "x"
            to: 0
            duration: Kirigami.Units.longDuration
            easing.type: Easing.OutCubic
        }
        NumberAnimation {
            target: contentColumn
            property: "opacity"
            to: 1
            duration: Kirigami.Units.longDuration
            easing.type: Easing.OutCubic
        }
    }

    ColumnLayout {
        id: contentColumn
        spacing: Kirigami.Units.largeSpacing
        transform: Translate { id: contentSlide; x: 0 }

        Kirigami.Heading {
            visible: page.editingProto === ""
            level: 4
            text: I18n.tr("同步协议", "Protocols", "プロトコル")
        }

        ColumnLayout {
            visible: page.editingProto === ""
            Layout.fillWidth: true
            spacing: Kirigami.Units.smallSpacing

            Repeater {
                model: page.protocols
                Kirigami.AbstractCard {
                    required property var modelData
                    readonly property bool isConfiguredActive: page.savedConfigured && page.savedProto === modelData.id
                    Layout.fillWidth: true
                    showClickFeedback: true
                    onClicked: page.openProtocol(modelData.id)
                    contentItem: RowLayout {
                        spacing: Kirigami.Units.largeSpacing
                        Rectangle {
                            width: Kirigami.Units.iconSizes.large
                            height: width
                            radius: 8
                            color: modelData.color
                            Kirigami.Icon {
                                anchors.centerIn: parent
                                width: Kirigami.Units.iconSizes.smallMedium
                                height: width
                                source: modelData.icon
                                color: "#FFFFFF"
                                isMask: true
                            }
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            RowLayout {
                                QQC2.Label {
                                    text: modelData.name
                                    font.bold: true
                                    font.pointSize: Kirigami.Theme.defaultFont.pointSize + 1
                                }
                                QQC2.Label {
                                    visible: isConfiguredActive
                                    text: page.savedEnabled
                                        ? I18n.tr("已启用", "Enabled", "有効")
                                        : I18n.tr("已停用", "Paused", "停止中")
                                    color: page.savedEnabled ? Kirigami.Theme.positiveTextColor : Kirigami.Theme.disabledTextColor
                                    font.bold: true
                                }
                            }
                            QQC2.Label {
                                Layout.fillWidth: true
                                wrapMode: Text.Wrap
                                opacity: 0.78
                                text: modelData.desc
                            }
                        }
                        Kirigami.Icon {
                            source: "go-next"
                            implicitWidth: Kirigami.Units.iconSizes.small
                            implicitHeight: implicitWidth
                            opacity: 0.55
                        }
                    }
                }
            }
        }

        Kirigami.AbstractCard {
            visible: page.editingProto !== ""
            Layout.fillWidth: true
            contentItem: Kirigami.FormLayout {
                Layout.fillWidth: true

                Kirigami.Separator {
                    Kirigami.FormData.isSection: true
                    Kirigami.FormData.label: I18n.tr("连接配置（%1）", "Connection (%1)", "接続設定（%1）").arg(page.protoDisplayName(page.selectedProto))
                }

                QQC2.CheckBox {
                    id: syncEnabled
                    Kirigami.FormData.label: I18n.tr("启用同步", "Enabled", "有効")
                }
                QQC2.CheckBox {
                    id: syncAuto
                    Kirigami.FormData.label: I18n.tr("自动同步", "Auto sync", "自動同期")
                    text: I18n.tr("启动前拉取，退出后上传", "Pull before launch, push after exit", "起動前に取得、終了後にアップロード")
                }

                // WebDAV URL
                QQC2.TextField {
                    id: davUrlField
                    visible: page.selectedProto === "webdav"
                    Kirigami.FormData.label: I18n.tr("服务器地址", "Server URL", "サーバー URL")
                    placeholderText: "https://dav.example.com/remote.php/dav/files/me"
                    implicitWidth: Kirigami.Units.gridUnit * 22
                }

                // FTP TLS Mode
                QQC2.ComboBox {
                    id: ftpSecurityBox
                    visible: page.selectedProto === "ftp"
                    Kirigami.FormData.label: I18n.tr("传输加密", "Encryption", "暗号化")
                    textRole: "t"
                    valueRole: "k"
                    model: [
                        { k: "ftp",   t: I18n.tr("普通 FTP（无加密）", "Plain FTP", "平文 FTP") },
                        { k: "ftpes", t: I18n.tr("显式 FTPS（AUTH TLS）", "Explicit FTPS (AUTH TLS)", "明示的 FTPS (AUTH TLS)") },
                        { k: "ftps",  t: I18n.tr("隐式 FTPS（端口 990）", "Implicit FTPS (port 990)", "暗黙的 FTPS (ポート 990)") }
                    ]
                }

                // Host & Port (SMB / SFTP / FTP / NFS)
                QQC2.TextField {
                    id: hostField
                    visible: page.selectedProto !== "webdav"
                    Kirigami.FormData.label: I18n.tr("主机 / IP", "Host / IP", "ホスト / IP")
                    placeholderText: "192.168.1.10"
                    implicitWidth: Kirigami.Units.gridUnit * 18
                }
                QQC2.TextField {
                    id: portField
                    visible: page.selectedProto !== "webdav"
                    Kirigami.FormData.label: I18n.tr("端口（可选）", "Port (optional)", "ポート（任意）")
                    placeholderText: page.selectedProto === "smb" ? "445"
                        : (page.selectedProto === "sftp" ? "22"
                        : (page.selectedProto === "nfs" ? "2049"
                        : (ftpSecurityBox.currentValue === "ftps" ? "990" : "21")))
                    implicitWidth: Kirigami.Units.gridUnit * 8
                }

                // SMB Share & Domain
                QQC2.TextField {
                    id: smbShareField
                    visible: page.selectedProto === "smb"
                    Kirigami.FormData.label: I18n.tr("共享名", "Share name", "共有名")
                    placeholderText: "Games"
                    implicitWidth: Kirigami.Units.gridUnit * 16
                }
                QQC2.TextField {
                    id: smbDomainField
                    visible: page.selectedProto === "smb"
                    Kirigami.FormData.label: I18n.tr("工作组 / 域", "Domain / Workgroup", "ドメイン / ワークグループ")
                    placeholderText: I18n.tr("可选（如 WORKGROUP）", "Optional (e.g. WORKGROUP)", "任意（例：WORKGROUP）")
                    implicitWidth: Kirigami.Units.gridUnit * 16
                }

                // SFTP Optional Base Path
                QQC2.TextField {
                    id: sftpBaseField
                    visible: page.selectedProto === "sftp"
                    Kirigami.FormData.label: I18n.tr("基础路径", "Base path", "ベースパス")
                    placeholderText: I18n.tr("留空则使用用户主目录", "Empty = user home directory", "空欄時はホームディレクトリ")
                    implicitWidth: Kirigami.Units.gridUnit * 18
                }

                // NFS Export Path
                QQC2.TextField {
                    id: nfsExportField
                    visible: page.selectedProto === "nfs"
                    Kirigami.FormData.label: I18n.tr("导出路径", "Export path", "エクスポートパス")
                    placeholderText: "/volume1/Games"
                    implicitWidth: Kirigami.Units.gridUnit * 18
                }

                // Credentials (all except NFS)
                QQC2.TextField {
                    id: userField
                    visible: page.selectedProto !== "nfs"
                    Kirigami.FormData.label: I18n.tr("用户名", "Username", "ユーザー名")
                    placeholderText: page.selectedProto === "smb"
                        ? I18n.tr("留空以访客连接", "Leave empty for guest", "空欄でゲスト接続")
                        : (page.selectedProto === "ftp"
                            ? I18n.tr("留空则使用匿名登录", "Leave empty for anonymous", "空欄で匿名ログイン")
                            : "")
                    implicitWidth: Kirigami.Units.gridUnit * 14
                }
                Kirigami.PasswordField {
                    id: passField
                    visible: page.selectedProto !== "nfs"
                    Kirigami.FormData.label: page.selectedProto === "sftp" && WebDav.hasSshKey
                        ? I18n.tr("私钥口令", "Key passphrase", "鍵パスフレーズ")
                        : I18n.tr("密码", "Password", "パスワード")
                    implicitWidth: Kirigami.Units.gridUnit * 14
                    placeholderText: WebDav.hasPassword ? I18n.tr("已保存在密钥环中", "Stored in keyring", "キーリングに保存済み") : ""
                }

                // SFTP Private Key
                RowLayout {
                    visible: page.selectedProto === "sftp"
                    Kirigami.FormData.label: I18n.tr("SSH 私钥（可选）", "SSH private key", "SSH 秘密鍵（任意）")
                    QQC2.Button {
                        text: WebDav.hasSshKey
                            ? I18n.tr("更换私钥文件…", "Replace key file…", "鍵ファイルを変更…")
                            : I18n.tr("导入私钥文件…", "Import key file…", "鍵ファイルを読み込み…")
                        icon.name: "document-open"
                        onClicked: sshKeyPicker.open()
                    }
                    QQC2.Button {
                        visible: WebDav.hasSshKey
                        text: I18n.tr("清除私钥", "Clear key", "鍵を削除")
                        icon.name: "edit-clear"
                        onClicked: {
                            WebDav.setSshKey("")
                            applicationWindow().showMessage(I18n.tr("已清除 SSH 私钥", "SSH private key cleared", "SSH 秘密鍵を削除しました"))
                        }
                    }
                    QQC2.Label {
                        visible: WebDav.hasSshKey
                        text: I18n.tr("已配置", "Configured", "設定済み")
                        color: Kirigami.Theme.positiveTextColor
                    }
                }

                // FTPS self-signed certificate option
                QQC2.CheckBox {
                    id: tlsInsecureCheck
                    visible: page.selectedProto === "ftp" && ftpSecurityBox.currentValue !== "ftp"
                    Kirigami.FormData.label: I18n.tr("自签名证书", "Self-signed cert", "自己署名証明書")
                    text: I18n.tr("跳过 FTPS TLS 证书校验（局域网自签名 NAS）",
                                  "Skip TLS certificate verification (LAN self-signed NAS)",
                                  "TLS 証明書検証をスキップ（LAN 自己署名 NAS 用）")
                }

                // Common remote save folder
                QQC2.TextField {
                    id: remotePathField
                    Kirigami.FormData.label: I18n.tr("远程目录", "Remote folder", "リモートフォルダー")
                    text: "/AliceHub/Saves"
                    implicitWidth: Kirigami.Units.gridUnit * 16
                }

                // NFS helper note
                QQC2.Label {
                    visible: page.selectedProto === "nfs"
                    Layout.maximumWidth: Kirigami.Units.gridUnit * 26
                    wrapMode: Text.Wrap
                    opacity: 0.72
                    text: I18n.tr("提示：优先使用 NFSv4 连接；若服务器仅开启 NFSv3，请在 NAS 导出设置中允许非特权端口（insecure）。",
                                  "Tip: Connects via NFSv4 first; for NFSv3-only exports, enable non-privileged ports ('insecure') on the NAS.",
                                  "ヒント：まず NFSv4 で接続します。NFSv3 のみの場合は NAS 側で非特権ポート（insecure）を許可してください。")
                }

                QQC2.Label {
                    visible: !WebDav.keyringAvailable && page.selectedProto !== "nfs"
                    Layout.maximumWidth: Kirigami.Units.gridUnit * 26
                    wrapMode: Text.Wrap
                    opacity: 0.75
                    text: I18n.tr("未检测到 Secret Service（KWallet / GNOME Keyring），凭据仅保留到本次退出。",
                                  "No Secret Service (KWallet / GNOME Keyring) found; credentials are kept for this session only.",
                                  "Secret Service が見つかりません。認証情報はこのセッションのみ保持されます。")
                }

                RowLayout {
                    QQC2.Button {
                        text: I18n.tr("保存配置", "Save", "保存")
                        icon.name: "document-save"
                        onClicked: {
                            const e = page.saveSettings()
                            applicationWindow().showMessage(e || I18n.tr("已保存同步配置", "Sync settings saved", "同期設定を保存しました"))
                        }
                    }
                    QQC2.Button {
                        text: I18n.tr("保存并测试连接", "Save & Test", "保存してテスト")
                        icon.name: "network-connect"
                        enabled: !WebDav.busy
                        onClicked: {
                            const e = page.saveSettings()
                            if (e) applicationWindow().showMessage(e)
                            else WebDav.test()
                        }
                    }
                    QQC2.Button {
                        text: I18n.tr("立即同步", "Sync now", "今すぐ同期")
                        icon.name: "folder-sync"
                        enabled: !WebDav.busy && !!WebDav.config.serverUrl && Launcher.running.length === 0 && Launcher.syncing.length === 0 && Launcher.locked.length === 0
                        onClicked: WebDav.syncNow(false)
                    }
                    QQC2.BusyIndicator {
                        running: WebDav.busy
                        visible: running
                        implicitHeight: Kirigami.Units.iconSizes.medium
                    }
                }

                QQC2.Label {
                    visible: WebDav.status.length > 0
                    text: WebDav.status
                    wrapMode: Text.Wrap
                    Layout.maximumWidth: Kirigami.Units.gridUnit * 26
                }
            }
        }
    }

    FileDialog {
        id: sshKeyPicker
        title: I18n.tr("选择 SSH 私钥文件", "Select SSH Private Key", "SSH 秘密鍵ファイルを選択")
        onAccepted: {
            const err = WebDav.importSshKeyFile(selectedFile.toString())
            applicationWindow().showMessage(err || I18n.tr("已导入 SSH 私钥", "SSH private key imported", "SSH 秘密鍵を読み込みました"))
        }
    }
}
