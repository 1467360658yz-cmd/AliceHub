import { promptAction } from '@kit.ArkUI';
import {
  accentOnSurface,
  createDefaultLightPalette,
  ThemePalette
} from '../model/Theme';
import {
  MIN_PATTERN_DOTS,
  normalizePattern,
  patternsEqual,
  PrivacyService
} from '../services/PrivacyService';
import { CardDivider, TonalIconBox } from './AndroidUiKit';

type PatternStep = 'none' | 'setup_first' | 'setup_confirm' | 'verify_disable' | 'verify_change';

@Component
export struct PrivacySettingsModal {
  @Prop themePalette: ThemePalette = createDefaultLightPalette();
  onCloseModal: () => void = () => {};
  onPrivacyChanged: () => void = () => {};

  @State private secureScreenOn: boolean = false;
  @State private appLockOn: boolean = false;
  @State private patternStep: PatternStep = 'none';
  @State private firstPattern: number[] = [];
  @State private patternHint: string = '';
  @State private patternIsError: boolean = false;

  private patternController: PatternLockController = new PatternLockController();
  private resetTimerId: number = -1;

  aboutToAppear(): void {
    this.syncState();
  }

  aboutToDisappear(): void {
    if (this.resetTimerId >= 0) {
      clearTimeout(this.resetTimerId);
      this.resetTimerId = -1;
    }
  }

  private syncState(): void {
    const svc: PrivacyService = PrivacyService.getInstance();
    this.secureScreenOn = svc.isSecureScreenEnabled();
    this.appLockOn = svc.isAppLockEnabled();
  }

  private tunedAccent(): string {
    return accentOnSurface(this.themePalette.accent, this.themePalette);
  }

  private schedulePatternReset(): void {
    if (this.resetTimerId >= 0) {
      clearTimeout(this.resetTimerId);
    }
    this.resetTimerId = setTimeout(() => {
      this.resetTimerId = -1;
      this.patternController.reset();
    }, 650);
  }

  private beginPatternFlow(step: PatternStep): void {
    this.firstPattern = [];
    this.patternStep = step;
    this.patternIsError = false;
    this.patternHint = this.defaultHintFor(step);
    this.patternController.reset();
  }

  private patternTitleFor(step: PatternStep): string {
    if (step === 'setup_first') {
      return '绘制解锁图案';
    }
    if (step === 'setup_confirm') {
      return '确认解锁图案';
    }
    return '验证当前图案';
  }

  private defaultHintFor(step: PatternStep): string {
    if (step === 'setup_first') {
      return '请至少连接 4 个点';
    }
    if (step === 'setup_confirm') {
      return '请再次绘制以确认图案';
    }
    return '请绘制当前解锁图案';
  }

  private handlePatternComplete(rawInput: Array<number>): void {
    const pattern: number[] = normalizePattern(rawInput);
    if (pattern.length < MIN_PATTERN_DOTS) {
      this.patternIsError = true;
      this.patternHint = '请至少连接 4 个点';
      this.patternController.setChallengeResult(PatternLockChallengeResult.WRONG);
      this.schedulePatternReset();
      return;
    }

    const svc: PrivacyService = PrivacyService.getInstance();
    if (this.patternStep === 'setup_first') {
      this.firstPattern = pattern;
      this.patternStep = 'setup_confirm';
      this.patternIsError = false;
      this.patternHint = this.defaultHintFor('setup_confirm');
      this.patternController.reset();
      return;
    }

    if (this.patternStep === 'setup_confirm') {
      if (patternsEqual(pattern, this.firstPattern)) {
        svc.savePatternAndEnable(pattern);
        this.patternStep = 'none';
        this.syncState();
        this.onPrivacyChanged();
        promptAction.showToast({ message: '已保存应用锁图案' });
      } else {
        this.patternIsError = true;
        this.patternHint = '两次绘制的图案不一致，请重试';
        this.patternController.setChallengeResult(PatternLockChallengeResult.WRONG);
        this.schedulePatternReset();
      }
      return;
    }

    if (this.patternStep === 'verify_disable') {
      if (svc.verifyPattern(pattern)) {
        svc.disableAppLock();
        this.patternStep = 'none';
        this.syncState();
        this.onPrivacyChanged();
        promptAction.showToast({ message: '已关闭应用锁' });
      } else {
        this.patternIsError = true;
        this.patternHint = '图案错误，请重试';
        this.patternController.setChallengeResult(PatternLockChallengeResult.WRONG);
        this.schedulePatternReset();
      }
      return;
    }

    if (this.patternStep === 'verify_change') {
      if (svc.verifyPattern(pattern)) {
        this.firstPattern = [];
        this.patternStep = 'setup_first';
        this.patternIsError = false;
        this.patternHint = this.defaultHintFor('setup_first');
        this.patternController.reset();
      } else {
        this.patternIsError = true;
        this.patternHint = '图案错误，请重试';
        this.patternController.setChallengeResult(PatternLockChallengeResult.WRONG);
        this.schedulePatternReset();
      }
    }
  }

