import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.alicehub.app

Kirigami.ScrollablePage {
    title: I18n.tr("下载任务", "Downloads", "ダウンロード")
    actions: [ Kirigami.Action { text: I18n.tr("清除已完成", "Clear finished", "完了を消去"); icon.name: "edit-clear-history"; onTriggered: Downloads.clearFinished() } ]
    function stateText(s) {
        return ({ queued: I18n.tr("排队中", "Queued", "待機中"), running: I18n.tr("进行中", "Running", "実行中"),
                  paused: I18n.tr("已暂停", "Paused", "一時停止"), done: I18n.tr("已完成", "Done", "完了"),
                  failed: I18n.tr("失败", "Failed", "失敗"), cancelled: I18n.tr("已取消", "Cancelled", "取消") })[s] || s
    }
    function size(b) { return b > 1073741824 ? (b / 1073741824).toFixed(2) + " GiB" : (b / 1048576).toFixed(1) + " MiB" }
    ListView {
        id: list
        model: Downloads.tasks
        delegate: QQC2.ItemDelegate {
            required property var modelData
            width: ListView.view.width
            contentItem: RowLayout {
                ColumnLayout {
                    Layout.fillWidth: true
                    QQC2.Label { text: modelData.title; font.bold: true; elide: Text.ElideRight; Layout.fillWidth: true }
                    QQC2.ProgressBar { Layout.fillWidth: true; from: 0; to: 1; value: Math.max(0, modelData.progress); indeterminate: modelData.state === "running" && modelData.progress < 0 }
                    QQC2.Label {
                        opacity: 0.7
                        text: stateText(modelData.state) + (modelData.step ? " · " + modelData.step : "")
                              + (modelData.total > 0 ? " · " + size(modelData.done) + " / " + size(modelData.total) : "")
                              + (modelData.error ? " · " + modelData.error : "")
                    }
                }
                QQC2.Button { visible: modelData.state === "running" || modelData.state === "queued"; icon.name: "media-playback-pause"; text: I18n.tr("暂停", "Pause", "一時停止"); onClicked: Downloads.pause(modelData.id) }
                QQC2.Button { visible: modelData.state === "paused" || modelData.state === "failed"; icon.name: "media-playback-start"; text: I18n.tr("继续", "Resume", "再開"); enabled: Prefs.onlineFeaturesEnabled; onClicked: Downloads.resume(modelData.id) }
                QQC2.Button { visible: modelData.state !== "done"; icon.name: "dialog-cancel"; text: I18n.tr("取消", "Cancel", "キャンセル"); onClicked: Downloads.cancel(modelData.id) }
            }
        }
        Kirigami.PlaceholderMessage {
            anchors.centerIn: parent
            width: parent.width - Kirigami.Units.gridUnit * 4
            visible: list.count === 0
            icon.name: "folder-download"
            text: I18n.tr("没有下载任务", "No download tasks", "ダウンロードはありません")
            explanation: I18n.tr("在在线商店中选择游戏进行安装；暂停后可继续（核心会保留已下载的数据）。", "Pick a game in the Online Store; paused tasks resume from the core's cache.", "ストアからインストールしてください。一時停止後はキャッシュから再開します。")
        }
    }
}
