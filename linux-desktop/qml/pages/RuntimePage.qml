import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import QtQuick.Window
import org.kde.kirigami as Kirigami
import org.alicehub.app
import "../components"

// Windows RuntimeControlWindow / macOS runtime panel: live controls for one running game over the
// engine's runtime-control mailbox (ALICEHUB_RUNTIME_IPC_DIR). Presets come from ModifierCatalog.
Kirigami.ScrollablePage {
    id: page
    globalToolBarStyle: Kirigami.ApplicationHeaderStyle.ToolBar
    property var session: null
    readonly property var appWin: QQC2.ApplicationWindow.window
    readonly property var def: session ? session.definition : ({})
    readonly property bool sys4: !!session && session.engine === 2
    readonly property bool sys35: !!session && session.engine === 1
    readonly property bool supportsSpeedSkip: sys4 || sys35
    readonly property bool supportsFontScale: sys4 || sys35
    readonly property bool supportsLiveUpscaler: sys4 || sys35
    function syncUiScale() {
        fontScale.value = session ? session.fontScale : 100
        letterSpacingSlider.value = session ? session.letterSpacing : 100
        lineSpacingSlider.value = session ? session.lineSpacing : 100
        overflowGuardSwitch.checked = session ? session.overflowGuard : true
        sbScale.value = session ? session.scrollbarScale : 100
    }
    readonly property var activeCharGroups: (page.def && page.def.charGroups && page.def.charGroups.length > 0) ? page.def.charGroups : []
    readonly property var activeCharGroup: {
        const gs = page.activeCharGroups
        if (!gs.length) return null
        const idx = page.session ? Math.max(0, Math.min(gs.length - 1, page.session.charGroupIndex)) : 0
        return gs[idx]
    }
    readonly property var activeCharFields: {
        if (page.activeCharGroup && page.activeCharGroup.fields) return page.activeCharGroup.fields
        return (page.def && page.def.charFields) ? page.def.charFields : []
    }
    function applyMenuSectionOrder() {
        if (!page.session || typeof runtimeSectionsCol === "undefined") return
        const order = page.session.menuSectionOrder || ["playback", "quicksave", "restart", "mixer", "modifier"]
        const map = {
            "playback": playbackSection,
            "quicksave": quickSaveSection,
            "restart": restartSectionBtn,
            "mixer": mixerSection,
            "modifier": modifierMainSection
        }
        const ordered = [connWarningBanner, feedbackBanner, statusCard, perfHudItem]
        for (let i = 0; i < order.length; ++i) {
            const it = map[order[i]]
            if (it) ordered.push(it)
        }
        ordered.push(otherActionsSection)
        runtimeSectionsCol.children = ordered
    }
    function syncUpscaler() {
        runtimeUpscalerBox.currentIndex = session ? session.upscalerMode : 0
    }
    readonly property var audioMixer: session ? session.audioMixer : ({})
    readonly property var quickSave: session ? session.quickSave : ({})
    readonly property bool quickSaveSupported: !!session && session.quickSaveSupported
    readonly property bool quickSaveBusy: !!session && session.quickSaveBusy
    readonly property bool textInputFocused: {
        const item = Window.activeFocusItem
        return !!item && ((item instanceof TextInput) || (item instanceof TextEdit))
    }
    readonly property var quickSaveSlots: {
        if (!quickSave || !quickSave.supported) return []
        const s = quickSave.slots || []
        if (s.length > 0) return s
        const max = quickSave.maxSlots > 0 ? quickSave.maxSlots : 10
        const arr = []
        for (let i = 1; i <= max; ++i) arr.push({ slot: i, exists: false, compatible: false, timestampMs: 0, sizeBytes: 0, thumbnailPath: "" })
        return arr
    }
    property int pendingDeleteQuickSaveSlot: 0
    property int selectedCharId: -1
    property int selectedCharScope: -1
    property int srItemCategory: 0
    property int selectedSrItemId: -1
    property string pendingSrBatchKind: ""
    readonly property var srItemCategoryValues: [0, 1, 2, 3, 9, -1]
    readonly property bool usingModItems: !!(page.session && page.session.liveState && !Array.isArray(page.session.liveState.srItems) && Array.isArray(page.session.liveState.modItems))
    readonly property var srItems: {
        if (!page.session || !page.session.liveState) return []
        if (Array.isArray(page.session.liveState.srItems)) return page.session.liveState.srItems
        if (Array.isArray(page.session.liveState.modItems)) return page.session.liveState.modItems
        return []
    }
    property int syncedMaster: 100
    property int syncedBgm: 100
    property int syncedSe: 100
    property int syncedVoice: 100
    property int syncedMuteMask: 0
    function srItemTypeLabel(t) {
        if (t === 1) return I18n.tr("消耗品", "Consumable", "消費")
        if (t === 2) return I18n.tr("可装备", "Equippable", "装備")
        if (t === 3) return I18n.tr("固定装备", "Fixed Equip", "固定装備")
        if (t === 9) return I18n.tr("事件物品", "Event Item", "イベント")
        return I18n.tr("其他", "Other", "その他")
    }
    function srItemOwnedCount() {
        let n = 0
        for (let i = 0; i < page.srItems.length; ++i) {
            if (Number(page.srItems[i].count || 0) > 0) ++n
        }
        return n
    }
    function filteredSrItems() {
        const q = (typeof srItemSearch !== "undefined" && srItemSearch.text)
            ? srItemSearch.text.trim().toLowerCase() : ""
        const out = []
        for (let i = 0; i < page.srItems.length; ++i) {
            const it = page.srItems[i]
            if (!it) continue
            const modId = page.usingModItems ? String(it.id || "") : ""
            const numId = it.itemId !== undefined ? Number(it.itemId) : (page.usingModItems ? (i + 1) : -1)
            if (page.usingModItems ? !modId.length : numId < 1) continue
            const cnt = Number(it.count || 0)
            const cat = page.srItemCategory
            const catOk = page.usingModItems
                ? (cat === -1 ? cnt > 0 : true)
                : ((cat === 0) ? true : (cat === -1 ? cnt > 0 : Number(it.type || 0) === cat))
            if (!catOk) continue
            const name = String(it.name || "")
            const desc = String(it.desc || "")
            const idStr = page.usingModItems ? modId : String(numId)
            if (q.length > 0 && name.toLowerCase().indexOf(q) < 0 && desc.toLowerCase().indexOf(q) < 0 && idStr.toLowerCase().indexOf(q) < 0 && ("#" + idStr) !== q)
                continue
            const stackable = page.usingModItems ? (it.stackable !== false) : !!it.stackable
            const maxCount = Math.max(1, Number(it.maxCount || (stackable ? 99 : 1)))
            const status = cnt <= 0
                ? I18n.tr("未持有", "None", "未所持")
                : (stackable ? ("×" + cnt) : I18n.tr("已持有", "Owned", "所持中"))
            out.push({
                itemId: page.usingModItems ? (i + 1) : numId,
                modId: modId,
                name: name,
                desc: desc,
                type: Number(it.type || 0),
                count: cnt,
                maxCount: maxCount,
                stackable: stackable,
                owner: String(it.owner || ""),
                label: (page.usingModItems ? name : ("#" + idStr + " " + name)) + " · " + status
            })
        }
        return out
    }
    function selectedSrItem() {
        const list = page.filteredSrItems()
        if (!list.length) return null
        for (let i = 0; i < list.length; ++i) {
            if (list[i].itemId === page.selectedSrItemId) return list[i]
        }
        return list[0]
    }
    function syncSelectedSrItem() {
        const list = page.filteredSrItems()
        if (!list.length) {
            page.selectedSrItemId = -1
            return
        }
        let idx = 0
        for (let i = 0; i < list.length; ++i) {
            if (list[i].itemId === page.selectedSrItemId) { idx = i; break }
        }
        page.selectedSrItemId = list[idx].itemId
        if (srItemBox.currentIndex !== idx) srItemBox.currentIndex = idx
        if (!srItemSpin.activeFocus && srItemSpin.value !== list[idx].count) srItemSpin.value = list[idx].count
    }
    function selectedCharacter() {
        const list = page.session ? page.session.characters : []
        if (!list || charBox.currentIndex < 0 || charBox.currentIndex >= list.length) return null
        return list[charBox.currentIndex] || null
    }
    function syncSelectedCharacter() {
        const list = page.session ? page.session.characters : []
        if (!list || list.length === 0) return
        let idx = 0
        for (let i = 0; i < list.length; ++i) {
            const c = list[i]
            if (!c) continue
            const cScope = c.scope !== undefined ? c.scope : -1
            if (c.index === page.selectedCharId && cScope === page.selectedCharScope) { idx = i; break }
        }
        if (charBox.currentIndex !== idx) charBox.currentIndex = idx
        const cur = list[idx]
        if (cur) {
            page.selectedCharId = cur.index !== undefined ? cur.index : -1
            page.selectedCharScope = cur.scope !== undefined ? cur.scope : -1
        }
    }
    function loc(o, base) { const k = base || ""; return I18n.tr(o[k + "zh"] || o.zh, o[k + "en"] || o.en, o[k + "ja"] || o.ja) }
    function formatBytes(bytes) {
        const n = Number(bytes || 0)
        if (n <= 0) return ""
        if (n >= 1048576) return (n / 1048576).toFixed(2) + " MiB"
        if (n >= 1024) return (n / 1024).toFixed(1) + " KiB"
        return n + " B"
    }
    function formatQuickSaveMeta(slot) {
        if (!slot || !slot.exists) return I18n.tr("空槽位", "Empty", "空き")
        const parts = []
        if (!slot.compatible) parts.push(I18n.tr("版本不兼容", "Incompatible", "バージョン不一致"))
        const ts = Number(slot.timestampMs || 0)
        if (ts > 0) parts.push(Qt.formatDateTime(new Date(ts), "yyyy-MM-dd HH:mm:ss"))
        else if (slot.compatible) parts.push(I18n.tr("已保存", "Saved", "保存済み"))
        const sz = formatBytes(slot.sizeBytes)
        if (sz.length > 0) parts.push(sz)
        return parts.join(" · ")
    }
    function syncMixer(force) {
        const m = page.audioMixer || {}
        const nm = m.master !== undefined ? Number(m.master) : 100
        const nb = m.bgm !== undefined ? Number(m.bgm) : 100
        const ns = m.se !== undefined ? Number(m.se) : 100
        const nv = m.voice !== undefined ? Number(m.voice) : 100
        const nk = m.muteMask !== undefined ? Number(m.muteMask) : 0
        if (!force && mixerTimer.running) return
        if (force || nm !== page.syncedMaster) {
            if (!masterSlider.pressed) masterSlider.value = nm
            page.syncedMaster = nm
        }
        if (force || nb !== page.syncedBgm) {
            if (!bgmSlider.pressed) bgmSlider.value = nb
            page.syncedBgm = nb
        }
        if (force || ns !== page.syncedSe) {
            if (!seSlider.pressed) seSlider.value = ns
            page.syncedSe = ns
        }
        if (force || nv !== page.syncedVoice) {
            if (!voiceSlider.pressed) voiceSlider.value = nv
            page.syncedVoice = nv
        }
        if (force || nk !== page.syncedMuteMask) {
            masterMute.checked = (nk & 1) !== 0
            bgmMute.checked = (nk & 2) !== 0
            seMute.checked = (nk & 4) !== 0
            voiceMute.checked = (nk & 8) !== 0
            page.syncedMuteMask = nk
        }
    }
    function applyMixerNow() {
        mixerTimer.stop()
        if (!page.session) return
        const mask = (masterMute.checked ? 1 : 0)
                   | (bgmMute.checked ? 2 : 0)
                   | (seMute.checked ? 4 : 0)
                   | (voiceMute.checked ? 8 : 0)
        page.session.setAudioMixer(
            Math.round(masterSlider.value),
            Math.round(bgmSlider.value),
            Math.round(seSlider.value),
            Math.round(voiceSlider.value),
            mask
        )
    }

    function deactivateSession() {
        speedTimer.stop()
        mixerTimer.stop()
        if (!session) return
        const win = page.appWin
        const cur = win && win.pageStack && win.pageStack.layers && win.pageStack.layers.depth > 1
            ? win.pageStack.layers.currentItem : null
        if (!cur || cur === page || cur.session !== session)
            session.active = false
    }

    title: session ? I18n.tr("运行时控制", "Runtime controls", "ランタイム制御") + " · " + session.title : ""
    onSessionChanged: {
        if (!session) {
            speedTimer.stop()
            mixerTimer.stop()
            const win = page.appWin
            if (win && win.pageStack && win.pageStack.layers && win.pageStack.layers.currentItem === page) {
                win.pageStack.layers.pop()
            }
            return
        }
        syncUiScale()
        syncUpscaler()
        syncMixer(true)
        syncSelectedCharacter()
        applyMenuSectionOrder()
    }
    Component.onCompleted: {
        syncUiScale()
        syncUpscaler()
        syncMixer(true)
        syncSelectedCharacter()
        applyMenuSectionOrder()
        if (session) session.active = true
    }
    QQC2.StackView.onRemoved: deactivateSession()
    Component.onDestruction: deactivateSession()
    Connections {
        target: page.session
        function onUiScaleChanged() { page.syncUiScale() }
        function onUpscalerChanged() { page.syncUpscaler() }
        function onCharactersChanged() { page.syncSelectedCharacter() }
        function onLiveStateChanged() { page.syncSelectedSrItem() }
        function onAudioMixerChanged() { page.syncMixer(false) }
        function onMenuSectionOrderChanged() { page.applyMenuSectionOrder() }
        function onScreenshotCompleted(ok, message) {
            if (message && message.length > 0 && page.appWin)
                page.appWin.showMessage(message)
        }
    }

    Timer {
        id: mixerTimer
        interval: 150
        onTriggered: page.applyMixerNow()
    }

    Shortcut {
        sequence: "F5"
        enabled: page.visible && !!page.session && page.session.connected && page.quickSaveSupported && !page.quickSaveBusy && !page.textInputFocused
        onActivated: if (page.session) page.session.quickSaveDefaultSlot()
    }
    Shortcut {
        sequence: "F7"
        enabled: page.visible && !!page.session && page.session.connected && page.quickSaveSupported && !page.quickSaveBusy && !page.textInputFocused
        onActivated: if (page.session) page.session.quickLoadDefaultSlot()
    }

    actions: [
        Kirigami.Action { text: I18n.tr("返回", "Back", "戻る"); icon.name: "go-previous"; displayHint: Kirigami.DisplayHint.KeepVisible; onTriggered: if (page.appWin) page.appWin.pageStack.layers.pop() },
        Kirigami.Action {
            text: I18n.tr("纯净截图", "Clean Screenshot", "クリーン撮影")
            icon.name: "camera-photo-symbolic"
            displayHint: Kirigami.DisplayHint.KeepVisible
            visible: !!page.session
            enabled: !!page.session && !page.session.screenshotBusy
            onTriggered: if (page.session) page.session.takeScreenshot()
        },
        Kirigami.Action {
            text: I18n.tr("刷新", "Refresh", "更新")
            icon.name: "view-refresh"
            enabled: !!page.session
            onTriggered: {
                if (!page.session) return
                page.session.refresh()
                if (page.session.connected) {
                    page.session.refreshAudioMixer()
                    page.session.refreshQuickSaves()
                }
            }
        },
        Kirigami.Action {
            text: page.session && page.session.hidden ? I18n.tr("显示并继续", "Show & resume", "表示して再開") : I18n.tr("隐藏并暂停", "Hide & pause", "隠して一時停止")
            icon.name: page.session && page.session.hidden ? "view-visible" : "view-hidden"
            enabled: !!page.session && page.session.connected
            onTriggered: if (page.session) page.session.setHidden(!page.session.hidden)
        },
        Kirigami.Action { text: I18n.tr("结束游戏", "Stop game", "ゲームを終了"); icon.name: "media-playback-stop"; enabled: !!page.session; onTriggered: if (page.session) Launcher.stop(page.session.gameDir) }
    ]

    ColumnLayout {
        id: runtimeSectionsCol
        spacing: Kirigami.Units.largeSpacing

        Kirigami.InlineMessage {
            id: connWarningBanner
            Layout.fillWidth: true
            visible: !!page.session && !page.session.connected
            type: Kirigami.MessageType.Warning
            text: I18n.tr("正在连接游戏进程……（引擎启动后自动连接；若长时间未连接，说明此引擎版本不支持运行时控制）",
                          "Connecting to the game… (connects once the engine is up; engines without runtime control never connect)",
                          "ゲームに接続中…（エンジン起動後に自動接続。接続しない場合はこのエンジンが未対応です）")
        }
        Kirigami.InlineMessage {
            id: feedbackBanner
            Layout.fillWidth: true
            visible: !!page.session && page.session.feedback.length > 0
            type: page.session && page.session.feedbackOk ? Kirigami.MessageType.Positive : Kirigami.MessageType.Error
            text: page.session ? page.session.feedback : ""
        }

        // ---- status + performance
        Kirigami.AbstractCard {
            id: statusCard
            Layout.fillWidth: true
            contentItem: ColumnLayout {
                spacing: Kirigami.Units.smallSpacing
                GridLayout {
                    Layout.fillWidth: true
                    columns: 4; columnSpacing: Kirigami.Units.largeSpacing
                    QQC2.Label { text: I18n.tr("状态", "Status", "状態"); opacity: 0.7 }
                    QQC2.Label { text: page.session && page.session.connected ? I18n.tr("已连接", "Connected", "接続済み") + (page.session.hidden ? " · " + I18n.tr("已隐藏", "hidden", "非表示") : "") : I18n.tr("未连接", "Not connected", "未接続")
                        color: page.session && page.session.connected ? Kirigami.Theme.positiveTextColor : Kirigami.Theme.neutralTextColor }
                    QQC2.Label { text: I18n.tr("修改器游戏", "Modifier game", "モディファイア対象"); opacity: 0.7 }
                    QQC2.Label { text: page.def.name ? page.def.name + " (" + (page.session ? page.session.liveGame : "") + ")" : (page.session && page.session.liveGame) || "—" }
                    QQC2.Label { text: "PID"; opacity: 0.7 }
                    QQC2.Label { text: page.session ? String(page.session.pid) : "—" }
                    QQC2.Label { text: I18n.tr("摘要", "Summary", "概要"); opacity: 0.7 }
                    QQC2.Label { text: (page.session && page.session.summary) || "—"; Layout.fillWidth: true; elide: Text.ElideRight }
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Kirigami.Units.smallSpacing
                    visible: !!page.session
                    QQC2.Button {
                        text: I18n.tr("纯净截图", "Clean Screenshot", "クリーン撮影")
                        icon.name: "camera-photo-symbolic"
                        enabled: !!page.session && !page.session.screenshotBusy
                        QQC2.ToolTip.text: I18n.tr("一键截取纯净游戏画面（不含浮窗）", "One-tap clean screenshot (game frame only)", "ワンタップでゲーム画面のみをクリーン撮影")
                        QQC2.ToolTip.visible: hovered
                        onClicked: if (page.session) page.session.takeScreenshot()
                    }
                    QQC2.Button {
                        text: I18n.tr("打开截图目录", "Open Screenshots Folder", "スクリーンショットフォルダを開く")
                        icon.name: "folder-open"
                        enabled: !!page.session
                        QQC2.ToolTip.text: !!page.session && page.session.lastScreenshotPath.length > 0
                            ? page.session.lastScreenshotPath
                            : I18n.tr("在文件管理器中打开截图保存目录", "Open screenshots directory in file manager", "ファイルマネージャーでスクリーンショットフォルダを開く")
                        QQC2.ToolTip.visible: hovered
                        onClicked: {
                            if (page.session && !page.session.openScreenshotsFolder() && page.appWin)
                                page.appWin.showMessage(I18n.tr("无法打开截图目录", "Could not open screenshots folder", "スクリーンショットフォルダを開けませんでした"))
                        }
                    }
                    QQC2.BusyIndicator {
                        running: !!page.session && page.session.screenshotBusy
                        visible: running
                        implicitWidth: Kirigami.Units.iconSizes.small
                        implicitHeight: implicitWidth
                    }
                    QQC2.Label {
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                        opacity: 0.75
                        visible: !!page.session && page.session.screenshotStatus.length > 0
                        text: page.session ? page.session.screenshotStatus : ""
                    }
                }
            }
        }
        PerfHud { id: perfHudItem; Layout.fillWidth: true; perf: page.session ? page.session.perf : ({}) ; visible: !!page.session && page.session.perf.fps !== undefined }

        Kirigami.FormLayout {
            id: playbackSection
            Layout.fillWidth: true
            enabled: !!page.session && page.session.connected

            Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: I18n.tr("速度与跳过", "Speed & skip", "速度とスキップ"); visible: page.supportsSpeedSkip }
            QQC2.Switch { Kirigami.FormData.label: I18n.tr("Ctrl 快进", "Ctrl skip", "Ctrl スキップ"); visible: page.supportsSpeedSkip; checked: !!page.session && page.session.ctrlSkip; onToggled: if (page.session) page.session.setCtrlSkip(checked) }
            QQC2.Button { Kirigami.FormData.label: I18n.tr("过场动画", "Movie", "ムービー"); visible: page.sys4; text: I18n.tr("跳过当前动画", "Skip current movie", "再生中のムービーをスキップ")
                icon.name: "media-skip-forward"; enabled: !!page.session && page.session.movieActive; onClicked: if (page.session) page.session.skipMovie() }
            RowLayout {
                Kirigami.FormData.label: I18n.tr("游戏速度", "Game speed", "ゲーム速度")
                visible: page.supportsSpeedSkip
                QQC2.Slider { id: speed; from: 50; to: 500; stepSize: 10; value: page.session ? page.session.speed : 100; implicitWidth: Kirigami.Units.gridUnit * 14
                    onMoved: speedTimer.restart() }
                QQC2.Label { text: Math.round(speed.value) + "%"; Layout.preferredWidth: Kirigami.Units.gridUnit * 3 }
                Repeater { model: [100, 200, 300, 500]
                    QQC2.Button { required property int modelData; text: modelData + "%"; flat: true; onClicked: if (page.session) page.session.setSpeed(modelData) } }
                Timer { id: speedTimer; interval: 250; onTriggered: if (page.session) page.session.setSpeed(Math.round(speed.value)) }
            }
        }

        // ---- quick save (System 4, 10 slots)
        Kirigami.AbstractCard {
            id: quickSaveSection
            Layout.fillWidth: true
            visible: page.quickSaveSupported
            enabled: !!page.session && page.session.connected
            contentItem: ColumnLayout {
                spacing: Kirigami.Units.smallSpacing
                RowLayout {
                    Layout.fillWidth: true
                    Kirigami.Heading { level: 4; text: I18n.tr("即时存档", "Quick Save", "クイックセーブ"); Layout.fillWidth: true }
                    QQC2.BusyIndicator { running: page.quickSaveBusy; visible: running; implicitWidth: Kirigami.Units.iconSizes.medium; implicitHeight: implicitWidth }
                    QQC2.Button {
                        icon.name: "view-refresh"; flat: true; enabled: !page.quickSaveBusy
                        QQC2.ToolTip.text: I18n.tr("刷新槽位", "Refresh slots", "スロットを更新")
                        QQC2.ToolTip.visible: hovered
                        onClicked: if (page.session) page.session.refreshQuickSaves()
                    }
                }
                QQC2.Label {
                    Layout.fillWidth: true; wrapMode: Text.Wrap; opacity: 0.7
                    text: I18n.tr("10 个独立即时存档槽位（保存当前进度、画面与音频，不影响游戏自带存档；快捷键：F5 保存槽位 1 / F7 读取槽位 1）",
                                  "10 instant save-state slots separate from in-game saves (progress, visuals & audio; shortcuts: F5 Save Slot 1 / F7 Load Slot 1)",
                                  "ゲーム内セーブとは独立した 10 個のクイックセーブスロット（進行・画面・音声；ショートカット：F5 スロット 1 保存 / F7 読込）")
                }
                Repeater {
                    model: page.quickSaveSlots
                    delegate: RowLayout {
                        required property var modelData
                        Layout.fillWidth: true
                        spacing: Kirigami.Units.smallSpacing
                        Rectangle {
                            Layout.preferredWidth: 96
                            Layout.preferredHeight: 56
                            Layout.alignment: Qt.AlignVCenter
                            radius: 6
                            color: Qt.rgba(Kirigami.Theme.textColor.r, Kirigami.Theme.textColor.g, Kirigami.Theme.textColor.b, 0.08)
                            border.width: 1
                            border.color: Qt.rgba(Kirigami.Theme.textColor.r, Kirigami.Theme.textColor.g, Kirigami.Theme.textColor.b, 0.16)
                            clip: true

                            Image {
                                id: thumbImg
                                anchors.fill: parent
                                anchors.margins: 1
                                fillMode: Image.PreserveAspectCrop
                                cache: false
                                asynchronous: true
                                smooth: true
                                sourceSize.width: 192
                                source: (modelData.exists && modelData.thumbnailPath && modelData.thumbnailPath.length > 0)
                                    ? ("file://" + modelData.thumbnailPath + "?v=" + (modelData.timestampMs || 0))
                                    : ""
                                visible: status === Image.Ready
                            }
                            QQC2.Label {
                                anchors.centerIn: parent
                                visible: thumbImg.status !== Image.Ready
                                text: modelData.exists ? ("#" + (modelData.slot || 0)) : I18n.tr("空", "Empty", "空")
                                font.bold: true
                                opacity: 0.55
                            }
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            Layout.alignment: Qt.AlignVCenter
                            spacing: 2
                            QQC2.Label {
                                text: I18n.tr("槽位 ", "Slot ", "スロット ") + (modelData.slot || 0)
                                font.bold: true
                                Layout.fillWidth: true
                                elide: Text.ElideRight
                            }
                            QQC2.Label {
                                Layout.fillWidth: true
                                elide: Text.ElideRight
                                text: page.formatQuickSaveMeta(modelData)
                                opacity: modelData.exists ? (modelData.compatible ? 0.9 : 1.0) : 0.6
                                color: modelData.exists && !modelData.compatible ? Kirigami.Theme.negativeTextColor : Kirigami.Theme.textColor
                            }
                        }
                        QQC2.Button {
                            text: modelData.slot === 1
                                ? I18n.tr("保存 (F5)", "Save (F5)", "保存 (F5)")
                                : I18n.tr("保存", "Save", "保存")
                            icon.name: "document-save"
                            enabled: !page.quickSaveBusy
                            QQC2.ToolTip.text: modelData.slot === 1
                                ? I18n.tr("即时保存到槽位 1（快捷键 F5）", "Quick save to Slot 1 (Shortcut: F5)", "スロット 1 にクイックセーブ（ショートカット: F5）")
                                : ""
                            QQC2.ToolTip.visible: hovered && modelData.slot === 1
                            onClicked: if (page.session) page.session.quickSaveSlot(modelData.slot)
                        }
                        QQC2.Button {
                            text: modelData.slot === 1
                                ? I18n.tr("读取 (F7)", "Load (F7)", "読込 (F7)")
                                : I18n.tr("读取", "Load", "読込")
                            icon.name: "document-open"
                            enabled: !page.quickSaveBusy && !!modelData.exists && !!modelData.compatible
                            QQC2.ToolTip.text: modelData.slot === 1
                                ? I18n.tr("读取槽位 1（快捷键 F7）", "Quick load Slot 1 (Shortcut: F7)", "スロット 1 をクイックロード（ショートカット: F7）")
                                : ""
                            QQC2.ToolTip.visible: hovered && modelData.slot === 1
                            onClicked: if (page.session) page.session.quickLoadSlot(modelData.slot)
                        }
                        QQC2.Button {
                            icon.name: "user-trash"
                            display: QQC2.AbstractButton.IconOnly
                            enabled: !page.quickSaveBusy && !!modelData.exists
                            QQC2.ToolTip.text: I18n.tr("删除槽位", "Delete slot", "スロットを削除")
                            QQC2.ToolTip.visible: hovered
                            Accessible.name: I18n.tr(
                                "删除槽位 " + (modelData.slot || 0),
                                "Delete Slot " + (modelData.slot || 0),
                                "スロット " + (modelData.slot || 0) + " を削除")
                            onClicked: {
                                page.pendingDeleteQuickSaveSlot = modelData.slot
                                deleteQuickSaveDialog.open()
                            }
                        }
                    }
                }
            }
        }

        QQC2.Button {
            id: restartSectionBtn
            Layout.fillWidth: true
            text: I18n.tr("重新开始游戏…", "Restart game…", "ゲームを再起動…")
            icon.name: "view-refresh"
            enabled: !!page.session && page.session.connected && !page.quickSaveBusy
            onClicked: restartDialog.open()
        }

        // ---- independent audio mixer (System 4 & System 3.5)
        Kirigami.AbstractCard {
            id: mixerSection
            Layout.fillWidth: true
            visible: !!page.audioMixer.supported
            enabled: !!page.session && page.session.connected
            contentItem: ColumnLayout {
                spacing: Kirigami.Units.smallSpacing
                RowLayout {
                    Layout.fillWidth: true
                    Kirigami.Heading { level: 4; text: I18n.tr("独立混音器", "Independent Audio Mixer", "オーディオミキサー"); Layout.fillWidth: true }
                    QQC2.Button {
                        text: I18n.tr("重置", "Reset", "リセット")
                        icon.name: "document-revert"
                        onClicked: {
                            mixerTimer.stop()
                            masterSlider.value = 100
                            bgmSlider.value = 100
                            seSlider.value = 100
                            voiceSlider.value = 100
                            masterMute.checked = false
                            bgmMute.checked = false
                            seMute.checked = false
                            voiceMute.checked = false
                            if (page.session) page.session.resetAudioMixer()
                        }
                    }
                }
                QQC2.Label {
                    Layout.fillWidth: true; wrapMode: Text.Wrap; opacity: 0.7
                    text: I18n.tr("实时调节主音量 / BGM / SE / 语音增益与静音并按游戏自动记忆，不修改游戏内音量设置",
                                  "Adjust Master / BGM / SE / Voice gain and mute live (remembered per game) without changing in-game volume settings",
                                  "各チャンネルの音量とミュートをリアルタイム調整しゲームごとに保存（ゲーム内音量設定は変更しません）")
                }
                GridLayout {
                    Layout.fillWidth: true
                    columns: 4
                    columnSpacing: Kirigami.Units.largeSpacing
                    rowSpacing: Kirigami.Units.smallSpacing

                    QQC2.Label { text: I18n.tr("主音量", "Master", "マスター") }
                    QQC2.Slider { id: masterSlider; from: 0; to: 150; stepSize: 5; value: 100; Layout.fillWidth: true; Layout.minimumWidth: Kirigami.Units.gridUnit * 8; opacity: masterMute.checked ? 0.5 : 1.0; onMoved: mixerTimer.restart() }
                    QQC2.Label { text: masterMute.checked ? I18n.tr("静音", "Muted", "消音") : Math.round(masterSlider.value) + "%"; Layout.preferredWidth: Kirigami.Units.gridUnit * 4; horizontalAlignment: Text.AlignRight }
                    QQC2.CheckBox { id: masterMute; text: I18n.tr("静音", "Mute", "ミュート"); onToggled: page.applyMixerNow() }

                    QQC2.Label { text: I18n.tr("背景音乐 (BGM)", "BGM", "BGM") }
                    QQC2.Slider { id: bgmSlider; from: 0; to: 200; stepSize: 5; value: 100; Layout.fillWidth: true; Layout.minimumWidth: Kirigami.Units.gridUnit * 8; opacity: bgmMute.checked ? 0.5 : 1.0; onMoved: mixerTimer.restart() }
                    QQC2.Label { text: bgmMute.checked ? I18n.tr("静音", "Muted", "消音") : Math.round(bgmSlider.value) + "%"; Layout.preferredWidth: Kirigami.Units.gridUnit * 4; horizontalAlignment: Text.AlignRight }
                    QQC2.CheckBox { id: bgmMute; text: I18n.tr("静音", "Mute", "ミュート"); onToggled: page.applyMixerNow() }

                    QQC2.Label { text: !!page.audioMixer.hasVoice ? I18n.tr("音效 (SE)", "SE", "効果音 (SE)") : I18n.tr("音效与语音", "SE & Voice", "効果音・音声") }
                    QQC2.Slider { id: seSlider; from: 0; to: 200; stepSize: 5; value: 100; Layout.fillWidth: true; Layout.minimumWidth: Kirigami.Units.gridUnit * 8; opacity: seMute.checked ? 0.5 : 1.0; onMoved: mixerTimer.restart() }
                    QQC2.Label { text: seMute.checked ? I18n.tr("静音", "Muted", "消音") : Math.round(seSlider.value) + "%"; Layout.preferredWidth: Kirigami.Units.gridUnit * 4; horizontalAlignment: Text.AlignRight }
                    QQC2.CheckBox { id: seMute; text: I18n.tr("静音", "Mute", "ミュート"); onToggled: page.applyMixerNow() }

                    QQC2.Label { visible: !!page.audioMixer.hasVoice; text: I18n.tr("角色语音", "Voice", "音声") }
                    QQC2.Slider { id: voiceSlider; visible: !!page.audioMixer.hasVoice; from: 0; to: 200; stepSize: 5; value: 100; Layout.fillWidth: true; Layout.minimumWidth: Kirigami.Units.gridUnit * 8; opacity: voiceMute.checked ? 0.5 : 1.0; onMoved: mixerTimer.restart() }
                    QQC2.Label { visible: !!page.audioMixer.hasVoice; text: voiceMute.checked ? I18n.tr("静音", "Muted", "消音") : Math.round(voiceSlider.value) + "%"; Layout.preferredWidth: Kirigami.Units.gridUnit * 4; horizontalAlignment: Text.AlignRight }
                    QQC2.CheckBox { id: voiceMute; visible: !!page.audioMixer.hasVoice; text: I18n.tr("静音", "Mute", "ミュート"); onToggled: page.applyMixerNow() }
                }
            }
        }

        Kirigami.FormLayout {
            id: modifierMainSection
            Layout.fillWidth: true
            enabled: !!page.session && page.session.connected

            Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: I18n.tr("锁定", "Locks", "ロック"); visible: (page.def.locks || []).length > 0 }
            ColumnLayout {
              visible: (page.def.locks || []).length > 0
              Repeater {
                model: page.def.locks || []
                QQC2.CheckBox {
                    required property var modelData
                    text: page.loc(modelData)
                    checked: !!page.session && (page.session.locks & modelData.bit) !== 0
                    onToggled: if (page.session) page.session.setLockBit(modelData.bit, checked)
                }
              }
            }

            Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: I18n.tr("快捷指令", "Quick actions", "クイック操作"); visible: (page.def.actions || []).length > 0 }
            Flow {
                Layout.fillWidth: true; Layout.maximumWidth: Kirigami.Units.gridUnit * 30
                spacing: Kirigami.Units.smallSpacing
                visible: (page.def.actions || []).length > 0
                Repeater {
                    model: page.def.actions || []
                    QQC2.Button {
                        required property var modelData
                        required property int index
                        text: page.loc(modelData) + (modelData.highRisk ? " ⚠" : "")
                        onClicked: {
                            if (!page.session) return
                            if (modelData.highRisk) { riskDialog.index = index; riskDialog.open() }
                            else page.session.applyQuickAction(index)
                        }
                    }
                }
            }
            RowLayout {
                Kirigami.FormData.label: I18n.tr("作弊码", "Cheat code", "チートコード")
                visible: page.sys4 && !!page.def.cheatCodes
                QQC2.TextField { id: cheat; placeholderText: "whosyourdaddy"; implicitWidth: Kirigami.Units.gridUnit * 14; onAccepted: if (page.session) page.session.applyCheatCode(text) }
                QQC2.Button { text: I18n.tr("发送", "Send", "送信"); icon.name: "document-send"; enabled: cheat.text.length > 0; onClicked: if (page.session) page.session.applyCheatCode(cheat.text) }
            }

            Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: I18n.tr("数值与资源", "Resources", "数値・リソース"); visible: (page.def.resources || []).length > 0 }
            GridLayout {
              columns: 2; visible: (page.def.resources || []).length > 0
              Repeater {
                id: resLabels; model: page.def.resources || []
                QQC2.Label { required property var modelData; required property int index; text: page.loc(modelData); Layout.row: index; Layout.column: 0 }
              }
              Repeater {
                id: resources
                model: page.def.resources || []
                QQC2.TextField {
                    required property var modelData
                    required property int index
                    Layout.row: index; Layout.column: 1
                    placeholderText: {
                        const sk = modelData.stateKey || modelData.key
                        if (!page.session) return ""
                        if (page.session.liveState[sk] !== undefined) return String(page.session.liveState[sk])
                        if (page.session.liveState[modelData.key] !== undefined) return String(page.session.liveState[modelData.key])
                        return ""
                    }
                    validator: IntValidator {}
                    implicitWidth: Kirigami.Units.gridUnit * 10
                    property string key: modelData.key
                }
              }
            }
            QQC2.Button {
                visible: (page.def.resources || []).length > 0
                text: I18n.tr("应用数值", "Apply values", "数値を適用"); icon.name: "dialog-ok-apply"
                onClicked: {
                    if (!page.session) return
                    const v = {}
                    for (let i = 0; i < resources.count; ++i) { const f = resources.itemAt(i); if (f && f.text.length) v[f.key] = f.text }
                    page.session.applyResources(v)
                }
            }

            Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: I18n.tr("角色属性", "Characters", "キャラ属性"); visible: page.activeCharFields.length > 0 }
            QQC2.ComboBox {
                id: charGroupBox
                Kirigami.FormData.label: I18n.tr("编辑分组", "Group", "グループ")
                visible: page.activeCharGroups.length > 1
                model: {
                    const out = []
                    for (let i = 0; i < page.activeCharGroups.length; ++i)
                        out.push(page.loc(page.activeCharGroups[i]))
                    return out
                }
                currentIndex: page.session ? page.session.charGroupIndex : 0
                implicitWidth: Kirigami.Units.gridUnit * 16
                onActivated: {
                    page.selectedCharId = -1
                    page.selectedCharScope = -1
                    if (page.session) page.session.setCharGroupIndex(currentIndex)
                }
            }
            QQC2.ComboBox {
                id: charBox
                Kirigami.FormData.label: I18n.tr("角色", "Character", "キャラ")
                visible: page.activeCharFields.length > 0
                model: page.session ? page.session.characters : []
                textRole: "label"; implicitWidth: Kirigami.Units.gridUnit * 16
                onActivated: {
                    const ch = page.selectedCharacter()
                    page.selectedCharId = ch && ch.index !== undefined ? ch.index : -1
                    page.selectedCharScope = ch && ch.scope !== undefined ? ch.scope : -1
                }
            }
            GridLayout {
              columns: 2; visible: page.activeCharFields.length > 0
              Repeater {
                model: page.activeCharFields
                QQC2.Label { required property var modelData; required property int index; text: page.loc(modelData); Layout.row: index; Layout.column: 0 }
              }
              Repeater {
                id: charFields
                model: page.activeCharFields
                QQC2.TextField {
                    required property var modelData
                    required property int index
                    Layout.row: index; Layout.column: 1
                    readonly property var current: {
                        const _live = page.session ? page.session.liveState : null
                        const ch = page.selectedCharacter()
                        return (ch && ch.values) ? ch.values : ({})
                    }
                    placeholderText: current[modelData.key] !== undefined ? String(current[modelData.key]) : ""
                    validator: IntValidator {}
                    implicitWidth: Kirigami.Units.gridUnit * 10
                    property string key: modelData.key
                }
              }
            }
            RowLayout {
                visible: page.activeCharFields.length > 0
                QQC2.Button { text: I18n.tr("应用到角色", "Apply to character", "キャラに適用"); icon.name: "dialog-ok-apply"
                    onClicked: {
                        if (!page.session) return
                        const ch = page.selectedCharacter()
                        if (!ch || ch.index === undefined) return
                        const v = {}
                        for (let i = 0; i < charFields.count; ++i) { const f = charFields.itemAt(i); if (f && f.text.length) v[f.key] = f.text }
                        page.session.applyCharacter(ch.index, v, ch.scope !== undefined ? ch.scope : -1)
                    } }
                QQC2.Button { text: I18n.tr("一键强化", "Boost", "一括強化"); icon.name: "go-up"; visible: Object.keys(page.def.charBoost || {}).length > 0 && (!page.activeCharGroup || page.activeCharGroup.editKey === "exCharEdit")
                    onClicked: {
                        if (!page.session) return
                        const ch = page.selectedCharacter()
                        if (!ch || ch.index === undefined) return
                        page.session.boostCharacter(ch.index)
                    } }
            }

            Kirigami.Separator {
                Kirigami.FormData.isSection: true
                Kirigami.FormData.label: I18n.tr("自选物品", "Item Picker", "アイテム選択")
                visible: page.srItems.length > 0
            }
            QQC2.Label {
                Kirigami.FormData.label: I18n.tr("持有进度", "Inventory", "所持状況")
                visible: page.srItems.length > 0
                opacity: 0.78
                text: I18n.tr(
                    "已持有 " + page.srItemOwnedCount() + " / " + page.srItems.length + " · 显示 " + page.filteredSrItems().length + " 项",
                    "Owned " + page.srItemOwnedCount() + " / " + page.srItems.length + " · Showing " + page.filteredSrItems().length,
                    "所持 " + page.srItemOwnedCount() + " / " + page.srItems.length + " · 表示 " + page.filteredSrItems().length + " 件")
            }
            QQC2.TextField {
                id: srItemSearch
                Kirigami.FormData.label: I18n.tr("搜索物品", "Search item", "アイテム検索")
                visible: page.srItems.length > 0
                placeholderText: I18n.tr("名称 / 说明 / 编号…", "Name, description, or ID…", "名前・説明・ID…")
                implicitWidth: Kirigami.Units.gridUnit * 18
                onTextChanged: page.syncSelectedSrItem()
            }
            QQC2.ComboBox {
                id: srItemCategoryBox
                Kirigami.FormData.label: I18n.tr("分类", "Category", "分類")
                visible: page.srItems.length > 0
                implicitWidth: Kirigami.Units.gridUnit * 14
                currentIndex: {
                    const idx = page.srItemCategoryValues.indexOf(page.srItemCategory)
                    return idx >= 0 ? idx : 0
                }
                model: [
                    I18n.tr("全部", "All", "すべて"),
                    I18n.tr("消耗品", "Consumables", "消費アイテム"),
                    I18n.tr("可装备", "Equippable", "装備可能"),
                    I18n.tr("固定装备", "Fixed Equip", "固定装備"),
                    I18n.tr("事件物品", "Event Items", "イベント"),
                    I18n.tr("已持有", "Owned", "所持中")
                ]
                onActivated: {
                    page.srItemCategory = page.srItemCategoryValues[currentIndex] !== undefined
                        ? page.srItemCategoryValues[currentIndex] : 0
                    page.syncSelectedSrItem()
                }
            }
            QQC2.ComboBox {
                id: srItemBox
                Kirigami.FormData.label: I18n.tr("选择物品", "Select item", "アイテム")
                visible: page.srItems.length > 0
                implicitWidth: Kirigami.Units.gridUnit * 20
                model: page.filteredSrItems()
                textRole: "label"
                onActivated: {
                    const list = page.filteredSrItems()
                    const it = list[currentIndex]
                    if (it) {
                        page.selectedSrItemId = it.itemId
                        srItemSpin.value = it.count
                    }
                }
            }
            QQC2.Label {
                visible: page.srItems.length > 0
                wrapMode: Text.WordWrap
                opacity: 0.78
                Layout.fillWidth: true
                text: {
                    const it = page.selectedSrItem()
                    if (!it) return I18n.tr("没有匹配的物品", "No matching items", "一致するアイテムがありません")
                    const parts = [page.srItemTypeLabel(it.type)]
                    if (it.count > 0 && it.owner.length > 0)
                        parts.push(I18n.tr("装备中：" + it.owner, "Equipped: " + it.owner, "装備中：" + it.owner))
                    if (it.desc.length > 0)
                        parts.push(it.desc)
                    return parts.join(" · ")
                }
            }
            RowLayout {
                visible: page.srItems.length > 0 && !!page.selectedSrItem() && page.selectedSrItem().stackable
                QQC2.SpinBox {
                    id: srItemSpin
                    from: 0
                    to: (page.selectedSrItem() && page.selectedSrItem().maxCount) ? page.selectedSrItem().maxCount : 99
                    editable: true
                    value: 0
                }
                QQC2.Button {
                    text: I18n.tr("应用", "Apply", "適用")
                    icon.name: "dialog-ok-apply"
                    onClicked: {
                        const it = page.selectedSrItem()
                        if (page.session && it) {
                            const hi = it.maxCount ? it.maxCount : 99
                            const parsed = parseInt(srItemSpin.contentItem ? srItemSpin.contentItem.text : srItemSpin.value, 10)
                            const nextVal = Math.max(0, Math.min(hi, Number.isNaN(parsed) ? srItemSpin.value : parsed))
                            srItemSpin.value = nextVal
                            it.modId ? page.session.applyModItemEdit(it.modId, nextVal, hi) : page.session.applySrItemEdit(it.itemId, nextVal)
                        }
                    }
                }
                QQC2.Button {
                    text: "+1"
                    onClicked: {
                        const it = page.selectedSrItem()
                        if (page.session && it) {
                            const hi = it.maxCount ? it.maxCount : 99
                            const nextVal = Math.min(hi, it.count + 1)
                            srItemSpin.value = nextVal
                            it.modId ? page.session.applyModItemEdit(it.modId, nextVal, hi) : page.session.applySrItemEdit(it.itemId, nextVal)
                        }
                    }
                }
                QQC2.Button {
                    text: {
                        const it = page.selectedSrItem()
                        return String((it && it.maxCount) ? it.maxCount : 99)
                    }
                    onClicked: {
                        const it = page.selectedSrItem()
                        if (page.session && it) {
                            const hi = it.maxCount ? it.maxCount : 99
                            srItemSpin.value = hi
                            it.modId ? page.session.applyModItemEdit(it.modId, hi, hi) : page.session.applySrItemEdit(it.itemId, hi)
                        }
                    }
                }
                QQC2.Button {
                    text: I18n.tr("清0", "Clear", "0にする")
                    onClicked: {
                        const it = page.selectedSrItem()
                        if (page.session && it) { srItemSpin.value = 0; it.modId ? page.session.applyModItemEdit(it.modId, 0, it.maxCount) : page.session.applySrItemEdit(it.itemId, 0) }
                    }
                }
            }
            RowLayout {
                visible: page.srItems.length > 0 && !!page.selectedSrItem() && !page.selectedSrItem().stackable
                QQC2.Button {
                    text: I18n.tr("获得", "Give", "入手")
                    icon.name: "list-add"
                    enabled: {
                        const it = page.selectedSrItem()
                        return !!it && it.count <= 0
                    }
                    onClicked: {
                        const it = page.selectedSrItem()
                        if (page.session && it) it.modId ? page.session.applyModItemEdit(it.modId, 1, it.maxCount) : page.session.applySrItemEdit(it.itemId, 1)
                    }
                }
                QQC2.Button {
                    text: I18n.tr("移除", "Remove", "削除")
                    icon.name: "list-remove"
                    enabled: {
                        const it = page.selectedSrItem()
                        return !!it && it.count > 0
                    }
                    onClicked: {
                        const it = page.selectedSrItem()
                        if (page.session && it) it.modId ? page.session.applyModItemEdit(it.modId, 0, it.maxCount) : page.session.applySrItemEdit(it.itemId, 0)
                    }
                }
            }
            RowLayout {
                visible: page.srItems.length > 0 && !page.usingModItems
                QQC2.Button {
                    text: I18n.tr("全部消耗品 ×99", "All Consumables ×99", "全消費アイテム ×99")
                    onClicked: {
                        page.pendingSrBatchKind = "consumables"
                        srBatchDialog.open()
                    }
                }
                QQC2.Button {
                    text: I18n.tr("全部普通装备", "All Equippable", "全通常装備")
                    onClicked: {
                        page.pendingSrBatchKind = "equips"
                        srBatchDialog.open()
                    }
                }
            }

            Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: I18n.tr("画面超分", "Image upscaling", "画面アップスケーリング"); visible: page.supportsLiveUpscaler }
            RowLayout {
                Kirigami.FormData.label: I18n.tr("超分模式", "Upscaling mode", "アップスケール方式")
                visible: page.supportsLiveUpscaler
                QQC2.ComboBox {
                    id: runtimeUpscalerBox
                    implicitWidth: Kirigami.Units.gridUnit * 13
                    model: [
                        I18n.tr("默认（关闭）", "Default (Off)", "既定（オフ）"),
                        "Anime4K",
                        "AMD FSR 1.0",
                        "FidelityFX CAS",
                        "Lanczos",
                        "Catmull-Rom",
                        "xBRZ",
                        I18n.tr("锐利双线性", "Sharp Bilinear", "シャープバイリニア"),
                        I18n.tr("最近邻", "Nearest", "最近傍補間")
                    ]
                    currentIndex: page.session ? page.session.upscalerMode : 0
                    onActivated: {
                        if (page.session)
                            page.session.setUpscaler(Tools.upscalerDefaults(currentIndex))
                    }
                }
                QQC2.Label {
                    opacity: 0.7
                    text: I18n.tr("实时热切换，无需重启", "Applies live, no restart", "再起動なしで即時適用")
                }
            }

            Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: I18n.tr("界面与字体微调", "UI scale & typography", "UI スケール・フォント調整"); visible: page.supportsFontScale }
            RowLayout {
                Kirigami.FormData.label: I18n.tr("字体大小", "Font size", "フォントサイズ"); visible: page.supportsFontScale
                QQC2.Slider { id: fontScale; from: 75; to: 160; stepSize: 5; value: 100; implicitWidth: Kirigami.Units.gridUnit * 12 }
                QQC2.Label { text: Math.round(fontScale.value) + "%"; Layout.preferredWidth: Kirigami.Units.gridUnit * 3 }
            }
            RowLayout {
                Kirigami.FormData.label: I18n.tr("字间距", "Letter spacing", "文字間隔"); visible: page.supportsFontScale
                QQC2.Slider { id: letterSpacingSlider; from: 50; to: 200; stepSize: 5; value: 100; implicitWidth: Kirigami.Units.gridUnit * 12 }
                QQC2.Label { text: Math.round(letterSpacingSlider.value) + "%"; Layout.preferredWidth: Kirigami.Units.gridUnit * 3 }
            }
            RowLayout {
                Kirigami.FormData.label: I18n.tr("行间距", "Line spacing", "行間"); visible: page.supportsFontScale
                QQC2.Slider { id: lineSpacingSlider; from: 50; to: 200; stepSize: 5; value: 100; implicitWidth: Kirigami.Units.gridUnit * 12 }
                QQC2.Label { text: Math.round(lineSpacingSlider.value) + "%"; Layout.preferredWidth: Kirigami.Units.gridUnit * 3 }
            }
            QQC2.Switch {
                id: overflowGuardSwitch
                Kirigami.FormData.label: I18n.tr("字体溢出保护", "Overflow guard", "はみ出し防止")
                visible: page.supportsFontScale
                checked: true
            }
            RowLayout {
                Kirigami.FormData.label: I18n.tr("滚动条", "Scrollbar", "スクロールバー"); visible: page.sys4
                QQC2.Slider { id: sbScale; from: 75; to: 300; stepSize: 5; value: 100; implicitWidth: Kirigami.Units.gridUnit * 12 }
                QQC2.Label { text: Math.round(sbScale.value) + "%"; Layout.preferredWidth: Kirigami.Units.gridUnit * 3 }
            }
            RowLayout {
                visible: page.supportsFontScale
                QQC2.Button {
                    text: I18n.tr("应用", "Apply", "適用")
                    icon.name: "dialog-ok-apply"
                    onClicked: if (page.session) page.session.setFontAdjustments(Math.round(fontScale.value), Math.round(letterSpacingSlider.value), Math.round(lineSpacingSlider.value), overflowGuardSwitch.checked, page.sys4 ? Math.round(sbScale.value) : 100)
                }
                QQC2.Button {
                    icon.name: "edit-reset"
                    text: I18n.tr("重置", "Reset", "リセット")
                    onClicked: {
                        fontScale.value = 100
                        letterSpacingSlider.value = 100
                        lineSpacingSlider.value = 100
                        overflowGuardSwitch.checked = true
                        sbScale.value = 100
                        if (page.session) page.session.setFontAdjustments(100, 100, 100, true, 100)
                    }
                }
            }
        }

        Kirigami.FormLayout {
            id: otherActionsSection
            Layout.fillWidth: true
            enabled: !!page.session

            Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: I18n.tr("菜单顺序", "Menu order", "メニュー順序") }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: Kirigami.Units.smallSpacing
                Repeater {
                    model: page.session ? page.session.menuSectionOrder : []
                    RowLayout {
                        required property string modelData
                        required property int index
                        Layout.fillWidth: true
                        QQC2.Label { text: page.menuSectionLabel(modelData); Layout.fillWidth: true }
                        QQC2.Button { text: "↑"; flat: true; enabled: index > 0; onClicked: if (page.session) page.session.moveMenuSection(modelData, -1) }
                        QQC2.Button { text: "↓"; flat: true; enabled: page.session && index < page.session.menuSectionOrder.length - 1; onClicked: if (page.session) page.session.moveMenuSection(modelData, 1) }
                    }
                }
                QQC2.Button { text: I18n.tr("恢复默认顺序", "Reset menu order", "既定の順序に戻す"); icon.name: "edit-reset"; onClicked: if (page.session) page.session.resetMenuSectionOrder() }
            }

            Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: I18n.tr("其他", "Other", "その他") }
            QQC2.Button { text: I18n.tr("快速关闭游戏…", "Quick Close Game…", "ゲームを終了…"); icon.name: "application-exit"; enabled: !!page.session; onClicked: closeGameDialog.open() }
        }
    }

    Kirigami.PromptDialog {
        id: srBatchDialog
        title: I18n.tr("确认批量获取物品", "Confirm batch item grant", "アイテム一括入手の確認")
        subtitle: I18n.tr("此操作会批量修改物品栏，建议先手动保存。确定继续？", "This modifies your inventory in bulk. Continue?", "アイテム所持数が一括変更されます。続行しますか？")
        standardButtons: Kirigami.Dialog.Ok | Kirigami.Dialog.Cancel
        onAccepted: {
            if (!page.session) return
            if (page.pendingSrBatchKind === "consumables")
                page.session.applySrItemBatch(true, false)
            else if (page.pendingSrBatchKind === "equips")
                page.session.applySrItemBatch(false, true)
            page.pendingSrBatchKind = ""
        }
    }
    Kirigami.PromptDialog {
        id: riskDialog
        property int index: -1
        title: I18n.tr("高风险操作", "High-risk action", "高リスク操作")
        subtitle: I18n.tr("此操作可能影响剧情或存档，确定继续？", "This may affect story flags or saves. Continue?", "シナリオやセーブに影響する可能性があります。続行しますか？")
        standardButtons: Kirigami.Dialog.Ok | Kirigami.Dialog.Cancel
        onAccepted: { if (page.session) page.session.applyQuickAction(index) }
    }
    Kirigami.PromptDialog {
        id: restartDialog
        title: I18n.tr("重新开始游戏", "Restart game", "ゲームを再起動")
        subtitle: I18n.tr("未保存的进度将丢失。", "Unsaved progress will be lost.", "未保存の進行状況は失われます。")
        standardButtons: Kirigami.Dialog.Ok | Kirigami.Dialog.Cancel
        onAccepted: { if (page.session && page.session.connected && !page.quickSaveBusy) page.session.restartGame() }
    }
    Kirigami.PromptDialog {
        id: closeGameDialog
        title: I18n.tr("关闭游戏", "Close game", "ゲームを終了")
        subtitle: I18n.tr("要关闭当前游戏吗？未保存的进度将会丢失。", "Close the current game? Any unsaved progress will be lost.", "現在のゲームを終了しますか？未保存のデータは失われます。")
        standardButtons: Kirigami.Dialog.Ok | Kirigami.Dialog.Cancel
        onAccepted: { if (page.session) page.session.closeGame() }
    }
    Kirigami.PromptDialog {
        id: deleteQuickSaveDialog
        title: I18n.tr("确认删除即时存档", "Delete Quick Save", "クイックセーブを削除")
        subtitle: I18n.tr(
            "确定要删除槽位 " + page.pendingDeleteQuickSaveSlot + " 的即时存档吗？此操作无法撤销。",
            "Delete quick save in Slot " + page.pendingDeleteQuickSaveSlot + "? This cannot be undone.",
            "スロット " + page.pendingDeleteQuickSaveSlot + " のクイックセーブを削除しますか？この操作は取り消せません。")
        standardButtons: Kirigami.Dialog.Cancel
        customFooterActions: [
            Kirigami.Action {
                text: I18n.tr("删除", "Delete", "削除")
                icon.name: "user-trash"
                onTriggered: {
                    const slot = page.pendingDeleteQuickSaveSlot
                    deleteQuickSaveDialog.close()
                    if (page.session && slot > 0)
                        page.session.deleteQuickSaveSlot(slot)
                }
            }
        ]
    }
    function menuSectionLabel(id) {
        if (id === "playback") return I18n.tr("速度与跳过", "Speed & skip", "速度とスキップ")
        if (id === "quicksave") return I18n.tr("即时存档", "Quick Save", "クイックセーブ")
        if (id === "restart") return I18n.tr("重新开始游戏", "Restart game", "ゲーム再起動")
        if (id === "mixer") return I18n.tr("独立混音器", "Audio Mixer", "ミキサー")
        if (id === "modifier") return I18n.tr("修改器与画面/字体", "Modifier, Upscaler & Font", "改造・画面・フォント")
        return id
    }
}