  build() {
    Stack({ alignContent: Alignment.Center }) {
      Column()
        .width('100%')
        .height('100%')
        .backgroundColor('#73000000')
        .onClick(() => {
          if (this.patternStep !== 'none') {
            this.patternStep = 'none';
          } else {
            this.onCloseModal();
          }
        })

      if (this.patternStep === 'none') {
        Column({ space: 14 }) {
          Row({ space: 12 }) {
            TonalIconBox({
              iconRes: $r('app.media.ic_privacy_lock'),
              palette: this.themePalette
            })
            Text('隐私管理设置')
              .fontSize(19)
              .fontWeight(FontWeight.Bold)
              .fontColor(this.themePalette.textPrimary)
              .layoutWeight(1)
          }
          .width('100%')
          .alignItems(VerticalAlign.Center)

          Column() {
            // Row 1: 安全屏幕
            Row({ space: 12 }) {
              Column({ space: 3 }) {
                Text('安全屏幕')
                  .fontSize(15.5)
                  .fontWeight(FontWeight.Medium)
                  .fontColor(this.themePalette.textPrimary)
                Text('最近任务显示空白卡片，应用内无法截屏')
                  .fontSize(12.5)
                  .fontColor(this.themePalette.textSecondary)
              }
              .layoutWeight(1)
              .alignItems(HorizontalAlign.Start)

              Toggle({ type: ToggleType.Switch, isOn: this.secureScreenOn })
                .selectedColor(this.tunedAccent())
                .hitTestBehavior(HitTestMode.None)
            }
            .width('100%')
            .padding({ left: 2, right: 2, top: 12, bottom: 12 })
            .onClick(() => {
              const next: boolean = !this.secureScreenOn;
              PrivacyService.getInstance().setSecureScreenEnabled(next);
              this.syncState();
              this.onPrivacyChanged();
            })

            CardDivider({ palette: this.themePalette })

            // Row 2: 应用锁
            Row({ space: 12 }) {
              Column({ space: 3 }) {
                Text('应用锁')
                  .fontSize(15.5)
                  .fontWeight(FontWeight.Medium)
                  .fontColor(this.themePalette.textPrimary)
                Text('打开应用时需要绘制图案解锁')
                  .fontSize(12.5)
                  .fontColor(this.themePalette.textSecondary)
              }
              .layoutWeight(1)
              .alignItems(HorizontalAlign.Start)

              Toggle({ type: ToggleType.Switch, isOn: this.appLockOn })
                .selectedColor(this.tunedAccent())
                .hitTestBehavior(HitTestMode.None)
            }
            .width('100%')
            .padding({ left: 2, right: 2, top: 12, bottom: 12 })
            .onClick(() => {
              if (this.appLockOn) {
                this.beginPatternFlow('verify_disable');
              } else {
                this.beginPatternFlow('setup_first');
              }
            })

            if (this.appLockOn) {
              CardDivider({ palette: this.themePalette })
              Row() {
                Text('修改解锁图案')
                  .fontSize(14)
                  .fontWeight(FontWeight.Medium)
                  .fontColor(this.tunedAccent())
                  .layoutWeight(1)
                Image($r('app.media.ic_chevron_right'))
                  .width(18)
                  .height(18)
                  .fillColor(this.themePalette.textMuted)
              }
              .width('100%')
              .padding({ left: 2, right: 2, top: 12, bottom: 12 })
              .onClick(() => {
                this.beginPatternFlow('verify_change');
              })
            }
          }
          .width('100%')

          Button('关闭')
            .width('100%')
            .height(42)
            .fontSize(14.5)
            .fontWeight(FontWeight.Medium)
            .fontColor(this.themePalette.textPrimary)
            .backgroundColor(this.themePalette.btnTonal)
            .borderRadius(14)
            .onClick(() => {
              this.onCloseModal();
            })
        }
        .width('90%')
        .constraintSize({ maxWidth: 440 })
        .padding(20)
        .borderRadius(24)
        .backgroundColor(this.themePalette.surfaceDialog)
        .border({ width: 1, color: this.themePalette.cardBorder })
        .onClick(() => {})
      } else {
        Column({ space: 12 }) {
          Text(this.patternTitleFor(this.patternStep))
            .fontSize(18)
            .fontWeight(FontWeight.Bold)
            .fontColor(this.themePalette.textPrimary)

          Text(this.patternHint)
            .fontSize(13)
            .fontColor(this.patternIsError ? '#D32F2F' : this.themePalette.textSecondary)

          PatternLock(this.patternController)
            .sideLength(244)
            .circleRadius(9)
            .regularColor(this.themePalette.textMuted)
            .selectedColor(this.tunedAccent())
            .activeColor(this.tunedAccent())
            .pathColor(this.tunedAccent())
            .pathStrokeWidth(6)
            .autoReset(true)
            .onPatternComplete((input: Array<number>) => {
              this.handlePatternComplete(input);
            })

          Row({ space: 10 }) {
            if (this.patternStep === 'setup_confirm') {
              Button('重新绘制')
                .layoutWeight(1)
                .height(40)
                .fontSize(14)
                .fontColor(this.tunedAccent())
                .backgroundColor(this.themePalette.btnTonal)
                .borderRadius(12)
                .onClick(() => {
                  this.beginPatternFlow('setup_first');
                })
            }
            Button('取消')
              .layoutWeight(1)
              .height(40)
              .fontSize(14)
              .fontColor(this.themePalette.textPrimary)
              .backgroundColor(this.themePalette.btnTonal)
              .borderRadius(12)
              .onClick(() => {
                this.patternStep = 'none';
              })
          }
          .width('100%')
        }
        .width('90%')
        .constraintSize({ maxWidth: 380 })
        .padding(20)
        .borderRadius(24)
        .backgroundColor(this.themePalette.surfaceDialog)
        .border({ width: 1, color: this.themePalette.cardBorder })
        .alignItems(HorizontalAlign.Center)
        .onClick(() => {})
      }
    }
    .width('100%')
    .height('100%')
    .expandSafeArea([SafeAreaType.SYSTEM], [SafeAreaEdge.TOP, SafeAreaEdge.BOTTOM])
  }
}

