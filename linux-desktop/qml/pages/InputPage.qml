import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.alicehub.app

// Controller mapping (Windows InputProfile / Switch controller_profile): 16 physical buttons ->
// logical buttons, plus 8 on-screen touch buttons placed on a 16x9 grid. game = null -> global profile.
Kirigami.ScrollablePage {
    id: page
    globalToolBarStyle: Kirigami.ApplicationHeaderStyle.ToolBar
    property var game: null
    readonly property int eng: game ? game.engine : -1
    readonly property string nm: game ? game.name : ""
    property var profile: Input.load(eng, nm)
    property int selected: 0
    property bool dirty: false
    function syncSliders() {
        deadzoneSlider.value = profile && profile.deadzone !== undefined ? profile.deadzone : 20
        sensitivitySlider.value = profile && profile.sensitivity !== undefined ? profile.sensitivity : 100
    }
    function effectiveButtonIndex(index) {
        if (!page.profile || !page.profile.abxyXboxLayout) return index
        if (index === 4) return 5
        if (index === 5) return 4
        if (index === 6) return 7
        if (index === 7) return 6
        return index
    }
    function touchButtonLabel(index) {
        let name = Input.buttonNames[effectiveButtonIndex(index)]
        return name.replace("Left Stick", "LS").replace("Right Stick", "RS").replace("Minus", "−").replace("Plus", "+")
    }
    function edit(fn) { const p = JSON.parse(JSON.stringify(profile)); fn(p); profile = p; dirty = true }
    Component.onCompleted: syncSliders()
    title: I18n.tr("手柄按键映射", "Controller mapping", "コントローラー設定") + (game ? " · " + game.title : " · " + I18n.tr("全局", "Global", "全体"))

    actions: [
        Kirigami.Action { text: I18n.tr("返回", "Back", "戻る"); icon.name: "go-previous"; displayHint: Kirigami.DisplayHint.KeepVisible; onTriggered: applicationWindow().pageStack.layers.pop() },
        Kirigami.Action { text: I18n.tr("保存", "Save", "保存"); icon.name: "document-save"; enabled: page.dirty
            onTriggered: { const ok = Input.save(page.eng, page.nm, page.profile); msg.ok = ok
                msg.text = ok ? I18n.tr("已保存。", "Saved.", "保存しました。") : I18n.tr("保存失败：配置无效（触屏按钮不能重叠）。", "Save failed: invalid profile (touch buttons may not overlap).", "保存に失敗：無効な設定です（タッチボタンの重複不可）。")
                if (ok) { page.profile = Input.load(page.eng, page.nm); page.syncSliders(); page.dirty = false } } },
        Kirigami.Action { text: page.game ? I18n.tr("恢复为全局设置", "Revert to global", "全体設定に戻す") : I18n.tr("恢复默认", "Reset to defaults", "既定に戻す"); icon.name: "edit-reset"
            onTriggered: { Input.reset(page.eng, page.nm); page.profile = Input.load(page.eng, page.nm); page.syncSliders(); page.dirty = false } }
    ]

    ColumnLayout {
        spacing: Kirigami.Units.largeSpacing
        Kirigami.InlineMessage { id: msg; property bool ok: true; Layout.fillWidth: true; visible: text.length > 0; showCloseButton: true
            type: ok ? Kirigami.MessageType.Positive : Kirigami.MessageType.Error }
        QQC2.Label {
            opacity: 0.75
            text: I18n.tr("当前来源：", "Source: ", "現在の設定元：") + ({ defaults: I18n.tr("默认", "defaults", "既定"), global: I18n.tr("全局配置", "global profile", "全体設定"),
                                                                     game: I18n.tr("本游戏专用", "this game", "このゲーム専用"), unreadable: I18n.tr("文件损坏，已使用默认", "unreadable, using defaults", "読み込めないため既定") })[page.profile.scope]
        }

        Kirigami.Heading { level: 3; text: I18n.tr("摇杆与光标", "Stick & cursor", "スティックとカーソル") }
        Kirigami.FormLayout {
            Layout.fillWidth: true
            RowLayout {
                Kirigami.FormData.label: I18n.tr("摇杆死区", "Stick deadzone", "スティックデッドゾーン")
                QQC2.Slider {
                    id: deadzoneSlider
                    from: 0; to: 90; stepSize: 1; value: 20
                    implicitWidth: Kirigami.Units.gridUnit * 14
                    onMoved: { const v = Math.round(value); page.edit(p => p.deadzone = v) }
                }
                QQC2.Label { text: Math.round(deadzoneSlider.value) + "%"; Layout.preferredWidth: Kirigami.Units.gridUnit * 3.5 }
            }
            RowLayout {
                Kirigami.FormData.label: I18n.tr("光标灵敏度", "Cursor sensitivity", "カーソル感度")
                QQC2.Slider {
                    id: sensitivitySlider
                    from: 25; to: 300; stepSize: 5; value: 100
                    implicitWidth: Kirigami.Units.gridUnit * 14
                    onMoved: { const v = Math.round(value); page.edit(p => p.sensitivity = v) }
                }
                QQC2.Label { text: Math.round(sensitivitySlider.value) + "%"; Layout.preferredWidth: Kirigami.Units.gridUnit * 3.5 }
            }
        }

        Kirigami.Heading { level: 3; text: I18n.tr("按键", "Buttons", "ボタン") }
        GridLayout {
            columns: 4; columnSpacing: Kirigami.Units.largeSpacing
            Repeater {
                model: 16
                RowLayout {
                    required property int index
                    QQC2.Label { text: Input.buttonNames[index]; Layout.preferredWidth: Kirigami.Units.gridUnit * 5; horizontalAlignment: Text.AlignRight }
                    QQC2.ComboBox {
                        implicitWidth: Kirigami.Units.gridUnit * 7
                        model: Input.buttonNames
                        currentIndex: page.profile.binding ? page.profile.binding[parent.index] : parent.index
                        onActivated: (i) => page.edit(p => p.binding[parent.index] = i)
                    }
                }
            }
        }

        Kirigami.Heading { level: 3; text: I18n.tr("触屏按钮", "Touch buttons", "タッチボタン") }
        QQC2.Switch { text: I18n.tr("启用屏幕触控按钮", "Enable on-screen touch buttons", "画面タッチボタンを有効化"); checked: !!page.profile.touchEnabled
            onToggled: page.edit(p => p.touchEnabled = checked) }
        QQC2.Switch { text: I18n.tr("Xbox ABXY 布局（交换 A/B 与 X/Y）", "Xbox ABXY layout (swap A/B and X/Y)", "Xbox ABXY レイアウト（A/B・X/Y 入替）"); checked: !!page.profile.abxyXboxLayout
            onToggled: page.edit(p => p.abxyXboxLayout = checked) }
        RowLayout {
            enabled: !!page.profile.touchEnabled
            QQC2.Label { text: I18n.tr("选中按钮", "Selected", "選択中") }
            QQC2.SpinBox { from: 1; to: 8; value: page.selected + 1; onValueModified: page.selected = value - 1 }
            QQC2.Label { text: I18n.tr("对应按键", "Maps to", "割当") }
            QQC2.ComboBox { model: Input.buttonNames.slice(0, 16); implicitWidth: Kirigami.Units.gridUnit * 7
                currentIndex: page.profile.touch ? page.effectiveButtonIndex(page.profile.touch[page.selected][0]) : 0
                onActivated: (i) => page.edit(p => p.touch[page.selected][0] = page.effectiveButtonIndex(i)) }
            QQC2.Label { opacity: 0.7; text: I18n.tr("点击网格放置", "click the grid to place it", "グリッドをクリックして配置") }
        }
        Rectangle {
            id: grid
            enabled: !!page.profile.touchEnabled
            opacity: enabled ? 1 : 0.5
            Layout.preferredWidth: Kirigami.Units.gridUnit * 32
            Layout.preferredHeight: width * 9 / 16
            color: Kirigami.Theme.alternateBackgroundColor
            border.color: Kirigami.Theme.disabledTextColor
            readonly property real cw: width / Input.columns
            readonly property real ch: height / Input.rows
            Repeater {
                model: Input.columns * Input.rows
                Rectangle {
                    required property int index
                    x: (index % Input.columns) * grid.cw; y: Math.floor(index / Input.columns) * grid.ch
                    width: grid.cw; height: grid.ch; color: "transparent"; border.color: Qt.rgba(0.5, 0.5, 0.5, 0.15)
                    MouseArea { anchors.fill: parent
                        onClicked: page.edit(p => { p.touch[page.selected][1] = parent.index % Input.columns; p.touch[page.selected][2] = Math.floor(parent.index / Input.columns) }) }
                }
            }
            Repeater {
                model: page.profile.touch || []
                Rectangle {
                    required property var modelData
                    required property int index
                    x: modelData[1] * grid.cw + 2; y: modelData[2] * grid.ch + 2
                    width: grid.cw - 4; height: grid.ch - 4; radius: width / 2
                    color: index === page.selected ? Kirigami.Theme.highlightColor : Kirigami.Theme.positiveBackgroundColor
                    border.color: Kirigami.Theme.textColor
                    QQC2.Label { anchors.centerIn: parent; text: page.touchButtonLabel(modelData[0])
                        font.pixelSize: Math.max(8, parent.height * 0.35); color: index === page.selected ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.textColor }
                    MouseArea { anchors.fill: parent; onClicked: page.selected = parent.index }
                }
            }
        }
    }
}
