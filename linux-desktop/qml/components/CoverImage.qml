import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.alicehub.app

// Cover art: game-folder cover, else built-in catalog artwork, else a generated placeholder tile.
Item {
    id: root
    property string source: ""
    property string title: ""
    property int engine: 2
    readonly property var engineColors: ["#8a6d3b", "#3b6d8a", "#6d3b8a"]
    implicitWidth: Kirigami.Units.gridUnit * 10
    implicitHeight: Kirigami.Units.gridUnit * 7.8

    Rectangle {
        anchors.fill: parent
        radius: Kirigami.Units.cornerRadius
        color: "#191821"
        visible: img.status !== Image.Ready
        Rectangle { anchors.fill: parent; radius: parent.radius; color: root.engineColors[root.engine] || "#444"; opacity: 0.35 }
        QQC2.Label {
            anchors.centerIn: parent
            width: parent.width - Kirigami.Units.largeSpacing * 2
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            maximumLineCount: 3
            elide: Text.ElideRight
            color: "white"
            font.pointSize: Kirigami.Theme.defaultFont.pointSize * 1.2
            font.bold: true
            text: root.title
        }
    }
    Image {
        id: img
        anchors.fill: parent
        source: root.source
        fillMode: Image.PreserveAspectFit
        asynchronous: true
        smooth: true
        sourceSize.width: 256
    }
}
