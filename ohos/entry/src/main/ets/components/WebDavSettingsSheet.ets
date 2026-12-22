import { promptAction } from '@kit.ArkUI';
import {
  accentOnSurface,
  contrastOnColor,
  createDefaultLightPalette,
  ThemePalette,
  tonalButtonBg
} from '../model/Theme';
import { cloneGlobalSettings, GlobalSettings } from '../model/Types';
import { SettingsService } from '../services/SettingsService';
import { WebDavService } from '../services/WebDavService';
import { AndroidTopBar, CardDivider, SectionHeader, ToggleRowItem, TonalIconBox } from './AndroidUiKit';

@Component
export struct WebDavSettingsSheet {
  @State private screenInset: number = 16;
  @Prop palette: ThemePalette = createDefaultLightPalette();
  @Prop accentHex: string = '';

  onClose: () => void = () => {};
  onConfigSaved: () => void = () => {};

  @State private davEnabled: boolean = false;
  @State private davAutoSync: boolean = true;
  @State private davUrl: string = '';
  @State private davUser: string = '';
  @State private davPass: string = '';
  @State private davRemotePath: string = '/AliceHub/Saves';
  @State private testing: boolean = false;
  @State private testStatus: string = '';

  aboutToAppear(): void {
    const s: GlobalSettings = SettingsService.getInstance().getGlobalSettings();
    this.davEnabled = s.webDavEnabled;
    this.davAutoSync = s.webDavAutoSync;
    this.davUrl = s.webDavUrl;
    this.davUser = s.webDavUsername;
    this.davPass = s.webDavPassword;
    this.davRemotePath = s.webDavRemotePath.length > 0 ? s.webDavRemotePath : '/AliceHub/Saves';
  }

  private resolvedAccent(): string {
    return this.accentHex.length > 0 ? this.accentHex : this.palette.accent;
  }

  private tunedAccent(): string {
    return accentOnSurface(this.resolvedAccent(), this.palette);
  }

  private buildDraftSettings(): GlobalSettings {
    const next: GlobalSettings = cloneGlobalSettings(SettingsService.getInstance().getGlobalSettings());
    next.webDavEnabled = this.davEnabled;
    next.webDavAutoSync = this.davAutoSync;
    next.webDavUrl = this.davUrl.trim();
    next.webDavUsername = this.davUser.trim();
    next.webDavPassword = this.davPass;
    next.webDavRemotePath = this.davRemotePath.trim().length > 0 ? this.davRemotePath.trim() : '/AliceHub/Saves';
    return next;
  }

  private saveConfig(showToast: boolean): void {
    const next: GlobalSettings = this.buildDraftSettings();
    SettingsService.getInstance().saveGlobalSettings(next);
    this.onConfigSaved();
    if (showToast) {
      promptAction.showToast({ message: 'WebDAV 配置已保存' });
    }
  }

  private testWebDavConnection(): void {
    if (this.testing) {
      return;
    }
    const draft: GlobalSettings = this.buildDraftSettings();
    this.testing = true;
    this.testStatus = '正在连接测试…';
    WebDavService.getInstance().testConnection(draft)
      .then((msg: string) => {
        this.testing = false;
        this.testStatus = msg;
        promptAction.showToast({ message: msg });
      })
      .catch((err: Error) => {
        this.testing = false;
        this.testStatus = '测试失败：' + err.message;
        promptAction.showToast({ message: err.message });
      });
  }

