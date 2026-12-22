/**
 * AliceHub Web Player — Built-in 3-Engine AI Live Translation Service
 * Supports OpenAI / DeepSeek / Claude / Gemini / Ollama endpoints via fetch(),
 * LRU caching, live subtitle display, and WASM inject cache submission.
 */

export const AI_STORAGE_KEY = 'alicehub.web.ai.v1';
const MAX_CACHE_ENTRIES = 512;

export const AI_PROVIDER_PRESETS = Object.freeze({
  deepseek: {
    id: 'deepseek',
    label: 'DeepSeek',
    apiUrl: 'https://api.deepseek.com/v1',
    model: 'deepseek-chat',
  },
  openai: {
    id: 'openai',
    label: 'OpenAI',
    apiUrl: 'https://api.openai.com/v1',
    model: 'gpt-4o-mini',
  },
  claude: {
    id: 'claude',
    label: 'Anthropic Claude',
    apiUrl: 'https://api.anthropic.com/v1/messages',
    model: 'claude-3-5-haiku-latest',
  },
  gemini: {
    id: 'gemini',
    label: 'Google Gemini',
    apiUrl: 'https://generativelanguage.googleapis.com/v1beta/openai',
    model: 'gemini-2.0-flash',
  },
  ollama: {
    id: 'ollama',
    label: 'Ollama (Local)',
    apiUrl: 'http://127.0.0.1:11434/v1',
    model: 'qwen2.5:7b',
  },
});

export const DEFAULT_AI_SETTINGS = Object.freeze({
  enabled: false,
  mode: 'both', // 'subtitle' | 'inject' | 'both'
  preset: 'deepseek',
  apiUrl: 'https://api.deepseek.com/v1',
  apiKey: '',
  model: 'deepseek-chat',
  targetLanguage: '简体中文',
  prompt: '',
});

export function normalizeAiSettings(raw = {}) {
  const mode = ['subtitle', 'inject', 'both'].includes(raw?.mode) ? raw.mode : DEFAULT_AI_SETTINGS.mode;
  const preset = typeof raw?.preset === 'string' && raw.preset.trim() ? raw.preset.trim() : DEFAULT_AI_SETTINGS.preset;
  return {
    enabled: Boolean(raw?.enabled),
    mode,
    preset,
    apiUrl: typeof raw?.apiUrl === 'string' && raw.apiUrl.trim() ? raw.apiUrl.trim() : DEFAULT_AI_SETTINGS.apiUrl,
    apiKey: typeof raw?.apiKey === 'string' ? raw.apiKey.trim() : '',
    model: typeof raw?.model === 'string' && raw.model.trim() ? raw.model.trim() : DEFAULT_AI_SETTINGS.model,
    targetLanguage:
      typeof raw?.targetLanguage === 'string' && raw.targetLanguage.trim()
        ? raw.targetLanguage.trim()
        : DEFAULT_AI_SETTINGS.targetLanguage,
    prompt: typeof raw?.prompt === 'string' ? raw.prompt : '',
  };
}

export function loadAiSettings(storage = globalThis.localStorage) {
  try {
    const raw = storage?.getItem?.(AI_STORAGE_KEY);
    if (!raw) return normalizeAiSettings();
    return normalizeAiSettings(JSON.parse(raw));
  } catch {
    return normalizeAiSettings();
  }
}

export function saveAiSettings(settings, storage = globalThis.localStorage) {
  const norm = normalizeAiSettings(settings);
  try {
    storage?.setItem?.(AI_STORAGE_KEY, JSON.stringify(norm));
  } catch {
    // ignore quota errors
  }
  return norm;
}

export function resolveCompletionsEndpoint(rawBaseUrl, preset = '') {
  const trimmed = String(rawBaseUrl || '').trim();
  if (!trimmed || (!trimmed.startsWith('http://') && !trimmed.startsWith('https://'))) {
    throw new Error('Invalid AI API URL');
  }
  let clean = trimmed.replace(/\/+$/, '');
  const lower = clean.toLowerCase();
  if (preset === 'claude' || lower.includes('api.anthropic.com')) {
    if (lower.endsWith('/messages')) return { url: clean, protocol: 'anthropic' };
    if (lower.endsWith('/v1')) return { url: `${clean}/messages`, protocol: 'anthropic' };
    return { url: `${clean}/v1/messages`, protocol: 'anthropic' };
  }
  if (lower.endsWith('/chat/completions')) {
    return { url: clean, protocol: 'openai' };
  }
  if (lower.includes('generativelanguage.googleapis.com')) {
    if (lower.endsWith('/v1beta') || lower.endsWith('/v1')) {
      return { url: `${clean}/openai/chat/completions`, protocol: 'openai' };
    }
    if (!lower.includes('/v1')) {
      return { url: `${clean}/v1beta/openai/chat/completions`, protocol: 'openai' };
    }
  }
  const afterScheme = clean.indexOf('://') + 3;
  const slashIdx = clean.indexOf('/', afterScheme);
  if (slashIdx < 0) {
    return { url: `${clean}/v1/chat/completions`, protocol: 'openai' };
  }
  return { url: `${clean}/chat/completions`, protocol: 'openai' };
}

