import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import QtQuick.Window
import org.kde.kirigami as Kirigami
import org.alicehub.app

// Floating translation subtitles (Windows TranslationSubtitleWindow): frameless, on top, draggable
// unless locked (locked = click-through); pause / retranslate per game.
Window {
    id: win
    objectName: "subtitleWindow"
    property var lines: Translation.subtitles
    visible: lines.length > 0
    title: I18n.tr("AliceHub 翻译字幕", "AliceHub subtitles", "AliceHub 字幕")
    flags: Qt.Tool | Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint | (Translation.locked ? Qt.WindowTransparentForInput : 0)
    color: "transparent"
    width: Kirigami.Units.gridUnit * 44
    height: Math.max(Kirigami.Units.gridUnit * 4, col.implicitHeight + Kirigami.Units.largeSpacing * 2)
    x: Screen.width > 0 ? (Screen.width - width) / 2 : 0
    y: Screen.height > 0 ? Screen.height - height - Kirigami.Units.gridUnit * 4 : 0

    Rectangle {
        anchors.fill: parent
        radius: Translation.transparentSubtitle ? 0 : Kirigami.Units.cornerRadius * 2
        color: Translation.transparentSubtitle ? "transparent" : Qt.rgba(0.07, 0.07, 0.09, Translation.opacity / 100)
        MouseArea { anchors.fill: parent; enabled: !Translation.locked; onPressed: win.startSystemMove() }
        ColumnLayout {
            id: col
            anchors.fill: parent
            anchors.margins: Kirigami.Units.largeSpacing
            Repeater {
                model: win.lines
                ColumnLayout {
                    required property var modelData
                    Layout.fillWidth: true
                    RowLayout {
                        Layout.fillWidth: true
                        visible: !(Translation.transparentSubtitle && Translation.locked)
                        QQC2.Label { text: modelData.title + (modelData.paused ? " · " + I18n.tr("已暂停", "paused", "一時停止") : ""); color: "#b0b4c0"; font.pixelSize: Translation.fontSize * 0.6; Layout.fillWidth: true
                            style: Translation.transparentSubtitle ? Text.Outline : Text.Normal; styleColor: "black" }
                        QQC2.ToolButton { icon.name: Translation.transparentSubtitle ? "view-visible" : "view-hidden"; icon.color: "white"; visible: !Translation.locked
                            QQC2.ToolTip.text: I18n.tr("透明字幕模式", "Transparent subtitle mode", "透過字幕モード"); QQC2.ToolTip.visible: hovered
                            onClicked: Translation.transparentSubtitle = !Translation.transparentSubtitle }
                        QQC2.ToolButton { icon.name: modelData.paused ? "media-playback-start" : "media-playback-pause"; icon.color: "white"; visible: !Translation.locked
                            onClicked: Translation.setSubtitlePaused(modelData.instanceId, !modelData.paused) }
                        QQC2.ToolButton { icon.name: "view-refresh"; icon.color: "white"; visible: !Translation.locked; onClicked: Translation.retranslate(modelData.instanceId) }
                    }
                    QQC2.Label { visible: Translation.showOriginal && modelData.source.length > 0; text: modelData.source; color: "#c8ccd6"
                        font.pixelSize: Translation.fontSize * 0.75; wrapMode: Text.Wrap; Layout.fillWidth: true
                        style: Translation.transparentSubtitle ? Text.Outline : Text.Normal; styleColor: "black" }
                    QQC2.Label { text: modelData.text.length ? modelData.text : I18n.tr("翻译中…", "Translating…", "翻訳中…"); color: "white"
                        font.pixelSize: Translation.fontSize; font.bold: true; wrapMode: Text.Wrap; Layout.fillWidth: true; style: Text.Outline; styleColor: "black" }
                }
            }
        }
    }
}
