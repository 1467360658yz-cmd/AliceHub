import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.alicehub.app
import "../components"

// Windows LibraryPage / macOS LauncherView: search, category filter, sorting, cover grid.
Kirigami.ScrollablePage {
    id: page
    title: I18n.tr("游戏库", "Library", "ライブラリ")

    actions: [
        Kirigami.Action {
            displayComponent: Kirigami.SearchField {
                placeholderText: I18n.tr("搜索游戏…", "Search games…", "ゲームを検索…")
                text: LibraryView.filterText
                onTextChanged: LibraryView.filterText = text
            }
        },
        Kirigami.Action {
            text: I18n.tr("排序", "Sort", "並び替え")
            icon.name: "view-sort"
            Kirigami.Action { text: I18n.tr("名称 (A–Z)", "Name (A–Z)", "名前順"); checkable: true; checked: LibraryView.sortMode === "name"; onTriggered: LibraryView.sortMode = "name" }
            Kirigami.Action { text: I18n.tr("按引擎", "By engine", "エンジン順"); checkable: true; checked: LibraryView.sortMode === "engine"; onTriggered: LibraryView.sortMode = "engine" }
        },
        Kirigami.Action { text: I18n.tr("刷新", "Refresh", "更新"); icon.name: "view-refresh"; onTriggered: Library.rescan() },
        Kirigami.Action { text: I18n.tr("导入游戏", "Import", "インポート"); icon.name: "document-import"; onTriggered: applicationWindow().navigate("import") }
    ]

    // Category switcher: checkable ToolButtons in a ButtonGroup (avoids the qqc2-desktop-style TabBar warning).
    header: QQC2.ToolBar {
        contentItem: RowLayout {
            spacing: Kirigami.Units.smallSpacing
            QQC2.ButtonGroup { id: cats }
            Repeater {
                model: [
                    { k: "all", t: I18n.tr("全部", "All", "すべて") + " (" + Library.count + ")" },
                    { k: "favorites", t: I18n.tr("收藏", "Favorites", "お気に入り") },
                    { k: "system4", t: "System 4" },
                    { k: "system35", t: "System 3.5" },
                    { k: "system3", t: "System 1–3" }
                ]
                delegate: QQC2.ToolButton {
                    required property var modelData
                    text: modelData.t
                    checkable: true
                    checked: LibraryView.category === modelData.k
                    QQC2.ButtonGroup.group: cats
                    onClicked: LibraryView.category = modelData.k
                }
            }
            Item { Layout.fillWidth: true }
        }
    }

    GridView {
        id: grid
        reuseItems: true
        model: LibraryView
        readonly property real minColW: Kirigami.Units.gridUnit * 12
        readonly property int columns: Math.max(1, Math.min(8, Math.floor(Math.max(1, width) / minColW)))
        cellWidth: width > 0 ? Math.max(1, Math.floor(width / columns)) : minColW
        cellHeight: Math.max(1, Math.round(Kirigami.Units.gridUnit * 17.5))
        cacheBuffer: cellHeight * 2

        delegate: Item {
            id: delegateItem
            required property int index
            required property var model
            width: grid.cellWidth
            height: grid.cellHeight

            GameCard {
                anchors.fill: parent
                anchors.margins: Kirigami.Units.smallSpacing
                game: delegateItem.model || ({})
                onActivated: {
                    const g = LibraryView.get(delegateItem.index)
                    if (g && g.path) applicationWindow().openGame(g)
                }
                onPlayRequested: {
                    const g = LibraryView.get(delegateItem.index)
                    if (!g || !g.name) return
                    const err = Launcher.launch(g.engine, g.name)
                    if (err) applicationWindow().showMessage(g.title + ": " + err)
                }
            }
        }

        Kirigami.PlaceholderMessage {
            anchors.centerIn: parent
            width: Math.max(0, parent.width - Kirigami.Units.gridUnit * 4)
            visible: grid.count === 0
            icon.name: "applications-games"
            text: LibraryView.category === "favorites" ? I18n.tr("暂无收藏游戏", "No favorite games yet", "お気に入りのゲームはまだありません")
                                                       : I18n.tr("游戏库为空", "Your library is empty", "ライブラリは空です")
            explanation: I18n.tr("可导入本地文件夹/压缩包，或在在线商店中安装。", "Import a folder/archive, or install from the Online Store.", "フォルダー／アーカイブをインポートするか、ストアからインストールしてください。")
            helpfulAction: Kirigami.Action {
                icon.name: "document-import"
                text: I18n.tr("导入游戏", "Import Game", "ゲームのインポート")
                onTriggered: applicationWindow().navigate("import")
            }
        }
    }
}
