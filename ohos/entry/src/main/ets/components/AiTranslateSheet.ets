import { promptAction } from '@kit.ArkUI';
import {
  accentCardWashStart,
  accentOnSurface,
  contrastOnColor,
  createDefaultLightPalette,
  ThemePalette,
  tonalButtonBg,
  withAlphaHex
} from '../model/Theme';
import {
  cloneGlobalSettings,
  createDefaultGlobalSettings,
  GlobalSettings
} from '../model/Types';
import { AiTranslateService } from '../services/AiTranslateService';
import { SettingsService } from '../services/SettingsService';
import {
  CardDivider,
  SectionHeader,
  StatusChip,
  TonalIconBox
} from './AndroidUiKit';

interface AiProviderPreset {
  id: string;
  label: string;
  baseUrl: string;
  defaultModel: string;
  requiresKey: boolean;
}

const AI_PROVIDER_PRESETS: AiProviderPreset[] = [
  {
    id: 'deepseek',
    label: 'DeepSeek',
    baseUrl: 'https://api.deepseek.com/v1',
    defaultModel: 'deepseek-chat',
    requiresKey: true
  },
  {
    id: 'openai',
    label: 'OpenAI',
    baseUrl: 'https://api.openai.com/v1',
    defaultModel: 'gpt-4o-mini',
    requiresKey: true
  },
  {
    id: 'gemini',
    label: 'Gemini',
    baseUrl: 'https://generativelanguage.googleapis.com/v1beta/openai',
    defaultModel: 'gemini-2.5-flash',
    requiresKey: true
  },
  {
    id: 'claude',
    label: 'Claude',
    baseUrl: 'https://api.anthropic.com/v1',
    defaultModel: 'claude-haiku-4-5',
    requiresKey: true
  },
  {
    id: 'qwen',
    label: '通义千问',
    baseUrl: 'https://dashscope.aliyuncs.com/compatible-mode/v1',
    defaultModel: 'qwen-turbo',
    requiresKey: true
  },
  {
    id: 'zhipu',
    label: '智谱 GLM',
    baseUrl: 'https://open.bigmodel.cn/api/paas/v4',
    defaultModel: 'glm-4-flash',
    requiresKey: true
  },
  {
    id: 'kimi',
    label: 'Kimi',
    baseUrl: 'https://api.moonshot.cn/v1',
    defaultModel: 'moonshot-v1-8k',
    requiresKey: true
  },
  {
    id: 'siliconflow',
    label: '硅基流动',
    baseUrl: 'https://api.siliconflow.cn/v1',
    defaultModel: 'Qwen/Qwen2.5-7B-Instruct',
    requiresKey: true
  },
  {
    id: 'openrouter',
    label: 'OpenRouter',
    baseUrl: 'https://openrouter.ai/api/v1',
    defaultModel: 'google/gemini-2.5-flash',
    requiresKey: true
  },
  {
    id: 'sakura',
    label: 'SakuraLLM',
    baseUrl: 'http://127.0.0.1:8080/v1',
    defaultModel: 'sakura',
    requiresKey: false
  },
  {
    id: 'ollama',
    label: 'Ollama',
    baseUrl: 'http://127.0.0.1:11434/v1',
    defaultModel: 'qwen2.5:7b',
    requiresKey: false
  }
];

@Component
export struct AiTranslateSheet {
  @Prop gameTitle: string = '';
  @Prop accentHex: string = '';
  @Prop showGameToggle: boolean = false;
  @Prop gameAiEnabled: boolean = false;
  @Prop palette: ThemePalette = createDefaultLightPalette();

  onClose: () => void = () => {};
  onToggleGameAi: (enabled: boolean) => void = (_enabled: boolean) => {};
  onConfigSaved: () => void = () => {};

  @State private draft: GlobalSettings = createDefaultGlobalSettings();
  @State private showApiKey: boolean = false;
  @State private testing: boolean = false;
  @State private testResult: string = '';
  @State private testIsError: boolean = false;

