import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.alicehub.app
import "../components"

// Windows StorePage: the built-in online catalog (online_catalog.inc). Installs go through
// online_inspect / online_install in the shared core via the download queue.
Kirigami.ScrollablePage {
    id: page
    title: I18n.tr("在线商店", "Online Store", "オンラインストア")
    property string query: ""
    readonly property var items: {
        const q = query.toLowerCase()
        const cat = Downloads.catalog
        return !q ? cat : cat.filter(g => g.title.toLowerCase().indexOf(q) >= 0 || g.id.indexOf(q) >= 0)
    }
    actions: [
        Kirigami.Action { displayComponent: Kirigami.SearchField { placeholderText: I18n.tr("搜索在线目录…", "Search online catalog…", "カタログを検索…"); onTextChanged: page.query = text } },
        Kirigami.Action { text: I18n.tr("下载任务", "Downloads", "ダウンロード"); icon.name: "folder-download"; onTriggered: applicationWindow().navigate("downloads") }
    ]
    header: Kirigami.InlineMessage {
        visible: !Prefs.onlineFeaturesEnabled
        position: Kirigami.InlineMessage.Position.Header
        type: Kirigami.MessageType.Warning
        text: I18n.tr("在线功能已关闭：在设置中同意使用条款后才能安装。", "Online features are off: accept the terms in Settings to install.", "オンライン機能は無効です。設定で規約に同意するとインストールできます。")
        actions: [ Kirigami.Action { text: I18n.tr("打开设置", "Open Settings", "設定を開く"); icon.name: "configure"; onTriggered: applicationWindow().navigate("settings") } ]
    }
    GridView {
        id: grid
        reuseItems: true
        model: page.items
        cellWidth: Math.max(Kirigami.Units.gridUnit * 11, width / Math.max(1, Math.floor(width / (Kirigami.Units.gridUnit * 11))))
        cellHeight: Kirigami.Units.gridUnit * 12.5
        cacheBuffer: cellHeight * 2
        delegate: Item {
            id: card
            required property var modelData
            readonly property bool queued: Downloads.queueVersion >= 0 && Downloads.isQueued(modelData.id)
            width: grid.cellWidth; height: grid.cellHeight
            Kirigami.AbstractCard {
                anchors.fill: parent; anchors.margins: Kirigami.Units.smallSpacing
                contentItem: ColumnLayout {
                    CoverImage { source: modelData.cover; title: modelData.title; Layout.fillWidth: true; Layout.preferredHeight: Kirigami.Units.gridUnit * 7 }
                    QQC2.Label { text: modelData.title; elide: Text.ElideRight; Layout.fillWidth: true; font.bold: true }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Kirigami.Units.smallSpacing
                        QQC2.Button {
                            Layout.fillWidth: true
                            enabled: Prefs.onlineFeaturesEnabled && !card.queued
                            icon.name: "download"
                            text: card.queued ? I18n.tr("已在队列", "Queued", "キュー済み") : I18n.tr("安装", "Install", "インストール")
                            onClicked: { const e = Downloads.enqueue(modelData.id); if (e) applicationWindow().showMessage(e) }
                        }
                        QQC2.ToolButton {
                            icon.name: "internet-services"
                            display: QQC2.AbstractButton.IconOnly
                            QQC2.ToolTip.text: I18n.tr("支持正版", "Support Official", "正規品を応援")
                            QQC2.ToolTip.visible: hovered
                            onClicked: officialStoreDialog.openFor(modelData.title, modelData.id, "", -1)
                        }
                    }
                }
            }
        }
    }
    OfficialStoreDialog {
        id: officialStoreDialog
    }
}
