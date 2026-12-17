import { promptAction, router } from '@kit.ArkUI';
import {
  ALICEHUB_REPO_URL,
  AppLanguage,
  cloneGlobalSettings,
  createDefaultGlobalSettings,
  GlobalSettings,
  UpdateCheckResult,
  UpdateReleaseInfo
} from '../model/Types';
import { formatBytes, getThemePalette, ThemePalette } from '../model/Theme';
import { SettingsService } from '../services/SettingsService';
import { GameStorageService } from '../services/GameStorageService';
import { AiTranslateService } from '../services/AiTranslateService';
import { UpdateCheckService } from '../services/UpdateCheckService';
import { OfficialStoreService } from '../services/OfficialStoreService';
import { DisclaimerDialog } from '../components/DisclaimerDialog';

interface LanguageOption {
  key: AppLanguage;
  label: string;
}

const LANGUAGE_OPTIONS: LanguageOption[] = [
  { key: 'system', label: '跟随系统' },
  { key: 'zh', label: '简体中文' },
  { key: 'en', label: 'English' },
  { key: 'ja', label: '日本語' }
];

const OPEN_SOURCE_LICENSES_TEXT: string =
  'AliceHub HarmonyOS NEXT 版基于以下开源项目构建：\n\n' +
  '• xsystem4 — GNU General Public License v2.0+\n' +
  '• xsystem35 — GNU General Public License v2.0+\n' +
  '• system3-sdl2 — MIT License\n' +
  '• SDL3 (OpenHarmony Port) — zlib License\n' +
  '• libarchive — BSD 2-Clause License\n' +
  '• FreeType / HarfBuzz / libwebp / libpng / libjpeg-turbo / zlib — 各自开源协议\n\n' +
  '完整开源源码与第三方许可证文本请访问项目 GitHub 仓库。';

const HARMONYOS_INSTALL_GUIDE_TEXT: string =
  'HarmonyOS NEXT 自签名与开发者模式安装说明：\n\n' +
  '1. 开启开发者模式：在手机「设置 → 关于本机」连续点击软件版本 7 次，然后在「设置 → 系统 → 开发者选项」中开启「USB 调试」。\n' +
  '2. 使用 DevEco Studio 自动签名：导入 ohos 目录，登录华为开发者账号，在 File → Project Structure → Signing Configs 勾选「Automatically generate signature」。\n' +
  '3. 命令行签名安装：使用官方签名工具对未签名 HAP (entry-default-unsigned.hap) 完成调试签名后，连接电脑执行：\n' +
  '   hdc install entry-default-signed.hap\n' +
  '4. 游戏导入路径：应用沙箱位于应用私有目录，可直接通过首页右下角「+」使用系统文件选择器导入 ZIP/7z/RAR/ISO 或本地目录。';

@Entry
@Component
struct SettingsPage {
  @StorageProp('alicehub_color_mode') colorMode: number = 0;

  @State private settings: GlobalSettings = createDefaultGlobalSettings();
  @State private testingAi: boolean = false;
  @State private aiTestResult: string = '';

  @State private checkingUpdate: boolean = false;
  @State private updateStatusText: string = '';
  @State private latestRelease: UpdateReleaseInfo | null = null;

  @State private gamesSizeBytes: number = 0;
  @State private savesSizeBytes: number = 0;
  @State private cacheSizeBytes: number = 0;

  @State private showLicenses: boolean = false;
  @State private showHarmonyGuide: boolean = false;

  private disclaimerController: CustomDialogController | null = null;

  private palette(): ThemePalette {
    return getThemePalette(this.colorMode);
  }

  aboutToAppear(): void {
    this.reloadData();
  }

  onPageShow(): void {
    this.reloadData();
  }

  private reloadData(): void {
    SettingsService.getInstance().ensureInit();
    this.settings = SettingsService.getInstance().getGlobalSettings();
    this.refreshStorageStats();
  }