  aboutToAppear(): void {
    SettingsService.getInstance().ensureInit();
    this.draft = SettingsService.getInstance().getGlobalSettings();
  }

  private resolvedAccent(): string {
    return this.accentHex.length > 0 ? this.accentHex : this.palette.accent;
  }

  private tunedAccent(): string {
    return accentOnSurface(this.resolvedAccent(), this.palette);
  }

  private isPresetSelected(preset: AiProviderPreset): boolean {
    if (this.draft.aiProviderPreset === preset.id) {
      return true;
    }
    return this.draft.aiApiUrl.trim().toLowerCase() === preset.baseUrl.toLowerCase();
  }

  private applyPreset(preset: AiProviderPreset): void {
    const next: GlobalSettings = cloneGlobalSettings(this.draft);
    next.aiProviderPreset = preset.id;
    next.aiApiUrl = preset.baseUrl;
    next.aiModel = preset.defaultModel;
    this.draft = next;
    promptAction.showToast({ message: '已填充 ' + preset.label + ' 预设' });
  }

  private handleSaveConfig(showToast: boolean): void {
    const next: GlobalSettings = cloneGlobalSettings(this.draft);
    next.aiApiUrl = next.aiApiUrl.trim();
    next.aiApiKey = next.aiApiKey.trim();
    next.aiModel = next.aiModel.trim();
    next.aiTargetLanguage = next.aiTargetLanguage.trim();
    this.draft = next;
    SettingsService.getInstance().saveGlobalSettings(next);
    this.onConfigSaved();
    if (showToast) {
      promptAction.showToast({ message: 'AI 翻译配置已保存' });
    }
  }

  private handleTestConnection(): void {
    if (this.testing) {
      return;
    }
    this.handleSaveConfig(false);
    this.testing = true;
    this.testIsError = false;
    this.testResult = '正在测试连接…';

    AiTranslateService.getInstance().testConnection(this.draft)
      .then((msg: string) => {
        this.testing = false;
        this.testIsError = false;
        this.testResult = msg;
      })
      .catch((err: Error) => {
        this.testing = false;
        this.testIsError = true;
        this.testResult = '连接失败: ' + err.message;
      });
  }

  private handleClearCache(): void {
    AiTranslateService.getInstance().clearCache();
    promptAction.showToast({ message: 'AI 翻译缓存已清空' });
  }

  private configReadySummary(): string {
    if (this.draft.aiApiUrl.trim().length > 0 && this.draft.aiModel.trim().length > 0) {
      return this.draft.aiModel.trim();
    }
    return '尚未配置接口';
  }

  private effectiveTargetPreview(): string {
    return AiTranslateService.getInstance().effectiveTargetLanguage(this.draft);
  }

