import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.alicehub.app
import "../components"

// Windows RuntimeControlWindow / macOS runtime panel: live controls for one running game over the
// engine's runtime-control mailbox (ALICEHUB_RUNTIME_IPC_DIR). Presets come from ModifierCatalog.
Kirigami.ScrollablePage {
    id: page
    globalToolBarStyle: Kirigami.ApplicationHeaderStyle.ToolBar
    property var session: null
    readonly property var def: session ? session.definition : ({})
    readonly property bool sys4: !!session && session.engine === 2
    readonly property bool sys35: !!session && session.engine === 1
    readonly property bool supportsSpeedSkip: sys4 || sys35
    function syncUiScale() {
        fontScale.value = session ? session.fontScale : 100
        sbScale.value = session ? session.scrollbarScale : 100
    }
    function loc(o, base) { const k = base || ""; return I18n.tr(o[k + "zh"] || o.zh, o[k + "en"] || o.en, o[k + "ja"] || o.ja) }
    title: session ? I18n.tr("运行时控制", "Runtime controls", "ランタイム制御") + " · " + session.title : ""
    Component.onCompleted: {
        syncUiScale()
        if (session) session.active = true
    }
    Component.onDestruction: if (session) session.active = false
    Connections {
        target: page.session
        function onUiScaleChanged() { page.syncUiScale() }
    }

    actions: [
        Kirigami.Action { text: I18n.tr("返回", "Back", "戻る"); icon.name: "go-previous"; displayHint: Kirigami.DisplayHint.KeepVisible; onTriggered: applicationWindow().pageStack.layers.pop() },
        Kirigami.Action { text: I18n.tr("刷新", "Refresh", "更新"); icon.name: "view-refresh"; enabled: !!page.session; onTriggered: page.session.refresh() },
        Kirigami.Action {
            text: page.session && page.session.hidden ? I18n.tr("显示并继续", "Show & resume", "表示して再開") : I18n.tr("隐藏并暂停", "Hide & pause", "隠して一時停止")
            icon.name: page.session && page.session.hidden ? "view-visible" : "view-hidden"
            enabled: !!page.session && page.session.connected
            onTriggered: page.session.setHidden(!page.session.hidden)
        },
        Kirigami.Action { text: I18n.tr("结束游戏", "Stop game", "ゲームを終了"); icon.name: "media-playback-stop"; enabled: !!page.session; onTriggered: Launcher.stop(page.session.gameDir) }
    ]

    ColumnLayout {
        spacing: Kirigami.Units.largeSpacing

        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: !!page.session && !page.session.connected
            type: Kirigami.MessageType.Warning
            text: I18n.tr("正在连接游戏进程……（引擎启动后自动连接；若长时间未连接，说明此引擎版本不支持运行时控制）",
                          "Connecting to the game… (connects once the engine is up; engines without runtime control never connect)",
                          "ゲームに接続中…（エンジン起動後に自動接続。接続しない場合はこのエンジンが未対応です）")
        }
        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: !!page.session && page.session.feedback.length > 0
            type: page.session && page.session.feedbackOk ? Kirigami.MessageType.Positive : Kirigami.MessageType.Error
            text: page.session ? page.session.feedback : ""
        }

        // ---- status + performance
        Kirigami.AbstractCard {
            Layout.fillWidth: true
            contentItem: GridLayout {
                columns: 4; columnSpacing: Kirigami.Units.largeSpacing
                QQC2.Label { text: I18n.tr("状态", "Status", "状態"); opacity: 0.7 }
                QQC2.Label { text: page.session && page.session.connected ? I18n.tr("已连接", "Connected", "接続済み") + (page.session.hidden ? " · " + I18n.tr("已隐藏", "hidden", "非表示") : "") : I18n.tr("未连接", "Not connected", "未接続")
                    color: page.session && page.session.connected ? Kirigami.Theme.positiveTextColor : Kirigami.Theme.neutralTextColor }
                QQC2.Label { text: I18n.tr("修改器游戏", "Modifier game", "モディファイア対象"); opacity: 0.7 }
                QQC2.Label { text: page.def.name ? page.def.name + " (" + page.session.liveGame + ")" : (page.session && page.session.liveGame) || "—" }
                QQC2.Label { text: "PID"; opacity: 0.7 }
                QQC2.Label { text: page.session ? String(page.session.pid) : "—" }
                QQC2.Label { text: I18n.tr("摘要", "Summary", "概要"); opacity: 0.7 }
                QQC2.Label { text: (page.session && page.session.summary) || "—"; Layout.fillWidth: true; elide: Text.ElideRight }
            }
        }
        PerfHud { Layout.fillWidth: true; perf: page.session ? page.session.perf : ({}) ; visible: !!page.session && page.session.perf.fps !== undefined }

        Kirigami.FormLayout {
            Layout.fillWidth: true
            enabled: !!page.session && page.session.connected

            Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: I18n.tr("速度与跳过", "Speed & skip", "速度とスキップ"); visible: page.supportsSpeedSkip }
            RowLayout {
                Kirigami.FormData.label: I18n.tr("游戏速度", "Game speed", "ゲーム速度")
                visible: page.supportsSpeedSkip
                QQC2.Slider { id: speed; from: 50; to: 500; stepSize: 10; value: page.session ? page.session.speed : 100; implicitWidth: Kirigami.Units.gridUnit * 14
                    onMoved: speedTimer.restart() }
                QQC2.Label { text: Math.round(speed.value) + "%"; Layout.preferredWidth: Kirigami.Units.gridUnit * 3 }
                Repeater { model: [100, 200, 300, 500]
                    QQC2.Button { required property int modelData; text: modelData + "%"; flat: true; onClicked: page.session.setSpeed(modelData) } }
                Timer { id: speedTimer; interval: 250; onTriggered: page.session.setSpeed(Math.round(speed.value)) }
            }
            QQC2.Switch { Kirigami.FormData.label: I18n.tr("Ctrl 快进", "Ctrl skip", "Ctrl スキップ"); visible: page.supportsSpeedSkip; checked: !!page.session && page.session.ctrlSkip; onToggled: page.session.setCtrlSkip(checked) }
            QQC2.Button { Kirigami.FormData.label: I18n.tr("过场动画", "Movie", "ムービー"); visible: page.sys4; text: I18n.tr("跳过当前动画", "Skip current movie", "再生中のムービーをスキップ")
                icon.name: "media-skip-forward"; enabled: !!page.session && page.session.movieActive; onClicked: page.session.skipMovie() }

            Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: I18n.tr("锁定", "Locks", "ロック"); visible: (page.def.locks || []).length > 0 }
            ColumnLayout {
              visible: (page.def.locks || []).length > 0
              Repeater {
                model: page.def.locks || []
                QQC2.CheckBox {
                    required property var modelData
                    text: page.loc(modelData)
                    checked: !!page.session && (page.session.locks & modelData.bit) !== 0
                    onToggled: page.session.setLockBit(modelData.bit, checked)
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
                        onClicked: modelData.highRisk ? (riskDialog.index = index, riskDialog.open()) : page.session.applyQuickAction(index)
                    }
                }
            }
            RowLayout {
                Kirigami.FormData.label: I18n.tr("作弊码", "Cheat code", "チートコード")
                visible: page.sys4 && !!page.def.cheatCodes
                QQC2.TextField { id: cheat; placeholderText: "whosyourdaddy"; implicitWidth: Kirigami.Units.gridUnit * 14; onAccepted: page.session.applyCheatCode(text) }
                QQC2.Button { text: I18n.tr("发送", "Send", "送信"); icon.name: "document-send"; enabled: cheat.text.length > 0; onClicked: page.session.applyCheatCode(cheat.text) }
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
                    placeholderText: page.session && page.session.liveState[modelData.key] !== undefined ? String(page.session.liveState[modelData.key]) : ""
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
                    const v = {}
                    for (let i = 0; i < resources.count; ++i) { const f = resources.itemAt(i); if (f.text.length) v[f.key] = f.text }
                    page.session.applyResources(v)
                }
            }

            Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: I18n.tr("角色属性", "Characters", "キャラ属性"); visible: (page.def.charFields || []).length > 0 }
            QQC2.ComboBox {
                id: charBox
                Kirigami.FormData.label: I18n.tr("角色", "Character", "キャラ")
                visible: (page.def.charFields || []).length > 0
                model: page.session ? page.session.characters : []
                textRole: "label"; implicitWidth: Kirigami.Units.gridUnit * 16
            }
            GridLayout {
              columns: 2; visible: (page.def.charFields || []).length > 0
              Repeater {
                model: page.def.charFields || []
                QQC2.Label { required property var modelData; required property int index; text: page.loc(modelData); Layout.row: index; Layout.column: 0 }
              }
              Repeater {
                id: charFields
                model: page.def.charFields || []
                QQC2.TextField {
                    required property var modelData
                    required property int index
                    Layout.row: index; Layout.column: 1
                    readonly property var current: charBox.currentIndex >= 0 && page.session ? (page.session.characters[charBox.currentIndex] || {}).values || {} : {}
                    placeholderText: current[modelData.key] !== undefined ? String(current[modelData.key]) : ""
                    validator: IntValidator {}
                    implicitWidth: Kirigami.Units.gridUnit * 10
                    property string key: modelData.key
                }
              }
            }
            RowLayout {
                visible: (page.def.charFields || []).length > 0
                QQC2.Button { text: I18n.tr("应用到角色", "Apply to character", "キャラに適用"); icon.name: "dialog-ok-apply"
                    onClicked: {
                        const v = {}
                        for (let i = 0; i < charFields.count; ++i) { const f = charFields.itemAt(i); if (f.text.length) v[f.key] = f.text }
                        page.session.applyCharacter(page.session.characters[charBox.currentIndex].index, v)
                    } }
                QQC2.Button { text: I18n.tr("一键强化", "Boost", "一括強化"); icon.name: "go-up"; visible: Object.keys(page.def.charBoost || {}).length > 0
                    onClicked: page.session.boostCharacter(page.session.characters[charBox.currentIndex].index) }
            }

            Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: I18n.tr("界面缩放", "UI scale", "UI スケール"); visible: page.sys4 }
            RowLayout {
                Kirigami.FormData.label: I18n.tr("文字", "Text", "文字"); visible: page.sys4
                QQC2.Slider { id: fontScale; from: 75; to: 160; stepSize: 5; value: 100; implicitWidth: Kirigami.Units.gridUnit * 12 }
                QQC2.Label { text: Math.round(fontScale.value) + "%"; Layout.preferredWidth: Kirigami.Units.gridUnit * 3 }
            }
            RowLayout {
                Kirigami.FormData.label: I18n.tr("滚动条", "Scrollbar", "スクロールバー"); visible: page.sys4
                QQC2.Slider { id: sbScale; from: 75; to: 300; stepSize: 5; value: 100; implicitWidth: Kirigami.Units.gridUnit * 12 }
                QQC2.Label { text: Math.round(sbScale.value) + "%"; Layout.preferredWidth: Kirigami.Units.gridUnit * 3 }
                QQC2.Button { text: I18n.tr("应用", "Apply", "適用"); onClicked: page.session.setUiScale(Math.round(fontScale.value), Math.round(sbScale.value)) }
                QQC2.Button { icon.name: "edit-reset"; text: I18n.tr("重置", "Reset", "リセット"); onClicked: { fontScale.value = 100; sbScale.value = 100; page.session.setUiScale(100, 100) } }
            }

            Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: I18n.tr("其他", "Other", "その他") }
            QQC2.Button { text: I18n.tr("重新开始游戏…", "Restart game…", "ゲームを再起動…"); icon.name: "view-refresh"; onClicked: restartDialog.open() }
        }
    }

    Kirigami.PromptDialog {
        id: riskDialog
        property int index: -1
        title: I18n.tr("高风险操作", "High-risk action", "高リスク操作")
        subtitle: I18n.tr("此操作可能影响剧情或存档，确定继续？", "This may affect story flags or saves. Continue?", "シナリオやセーブに影響する可能性があります。続行しますか？")
        standardButtons: Kirigami.Dialog.Ok | Kirigami.Dialog.Cancel
        onAccepted: page.session.applyQuickAction(index)
    }
    Kirigami.PromptDialog {
        id: restartDialog
        title: I18n.tr("重新开始游戏", "Restart game", "ゲームを再起動")
        subtitle: I18n.tr("未保存的进度将丢失。", "Unsaved progress will be lost.", "未保存の進行状況は失われます。")
        standardButtons: Kirigami.Dialog.Ok | Kirigami.Dialog.Cancel
        onAccepted: page.session.restartGame()
    }
}
