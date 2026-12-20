import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import QtQuick.Dialogs
import org.alicehub.app

// Windows SettingsPage sections: general, display & audio, storage, online, WebDAV, updates, about.
Kirigami.ScrollablePage {
    id: page
    title: I18n.tr("设置", "Settings", "設定")
    Kirigami.FormLayout {
        Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: I18n.tr("常规", "General", "一般") }
        QQC2.ComboBox {
            Kirigami.FormData.label: I18n.tr("界面语言", "Language", "表示言語")
            model: [{k:"auto",t:"Auto"},{k:"zh",t:"简体中文"},{k:"en",t:"English"},{k:"ja",t:"日本語"}]
            textRole: "t"; valueRole: "k"
            Component.onCompleted: currentIndex = indexOfValue(Prefs.language)
            onActivated: Prefs.language = currentValue
        }
        QQC2.ComboBox {
            Kirigami.FormData.label: I18n.tr("主题", "Theme", "テーマ")
            model: [{k:"system",t:I18n.tr("跟随系统","Follow system","システム")},{k:"light",t:I18n.tr("浅色","Light","ライト")},{k:"dark",t:I18n.tr("深色","Dark","ダーク")}]
            textRole: "t"; valueRole: "k"; Component.onCompleted: currentIndex = indexOfValue(Prefs.theme)
            onActivated: Prefs.theme = currentValue
        }
        QQC2.CheckBox { Kirigami.FormData.label: I18n.tr("系统托盘", "System tray", "システムトレイ"); text: I18n.tr("关闭窗口时最小化到托盘", "Close to tray", "閉じるとトレイに最小化"); checked: Prefs.closeToTray; onToggled: Prefs.closeToTray = checked }

        Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: I18n.tr("显示与音频（全局默认）", "Display & audio (global default)", "表示とオーディオ（全体既定）") }
        QQC2.CheckBox { Kirigami.FormData.label: I18n.tr("全屏启动", "Fullscreen", "フルスクリーン"); checked: Prefs.fullscreen; onToggled: Prefs.fullscreen = checked }
        QQC2.ComboBox { Kirigami.FormData.label: I18n.tr("目标帧率", "Target FPS", "目標 FPS")
            readonly property var fpsValues: [0, 30, 60, 90, 120, 144]
            model: [I18n.tr("自动", "Auto", "自動"), "30", "60", "90", "120", "144"]
            currentIndex: Math.max(0, fpsValues.indexOf(Prefs.targetFps)); onActivated: Prefs.targetFps = fpsValues[currentIndex] }
        QQC2.ComboBox { Kirigami.FormData.label: I18n.tr("垂直同步", "VSync", "垂直同期"); model: ["auto", "on", "off"]; currentIndex: Math.max(0, model.indexOf(Prefs.vsyncMode)); onActivated: Prefs.vsyncMode = currentText }
        QQC2.ComboBox { Kirigami.FormData.label: I18n.tr("2D 渲染器", "2D renderer", "2D レンダラー"); model: ["auto", "opengl", "opengles2", "software"]; currentIndex: Math.max(0, model.indexOf(Prefs.renderer2D)); onActivated: Prefs.renderer2D = currentText }
        QQC2.ComboBox { Kirigami.FormData.label: I18n.tr("音频驱动", "Audio driver", "オーディオドライバー"); model: ["auto", "pipewire", "pulseaudio", "alsa", "jack", "dummy"]; currentIndex: Math.max(0, model.indexOf(Prefs.audioDriver)); onActivated: Prefs.audioDriver = currentText }
        QQC2.CheckBox { text: I18n.tr("无可用音频设备时自动静音运行（dummy）", "Fall back to silent (dummy) audio when no device works", "出力デバイスがない場合は無音（dummy）で起動"); checked: Prefs.autoFallbackToDummyAudio; onToggled: Prefs.autoFallbackToDummyAudio = checked }
        QQC2.ComboBox { Kirigami.FormData.label: "MIDI"; model: [{k:"auto",t:I18n.tr("自动","Auto","自動")},{k:"soundfont",t:"SoundFont"},{k:"disabled",t:I18n.tr("关闭","Off","オフ")}]
            textRole: "t"; valueRole: "k"; Component.onCompleted: currentIndex = indexOfValue(Prefs.midiMode); onActivated: Prefs.midiMode = currentValue }
        RowLayout {
            Kirigami.FormData.label: "SoundFont (.sf2)"
            QQC2.TextField { id: sf2; text: Prefs.customSoundFontPath; placeholderText: I18n.tr("引擎内置", "Engine default", "エンジン既定"); implicitWidth: Kirigami.Units.gridUnit * 16; onEditingFinished: Prefs.customSoundFontPath = text }
            QQC2.Button { icon.name: "document-open"; onClicked: sfPicker.open() }
        }
        RowLayout {
            Kirigami.FormData.label: I18n.tr("音频诊断", "Audio check", "オーディオ確認")
            QQC2.Button { text: I18n.tr("检测输出设备", "Probe output", "出力を確認"); icon.name: "audio-card"; onClicked: { const a = Maintenance.audioProbe(Prefs.audioDriver); audioResult.text = (a.canOpen ? "✓ " : "✗ ") + a.current + " · " + (a.devices || []).join(", ") + (a.error ? " · " + a.error : "") } }
            QQC2.Label { id: audioResult; Layout.maximumWidth: Kirigami.Units.gridUnit * 18; elide: Text.ElideRight }
        }
        QQC2.CheckBox { Kirigami.FormData.label: I18n.tr("性能浮窗", "Performance overlay", "パフォーマンス表示"); text: I18n.tr("游戏运行时显示 FPS / 帧时间", "Show FPS / frame time while playing", "プレイ中に FPS／フレーム時間を表示"); checked: Prefs.perfOverlay; onToggled: Prefs.perfOverlay = checked }

        Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: I18n.tr("隐私与快捷键", "Privacy & shortcuts", "プライバシーとショートカット") }
        RowLayout {
            Kirigami.FormData.label: I18n.tr("隐私模式快捷键", "Privacy hotkey", "プライバシーキー")
            QQC2.Button { id: keyButton; property bool capturing: false; checkable: true; checked: capturing
                text: capturing ? I18n.tr("请按下组合键…", "Press keys…", "キーを押してください…") : (Shortcuts.sequence || I18n.tr("未设置", "Not set", "未設定"))
                onClicked: { capturing = !capturing; if (capturing) forceActiveFocus() }
                Keys.onPressed: (ev) => {
                    if (!capturing) return
                    ev.accepted = true
                    if ([Qt.Key_Control, Qt.Key_Shift, Qt.Key_Alt, Qt.Key_Meta].indexOf(ev.key) >= 0) return
                    if (ev.key === Qt.Key_Escape) { capturing = false; return }
                    const mods = (ev.modifiers & Qt.ControlModifier ? "Ctrl+" : "") + (ev.modifiers & Qt.AltModifier ? "Alt+" : "") + (ev.modifiers & Qt.ShiftModifier ? "Shift+" : "") + (ev.modifiers & Qt.MetaModifier ? "Meta+" : "")
                    const name = ev.key >= Qt.Key_F1 && ev.key <= Qt.Key_F35 ? "F" + (ev.key - Qt.Key_F1 + 1) : (ev.text || "").toUpperCase()
                    if (name.length) Shortcuts.setSequence(mods + name)
                    capturing = false
                } }
            QQC2.Button { icon.name: "edit-clear"; QQC2.ToolTip.text: I18n.tr("清除", "Clear", "削除"); QQC2.ToolTip.visible: hovered; onClicked: Shortcuts.setSequence("") }
        }
        QQC2.Label { opacity: 0.7; wrapMode: Text.Wrap; Layout.maximumWidth: Kirigami.Units.gridUnit * 24
            text: Shortcuts.globalAvailable ? I18n.tr("通过 KDE 全局快捷键注册，任意窗口下可用：隐藏并暂停所有游戏。", "Registered with KDE global shortcuts (works from any window): hides and pauses all games.", "KDE グローバルショートカットに登録済み（どのウィンドウからでも有効）：全ゲームを隠して一時停止。")
                                            : I18n.tr("当前桌面不提供全局快捷键，仅在 AliceHub 窗口内有效；也可用托盘菜单或底栏按钮。", "This desktop has no global-shortcut service; the key works inside AliceHub only (or use the tray / footer button).", "グローバルショートカットが使えない環境のため、AliceHub ウィンドウ内でのみ有効です（トレイ／下部ボタンも可）。") }
        QQC2.Button { Kirigami.FormData.label: I18n.tr("手柄", "Controller", "コントローラー"); text: I18n.tr("全局按键映射…", "Global controller mapping…", "全体のボタン設定…"); icon.name: "input-gamepad"
            onClicked: applicationWindow().openSub("input", { game: null }) }
        QQC2.Button { Kirigami.FormData.label: I18n.tr("翻译", "Translation", "翻訳"); text: I18n.tr("实时翻译设置…", "Live translation settings…", "リアルタイム翻訳の設定…"); icon.name: "translate"
            onClicked: applicationWindow().openSub("translation", { game: null }) }

        Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: I18n.tr("游戏字体", "Game fonts", "ゲームフォント") }
        Repeater {
            model: Maintenance.fonts
            RowLayout {
                required property string modelData
                QQC2.Label { text: modelData; Layout.preferredWidth: Kirigami.Units.gridUnit * 16; elide: Text.ElideMiddle }
                QQC2.Button { icon.name: "edit-delete"; onClicked: Maintenance.deleteFont(modelData) }
            }
        }
        QQC2.Button { text: I18n.tr("导入字体（TTF/OTF/TTC）…", "Import font (TTF/OTF/TTC)…", "フォントを追加（TTF/OTF/TTC）…"); icon.name: "font"; onClicked: fontPicker.open() }

        Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: I18n.tr("存储", "Storage", "ストレージ") }
        QQC2.Label { Kirigami.FormData.label: I18n.tr("数据目录", "Data folder", "データフォルダー"); text: Prefs.dataRoot; elide: Text.ElideMiddle; Layout.maximumWidth: Kirigami.Units.gridUnit * 26 }
        QQC2.Button { text: I18n.tr("在文件管理器中打开", "Show in file manager", "ファイルマネージャーで開く"); icon.name: "folder-open"; onClicked: Launcher.openFolder(Prefs.dataRoot) }
        QQC2.Label { Kirigami.FormData.label: I18n.tr("待生效位置", "Pending location", "変更予定"); visible: Maintenance.pendingRoot.length > 0 && Maintenance.pendingRoot !== Prefs.dataRoot
            text: Maintenance.pendingRoot + I18n.tr("（重启后生效）", " (after restart)", "（再起動後に反映）"); elide: Text.ElideMiddle; Layout.maximumWidth: Kirigami.Units.gridUnit * 26 }
        RowLayout {
            QQC2.Button { text: I18n.tr("迁移数据目录…", "Move data folder…", "データフォルダーを移動…"); icon.name: "folder-move"; enabled: !Maintenance.busy && Launcher.running.length === 0 && Launcher.syncing.length === 0 && Launcher.locked.length === 0 && Downloads.activeCount === 0; onClicked: page.openDialog("migrate") }
            QQC2.Button { text: I18n.tr("恢复默认位置", "Use default location", "既定の場所に戻す"); enabled: Maintenance.pendingRoot.length > 0; onClicked: applicationWindow().showMessage(Maintenance.resetStorageLocation() || I18n.tr("重启后生效", "Takes effect after restart", "再起動後に反映")) }
        }
        RowLayout {
            Kirigami.FormData.label: I18n.tr("缓存", "Cache", "キャッシュ")
            QQC2.Label { id: cacheInfo; readonly property var c: Maintenance.cacheStats
                text: Maintenance.scanningCache
                    ? I18n.tr("正在统计缓存…", "Calculating cache…", "キャッシュを集計中…")
                    : ((c.totalBytes / 1048576).toFixed(1) + " MiB · " + I18n.tr("在线 ", "online ", "オンライン ") + (c.onlineBytes / 1048576).toFixed(1) + " · " + I18n.tr("翻译 ", "translation ", "翻訳 ") + (c.translationBytes / 1048576).toFixed(1) + " · " + I18n.tr("临时 ", "temp ", "一時 ") + (c.tempBytes / 1048576).toFixed(1)) }
            QQC2.Button { text: I18n.tr("清理…", "Clean…", "削除…"); icon.name: "edit-clear-all"; enabled: !Maintenance.scanningCache && cacheInfo.c.totalBytes > 0 && !Maintenance.busy; onClicked: page.openDialog("cache") }
        }
        QQC2.Label { visible: Maintenance.busy || Maintenance.status.length > 0; text: Maintenance.status; wrapMode: Text.Wrap; Layout.maximumWidth: Kirigami.Units.gridUnit * 24 }

        Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: I18n.tr("在线功能", "Online", "オンライン") }
        QQC2.CheckBox { Kirigami.FormData.label: I18n.tr("在线商店/下载", "Online store & downloads", "オンラインストア／ダウンロード"); text: I18n.tr("启用（需先同意使用条款）", "Enable (requires accepting the terms)", "有効化（利用規約への同意が必要）")
            checked: Prefs.onlineFeaturesEnabled
            onToggled: { if (checked) { termsDialog.open(); checked = Qt.binding(() => Prefs.onlineFeaturesEnabled) } else Prefs.onlineFeaturesEnabled = false } }
        QQC2.CheckBox { Kirigami.FormData.label: I18n.tr("更新", "Updates", "更新"); text: I18n.tr("自动检查更新", "Check for updates automatically", "自動で更新を確認"); checked: Prefs.autoCheckUpdates; onToggled: Prefs.autoCheckUpdates = checked }
        RowLayout {
            QQC2.Button { text: I18n.tr("立即检查", "Check now", "今すぐ確認"); icon.name: "update-none"; enabled: !Updater.checking && Prefs.onlineFeaturesEnabled; onClicked: Updater.check() }
            QQC2.Label { text: Updater.status; opacity: 0.8 }
            QQC2.Button { visible: Updater.updateAvailable; text: I18n.tr("查看发布", "View release", "リリースを見る"); icon.name: "internet-services"; onClicked: Qt.openUrlExternally(Updater.releaseUrl) }
        }
        RowLayout {
            visible: Updater.updateAvailable
            QQC2.Button { visible: Updater.canDownload; text: I18n.tr("下载并校验 Flatpak 包", "Download & verify Flatpak bundle", "Flatpak バンドルをダウンロードして検証"); icon.name: "download"; enabled: !Updater.downloading; onClicked: Updater.downloadUpdate("") }
            QQC2.ProgressBar { visible: Updater.downloading; from: 0; to: 1; value: Updater.downloadProgress }
            QQC2.Button { visible: Updater.downloadedPath.length > 0; text: I18n.tr("打开所在文件夹", "Show file", "フォルダーを開く"); icon.name: "folder-open"; onClicked: Launcher.openFolder(Updater.downloadedPath.substring(0, Updater.downloadedPath.lastIndexOf("/"))) }
            QQC2.Label { visible: !Updater.canDownload; opacity: 0.75; text: I18n.tr("Flatpak 版请从发布页下载新的 .flatpak 包，用 flatpak install --user 安装。", "In Flatpak, download the new .flatpak bundle from the release page and install it with flatpak install --user.", "Flatpak 版はリリースページから新しい .flatpak をダウンロードし、flatpak install --user でインストールしてください。") }
        }

        Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: I18n.tr("WebDAV 存档同步", "WebDAV save sync", "WebDAV セーブ同期") }
        QQC2.CheckBox { id: davEnabled; Kirigami.FormData.label: I18n.tr("启用", "Enabled", "有効"); checked: !!WebDav.config.enabled }
        QQC2.CheckBox { id: davAuto; Kirigami.FormData.label: I18n.tr("自动同步", "Auto sync", "自動同期"); text: I18n.tr("启动前拉取，退出后上传", "Pull before launch, push after exit", "起動前に取得、終了後にアップロード"); checked: !!WebDav.config.autoSync }
        QQC2.TextField { id: davUrl; Kirigami.FormData.label: I18n.tr("服务器地址", "Server URL", "サーバー URL"); placeholderText: "https://dav.example.com/remote.php/dav/files/me"; text: WebDav.config.serverUrl || ""; implicitWidth: Kirigami.Units.gridUnit * 22 }
        QQC2.TextField { id: davUser; Kirigami.FormData.label: I18n.tr("用户名", "Username", "ユーザー名"); text: WebDav.config.username || ""; implicitWidth: Kirigami.Units.gridUnit * 14 }
        Kirigami.PasswordField { id: davPass; Kirigami.FormData.label: I18n.tr("密码", "Password", "パスワード"); implicitWidth: Kirigami.Units.gridUnit * 14
            placeholderText: WebDav.hasPassword ? I18n.tr("已保存在密钥环中", "Stored in keyring", "キーリングに保存済み") : "" }
        QQC2.TextField { id: davPath; Kirigami.FormData.label: I18n.tr("远程目录", "Remote folder", "リモートフォルダー"); text: WebDav.config.remotePath || "/AliceHub/Saves"; implicitWidth: Kirigami.Units.gridUnit * 14 }
        QQC2.Label {
            visible: !WebDav.keyringAvailable
            text: I18n.tr("未检测到 Secret Service（KWallet / GNOME Keyring），密码只保留到本次退出。", "No Secret Service (KWallet / GNOME Keyring) found; the password is kept for this session only.", "Secret Service が見つかりません。パスワードはこのセッションのみ保持されます。")
            wrapMode: Text.Wrap; Layout.maximumWidth: Kirigami.Units.gridUnit * 24; opacity: 0.75
        }
        RowLayout {
            QQC2.Button {
                text: I18n.tr("保存", "Save", "保存"); icon.name: "document-save"
                onClicked: {
                    const e = WebDav.save({ enabled: davEnabled.checked, autoSync: davAuto.checked, serverUrl: davUrl.text, username: davUser.text, remotePath: davPath.text })
                    if (!e && davPass.text.length > 0) { WebDav.setPassword(davPass.text); davPass.text = "" }
                    applicationWindow().showMessage(e || I18n.tr("已保存", "Saved", "保存しました"))
                }
            }
            QQC2.Button { text: I18n.tr("测试连接", "Test connection", "接続テスト"); icon.name: "network-connect"; enabled: !WebDav.busy && davUrl.text.length > 0; onClicked: WebDav.test() }
            QQC2.Button { text: I18n.tr("立即同步", "Sync now", "今すぐ同期"); icon.name: "folder-sync"; enabled: !WebDav.busy && !!WebDav.config.serverUrl && Launcher.running.length === 0 && Launcher.syncing.length === 0 && Launcher.locked.length === 0; onClicked: WebDav.syncNow(false) }
            QQC2.BusyIndicator { running: WebDav.busy; visible: running; implicitHeight: Kirigami.Units.iconSizes.medium }
        }
        QQC2.Label { visible: WebDav.status.length > 0; text: WebDav.status; wrapMode: Text.Wrap; Layout.maximumWidth: Kirigami.Units.gridUnit * 24 }

        Kirigami.Separator { Kirigami.FormData.isSection: true; Kirigami.FormData.label: I18n.tr("关于", "About", "情報") }
        QQC2.Label { text: "AliceHub Linux (Qt 6 / Kirigami) " + AppInfo.version + " · " + String(AppInfo.commit).substring(0, 7) }
        QQC2.Button { text: I18n.tr("重新运行新手引导", "Run the welcome wizard again", "初回ガイドを再表示"); icon.name: "help-hint"; onClicked: applicationWindow().showOnboarding() }
    }

    // Dialogs reachable from --view (screenshots) and buttons above.
    Component.onCompleted: Maintenance.scanCacheAsync()
    function openDialog(name) {
        if (name === "migrate") { migrateTarget.text = ""; migrateValidateTimer.stop(); Maintenance.validateTargetAsync(""); migrateDialog.open() }
        else if (name === "cache") { cacheDialog.open() }
        else if (name === "terms") termsDialog.open()
    }
    Timer {
        id: migrateValidateTimer
        interval: 200
        onTriggered: Maintenance.validateTargetAsync(migrateTarget.text)
    }
    Connections { target: Maintenance; function onFinished(op, ok, message) { applicationWindow().showMessage(message); if (op !== "clearCache") Maintenance.scanCacheAsync() } }
    FileDialog { id: sfPicker; nameFilters: ["SoundFont (*.sf2 *.sf3)"]; onAccepted: Prefs.customSoundFontPath = decodeURIComponent(selectedFile.toString().replace(/^file:\/\//, "")) }
    FileDialog { id: fontPicker; nameFilters: [I18n.tr("字体", "Fonts", "フォント") + " (*.ttf *.otf *.ttc)"]
        onAccepted: { const n = Maintenance.importFont(decodeURIComponent(selectedFile.toString().replace(/^file:\/\//, ""))); applicationWindow().showMessage(n ? I18n.tr("已导入：", "Imported: ", "追加しました：") + n : I18n.tr("不是有效的字体文件", "Not a valid font file", "有効なフォントではありません")) } }
    FolderDialog { id: folderPicker; onAccepted: migrateTarget.text = decodeURIComponent(selectedFolder.toString().replace(/^file:\/\//, "")) }
    Kirigami.PromptDialog {
        id: migrateDialog
        title: I18n.tr("迁移数据目录", "Move data folder", "データフォルダーを移動")
        preferredWidth: Kirigami.Units.gridUnit * 30
        standardButtons: Kirigami.Dialog.Cancel
        ColumnLayout {
            QQC2.Label { Layout.fillWidth: true; wrapMode: Text.Wrap
                text: I18n.tr("将复制游戏、存档、设置到新位置，校验后在下次启动时切换。原目录保留，确认无误后可手动删除。",
                              "Games, saves and settings are copied to the new place and verified; AliceHub switches on the next start. The old folder is kept until you delete it.",
                              "ゲーム・セーブ・設定を新しい場所にコピーして検証し、次回起動時に切り替えます。元のフォルダーは残ります。") }
            QQC2.Label { text: I18n.tr("当前：", "Current: ", "現在：") + Prefs.dataRoot; opacity: 0.75; elide: Text.ElideMiddle; Layout.fillWidth: true }
            RowLayout { Layout.fillWidth: true
                QQC2.TextField { id: migrateTarget; Layout.fillWidth: true; placeholderText: "/mnt/games/AliceHub"
                    onTextChanged: migrateValidateTimer.restart() }
                QQC2.Button { icon.name: "document-open-folder"; onClicked: folderPicker.open() } }
            QQC2.Label { readonly property string err: migrateTarget.text ? Maintenance.targetValidationError : ""
                visible: err.length > 0; text: err; color: Kirigami.Theme.negativeTextColor; wrapMode: Text.Wrap; Layout.fillWidth: true }
        }
        customFooterActions: [ Kirigami.Action { text: I18n.tr("开始迁移", "Move", "移動を開始"); icon.name: "folder-move"
            enabled: migrateTarget.text.length > 0 && !Maintenance.validatingTarget && Maintenance.validatedTarget === migrateTarget.text && Maintenance.targetValidationError.length === 0
            onTriggered: { Maintenance.migrate(migrateTarget.text); migrateDialog.close() } } ]
    }
    Kirigami.PromptDialog {
        id: cacheDialog
        title: I18n.tr("清理缓存", "Clean cache", "キャッシュを削除")
        subtitle: I18n.tr("将删除在线目录缓存、翻译缓存与临时文件（%1 MiB，%2 个文件）。游戏与存档不受影响。", "Deletes the online catalog cache, translation cache and temporary files (%1 MiB, %2 files). Games and saves are not touched.",
                          "オンラインカタログ・翻訳キャッシュ・一時ファイル（%1 MiB、%2 ファイル）を削除します。ゲームとセーブは削除されません。").arg((cacheInfo.c.totalBytes / 1048576).toFixed(1)).arg(cacheInfo.c.files)
        standardButtons: Kirigami.Dialog.Ok | Kirigami.Dialog.Cancel
        onAccepted: Maintenance.clearCacheAsync()
    }
    Kirigami.PromptDialog {
        id: termsDialog
        title: I18n.tr("在线下载使用条款", "Online download terms", "オンラインダウンロード利用規約")
        preferredWidth: Kirigami.Units.gridUnit * 34
        standardButtons: Kirigami.Dialog.Cancel
        QQC2.ScrollView {
            implicitHeight: Kirigami.Units.gridUnit * 18
            QQC2.Label { text: AppInfo.terms || ""; wrapMode: Text.Wrap; width: Kirigami.Units.gridUnit * 32; textFormat: Text.MarkdownText }
        }
        customFooterActions: [ Kirigami.Action { text: I18n.tr("同意并启用", "Agree & enable", "同意して有効化"); icon.name: "dialog-ok"; onTriggered: { Prefs.onlineFeaturesEnabled = true; termsDialog.close() } } ]
    }
}
