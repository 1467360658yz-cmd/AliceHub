import { promptAction, router } from '@kit.ArkUI';
import { pasteboard } from '@kit.BasicServicesKit';
import {
  accentCardWashStart,
  accentOnSurface,
  contrastOnColor,
  resolveActivePalette,
  ThemePalette,
  tonalButtonBg,
  withAlphaHex
} from '../model/Theme';
import {
  createEmptyRance10UidState,
  ModAndPatchService,
  Rance10UidOpResult,
  Rance10UidState
} from '../services/ModAndPatchService';
import {
  AndroidTopBar,
  StatusChip,
  TonalIconBox
} from '../components/AndroidUiKit';
import { AppLockOverlay } from '../components/PrivacyDialog';

export interface Rance10UidPageParams {
  dirPath?: string;
  dirName?: string;
  gameTitle?: string;
  accentHex?: string;
}

@Entry
@Component
struct Rance10UidPage {
  @State private screenInset: number = 16;
  @StorageProp('alicehub_color_mode') colorMode: number = 0;
  @StorageProp('alicehub_theme_mode') themeMode: string = 'auto';
  @StorageProp('alicehub_color_palette') colorPalette: string = 'indigo';
  @StorageProp('alicehub_custom_palette_color') customPaletteColor: string = '#D84374';
  @StorageProp('alicehub_privacy_locked') privacyLocked: boolean = false;

  @State private dirPath: string = '';
  @State private dirName: string = '';
  @State private gameTitle: string = '';
  @State private accentHex: string = '#3F51B5';
  @State private uidState: Rance10UidState = createEmptyRance10UidState();
  @State private uidDraft: string = '';

  private pageDisappeared: boolean = false;

  private palette(): ThemePalette {
    return resolveActivePalette(
      this.colorMode,
      this.themeMode,
      this.colorPalette,
      this.customPaletteColor
    );
  }

  private resolvedAccent(): string {
    return this.accentHex.length > 0 ? this.accentHex : this.palette().accent;
  }

  private tunedAccent(): string {
    return accentOnSurface(this.resolvedAccent(), this.palette());
  }

  aboutToAppear(): void {
    this.pageDisappeared = false;
    const rawParams: Object | undefined = router.getParams();
    if (rawParams !== undefined && rawParams !== null) {
      const p: Rance10UidPageParams = rawParams as Rance10UidPageParams;
      this.dirPath = p.dirPath !== undefined ? p.dirPath : '';
      this.dirName = p.dirName !== undefined ? p.dirName : '';
      this.gameTitle = p.gameTitle !== undefined ? p.gameTitle : '';
      this.accentHex = p.accentHex !== undefined && p.accentHex.length > 0 ? p.accentHex : '#3F51B5';
    }
    this.reloadUidState();
  }

  onPageShow(): void {
    this.reloadUidState();
  }

  aboutToDisappear(): void {
    this.pageDisappeared = true;
  }

  private reloadUidState(): void {
    if (this.dirPath.length === 0) {
      this.uidState = createEmptyRance10UidState();
      this.uidDraft = '';
      return;
    }
    const next: Rance10UidState = ModAndPatchService.getInstance().readRance10Uid(this.dirPath);
    this.uidState = next;
    this.uidDraft = next.uid;
  }

  private uidDisplayLine(): string {
    if (this.uidState.isLaunchConfigConflict) {
      return 'UID：AsraTest.ini 为启动配置（CodeName=），已保护禁止写入';
    }
    if (this.uidState.hasUid) {
      return 'UID：' + this.uidState.uid;
    }
    if (this.uidState.isMalformed) {
      return 'UID：AsraTest.ini 内容格式异常';
    }
    return 'UID：未生成';
  }

  private bindStatusLine(): string {
    if (this.uidState.isBoundLocally) {
      return '本地绑定缓存：已绑定（' + this.uidState.boundUid + '）';
    }
    if (this.uidState.hasBound) {
      return '本地绑定缓存：UID 不一致（' + this.uidState.boundUid + '）';
    }
    return '本地绑定缓存：未缓存';
  }

