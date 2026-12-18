import { hilog } from '@kit.PerformanceAnalysisKit';
import alicehub from 'libalicehub_ohos.so';
import { CancelToken, GlobalSettings } from '../model/Types';
import { httpPostJson, HttpTextResponse } from './HttpUtil';
import { SettingsService } from './SettingsService';
import { CatalogService } from './CatalogService';

const LOG_DOMAIN: number = 0xA11C;
const LOG_TAG: string = 'AiTranslateService';
const MAX_CACHE_ENTRIES: number = 512;

interface ChatMessage {
  role: string;
  content: string;
}

interface ChatCompletionRequest {
  model: string;
  messages: ChatMessage[];
  temperature: number;
  max_tokens: number;
}

interface RawChoiceMessage {
  content?: string;
}

interface RawChoice {
  message?: RawChoiceMessage;
}

interface RawErrorPayload {
  message?: string;
}

interface RawChatCompletionResponse {
  choices?: RawChoice[];
  error?: RawErrorPayload;
}

export class AiTranslateService {
  private static instance: AiTranslateService | null = null;
  private cache: Map<string, string> = new Map<string, string>();
  private inFlight: Set<string> = new Set<string>();
  private activeAttached: boolean = false;

  public static getInstance(): AiTranslateService {
    if (AiTranslateService.instance === null) {
      AiTranslateService.instance = new AiTranslateService();
    }
    return AiTranslateService.instance;
  }

  public resolveCompletionsEndpoint(rawBaseUrl: string): string {
    const trimmed: string = rawBaseUrl.trim();
    if (trimmed.length === 0) {
      throw new Error('API 地址不能为空');
    }
    if (!trimmed.startsWith('http://') && !trimmed.startsWith('https://')) {
      throw new Error('API 地址必须以 http:// 或 https:// 开头');
    }
    let clean: string = trimmed;
    while (clean.endsWith('/')) {
      clean = clean.substring(0, clean.length - 1);
    }
    const lower: string = clean.toLowerCase();
    if (lower.endsWith('/chat/completions')) {
      return clean;
    }
    if (lower.includes('generativelanguage.googleapis.com')) {
      if (lower.endsWith('/v1beta') || lower.endsWith('/v1')) {
        return clean + '/openai/chat/completions';
      }
      if (!lower.includes('/v1')) {
        return clean + '/v1beta/openai/chat/completions';
      }
    }
    const afterScheme: number = clean.indexOf('://') + 3;
    const slashAfterHost: number = clean.indexOf('/', afterScheme);
    if (slashAfterHost < 0) {
      return clean + '/v1/chat/completions';
    }
    return clean + '/chat/completions';
  }

  private defaultTargetLanguage(settings: GlobalSettings): string {
    let language: string = settings.language;
    if (language === 'system') {
      language = CatalogService.getInstance().resolveActiveLanguage();
    }
    if (language === 'en') {
      return 'English';
    }
    if (language === 'ja') {
      return '日本語';
    }
    return '简体中文';
  }

  /** User-entered target language, or the app-language default when left empty. */
  public effectiveTargetLanguage(settings: GlobalSettings): string {
    const custom: string = settings.aiTargetLanguage !== undefined ? settings.aiTargetLanguage.trim() : '';
    if (custom.length > 0) {
      return custom;
    }
    return this.defaultTargetLanguage(settings);
  }

  private cacheKey(sourceText: string, targetLanguage: string): string {
    return targetLanguage + '\u0000' + sourceText.trim();
  }

  private buildSystemPrompt(customPrompt: string, targetLanguage: string): string {
    let prompt: string =
      'You are an accurate, natural visual novel and RPG dialogue translator.\n' +
      'Translate the user\'s game dialogue into ' + targetLanguage + '.\n' +
      'Rules:\n' +
      '- Output ONLY the translated text without notes, explanations, quotes, or markdown.\n' +
      '- Keep speaker names, dialogue brackets, tone, line breaks, and numeric/symbol tokens faithful.\n' +
      '- If the input is already in ' + targetLanguage + ', return it unchanged.';
    const extra: string = customPrompt.trim();
    if (extra.length > 0) {
      prompt += '\n\nExtra instructions:\n' + extra;
    }
    return prompt;
  }

  private stripThinkBlocks(text: string): string {
    let cleaned: string = text.replace(/<(?:think|thought)>[\s\S]*?<\/(?:think|thought)>/gi, '');
    const openIdx: number = cleaned.search(/<(?:think|thought)>/i);
    if (openIdx >= 0) {
      cleaned = cleaned.substring(0, openIdx);
    }
    return cleaned.trim();
  }

  private putCache(key: string, val: string): void {
    if (this.cache.has(key)) {
      this.cache.delete(key);
    }
    this.cache.set(key, val);
    if (this.cache.size > MAX_CACHE_ENTRIES) {
      let firstKey: string | null = null;
      this.cache.forEach((_v: string, k: string) => {
        if (firstKey === null) {
          firstKey = k;
        }
      });
      if (firstKey !== null) {
        this.cache.delete(firstKey);
      }
    }
  }

  public clearCache(): void {
    this.cache.clear();
  }

