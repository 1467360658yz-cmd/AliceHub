import { promptAction } from '@kit.ArkUI';
import {
  accentOnSurface,
  contrastOnColor,
  createDefaultLightPalette,
  ThemePalette,
  tonalButtonBg
} from '../model/Theme';
import { cloneGlobalSettings, GlobalSettings, SyncProtocol } from '../model/Types';
import { SettingsService } from '../services/SettingsService';
import { syncProtocolLabel, WebDavService } from '../services/WebDavService';
import { AndroidTopBar, CardDivider, SectionHeader, ToggleRowItem, TonalIconBox } from './AndroidUiKit';

interface ProtocolOption {
  id: SyncProtocol;
  title: string;
  badge: string;
  colorHex: string;
  description: string;
  urlPlaceholder: string;
}

const SYNC_PROTOCOLS: ProtocolOption[] = [
  {
    id: 'smb',
    title: 'SMB',
    badge: 'SMB',
    colorHex: '#1976D2',
    description: 'Windows 共享、Mac 文件共享、Samba 与主流 NAS。',
    urlPlaceholder: 'smb://192.168.1.10/Share'
  },
  {
    id: 'sftp',
    title: 'SFTP',
    badge: 'SSH',
    colorHex: '#2E7D32',
    description: 'SSH 文件传输：Linux 服务器、NAS 与开启远程登录的 Mac。',
    urlPlaceholder: 'sftp://192.168.1.10:22'
  },
  {
    id: 'webdav',
    title: 'WebDAV',
    badge: 'DAV',
    colorHex: '#F57C00',
    description: '群晖、威联通、坚果云等 WebDAV 服务器。',
    urlPlaceholder: 'https://dav.jianguoyun.com/dav/'
  },
  {
    id: 'ftp',
    title: 'FTP',
    badge: 'FTP',
    colorHex: '#8E24AA',
    description: 'FTP 与 FTPS 服务器、NAS 与主机空间。',
    urlPlaceholder: 'ftp://192.168.1.10:21（或 ftpes:// / ftps://）'
  },
  {
    id: 'nfs',
    title: 'NFS',
    badge: 'NFS',
    colorHex: '#0097A7',
    description: 'Linux、NAS 与 Unix 服务器的 NFS 网络文件系统。',
    urlPlaceholder: 'nfs://192.168.1.10/export/saves'
  }
];

@Component
export struct WebDavSettingsSheet {
  @State private screenInset: number = 16;
  @Prop palette: ThemePalette = createDefaultLightPalette();
  @Prop accentHex: string = '';

  onClose: () => void = () => {};
  onConfigSaved: () => void = () => {};

  @State private editingProtocol: SyncProtocol | null = null;
  @State private savedProtocol: SyncProtocol = 'webdav';
  @State private savedConfigured: boolean = false;
  @State private savedEnabled: boolean = false;

  @State private protocol: SyncProtocol = 'webdav';
  @State private davEnabled: boolean = false;
  @State private davAutoSync: boolean = true;
  @State private davUrl: string = '';
  @State private davUser: string = '';
  @State private davPass: string = '';
  @State private davRemotePath: string = '/AliceHub/Saves';
  @State private smbDomain: string = '';
  @State private sshPrivateKey: string = '';
  @State private tlsInsecure: boolean = false;
  @State private testing: boolean = false;
  @State private testStatus: string = '';

  aboutToAppear(): void {
    this.refreshSavedSummary();
  }

  private refreshSavedSummary(): void {
    const s: GlobalSettings = SettingsService.getInstance().getGlobalSettings();
    this.savedProtocol = s.syncProtocol !== undefined ? s.syncProtocol : 'webdav';
    this.savedConfigured = s.webDavUrl.trim().length > 0;
    this.savedEnabled = s.webDavEnabled;
  }

