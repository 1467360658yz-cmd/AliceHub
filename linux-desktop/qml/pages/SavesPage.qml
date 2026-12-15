import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.alicehub.app
import QtQuick.Dialogs

// Windows SavesPage: pick an instance, then backup / restore / export (incl. PC-compatible) / import / WebDAV.
Kirigami.ScrollablePage {
    id: page
    title: I18n.tr("存档管理", "Save Manager", "セーブ管理")
    property var games: Library.all()
    property var current: games.length > 0 && gameBox.currentIndex >= 0 ? games[gameBox.currentIndex] : null
    property var files: current ? Saves.saveFiles(current.savePath) : []
    function refresh() { files = current ? Saves.saveFiles(current.savePath) : [] }
    function run(op) { if (current) Saves.run(current.engine, current.name, op) }

    Connections { target: Library; function onCountChanged() { page.games = Library.all() } }
    Connections { target: Saves; function onFinished(op, ok, message) { page.refresh(); applicationWindow().showMessage(message) } }
    FileDialog { id: importDlg; fileMode: FileDialog.OpenFiles; title: I18n.tr("选择存档文件", "Choose save files", "セーブファイルを選択")
        onAccepted: if (page.current) Saves.importFiles(page.current.engine, page.current.name, selectedFiles) }

    ColumnLayout {
        spacing: Kirigami.Units.largeSpacing
        Kirigami.FormLayout {
            Layout.fillWidth: true
            QQC2.ComboBox { id: gameBox; Kirigami.FormData.label: I18n.tr("游戏实例", "Game instance", "ゲームのインスタンス")
                model: page.games; textRole: "title"; implicitWidth: Kirigami.Units.gridUnit * 18 }
            QQC2.Label { Kirigami.FormData.label: I18n.tr("存档目录", "Save folder", "セーブフォルダー"); text: page.current ? page.current.savePath : "—"; elide: Text.ElideMiddle; Layout.maximumWidth: Kirigami.Units.gridUnit * 28 }
            QQC2.Label { Kirigami.FormData.label: I18n.tr("管理目录", "Manager folder", "管理フォルダー"); text: page.current ? Saves.managerDir(page.current.engine, page.current.name) : "—"; elide: Text.ElideMiddle; Layout.maximumWidth: Kirigami.Units.gridUnit * 28 }
        }
        Kirigami.ActionToolBar {
            Layout.fillWidth: true
            alignment: Qt.AlignLeft
            enabled: !!page.current && !Saves.busy
            actions: [
                Kirigami.Action { text: I18n.tr("备份", "Back up", "バックアップ"); icon.name: "document-save"; onTriggered: page.run("backup") },
                Kirigami.Action { text: I18n.tr("还原", "Restore", "復元"); icon.name: "document-revert"; onTriggered: page.run("restore") },
                Kirigami.Action { text: I18n.tr("导出", "Export", "エクスポート"); icon.name: "document-export"; onTriggered: page.run("export") },
                Kirigami.Action { text: I18n.tr("导出 PC 兼容存档", "Export PC-compatible", "PC互換でエクスポート"); icon.name: "document-export"; onTriggered: page.run("exportPc") },
                Kirigami.Action { text: I18n.tr("导入存档…", "Import…", "インポート…"); icon.name: "document-import"; onTriggered: importDlg.open() },
                Kirigami.Action { text: I18n.tr("打开管理目录", "Open manager folder", "管理フォルダーを開く"); icon.name: "folder-open"
                    onTriggered: { page.run("prepare"); Launcher.openFolder(Saves.managerDir(page.current.engine, page.current.name)) } },
                Kirigami.Action { text: I18n.tr("WebDAV 同步", "WebDAV sync", "WebDAV 同期"); icon.name: "folder-cloud"; enabled: !!WebDav.config.serverUrl && !WebDav.busy; onTriggered: WebDav.syncNow(false) }
            ]
        }
        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: Saves.status.length > 0 || WebDav.status.length > 0
            type: Kirigami.MessageType.Information
            text: [Saves.status, WebDav.status].filter(s => s).join("\n")
        }
        Kirigami.Heading { level: 4; text: I18n.tr("当前存档文件", "Current save files", "現在のセーブファイル") + " (" + page.files.length + ")" }
        Repeater {
            model: page.files.slice(0, 200)
            delegate: RowLayout {
                required property var modelData
                Layout.fillWidth: true
                QQC2.Label { text: modelData.name; Layout.fillWidth: true; elide: Text.ElideMiddle }
                QQC2.Label { text: Qt.formatDateTime(modelData.modified, "yyyy-MM-dd hh:mm"); opacity: 0.7 }
                QQC2.Label { text: (modelData.size / 1024).toFixed(1) + " KiB"; opacity: 0.7; Layout.preferredWidth: Kirigami.Units.gridUnit * 5; horizontalAlignment: Text.AlignRight }
            }
        }
    }
}