  public async translateText(
    sourceText: string,
    settings: GlobalSettings,
    cancelToken?: CancelToken
  ): Promise<string> {
    const trimmed: string = sourceText.trim();
    if (trimmed.length === 0) {
      return sourceText;
    }
    const targetLanguage: string = this.effectiveTargetLanguage(settings);
    const key: string = this.cacheKey(trimmed, targetLanguage);
    const cached: string | undefined = this.cache.get(key);
    if (cached !== undefined) {
      return cached;
    }

    const endpoint: string = this.resolveCompletionsEndpoint(settings.aiApiUrl);
    const model: string = settings.aiModel.trim();
    if (model.length === 0) {
      throw new Error('请先在设置中填写 AI 模型名称');
    }

    const maxTokens: number = Math.max(256, Math.min(2048, trimmed.length * 4 + 192));
    const messages: ChatMessage[] = [
      { role: 'system', content: this.buildSystemPrompt(settings.aiPrompt, targetLanguage) },
      { role: 'user', content: trimmed }
    ];
    const reqBody: ChatCompletionRequest = {
      model: model,
      messages: messages,
      temperature: 0.2,
      max_tokens: maxTokens
    };

    const headers: Record<string, string> = {};
    const apiKey: string = settings.aiApiKey.trim();
    if (apiKey.length > 0) {
      headers['Authorization'] = 'Bearer ' + apiKey;
    }

    const resp: HttpTextResponse = await httpPostJson(
      endpoint,
      JSON.stringify(reqBody),
      headers,
      25000,
      cancelToken
    );

    if (resp.statusCode < 200 || resp.statusCode >= 300) {
      let detail: string = 'HTTP ' + resp.statusCode.toString();
      try {
        const errParsed: RawChatCompletionResponse = JSON.parse(resp.body) as RawChatCompletionResponse;
        if (errParsed.error !== undefined && errParsed.error.message !== undefined && errParsed.error.message.length > 0) {
          detail = detail + ': ' + errParsed.error.message;
        }
      } catch (_e) {
        // Keep HTTP code detail
      }
      throw new Error('AI 翻译请求失败 (' + detail + ')');
    }

    let parsed: RawChatCompletionResponse;
    try {
      parsed = JSON.parse(resp.body) as RawChatCompletionResponse;
    } catch (_err) {
      throw new Error('AI 接口返回格式无效');
    }

    const choices: RawChoice[] = parsed.choices !== undefined ? parsed.choices : [];
    const content: string = choices.length > 0 && choices[0].message !== undefined && choices[0].message.content !== undefined
      ? choices[0].message.content
      : '';
    const translated: string = this.stripThinkBlocks(content);
    if (translated.length === 0) {
      throw new Error('AI 接口返回内容为空');
    }
    this.putCache(key, translated);
    return translated;
  }

  public async testConnection(settings: GlobalSettings): Promise<string> {
    const startMs: number = Date.now();
    const testSource: string = 'こんにちは、世界！';
    this.cache.delete(this.cacheKey(testSource, this.effectiveTargetLanguage(settings)));
    const out: string = await this.translateText(testSource, settings);
    const elapsed: number = Date.now() - startMs;
    return '连接成功 (' + elapsed.toString() + ' ms): ' + out;
  }

  public attachToNativeBridge(enabledForGame: boolean): void {
    const globalSettings: GlobalSettings = SettingsService.getInstance().getGlobalSettings();
    const canRun: boolean = enabledForGame && globalSettings.aiApiUrl.trim().length > 0 && globalSettings.aiModel.trim().length > 0;
    try {
      alicehub.setAiTranslateEnabled(canRun, globalSettings.aiPrefetch);
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      hilog.warn(LOG_DOMAIN, LOG_TAG, 'setAiTranslateEnabled failed: %{public}s', msg);
    }

    if (!canRun) {
      this.detachFromNativeBridge();
      return;
    }

    this.activeAttached = true;
    try {
      alicehub.setAiTranslateCallback((sourceText: string) => {
        this.handleNativeTranslateRequest(sourceText);
      });
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      hilog.error(LOG_DOMAIN, LOG_TAG, 'setAiTranslateCallback failed: %{public}s', msg);
    }
  }

  public detachFromNativeBridge(): void {
    this.activeAttached = false;
    this.inFlight.clear();
    try {
      alicehub.setAiTranslateCallback(null);
      alicehub.setAiTranslateEnabled(false, false);
    } catch (_err) {
      // Ignore during teardown
    }
  }

  private handleNativeTranslateRequest(sourceText: string): void {
    if (!this.activeAttached) {
      return;
    }
    const trimmed: string = sourceText.trim();
    if (trimmed.length === 0) {
      return;
    }
    const settings: GlobalSettings = SettingsService.getInstance().getGlobalSettings();
    const key: string = this.cacheKey(trimmed, this.effectiveTargetLanguage(settings));
    const cached: string | undefined = this.cache.get(key);
    if (cached !== undefined) {
      try {
        alicehub.submitAiTranslation(sourceText, cached);
      } catch (_e) {
        // Ignore
      }
      return;
    }
    if (this.inFlight.has(key)) {
      return;
    }
    this.inFlight.add(key);
    this.translateText(sourceText, settings)
      .then((translated: string) => {
        this.inFlight.delete(key);
        if (this.activeAttached && translated.length > 0) {
          try {
            alicehub.submitAiTranslation(sourceText, translated);
          } catch (_e) {
            // Ignore
          }
        }
      })
      .catch((err: Error) => {
        this.inFlight.delete(key);
        hilog.warn(LOG_DOMAIN, LOG_TAG, 'AI translation error: %{public}s', err.message);
      });
  }
}