  private openProtocolConfig(proto: SyncProtocol): void {
    const s: GlobalSettings = SettingsService.getInstance().getGlobalSettings();
    const storedProto: SyncProtocol = s.syncProtocol !== undefined ? s.syncProtocol : 'webdav';
    const same: boolean = s.webDavUrl.trim().length > 0 && storedProto === proto;
    this.protocol = proto;
    this.davEnabled = same ? s.webDavEnabled : true;
    this.davAutoSync = s.webDavAutoSync;
    this.davUrl = same ? s.webDavUrl : '';
    this.davUser = same ? s.webDavUsername : '';
    this.davPass = same ? s.webDavPassword : '';
    this.davRemotePath = s.webDavRemotePath.length > 0 ? s.webDavRemotePath : '/AliceHub/Saves';
    this.smbDomain = same ? s.syncSmbDomain : '';
    this.sshPrivateKey = same ? s.syncSshPrivateKey : '';
    this.tlsInsecure = same ? s.syncTlsInsecure === true : false;
    this.testStatus = '';
    this.testing = false;
    animateTo({ duration: 240, curve: Curve.FastOutSlowIn }, () => {
      this.editingProtocol = proto;
    });
  }

  private resolvedAccent(): string {
    return this.accentHex.length > 0 ? this.accentHex : this.palette.accent;
  }

  private tunedAccent(): string {
    return accentOnSurface(this.resolvedAccent(), this.palette);
  }

  private currentProtocolOption(): ProtocolOption {
    for (let i = 0; i < SYNC_PROTOCOLS.length; i++) {
      if (SYNC_PROTOCOLS[i].id === this.protocol) {
        return SYNC_PROTOCOLS[i];
      }
    }
    return SYNC_PROTOCOLS[2];
  }

  private buildDraftSettings(): GlobalSettings {
    const next: GlobalSettings = cloneGlobalSettings(SettingsService.getInstance().getGlobalSettings());
    next.syncProtocol = this.protocol;
    next.webDavEnabled = this.davEnabled;
    next.webDavAutoSync = this.davAutoSync;
    next.webDavUrl = this.davUrl.trim();
    next.webDavUsername = this.protocol === 'nfs' ? '' : this.davUser.trim();
    next.webDavPassword = this.protocol === 'nfs' ? '' : this.davPass;
    next.webDavRemotePath = this.davRemotePath.trim().length > 0 ? this.davRemotePath.trim() : '/AliceHub/Saves';
    next.syncSmbDomain = this.protocol === 'smb' ? this.smbDomain.trim() : '';
    next.syncSshPrivateKey = this.protocol === 'sftp' ? this.sshPrivateKey.trim() : '';
    next.syncTlsInsecure = this.protocol === 'ftp' ? this.tlsInsecure : false;
    return next;
  }

  private saveConfig(showToast: boolean, returnToList: boolean): void {
    const next: GlobalSettings = this.buildDraftSettings();
    SettingsService.getInstance().saveGlobalSettings(next);
    this.refreshSavedSummary();
    this.onConfigSaved();
    if (showToast) {
      promptAction.showToast({ message: syncProtocolLabel(this.protocol) + ' 同步配置已保存' });
    }
    if (returnToList) {
      animateTo({ duration: 220, curve: Curve.FastOutSlowIn }, () => {
        this.editingProtocol = null;
      });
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
        titleText: this.editingProtocol === null
          ? '存档云同步'
          : syncProtocolLabel(this.editingProtocol) + ' · 存档云同步',
        palette: this.palette,
        screenInset: $screenInset,
        onBack: () => {
          if (this.editingProtocol !== null) {
            animateTo({ duration: 220, curve: Curve.FastOutSlowIn }, () => {
              this.editingProtocol = null;
            });
            this.refreshSavedSummary();
          } else {
            this.onClose();
          }
        }
      })

      Stack({ alignContent: Alignment.Top }) {
        if (this.editingProtocol === null) {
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
                  Text('支持 SMB / SFTP / WebDAV / FTP(S) / NFS，与各端共享目录结构（/AliceHub/Saves/<游戏名>）')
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
              headerTitle: '同步协议',
              accentHex: this.resolvedAccent(),
              topSpacing: 4,
              palette: this.palette
            })

