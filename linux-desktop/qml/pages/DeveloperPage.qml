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
    property int rev: 0
    property var games: Library.all()
    readonly property var fpsValues: [0, 30, 60, 90, 120, 144]
    readonly property var saveFormats: ["rsm", "json"]
    property var plan: rev >= 0 && games.length > 0 && gameBox.currentIndex >= 0 ? Launcher.preview(games[gameBox.currentIndex].engine, games[gameBox.currentIndex].name) : ({})
    property var shaderStats: Maintenance.shaderCacheStats()
    function formatBytes(b) {
        if (b >= 1048576) return (b / 1048576).toFixed(1) + " MiB"
        if (b >= 1024) return (b / 1024).toFixed(1) + " KiB"
        return Math.round(b) + " B"
    }
    function syncDevControls() {
        devFpsBox.currentIndex = Math.max(0, fpsValues.indexOf(Prefs.targetFps))
        devFullLogBox.checked = Prefs.devFullLog
        devSdlBox.checked = Prefs.devSdlVerbose
        devGlesBox.checked = Prefs.devGlesDebug
        devResumeBox.checked = Prefs.devResumeTrace
        devFboBox.checked = Prefs.devForceRgbaFbo
        devEchoBox.checked = Prefs.devSys4Echo
        devSaveFmtBox.currentIndex = Math.max(0, saveFormats.indexOf(Prefs.devSys4SaveFormat))
        devLogLvBox.currentIndex = Math.max(0, Math.min(5, Prefs.devSys35LogLevel))
        if (!devExtraField.activeFocus) devExtraField.text = Prefs.devExtraArgs
    }
    Connections { target: Prefs; function onChanged() { page.rev++; page.syncDevControls() } }
    Connections { target: Maintenance; function onChanged() { page.shaderStats = Maintenance.shaderCacheStats() } }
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
        Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: I18n.tr("引擎与日志覆盖", "Engine & logging overrides", "エンジン・ログ上書き") }
        QQC2.ComboBox {
            id: devFpsBox
            Kirigami.FormData.label: I18n.tr("目标帧率", "Target FPS", "目標 FPS")
            model: [I18n.tr("自动", "Auto", "自動"), "30", "60", "90", "120", "144"]
            currentIndex: Math.max(0, page.fpsValues.indexOf(Prefs.targetFps))
            onActivated: Prefs.targetFps = page.fpsValues[currentIndex]
        }
        QQC2.CheckBox {
            id: devFullLogBox
            Kirigami.FormData.label: I18n.tr("完整调试日志", "Full debug log", "詳細デバッグログ")
            text: I18n.tr("写入 logs/full_debug.log（含详细日志）", "Write logs/full_debug.log (verbose)", "logs/full_debug.log に詳細ログを出力")
            checked: Prefs.devFullLog
            onToggled: Prefs.devFullLog = checked
        }
        QQC2.CheckBox {
            id: devSdlBox
            Kirigami.FormData.label: "SDL"
            text: I18n.tr("SDL 详细日志 (ALICEHUB_SDL_VERBOSE)", "SDL verbose logging (ALICEHUB_SDL_VERBOSE)", "SDL 詳細ログ (ALICEHUB_SDL_VERBOSE)")
            checked: Prefs.devSdlVerbose
            onToggled: Prefs.devSdlVerbose = checked
        }
        QQC2.CheckBox {
            id: devGlesBox
            Kirigami.FormData.label: "GLES"
            text: I18n.tr("OpenGL ES 调试日志 (ALICEHUB_GLES_DEBUG)", "OpenGL ES debug logging (ALICEHUB_GLES_DEBUG)", "OpenGL ES デバッグログ (ALICEHUB_GLES_DEBUG)")
            checked: Prefs.devGlesDebug
            onToggled: Prefs.devGlesDebug = checked
        }
        QQC2.CheckBox {
            id: devResumeBox
            Kirigami.FormData.label: I18n.tr("恢复追踪", "Resume trace", "復帰トレース")
            text: I18n.tr("记录渲染上下文恢复追踪 (ALICEHUB_RESUME_TRACE)", "Trace renderer resume events (ALICEHUB_RESUME_TRACE)", "レンダラー復帰をトレース (ALICEHUB_RESUME_TRACE)")
            checked: Prefs.devResumeTrace
            onToggled: Prefs.devResumeTrace = checked
        }
        QQC2.CheckBox {
            id: devFboBox
            Kirigami.FormData.label: "FBO"
            text: I18n.tr("强制 RGBA 帧缓冲 (ALICEHUB_FORCE_RGBA_FBO)", "Force RGBA FBO (ALICEHUB_FORCE_RGBA_FBO)", "RGBA FBO を強制 (ALICEHUB_FORCE_RGBA_FBO)")
            checked: Prefs.devForceRgbaFbo
            onToggled: Prefs.devForceRgbaFbo = checked
        }
        QQC2.CheckBox {
            id: devEchoBox
            Kirigami.FormData.label: "System 4"
            text: I18n.tr("在控制台回显游戏文本 (--echo-message)", "Echo in-game messages (--echo-message)", "ゲーム内メッセージを出力 (--echo-message)")
            checked: Prefs.devSys4Echo
            onToggled: Prefs.devSys4Echo = checked
        }
        QQC2.ComboBox {
            id: devSaveFmtBox
            Kirigami.FormData.label: I18n.tr("System 4 存档格式", "System 4 save format", "System 4 セーブ形式")
            model: ["rsm", "json"]
            currentIndex: Math.max(0, page.saveFormats.indexOf(Prefs.devSys4SaveFormat))
            onActivated: Prefs.devSys4SaveFormat = page.saveFormats[currentIndex]
        }
        QQC2.ComboBox {
            id: devLogLvBox
            Kirigami.FormData.label: I18n.tr("System 3.5 日志级别", "System 3.5 log level", "System 3.5 ログレベル")
            model: [
                I18n.tr("0 · 默认", "0 · Default", "0 · 既定"),
                I18n.tr("1 · 错误 (-debuglv 1)", "1 · Error (-debuglv 1)", "1 · エラー (-debuglv 1)"),
                I18n.tr("2 · 警告 (-debuglv 2)", "2 · Warning (-debuglv 2)", "2 · 警告 (-debuglv 2)"),
                I18n.tr("3 · 信息 (-debuglv 3)", "3 · Info (-debuglv 3)", "3 · 情報 (-debuglv 3)"),
                I18n.tr("4 · 调试 (-debuglv 4)", "4 · Debug (-debuglv 4)", "4 · デバッグ (-debuglv 4)"),
                I18n.tr("5 · 详尽 (-debuglv 5)", "5 · Verbose (-debuglv 5)", "5 · 詳細 (-debuglv 5)")
            ]
            currentIndex: Math.max(0, Math.min(5, Prefs.devSys35LogLevel))
            onActivated: Prefs.devSys35LogLevel = currentIndex
        }
        QQC2.TextField {
            id: devExtraField
            Kirigami.FormData.label: I18n.tr("额外命令行参数", "Extra engine args", "追加コマンド引数")
            implicitWidth: Kirigami.Units.gridUnit * 24
            text: Prefs.devExtraArgs
            placeholderText: I18n.tr("按空格/引号拆分传给引擎", "Space/quote-delimited args passed to engine", "スペース・引用符区切りでエンジンに渡す引数")
            onEditingFinished: Prefs.devExtraArgs = text
        }
        RowLayout {
            Kirigami.FormData.label: I18n.tr("维护操作", "Maintenance", "メンテナンス")
            QQC2.Button {
                text: I18n.tr("终止所有运行中的引擎", "Terminate all running engines", "実行中のエンジンをすべて終了")
                icon.name: "media-playback-stop"
                enabled: Launcher.running.length > 0
                onClicked: {
                    Launcher.stopAll()
                    applicationWindow().showMessage(I18n.tr("已终止所有运行中的引擎", "Terminated all running engines", "実行中のエンジンをすべて終了しました"))
                }
            }
            QQC2.Button {
                text: I18n.tr("恢复开发者默认设置", "Reset developer settings", "開発者設定をリセット")
                icon.name: "edit-reset"
                onClicked: {
                    Prefs.resetDeveloperSettings()
                    devExtraField.text = ""
                    page.syncDevControls()
                    applicationWindow().showMessage(I18n.tr("开发者设置已恢复默认", "Developer settings reset to defaults", "開発者設定を既定に戻しました"))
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
            text: page.plan.env && page.plan.env.length ? page.plan.env.join("\n") : ""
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
