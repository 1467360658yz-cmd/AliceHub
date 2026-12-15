import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import QtQuick.Dialogs
import org.kde.kirigami as Kirigami
import org.alicehub.app

// Windows ModsWindow: translation / uncensor / archive patches per game (fixed kind from mods_game),
// online releases (patch rows resolve their base automatically), local archive install, uninstall.
Kirigami.ScrollablePage {
    id: page
    globalToolBarStyle: Kirigami.ApplicationHeaderStyle.ToolBar
    property var game: ({})
    property var st: Mods.state(game.engine, game.name)
    readonly property var kindNames: [I18n.tr("资源包", "Archive pack", "アーカイブ"), I18n.tr("汉化补丁", "Translation patch", "翻訳パッチ"), I18n.tr("无修正补丁", "Uncensor patch", "無修正パッチ")]
    readonly property var kindKeys: ["archive", "translation", "uncensored"]
    function refresh() { st = Mods.state(game.engine, game.name) }
    title: I18n.tr("补丁与 MOD", "Patches & mods", "パッチと MOD") + " · " + (game.title || "")

    Connections { target: Mods; function onFinished(ok, message) { page.refresh(); msg.ok = ok; msg.text = message } }
    Component.onCompleted: if (st.supported && Prefs.onlineFeaturesEnabled) Mods.browse(game.engine, game.name, -1)

    actions: [
        Kirigami.Action { text: I18n.tr("返回", "Back", "戻る"); icon.name: "go-previous"; displayHint: Kirigami.DisplayHint.KeepVisible; onTriggered: applicationWindow().pageStack.layers.pop() },
        Kirigami.Action { text: I18n.tr("刷新列表", "Reload list", "一覧を更新"); icon.name: "view-refresh"; enabled: !!page.st.supported && !Mods.busy && Prefs.onlineFeaturesEnabled
            onTriggered: Mods.browse(page.game.engine, page.game.name, -1) },
        Kirigami.Action { text: I18n.tr("安装本地压缩包…", "Install local archive…", "ローカルから導入…"); icon.name: "document-open"
            enabled: !!page.st.supported && !Mods.busy && page.st.kind !== 2; onTriggered: picker.open() },
        Kirigami.Action { text: I18n.tr("取消", "Cancel", "キャンセル"); icon.name: "dialog-cancel"; visible: Mods.busy; onTriggered: Mods.cancel() }
    ]

    ColumnLayout {
        spacing: Kirigami.Units.largeSpacing
        Kirigami.InlineMessage { id: msg; property bool ok: true; Layout.fillWidth: true; visible: text.length > 0
            type: ok ? Kirigami.MessageType.Positive : Kirigami.MessageType.Error; showCloseButton: true }
        Kirigami.InlineMessage { Layout.fillWidth: true; visible: !page.st.supported; type: Kirigami.MessageType.Information
            text: I18n.tr("此游戏没有可用的补丁。", "No patches are available for this game.", "このゲームに対応するパッチはありません。") }
        Kirigami.InlineMessage { Layout.fillWidth: true; visible: !!page.st.supported && !Prefs.onlineFeaturesEnabled; type: Kirigami.MessageType.Information
            text: I18n.tr("在线功能已关闭；仍可安装本地压缩包。", "Online features are off; you can still install a local archive.", "オンライン機能はオフです。ローカルのアーカイブは導入できます。") }

        Kirigami.FormLayout {
            Layout.fillWidth: true
            visible: !!page.st.supported
            QQC2.Label { Kirigami.FormData.label: I18n.tr("补丁类型", "Patch type", "パッチ種別"); text: page.kindNames[page.st.kind] || "—" }
            Repeater {
                model: 3
                RowLayout {
                    required property int index
                    Kirigami.FormData.label: page.kindNames[index]
                    visible: page.st[page.kindKeys[index]] || index === page.st.kind
                    QQC2.Label { text: page.st[page.kindKeys[index]] ? I18n.tr("已安装", "Installed", "導入済み") + " " + (page.st[page.kindKeys[index] + "Version"] || "") : I18n.tr("未安装", "Not installed", "未導入")
                        color: page.st[page.kindKeys[index]] ? Kirigami.Theme.positiveTextColor : Kirigami.Theme.disabledTextColor }
                    QQC2.Button { text: I18n.tr("卸载", "Uninstall", "アンインストール"); icon.name: "edit-delete"; visible: !!page.st[page.kindKeys[parent.index]]; enabled: !Mods.busy
                        onClicked: Mods.uninstall(page.game.engine, page.game.name, parent.index) }
                }
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            visible: Mods.busy || Mods.status.length > 0
            QQC2.Label { text: Mods.status; Layout.fillWidth: true; wrapMode: Text.Wrap }
            QQC2.ProgressBar { Layout.fillWidth: true; visible: Mods.busy; from: 0; to: 1; value: Mods.progress; indeterminate: Mods.progress <= 0 }
        }

        Kirigami.Heading { level: 3; text: I18n.tr("在线版本", "Online releases", "オンライン版"); visible: Mods.releases.length > 0 }
        Repeater {
            model: Mods.releases
            Kirigami.AbstractCard {
                required property var modelData
                Layout.fillWidth: true
                contentItem: RowLayout {
                    ColumnLayout {
                        Layout.fillWidth: true
                        QQC2.Label { text: modelData.name || modelData.version; font.bold: true; elide: Text.ElideRight; Layout.fillWidth: true }
                        QQC2.Label { opacity: 0.7; text: [modelData.version, modelData.group, (modelData.size / 1048576).toFixed(1) + " MiB",
                                                          modelData.patch ? I18n.tr("增量补丁（自动安装基础包）", "incremental (installs its base)", "差分（ベースも導入）") : ""].filter(s => s).join(" · ") }
                    }
                    QQC2.Button { text: I18n.tr("安装", "Install", "導入"); icon.name: "download"; enabled: !Mods.busy
                        onClicked: Mods.install(page.game.engine, page.game.name, modelData.index) }
                }
            }
        }
    }

    FileDialog {
        id: picker
        nameFilters: [I18n.tr("压缩包", "Archives", "アーカイブ") + " (*.zip *.7z *.rar *.tar *.tar.gz *.tar.xz)"]
        onAccepted: {
            const p = decodeURIComponent(selectedFile.toString().replace(/^file:\/\//, ""))
            Mods.installLocal(page.game.engine, page.game.name, page.st.kind, p)
        }
    }
}
