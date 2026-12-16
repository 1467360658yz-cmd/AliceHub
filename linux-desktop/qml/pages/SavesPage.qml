import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.alicehub.app
import QtQuick.Dialogs

// Windows SavesPage: pick an instance, then backup / restore / export (incl. PC-compatible) / import / All-CG / WebDAV.
Kirigami.ScrollablePage {
    id: page
    title: I18n.tr("存档管理", "Save Manager", "セーブ管理")
    property var games: Library.all()
    property var current: games.length > 0 && gameBox.currentIndex >= 0 ? games[gameBox.currentIndex] : null
    property var files: current ? Saves.saveFiles(current.savePath) : []
    property var backups: current ? Saves.backupDirs(current.engine, current.name) : []
    property bool currentLocked: !!current && (Launcher.running.indexOf(current.path) >= 0 || Launcher.syncing.indexOf(current.path) >= 0 || Launcher.locked.indexOf(current.path) >= 0)
    property bool lastOk: true
    function refresh() {
        files = current ? Saves.saveFiles(current.savePath) : []
        backups = current ? Saves.backupDirs(current.engine, current.name) : []
    }
    function probeAllCg() {
        if (current)
            Saves.probeAllCgSaves(String(current.engine), current.name)
        else
            Saves.probeAllCgSaves("", "")
    }
    function formatSize(bytes) {
        if (bytes >= 1048576) return (bytes / 1048576).toFixed(2) + " MiB"
        if (bytes >= 1024) return (bytes / 1024).toFixed(1) + " KiB"
        return bytes + " B"
    }
    function run(op) { if (current) Saves.run(current.engine, current.name, op) }

    onCurrentChanged: { refresh(); probeAllCg() }
    Component.onCompleted: probeAllCg()

    Connections { target: Library; function onCountChanged() { page.games = Library.all() } }
    Connections {
        target: Saves
        function onFinished(op, ok, message) {
            page.lastOk = ok
            page.refresh()
            applicationWindow().showMessage(message)
        }
    }
    FileDialog { id: importDlg; fileMode: FileDialog.OpenFiles; title: I18n.tr("选择存档文件", "Choose save files", "セーブファイルを選択")
        onAccepted: if (page.current) Saves.importFiles(page.current.engine, page.current.name, selectedFiles) }

    Kirigami.PromptDialog {
        id: allCgDialog
        title: I18n.tr("下载在线全CG存档", "Download Online All-CG Saves", "オンライン全CGセーブをダウンロード")
        subtitle: page.current
            ? I18n.tr(
                "将为「%1」下载并写入全CG存档（共 %2 个文件，%3，来源：%4）。\n现有存档会先自动备份，随后合并覆盖同名存档文件。",
                "Download and install All-CG saves for \"%1\" (%2 files, %3, source: %4).\nExisting saves are backed up automatically before merging and overwriting matching files.",
                "「%1」の全CGセーブ（%2 件・%3・提供：%4）をダウンロードして適用します。\n既存のセーブは先に自動バックアップされ、同名ファイルは上書き統合されます。"
            ).arg(page.current.title || page.current.name)
             .arg(Saves.allCgFileCount)
             .arg(page.formatSize(Saves.allCgSizeBytes))
             .arg(Saves.allCgSource || "2DFan")
            : ""
        standardButtons: Kirigami.Dialog.Cancel
        customFooterActions: [
            Kirigami.Action {
                text: I18n.tr("下载并写入", "Download & Install", "ダウンロードして適用")
                icon.name: "download"
                enabled: !!page.current && !Saves.busy && !Saves.allCgBusy && !page.currentLocked
                onTriggered: {
                    allCgDialog.close()
                    if (page.current)
                        Saves.installAllCgSaves(String(page.current.engine), page.current.name)
                }
            }
        ]
    }

    ColumnLayout {
        spacing: Kirigami.Units.largeSpacing
        Kirigami.FormLayout {
            Layout.fillWidth: true
            QQC2.ComboBox { id: gameBox; Kirigami.FormData.label: I18n.tr("游戏实例", "Game instance", "ゲームのインスタンス")
                model: page.games; textRole: "title"; implicitWidth: Kirigami.Units.gridUnit * 18 }
            QQC2.Label { Kirigami.FormData.label: I18n.tr("存档目录", "Save folder", "セーブフォルダー"); text: page.current ? page.current.savePath : "—"; elide: Text.ElideMiddle; Layout.maximumWidth: Kirigami.Units.gridUnit * 28 }
            QQC2.Label { Kirigami.FormData.label: I18n.tr("管理目录", "Manager folder", "管理フォルダー"); text: page.current ? Saves.managerDir(page.current.engine, page.current.name) : "—"; elide: Text.ElideMiddle; Layout.maximumWidth: Kirigami.Units.gridUnit * 28 }
            QQC2.Label { Kirigami.FormData.label: I18n.tr("本地备份", "Backups", "バックアップ"); text: page.current ? String(page.backups.length) : "—" }
        }
        Kirigami.ActionToolBar {
            Layout.fillWidth: true
            alignment: Qt.AlignLeft
            enabled: !!page.current && !Saves.busy && !Saves.allCgBusy
            actions: [
                Kirigami.Action { text: I18n.tr("备份", "Back up", "バックアップ"); icon.name: "document-save"; onTriggered: page.run("backup") },
                Kirigami.Action { text: I18n.tr("还原", "Restore", "復元"); icon.name: "document-revert"; onTriggered: page.run("restore") },
                Kirigami.Action { text: I18n.tr("导出", "Export", "エクスポート"); icon.name: "document-export"; onTriggered: page.run("export") },
                Kirigami.Action { text: I18n.tr("导出 PC 兼容存档", "Export PC-compatible", "PC互換でエクスポート"); icon.name: "document-export"; onTriggered: page.run("exportPc") },
                Kirigami.Action { text: I18n.tr("导入存档…", "Import…", "インポート…"); icon.name: "document-import"; onTriggered: importDlg.open() },
                Kirigami.Action {
                    text: Saves.allCgBusy
                        ? I18n.tr("正在下载全CG存档…", "Downloading All-CG Saves…", "全CGセーブを取得中…")
                        : I18n.tr("在线全CG存档", "Online All-CG Saves", "オンライン全CGセーブ")
                    icon.name: "download"
                    visible: Prefs.onlineFeaturesEnabled && Saves.allCgAvailable
                    enabled: !!page.current && !Saves.busy && !Saves.allCgBusy && !page.currentLocked
                    onTriggered: allCgDialog.open()
                },
                Kirigami.Action { text: I18n.tr("打开管理目录", "Open manager folder", "管理フォルダーを開く"); icon.name: "folder-open"
                    onTriggered: { page.run("prepare"); Launcher.openFolder(Saves.managerDir(page.current.engine, page.current.name)) } },
                Kirigami.Action { text: I18n.tr("WebDAV 同步", "WebDAV sync", "WebDAV 同期"); icon.name: "folder-cloud"; enabled: !!WebDav.config.serverUrl && !WebDav.busy; onTriggered: WebDav.syncNow(false) }
            ]
        }
        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: Saves.status.length > 0 || WebDav.status.length > 0
            type: page.lastOk ? Kirigami.MessageType.Information : Kirigami.MessageType.Error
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