  private refreshStorageStats(): void {
    try {
      this.gamesSizeBytes = GameStorageService.getInstance().getTotalGamesSizeBytes();
      this.savesSizeBytes = GameStorageService.getInstance().getTotalSavesSizeBytes();
    } catch (_e) {
      this.gamesSizeBytes = 0;
      this.savesSizeBytes = 0;
    }
    this.cacheSizeBytes = SettingsService.getInstance().getCacheSizeBytes();
  }

  private saveSettings(next: GlobalSettings, showToast: boolean = false): void {
    this.settings = cloneGlobalSettings(next);
    SettingsService.getInstance().saveGlobalSettings(this.settings);
    if (showToast) {
      promptAction.showToast({ message: '设置已保存' });
    }
  }

  private handleTestAiConnection(): void {
    if (this.testingAi) {
      return;
    }
    this.saveSettings(this.settings, false);
    this.testingAi = true;
    this.aiTestResult = '正在测试连接…';

    AiTranslateService.getInstance().testConnection(this.settings)
      .then((msg: string) => {
        this.testingAi = false;
        this.aiTestResult = msg;
      })
      .catch((err: Error) => {
        this.testingAi = false;
        this.aiTestResult = '失败: ' + err.message;
      });
  }

  private handleCheckUpdates(): void {
    if (this.checkingUpdate) {
      return;
    }
    this.checkingUpdate = true;
    this.updateStatusText = '正在检查 GitHub 最新版本…';
    this.latestRelease = null;

    UpdateCheckService.getInstance().checkLatestRelease()
      .then((res: UpdateCheckResult) => {
        this.checkingUpdate = false;
        if (res.status === 'update_available' && res.release !== null) {
          this.latestRelease = res.release;
          this.updateStatusText = '发现新版本: ' + res.release.tag +
            (res.release.publishedAt.length > 0 ? ' (' + res.release.publishedAt + ')' : '');
        } else if (res.status === 'up_to_date') {
          this.latestRelease = res.release;
          this.updateStatusText = '当前已是最新版本';
        } else {
          this.updateStatusText = res.errorMessage.length > 0 ? res.errorMessage : '检查更新失败';
        }
      })
      .catch((err: Error) => {
        this.checkingUpdate = false;
        this.updateStatusText = '检查更新失败: ' + err.message;
      });
  }

  private openDisclaimerDialog(): void {
    this.disclaimerController = new CustomDialogController({
      builder: DisclaimerDialog({
        colorMode: this.colorMode,
        onAgree: () => {
          const next: GlobalSettings = cloneGlobalSettings(this.settings);
          next.onlineDisclaimerAgreed = true;
          this.saveSettings(next, true);
        }
      }),
      autoCancel: true,
      customStyle: true
    });
    this.disclaimerController.open();
  }

  private handleClearCache(): void {
    SettingsService.getInstance().clearCache();
    AiTranslateService.getInstance().clearCache();
    this.refreshStorageStats();
    promptAction.showToast({ message: '下载缓存与翻译缓存已清理' });
  }

  private openUrl(url: string): void {
    OfficialStoreService.getInstance().openExternalUrl(url).catch((err: Error) => {
      promptAction.showToast({ message: '打开链接失败: ' + err.message });
    });
  }

