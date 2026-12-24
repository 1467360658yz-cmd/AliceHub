import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.alicehub.app

// Dedicated secondary page for managing Rance 10 MOD UID files (AsraTest.ini & AsraBound.ini).
Kirigami.ScrollablePage {
    id: page
    globalToolBarStyle: Kirigami.ApplicationHeaderStyle.ToolBar
    property var game: ({})
    property var uidState: Mods.rance10UidState(game.engine, game.name)

    function refresh() {
        uidState = Mods.rance10UidState(game.engine, game.name)
    }

    function handleUidResult(res, successText) {
        if (res && res.state) uidState = res.state
        else uidState = Mods.rance10UidState(game.engine, game.name)
        if (res && res.ok) {
            msg.ok = true
            msg.text = successText
            uidField.text = uidState.uid || ""
        } else {
            msg.ok = false
            const code = res ? res.code : ""
            if (code === "invalid")
                msg.text = I18n.tr("UID 格式无效：请输入 1–32 位纯数字（或 DKuid:数字）",
                                   "Invalid UID: enter 1–32 digits (or DKuid:digits)",
                                   "無効なUIDです：1〜32桁の数字（または DKuid:数字）を入力してください")
            else if (code === "conflict")
                msg.text = I18n.tr("AsraTest.ini 包含 System 4 启动配置，为防损坏未执行写入。",
                                   "AsraTest.ini contains a System 4 launch config and was not modified.",
                                   "AsraTest.ini は System 4 起動設定のため変更されませんでした。")
            else if (code === "busy")
                msg.text = I18n.tr("游戏正在运行或任务忙碌，请先关闭游戏后重试。",
                                   "The game is running or busy. Close the game and try again.",
                                   "ゲームが実行中または処理中です。終了してから再試行してください。")
            else
                msg.text = I18n.tr("UID 操作失败。", "UID operation failed.", "UID の操作に失敗しました。")
        }
    }

    title: I18n.tr("MOD UID 管理", "MOD UID Manager", "MOD UID 管理") + (game.title ? " · " + game.title : "")

    Connections {
        target: Mods
        function onUidChanged() { page.refresh() }
        function onFinished() { page.refresh() }
    }

    actions: [
        Kirigami.Action {
            text: I18n.tr("返回", "Back", "戻る")
            icon.name: "go-previous"
            displayHint: Kirigami.DisplayHint.KeepVisible
            onTriggered: applicationWindow().pageStack.layers.pop()
        }
    ]

    ColumnLayout {
        spacing: Kirigami.Units.largeSpacing

        Kirigami.InlineMessage {
            id: msg
            property bool ok: true
            Layout.fillWidth: true
            visible: text.length > 0
            type: ok ? Kirigami.MessageType.Positive : Kirigami.MessageType.Error
            showCloseButton: true
        }

        Kirigami.AbstractCard {
            Layout.fillWidth: true
            contentItem: ColumnLayout {
                spacing: Kirigami.Units.smallSpacing
                Kirigami.Heading {
                    level: 4
                    text: I18n.tr("当前状态", "Current Status", "現在の状態")
                }
                QQC2.Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    font.family: "monospace"
                    color: page.uidState.isLaunchConfigConflict ? Kirigami.Theme.negativeTextColor : Kirigami.Theme.textColor
                    text: page.uidState.isLaunchConfigConflict
                        ? I18n.tr("UID：AsraTest.ini 为启动配置（CodeName=），已保护禁止写入",
                                  "UID: AsraTest.ini is a launch config (CodeName=); edits disabled",
                                  "UID：AsraTest.ini は起動設定（CodeName=）のため編集できません")
                        : (page.uidState.hasUid
                            ? ("UID: " + page.uidState.uid)
                            : (page.uidState.isMalformed
                                ? I18n.tr("UID：AsraTest.ini 内容格式异常",
                                          "UID: AsraTest.ini has an invalid format",
                                          "UID：AsraTest.ini の形式が不正です")
                                : I18n.tr("UID：未生成（首次启动日不落 MOD 时自动创建）",
                                          "UID: Not generated (created on first MOD launch)",
                                          "UID：未生成（MOD初回起動時に自動作成されます）")))
                }
                QQC2.Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    opacity: 0.75
                    text: page.uidState.isBoundLocally
                        ? I18n.tr("本地绑定缓存：已绑定（" + page.uidState.boundUid + "）",
                                  "Local bind cache: Bound (" + page.uidState.boundUid + ")",
                                  "ローカル連携キャッシュ：連携済（" + page.uidState.boundUid + "）")
                        : (page.uidState.hasBound
                            ? I18n.tr("本地绑定缓存：UID 不一致（" + page.uidState.boundUid + "）",
                                      "Local bind cache: Mismatched (" + page.uidState.boundUid + ")",
                                      "ローカル連携キャッシュ：不一致（" + page.uidState.boundUid + "）")
                            : I18n.tr("本地绑定缓存：未缓存 · 保存在 AsraTest.ini",
                                      "Local bind cache: Not cached · stored in AsraTest.ini",
                                      "ローカル連携キャッシュ：なし · AsraTest.ini に保存"))
                }
            }
        }

        Kirigami.AbstractCard {
            Layout.fillWidth: true
            contentItem: ColumnLayout {
                spacing: Kirigami.Units.smallSpacing
                Kirigami.Heading {
                    level: 4
                    text: I18n.tr("常用操作", "Actions", "よく使う操作")
                }
                QQC2.Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    opacity: 0.75
                    text: I18n.tr("修改 UID 后会自动清除本地绑定缓存（AsraBound.ini），下次进入游戏将重新校验绑定状态。",
                                  "Changing the UID clears the local bind cache (AsraBound.ini) so the MOD re-verifies binding on next launch.",
                                  "UIDを変更するとローカル連携キャッシュ（AsraBound.ini）が削除され、次回起動時に再確認されます。")
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Kirigami.Units.smallSpacing
                    QQC2.TextField {
                        id: uidField
                        Layout.fillWidth: true
                        font.family: "monospace"
                        text: page.uidState.uid || ""
                        enabled: !Mods.busy && !page.uidState.isLaunchConfigConflict
                        placeholderText: I18n.tr("输入 1–32 位纯数字（或粘贴 DKuid:…）",
                                                 "Enter 1–32 digits (or paste DKuid:…)",
                                                 "1〜32桁の数字（または DKuid:…）を入力")
                        onAccepted: {
                            const res = Mods.saveRance10Uid(page.game.engine, page.game.name, uidField.text)
                            page.handleUidResult(res, I18n.tr("已保存 UID：" + (res.uid || ""), "Saved UID: " + (res.uid || ""), "UIDを保存しました：" + (res.uid || "")))
                        }
                    }
                    QQC2.Button {
                        text: I18n.tr("保存 UID", "Save UID", "UIDを保存")
                        icon.name: "document-save"
                        enabled: !Mods.busy && !page.uidState.isLaunchConfigConflict
                        onClicked: {
                            const res = Mods.saveRance10Uid(page.game.engine, page.game.name, uidField.text)
                            page.handleUidResult(res, I18n.tr("已保存 UID：" + (res.uid || ""), "Saved UID: " + (res.uid || ""), "UIDを保存しました：" + (res.uid || "")))
                        }
                    }
                }
                Flow {
                    Layout.fillWidth: true
                    spacing: Kirigami.Units.smallSpacing
                    QQC2.Button {
                        text: I18n.tr("复制 UID", "Copy UID", "UIDをコピー")
                        icon.name: "edit-copy"
                        enabled: !!page.uidState.hasUid
                        onClicked: {
                            if (Mods.copyTextToClipboard(page.uidState.uid)) {
                                msg.ok = true
                                msg.text = I18n.tr("已复制 UID：" + page.uidState.uid, "Copied UID: " + page.uidState.uid, "UIDをコピーしました：" + page.uidState.uid)
                            }
                        }
                    }
                    QQC2.Button {
                        text: I18n.tr("随机生成新 UID", "Generate Random UID", "ランダムUID生成")
                        icon.name: "roll"
                        enabled: !Mods.busy && !page.uidState.isLaunchConfigConflict
                        onClicked: {
                            if (page.uidState.hasUid) {
                                uidGenerateDialog.open()
                            } else {
                                const res = Mods.generateRance10Uid(page.game.engine, page.game.name)
                                page.handleUidResult(res, I18n.tr("已生成新 UID：" + (res.uid || ""), "Generated UID: " + (res.uid || ""), "新しいUIDを生成しました：" + (res.uid || "")))
                            }
                        }
                    }
                    QQC2.Button {
                        text: I18n.tr("重置本地绑定缓存", "Reset Bind Cache", "連携キャッシュ削除")
                        icon.name: "edit-undo"
                        enabled: !Mods.busy && !!page.uidState.hasBoundFile
                        onClicked: {
                            const res = Mods.resetRance10UidBind(page.game.engine, page.game.name)
                            page.handleUidResult(res, I18n.tr("已清除本地绑定缓存。", "Local bind cache cleared.", "ローカル連携キャッシュを削除しました。"))
                        }
                    }
                    QQC2.Button {
                        text: I18n.tr("清除 UID", "Clear UID", "UIDを削除")
                        icon.name: "edit-delete"
                        enabled: !Mods.busy && !page.uidState.isLaunchConfigConflict && (!!page.uidState.hasUidFile || !!page.uidState.hasBoundFile)
                        onClicked: uidClearDialog.open()
                    }
                }
            }
        }
    }

    Kirigami.PromptDialog {
        id: uidGenerateDialog
        title: I18n.tr("随机生成新 UID", "Generate Random UID", "ランダムUID生成")
        subtitle: I18n.tr("确定用新的随机 12 位 UID 覆盖当前 UID（" + (page.uidState.uid || "") + "）并清除本地绑定缓存吗？",
                          "Replace current UID (" + (page.uidState.uid || "") + ") with a new random 12-digit UID and clear local bind cache?",
                          "現在の UID（" + (page.uidState.uid || "") + "）を新しいランダム12桁UIDで上書きし、ローカル連携キャッシュを削除しますか？")
        standardButtons: Kirigami.Dialog.Ok | Kirigami.Dialog.Cancel
        onAccepted: {
            const res = Mods.generateRance10Uid(page.game.engine, page.game.name)
            page.handleUidResult(res, I18n.tr("已生成新 UID：" + (res.uid || ""), "Generated UID: " + (res.uid || ""), "新しいUIDを生成しました：" + (res.uid || "")))
        }
    }

    Kirigami.PromptDialog {
        id: uidClearDialog
        title: I18n.tr("清除 UID", "Clear UID", "UIDを削除")
        subtitle: I18n.tr("确定删除 AsraTest.ini 与 AsraBound.ini 吗？下次启动 MOD 将自动生成新 UID。",
                          "Delete AsraTest.ini and AsraBound.ini? The MOD will generate a new UID on next launch.",
                          "AsraTest.ini と AsraBound.ini を削除しますか？次回MOD起動時に新しいUIDが自動生成されます。")
        standardButtons: Kirigami.Dialog.Ok | Kirigami.Dialog.Cancel
        onAccepted: {
            const res = Mods.clearRance10Uid(page.game.engine, page.game.name)
            page.handleUidResult(res, I18n.tr("已清除 UID 文件。", "UID files cleared.", "UIDファイルを削除しました。"))
        }
    }
}
