import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.alicehub.app
import "components"

// Desktop window: sidebar (GlobalDrawer, collapsible) + page stack with master/detail columns.
// Page set mirrors Windows MainWindow nav (Library / Store / Downloads / Saves / Settings) plus Import, Developer, Help.
Kirigami.ApplicationWindow {
    id: root
    title: "AliceHub"
    width: Kirigami.Units.gridUnit * 60
    height: Kirigami.Units.gridUnit * 40
    minimumWidth: Kirigami.Units.gridUnit * 22
    minimumHeight: Kirigami.Units.gridUnit * 20

    onClosing: (close) => {
        if (Prefs.closeToTray && Tray.available) {
            close.accepted = false
            root.hide()
        }
    }

    property string currentPage: ""
    readonly property var pageUrls: ({
        library: "pages/LibraryPage.qml", store: "pages/StorePage.qml", downloads: "pages/DownloadsPage.qml",
        saves: "pages/SavesPage.qml", import: "pages/ImportPage.qml", settings: "pages/SettingsPage.qml",
        developer: "pages/DeveloperPage.qml", help: "pages/HelpPage.qml"
    })

    function navigate(name) {
        if (!(name in pageUrls)) name = "library"
        currentPage = name
        while (pageStack.layers.depth > 1) pageStack.layers.pop()
        pageStack.clear()
        pageStack.push(Qt.resolvedUrl(pageUrls[name]))
    }
    function openGame(game) {
        while (pageStack.depth > 1) pageStack.pop()
        pageStack.push(Qt.resolvedUrl("pages/GameDetailPage.qml"), { game: game })
    }
    function showMessage(text) { passiveNotification(text, "long") }
    // Sub-pages opened from a game (runtime controls, mods, save editor, input, translation)
    readonly property var subUrls: ({
        runtime: "pages/RuntimePage.qml", mods: "pages/ModsPage.qml", saveeditor: "pages/SaveEditorPage.qml",
        input: "pages/InputPage.qml", translation: "pages/TranslationPage.qml",
        cloudsync: "pages/CloudSyncPage.qml"
    })
    function openSub(kind, props) {
        if (!(kind in subUrls)) return null
        // Sub-pages open as a layer over the columns (like the separate tool windows on Windows/macOS),
        // with a back button; the library / detail columns stay where they were.
        while (pageStack.layers.depth > 1) pageStack.layers.pop()
        const url = Qt.resolvedUrl(subUrls[kind])
        return props ? pageStack.layers.push(url, props) : pageStack.layers.push(url)
    }
    function openRuntime(session) {
        if (!session) return
        if (pageStack.layers.depth > 1 && pageStack.layers.currentItem && pageStack.layers.currentItem.session === session)
            return
        openSub("runtime", { session: session })
    }
    function sessionFor(game) { return game && game.path ? Launcher.session(game.path) : null }

    pageStack.globalToolBar.style: Kirigami.ApplicationHeaderStyle.ToolBar
    pageStack.globalToolBar.showNavigationButtons: Kirigami.ApplicationHeaderStyle.ShowBackButton
    pageStack.columnView.columnResizeMode: Kirigami.ColumnView.DynamicColumns
    pageStack.defaultColumnWidth: Kirigami.Units.gridUnit * 28

    globalDrawer: Kirigami.GlobalDrawer {
        id: drawer
        title: "AliceHub"
        titleIcon: "org.alicehub.AliceHub"
        isMenu: false
        collapsible: true
        collapseButtonVisible: root.wideScreen
        modal: !root.wideScreen
        showHeaderWhenCollapsed: true
        actions: [
            Kirigami.Action { text: I18n.tr("游戏库", "Library", "ライブラリ");      icon.name: "view-list-icons"; checked: root.currentPage === "library";   onTriggered: root.navigate("library") },
            Kirigami.Action { text: I18n.tr("在线商店", "Online Store", "オンラインストア"); icon.name: "applications-games"; checked: root.currentPage === "store"; onTriggered: root.navigate("store") },
            Kirigami.Action { text: I18n.tr("下载任务", "Downloads", "ダウンロード");  icon.name: "folder-download"; checked: root.currentPage === "downloads"; onTriggered: root.navigate("downloads") },
            Kirigami.Action { text: I18n.tr("存档管理", "Save Manager", "セーブ管理");  icon.name: "document-save"; checked: root.currentPage === "saves"; onTriggered: root.navigate("saves") },
            Kirigami.Action { text: I18n.tr("导入游戏", "Import Game", "ゲームのインポート"); icon.name: "document-import"; checked: root.currentPage === "import"; onTriggered: root.navigate("import") },
            Kirigami.Action { separator: true },
            Kirigami.Action { text: I18n.tr("设置", "Settings", "設定");               icon.name: "configure"; checked: root.currentPage === "settings"; onTriggered: root.navigate("settings") },
            Kirigami.Action { text: I18n.tr("开发者与诊断", "Developer", "開発者");     icon.name: "run-build"; checked: root.currentPage === "developer"; onTriggered: root.navigate("developer") },
            Kirigami.Action { text: I18n.tr("帮助", "Help", "ヘルプ");                  icon.name: "help-contents"; checked: root.currentPage === "help"; onTriggered: root.navigate("help") }
        ]
    }

    // Running games + active downloads strip (macOS "running-game strip" / DownloadQueueBar equivalent)
    footer: QQC2.ToolBar {
        visible: Launcher.running.length > 0 || Downloads.activeCount > 0 || Importer.busy
        contentItem: RowLayout {
            Kirigami.Icon { source: "media-playback-start"; implicitWidth: Kirigami.Units.iconSizes.small; implicitHeight: implicitWidth; visible: Launcher.running.length > 0 }
            QQC2.Label { visible: Launcher.running.length > 0
                text: I18n.tr("运行中：", "Running: ", "実行中：") }
            Repeater {
                model: Launcher.sessions
                RowLayout {
                    required property var modelData
                    spacing: 0
                    QQC2.ToolButton {
                        text: modelData.title + (modelData.perf.fps !== undefined ? " · " + modelData.perf.fps.toFixed(0) + " FPS" : "")
                        icon.name: "configure"
                        QQC2.ToolTip.text: I18n.tr("运行时控制", "Runtime controls", "ランタイム制御"); QQC2.ToolTip.visible: hovered
                        onClicked: root.openRuntime(modelData)
                    }
                    QQC2.ToolButton {
                        icon.name: "camera-photo-symbolic"
                        display: QQC2.AbstractButton.IconOnly
                        enabled: !modelData.screenshotBusy
                        QQC2.ToolTip.text: I18n.tr("纯净截图", "Clean Screenshot", "クリーン撮影"); QQC2.ToolTip.visible: hovered
                        onClicked: modelData.takeScreenshot()
                    }
                    Connections {
                        target: modelData
                        function onScreenshotCompleted(ok, message) {
                            const layer = root.pageStack.layers.depth > 1 ? root.pageStack.layers.currentItem : null
                            if (message && message.length > 0 && (!layer || layer.session !== modelData))
                                root.showMessage(message)
                        }
                    }
                }
            }
            QQC2.ToolButton {
                visible: Launcher.running.length > 0
                icon.name: Launcher.privacyActive ? "view-visible" : "view-private"
                text: Launcher.privacyActive ? I18n.tr("恢复游戏窗口", "Restore games", "ゲームを再表示") : I18n.tr("隐私模式", "Privacy", "プライバシー")
                QQC2.ToolTip.text: I18n.tr("隐藏并暂停所有游戏", "Hide and pause all games", "全ゲームを隠して一時停止") + (Shortcuts.sequence ? " (" + Shortcuts.sequence + ")" : "")
                QQC2.ToolTip.visible: hovered
                onClicked: Launcher.togglePrivacy()
            }
            QQC2.Label { visible: Launcher.syncing.length > 0; text: I18n.tr("WebDAV 同步中…", "WebDAV syncing…", "WebDAV 同期中…") }
            Item { Layout.fillWidth: true }
            QQC2.Label { visible: Downloads.activeCount > 0
                text: I18n.tr("下载任务：", "Downloads: ", "ダウンロード：") + Downloads.activeCount }
            QQC2.Label { visible: Importer.busy; text: I18n.tr("正在导入…", "Importing…", "インポート中…") }
        }
    }

    // Privacy hotkey: KGlobalAccel registers it system-wide when available; otherwise it works while AliceHub has focus.
    Shortcut { sequence: Shortcuts.sequence; enabled: !Shortcuts.globalAvailable && Shortcuts.sequence.length > 0; context: Qt.ApplicationShortcut; onActivated: Shortcuts.trigger() }

    Shortcut { sequences: [StandardKey.Back, "Escape"]; enabled: pageStack.layers.depth > 1; onActivated: pageStack.layers.pop() }

    SubtitleWindow { }
    PerfOverlayWindow { }
    OnboardingDialog { id: onboarding }
    function showOnboarding() { onboarding.step = 0; onboarding.open() }

    Connections {
        target: Launcher
        function onSyncMessage(text) { root.showMessage(text) }
        function onGameFinished(title, code, crashed, error) {
            root.showMessage(title + " — " + (error ? error : (crashed || code !== 0 ? I18n.tr("异常退出", "exited abnormally", "異常終了") + " (" + code + ")" : I18n.tr("已退出", "closed", "終了"))))
        }
    }

    // Deferred so the first page is created once the window's scene exists (avoids
    // "Created graphical object was not placed in the graphics scene").
    // StartView (--view): open a sub-page or dialog directly (CI screenshots / desktop actions).
    function openStartView() {
        const g = StartGame && StartGame.name ? StartGame : null
        switch (StartView) {
        case "onboarding": showOnboarding(); break
        case "runtime": {
            if (!g) break
            if (!Launcher.isRunning(g.path)) Launcher.launch(g.engine, g.name)
            const tryOpen = () => { const s = sessionFor(g); if (s) openRuntime(s); else Qt.callLater(() => waitSession.start()) }
            waitSession.callback = tryOpen
            tryOpen()
            break
        }
        case "mods": case "saveeditor": if (g) openSub(StartView, { game: g }); break
        case "input": case "translation": openSub(StartView, { game: g }); break
        case "cloudsync": openSub("cloudsync"); break
        case "": break
        default: {
            const page = pageStack.currentItem
            if (page && typeof page.openDialog === "function") page.openDialog(StartView)
        }
        }
    }
    Timer { id: startViewTimer; interval: 400; onTriggered: root.openStartView() }
    Timer { id: waitSession; property var callback; interval: 200; onTriggered: callback() }

    Component.onCompleted: Qt.callLater(() => {
        navigate(StartPage)
        if (StartGame && StartGame.name) openGame(StartGame)
        if (StartView) startViewTimer.start()
        else if (!Prefs.onboardingCompleted && !ScreenshotMode) showOnboarding()
    })
}