  build() {
    Column() {
      // Flat Android Top App Bar
      Row({ space: 6 }) {
        Stack({ alignContent: Alignment.Center }) {
          Image($r('app.media.ic_arrow_back'))
            .width(22)
            .height(22)
            .objectFit(ImageFit.Contain)
            .fillColor(this.palette.textPrimary)
        }
        .width(40)
        .height(40)
        .borderRadius(20)
        .onClick(() => {
          this.onClose();
        })

        Text('AI 机器翻译')
          .fontSize(20)
          .fontWeight(FontWeight.Bold)
          .fontColor(this.palette.textPrimary)
          .maxLines(1)
          .textOverflow({ overflow: TextOverflow.Ellipsis })
          .layoutWeight(1)
      }
      .width('100%')
      .height(56)
      .padding({ left: 8, right: 16 })
      .backgroundColor(this.palette.background)
      .alignItems(VerticalAlign.Center)

      Scroll() {
        Column({ space: 12 }) {
          // Card 1: Per-game master toggle (only when opened from GameDetailPage)
          if (this.showGameToggle) {
            Column({ space: 12 }) {
              Row({ space: 12 }) {
                TonalIconBox({
                  iconRes: $r('app.media.ic_language'),
                  accentHex: this.resolvedAccent(),
                  palette: this.palette,
                  boxSize: 42,
                  glyphSize: 21,
                  boxRadius: 13
                })

                Column({ space: 4 }) {
                  Text('为本游戏开启 AI 实时翻译')
                    .fontSize(16)
                    .fontWeight(FontWeight.Bold)
                    .fontColor(this.palette.textPrimary)

                  Text(
                    (this.gameTitle.length > 0 ? this.gameTitle + ' · ' : '') +
                    '当前模型: ' + this.configReadySummary()
                  )
                    .fontSize(12)
                    .fontColor(this.palette.textSecondary)
                    .maxLines(2)
                    .textOverflow({ overflow: TextOverflow.Ellipsis })
                }
                .layoutWeight(1)
                .alignItems(HorizontalAlign.Start)

                Toggle({ type: ToggleType.Switch, isOn: this.gameAiEnabled })
                  .selectedColor(this.tunedAccent())
                  .onChange((isOn: boolean) => {
                    if (isOn !== this.gameAiEnabled) {
                      this.onToggleGameAi(isOn);
                    }
                  })
              }
              .width('100%')
              .alignItems(VerticalAlign.Center)

              Row({ space: 6 }) {
                StatusChip({
                  label: this.gameAiEnabled ? '已开启' : '已关闭',
                  customAccentHex: this.gameAiEnabled ? this.resolvedAccent() : '',
                  tone: 'neutral',
                  showDot: true,
                  palette: this.palette,
                  chipFontSize: 11.5
                })
                StatusChip({
                  label: '实时脚本注入翻译',
                  tone: 'neutral',
                  palette: this.palette,
                  chipFontSize: 11.5
                })
              }
            }
            .width('100%')
            .padding(16)
            .borderRadius(20)
            .backgroundColor(this.palette.surface)
            .linearGradient({
              direction: GradientDirection.Right,
              colors: [
                [accentCardWashStart(this.resolvedAccent(), this.palette.isDark), 0.0],
                [withAlphaHex(this.resolvedAccent(), 0), 0.58],
                [withAlphaHex(this.resolvedAccent(), 0), 1.0]
              ]
            })
            .border({ width: 1, color: this.palette.cardBorder })
          }

          // Card 2: Global OpenAI-Compatible API Config
          SectionHeader({
            headerTitle: 'OpenAI 兼容接口（全局共享）',
            accentHex: this.resolvedAccent(),
            topSpacing: 4,
            palette: this.palette
          })

          Column({ space: 12 }) {
            Text('选择服务商预设快速填充 Base URL 与默认模型，也可自定义任意 OpenAI 兼容接口。')
              .fontSize(12)
              .lineHeight(17)
              .fontColor(this.palette.textMuted)
              .width('100%')

            // Horizontal Scrollable Provider Preset Chips
            Scroll() {
              Row({ space: 8 }) {
                ForEach(AI_PROVIDER_PRESETS, (preset: AiProviderPreset) => {
                  Text(preset.label)
                    .fontSize(12.5)
                    .fontWeight(FontWeight.Medium)
                    .fontColor(
                      this.isPresetSelected(preset)
                        ? contrastOnColor(this.tunedAccent())
                        : this.palette.textSecondary
                    )
                    .backgroundColor(
                      this.isPresetSelected(preset)
                        ? this.tunedAccent()
                        : this.palette.surfaceVariant
                    )
                    .border({
                      width: 1,
                      color: this.isPresetSelected(preset) ? this.tunedAccent() : this.palette.divider
                    })
                    .padding({ left: 13, right: 13, top: 7, bottom: 7 })
                    .borderRadius(100)
                    .onClick(() => {
                      this.applyPreset(preset);
                    })
                }, (preset: AiProviderPreset) => preset.id)
              }
            }
            .scrollable(ScrollDirection.Horizontal)
            .scrollBar(BarState.Off)
            .width('100%')

            // Base URL Input
            Column({ space: 5 }) {
              Text('API Base URL')
                .fontSize(12.5)
                .fontWeight(FontWeight.Medium)
                .fontColor(this.palette.textSecondary)
                .width('100%')

              TextInput({ placeholder: 'https://api.deepseek.com/v1', text: this.draft.aiApiUrl })
                .width('100%')
                .height(42)
                .fontSize(14)
                .fontColor(this.palette.textPrimary)
                .placeholderColor(this.palette.textMuted)
                .backgroundColor(this.palette.surfaceVariant)
                .borderRadius(12)
                .padding({ left: 12, right: 12 })
                .onChange((val: string) => {
                  const next: GlobalSettings = cloneGlobalSettings(this.draft);
                  next.aiApiUrl = val;
                  this.draft = next;
                })
            }
            .width('100%')

            // API Key Input with Show/Hide toggle
            Column({ space: 5 }) {
              Row() {
                Text('API Key')
                  .fontSize(12.5)
                  .fontWeight(FontWeight.Medium)
                  .fontColor(this.palette.textSecondary)
                  .layoutWeight(1)

                Text(this.showApiKey ? '隐藏' : '显示')
                  .fontSize(12)
                  .fontWeight(FontWeight.Medium)
                  .fontColor(this.tunedAccent())
                  .onClick(() => {
                    this.showApiKey = !this.showApiKey;
                  })
              }
              .width('100%')

              TextInput({ placeholder: 'sk-... (本地 Ollama / SakuraLLM 可留空)', text: this.draft.aiApiKey })
                .type(this.showApiKey ? InputType.Normal : InputType.Password)
                .width('100%')
                .height(42)
                .fontSize(14)
                .fontColor(this.palette.textPrimary)
                .placeholderColor(this.palette.textMuted)
                .backgroundColor(this.palette.surfaceVariant)
                .borderRadius(12)
                .padding({ left: 12, right: 12 })
                .onChange((val: string) => {
                  const next: GlobalSettings = cloneGlobalSettings(this.draft);
                  next.aiApiKey = val;
                  this.draft = next;
                })
            }
            .width('100%')

            // Model Name Input
            Column({ space: 5 }) {
              Text('模型名称 (Model)')
                .fontSize(12.5)
                .fontWeight(FontWeight.Medium)
                .fontColor(this.palette.textSecondary)
                .width('100%')

              TextInput({ placeholder: 'deepseek-chat', text: this.draft.aiModel })
                .width('100%')
                .height(42)
                .fontSize(14)
                .fontColor(this.palette.textPrimary)
                .placeholderColor(this.palette.textMuted)
                .backgroundColor(this.palette.surfaceVariant)
                .borderRadius(12)
                .padding({ left: 12, right: 12 })
                .onChange((val: string) => {
                  const next: GlobalSettings = cloneGlobalSettings(this.draft);
                  next.aiModel = val;
                  this.draft = next;
                })
            }
            .width('100%')

            // Target language input; blank on disk falls back to the app language.
            Column({ space: 5 }) {
              Text('目标语言')
                .fontSize(12.5)
                .fontWeight(FontWeight.Medium)
                .fontColor(this.palette.textSecondary)
                .width('100%')

              TextInput({
                placeholder: '留空跟随应用语言（当前：' + this.effectiveTargetPreview() + '）',
                text: this.draft.aiTargetLanguage
              })
                .width('100%')
                .height(42)
                .fontSize(14)
                .fontColor(this.palette.textPrimary)
                .placeholderColor(this.palette.textMuted)
                .backgroundColor(this.palette.surfaceVariant)
                .borderRadius(12)
                .padding({ left: 12, right: 12 })
                .onChange((val: string) => {
                  const next: GlobalSettings = cloneGlobalSettings(this.draft);
                  next.aiTargetLanguage = val;
                  this.draft = next;
                })
            }
            .width('100%')

            // Custom Prompt / Glossary Input
            Column({ space: 5 }) {
              Text('自定义提示词 / 术语表 (可选)')
                .fontSize(12.5)
                .fontWeight(FontWeight.Medium)
                .fontColor(this.palette.textSecondary)
                .width('100%')

              TextArea({
                placeholder: '例如：ランス => 兰斯，シィル => 希露，保持角色口吻与轻松吐槽风格…',
                text: this.draft.aiPrompt
              })
                .width('100%')
                .height(84)
                .fontSize(13.5)
                .fontColor(this.palette.textPrimary)
                .placeholderColor(this.palette.textMuted)
                .backgroundColor(this.palette.surfaceVariant)
                .borderRadius(12)
                .padding(12)
                .onChange((val: string) => {
                  const next: GlobalSettings = cloneGlobalSettings(this.draft);
                  next.aiPrompt = val;
                  this.draft = next;
                })
            }
            .width('100%')

            CardDivider({ palette: this.palette, insetHorizontal: 0 })

            // Prefetch Switch Row
            Row({ space: 10 }) {
              Column({ space: 2 }) {
                Text('对话预取加速 (Prefetch)')
                  .fontSize(14.5)
                  .fontWeight(FontWeight.Medium)
                  .fontColor(this.palette.textPrimary)
                Text('提前并发翻译后续台词并缓存，显著减少翻页等待延迟')
                  .fontSize(12)
                  .fontColor(this.palette.textMuted)
              }
              .layoutWeight(1)
              .alignItems(HorizontalAlign.Start)

              Toggle({ type: ToggleType.Switch, isOn: this.draft.aiPrefetch })
                .selectedColor(this.tunedAccent())
                .onChange((isOn: boolean) => {
                  const next: GlobalSettings = cloneGlobalSettings(this.draft);
                  next.aiPrefetch = isOn;
                  this.draft = next;
                })
            }
            .width('100%')
            .alignItems(VerticalAlign.Center)

            // Save & Test Buttons
            Row({ space: 10 }) {
              Button('保存配置')
                .layoutWeight(1)
                .height(44)
                .fontSize(14.5)
                .fontWeight(FontWeight.Medium)
                .fontColor(contrastOnColor(this.tunedAccent()))
                .backgroundColor(this.tunedAccent())
                .borderRadius(14)
                .onClick(() => {
                  this.handleSaveConfig(true);
                })

              Button(this.testing ? '测试中…' : '测试连接')
                .layoutWeight(1)
                .height(44)
                .fontSize(14.5)
                .fontWeight(FontWeight.Medium)
                .fontColor(this.tunedAccent())
                .backgroundColor(tonalButtonBg(this.resolvedAccent(), this.palette))
                .borderRadius(14)
                .enabled(!this.testing)
                .opacity(this.testing ? 0.55 : 1.0)
                .onClick(() => {
                  this.handleTestConnection();
                })
            }
            .width('100%')

            Button('清空缓存')
              .width('100%')
              .height(40)
              .fontSize(13.5)
              .fontWeight(FontWeight.Medium)
              .fontColor(this.palette.textSecondary)
              .backgroundColor(this.palette.btnTonal)
              .borderRadius(12)
              .onClick(() => {
                this.handleClearCache();
              })

            if (this.testResult.length > 0) {
              Text(this.testResult)
                .fontSize(12.5)
                .lineHeight(18)
                .fontColor(this.testIsError ? this.palette.danger : this.palette.success)
                .width('100%')
                .padding(12)
                .borderRadius(12)
                .backgroundColor(this.testIsError ? this.palette.dangerBg : this.palette.successBg)
            }
          }
          .width('100%')
          .padding(16)
          .borderRadius(20)
          .backgroundColor(this.palette.surface)
          .border({ width: 1, color: this.palette.cardBorder })
        }
        .padding({ left: 16, right: 16, top: 6, bottom: 28 })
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