@Component
export struct AppLockOverlay {
  @Prop themePalette: ThemePalette = createDefaultLightPalette();

  @State private hintText: string = '请绘制图案解锁';
  @State private isError: boolean = false;
  @State private cooldownSeconds: number = 0;

  private patternController: PatternLockController = new PatternLockController();
  private resetTimerId: number = -1;
  private cooldownTimerId: number = -1;

  aboutToAppear(): void {
    this.refreshCooldown();
  }

  aboutToDisappear(): void {
    if (this.resetTimerId >= 0) {
      clearTimeout(this.resetTimerId);
      this.resetTimerId = -1;
    }
    if (this.cooldownTimerId >= 0) {
      clearInterval(this.cooldownTimerId);
      this.cooldownTimerId = -1;
    }
  }

  private tunedAccent(): string {
    return accentOnSurface(this.themePalette.accent, this.themePalette);
  }

  private refreshCooldown(): void {
    const rem: number = PrivacyService.getInstance().remainingCooldownSeconds();
    this.cooldownSeconds = rem;
    if (rem > 0) {
      this.isError = true;
      this.hintText = '错误次数过多，请 ' + String(rem) + ' 秒后重试';
      if (this.cooldownTimerId < 0) {
        this.cooldownTimerId = setInterval(() => {
          const left: number = PrivacyService.getInstance().remainingCooldownSeconds();
          this.cooldownSeconds = left;
          if (left <= 0) {
            if (this.cooldownTimerId >= 0) {
              clearInterval(this.cooldownTimerId);
              this.cooldownTimerId = -1;
            }
            this.isError = false;
            this.hintText = '请绘制图案解锁';
          } else {
            this.hintText = '错误次数过多，请 ' + String(left) + ' 秒后重试';
          }
        }, 500);
      }
    }
  }

