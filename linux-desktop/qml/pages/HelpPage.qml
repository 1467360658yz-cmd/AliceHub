import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.alicehub.app

Kirigami.ScrollablePage {
    title: I18n.tr("帮助", "Help", "ヘルプ")
    ColumnLayout {
        Kirigami.Heading { text: I18n.tr("快速上手", "Quick start", "クイックスタート"); level: 2 }
        QQC2.Label { Layout.fillWidth: true; wrapMode: Text.Wrap
            text: I18n.tr("1. 导入游戏文件夹或压缩包。2. 在游戏库中点击“启动”。3. 游戏中按 F1 打开局内菜单。",
                          "1. Import a game folder or archive. 2. Press Play in the library. 3. Press F1 in-game for the in-game menu.",
                          "1. ゲームをインポート。2. ライブラリで「起動」。3. ゲーム中 F1 でメニューを開きます。") }
        Kirigami.UrlButton { url: "https://alice.000.moe/"; text: "alice.000.moe" }
        Kirigami.UrlButton { url: "https://github.com/TomorrowX6/AliceHub"; text: "GitHub" }
    }
}
