import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.alicehub.app
import "../components"

// Windows GameHubPage: header, play / stop / folders, per-game settings, MOD status, instances.
Kirigami.ScrollablePage {
    id: page
    property var game: ({})
    title: game.title || ""
    readonly property bool running: !!game.path && Launcher.running.indexOf(game.path) >= 0
    readonly property bool gameBusy: running || Launcher.syncing.indexOf("*") >= 0 || (!!game.path && (Launcher.syncing.indexOf(game.path) >= 0 || Launcher.locked.indexOf(game.path) >= 0))
    property var plan: ({})
    property var mods: ({})
    property var boots: []
    readonly property var session: running ? Launcher.session(game.path) : null
    property var ovr: Prefs.gameOverride(game.instanceId || "")
    property var eff: Prefs.effectiveDisplayAudio(game.engine === undefined ? 2 : game.engine, game.instanceId || "")
    property var tcfg: Translation.gameConfig(game.instanceId || "")
    property var upCfg: game.path ? Tools.upscalerConfig(game.path) : Tools.upscalerDefaults(0)
    property var pendingUpscalerPatch: null
    property bool upExpanded: false
    property var uiSc: game.instanceId ? Tools.uiScale(game.instanceId) : ({ fontScale: 100, scrollbarScale: 100 })
    property var pendingUiScale: null
    readonly property var fpsValues: [0, 30, 60, 90, 120, 144]
    function setOvr(fields) {
        const o = fields === null ? {} : Object.assign({}, ovr, fields)
        Prefs.setGameOverride(game.instanceId, o)
        ovr = Prefs.gameOverride(game.instanceId); eff = Prefs.effectiveDisplayAudio(game.engine, game.instanceId); plan = Launcher.preview(game.engine, game.name)
    }
    function syncUpscalerControls() {
        upModeBox.currentIndex = upCfg.mode !== undefined ? upCfg.mode : 0
        if (!upStrength.pressed) upStrength.value = upCfg.strength !== undefined ? upCfg.strength : 0
        if (!upDeblur.pressed) upDeblur.value = upCfg.deblur !== undefined ? upCfg.deblur : 0
        if (!upEdge.pressed) upEdge.value = upCfg.edgeThreshold !== undefined ? upCfg.edgeThreshold : 0
        if (!upSoftness.pressed) upSoftness.value = upCfg.softness !== undefined ? upCfg.softness : 0
        upAntiRingBox.checked = !!upCfg.antiRing
        if (!upVibrance.pressed) upVibrance.value = upCfg.vibrance !== undefined ? upCfg.vibrance : 0
        if (!upGamma.pressed) upGamma.value = upCfg.gamma !== undefined ? upCfg.gamma : 100
        if (!upMinScale.pressed) upMinScale.value = upCfg.minScale !== undefined ? upCfg.minScale : 100
    }
    function flushUpscalerSave() {
        upSaveTimer.stop()
        if (!game.path || !pendingUpscalerPatch) return
        const next = Object.assign({}, upCfg, pendingUpscalerPatch)
        pendingUpscalerPatch = null
        Tools.setUpscalerConfig(game.path, next)
        upCfg = Tools.upscalerConfig(game.path)
        syncUpscalerControls()
        plan = Launcher.preview(game.engine, game.name)
        if ((game.engine === 2 || game.engine === 1) && page.session) {
            page.session.setUpscaler(upCfg)
        }
    }
    function saveUpscaler(patch, immediate) {
        if (!game.path) return
        pendingUpscalerPatch = Object.assign({}, pendingUpscalerPatch || {}, patch)
        upCfg = Object.assign({}, upCfg, patch)
        if (immediate) {
            flushUpscalerSave()
        } else {
            upSaveTimer.restart()
        }
    }
    function setUpscalerMode(modeIdx) {
        if (!game.path) return
        upSaveTimer.stop()
        pendingUpscalerPatch = null
        const next = Tools.upscalerDefaults(modeIdx)
        Tools.setUpscalerConfig(game.path, next)
        upCfg = Tools.upscalerConfig(game.path)
        upExpanded = modeIdx !== 0
        syncUpscalerControls()
        plan = Launcher.preview(game.engine, game.name)
        if ((game.engine === 2 || game.engine === 1) && page.session) {
            page.session.setUpscaler(upCfg)
        }
    }
    function flushUiScaleSave() {
        uiScaleSaveTimer.stop()
        if (!game.instanceId || !pendingUiScale) return
        const target = pendingUiScale
        pendingUiScale = null
        const effectiveSb = game.engine === 2 ? target.sb : 100
        Tools.setUiScale(game.instanceId, target.font, effectiveSb, game.engine)
        uiSc = Tools.uiScale(game.instanceId)
        if (!preFontScale.pressed) preFontScale.value = uiSc.fontScale
        if (!preSbScale.pressed) preSbScale.value = uiSc.scrollbarScale
        plan = Launcher.preview(game.engine, game.name)
    }
    function saveUiScale(fontPct, sbPct, immediate) {
        if (!game.instanceId) return
        const effectiveSb = game.engine === 2 ? sbPct : 100
        pendingUiScale = { font: fontPct, sb: effectiveSb }
        uiSc = { fontScale: fontPct, scrollbarScale: effectiveSb }
        if (immediate) {
            flushUiScaleSave()
        } else {
            uiScaleSaveTimer.restart()
        }
    }
    function openOfficialStores() {
        officialStoreDialog.openFor(
            game.title || game.name || "",
            game.gameId || game.name || "",
            game.path || "",
            game.engine === undefined ? -1 : game.engine
        )
    }
    function openDialog(name) {
        if (name === "delete") deleteDialog.open()
        else if (name === "officialstores") page.openOfficialStores()
    }
    function refresh() {
        if (!game.path) return
        plan = Launcher.preview(game.engine, game.name)
        mods = Tools.mods(game.path, game.engine)
        boots = game.engine === 2 ? Tools.bootEntries(game.path) : []
        upCfg = Tools.upscalerConfig(game.path)
        upExpanded = upCfg.mode !== 0
        syncUpscalerControls()
        uiSc = game.instanceId ? Tools.uiScale(game.instanceId) : ({ fontScale: 100, scrollbarScale: 100 })
        preFontScale.value = uiSc.fontScale
        preSbScale.value = uiSc.scrollbarScale
        cloneName.text = Tools.suggestInstance(game.engine, game.name)
    }
    Component.onCompleted: refresh()
    Component.onDestruction: {
        flushUpscalerSave()
        flushUiScaleSave()
    }

    actions: [
        Kirigami.Action {
            text: page.running ? I18n.tr("运行中", "Running", "実行中") : I18n.tr("启动游戏", "Play", "起動")
            icon.name: "media-playback-start"
            enabled: !page.running && !page.plan.error
            onTriggered: {
                const err = Launcher.launch(game.engine, game.name)
                if (err) applicationWindow().showMessage(err)
            }
        },
        Kirigami.Action { text: I18n.tr("结束运行", "Stop", "終了"); icon.name: "media-playback-stop"; enabled: page.running; onTriggered: Launcher.stop(game.path) },
        Kirigami.Action { text: I18n.tr("打开安装目录", "Open game folder", "フォルダを開く"); icon.name: "folder-open"; onTriggered: Launcher.openFolder(game.path) },
        Kirigami.Action { text: I18n.tr("打开存档目录", "Open save folder", "セーブフォルダを開く"); icon.name: "folder-documents"; onTriggered: Launcher.openFolder(page.plan.saveDir || game.savePath) }
    ]

    ColumnLayout {
        spacing: Kirigami.Units.largeSpacing

        Kirigami.AbstractCard {
            Layout.fillWidth: true
            contentItem: RowLayout {
                spacing: Kirigami.Units.largeSpacing
                CoverImage {
                    source: game.cover || ""; title: game.title || ""; engine: game.engine === undefined ? 2 : game.engine
                    Layout.preferredWidth: Kirigami.Units.gridUnit * 12; Layout.preferredHeight: Kirigami.Units.gridUnit * 9.4
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    Kirigami.Heading { text: game.title || ""; level: 2; wrapMode: Text.Wrap; Layout.fillWidth: true }
                    Flow {
                        Layout.fillWidth: true; spacing: Kirigami.Units.smallSpacing
                        EngineBadge { engine: game.engine === undefined ? 2 : game.engine }
                        Badge { visible: !!game.linked; text: I18n.tr("链接文件夹", "Linked folder", "リンク済み") }
                    }
                    QQC2.Label { text: game.path || ""; opacity: 0.7; elide: Text.ElideMiddle; Layout.fillWidth: true }
                }
            }
        }

        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: !!page.plan.error
            type: Kirigami.MessageType.Error
            text: page.plan.error || ""
        }

        Kirigami.FormLayout {
            Layout.fillWidth: true
            Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: I18n.tr("启动", "Launch", "起動") }
            QQC2.Label { Kirigami.FormData.label: I18n.tr("启动目标", "Launch target", "起動対象"); text: page.plan.target || "—"; elide: Text.ElideMiddle; Layout.maximumWidth: Kirigami.Units.gridUnit * 26 }
            QQC2.Label { Kirigami.FormData.label: I18n.tr("存档目录", "Save folder", "セーブフォルダー"); text: page.plan.saveDir || game.savePath || ""; elide: Text.ElideMiddle; Layout.maximumWidth: Kirigami.Units.gridUnit * 26 }
            QQC2.ComboBox {
                Kirigami.FormData.label: I18n.tr("启动入口", "Boot entry", "起動エントリー")
                visible: page.boots.length > 1
                model: page.boots
                currentIndex: Math.max(0, page.boots.indexOf(Tools.bootEntry(game.path || "")))
                onActivated: { Tools.setBootEntry(game.path, currentText); page.refresh() }
            }
            QQC2.ComboBox {
                Kirigami.FormData.label: I18n.tr("文本编码", "Text encoding", "文字コード")
                visible: game.engine === 1 || game.engine === 2
                model: ["Auto", "Shift-JIS", "GBK", "UTF-8"]
                currentIndex: game.path ? Tools.encoding(game.path) : 0
                onActivated: { Tools.setEncoding(game.path, currentIndex); page.refresh() }
            }
        }

        // 第 1 栏：支持正版，独立卡片
        Kirigami.AbstractCard {
            Layout.fillWidth: true
            contentItem: QQC2.Button {
                text: I18n.tr("支持正版…", "Support Official…", "正規品を応援…")
                icon.name: "internet-services"
                Layout.fillWidth: true
                onClicked: page.openOfficialStores()
            }
        }

        // 第 2 栏：会改动本地文件的安装、MOD、存档与字体管理
        Kirigami.AbstractCard {
            Layout.fillWidth: true
            contentItem: Kirigami.FormLayout {
                Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: "MOD" }
                QQC2.Label {
                    Kirigami.FormData.label: I18n.tr("状态", "Status", "状態")
                    text: !page.mods.supported ? "—"
                        : [(page.mods.kind === 1 ? I18n.tr("汉化", "Translation", "翻訳") : "MOD") + ": "
                               + (page.mods.stateOk === false
                                   ? I18n.tr("还原记录异常", "Restore record unreadable", "復元記録エラー")
                                   : (page.mods.kind === 1
                                       ? (page.mods.translation ? (page.mods.translationVersion || "✓") : "—")
                                       : (page.mods.archive ? (page.mods.archiveVersion || "✓") : "—"))),
                           page.mods.hasUncensored
                               ? I18n.tr("无修正", "Uncensored", "無修正") + ": " + (page.mods.uncensored ? "✓" : "—")
                               : ""].filter(s => s).join("   ")
                }
                QQC2.Button { text: I18n.tr("补丁与 MOD…", "Patches & mods…", "パッチと MOD…"); icon.name: "package-x-generic"; onClicked: applicationWindow().openSub("mods", { game: page.game }) }
                QQC2.Button { text: I18n.tr("在存档管理中打开", "Open in Save Manager", "セーブ管理で開く"); icon.name: "document-save"; onClicked: applicationWindow().navigate("saves") }
                QQC2.ComboBox {
                    Kirigami.FormData.label: I18n.tr("游戏字体", "Game font", "ゲームフォント")
                    visible: page.game.engine === 1 || page.game.engine === 2
                    model: [I18n.tr("引擎默认", "Engine default", "エンジン既定")].concat(Maintenance.fonts)
                    currentIndex: Math.max(0, model.indexOf(Prefs.gameFont(page.game.instanceId || "")))
                    onActivated: Prefs.setGameFont(page.game.instanceId, currentIndex === 0 ? "" : currentText)
                }
                Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: I18n.tr("多实例", "Instances", "インスタンス") }
                RowLayout {
                    Kirigami.FormData.label: I18n.tr("克隆为", "Clone as", "複製名")
                    QQC2.TextField { id: cloneName; Layout.preferredWidth: Kirigami.Units.gridUnit * 14 }
                    QQC2.Button {
                        text: Tools.busy ? I18n.tr("复制中…", "Copying…", "コピー中…") : I18n.tr("克隆实例", "Clone instance", "インスタンスを複製")
                        icon.name: "edit-copy"; enabled: !Tools.busy && !page.gameBusy && cloneName.text.length > 0
                        onClicked: Tools.copyInstance(game.engine, game.name, cloneName.text)
                    }
                }
                QQC2.Button {
                    text: I18n.tr("删除此实例…", "Delete this instance…", "このインスタンスを削除…")
                    icon.name: "edit-delete"
                    enabled: !page.gameBusy
                    onClicked: deleteDialog.open()
                }
            }
        }

        // 第 3 栏：游戏工具（运行时控制、修改器、显示、超分、翻译）
        Kirigami.AbstractCard {
            Layout.fillWidth: true
            contentItem: Kirigami.FormLayout {
                Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: I18n.tr("运行时控制", "Runtime controls", "ランタイム制御") }
                RowLayout {
                    Layout.fillWidth: true
                    QQC2.Button { text: I18n.tr("打开运行时控制", "Open runtime controls", "ランタイム制御を開く"); icon.name: "configure"; enabled: !!page.session
                        onClicked: applicationWindow().openRuntime(page.session) }
                    QQC2.Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        opacity: 0.75
                        text: page.session ? (page.session.connected ? I18n.tr("已连接", "Connected", "接続済み") : I18n.tr("连接中…", "Connecting…", "接続中…"))
                                           : I18n.tr("游戏运行后可用（变速、跳过、锁定、修改数值）", "Available while the game runs (speed, skip, locks, values)", "起動中に使用可（速度・スキップ・ロック・数値）")
                    }
                }
                QQC2.Label { Kirigami.FormData.label: I18n.tr("修改器预设", "Modifier preset", "モディファイア"); readonly property var d: ModifierCatalog.find(page.mods.id || page.game.gameId || "")
                    text: d.name ? d.name + " · " + I18n.tr("锁定 %1 · 快捷指令 %2", "%1 locks · %2 quick actions", "ロック %1・クイック操作 %2").arg((d.locks || []).length).arg((d.actions || []).length) : I18n.tr("通用（变速 / 跳过）", "Generic (speed / skip)", "汎用（速度・スキップ）") }
                Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: I18n.tr("工具", "Tools", "ツール") }
                Flow {
                    Layout.fillWidth: true; Layout.maximumWidth: Kirigami.Units.gridUnit * 28; spacing: Kirigami.Units.smallSpacing
                    QQC2.Button { text: I18n.tr("存档编辑器…", "Save editor…", "セーブエディタ…"); icon.name: "document-edit"; onClicked: applicationWindow().openSub("saveeditor", { game: page.game }) }
                    QQC2.Button { text: I18n.tr("手柄映射…", "Controller mapping…", "コントローラー…"); icon.name: "input-gamepad"; onClicked: applicationWindow().openSub("input", { game: page.game }) }
                    QQC2.Button { text: I18n.tr("实时翻译…", "Live translation…", "リアルタイム翻訳…"); icon.name: "translate"; onClicked: applicationWindow().openSub("translation", { game: page.game }) }
                }
                Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: I18n.tr("显示与音频（本游戏）", "Display & audio (this game)", "表示とオーディオ（このゲーム）") }
                QQC2.CheckBox { id: useOverride; text: I18n.tr("覆盖全局设置", "Override global settings", "全体設定を上書き"); checked: Object.keys(page.ovr).length > 0
                    onToggled: if (!checked) page.setOvr(null) ; else page.setOvr({ Fullscreen: page.eff.fullscreen }) }
                QQC2.CheckBox { Kirigami.FormData.label: I18n.tr("全屏", "Fullscreen", "フルスクリーン"); enabled: useOverride.checked; checked: !!page.eff.fullscreen; onToggled: page.setOvr({ Fullscreen: checked }) }
                QQC2.ComboBox { Kirigami.FormData.label: I18n.tr("目标帧率", "Target FPS", "目標 FPS"); enabled: useOverride.checked
                    model: [I18n.tr("自动", "Auto", "自動"), "30", "60", "90", "120", "144"]
                    currentIndex: Math.max(0, page.fpsValues.indexOf(page.eff.targetFps)); onActivated: page.setOvr({ TargetFps: page.fpsValues[currentIndex] }) }
                QQC2.ComboBox { Kirigami.FormData.label: I18n.tr("垂直同步", "VSync", "垂直同期"); enabled: useOverride.checked; model: ["auto", "on", "off"]
                    currentIndex: Math.max(0, model.indexOf(page.eff.vsync)); onActivated: page.setOvr({ VsyncMode: currentText }) }
                QQC2.ComboBox { Kirigami.FormData.label: I18n.tr("2D 渲染器", "2D renderer", "2D レンダラー"); enabled: useOverride.checked; visible: page.game.engine !== 2; model: ["auto", "opengl", "opengles2", "software"]
                    currentIndex: Math.max(0, model.indexOf(page.eff.renderer2D)); onActivated: page.setOvr({ Renderer2D: currentText }) }
                QQC2.ComboBox { Kirigami.FormData.label: I18n.tr("音频驱动", "Audio driver", "オーディオドライバー"); enabled: useOverride.checked; model: ["auto", "pipewire", "pulseaudio", "alsa", "jack", "dummy"]
                    currentIndex: Math.max(0, model.indexOf(page.eff.audioDriver)); onActivated: page.setOvr({ AudioDriver: currentText }) }
                QQC2.CheckBox { text: I18n.tr("无可用音频设备时静音运行", "Silent (dummy) audio fallback", "出力デバイスがない場合は無音"); enabled: useOverride.checked; checked: !!page.eff.dummyFallback; onToggled: page.setOvr({ AutoFallbackToDummyAudio: checked }) }
                QQC2.ComboBox { Kirigami.FormData.label: "MIDI"; enabled: useOverride.checked && page.game.engine === 1; visible: page.game.engine === 1; model: ["auto", "soundfont", "disabled"]
                    currentIndex: Math.max(0, model.indexOf(page.eff.midiMode)); onActivated: page.setOvr({ MidiMode: currentText }) }
                QQC2.TextField { Kirigami.FormData.label: "SoundFont"; visible: page.game.engine === 1; enabled: useOverride.checked; implicitWidth: Kirigami.Units.gridUnit * 16
                    text: page.eff.soundFont || ""; placeholderText: I18n.tr("使用全局设置", "Use global setting", "全体設定を使用"); onEditingFinished: page.setOvr({ CustomSoundFontPath: text }) }
                Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: I18n.tr("画面超分", "Image upscaling", "画面アップスケーリング") }
                RowLayout {
                    Kirigami.FormData.label: I18n.tr("超分模式", "Upscaling mode", "アップスケール方式")
                    QQC2.ComboBox {
                        id: upModeBox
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
                        currentIndex: page.upCfg.mode !== undefined ? page.upCfg.mode : 0
                        onActivated: page.setUpscalerMode(currentIndex)
                    }
                    QQC2.Button {
                        visible: page.upCfg.mode !== 0
                        flat: true
                        icon.name: page.upExpanded ? "go-down" : "go-next"
                        text: I18n.tr("微调参数", "Fine-tuning", "詳細調整")
                        onClicked: page.upExpanded = !page.upExpanded
                    }
                    QQC2.Button {
                        visible: page.upCfg.mode !== 0
                        icon.name: "edit-reset"
                        text: I18n.tr("重置", "Reset", "リセット")
                        onClicked: page.setUpscalerMode(page.upCfg.mode)
                    }
                }
                QQC2.Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    opacity: 0.7
                    text: (page.game.engine === 2 || page.game.engine === 1)
                        ? (page.session
                            ? I18n.tr("%1 正在运行：修改超分模式与参数将实时热生效，无需重启游戏。",
                                      "%1 is running: upscaling changes apply live immediately without restarting.",
                                      "%1 実行中：アップスケーリングの変更は再起動なしで即時反映されます。")
                                .arg(page.game.engine === 2 ? "System 4" : "System 3.5")
                            : I18n.tr("%1 支持运行中实时热切换画面超分（无需重启）。",
                                      "%1 supports live upscaling hot-reload while running (no restart needed).",
                                      "%1 はゲーム実行中でも再起動なしで画面アップスケーリングを切り替えられます。")
                                .arg(page.game.engine === 2 ? "System 4" : "System 3.5"))
                        : I18n.tr("更改将在下次启动游戏时生效。",
                                  "Changes take effect on next game launch.",
                                  "変更は次回起動時に適用されます。")
                }
                RowLayout {
                    Kirigami.FormData.label: I18n.tr("锐化强度", "Strength", "強度")
                    visible: page.upCfg.mode !== 0 && page.upExpanded && !!page.upCfg.supportsStrength
                    QQC2.Slider { id: upStrength; from: 0; to: 200; stepSize: 5; value: 0; implicitWidth: Kirigami.Units.gridUnit * 12
                        onMoved: page.saveUpscaler({ strength: Math.round(value) }) }
                    QQC2.Label { text: Math.round(upStrength.value) + "%"; Layout.preferredWidth: Kirigami.Units.gridUnit * 3.5 }
                }
                RowLayout {
                    Kirigami.FormData.label: I18n.tr("去模糊", "Deblur", "デブラー")
                    visible: page.upCfg.mode !== 0 && page.upExpanded && !!page.upCfg.supportsDeblur
                    QQC2.Slider { id: upDeblur; from: 0; to: 100; stepSize: 5; value: 0; implicitWidth: Kirigami.Units.gridUnit * 12
                        onMoved: page.saveUpscaler({ deblur: Math.round(value) }) }
                    QQC2.Label { text: Math.round(upDeblur.value) + "%"; Layout.preferredWidth: Kirigami.Units.gridUnit * 3.5 }
                }
                RowLayout {
                    Kirigami.FormData.label: I18n.tr("边缘阈值", "Edge threshold", "エッジしきい値")
                    visible: page.upCfg.mode !== 0 && page.upExpanded && !!page.upCfg.supportsEdgeThreshold
                    QQC2.Slider { id: upEdge; from: 0; to: 100; stepSize: 5; value: 0; implicitWidth: Kirigami.Units.gridUnit * 12
                        onMoved: page.saveUpscaler({ edgeThreshold: Math.round(value) }) }
                    QQC2.Label { text: Math.round(upEdge.value) + "%"; Layout.preferredWidth: Kirigami.Units.gridUnit * 3.5 }
                }
                RowLayout {
                    Kirigami.FormData.label: I18n.tr("柔和度", "Softness", "ソフトネス")
                    visible: page.upCfg.mode !== 0 && page.upExpanded && !!page.upCfg.supportsSoftness
                    QQC2.Slider { id: upSoftness; from: 0; to: 100; stepSize: 5; value: 0; implicitWidth: Kirigami.Units.gridUnit * 12
                        onMoved: page.saveUpscaler({ softness: Math.round(value) }) }
                    QQC2.Label { text: Math.round(upSoftness.value) + "%"; Layout.preferredWidth: Kirigami.Units.gridUnit * 3.5 }
                }
                QQC2.CheckBox {
                    id: upAntiRingBox
                    Kirigami.FormData.label: I18n.tr("抗振铃", "Anti-ringing", "リンギング抑制")
                    visible: page.upCfg.mode !== 0 && page.upExpanded && !!page.upCfg.supportsAntiRing
                    text: I18n.tr("减少高反差边缘过冲", "Reduce halo artifacts on sharp edges", "高コントラスト境界のリンギングを抑える")
                    checked: !!page.upCfg.antiRing
                    onToggled: page.saveUpscaler({ antiRing: checked }, true)
                }
                RowLayout {
                    Kirigami.FormData.label: I18n.tr("鲜艳度", "Vibrance", "彩度補正")
                    visible: page.upCfg.mode !== 0 && page.upExpanded
                    QQC2.Slider { id: upVibrance; from: -50; to: 50; stepSize: 5; value: 0; implicitWidth: Kirigami.Units.gridUnit * 12
                        onMoved: page.saveUpscaler({ vibrance: Math.round(value) }) }
                    QQC2.Label { text: (Math.round(upVibrance.value) > 0 ? "+" : "") + Math.round(upVibrance.value) + "%"; Layout.preferredWidth: Kirigami.Units.gridUnit * 3.5 }
                }
                RowLayout {
                    Kirigami.FormData.label: I18n.tr("伽马", "Gamma", "ガンマ")
                    visible: page.upCfg.mode !== 0 && page.upExpanded
                    QQC2.Slider { id: upGamma; from: 70; to: 130; stepSize: 5; value: 100; implicitWidth: Kirigami.Units.gridUnit * 12
                        onMoved: page.saveUpscaler({ gamma: Math.round(value) }) }
                    QQC2.Label { text: (Math.round(upGamma.value) / 100).toFixed(2); Layout.preferredWidth: Kirigami.Units.gridUnit * 3.5 }
                }
                RowLayout {
                    Kirigami.FormData.label: I18n.tr("最小缩放", "Min scale", "最小倍率")
                    visible: page.upCfg.mode !== 0 && page.upExpanded
                    QQC2.Slider { id: upMinScale; from: 100; to: 200; stepSize: 10; value: 100; implicitWidth: Kirigami.Units.gridUnit * 12
                        onMoved: page.saveUpscaler({ minScale: Math.round(value) }) }
                    QQC2.Label { text: (Math.round(upMinScale.value) / 100).toFixed(1) + "×"; Layout.preferredWidth: Kirigami.Units.gridUnit * 3.5 }
                }
                Kirigami.Separator {
                    Kirigami.FormData.isSection: true
                    Kirigami.FormData.label: page.game.engine === 2
                        ? I18n.tr("界面缩放（System 4）", "UI scale (System 4)", "UI スケール（System 4）")
                        : I18n.tr("文字缩放（System 3.5）", "Font scale (System 3.5)", "文字スケール（System 3.5）")
                    visible: page.game.engine === 1 || page.game.engine === 2
                }
                RowLayout {
                    Kirigami.FormData.label: I18n.tr("文字缩放", "Font scale", "文字スケール")
                    visible: page.game.engine === 1 || page.game.engine === 2
                    QQC2.Slider { id: preFontScale; from: 75; to: 160; stepSize: 5; value: 100; implicitWidth: Kirigami.Units.gridUnit * 12
                        onMoved: page.saveUiScale(Math.round(value), page.game.engine === 2 ? Math.round(preSbScale.value) : 100) }
                    QQC2.Label { text: Math.round(preFontScale.value) + "%"; Layout.preferredWidth: Kirigami.Units.gridUnit * 3.5 }
                    QQC2.Button {
                        visible: page.game.engine === 1
                        icon.name: "edit-reset"
                        text: I18n.tr("重置", "Reset", "リセット")
                        enabled: page.uiSc.fontScale !== 100
                        onClicked: page.saveUiScale(100, 100, true)
                    }
                }
                RowLayout {
                    Kirigami.FormData.label: I18n.tr("滚动条缩放", "Scrollbar scale", "スクロールバー")
                    visible: page.game.engine === 2
                    QQC2.Slider { id: preSbScale; from: 75; to: 300; stepSize: 5; value: 100; implicitWidth: Kirigami.Units.gridUnit * 12
                        onMoved: page.saveUiScale(Math.round(preFontScale.value), Math.round(value)) }
                    QQC2.Label { text: Math.round(preSbScale.value) + "%"; Layout.preferredWidth: Kirigami.Units.gridUnit * 3.5 }
                    QQC2.Button { icon.name: "edit-reset"; text: I18n.tr("重置", "Reset", "リセット")
                        enabled: page.uiSc.fontScale !== 100 || page.uiSc.scrollbarScale !== 100
                        onClicked: page.saveUiScale(100, 100, true) }
                }
                Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: I18n.tr("翻译与同步", "Translation & sync", "翻訳と同期") }
                QQC2.ComboBox {
                    Kirigami.FormData.label: I18n.tr("实时翻译", "Live translation", "リアルタイム翻訳")
                    model: [I18n.tr("关闭", "Off", "オフ"), I18n.tr("字幕窗口", "Subtitle window", "字幕ウィンドウ"), I18n.tr("注入游戏文本", "Inject into game", "ゲーム内に反映")]
                    currentIndex: page.tcfg.mode || 0
                    onActivated: { const c = Object.assign({}, page.tcfg); c.mode = currentIndex; Translation.setGameConfig(page.game.instanceId, c); page.tcfg = Translation.gameConfig(page.game.instanceId) }
                }
                QQC2.CheckBox {
                    Kirigami.FormData.label: "WebDAV"
                    text: I18n.tr("同步此游戏的存档", "Sync this game's saves", "このゲームのセーブを同期")
                    enabled: !!WebDav.config.enabled
                    checked: WebDav.gameSelected(page.game.engine, page.game.name)
                    onToggled: { const e = WebDav.setGameSelected(page.game.engine, page.game.name, checked); if (e) applicationWindow().showMessage(e) }
                }
            }
        }
    }

    Timer {
        id: upSaveTimer
        interval: 150
        onTriggered: page.flushUpscalerSave()
    }
    Timer {
        id: uiScaleSaveTimer
        interval: 150
        onTriggered: page.flushUiScaleSave()
    }

    Connections {
        target: page.session
        function onUpscalerChanged() {
            if (!page.game.path) return
            page.upCfg = Tools.upscalerConfig(page.game.path)
            page.syncUpscalerControls()
            page.plan = Launcher.preview(page.game.engine, page.game.name)
        }
    }

    Connections {
        target: Tools
        function onInstanceCopied(engine, name, ok, message) {
            applicationWindow().showMessage(ok ? I18n.tr("已创建实例：", "Instance created: ", "インスタンスを作成：") + name : message)
        }
    }

    Connections {
        target: Mods
        function onFinished(ok) {
            if (ok) page.refresh()
        }
    }

    Kirigami.PromptDialog {
        id: deleteDialog
        title: I18n.tr("删除实例", "Delete instance", "インスタンスを削除")
        subtitle: game.path || ""
        standardButtons: Kirigami.Dialog.Cancel
        QQC2.CheckBox { id: alsoSaves; text: I18n.tr("同时删除存档", "Also delete saves", "セーブも削除") }
        customFooterActions: [ Kirigami.Action {
            text: I18n.tr("删除", "Delete", "削除"); icon.name: "edit-delete"
            enabled: !page.gameBusy
            onTriggered: {
                const err = Tools.deleteInstance(game.engine, game.name, alsoSaves.checked)
                deleteDialog.close()
                if (err) applicationWindow().showMessage(err)
                else applicationWindow().navigate("library")
            }
        } ]
    }

    OfficialStoreDialog {
        id: officialStoreDialog
    }
}
