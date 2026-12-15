import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.alicehub.app
import QtQuick.Dialogs

// Windows ImportPage: copy folder / link folder (symlink instead of NTFS junction) / archive or disc image.
Kirigami.Page {
    id: page
    title: I18n.tr("导入游戏", "Import Game", "ゲームのインポート")
    FolderDialog { id: folderCopy; title: I18n.tr("选择游戏文件夹", "Choose game folder", "ゲームフォルダーを選択"); onAccepted: Importer.importPath(selectedFolder) }
    FolderDialog { id: folderLink; title: I18n.tr("选择要链接的文件夹", "Choose folder to link", "リンクするフォルダー")
        onAccepted: { const e = Importer.linkFolder(selectedFolder); applicationWindow().showMessage(e || I18n.tr("已链接", "Linked", "リンクしました")) } }
    FileDialog { id: media; title: I18n.tr("选择压缩包或镜像", "Choose archive or disc image", "アーカイブ／イメージを選択")
        nameFilters: ["Archives & images (*.zip *.rar *.7z *.iso *.mdf *.fdi *.d88 *.hdi *.hdm *.xdf *.nfd *.dim)", "All (*)"]
        onAccepted: Importer.importPath(selectedFile) }

    Connections {
        target: Importer
        function onImported(engine, name) { applicationWindow().showMessage(I18n.tr("导入完成：", "Imported: ", "インポート完了：") + name) }
        function onFailed(error) { applicationWindow().showMessage(error) }
    }

    ColumnLayout {
        anchors.fill: parent
        Kirigami.PlaceholderMessage {
            Layout.fillWidth: true; Layout.fillHeight: true
            visible: !Importer.busy
            icon.name: "document-import"
            text: I18n.tr("导入游戏", "Import a game", "ゲームをインポート")
            explanation: I18n.tr("AliceHub 不含任何游戏本体，请使用你合法取得的游戏文件。支持文件夹、.zip/.rar/.7z、.iso/.mdf 以及 PC-98 磁盘镜像。也可以把文件夹/压缩包拖放到此窗口。",
                                 "AliceHub ships no game data; use files you legally own. Folders, .zip/.rar/.7z, .iso/.mdf and PC-98 disk images are supported. You can also drop them on this window.",
                                 "AliceHub にはゲーム本体は含まれません。正規入手したファイルをご利用ください。フォルダー、.zip/.rar/.7z、.iso/.mdf、PC-98 ディスクイメージに対応。ウィンドウへのドラッグ＆ドロップも可能です。")
            helpfulAction: Kirigami.Action { text: I18n.tr("复制文件夹导入", "Copy folder", "フォルダーをコピー"); icon.name: "folder-copy"; onTriggered: folderCopy.open() }
        }
        ColumnLayout {
            visible: Importer.busy
            Layout.fillWidth: true; Layout.fillHeight: true
            Layout.margins: Kirigami.Units.gridUnit * 2
            Item { Layout.fillHeight: true }
            Kirigami.Heading { level: 3; text: I18n.tr("正在导入…", "Importing…", "インポート中…") }
            QQC2.Label { text: Importer.label; elide: Text.ElideMiddle; Layout.fillWidth: true }
            QQC2.ProgressBar { Layout.fillWidth: true; from: 0; to: 1; value: Math.max(0, Importer.progress); indeterminate: Importer.progress < 0 }
            QQC2.Button { text: I18n.tr("取消", "Cancel", "キャンセル"); icon.name: "dialog-cancel"; onClicked: Importer.cancel() }
            Item { Layout.fillHeight: true }
        }
        RowLayout {
            Layout.alignment: Qt.AlignHCenter
            enabled: !Importer.busy
            QQC2.Button { text: I18n.tr("链接文件夹（符号链接）", "Link folder (symlink)", "フォルダーをリンク（シンボリックリンク）"); icon.name: "insert-link"; onClicked: folderLink.open() }
            QQC2.Button { text: I18n.tr("导入压缩包或磁盘镜像", "Import archive or disc image", "アーカイブ・ディスクイメージのインポート"); icon.name: "package"; onClicked: media.open() }
        }
    }
    DropArea {
        anchors.fill: parent
        enabled: !Importer.busy
        onDropped: (drop) => { if (drop.urls.length > 0) Importer.importPath(drop.urls[0]) }
    }
}
