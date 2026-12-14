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
    readonly property bool running: Launcher.running.indexOf(game.path) >= 0
    property var plan: ({})
    property var mods: ({})
    property var boots: []
    readonly property var session: running ? Launcher.session(game.path) : null
    property var ovr: Prefs.gameOverride(game.instanceId || "")
    property var eff: Prefs.effectiveDisplayAudio(game.engine === undefined ? 2 : game.engine, game.instanceId || "")
    property var tcfg: Translation.gameConfig(game.instanceId || "")
    function setOvr(fields) {
        const o = fields === null ? {} : Object.assign({}, ovr, fields)
        Prefs.setGameOverride(game.instanceId, o)
        ovr = Prefs.gameOverride(game.instanceId); eff = Prefs.effectiveDisplayAudio(game.engine, game.instanceId); plan = Launcher.preview(game.engine, game.name)
    }
    function openDialog(name) { if (name === "delete") deleteDialog.open() }
    function refresh() {
        if (!game.path) return
        plan = Launcher.preview(game.engine, game.name)
        mods = Tools.mods(game.path, game.engine)
        boots = game.engine === 2 ? Tools.bootEntries(game.path) : []
        cloneName.text = Tools.suggestInstance(game.engine, game.name)
    }
    Component.onCompleted: refresh()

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
                        Kirigami.Chip { visible: !!game.linked; text: I18n.tr("链接文件夹", "Linked folder", "リンク済み"); checkable: false; closable: false }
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
            QQC2.Button { text: I18n.tr("在存档管理中打开", "Open in Save Manager", "セーブ管理で開く"); icon.name: "document-save"; onClicked: applicationWindow().navigate("saves") }

            Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: "MOD" }
            QQC2.Label {
                Kirigami.FormData.label: I18n.tr("状态", "Status", "状態")
                text: !page.mods.supported ? I18n.tr("此游戏没有可用的汉化/MOD", "No translation or MOD for this game", "このゲーム用の翻訳／MODはありません")
                    : [I18n.tr("汉化", "Translation", "翻訳") + ": " + (page.mods.translation ? (page.mods.translationVersion || "✓") : "—"),
                       page.mods.hasUncensored ? I18n.tr("无修正", "Uncensored", "無修正") + ": " + (page.mods.uncensored ? "✓" : "—") : "",
                       I18n.tr("资源包", "Archive", "アーカイブ") + ": " + (page.mods.archive ? "✓" : "—")].filter(s => s).join("   ")
            }

            Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: I18n.tr("多实例", "Instances", "インスタンス") }
            RowLayout {
                Kirigami.FormData.label: I18n.tr("克隆为", "Clone as", "複製名")
                QQC2.TextField { id: cloneName; Layout.preferredWidth: Kirigami.Units.gridUnit * 14 }
                QQC2.Button {
                    text: Tools.busy ? I18n.tr("复制中…", "Copying…", "コピー中…") : I18n.tr("克隆实例", "Clone instance", "インスタンスを複製")
                    icon.name: "edit-copy"; enabled: !Tools.busy && cloneName.text.length > 0
                    onClicked: Tools.copyInstance(game.engine, game.name, cloneName.text)
                }
            }
            QQC2.Button {
                text: I18n.tr("删除此实例…", "Delete this instance…", "このインスタンスを削除…")
                icon.name: "edit-delete"
                onClicked: deleteDialog.open()
            }

            Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: I18n.tr("运行时控制", "Runtime controls", "ランタイム制御") }
            RowLayout {
                QQC2.Button { text: I18n.tr("打开运行时控制", "Open runtime controls", "ランタイム制御を開く"); icon.name: "configure"; enabled: !!page.session
                    onClicked: applicationWindow().openRuntime(page.session) }
                QQC2.Label { opacity: 0.75; text: page.session ? (page.session.connected ? I18n.tr("已连接", "Connected", "接続済み") : I18n.tr("连接中…", "Connecting…", "接続中…"))
                                                               : I18n.tr("游戏运行后可用（变速、跳过、锁定、修改数值）", "Available while the game runs (speed, skip, locks, values)", "起動中に使用可（速度・スキップ・ロック・数値）") }
            }
            QQC2.Label { Kirigami.FormData.label: I18n.tr("修改器预设", "Modifier preset", "モディファイア"); readonly property var d: ModifierCatalog.find(page.mods.id || page.game.gameId || "")
                text: d.name ? d.name + " · " + I18n.tr("锁定 %1 · 快捷指令 %2", "%1 locks · %2 quick actions", "ロック %1・クイック操作 %2").arg((d.locks || []).length).arg((d.actions || []).length) : I18n.tr("通用（变速 / 跳过）", "Generic (speed / skip)", "汎用（速度・スキップ）") }

            Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: I18n.tr("工具", "Tools", "ツール") }
            Flow {
                Layout.fillWidth: true; Layout.maximumWidth: Kirigami.Units.gridUnit * 28; spacing: Kirigami.Units.smallSpacing
                QQC2.Button { text: I18n.tr("补丁与 MOD…", "Patches & mods…", "パッチと MOD…"); icon.name: "package-x-generic"; onClicked: applicationWindow().openSub("mods", { game: page.game }) }
                QQC2.Button { text: I18n.tr("存档编辑器…", "Save editor…", "セーブエディタ…"); icon.name: "document-edit"; onClicked: applicationWindow().openSub("saveeditor", { game: page.game }) }
                QQC2.Button { text: I18n.tr("手柄映射…", "Controller mapping…", "コントローラー…"); icon.name: "input-gamepad"; onClicked: applicationWindow().openSub("input", { game: page.game }) }
                QQC2.Button { text: I18n.tr("实时翻译…", "Live translation…", "リアルタイム翻訳…"); icon.name: "translate"; onClicked: applicationWindow().openSub("translation", { game: page.game }) }
            }

            Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: I18n.tr("显示与音频（本游戏）", "Display & audio (this game)", "表示とオーディオ（このゲーム）") }
            QQC2.CheckBox { id: useOverride; text: I18n.tr("覆盖全局设置", "Override global settings", "全体設定を上書き"); checked: Object.keys(page.ovr).length > 0
                onToggled: if (!checked) page.setOvr(null) ; else page.setOvr({ Fullscreen: page.eff.fullscreen }) }
            QQC2.CheckBox { Kirigami.FormData.label: I18n.tr("全屏", "Fullscreen", "フルスクリーン"); enabled: useOverride.checked; checked: !!page.eff.fullscreen; onToggled: page.setOvr({ Fullscreen: checked }) }
            QQC2.ComboBox { Kirigami.FormData.label: I18n.tr("目标帧率", "Target FPS", "目標 FPS"); enabled: useOverride.checked; model: [30, 60, 90, 120]
                currentIndex: Math.max(0, model.indexOf(page.eff.targetFps)); onActivated: page.setOvr({ TargetFps: model[currentIndex] }) }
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
            QQC2.ComboBox {
                Kirigami.FormData.label: I18n.tr("游戏字体", "Game font", "ゲームフォント")
                visible: page.game.engine === 1 || page.game.engine === 2
                model: [I18n.tr("引擎默认", "Engine default", "エンジン既定")].concat(Maintenance.fonts)
                currentIndex: Math.max(0, model.indexOf(Prefs.gameFont(page.game.instanceId || "")))
                onActivated: Prefs.setGameFont(page.game.instanceId, currentIndex === 0 ? "" : currentText)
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

    Connections {
        target: Tools
        function onInstanceCopied(engine, name, ok, message) {
            applicationWindow().showMessage(ok ? I18n.tr("已创建实例：", "Instance created: ", "インスタンスを作成：") + name : message)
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
            onTriggered: {
                const err = Tools.deleteInstance(game.engine, game.name, alsoSaves.checked)
                deleteDialog.close()
                if (err) applicationWindow().showMessage(err)
                else applicationWindow().navigate("library")
            }
        } ]
    }
}