  private scheduleReset(): void {
    if (this.resetTimerId >= 0) {
      clearTimeout(this.resetTimerId);
    }
    this.resetTimerId = setTimeout(() => {
      this.resetTimerId = -1;
      this.patternController.reset();
    }, 650);
  }

  private handleUnlockPattern(rawInput: Array<number>): void {
    if (this.cooldownSeconds > 0) {
      this.patternController.reset();
      return;
    }
    const pattern: number[] = normalizePattern(rawInput);
    if (pattern.length < MIN_PATTERN_DOTS) {
      this.isError = true;
      this.hintText = '请至少连接 4 个点';
      this.patternController.setChallengeResult(PatternLockChallengeResult.WRONG);
      this.scheduleReset();
      return;
    }
    const svc: PrivacyService = PrivacyService.getInstance();
    if (svc.verifyPattern(pattern)) {
      this.patternController.reset();
      svc.markUnlocked();
      return;
    }
    this.patternController.setChallengeResult(PatternLockChallengeResult.WRONG);
    this.scheduleReset();
    const cooldown: number = svc.recordFailedAttempt();
    if (cooldown > 0) {
      this.refreshCooldown();
    } else {
      this.isError = true;
      this.hintText = '图案错误，请重试';
    }
  }

  build() {
    Column({ space: 16 }) {
      TonalIconBox({
        iconRes: $r('app.media.ic_privacy_lock'),
        palette: this.themePalette
      })

      Text('应用已锁定')
        .fontSize(20)
        .fontWeight(FontWeight.Bold)
        .fontColor(this.themePalette.textPrimary)

      Text(this.hintText)
        .fontSize(13.5)
        .fontColor(this.isError ? '#D32F2F' : this.themePalette.textSecondary)

      PatternLock(this.patternController)
        .sideLength(268)
        .circleRadius(10)
        .regularColor(this.themePalette.textMuted)
        .selectedColor(this.tunedAccent())
        .activeColor(this.tunedAccent())
        .pathColor(this.tunedAccent())
        .pathStrokeWidth(6)
        .autoReset(true)
        .enabled(this.cooldownSeconds <= 0)
        .opacity(this.cooldownSeconds > 0 ? 0.45 : 1)
        .onPatternComplete((input: Array<number>) => {
          this.handleUnlockPattern(input);
        })
    }
    .width('100%')
    .height('100%')
    .justifyContent(FlexAlign.Center)
    .alignItems(HorizontalAlign.Center)
    .backgroundColor(this.themePalette.background)
    .expandSafeArea([SafeAreaType.SYSTEM], [SafeAreaEdge.TOP, SafeAreaEdge.BOTTOM])
    .hitTestBehavior(HitTestMode.Default)
    .onClick(() => {})
  }
}