export function stripThinkTags(text) {
  let out = String(text || '').replace(/<(?:think|thought)>[\s\S]*?<\/(?:think|thought)>/gi, '');
  const openIdx = out.search(/<(?:think|thought)>/i);
  if (openIdx >= 0) out = out.slice(0, openIdx);
  return out.trim();
}

function buildSystemPrompt(settings) {
  const target = settings.targetLanguage || '简体中文';
  let p =
    `You are an accurate, natural visual novel and RPG dialogue translator.\n` +
    `Translate the user's game dialogue into ${target}.\n` +
    `Rules:\n` +
    `- Output ONLY the translated text without notes, explanations, or markdown.\n` +
    `- Keep speaker names, dialogue brackets, line breaks, and numbers faithful.\n` +
    `- If the input is already in ${target}, return it unchanged.`;
  if (settings.prompt && settings.prompt.trim()) {
    p += `\n\nExtra instructions:\n${settings.prompt.trim()}`;
  }
  return p;
}

export function createAiTranslator({ fetchFn = globalThis.fetch } = {}) {
  const cache = new Map();
  const inFlight = new Map();

  function putCache(key, val) {
    if (cache.has(key)) cache.delete(key);
    cache.set(key, val);
    if (cache.size > MAX_CACHE_ENTRIES) {
      const oldest = cache.keys().next().value;
      if (oldest !== undefined) cache.delete(oldest);
    }
  }

  async function translate(sourceText, settings) {
    const trimmed = String(sourceText || '').trim();
    if (!trimmed) return '';
    const norm = normalizeAiSettings(settings);
    const cacheKey = `${norm.targetLanguage}\0${trimmed}`;
    if (cache.has(cacheKey)) return cache.get(cacheKey);
    if (inFlight.has(cacheKey)) return inFlight.get(cacheKey);

    const task = (async () => {
      const { url, protocol } = resolveCompletionsEndpoint(norm.apiUrl, norm.preset);
      const headers = { 'Content-Type': 'application/json' };
      let bodyObj;
      if (protocol === 'anthropic') {
        if (norm.apiKey) headers['x-api-key'] = norm.apiKey;
        headers['anthropic-version'] = '2023-06-01';
        headers['anthropic-dangerous-direct-browser-access'] = 'true';
        bodyObj = {
          model: norm.model,
          max_tokens: Math.max(256, Math.min(2048, trimmed.length * 4 + 192)),
          system: buildSystemPrompt(norm),
          messages: [{ role: 'user', content: trimmed }],
        };
      } else {
        if (norm.apiKey) headers.Authorization = `Bearer ${norm.apiKey}`;
        bodyObj = {
          model: norm.model,
          temperature: 0.2,
          max_tokens: Math.max(256, Math.min(2048, trimmed.length * 4 + 192)),
          messages: [
            { role: 'system', content: buildSystemPrompt(norm) },
            { role: 'user', content: trimmed },
          ],
        };
      }

      const resp = await fetchFn(url, {
        method: 'POST',
        headers,
        body: JSON.stringify(bodyObj),
      });
      if (!resp.ok) {
        const errText = await resp.text().catch(() => '');
        throw new Error(`AI HTTP ${resp.status}${errText ? `: ${errText.slice(0, 140)}` : ''}`);
      }
      const data = await resp.json();
      const rawContent =
        protocol === 'anthropic'
          ? (Array.isArray(data?.content) ? data.content.map((c) => c?.text || '').join('') : '')
          : (data?.choices?.[0]?.message?.content || '');
      const translated = stripThinkTags(rawContent);
      if (!translated) throw new Error('Empty AI translation response');
      putCache(cacheKey, translated);
      return translated;
    })();

    inFlight.set(cacheKey, task);
    try {
      return await task;
    } finally {
      inFlight.delete(cacheKey);
    }
  }

  return {
    translate,
    clearCache: () => cache.clear(),
    getCacheSize: () => cache.size,
  };
}
