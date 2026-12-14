import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.alicehub.app

// First-run wizard (Windows OnboardingWindow): language, online features + terms, update checks,
// where data lives, how to add games. Sets Prefs.onboardingCompleted.
Kirigami.Dialog {
    id: dlg
    property int step: 0
    readonly property int steps: 3
    title: I18n.tr("欢迎使用 AliceHub", "Welcome to AliceHub", "AliceHub へようこそ")
    preferredWidth: Kirigami.Units.gridUnit * 30
    closePolicy: QQC2.Popup.NoAutoClose
    showCloseButton: false
    standardButtons: Kirigami.Dialog.NoButton
    customFooterActions: [
        Kirigami.Action { text: I18n.tr("上一步", "Back", "戻る"); icon.name: "go-previous"; enabled: dlg.step > 0; onTriggered: dlg.step-- },
        Kirigami.Action { text: dlg.step < dlg.steps - 1 ? I18n.tr("下一步", "Next", "次へ") : I18n.tr("开始使用", "Get started", "はじめる")
            icon.name: dlg.step < dlg.steps - 1 ? "go-next" : "dialog-ok"
            onTriggered: { if (dlg.step < dlg.steps - 1) dlg.step++; else { Prefs.onboardingCompleted = true; dlg.close() } } }
    ]

    ColumnLayout {
        spacing: Kirigami.Units.largeSpacing
        QQC2.Label { text: I18n.tr("第 %1 步，共 %2 步", "Step %1 of %2", "ステップ %1 / %2").arg(dlg.step + 1).arg(dlg.steps); opacity: 0.7 }

        Kirigami.FormLayout {
            visible: dlg.step === 0
            Layout.fillWidth: true
            QQC2.ComboBox {
                Kirigami.FormData.label: I18n.tr("界面语言", "Language", "表示言語")
                model: [I18n.tr("跟随系统", "System", "システム"), "简体中文", "English", "日本語"]
                readonly property var codes: ["auto", "zh", "en", "ja"]
                currentIndex: Math.max(0, codes.indexOf(Prefs.language))
                onActivated: Prefs.language = codes[currentIndex]
            }
            QQC2.ComboBox {
                Kirigami.FormData.label: I18n.tr("主题", "Theme", "テーマ")
                model: [I18n.tr("跟随系统", "System", "システム"), I18n.tr("浅色", "Light", "ライト"), I18n.tr("深色", "Dark", "ダーク")]
                readonly property var codes: ["system", "light", "dark"]
                currentIndex: Math.max(0, codes.indexOf(Prefs.theme))
                onActivated: Prefs.theme = codes[currentIndex]
            }
        }

        ColumnLayout {
            visible: dlg.step === 1
            Layout.fillWidth: true
            QQC2.Label { Layout.fillWidth: true; wrapMode: Text.Wrap
                text: I18n.tr("在线功能包括：在线游戏商店、补丁下载、检查更新、WebDAV 同步与实时翻译。关闭后 AliceHub 不会访问网络。",
                              "Online features: the game store, patch downloads, update checks, WebDAV sync and live translation. When off, AliceHub never touches the network.",
                              "オンライン機能：ストア、パッチのダウンロード、更新確認、WebDAV 同期、リアルタイム翻訳。オフの場合は通信しません。") }
            QQC2.Switch { text: I18n.tr("启用在线功能（同意下载条款）", "Enable online features (accept the download terms)", "オンライン機能を有効化（利用規約に同意）")
                checked: Prefs.onlineFeaturesEnabled; onToggled: Prefs.onlineFeaturesEnabled = checked }
            QQC2.Switch { text: I18n.tr("启动时自动检查更新", "Check for updates on start", "起動時に更新を確認"); enabled: Prefs.onlineFeaturesEnabled
                checked: Prefs.autoCheckUpdates; onToggled: Prefs.autoCheckUpdates = checked }
            QQC2.ScrollView {
                Layout.fillWidth: true; Layout.preferredHeight: Kirigami.Units.gridUnit * 7
                QQC2.TextArea { readOnly: true; wrapMode: Text.Wrap; textFormat: TextEdit.MarkdownText; text: AppInfo.terms || "" }
            }
        }

        ColumnLayout {
            visible: dlg.step === 2
            Layout.fillWidth: true
            QQC2.Label { Layout.fillWidth: true; wrapMode: Text.Wrap
                text: I18n.tr("游戏、存档与设置保存在：", "Games, saves and settings live in:", "ゲーム・セーブ・設定の保存先：") }
            QQC2.Label { text: Prefs.dataRoot; font.family: "monospace"; Layout.fillWidth: true; wrapMode: Text.WrapAnywhere }
            QQC2.Label { Layout.fillWidth: true; wrapMode: Text.Wrap; opacity: 0.8
                text: I18n.tr("可在「设置 → 存储」中迁移位置。添加游戏：使用「导入游戏」（文件夹或压缩包、可拖放），或在「在线商店」下载。",
                              "You can move it under Settings → Storage. To add games use Import (folder or archive, drag & drop) or download from the Online Store.",
                              "保存先は「設定 → ストレージ」で移動できます。ゲームの追加は「インポート」（フォルダー/アーカイブ、ドラッグ＆ドロップ可）か「オンラインストア」から。") }
        }
    }
}
