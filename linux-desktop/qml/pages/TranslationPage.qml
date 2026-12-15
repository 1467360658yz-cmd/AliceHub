import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.alicehub.app

// Windows TranslationSettingsWindow + per-game GameTranslationConfig: OpenAI-compatible endpoint,
// API key in the keyring, connection test, subtitle look, cache; with game set, per-game mode/glossary.
Kirigami.ScrollablePage {
    id: page
    globalToolBarStyle: Kirigami.ApplicationHeaderStyle.ToolBar
    property var game: null
    readonly property string gid: game ? game.instanceId : ""
    property var cfg: gid ? Translation.gameConfig(gid) : ({})
    function saveCfg(k, v) { const c = Object.assign({}, cfg); c[k] = v; Translation.setGameConfig(gid, c); cfg = Translation.gameConfig(gid) }
    actions: [
        Kirigami.Action { text: I18n.tr("返回", "Back", "戻る"); icon.name: "go-previous"; displayHint: Kirigami.DisplayHint.KeepVisible; onTriggered: applicationWindow().pageStack.layers.pop() }
    ]
    title: I18n.tr("实时翻译", "Live translation", "リアルタイム翻訳") + (game ? " · " + game.title : "")

    ColumnLayout {
        spacing: Kirigami.Units.largeSpacing
        Kirigami.InlineMessage { Layout.fillWidth: true; visible: true; type: Kirigami.MessageType.Information
            text: I18n.tr("游戏文本经本机套接字发给 AliceHub，再由你配置的 OpenAI 兼容接口翻译；结果以字幕窗口显示或注入游戏（视模式而定）。",
                          "Game text goes to AliceHub over a local socket and is translated by your OpenAI-compatible endpoint; results show as subtitles or are injected into the game, depending on the mode.",
                          "ゲームのテキストはローカルソケット経由で AliceHub に送られ、設定した OpenAI 互換 API で翻訳されます。モードに応じて字幕表示またはゲーム内に反映します。") }

        Kirigami.FormLayout {
            Layout.fillWidth: true
            Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: I18n.tr("本游戏", "This game", "このゲーム"); visible: !!page.game }
            QQC2.ComboBox {
                Kirigami.FormData.label: I18n.tr("模式", "Mode", "モード"); visible: !!page.game
                model: [I18n.tr("关闭", "Off", "オフ"), I18n.tr("字幕窗口", "Subtitle window", "字幕ウィンドウ"), I18n.tr("注入游戏文本", "Inject into game", "ゲーム内に反映")]
                currentIndex: page.cfg.mode || 0; onActivated: page.saveCfg("mode", currentIndex)
            }
            QQC2.ComboBox {
                Kirigami.FormData.label: I18n.tr("源语言", "Source", "原文"); visible: !!page.game
                model: ["auto", "ja", "zh", "en"]; currentIndex: Math.max(0, model.indexOf(page.cfg.source || "auto")); onActivated: page.saveCfg("source", currentText)
            }
            QQC2.TextField { Kirigami.FormData.label: I18n.tr("目标语言（留空=全局）", "Target (blank = global)", "訳語（空欄＝全体設定）"); visible: !!page.game
                text: page.cfg.target || ""; implicitWidth: Kirigami.Units.gridUnit * 12; onEditingFinished: page.saveCfg("target", text) }
            QQC2.TextArea { Kirigami.FormData.label: I18n.tr("术语表", "Glossary", "用語集"); visible: !!page.game
                text: page.cfg.glossary || ""; placeholderText: "ランス=兰斯\nシィル=希露"; implicitWidth: Kirigami.Units.gridUnit * 22; implicitHeight: Kirigami.Units.gridUnit * 4
                onEditingFinished: page.saveCfg("glossary", text) }
            QQC2.TextArea { Kirigami.FormData.label: I18n.tr("额外指示", "Instructions", "追加指示"); visible: !!page.game
                text: page.cfg.instructions || ""; implicitWidth: Kirigami.Units.gridUnit * 22; implicitHeight: Kirigami.Units.gridUnit * 3
                onEditingFinished: page.saveCfg("instructions", text) }

            Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: I18n.tr("服务", "Service", "サービス") }
            QQC2.TextField { Kirigami.FormData.label: I18n.tr("接口地址", "Endpoint", "エンドポイント"); text: Translation.endpoint; implicitWidth: Kirigami.Units.gridUnit * 22
                placeholderText: "https://api.openai.com/v1"; onEditingFinished: Translation.endpoint = text }
            QQC2.Label { visible: Translation.endpointError.length > 0; text: Translation.endpointError; color: Kirigami.Theme.negativeTextColor }
            QQC2.TextField { Kirigami.FormData.label: I18n.tr("模型", "Model", "モデル"); text: Translation.model; implicitWidth: Kirigami.Units.gridUnit * 14; onEditingFinished: Translation.model = text }
            RowLayout {
                Kirigami.FormData.label: "API Key"
                Kirigami.PasswordField { id: key; implicitWidth: Kirigami.Units.gridUnit * 16
                    placeholderText: Translation.hasApiKey ? I18n.tr("已保存在系统钥匙串", "Stored in the keyring", "キーリングに保存済み") : "sk-…" }
                QQC2.Button { text: I18n.tr("保存", "Save", "保存"); enabled: key.text.length > 0; onClicked: { Translation.setApiKey(key.text); key.text = "" } }
                QQC2.Button { text: I18n.tr("清除", "Clear", "削除"); visible: Translation.hasApiKey; onClicked: Translation.setApiKey("") }
            }
            QQC2.TextField { Kirigami.FormData.label: I18n.tr("默认目标语言", "Default target", "既定の訳語"); text: Translation.target; implicitWidth: Kirigami.Units.gridUnit * 12; onEditingFinished: Translation.target = text }
            QQC2.SpinBox { Kirigami.FormData.label: I18n.tr("超时（秒）", "Timeout (s)", "タイムアウト（秒）"); from: 5; to: 60; value: Translation.timeoutSeconds; onValueModified: Translation.timeoutSeconds = value }
            QQC2.SpinBox { Kirigami.FormData.label: I18n.tr("上下文轮数", "Context turns", "文脈ターン数"); from: 0; to: 10; value: Translation.contextTurns; onValueModified: Translation.contextTurns = value }
            RowLayout {
                QQC2.Button { text: I18n.tr("测试连接", "Test connection", "接続テスト"); icon.name: "network-connect"; enabled: !Translation.testing; onClicked: Translation.test() }
                QQC2.BusyIndicator { running: Translation.testing; visible: running; implicitHeight: Kirigami.Units.gridUnit * 1.5 }
                QQC2.Label { text: Translation.testResult; Layout.maximumWidth: Kirigami.Units.gridUnit * 18; wrapMode: Text.Wrap }
            }

            Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: I18n.tr("字幕窗口", "Subtitle window", "字幕ウィンドウ") }
            QQC2.CheckBox { Kirigami.FormData.label: I18n.tr("显示原文", "Show original", "原文を表示"); checked: Translation.showOriginal; onToggled: Translation.showOriginal = checked }
            QQC2.CheckBox { Kirigami.FormData.label: I18n.tr("锁定位置（点击穿透）", "Lock position (click-through)", "位置を固定（クリック透過）"); checked: Translation.locked; onToggled: Translation.locked = checked }
            RowLayout { Kirigami.FormData.label: I18n.tr("不透明度", "Opacity", "不透明度")
                QQC2.Slider { from: 20; to: 100; stepSize: 5; value: Translation.opacity; onMoved: Translation.opacity = value }
                QQC2.Label { text: Translation.opacity + "%" } }
            QQC2.SpinBox { Kirigami.FormData.label: I18n.tr("字号", "Font size", "文字サイズ"); from: 10; to: 40; value: Translation.fontSize; onValueModified: Translation.fontSize = value }

            Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: I18n.tr("缓存", "Cache", "キャッシュ") }
            RowLayout { Kirigami.FormData.label: I18n.tr("翻译缓存", "Translation cache", "翻訳キャッシュ")
                QQC2.Label { id: cacheLabel; text: (Translation.cacheBytes() / 1024).toFixed(1) + " KiB" }
                QQC2.Button { text: I18n.tr("清除", "Clear", "削除"); icon.name: "edit-clear"
                    onClicked: { Translation.clearCache(); cacheLabel.text = (Translation.cacheBytes() / 1024).toFixed(1) + " KiB" } } }
        }
    }
}