  private copyUid(): void {
    if (!this.uidState.hasUid || this.uidState.uid.length === 0) {
      return;
    }
    try {
      const data: pasteboard.PasteData = pasteboard.createData(pasteboard.MIMETYPE_TEXT_PLAIN, this.uidState.uid);
      const sysBoard: pasteboard.SystemPasteboard = pasteboard.getSystemPasteboard();
      sysBoard.setDataSync(data);
      promptAction.showToast({ message: '已复制 UID：' + this.uidState.uid });
    } catch (_err) {
      promptAction.showToast({ message: '写入剪贴板失败' });
    }
  }

  private handleUidResult(res: Rance10UidOpResult, successMsg: string): void {
    this.uidState = res.state;
    this.uidDraft = res.state.uid;
    if (res.ok) {
      promptAction.showToast({ message: successMsg });
      return;
    }
    if (res.code === 'invalid') {
      promptAction.showToast({ message: 'UID 格式无效：请输入 1–32 位纯数字（或 DKuid:数字）' });
    } else if (res.code === 'conflict') {
      promptAction.showToast({ message: 'AsraTest.ini 包含 System 4 启动配置，为防损坏未执行写入' });
    } else {
      promptAction.showToast({ message: 'UID 操作失败' });
    }
  }

  private saveUid(): void {
    if (this.dirPath.length === 0) {
      return;
    }
    const res: Rance10UidOpResult = ModAndPatchService.getInstance().writeRance10Uid(this.dirPath, this.uidDraft);
    this.handleUidResult(res, '已保存 UID：' + res.state.uid);
  }

  private requestGenerateUid(): void {
    if (this.dirPath.length === 0) {
      return;
    }
    if (!this.uidState.hasUid) {
      const res: Rance10UidOpResult = ModAndPatchService.getInstance().generateRance10Uid(this.dirPath);
      this.handleUidResult(res, '已生成新 UID：' + res.state.uid);
      return;
    }
    promptAction.showDialog({
      title: '随机生成新 UID',
      message: '确定用新的随机 12 位 UID 覆盖当前 UID（' + this.uidState.uid + '）吗？本地绑定缓存也会一并清除。',
      buttons: [
        { text: '取消', color: '#727B8E' },
        { text: '确认生成', color: this.tunedAccent() }
      ]
    }).then((dlgRes: promptAction.ShowDialogSuccessResponse) => {
      if (this.pageDisappeared) {
        return;
      }
      if (dlgRes.index === 1) {
        const res: Rance10UidOpResult = ModAndPatchService.getInstance().generateRance10Uid(this.dirPath);
        this.handleUidResult(res, '已生成新 UID：' + res.state.uid);
      }
    }).catch((_err: Error) => {
      // Cancelled
    });
  }

  private resetBindCache(): void {
    if (this.dirPath.length === 0) {
      return;
    }
    const res: Rance10UidOpResult = ModAndPatchService.getInstance().clearRance10UidBoundCache(this.dirPath);
    this.handleUidResult(res, '已清除本地绑定缓存');
  }

  private confirmClearUid(): void {
    if (this.dirPath.length === 0) {
      return;
    }
    promptAction.showDialog({
      title: '清除 UID',
      message: '确定删除当前目录下的 AsraTest.ini 与 AsraBound.ini 吗？下次启动 MOD 将自动生成新 UID。',
      buttons: [
        { text: '取消', color: '#727B8E' },
        { text: '确认清除', color: '#C62828' }
      ]
    }).then((dlgRes: promptAction.ShowDialogSuccessResponse) => {
      if (this.pageDisappeared) {
        return;
      }
      if (dlgRes.index === 1) {
        const res: Rance10UidOpResult = ModAndPatchService.getInstance().clearRance10Uid(this.dirPath);
        this.handleUidResult(res, '已清除 UID 文件');
      }
    }).catch((_err: Error) => {
      // Cancelled
    });
  }