            Column() {
              ForEach(SYNC_PROTOCOLS, (opt: ProtocolOption, idx: number) => {
                Column() {
                  if (idx > 0) {
                    CardDivider({ palette: this.palette })
                  }
                  Row({ space: 12 }) {
                    Column() {
                      Text(opt.badge)
                        .fontSize(10.5)
                        .fontWeight(FontWeight.Bold)
                        .fontColor('#FFFFFF')
                    }
                    .width(38)
                    .height(38)
                    .borderRadius(11)
                    .backgroundColor(opt.colorHex)
                    .justifyContent(FlexAlign.Center)
                    .alignItems(HorizontalAlign.Center)

                    Column({ space: 2 }) {
                      Row({ space: 8 }) {
                        Text(opt.title)
                          .fontSize(15)
                          .fontWeight(FontWeight.Medium)
                          .fontColor(this.palette.textPrimary)
                        if (this.savedConfigured && this.savedProtocol === opt.id) {
                          Text(this.savedEnabled ? '已启用' : '已停用')
                            .fontSize(11)
                            .fontWeight(FontWeight.Medium)
                            .fontColor(this.tunedAccent())
                            .padding({ left: 7, right: 7, top: 2, bottom: 2 })
                            .borderRadius(99)
                            .backgroundColor(tonalButtonBg(this.resolvedAccent(), this.palette))
                        }
                      }
                      Text(opt.description)
                        .fontSize(12)
                        .fontColor(this.palette.textSecondary)
                        .maxLines(2)
                    }
                    .layoutWeight(1)
                    .alignItems(HorizontalAlign.Start)

                    Text('›')
                      .fontSize(20)
                      .fontColor(this.palette.textSecondary)
                  }
                  .width('100%')
                  .padding({ left: 14, right: 14, top: 12, bottom: 12 })
                  .onClick(() => {
                    this.openProtocolConfig(opt.id);
                  })
                }
              }, (opt: ProtocolOption) => opt.id)
            }
            .width('100%')
            .borderRadius(20)
            .backgroundColor(this.palette.surface)
            .border({ width: 1, color: this.palette.cardBorder })
            .clip(true)
          }
          .padding({ left: this.screenInset, right: this.screenInset, top: 8, bottom: 24 })
          .width('100%')
          }
          .align(Alignment.Top)
          .width('100%')
          .height('100%')
          .expandSafeArea([SafeAreaType.SYSTEM], [SafeAreaEdge.BOTTOM])
          .transition(
            TransitionEffect.OPACITY.combine(TransitionEffect.translate({ x: -48 }))
          )
        } else {
          Scroll() {
            Column({ space: 12 }) {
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
                rowTitle: '启用存档云同步',
                rowSubtitle: '允许在存档管理界面一键与远端双向同步',
                isChecked: this.davEnabled,
                palette: this.palette,
                onToggleChange: (checked: boolean) => {
                  this.davEnabled = checked;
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
                }
              })
            }
            .width('100%')
            .borderRadius(20)
            .backgroundColor(this.palette.surface)
            .border({ width: 1, color: this.palette.cardBorder })
            .clip(true)

            SectionHeader({
              headerTitle: '服务器连接信息（' + syncProtocolLabel(this.protocol) + '）',
              accentHex: this.resolvedAccent(),
              topSpacing: 4,
              palette: this.palette
            })

            Column({ space: 12 }) {
              Column({ space: 6 }) {
                Text('服务器地址')
                  .fontSize(13)
                  .fontWeight(FontWeight.Medium)
                  .fontColor(this.palette.textPrimary)
                  .width('100%')
                TextInput({ text: this.davUrl, placeholder: this.currentProtocolOption().urlPlaceholder })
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

              if (this.protocol !== 'nfs') {
                Column({ space: 6 }) {
                  Text('用户名 / 账号')
                    .fontSize(13)
                    .fontWeight(FontWeight.Medium)
                    .fontColor(this.palette.textPrimary)
                    .width('100%')
                  TextInput({ text: this.davUser, placeholder: '输入用户名（匿名访问可留空）' })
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
                  Text(this.protocol === 'sftp' ? '密码 / 私钥口令' : '密码 / 应用专用密码')
                    .fontSize(13)
                    .fontWeight(FontWeight.Medium)
                    .fontColor(this.palette.textPrimary)
                    .width('100%')
                  TextInput({
                    text: this.davPass,
                    placeholder: this.protocol === 'sftp' ? '输入密码或 SSH 私钥口令' : '输入密码或应用专用密码'
                  })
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
              }

              if (this.protocol === 'smb') {
                Column({ space: 6 }) {
                  Text('域 / 工作组（可选）')
                    .fontSize(13)
                    .fontWeight(FontWeight.Medium)
                    .fontColor(this.palette.textPrimary)
                    .width('100%')
                  TextInput({ text: this.smbDomain, placeholder: 'WORKGROUP' })
                    .height(42)
                    .fontSize(13.5)
                    .fontColor(this.palette.textPrimary)
                    .backgroundColor(this.palette.surfaceVariant)
                    .borderRadius(12)
                    .onChange((v: string) => {
                      this.smbDomain = v;
                    })
                }
                .width('100%')
              }

              if (this.protocol === 'sftp') {
                Column({ space: 6 }) {
                  Row() {
                    Text('SSH 私钥（可选，PEM / OpenSSH）')
                      .fontSize(13)
                      .fontWeight(FontWeight.Medium)
                      .fontColor(this.palette.textPrimary)
                      .layoutWeight(1)
                    if (this.sshPrivateKey.length > 0) {
                      Text('清除私钥')
                        .fontSize(12)
                        .fontColor(this.tunedAccent())
                        .onClick(() => {
                          this.sshPrivateKey = '';
                        })
                    }
                  }
                  .width('100%')
                  TextArea({ text: this.sshPrivateKey, placeholder: '-----BEGIN OPENSSH PRIVATE KEY-----' })
                    .height(88)
                    .fontSize(12)
                    .fontColor(this.palette.textPrimary)
                    .backgroundColor(this.palette.surfaceVariant)
                    .borderRadius(12)
                    .onChange((v: string) => {
                      this.sshPrivateKey = v;
                    })
                }
                .width('100%')
              }

              if (this.protocol === 'ftp') {
                Row() {
                  Column({ space: 2 }) {
                    Text('允许自签名 TLS 证书')
                      .fontSize(13.5)
                      .fontWeight(FontWeight.Medium)
                      .fontColor(this.palette.textPrimary)
                    Text('仅适用于使用自签名证书的 ftpes:// 或 ftps:// 服务器')
                      .fontSize(11.5)
                      .fontColor(this.palette.textSecondary)
                  }
                  .layoutWeight(1)
                  .alignItems(HorizontalAlign.Start)
                  Toggle({ type: ToggleType.Switch, isOn: this.tlsInsecure })
                    .selectedColor(this.tunedAccent())
                    .onChange((checked: boolean) => {
                      this.tlsInsecure = checked;
                    })
                }
                .width('100%')
              }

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
                    this.saveConfig(true, true);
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
          .width('100%')
          .height('100%')
          .expandSafeArea([SafeAreaType.SYSTEM], [SafeAreaEdge.BOTTOM])
          .transition(
            TransitionEffect.OPACITY.combine(TransitionEffect.translate({ x: 64 }))
          )
        }
      }
      .layoutWeight(1)
      .width('100%')
      .clip(true)
      .expandSafeArea([SafeAreaType.SYSTEM], [SafeAreaEdge.BOTTOM])
    }
    .width('100%')
    .height('100%')
    .backgroundColor(this.palette.background)
    .expandSafeArea([SafeAreaType.SYSTEM], [SafeAreaEdge.TOP, SafeAreaEdge.BOTTOM])
  }
}
