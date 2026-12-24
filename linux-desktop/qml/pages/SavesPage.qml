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
    property var conflicts: current ? WebDav.conflicts(current.engine, current.name) : []
    property bool currentLocked: !!current && (Launcher.syncing.indexOf("*") >= 0 || Launcher.running.indexOf(current.path) >= 0 || Launcher.syncing.indexOf(current.path) >= 0 || Launcher.locked.indexOf(current.path) >= 0)
    property bool lastOk: true
    property string pendingBackupName: ""
    property bool pendingBackupDelete: false
    function refresh() {
        files = current ? Saves.saveFiles(current.savePath) : []
        backups = current ? Saves.backupDirs(current.engine, current.name) : []
        conflicts = current ? WebDav.conflicts(current.engine, current.name) : []
    }
    function probeAllCg() {
        if (current)
            Saves.probeAllCgSaves(String(current.engine), current.name)
        else
            Saves.probeAllCgSaves("", "")
    }
    function formatSize(bytes) {
        if (bytes < 0) return "?"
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
    Connections {
        target: WebDav
        function onConflictsChanged() { page.refresh() }
        function onFinished(ok, message) {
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

    Kirigami.Dialog {
        id: backupHistoryDialog
        title: I18n.tr("存档备份历史", "Backup History", "バックアップ履歴")
        preferredWidth: Kirigami.Units.gridUnit * 36
        standardButtons: Kirigami.Dialog.Close
        padding: Kirigami.Units.largeSpacing

        ColumnLayout {
            spacing: Kirigami.Units.smallSpacing
            QQC2.Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                opacity: 0.75
                text: I18n.tr(
                    "系统最多自动保留最近 5 份备份。恢复备份时会自动保留 Quick Save 槽位，并先备份当前存档。",
                    "Up to 5 recent backups are kept automatically. Restoring preserves Quick Saves and backs up active saves first.",
                    "最新5件のバックアップを自動保持します。復元時はクイックセーブを保持し、現在のセーブを先にバックアップします。"
                )
            }
            QQC2.Label {
                visible: page.backups.length === 0
                Layout.fillWidth: true
                opacity: 0.7
                text: I18n.tr("暂无本地备份", "No local backups", "バックアップがありません")
            }
            QQC2.ScrollView {
                id: backupScroll
                visible: page.backups.length > 0
                Layout.fillWidth: true
                contentWidth: availableWidth
                implicitHeight: Math.min(Kirigami.Units.gridUnit * 16, Math.max(Kirigami.Units.gridUnit * 4, page.backups.length * Kirigami.Units.gridUnit * 3))
                ColumnLayout {
                    width: backupScroll.availableWidth
                    spacing: Kirigami.Units.smallSpacing
                    Repeater {
                        model: page.backups
                        delegate: RowLayout {
                            required property var modelData
                            required property int index
                            Layout.fillWidth: true
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2
                                QQC2.Label {
                                    text: modelData.name + (index === 0 ? I18n.tr("（最新）", " (Latest)", "（最新）") : "")
                                    elide: Text.ElideMiddle
                                    Layout.fillWidth: true
                                }
                                QQC2.Label {
                                    text: Qt.formatDateTime(modelData.modified, "yyyy-MM-dd hh:mm:ss")
                                    opacity: 0.65
                                    font: Kirigami.Theme.smallFont
                                }
                            }
                            QQC2.Button {
                                text: I18n.tr("还原", "Restore", "復元")
                                icon.name: "document-revert"
                                enabled: !!page.current && !Saves.busy && !Saves.allCgBusy && !page.currentLocked
                                onClicked: {
                                    page.pendingBackupName = modelData.name
                                    page.pendingBackupDelete = false
                                    backupConfirmDialog.open()
                                }
                            }
                            QQC2.Button {
                                text: I18n.tr("删除", "Delete", "削除")
                                icon.name: "edit-delete"
                                enabled: !!page.current && !Saves.busy && !Saves.allCgBusy
                                onClicked: {
                                    page.pendingBackupName = modelData.name
                                    page.pendingBackupDelete = true
                                    backupConfirmDialog.open()
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    Kirigami.PromptDialog {
        id: backupConfirmDialog
        title: page.pendingBackupDelete
            ? I18n.tr("删除存档备份", "Delete Backup", "バックアップを削除")
            : I18n.tr("恢复指定备份", "Restore Backup", "バックアップを復元")
        subtitle: page.pendingBackupDelete
            ? I18n.tr("确定永久删除备份「%1」？此操作不可撤销。",
                      "Permanently delete backup \"%1\"? This cannot be undone.",
                      "バックアップ「%1」を完全に削除しますか？元に戻せません。").arg(page.pendingBackupName)
            : I18n.tr("确定使用备份「%1」替换当前存档？Quick Save 槽位会被保留，现有存档会先自动备份。",
                      "Replace active saves with backup \"%1\"? Quick Saves will be preserved and current saves backed up first.",
                      "バックアップ「%1」で現在のセーブを置き換えますか？クイックセーブは保持され、既存セーブは先にバックアップされます。").arg(page.pendingBackupName)
        standardButtons: Kirigami.Dialog.Cancel
        customFooterActions: [
            Kirigami.Action {
                text: page.pendingBackupDelete
                    ? I18n.tr("删除", "Delete", "削除")
                    : I18n.tr("还原", "Restore", "復元")
                icon.name: page.pendingBackupDelete ? "edit-delete" : "document-revert"
                enabled: !!page.current && !Saves.busy && !Saves.allCgBusy && (page.pendingBackupDelete || !page.currentLocked)
                onTriggered: {
                    backupConfirmDialog.close()
                    if (!page.current || !page.pendingBackupName) return
                    if (page.pendingBackupDelete) {
                        Saves.deleteBackup(page.current.engine, page.current.name, page.pendingBackupName)
                    } else {
                        backupHistoryDialog.close()
                        Saves.restoreBackup(page.current.engine, page.current.name, page.pendingBackupName)
                    }
                }
            }
        ]
    }

    Kirigami.Dialog {
        id: conflictsDialog
        title: I18n.tr("解决 WebDAV 同步冲突", "Resolve WebDAV Sync Conflicts", "WebDAV 同期競合を解決")
        preferredWidth: Kirigami.Units.gridUnit * 40
        standardButtons: Kirigami.Dialog.Close
        padding: Kirigami.Units.largeSpacing

        ColumnLayout {
            spacing: Kirigami.Units.smallSpacing
            QQC2.Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                opacity: 0.75
                text: I18n.tr(
                    "选择「保留本地」将强制上传本地存档覆盖云端；选择「保留云端」会先自动备份当前存档，再用云端版本替换本地文件。",
                    "\"Keep Local\" force-uploads your local file to the cloud. \"Keep Cloud\" backs up your current saves first and replaces the local file with the cloud version.",
                    "「ローカルを保持」はローカル版でクラウドを上書きします。「クラウドを保持」は現在のセーブをバックアップ後にクラウド版へ置換します。"
                )
            }
            QQC2.Label {
                visible: page.conflicts.length === 0
                Layout.fillWidth: true
                opacity: 0.7
                text: I18n.tr("当前无未解决冲突", "No unresolved conflicts", "未解決の競合はありません")
            }
            QQC2.ScrollView {
                id: conflictsScroll
                visible: page.conflicts.length > 0
                Layout.fillWidth: true
                contentWidth: availableWidth
                implicitHeight: Math.min(Kirigami.Units.gridUnit * 18, Math.max(Kirigami.Units.gridUnit * 4, page.conflicts.length * Kirigami.Units.gridUnit * 3.5))
                ColumnLayout {
                    width: conflictsScroll.availableWidth
                    spacing: Kirigami.Units.smallSpacing
                    Repeater {
                        model: page.conflicts
                        delegate: RowLayout {
                            required property var modelData
                            Layout.fillWidth: true
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2
                                QQC2.Label {
                                    text: modelData.relPath
                                    elide: Text.ElideMiddle
                                    Layout.fillWidth: true
                                }
                                QQC2.Label {
                                    text: I18n.tr("本地 %1 · 云端 %2", "Local %1 · Cloud %2", "ローカル %1 · クラウド %2")
                                        .arg(page.formatSize(modelData.localSize))
                                        .arg(page.formatSize(modelData.cloudSize))
                                        + (modelData.conflictCopy ? " · " + modelData.conflictCopy : "")
                                    opacity: 0.65
                                    elide: Text.ElideMiddle
                                    Layout.fillWidth: true
                                    font: Kirigami.Theme.smallFont
                                }
                            }
                            QQC2.Button {
                                text: I18n.tr("保留本地", "Keep Local", "ローカルを保持")
                                icon.name: "cloud-upload"
                                enabled: !!page.current && !!WebDav.config.serverUrl && !WebDav.busy && !Saves.busy && !page.currentLocked
                                onClicked: WebDav.resolveConflict(page.current.engine, page.current.name, modelData.relPath, false)
                            }
                            QQC2.Button {
                                text: I18n.tr("保留云端", "Keep Cloud", "クラウドを保持")
                                icon.name: "cloud-download"
                                enabled: !!page.current && !WebDav.busy && !Saves.busy && !page.currentLocked
                                onClicked: WebDav.resolveConflict(page.current.engine, page.current.name, modelData.relPath, true)
                            }
                        }
                    }
                }
            }
        }
    }

    ColumnLayout {
        spacing: Kirigami.Units.largeSpacing
        Kirigami.FormLayout {
            Layout.fillWidth: true
            QQC2.ComboBox { id: gameBox; Kirigami.FormData.label: I18n.tr("游戏实例", "Game instance", "ゲームのインスタンス")
                model: page.games; textRole: "title"; implicitWidth: Kirigami.Units.gridUnit * 18 }
            QQC2.Label { Kirigami.FormData.label: I18n.tr("存档目录", "Save folder", "セーブフォルダー"); text: page.current ? page.current.savePath : "—"; elide: Text.ElideMiddle; Layout.maximumWidth: Kirigami.Units.gridUnit * 28 }
            QQC2.Label { Kirigami.FormData.label: I18n.tr("管理目录", "Manager folder", "管理フォルダー"); text: page.current ? Saves.managerDir(page.current.engine, page.current.name) : "—"; elide: Text.ElideMiddle; Layout.maximumWidth: Kirigami.Units.gridUnit * 28 }
            QQC2.Label { Kirigami.FormData.label: I18n.tr("本地备份", "Backups", "バックアップ"); text: page.current ? String(page.backups.length) + " / 5" : "—" }
        }
        Kirigami.ActionToolBar {
            Layout.fillWidth: true
            alignment: Qt.AlignLeft
            enabled: !!page.current && !Saves.busy && !Saves.allCgBusy
            actions: [
                Kirigami.Action { text: I18n.tr("备份", "Back up", "バックアップ"); icon.name: "document-save"; onTriggered: page.run("backup") },
                Kirigami.Action { text: I18n.tr("还原最新", "Restore latest", "最新を復元"); icon.name: "document-revert"; enabled: !!page.current && !page.currentLocked && page.backups.length > 0; onTriggered: page.run("restore") },
                Kirigami.Action { text: I18n.tr("备份历史", "Backup history", "バックアップ履歴") + (page.backups.length > 0 ? " (" + page.backups.length + ")" : ""); icon.name: "view-history"; onTriggered: { page.refresh(); backupHistoryDialog.open() } },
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
                Kirigami.Action {
                    text: (WebDav.config.protocol || "webdav").toUpperCase() + I18n.tr(" 同步", " sync", " 同期")
                    icon.name: "folder-cloud"
                    enabled: !!WebDav.config.serverUrl && !WebDav.busy
                    onTriggered: WebDav.syncNow(false)
                },
                Kirigami.Action {
                    text: I18n.tr("处理冲突", "Resolve conflicts", "競合を解決") + " (" + page.conflicts.length + ")"
                    icon.name: "dialog-warning"
                    visible: page.conflicts.length > 0
                    enabled: !!page.current && !WebDav.busy
                    onTriggered: { page.refresh(); conflictsDialog.open() }
                }
            ]
        }
        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: page.conflicts.length > 0
            type: Kirigami.MessageType.Warning
            text: I18n.tr(
                "检测到 %1 个 WebDAV 同步冲突，请选择保留本地或云端版本。",
                "%1 WebDAV sync conflict(s) detected. Choose whether to keep local or cloud versions.",
                "%1 件の WebDAV 同期競合があります。ローカル版またはクラウド版を選択してください。"
            ).arg(page.conflicts.length)
            actions: [
                Kirigami.Action {
                    text: I18n.tr("处理冲突…", "Resolve…", "競合を解決…")
                    icon.name: "dialog-warning"
                    onTriggered: { page.refresh(); conflictsDialog.open() }
                }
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