  onBackPress(): boolean {
    return this.privacyLocked;
  }

  build() {
    Stack() {
      Column() {
        AndroidTopBar({
        titleText: 'MOD UID 管理',
        palette: this.palette(),
        screenInset: $screenInset,
        onBack: () => {
          router.back();
        }
      })

      Scroll() {
        Column({ space: 12 }) {
          // Status Hero Card
          Column({ space: 12 }) {
            Row({ space: 12 }) {
              TonalIconBox({
                iconRes: $r('app.media.ic_extension'),
                accentHex: this.resolvedAccent(),
                palette: this.palette(),
                boxSize: 44,
                glyphSize: 22,
                boxRadius: 14
              })

              Column({ space: 6 }) {
                Text(this.gameTitle.length > 0 ? this.gameTitle : 'MOD UID 管理')
                  .fontSize(17)
                  .fontWeight(FontWeight.Bold)
                  .fontColor(this.palette().textPrimary)
                  .maxLines(1)
                  .textOverflow({ overflow: TextOverflow.Ellipsis })

                Row({ space: 6 }) {
                  if (this.uidState.isBoundLocally) {
                    StatusChip({
                      label: '已缓存绑定',
                      tone: 'success',
                      showDot: true,
                      palette: this.palette(),
                      chipFontSize: 11.5
                    })
                  } else if (this.uidState.isLaunchConfigConflict) {
                    StatusChip({
                      label: '配置冲突已保护',
                      tone: 'warning',
                      palette: this.palette(),
                      chipFontSize: 11.5
                    })
                  } else if (this.uidState.hasUid) {
                    StatusChip({
                      label: '已配置 UID',
                      customAccentHex: this.resolvedAccent(),
                      palette: this.palette(),
                      showDot: true,
                      chipFontSize: 11.5
                    })
                  } else {
                    StatusChip({
                      label: '未生成',
                      tone: 'neutral',
                      palette: this.palette(),
                      showDot: true,
                      chipFontSize: 11.5
                    })
                  }
                }
              }
              .layoutWeight(1)
              .alignItems(HorizontalAlign.Start)
            }
            .width('100%')
            .alignItems(VerticalAlign.Center)

            if (this.dirName.length > 0) {
              Text('当前目录：' + this.dirName)
                .fontSize(12)
                .fontColor(this.palette().textMuted)
                .width('100%')
            }

            Text(this.uidDisplayLine())
              .fontSize(14)
              .fontFamily('monospace')
              .fontColor(this.uidState.isLaunchConfigConflict ? this.palette().warning : this.palette().textPrimary)
              .width('100%')

            Text(this.bindStatusLine())
              .fontSize(12.5)
              .lineHeight(18)
              .fontColor(this.palette().textSecondary)
              .width('100%')
          }
          .width('100%')
          .padding(16)
          .borderRadius(20)
          .backgroundColor(this.palette().surface)
          .linearGradient({
            direction: GradientDirection.Right,
            colors: [
              [accentCardWashStart(this.resolvedAccent(), this.palette().isDark), 0.0],
              [withAlphaHex(this.resolvedAccent(), 0), 0.58],
              [withAlphaHex(this.resolvedAccent(), 0), 1.0]
            ]
          })
          .border({ width: 1, color: this.palette().cardBorder })

          // Actions Card
          Column({ space: 12 }) {
            Text('常用操作')
              .fontSize(15.5)
              .fontWeight(FontWeight.Bold)
              .fontColor(this.palette().textPrimary)
              .width('100%')

            Text('修改 UID 后会自动清除本地绑定缓存（AsraBound.ini），下次进入游戏将重新校验绑定状态。')
              .fontSize(12)
              .lineHeight(17)
              .fontColor(this.palette().textSecondary)
              .width('100%')

            Row({ space: 8 }) {
              TextInput({
                text: this.uidDraft,
                placeholder: '输入 1–32 位纯数字（或粘贴 DKuid:…）'
              })
                .layoutWeight(1)
                .height(42)
                .fontSize(13.5)
                .fontFamily('monospace')
                .fontColor(this.palette().textPrimary)
                .placeholderColor(this.palette().textMuted)
                .backgroundColor(this.palette().background)
                .borderRadius(12)
                .enabled(!this.uidState.isLaunchConfigConflict)
                .onChange((val: string) => {
                  this.uidDraft = val;
                })

              Button('保存')
                .height(42)
                .fontSize(13.5)
                .fontWeight(FontWeight.Medium)
                .fontColor(contrastOnColor(this.tunedAccent()))
                .backgroundColor(this.tunedAccent())
                .borderRadius(12)
                .padding({ left: 18, right: 18 })
                .enabled(!this.uidState.isLaunchConfigConflict)
                .opacity(this.uidState.isLaunchConfigConflict ? 0.5 : 1.0)
                .onClick(() => {
                  this.saveUid();
                })
            }
            .width('100%')
            .alignItems(VerticalAlign.Center)

            Row({ space: 8 }) {
              Button('复制 UID')
                .layoutWeight(1)
                .height(40)
                .fontSize(13.5)
                .fontWeight(FontWeight.Medium)
                .fontColor(this.tunedAccent())
                .backgroundColor(tonalButtonBg(this.resolvedAccent(), this.palette()))
                .borderRadius(12)
                .enabled(this.uidState.hasUid)
                .opacity(this.uidState.hasUid ? 1.0 : 0.45)
                .onClick(() => {
                  this.copyUid();
                })

              Button('随机生成')
                .layoutWeight(1)
                .height(40)
                .fontSize(13.5)
                .fontWeight(FontWeight.Medium)
                .fontColor(this.tunedAccent())
                .backgroundColor(tonalButtonBg(this.resolvedAccent(), this.palette()))
                .borderRadius(12)
                .enabled(!this.uidState.isLaunchConfigConflict)
                .opacity(this.uidState.isLaunchConfigConflict ? 0.45 : 1.0)
                .onClick(() => {
                  this.requestGenerateUid();
                })
            }
            .width('100%')

            Row({ space: 8 }) {
              Button('重置绑定缓存')
                .layoutWeight(1)
                .height(40)
                .fontSize(13.5)
                .fontWeight(FontWeight.Medium)
                .fontColor(this.palette().textPrimary)
                .backgroundColor(this.palette().background)
                .borderRadius(12)
                .enabled(this.uidState.hasBoundFile)
                .opacity(this.uidState.hasBoundFile ? 1.0 : 0.45)
                .onClick(() => {
                  this.resetBindCache();
                })

              Button('清除 UID')
                .layoutWeight(1)
                .height(40)
                .fontSize(13.5)
                .fontWeight(FontWeight.Medium)
                .fontColor(this.palette().danger)
                .backgroundColor(this.palette().dangerBg)
                .borderRadius(12)
                .enabled(!this.uidState.isLaunchConfigConflict &&
                  (this.uidState.hasUidFile || this.uidState.hasBoundFile))
                .opacity(!this.uidState.isLaunchConfigConflict &&
                  (this.uidState.hasUidFile || this.uidState.hasBoundFile) ? 1.0 : 0.45)
                .onClick(() => {
                  this.confirmClearUid();
                })
            }
            .width('100%')
          }
          .width('100%')
          .padding(16)
          .borderRadius(20)
          .backgroundColor(this.palette().surface)
          .border({ width: 1, color: this.palette().cardBorder })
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
    .backgroundColor(this.palette().background)
    .expandSafeArea([SafeAreaType.SYSTEM], [SafeAreaEdge.TOP, SafeAreaEdge.BOTTOM])

      if (this.privacyLocked) {
        AppLockOverlay({
          themePalette: this.palette()
        })
      }
    }
    .width('100%')
    .height('100%')
  }
}