  build() {
    Column() {
      AndroidTopBar({
        titleText: 'WebDAV 存档云同步',
        palette: this.palette,
        screenInset: $screenInset,
        onBack: () => {
          this.saveConfig(false);
          this.onClose();
        }
      })

      Scroll() {
        Column({ space: 12 }) {
          Column({ space: 12 }) {
            Row({ space: 12 }) {
              TonalIconBox({
                iconRes: $r('app.media.ic_cloud_sync'),
                accentHex: this.resolvedAccent(),
                palette: this.palette
              })
              Column({ space: 2 }) {
                Text('跨平台云端存档同步')
                  .fontSize(17)
                  .fontWeight(FontWeight.Bold)
                  .fontColor(this.palette.textPrimary)
                Text('与 Android / 桌面端共享目录结构（默认 /AliceHub/Saves/<游戏名>）')
                  .fontSize(12)
                  .fontColor(this.palette.textSecondary)
              }
              .layoutWeight(1)
              .alignItems(HorizontalAlign.Start)
            }
            .width('100%')
          }
          .width('100%')
          .padding(16)
          .borderRadius(20)
          .backgroundColor(this.palette.surface)
          .border({ width: 1, color: this.palette.cardBorder })

          SectionHeader({
            headerTitle: '同步开关',
            accentHex: this.resolvedAccent(),
            topSpacing: 4,
            palette: this.palette
          })

          Column() {
            ToggleRowItem({
              iconRes: $r('app.media.ic_cloud_sync'),
              accentHex: this.resolvedAccent(),
              rowTitle: '启用 WebDAV 存档同步',
              rowSubtitle: '允许在存档管理界面一键与 WebDAV 网盘双向同步',
              isChecked: this.davEnabled,
              palette: this.palette,
              onToggleChange: (checked: boolean) => {
                this.davEnabled = checked;
                this.saveConfig(false);
              }
            })

            CardDivider({ palette: this.palette })

            ToggleRowItem({
              iconRes: $r('app.media.ic_refresh'),
              accentHex: this.resolvedAccent(),
              rowTitle: '退出游戏后自动同步',
              rowSubtitle: '保留冲突副本，不覆盖未同步的本地进度',
              isChecked: this.davAutoSync,
              palette: this.palette,
              onToggleChange: (checked: boolean) => {
                this.davAutoSync = checked;
                this.saveConfig(false);
              }
            })
          }
          .width('100%')
          .borderRadius(20)
          .backgroundColor(this.palette.surface)
          .border({ width: 1, color: this.palette.cardBorder })
          .clip(true)

          SectionHeader({
            headerTitle: '服务器连接信息',
            accentHex: this.resolvedAccent(),
            topSpacing: 4,
            palette: this.palette
          })

          Column({ space: 12 }) {
            Column({ space: 6 }) {
              Text('WebDAV 服务器地址')
                .fontSize(13)
                .fontWeight(FontWeight.Medium)
                .fontColor(this.palette.textPrimary)
                .width('100%')
              TextInput({ text: this.davUrl, placeholder: 'https://dav.jianguoyun.com/dav/' })
                .height(42)
                .fontSize(13.5)
                .fontColor(this.palette.textPrimary)
                .backgroundColor(this.palette.surfaceVariant)
                .borderRadius(12)
                .onChange((v: string) => {
                  this.davUrl = v;
                })
            }
            .width('100%')

            Column({ space: 6 }) {
              Text('用户名 / 账号')
                .fontSize(13)
                .fontWeight(FontWeight.Medium)
                .fontColor(this.palette.textPrimary)
                .width('100%')
              TextInput({ text: this.davUser, placeholder: '输入 WebDAV 用户名' })
                .height(42)
                .fontSize(13.5)
                .fontColor(this.palette.textPrimary)
                .backgroundColor(this.palette.surfaceVariant)
                .borderRadius(12)
                .onChange((v: string) => {
                  this.davUser = v;
                })
            }
            .width('100%')

            Column({ space: 6 }) {
              Text('应用密码 / Token')
                .fontSize(13)
                .fontWeight(FontWeight.Medium)
                .fontColor(this.palette.textPrimary)
                .width('100%')
              TextInput({ text: this.davPass, placeholder: '输入 WebDAV 密码或应用专用密码' })
                .type(InputType.Password)
                .height(42)
                .fontSize(13.5)
                .fontColor(this.palette.textPrimary)
                .backgroundColor(this.palette.surfaceVariant)
                .borderRadius(12)
                .onChange((v: string) => {
                  this.davPass = v;
                })
            }
            .width('100%')

            Column({ space: 6 }) {
              Text('远程存档根目录')
                .fontSize(13)
                .fontWeight(FontWeight.Medium)
                .fontColor(this.palette.textPrimary)
                .width('100%')
              TextInput({ text: this.davRemotePath, placeholder: '/AliceHub/Saves' })
                .height(42)
                .fontSize(13.5)
                .fontColor(this.palette.textPrimary)
                .backgroundColor(this.palette.surfaceVariant)
                .borderRadius(12)
                .onChange((v: string) => {
                  this.davRemotePath = v;
                })
            }
            .width('100%')

            if (this.testStatus.length > 0) {
              Text(this.testStatus)
                .fontSize(12)
                .fontColor(this.palette.textSecondary)
                .width('100%')
            }

            Row({ space: 10 }) {
              Button(this.testing ? '测试中…' : '测试连接')
                .layoutWeight(1)
                .height(44)
                .fontSize(14)
                .fontWeight(FontWeight.Medium)
                .fontColor(this.tunedAccent())
                .backgroundColor(tonalButtonBg(this.resolvedAccent(), this.palette))
                .borderRadius(14)
                .enabled(!this.testing)
                .onClick(() => {
                  this.testWebDavConnection();
                })

              Button('保存配置')
                .layoutWeight(1)
                .height(44)
                .fontSize(14)
                .fontWeight(FontWeight.Bold)
                .fontColor(contrastOnColor(this.tunedAccent()))
                .backgroundColor(this.tunedAccent())
                .borderRadius(14)
                .onClick(() => {
                  this.saveConfig(true);
                })
            }
            .width('100%')
          }
          .width('100%')
          .padding(16)
          .borderRadius(20)
          .backgroundColor(this.palette.surface)
          .border({ width: 1, color: this.palette.cardBorder })
        }
        .padding({ left: this.screenInset, right: this.screenInset, top: 8, bottom: 24 })
        .width('100%')
      }
      .align(Alignment.Top)
      .layoutWeight(1)
      .width('100%')
      .expandSafeArea([SafeAreaType.SYSTEM], [SafeAreaEdge.BOTTOM])
    }
    .width('100%')
    .height('100%')
    .backgroundColor(this.palette.background)
    .expandSafeArea([SafeAreaType.SYSTEM], [SafeAreaEdge.TOP, SafeAreaEdge.BOTTOM])
  }
}
