import QtQuick
import org.alicehub.app

Badge {
    property int engine: 2
    text: ["System 1–3", "System 3.5", "System 4"][engine]
}
