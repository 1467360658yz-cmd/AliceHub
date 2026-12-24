import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import QtQuick.Dialogs
import org.kde.kirigami as Kirigami
import org.alicehub.app
import "../components"

// Windows ModsWindow: translation / uncensor / archive patches per game,
// online releases (patch rows resolve their base automatically), local archive install, uninstall.
Kirigami.ScrollablePage {
    id: page
    globalToolBarStyle: Kirigami.ApplicationHeaderStyle.ToolBar
    property var game: ({})
    property var st: Mods.state(game.engine, game.name)
    property var uidState: (st && st.supported && st.id === "rance10") ? Mods.rance10UidState(game.engine, game.name) : ({})
    readonly property bool showRance10Uid: !!st && !!st.supported && st.id === "rance10"
    readonly property var kindNames: [I18n.tr("MOD / 资源包", "MOD / Archive", "MOD／アーカイブ"), I18n.tr("汉化补丁", "Translation patch", "翻訳パッチ"), I18n.tr("无修正补丁", "Uncensored patch", "無修正パッチ")]
    readonly property var kindKeys: ["archive", "translation", "uncensored"]
    readonly property var tabs: {
        if (!st || !st.supported) return []
        const list = []
        if (st.hasUncensored) list.push({ k: -2, t: I18n.tr("全部", "All", "すべて") })
        if (st.kind === 1) list.push({ k: 1, t: I18n.tr("汉化补丁", "Translation Patches", "翻訳パッチ") })
        else list.push({ k: 0, t: I18n.tr("MOD", "MODs", "MOD") })
        if (st.hasUncensored) list.push({ k: 2, t: I18n.tr("无修正补丁", "Uncensored Patches", "無修正パッチ") })
        return list
    }
    property int selectedKind: tabs.length > 1 ? -2 : (st && st.kind !== undefined ? st.kind : 0)
    function onlineForKind(k) {
        if (!st || !st.supported) return false
        if (k === -2) return !!st.hasOnline
        if (k === 2) return !!st.hasUncensored
        return !!st.hasOnlineMods
    }
    readonly property bool hasOnlineForSelection: onlineForKind(selectedKind)
    function selectKind(k) {
        if (Mods.busy) return
        selectedKind = k
        Mods.clear()
        if (onlineForKind(k) && Prefs.onlineFeaturesEnabled) Mods.browse(game.engine, game.name, k)
    }
    function refresh() {
        st = Mods.state(game.engine, game.name)
        uidState = (st && st.supported && st.id === "rance10") ? Mods.rance10UidState(game.engine, game.name) : ({})
    }
    title: I18n.tr("补丁与 MOD", "Patches & mods", "パッチと MOD") + " · " + (game.title || "")

    Connections {
        target: Mods
        function onFinished(ok, message) { page.refresh(); msg.ok = ok; msg.text = message }
        function onUidChanged() { page.refresh() }
    }
    Component.onCompleted: {
        Mods.clear()
        if (onlineForKind(selectedKind) && Prefs.onlineFeaturesEnabled) Mods.browse(game.engine, game.name, selectedKind)
    }

    actions: [
        Kirigami.Action { text: I18n.tr("返回", "Back", "戻る"); icon.name: "go-previous"; displayHint: Kirigami.DisplayHint.KeepVisible; onTriggered: applicationWindow().pageStack.layers.pop() },
        Kirigami.Action { text: I18n.tr("刷新列表", "Reload list", "一覧を更新"); icon.name: "view-refresh"; enabled: page.hasOnlineForSelection && !Mods.busy && Prefs.onlineFeaturesEnabled
            onTriggered: Mods.browse(page.game.engine, page.game.name, page.selectedKind) },
        Kirigami.Action { text: I18n.tr("安装本地压缩包…", "Install local archive…", "ローカルから導入…"); icon.name: "document-open"
            enabled: !!page.st.supported && !Mods.busy && page.selectedKind !== 2; onTriggered: picker.open() },
        Kirigami.Action { text: I18n.tr("取消", "Cancel", "キャンセル"); icon.name: "dialog-cancel"; visible: Mods.busy; onTriggered: Mods.cancel() }
    ]

    header: QQC2.ToolBar {
        visible: page.tabs.length > 1
        contentItem: RowLayout {
            spacing: Kirigami.Units.smallSpacing
            QQC2.ButtonGroup { id: kindTabs }
            Repeater {
                model: page.tabs
                delegate: QQC2.ToolButton {
                    required property var modelData
                    text: modelData.t
                    checkable: true
                    checked: page.selectedKind === modelData.k
                    enabled: !Mods.busy
                    QQC2.ButtonGroup.group: kindTabs
                    onClicked: page.selectKind(modelData.k)
                }
            }
            Item { Layout.fillWidth: true }
        }
    }

    ColumnLayout {
        spacing: Kirigami.Units.largeSpacing
        Kirigami.InlineMessage { id: msg; property bool ok: true; Layout.fillWidth: true; visible: text.length > 0
            type: ok ? Kirigami.MessageType.Positive : Kirigami.MessageType.Error; showCloseButton: true }
        Kirigami.InlineMessage { Layout.fillWidth: true; visible: !page.st.supported; type: Kirigami.MessageType.Information
            text: I18n.tr("找不到此游戏的安装目录。", "Game folder not found.", "ゲームのインストール先が見つかりません。") }
        Kirigami.InlineMessage { Layout.fillWidth: true; visible: !!page.st.supported && !page.hasOnlineForSelection; type: Kirigami.MessageType.Information
            text: !page.st.hasOnline
                ? I18n.tr("此游戏暂无在线补丁目录；支持安装本地 MOD 压缩包，并可无损卸载还原原版文件。",
                          "This game has no online patch catalog; you can install local MOD archives and restore the original files losslessly.",
                          "このゲームにはオンラインパッチ一覧がありません。ローカルの MOD アーカイブ導入と無損失アンインストールに対応しています。")
                : I18n.tr("此分类暂无在线目录；支持安装本地 MOD 压缩包并无损还原。切换至「无修正补丁」可查看在线补丁。",
                          "No online catalog in this tab; local MOD archive install and lossless restore are supported. Switch to Uncensored Patches for online patches.",
                          "このタブにはオンライン一覧がありません。ローカル MOD 導入と無損失復元に対応しています。オンライン版は無修正パッチタブから確認できます。") }
        Kirigami.InlineMessage { Layout.fillWidth: true; visible: !!page.st.supported && !!page.st.hasOnline && !Prefs.onlineFeaturesEnabled; type: Kirigami.MessageType.Information
            text: I18n.tr("在线功能已关闭；仍可安装本地压缩包。", "Online features are off; you can still install a local archive.", "オンライン機能はオフです。ローカルのアーカイブは導入できます。") }

        Kirigami.FormLayout {
            Layout.fillWidth: true
            visible: !!page.st.supported
            QQC2.Label { Kirigami.FormData.label: I18n.tr("补丁类型", "Patch type", "パッチ種別")
                text: page.st.hasUncensored ? page.kindNames[page.st.kind] + " · " + page.kindNames[2] : (page.kindNames[page.st.kind] || "—") }
            Repeater {
                model: 3
                RowLayout {
                    required property int index
                    Kirigami.FormData.label: page.kindNames[index]
                    visible: index === page.st.kind || (index === 2 && !!page.st.hasUncensored)
                    QQC2.Label {
                        text: index === page.st.kind && page.st.stateOk === false
                            ? I18n.tr("无法读取还原记录", "Restore record unreadable", "復元記録を読み込めません")
                            : (page.st[page.kindKeys[index]]
                                ? I18n.tr("已安装", "Installed", "導入済み") + (page.st[page.kindKeys[index] + "Version"] ? " " + page.st[page.kindKeys[index] + "Version"] : "")
                                : I18n.tr("未安装", "Not installed", "未導入"))
                        color: index === page.st.kind && page.st.stateOk === false
                            ? Kirigami.Theme.negativeTextColor
                            : (page.st[page.kindKeys[index]] ? Kirigami.Theme.positiveTextColor : Kirigami.Theme.disabledTextColor)
                    }
                    QQC2.Button { text: I18n.tr("卸载", "Uninstall", "アンインストール"); icon.name: "edit-delete"; visible: !!page.st[page.kindKeys[parent.index]]; enabled: !Mods.busy
                        onClicked: Mods.uninstall(page.game.engine, page.game.name, parent.index) }
                }
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            visible: Mods.busy || Mods.status.length > 0
            QQC2.Label { text: Mods.status; Layout.fillWidth: true; wrapMode: Text.Wrap }
            QQC2.ProgressBar { Layout.fillWidth: true; visible: Mods.busy; from: 0; to: 1; value: Mods.progress; indeterminate: Mods.progress <= 0 }
        }

        Kirigami.AbstractCard {
            Layout.fillWidth: true
            visible: page.showRance10Uid
            contentItem: RowLayout {
                spacing: Kirigami.Units.largeSpacing
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: Kirigami.Units.smallSpacing / 2
                    Kirigami.Heading {
                        level: 4
                        text: I18n.tr("MOD UID 管理", "MOD UID Manager", "MOD UID 管理")
                    }
                    QQC2.Label {
                        Layout.fillWidth: true
                        elide: Text.ElideRight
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
                        elide: Text.ElideRight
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
                QQC2.Button {
                    text: I18n.tr("管理 UID", "Manage UID", "UID 管理")
                    icon.name: "go-next"
                    enabled: !Mods.busy
                    onClicked: applicationWindow().pageStack.layers.push(Qt.resolvedUrl("Rance10UidPage.qml"), { game: page.game })
                }
            }
        }

        Kirigami.Heading { level: 3; text: I18n.tr("在线版本", "Online releases", "オンライン版"); visible: Mods.releases.length > 0 }
        Repeater {
            model: Mods.releases
            Kirigami.AbstractCard {
                required property var modelData
                Layout.fillWidth: true
                contentItem: RowLayout {
                    ColumnLayout {
                        Layout.fillWidth: true
                        RowLayout {
                            Layout.fillWidth: true
                            QQC2.Label { text: modelData.name || modelData.version; font.bold: true; elide: Text.ElideRight; Layout.fillWidth: true }
                            Badge { visible: page.kindNames[modelData.kind] !== undefined; text: page.kindNames[modelData.kind] || "" }
                        }
                        QQC2.Label { opacity: 0.7; text: [modelData.version, modelData.group, (modelData.size / 1048576).toFixed(1) + " MiB",
                                                          modelData.patch ? I18n.tr("增量补丁（自动安装基础包）", "incremental (installs its base)", "差分（ベースも導入）") : ""].filter(s => s).join(" · ") }
                    }
                    QQC2.Button { text: I18n.tr("安装", "Install", "導入"); icon.name: "download"; enabled: !Mods.busy
                        onClicked: Mods.install(page.game.engine, page.game.name, modelData.index) }
                }
            }
        }
    }

    FileDialog {
        id: picker
        nameFilters: [I18n.tr("压缩包", "Archives", "アーカイブ") + " (*.zip *.7z *.rar *.tar *.tar.gz *.tar.xz *.tgz *.txz)"]
        onAccepted: {
            const p = decodeURIComponent(selectedFile.toString().replace(/^file:\/\//, ""))
            Mods.installLocal(page.game.engine, page.game.name, page.st.kind, p)
        }
    }
}
