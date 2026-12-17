import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.alicehub.app

Kirigami.Dialog {
    id: dlg
    property string gameTitle: ""
    property var links: []

    title: I18n.tr("支持正版", "Support Official", "正規品を応援")
    preferredWidth: Kirigami.Units.gridUnit * 28
    standardButtons: Kirigami.Dialog.Close
    padding: Kirigami.Units.largeSpacing

    function openFor(gameTitleText, gameId, installDir, engine) {
        dlg.gameTitle = gameTitleText || ""
        dlg.links = Tools.officialStoreLinks(
            gameId || "",
            installDir || "",
            engine === undefined || engine === null ? -1 : engine,
            Prefs.effectiveLanguage
        )
        dlg.open()
    }

    ColumnLayout {
        spacing: Kirigami.Units.smallSpacing
        QQC2.Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            opacity: 0.75
            text: dlg.gameTitle.length > 0
                ? I18n.tr("选择「%1」的官方正版购买页面：",
                          "Choose an official store page for \"%1\":",
                          "「%1」の公式ストアページを選択してください：").arg(dlg.gameTitle)
                : I18n.tr("选择官方正版购买页面：",
                          "Choose an official store page:",
                          "公式ストアページを選択してください：")
        }
        QQC2.ScrollView {
            id: linkScroll
            Layout.fillWidth: true
            contentWidth: availableWidth
            implicitHeight: Math.min(Kirigami.Units.gridUnit * 18, Math.max(Kirigami.Units.gridUnit * 4, dlg.links.length * Kirigami.Units.gridUnit * 3.4))
            ColumnLayout {
                width: linkScroll.availableWidth
                spacing: Kirigami.Units.smallSpacing
                Repeater {
                    model: dlg.links
                    delegate: QQC2.ItemDelegate {
                        required property var modelData
                        Layout.fillWidth: true
                        contentItem: RowLayout {
                            spacing: Kirigami.Units.smallSpacing
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2
                                QQC2.Label {
                                    Layout.fillWidth: true
                                    text: modelData.label || ""
                                    font.bold: true
                                    elide: Text.ElideRight
                                }
                                QQC2.Label {
                                    Layout.fillWidth: true
                                    text: modelData.host || ""
                                    opacity: 0.7
                                    font: Kirigami.Theme.smallFont
                                    elide: Text.ElideRight
                                }
                            }
                            Kirigami.Icon {
                                source: "go-next"
                                implicitWidth: Kirigami.Units.iconSizes.small
                                implicitHeight: implicitWidth
                                opacity: 0.7
                            }
                        }
                        onClicked: {
                            Qt.openUrlExternally(modelData.url)
                            dlg.close()
                        }
                    }
                }
            }
        }
    }
}
