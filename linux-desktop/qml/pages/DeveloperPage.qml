import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import QtQuick.Dialogs
import org.alicehub.app

// Diagnostics: engines found, data root, keyring, catalog/cover counts and a dry-run launch plan.
Kirigami.ScrollablePage {
    id: page
    title: I18n.tr("开发者与诊断", "Developer & Diagnostics", "開発者と診断")
    property var games: Library.all()
    property var plan: games.length > 0 && gameBox.currentIndex >= 0 ? Launcher.preview(games[gameBox.currentIndex].engine, games[gameBox.currentIndex].name) : ({})
    property var shaderStats: Maintenance.shaderCacheStats()
    Connections {
        target: Maintenance
        function onChanged() { page.shaderStats = Maintenance.shaderCacheStats() }
    }
    function formatBytes(b) {
        if (b >= 1048576) return (b / 1048576).toFixed(1) + " MiB"
        if (b >= 1024) return (b / 1024).toFixed(1) + " KiB"
        return Math.round(b) + " B"
    }
    Kirigami.FormLayout {
        Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: I18n.tr("着色器二进制缓存", "Shader binary cache", "シェーダーキャッシュ") }
        QQC2.CheckBox {
            Kirigami.FormData.label: I18n.tr("System 4 缓存", "System 4 cache", "System 4 キャッシュ")
            text: I18n.tr("启用 OpenGL / OpenGL ES 着色器二进制缓存", "Enable OpenGL / OpenGL ES shader binary cache", "OpenGL / OpenGL ES シェーダーキャッシュを有効化")
            checked: Prefs.shaderCacheEnabled
            onToggled: Prefs.shaderCacheEnabled = checked
        }
        RowLayout {
            Kirigami.FormData.label: I18n.tr("缓存状态", "Cache status", "キャッシュ状態")
            QQC2.Label {
                text: page.shaderStats.fileCount > 0
                    ? I18n.tr(page.shaderStats.fileCount + " 项 · " + page.formatBytes(page.shaderStats.totalBytes),
                              page.shaderStats.fileCount + " shaders · " + page.formatBytes(page.shaderStats.totalBytes),
                              page.shaderStats.fileCount + " 件 · " + page.formatBytes(page.shaderStats.totalBytes))
                    : I18n.tr("空", "Empty", "なし")
            }
            QQC2.Button {
                text: I18n.tr("清空着色器缓存", "Clear shader cache", "シェーダーキャッシュを消去")
                icon.name: "edit-clear"
                enabled: page.shaderStats.fileCount > 0
                onClicked: {
                    const removed = Maintenance.clearShaderCache()
                    page.shaderStats = Maintenance.shaderCacheStats()
                    applicationWindow().showMessage(
                        I18n.tr("已清空 " + removed + " 项着色器缓存",
                                "Cleared " + removed + " cached shader(s)",
                                "シェーダーキャッシュを " + removed + " 件削除しました"))
                }
            }
        }

        Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: I18n.tr("环境", "Environment", "環境") }
        QQC2.Label { Kirigami.FormData.label: I18n.tr("数据目录", "Data root", "データルート"); text: AppInfo.dataRoot }
        QQC2.Label { Kirigami.FormData.label: I18n.tr("资源目录", "Asset dir", "アセット"); text: AppInfo.assetDir || "—" }
        Repeater {
            model: ["system3", "xsystem35", "xsystem4"]
            delegate: QQC2.Label {
                required property string modelData
                required property int index
                Kirigami.FormData.label: modelData
                text: Launcher.enginePath(index) || I18n.tr("未找到（设置 ALICEHUB_ENGINE_DIR）", "not found (set ALICEHUB_ENGINE_DIR)", "見つかりません（ALICEHUB_ENGINE_DIR）")
            }
        }
        QQC2.Label { Kirigami.FormData.label: "Secret Service"; text: AppInfo.keyring ? "QtKeychain" : I18n.tr("不可用", "unavailable", "利用不可") }
        QQC2.Label { Kirigami.FormData.label: I18n.tr("目录/封面", "Catalog / covers", "カタログ／カバー"); text: AppInfo.catalog + " / " + AppInfo.covers }
        QQC2.Label { Kirigami.FormData.label: "Commit"; text: AppInfo.commit }

        Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: I18n.tr("启动计划（试运行）", "Launch plan (dry run)", "起動計画（ドライラン）") }
        QQC2.ComboBox { id: gameBox; Kirigami.FormData.label: I18n.tr("游戏", "Game", "ゲーム"); model: page.games; textRole: "title"; implicitWidth: Kirigami.Units.gridUnit * 18 }
        QQC2.Label { Kirigami.FormData.label: I18n.tr("结果", "Result", "結果"); text: page.plan.error || "OK"; color: page.plan.error ? Kirigami.Theme.negativeTextColor : Kirigami.Theme.positiveTextColor }
        QQC2.TextArea {
            Kirigami.FormData.label: "argv"
            readOnly: true; wrapMode: Text.WrapAnywhere; font.family: "monospace"
            implicitWidth: Kirigami.Units.gridUnit * 28
            text: page.plan.program ? [page.plan.program].concat(page.plan.args).join("\n") : ""
        }
        QQC2.TextArea {
            Kirigami.FormData.label: I18n.tr("环境变量", "Environment", "環境変数")
            readOnly: true; wrapMode: Text.WrapAnywhere; font.family: "monospace"
            implicitWidth: Kirigami.Units.gridUnit * 28
            text: page.plan.env ? Object.keys(page.plan.env).filter(k => k.startsWith("ALICEHUB_") || k.startsWith("SDL_") || k.startsWith("XSYSTEM")).sort().map(k => k + "=" + page.plan.env[k]).join("\n") : ""
            visible: text.length > 0
        }

        Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: I18n.tr("诊断", "Diagnostics", "診断") }
        RowLayout {
            Kirigami.FormData.label: I18n.tr("诊断包", "Diagnostic bundle", "診断パッケージ")
            QQC2.Button { text: I18n.tr("导出 .zip…", "Export .zip…", ".zip を書き出す…"); icon.name: "document-export"; onClicked: page.openDialog("export") }
            QQC2.Label { opacity: 0.7; text: I18n.tr("含环境、脱敏设置与日志（不含密码/密钥）", "environment, sanitized settings and logs (no passwords or keys)", "環境・匿名化した設定とログ（パスワード・キーなし）") }
        }
        RowLayout {
            Kirigami.FormData.label: I18n.tr("日志", "Logs", "ログ")
            QQC2.Button { text: I18n.tr("打开日志目录", "Open log folder", "ログフォルダーを開く"); icon.name: "folder-open"; onClicked: Launcher.openFolder(AppInfo.dataRoot + "/logs") }
        }
        QQC2.TextArea {
            Kirigami.FormData.label: I18n.tr("环境报告", "Environment report", "環境レポート")
            readOnly: true; wrapMode: Text.WrapAnywhere; font.family: "monospace"
            implicitWidth: Kirigami.Units.gridUnit * 28
            text: Maintenance.environmentReport()
        }
    }

    function openDialog(name) { if (name === "export") exportDialog.open() }
    FileDialog {
        id: exportDialog
        fileMode: FileDialog.SaveFile
        defaultSuffix: "zip"
        nameFilters: ["ZIP (*.zip)"]
        currentFile: "file://" + AppInfo.dataRoot + "/alicehub-diagnostics.zip"
        onAccepted: {
            const path = decodeURIComponent(selectedFile.toString().replace(/^file:\/\//, ""))
            const err = Maintenance.exportDiagnostics(path)
            applicationWindow().showMessage(err || I18n.tr("已导出：", "Exported: ", "書き出しました：") + path)
        }
    }
}
