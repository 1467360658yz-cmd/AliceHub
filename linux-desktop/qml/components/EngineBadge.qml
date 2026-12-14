import QtQuick
import QtQuick.Controls as QQC2
import org.kde.kirigami as Kirigami
import org.alicehub.app

Kirigami.Chip {
    property int engine: 2
    text: ["System 1–3", "System 3.5", "System 4"][engine]
    checkable: false
    closable: false
    down: false
}
