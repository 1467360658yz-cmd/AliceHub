import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.alicehub.app

// Windows SavesPage.Editor: Rance 10 offline save editing (global / slot / resume comments),
// presets, full-unlock pack, restore from the automatic backup.
Kirigami.ScrollablePage {
    id: page
    globalToolBarStyle: Kirigami.ApplicationHeaderStyle.ToolBar
    property var game: ({})
    property var targets: SaveEditor.targets(game.engine, game.name)
    property var options: (targets.options || []).filter(o => o.kind === "global" || o.kind === "slot" || o.kind === "resume")
    property var info: ({})
    property int preset: -1
    property var edits: ({})
    function loc(o) { return I18n.tr(o.zh, o.en, o.ja) }
    function load() {
        edits = {}; preset = -1
        info = combo.currentIndex >= 0 ? SaveEditor.inspect(game.engine, game.name, options[combo.currentIndex]) : {}
    }
    function say(ok, text) { msg.ok = ok; msg.text = text }
    title: I18n.tr("存档编辑器", "Save editor", "セーブエディタ") + " · " + (game.title || "")
    Component.onCompleted: load()

    actions: [
        Kirigami.Action { text: I18n.tr("返回", "Back", "戻る"); icon.name: "go-previous"; displayHint: Kirigami.DisplayHint.KeepVisible; onTriggered: applicationWindow().pageStack.layers.pop() },
        Kirigami.Action { text: I18n.tr("写入修改", "Write changes", "変更を書き込む"); icon.name: "document-save"; enabled: !page.info.error && !!page.info.format
            onTriggered: {
                const r = SaveEditor.apply(page.game.engine, page.game.name, page.options[combo.currentIndex], page.edits,
                                           page.preset >= 0 ? page.info.presets[page.preset].json : "")
                if (r.error) page.say(false, r.error)
                else { page.say(true, I18n.tr("已写入（已自动备份）：", "Written (backup created): ", "書き込みました（バックアップ済み）：") + r.written.join(", ")); page.load() }
            } },
        Kirigami.Action { text: I18n.tr("全解锁存档…", "Full-unlock saves…", "全解放セーブ…"); icon.name: "unlock"; enabled: !!page.targets.rance10; onTriggered: unlockDialog.open() },
        Kirigami.Action { text: I18n.tr("从备份恢复…", "Restore backup…", "バックアップから復元…"); icon.name: "edit-undo"
            enabled: (page.targets.options || []).some(o => o.kind === "restore"); onTriggered: restoreDialog.open() }
    ]

    ColumnLayout {
        spacing: Kirigami.Units.largeSpacing
        Kirigami.InlineMessage { id: msg; property bool ok: true; Layout.fillWidth: true; visible: text.length > 0; showCloseButton: true
            type: ok ? Kirigami.MessageType.Positive : Kirigami.MessageType.Error }
        Kirigami.InlineMessage { Layout.fillWidth: true; visible: !!page.targets.error; type: Kirigami.MessageType.Information; text: page.targets.error || "" }
        Kirigami.InlineMessage { Layout.fillWidth: true; visible: !page.targets.error; type: Kirigami.MessageType.Warning
            text: I18n.tr("修改前会自动备份整个存档目录；请在游戏关闭时编辑。", "The whole save folder is backed up before writing; edit while the game is closed.",
                          "書き込み前にセーブフォルダ全体をバックアップします。ゲーム終了中に編集してください。") }

        Kirigami.FormLayout {
            Layout.fillWidth: true
            visible: !page.targets.error
            QQC2.ComboBox {
                id: combo
                Kirigami.FormData.label: I18n.tr("目标", "Target", "対象")
                implicitWidth: Kirigami.Units.gridUnit * 20
                model: page.options.map(o => o.kind === "global" ? I18n.tr("全局数据（周目/CP/实绩）", "Global data (playthroughs / CP / trophies)", "グローバル（周回・CP・実績）")
                                             : o.kind === "resume" ? I18n.tr("中断存档备注：", "Resume comments: ", "中断セーブのコメント：") + o.name : I18n.tr("存档：", "Save slot: ", "スロット：") + o.name)
                onActivated: page.load()
            }
            QQC2.Label { Kirigami.FormData.label: I18n.tr("格式", "Format", "形式"); text: page.info.format || "—" }
            QQC2.Label { Kirigami.FormData.label: I18n.tr("读取错误", "Error", "エラー"); visible: !!page.info.error; text: page.info.error || ""; color: Kirigami.Theme.negativeTextColor; wrapMode: Text.Wrap; Layout.maximumWidth: Kirigami.Units.gridUnit * 24 }
            QQC2.ComboBox {
                Kirigami.FormData.label: I18n.tr("预设", "Preset", "プリセット")
                visible: (page.info.presets || []).length > 0
                implicitWidth: Kirigami.Units.gridUnit * 20
                model: [I18n.tr("（不使用）", "(none)", "（なし）")].concat((page.info.presets || []).map(p => page.loc(p)))
                onActivated: page.preset = currentIndex - 1
            }
            Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: I18n.tr("字段", "Fields", "項目"); visible: (page.info.fields || []).length > 0 }
            Repeater {
                model: page.info.fields || []
                Loader {
                    required property var modelData
                    Kirigami.FormData.label: page.loc(modelData)
                    sourceComponent: modelData.flag ? flagEdit : numEdit
                    Component { id: numEdit
                        QQC2.TextField { text: modelData.value; implicitWidth: Kirigami.Units.gridUnit * 10; inputMethodHints: Qt.ImhFormattedNumbersOnly
                            onTextEdited: { const e = page.edits; e[modelData.key] = text; page.edits = e } } }
                    Component { id: flagEdit
                        QQC2.CheckBox { checked: modelData.value === "1"; onToggled: { const e = page.edits; e[modelData.key] = checked ? "1" : "0"; page.edits = e } } }
                }
            }
            Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: I18n.tr("存档备注", "Comments", "コメント"); visible: (page.info.comments || []).length > 0 }
            Repeater {
                model: page.info.comments || []
                QQC2.TextField {
                    required property var modelData
                    required property int index
                    Kirigami.FormData.label: "#" + (index + 1)
                    text: modelData; implicitWidth: Kirigami.Units.gridUnit * 20
                    onTextEdited: { const e = page.edits; e[String(index)] = text; page.edits = e }
                }
            }
        }
    }

    Kirigami.PromptDialog {
        id: unlockDialog
        title: I18n.tr("安装全解锁存档", "Install full-unlock saves", "全解放セーブを導入")
        subtitle: I18n.tr("将覆盖全局数据与系统存档（会先备份）。继续？", "Global and system saves will be overwritten (a backup is made first). Continue?",
                          "グローバル／システムセーブを上書きします（先にバックアップします）。続行しますか？")
        standardButtons: Kirigami.Dialog.Ok | Kirigami.Dialog.Cancel
        onAccepted: {
            const r = SaveEditor.installFullUnlock(page.game.engine, page.game.name)
            page.say(!r.error, r.error || I18n.tr("已安装全解锁存档。", "Full-unlock saves installed.", "全解放セーブを導入しました。"))
            page.targets = SaveEditor.targets(page.game.engine, page.game.name); page.load()
        }
    }
    Kirigami.PromptDialog {
        id: restoreDialog
        title: I18n.tr("从备份恢复", "Restore backup", "バックアップから復元")
        subtitle: I18n.tr("用最近一次备份替换当前存档？", "Replace the current saves with the latest backup?", "現在のセーブを最新のバックアップで置き換えますか？")
        standardButtons: Kirigami.Dialog.Ok | Kirigami.Dialog.Cancel
        onAccepted: {
            const e = SaveEditor.restoreBackup(page.game.engine, page.game.name)
            page.say(!e, e || I18n.tr("已恢复。", "Restored.", "復元しました。")); page.load()
        }
    }
}
