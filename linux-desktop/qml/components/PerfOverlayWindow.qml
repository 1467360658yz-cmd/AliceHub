import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import QtQuick.Window
import org.kde.kirigami as Kirigami
import org.alicehub.app

// Settings → "Performance overlay": small always-on-top FPS readout for each running game
// (engine perf telemetry). A separate window because the engines render with SDL.
Window {
    id: win
    objectName: "perfOverlay"
    readonly property var list: Launcher.sessions.filter(s => s && s.perf && s.perf.fps !== undefined)
    visible: Prefs.perfOverlay && list.length > 0
    flags: Qt.Tool | Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint
    color: "transparent"
    title: "AliceHub FPS"
    width: Kirigami.Units.gridUnit * 13
    height: col.implicitHeight + Kirigami.Units.largeSpacing * 2
    x: Kirigami.Units.gridUnit; y: Kirigami.Units.gridUnit
    Rectangle {
        anchors.fill: parent; radius: Kirigami.Units.cornerRadius; color: Qt.rgba(0, 0, 0, 0.72)
        MouseArea { anchors.fill: parent; onPressed: win.startSystemMove() }
        ColumnLayout {
            id: col; anchors.fill: parent; anchors.margins: Kirigami.Units.largeSpacing
            Repeater {
                model: win.list
                ColumnLayout {
                    required property var modelData
                    Layout.fillWidth: true
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Kirigami.Units.smallSpacing
                        QQC2.Label { text: modelData.title; color: "#c0c4cc"; elide: Text.ElideRight; Layout.fillWidth: true }
                        QQC2.ToolButton {
                            icon.name: "camera-photo-symbolic"
                            icon.color: "white"
                            enabled: !modelData.screenshotBusy
                            display: QQC2.AbstractButton.IconOnly
                            QQC2.ToolTip.text: I18n.tr("纯净截图", "Clean Screenshot", "クリーン撮影")
                            QQC2.ToolTip.visible: hovered
                            onClicked: modelData.takeScreenshot()
                        }
                    }
                    QQC2.Label { text: modelData.perf.fps.toFixed(1) + " FPS"; color: modelData.perf.fps >= 55 ? "#7ee787" : modelData.perf.fps >= 30 ? "#f2cc60" : "#ff7b72"; font.bold: true; font.pixelSize: 20 }
                    QQC2.Label { text: modelData.perf.avgFrameMs.toFixed(2) + " ms · 1% " + modelData.perf.lowFps.toFixed(0); color: "#c0c4cc" }
                }
            }
        }
    }
}
