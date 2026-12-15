import QtQuick
import QtQuick.Controls as QQC2
import org.kde.kirigami as Kirigami

// Small read-only pill. Replaces Kirigami.Chip for static tags: with KF6 6.32 / Qt 6.11 a Chip inside a
// card's layout was positioned outside the card for some delegates.
Item {
    id: root
    property alias text: label.text
    implicitWidth: label.implicitWidth + Kirigami.Units.largeSpacing * 1.5
    implicitHeight: label.implicitHeight + Kirigami.Units.smallSpacing * 1.5
    Rectangle {
        anchors.fill: parent
        radius: Kirigami.Units.cornerRadius
        color: Kirigami.Theme.backgroundColor
        border.width: 1
        border.color: Qt.alpha(Kirigami.Theme.textColor, 0.3)
    }
    QQC2.Label {
        id: label
        anchors.centerIn: parent
        color: Kirigami.Theme.textColor
    }
}