  build() {
    Column() {
      // Top Header
      Row({ space: 10 }) {
        Button('← 返回')
          .height(34)
          .fontSize(14)
          .fontColor(this.palette().textPrimary)
          .backgroundColor(this.palette().surfaceVariant)
          .borderRadius(17)
          .padding({ left: 12, right: 14 })
          .onClick(() => {
            router.back();
          })

        Text('应用设置')
          .fontSize(18)
          .fontWeight(FontWeight.Bold)
          .fontColor(this.palette().textPrimary)
          .layoutWeight(1)
      }
      .width('100%')
      .padding({ left: 16, right: 16, top: 10, bottom: 10 })
      .backgroundColor(this.palette().background)

      Scroll() {
        Column({ space: 14 }) {
          // 1. AI Machine Translation Config
          Column({ space: 10 }) {
            Text('AI 实时机器翻译 (OpenAI 兼容接口)')
              .fontSize(15)
              .fontWeight(FontWeight.Bold)
              .fontColor(this.palette().textPrimary)
              .width('100%')

            Text('支持 DeepSeek、OpenAI、SiliconFlow、OpenRouter、Gemini OpenAI 兼容层或局域网 Ollama。')
              .fontSize(12)
              .fontColor(this.palette().textMuted)
              .width('100%')

            Column({ space: 4 }) {
              Text('API Base URL')
                .fontSize(12)
                .fontColor(this.palette().textSecondary)
                .width('100%')
              TextInput({ placeholder: 'https://api.deepseek.com/v1', text: this.settings.aiApiUrl })
                .height(40)
                .fontSize(14)
                .fontColor(this.palette().textPrimary)
                .placeholderColor(this.palette().textMuted)
                .backgroundColor(this.palette().surfaceVariant)
                .borderRadius(10)
                .padding({ left: 12, right: 12 })
                .onChange((val: string) => {
                  const next: GlobalSettings = cloneGlobalSettings(this.settings);
                  next.aiApiUrl = val;
                  this.settings = next;
                })
            }
            .width('100%')

            Column({ space: 4 }) {
              Text('API Key')
                .fontSize(12)
                .fontColor(this.palette().textSecondary)
                .width('100%')
              TextInput({ placeholder: 'sk-...', text: this.settings.aiApiKey })
                .type(InputType.Password)
                .height(40)
                .fontSize(14)
                .fontColor(this.palette().textPrimary)
                .placeholderColor(this.palette().textMuted)
                .backgroundColor(this.palette().surfaceVariant)
                .borderRadius(10)
                .padding({ left: 12, right: 12 })
                .onChange((val: string) => {
                  const next: GlobalSettings = cloneGlobalSettings(this.settings);
                  next.aiApiKey = val;
                  this.settings = next;
                })
            }
            .width('100%')

            Column({ space: 4 }) {
              Text('模型名称 (Model)')
                .fontSize(12)
                .fontColor(this.palette().textSecondary)
                .width('100%')
              TextInput({ placeholder: 'deepseek-chat', text: this.settings.aiModel })
                .height(40)
                .fontSize(14)
                .fontColor(this.palette().textPrimary)
                .placeholderColor(this.palette().textMuted)
                .backgroundColor(this.palette().surfaceVariant)
                .borderRadius(10)
                .padding({ left: 12, right: 12 })
                .onChange((val: string) => {
                  const next: GlobalSettings = cloneGlobalSettings(this.settings);
                  next.aiModel = val;
                  this.settings = next;
                })
            }
            .width('100%')

            Column({ space: 4 }) {
              Text('自定义提示词 / 术语表 (可选)')
                .fontSize(12)
                .fontColor(this.palette().textSecondary)
                .width('100%')
              TextArea({ placeholder: '例如：ランス => 兰斯，保持轻松吐槽语气…', text: this.settings.aiPrompt })
                .height(78)
                .fontSize(13)
                .fontColor(this.palette().textPrimary)
                .placeholderColor(this.palette().textMuted)
                .backgroundColor(this.palette().surfaceVariant)
                .borderRadius(10)
                .padding(10)
                .onChange((val: string) => {
                  const next: GlobalSettings = cloneGlobalSettings(this.settings);
                  next.aiPrompt = val;
                  this.settings = next;
                })
            }
            .width('100%')

            Row() {
              Column({ space: 2 }) {
                Text('对话预取加速 (Prefetch)')
                  .fontSize(14)
                  .fontColor(this.palette().textPrimary)
                Text('预先翻译即将显示的台词，降低等待延迟')
                  .fontSize(11)
                  .fontColor(this.palette().textMuted)
              }
              .layoutWeight(1)
              .alignItems(HorizontalAlign.Start)

              Toggle({ type: ToggleType.Switch, isOn: this.settings.aiPrefetch })
                .selectedColor(this.palette().accent)
                .onChange((isOn: boolean) => {
                  const next: GlobalSettings = cloneGlobalSettings(this.settings);
                  next.aiPrefetch = isOn;
                  this.saveSettings(next, false);
                })
            }
            .width('100%')

            Row({ space: 10 }) {
              Button('保存 AI 配置')
                .layoutWeight(1)
                .height(40)
                .fontSize(14)
                .fontWeight(FontWeight.Medium)
                .fontColor(this.palette().onAccent)
                .backgroundColor(this.palette().accent)
                .borderRadius(12)
                .onClick(() => {
                  this.saveSettings(this.settings, true);
                })

              Button(this.testingAi ? '测试中…' : '测试连接')
                .layoutWeight(1)
                .height(40)
                .fontSize(14)
                .fontColor(this.palette().textPrimary)
                .backgroundColor(this.palette().surfaceVariant)
                .borderRadius(12)
                .enabled(!this.testingAi)
                .onClick(() => {
                  this.handleTestAiConnection();
                })
            }
            .width('100%')

            if (this.aiTestResult.length > 0) {
              Text(this.aiTestResult)
                .fontSize(12)
                .fontColor(this.aiTestResult.startsWith('失败') ? this.palette().danger : this.palette().success)
                .width('100%')
                .padding(10)
                .borderRadius(10)
                .backgroundColor(this.aiTestResult.startsWith('失败') ? this.palette().dangerBg : this.palette().successBg)
            }
          }
          .width('100%')
          .padding(16)
          .borderRadius(16)
          .backgroundColor(this.palette().surface)
          .border({ width: 1, color: this.palette().cardBorder })

          // 2. Display & Language Preferences
          Column({ space: 12 }) {
            Text('画面与界面语言')
              .fontSize(15)
              .fontWeight(FontWeight.Bold)
              .fontColor(this.palette().textPrimary)
              .width('100%')

            Text('游戏目录标题语言')
              .fontSize(13)
              .fontColor(this.palette().textSecondary)
              .width('100%')

            Flex({ wrap: FlexWrap.Wrap }) {
              ForEach(LANGUAGE_OPTIONS, (opt: LanguageOption) => {
                Text(opt.label)
                  .fontSize(13)
                  .fontWeight(this.settings.language === opt.key ? FontWeight.Medium : FontWeight.Normal)
                  .fontColor(this.settings.language === opt.key ? this.palette().onAccent : this.palette().textSecondary)
                  .backgroundColor(this.settings.language === opt.key ? this.palette().accent : this.palette().surfaceVariant)
                  .padding({ left: 12, right: 12, top: 7, bottom: 7 })
                  .borderRadius(14)
                  .margin({ right: 8, bottom: 6 })
                  .onClick(() => {
                    const next: GlobalSettings = cloneGlobalSettings(this.settings);
                    next.language = opt.key;
                    this.saveSettings(next, true);
                  })
              }, (opt: LanguageOption) => opt.key)
            }
            .width('100%')

            Divider().color(this.palette().divider)

            Row() {
              Column({ space: 2 }) {
                Text('优先高刷新率渲染')
                  .fontSize(14)
                  .fontColor(this.palette().textPrimary)
                Text('在 90Hz / 120Hz 鸿蒙设备上尽量启用高帧率输出')
                  .fontSize(11)
                  .fontColor(this.palette().textMuted)
              }
              .layoutWeight(1)
              .alignItems(HorizontalAlign.Start)

              Toggle({ type: ToggleType.Switch, isOn: this.settings.highRefreshRate })
                .selectedColor(this.palette().accent)
                .onChange((isOn: boolean) => {
                  const next: GlobalSettings = cloneGlobalSettings(this.settings);
                  next.highRefreshRate = isOn;
                  this.saveSettings(next, false);
                })
            }
            .width('100%')
          }
          .width('100%')
          .padding(16)
          .borderRadius(16)
          .backgroundColor(this.palette().surface)
          .border({ width: 1, color: this.palette().cardBorder })

          // 3. Online Install Agreement
          Column({ space: 10 }) {
            Row() {
              Text('在线安装声明协议')
                .fontSize(15)
                .fontWeight(FontWeight.Bold)
                .fontColor(this.palette().textPrimary)
                .layoutWeight(1)

              Text(this.settings.onlineDisclaimerAgreed ? '已同意' : '未开启')
                .fontSize(12)
                .fontWeight(FontWeight.Medium)
                .fontColor(this.settings.onlineDisclaimerAgreed ? this.palette().success : this.palette().textMuted)
                .backgroundColor(this.settings.onlineDisclaimerAgreed ? this.palette().successBg : this.palette().surfaceVariant)
                .padding({ left: 8, right: 8, top: 3, bottom: 3 })
                .borderRadius(8)
            }
            .width('100%')

            Row({ space: 10 }) {
              Button('阅读完整声明')
                .layoutWeight(1)
                .height(38)
                .fontSize(13)
                .fontColor(this.palette().textPrimary)
                .backgroundColor(this.palette().surfaceVariant)
                .borderRadius(12)
                .onClick(() => {
                  this.openDisclaimerDialog();
                })

              if (this.settings.onlineDisclaimerAgreed) {
                Button('关闭在线安装')
                  .layoutWeight(1)
                  .height(38)
                  .fontSize(13)
                  .fontColor(this.palette().danger)
                  .backgroundColor(this.palette().dangerBg)
                  .borderRadius(12)
                  .onClick(() => {
                    const next: GlobalSettings = cloneGlobalSettings(this.settings);
                    next.onlineDisclaimerAgreed = false;
                    this.saveSettings(next, true);
                  })
              }
            }
            .width('100%')
          }
          .width('100%')
          .padding(16)
          .borderRadius(16)
          .backgroundColor(this.palette().surface)
          .border({ width: 1, color: this.palette().cardBorder })

          // 4. Check for Updates
          Column({ space: 10 }) {
            Row() {
              Column({ space: 2 }) {
                Text('检查更新')
                  .fontSize(15)
                  .fontWeight(FontWeight.Bold)
                  .fontColor(this.palette().textPrimary)
                Text('当前版本: AliceHub ' + UpdateCheckService.getInstance().getBuildInfo().versionName + ' (HarmonyOS NEXT)')
                  .fontSize(12)
                  .fontColor(this.palette().textMuted)
              }
              .layoutWeight(1)
              .alignItems(HorizontalAlign.Start)

              Button(this.checkingUpdate ? '检查中…' : '立即检查')
                .height(36)
                .fontSize(13)
                .fontColor(this.palette().onAccent)
                .backgroundColor(this.palette().accent)
                .borderRadius(18)
                .padding({ left: 16, right: 16 })
                .enabled(!this.checkingUpdate)
                .onClick(() => {
                  this.handleCheckUpdates();
                })
            }
            .width('100%')

            if (this.updateStatusText.length > 0) {
              Text(this.updateStatusText)
                .fontSize(13)
                .fontWeight(FontWeight.Medium)
                .fontColor(this.palette().textPrimary)
                .width('100%')
            }

            if (this.latestRelease !== null) {
              Column({ space: 8 }) {
                if (this.latestRelease.notes.length > 0) {
                  Text(this.latestRelease.notes)
                    .fontSize(12)
                    .lineHeight(18)
                    .fontColor(this.palette().textSecondary)
                    .maxLines(8)
                    .textOverflow({ overflow: TextOverflow.Ellipsis })
                    .width('100%')
                }
                Button('打开 GitHub 发布页下载 →')
                  .width('100%')
                  .height(38)
                  .fontSize(13)
                  .fontColor(this.palette().accent)
                  .backgroundColor(this.palette().chipBg)
                  .borderRadius(10)
                  .onClick(() => {
                    if (this.latestRelease !== null) {
                      this.openUrl(this.latestRelease.releaseUrl);
                    }
                  })
              }
              .width('100%')
              .padding(12)
              .borderRadius(12)
              .backgroundColor(this.palette().surfaceVariant)
            }
          }
          .width('100%')
          .padding(16)
          .borderRadius(16)
          .backgroundColor(this.palette().surface)
          .border({ width: 1, color: this.palette().cardBorder })

          // 5. Storage & Cache
          Column({ space: 10 }) {
            Text('存储空间与缓存')
              .fontSize(15)
              .fontWeight(FontWeight.Bold)
              .fontColor(this.palette().textPrimary)
              .width('100%')

            Row() {
              Text('已安装游戏数据')
                .fontSize(13)
                .fontColor(this.palette().textSecondary)
              Blank()
              Text(formatBytes(this.gamesSizeBytes))
                .fontSize(13)
                .fontWeight(FontWeight.Medium)
                .fontColor(this.palette().textPrimary)
            }
            .width('100%')

            Row() {
              Text('本地游戏存档')
                .fontSize(13)
                .fontColor(this.palette().textSecondary)
              Blank()
              Text(formatBytes(this.savesSizeBytes))
                .fontSize(13)
                .fontWeight(FontWeight.Medium)
                .fontColor(this.palette().textPrimary)
            }
            .width('100%')

            Row() {
              Text('临时下载缓存')
                .fontSize(13)
                .fontColor(this.palette().textSecondary)
              Blank()
              Text(formatBytes(this.cacheSizeBytes))
                .fontSize(13)
                .fontWeight(FontWeight.Medium)
                .fontColor(this.palette().textPrimary)
            }
            .width('100%')

            Button('清理下载与翻译缓存')
              .width('100%')
              .height(40)
              .fontSize(14)
              .fontColor(this.palette().textPrimary)
              .backgroundColor(this.palette().surfaceVariant)
              .borderRadius(12)
              .onClick(() => {
                this.handleClearCache();
              })
          }
          .width('100%')
          .padding(16)
          .borderRadius(16)
          .backgroundColor(this.palette().surface)
          .border({ width: 1, color: this.palette().cardBorder })

          // 6. About, Licenses & HarmonyOS Install Guide
          Column({ space: 10 }) {
            Text('关于与安装指南')
              .fontSize(15)
              .fontWeight(FontWeight.Bold)
              .fontColor(this.palette().textPrimary)
              .width('100%')

            Button('访问 AliceHub GitHub 主页 →')
              .width('100%')
              .height(40)
              .fontSize(14)
              .fontColor(this.palette().accent)
              .backgroundColor(this.palette().chipBg)
              .borderRadius(12)
              .onClick(() => {
                this.openUrl(ALICEHUB_REPO_URL);
              })

            Button(this.showHarmonyGuide ? '收起 HarmonyOS 自签名安装说明 ▲' : 'HarmonyOS NEXT 自签名 / 开发者模式说明 ▼')
              .width('100%')
              .height(40)
              .fontSize(13)
              .fontColor(this.palette().textPrimary)
              .backgroundColor(this.palette().surfaceVariant)
              .borderRadius(12)
              .onClick(() => {
                this.showHarmonyGuide = !this.showHarmonyGuide;
              })

            if (this.showHarmonyGuide) {
              Text(HARMONYOS_INSTALL_GUIDE_TEXT)
                .fontSize(12)
                .lineHeight(19)
                .fontColor(this.palette().textSecondary)
                .width('100%')
                .padding(12)
                .borderRadius(12)
                .backgroundColor(this.palette().surfaceVariant)
            }

            Button(this.showLicenses ? '收起开源许可声明 ▲' : '查看开源许可声明 ▼')
              .width('100%')
              .height(40)
              .fontSize(13)
              .fontColor(this.palette().textPrimary)
              .backgroundColor(this.palette().surfaceVariant)
              .borderRadius(12)
              .onClick(() => {
                this.showLicenses = !this.showLicenses;
              })

            if (this.showLicenses) {
              Text(OPEN_SOURCE_LICENSES_TEXT)
                .fontSize(12)
                .lineHeight(19)
                .fontColor(this.palette().textSecondary)
                .width('100%')
                .padding(12)
                .borderRadius(12)
                .backgroundColor(this.palette().surfaceVariant)
            }
          }
          .width('100%')
          .padding(16)
          .borderRadius(16)
          .backgroundColor(this.palette().surface)
          .border({ width: 1, color: this.palette().cardBorder })
        }
        .padding({ left: 16, right: 16, top: 4, bottom: 32 })
        .width('100%')
      }
      .layoutWeight(1)
      .width('100%')
    }
    .width('100%')
    .height('100%')
    .backgroundColor(this.palette().background)
  }
}
