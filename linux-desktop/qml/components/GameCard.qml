import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.alicehub.app

Kirigami.Card {
    id: card
    property var game: ({})
    signal activated()
    signal playRequested()
    showClickFeedback: true
    onClicked: activated()

    header: CoverImage {
        source: card.game.cover || ""
        title: card.game.title || ""
        engine: card.game.engine === undefined ? 2 : card.game.engine
        implicitHeight: Kirigami.Units.gridUnit * 7.8
    }
    // Wrapped in a plain Item: Kirigami.Card (KF6 6.32) sometimes hands its contentItem the full card height,
    // and a ColumnLayout would then spread title and badges over it, pushing the badges out of the card.
    contentItem: Item {
        implicitWidth: col.implicitWidth
        implicitHeight: col.implicitHeight
        ColumnLayout {
            id: col
            width: parent.width
            spacing: Kirigami.Units.smallSpacing
            Kirigami.Heading {
                Layout.fillWidth: true
                Layout.alignment: Qt.AlignTop
                level: 4
                text: card.game.title || ""
                elide: Text.ElideRight
                maximumLineCount: 1
            }
            // RowLayout instead of Flow: with Qt 6.11 a Flow inside a ColumnLayout reports an unstable implicit
            // height and the chips ended up outside the card.
            RowLayout {
                Layout.fillWidth: true
                Layout.alignment: Qt.AlignTop
                spacing: Kirigami.Units.smallSpacing
                EngineBadge { engine: card.game.engine === undefined ? 2 : card.game.engine }
                Badge { visible: !!card.game.linked; text: I18n.tr("链接", "Linked", "リンク") }
                Badge { visible: Launcher.running.indexOf(card.game.path) >= 0; text: I18n.tr("运行中", "Running", "実行中") }
            }
        }
    }
    actions: [
        Kirigami.Action {
            text: I18n.tr("启动", "Play", "起動")
            icon.name: "media-playback-start"
            enabled: Launcher.running.indexOf(card.game.path) < 0
            onTriggered: card.playRequested()
        },
        Kirigami.Action {
            icon.name: card.game.favorite ? "starred-symbolic" : "non-starred-symbolic"
            tooltip: I18n.tr("收藏", "Favorite", "お気に入り")
            onTriggered: Prefs.toggleFavorite(card.game.titleKey)
        }
    ]
}
