/**
 * AliceHub Web Player — Unified WASM Runtime Launcher (xsystem4 / xsystem35 / system3)
 */

import { ENGINES } from './detect.js';
import { createLazyFs, ensureFsDir } from './lazyfs.js';
import {
  createPlaybackAudioContext,
  createXSystem35Bridge,
  PCM_WORKLET_PROCESSOR_CODE,
} from './audio_bridge.js';
import { acquireSaveWriter, exportLiveSaveZip, mountGameSaves, openIdbfsDb } from './storage.js';
import { fetchAssetWithCache } from './asset_cache.js';
import { isLaunchConfigContent } from './rance10_uid.js';

const ENGINE_SCRIPTS = Object.freeze({
  [ENGINES.XSYSTEM4]: './engines/xsystem4.js',
  [ENGINES.XSYSTEM35]: './engines/xsystem35.js',
  [ENGINES.SYSTEM3]: './engines/system3.js',
});

const GOTHIC_FONT_URL = './assets/fonts/MTLc3m.ttf';
const CJK_FONT_URL = './assets/fonts/NotoSansCJK-Regular.ttc';
const LEGACY_CJK_FALLBACK_FONT_URL = './assets/fonts/HanaMinA.ttf';
const MDA_MANIFEST_URL = './assets/mda/manifest.json';
const MDA_BASE_URL = './assets/mda/';
const SCREENSHOT_TMP_PATH = '/tmp/alicehub_shot.png';

// Session-cached shared static assets
let cachedGothicFont = null; // Uint8Array | false | null
let cachedCjkFont = null; // { bytes: Uint8Array, filename: string } | false | null
let cachedMdaFiles = null; // Map<string, Uint8Array> | null

/**
 * Build exact verified CLI arguments for each AliceHub engine.
 * Exported as a pure function for unit testing.
 */
export function buildEngineArgs(game, options = {}) {
  const { hasGothicFont = false, hasCjkFont = false, hasCustomFont = false, encoding = 'auto' } = options;
  const saveDir = `/save/${game.saveKey}`;
  const cleanEncoding = typeof encoding === 'string' ? encoding.trim().toLowerCase() : 'auto';
  const validEncoding = ['sjis', 'gbk', 'utf8'].includes(cleanEncoding) ? cleanEncoding : null;

  if (game.engine === ENGINES.XSYSTEM4) {
    const args = ['--save-folder', saveDir];
    if (validEncoding) {
      args.push('--encoding', validEncoding);
    }
    if (hasCustomFont) {
      // Explicit user font override: sets user_font_loaded so .fnl bitmap fonts
      // substitute cleanly and overrides .xsys4rc font paths while retaining CJK fallback.
      args.push('--font-gothic', '/fonts/custom.ttf', '--font-mincho', '/fonts/custom.ttf');
    } else if (hasGothicFont && !hasCjkFont) {
      // When the bundled CJK font (NotoSansCJK-Regular.ttc / HanaMinA.ttf) is mounted
      // without a custom font, leave CLI font overrides unset so xsystem4 selects
      // primary vs. SC fallback automatically via XSYSTEM4_FONT_* env vars.
      args.push('--font-gothic', '/fonts/MTLc3m.ttf', '--font-mincho', '/fonts/MTLc3m.ttf');
    }
    if (game.activeIni) {
      args.push(`/game/${game.activeIni}`);
    } else if (game.codeFile) {
      args.push(`/game/${game.codeFile}`);
    } else {
      args.push('/game');
    }
    return args;
  }

  if (game.engine === ENGINES.XSYSTEM35) {
    const args = ['-gamedir', '/game', '-savedir', saveDir];
    if (validEncoding) {
      args.push('-encoding', validEncoding);
    }
    if (hasCustomFont) {
      args.push('-ttfont_gothic', '/fonts/custom.ttf', '-ttfont_mincho', '/fonts/custom.ttf');
    }
    if (game.xsystem35Gr) {
      args.push('-gamefile', game.xsystem35Gr);
    }
    return args;
  }

  if (game.engine === ENGINES.SYSTEM3) {
    // Trailing slash required so system3 uses this exact directory as savedir
    return ['-gamedir', '/game', '-savedir', `${saveDir}/`];
  }

  throw new Error(`Unsupported engine: ${game.engine}`);
}

async function fetchBinaryOptional(url, onProgress = null) {
  try {
    const res = await fetchAssetWithCache(url, { onProgress });
    return res?.bytes || null;
  } catch {
    return null;
  }
}

async function loadSharedGothicFont(onProgress = null) {
  if (cachedGothicFont instanceof Uint8Array) return cachedGothicFont;
  const bytes = await fetchBinaryOptional(GOTHIC_FONT_URL, onProgress);
  if (bytes) cachedGothicFont = bytes;
  return bytes;
}

async function loadSharedCjkFont(onProgress = null) {
  if (cachedCjkFont && cachedCjkFont.bytes instanceof Uint8Array) return cachedCjkFont;
  const notoBytes = await fetchBinaryOptional(CJK_FONT_URL, onProgress);
  if (notoBytes) {
    cachedCjkFont = { bytes: notoBytes, filename: 'NotoSansCJK-Regular.ttc' };
    return cachedCjkFont;
  }
  const legacyBytes = await fetchBinaryOptional(LEGACY_CJK_FALLBACK_FONT_URL, onProgress);
  if (legacyBytes) {
    cachedCjkFont = { bytes: legacyBytes, filename: 'HanaMinA.ttf' };
    return cachedCjkFont;
  }
  return null;
}

export function clearRuntimeAssetMemoryCache() {
  cachedGothicFont = null;
  cachedCjkFont = null;
  cachedMdaFiles = null;
}

async function loadSystem3MdaAssets() {
  if (cachedMdaFiles) return cachedMdaFiles;
  const map = new Map();
  try {
    const resp = await fetch(MDA_MANIFEST_URL);
    if (!resp.ok) {
      cachedMdaFiles = map;
      return map;
    }
    const manifest = await resp.json();
    const list = Array.isArray(manifest)
      ? manifest
      : Array.isArray(manifest?.files)
        ? manifest.files
        : [];

    // Fetch with bounded concurrency (6)
    const concurrency = 6;
    let cursor = 0;
    async function worker() {
      while (cursor < list.length) {
        const idx = cursor++;
        const rawName = String(list[idx] || '').trim();
        const segments = rawName.replace(/\\/g, '/').split('/');
        if (
          !rawName ||
          rawName.includes('\0') ||
          rawName.includes('/') ||
          rawName.includes('\\') ||
          segments.includes('..') ||
          rawName === '.'
        ) {
          continue;
        }
        const bytes = await fetchBinaryOptional(`${MDA_BASE_URL}${encodeURIComponent(rawName)}`);
        if (bytes) {
          map.set(rawName, bytes);
        }
      }
    }
    await Promise.all(Array.from({ length: Math.min(concurrency, list.length) }, () => worker()));
  } catch {
    // Graceful fallback if manifest absent
  }
  if (map.size > 0) {
    cachedMdaFiles = map;
  }
  return map;
}

async function loadEngineFactory(engine) {
  const url = ENGINE_SCRIPTS[engine];
  if (!url) {
    throw new Error(`Unknown engine: ${engine}`);
  }

  // Try native ES module import directly (no upfront HEAD RTT probe)
  try {
    const resolvedUrl =
      typeof document !== 'undefined' && document.baseURI
        ? new URL(url, document.baseURI).href
        : new URL(`../${url.replace(/^\.\//, '')}`, import.meta.url).href;
    const mod = await import(/* @vite-ignore */ resolvedUrl);
    if (typeof mod?.default === 'function') return mod.default;
    for (const key of ['createModule', 'createXSystem4', 'createXSystem35', 'createSystem3']) {
      if (typeof mod?.[key] === 'function') return mod[key];
    }
  } catch (importErr) {
    // Fall through to classic script-tag modularized loader if file is not an ES module
    if (importErr?.code === 'ENGINE_MISSING') throw importErr;
  }

  if (typeof document === 'undefined') {
    const err = new Error(`Engine script not found: ${url}`);
    err.code = 'ENGINE_MISSING';
    err.url = url;
    throw err;
  }

  // Fallback: load as classic script and inspect global factory
  const globalNames = {
    [ENGINES.XSYSTEM4]: ['createXSystem4', 'XSystem4', 'Module'],
    [ENGINES.XSYSTEM35]: ['createXSystem35', 'XSystem35', 'Module'],
    [ENGINES.SYSTEM3]: ['createSystem3', 'System3', 'Module'],
  }[engine];

  await new Promise((resolve, reject) => {
    const script = document.createElement('script');
    script.src = url;
    script.async = true;
    script.onload = () => resolve();
    script.onerror = () => {
      const err = new Error(`Failed to load engine script: ${url}`);
      err.code = 'ENGINE_MISSING';
      err.url = url;
      reject(err);
    };
    document.head.appendChild(script);
  });

  for (const name of globalNames) {
    if (typeof globalThis[name] === 'function') {
      return globalThis[name];
    }
  }
  const err = new Error(`Engine module did not export a factory function: ${url}`);
  err.code = 'ENGINE_MISSING';
  err.url = url;
  throw err;
}

function writeStringToWasm(wasmModule, str) {
  if (typeof wasmModule.stringToNewUTF8 === 'function') {
    return wasmModule.stringToNewUTF8(str);
  }
  if (typeof wasmModule.allocateUTF8 === 'function') {
    return wasmModule.allocateUTF8(str);
  }
  const bytes = new TextEncoder().encode(str + '\0');
  if (typeof wasmModule._malloc === 'function' && wasmModule.HEAPU8) {
    const ptr = wasmModule._malloc(bytes.length);
    if (ptr) {
      wasmModule.HEAPU8.set(bytes, ptr);
      return ptr;
    }
  }
  return 0;
}

function readOwnedWasmString(wasmModule, ptr) {
  if (!ptr || !wasmModule) return null;
  try {
    return typeof wasmModule.UTF8ToString === 'function' ? wasmModule.UTF8ToString(ptr) : null;
  } finally {
    if (typeof wasmModule._free === 'function') {
      try {
        wasmModule._free(ptr);
      } catch {
        // ignore
      }
    }
  }
}

function readBorrowedWasmString(wasmModule, ptr) {
  if (!ptr || !wasmModule || typeof wasmModule.UTF8ToString !== 'function') return '';
  return wasmModule.UTF8ToString(ptr) || '';
}

function safeParseJson(text, fallback = null) {
  if (!text) return fallback;
  try {
    return JSON.parse(text);
  } catch {
    return fallback;
  }
}

export function dispatchSyntheticKey(target, code, key, keyCode, down) {
  const type = down ? 'keydown' : 'keyup';
  const ev = new KeyboardEvent(type, {
    code,
    key,
    keyCode,
    which: keyCode,
    bubbles: true,
    cancelable: true,
    ctrlKey: code === 'ControlLeft' ? down : false,
  });
  // Dispatch ONCE: bubbling on a connected canvas already reaches document & window,
  // preventing double key presses on SDL2 Emscripten listeners.
  if (target && (target.isConnected !== false)) {
    target.dispatchEvent(ev);
  } else if (typeof window !== 'undefined') {
    window.dispatchEvent(ev);
  }
}

/**
 * Build initial Emscripten Module.ENV variables before engine main() runs.
 * Passing startup preferences via ENV ensures asynchronous startup (e.g. LAZYFS
 * index reads in xsystem35 dri_init) preserves user settings instead of resetting them.
 */
export function buildInitialEnv(engine, {
  customFontPath = null,
  gothicFontPath = null,
  cjkFontPath = null,
  initialMixer = null,
  initialUpscaler = null,
  initialUiScale = null,
  initialFontAdj = null,
} = {}) {
  const env = { HOME: '/save' };
  const resolvedGothic = customFontPath || gothicFontPath || cjkFontPath || null;
  const resolvedCjk = cjkFontPath || gothicFontPath || resolvedGothic;
  const fallbackFont = cjkFontPath || gothicFontPath || null;
  if (resolvedGothic) {
    env.XSYSTEM4_FONT_GOTHIC = resolvedGothic;
    env.XSYSTEM4_FONT_MINCHO = customFontPath || resolvedCjk || resolvedGothic;
    env.XSYSTEM35_FONT_GOTHIC = resolvedGothic;
    if (customFontPath) {
      env.XSYSTEM35_FONT_MINCHO = customFontPath;
    }
  }
  if (customFontPath) {
    env.XSYSTEM4_FONT_GOTHIC_SC = customFontPath;
    env.XSYSTEM4_FONT_MINCHO_SC = customFontPath;
  } else if (resolvedCjk) {
    env.XSYSTEM4_FONT_GOTHIC_SC = resolvedCjk;
    env.XSYSTEM4_FONT_MINCHO_SC = resolvedCjk;
  }
  if (fallbackFont) {
    env.XSYSTEM4_FONT_FALLBACK = fallbackFont;
    env.XSYSTEM35_FONT_FALLBACK = fallbackFont;
  }
  if (initialMixer) {
    const m = Math.max(0, Math.min(150, Math.round(initialMixer.master ?? 100)));
    const b = Math.max(0, Math.min(200, Math.round(initialMixer.bgm ?? 100)));
    const s = Math.max(0, Math.min(200, Math.round(initialMixer.se ?? 100)));
    const v = Math.max(0, Math.min(200, Math.round(initialMixer.voice ?? 100)));
    const mask = (initialMixer.muteMask | 0) & 0x0f;
    env.ALICEHUB_AUDIO_MIXER = `${m},${b},${s},${v},${mask}`;
  }
  if (engine === ENGINES.XSYSTEM4 && initialUpscaler && initialUpscaler.mode && initialUpscaler.mode !== 'default') {
    env.ALICEHUB_UPSCALER = String(initialUpscaler.mode);
    env.ALICEHUB_UPSCALER_STRENGTH = String(Math.round(initialUpscaler.strength ?? 80));
    env.ALICEHUB_UPSCALER_VIBRANCE = String(Math.round(initialUpscaler.vibrance ?? 0));
    env.ALICEHUB_UPSCALER_GAMMA = String(Math.round(initialUpscaler.gamma ?? 100));
    env.ALICEHUB_UPSCALER_MIN_SCALE = '100';
  }
  if (engine === ENGINES.XSYSTEM35 && (initialUiScale || initialFontAdj)) {
    const fPct = Math.max(75, Math.min(160, Math.round(initialFontAdj?.fontPct ?? initialUiScale?.fontPct ?? 100)));
    if (fPct !== 100) {
      env.XSYS35_FONT_SCALE = String(fPct);
    }
    if (initialFontAdj) {
      const ls = Math.max(50, Math.min(200, Math.round(initialFontAdj.letterSpacingPct ?? 100)));
      const lh = Math.max(50, Math.min(200, Math.round(initialFontAdj.lineSpacingPct ?? 100)));
      if (ls !== 100) env.XSYS35_LETTER_SPACING = String(ls);
      if (lh !== 100) env.XSYS35_LINE_SPACING = String(lh);
      if (initialFontAdj.overflowGuard === false) env.XSYS35_OVERFLOW_GUARD = '0';
    }
  }
  if (engine === ENGINES.XSYSTEM4 && initialFontAdj) {
    const fPct = Math.max(75, Math.min(160, Math.round(initialFontAdj.fontPct ?? 100)));
    const ls = Math.max(50, Math.min(200, Math.round(initialFontAdj.letterSpacingPct ?? 100)));
    const lh = Math.max(50, Math.min(200, Math.round(initialFontAdj.lineSpacingPct ?? 100)));
    if (fPct !== 100) env.XSYS4_FONT_SCALE = String(fPct);
    if (ls !== 100) env.XSYS4_LETTER_SPACING = String(ls);
    if (lh !== 100) env.XSYS4_LINE_SPACING = String(lh);
    if (initialFontAdj.overflowGuard === false) env.XSYS4_OVERFLOW_GUARD = '0';
  } else if (engine === ENGINES.XSYSTEM35 && initialFontAdj) {
    const fPct = Math.max(75, Math.min(160, Math.round(initialFontAdj.fontPct ?? 100)));
    const ls = Math.max(50, Math.min(200, Math.round(initialFontAdj.letterSpacingPct ?? 100)));
    const lh = Math.max(50, Math.min(200, Math.round(initialFontAdj.lineSpacingPct ?? 100)));
    if (fPct !== 100) env.XSYS35_FONT_SCALE = String(fPct);
    if (ls !== 100) env.XSYS35_LETTER_SPACING = String(ls);
    if (lh !== 100) env.XSYS35_LINE_SPACING = String(lh);
    if (initialFontAdj.overflowGuard === false) env.XSYS35_OVERFLOW_GUARD = '0';
  }
  return env;
}

/**
 * Launch a game inside the provided `<canvas>` element.
 */
export async function launchGameRuntime({
  game,
  fileMap,
  canvas,
  launchOptions = {},
  shouldAbort = null,
  onStatus = null,
  onTitleChange = null,
  onSkipStateChange = null,
  onWindowSizeChanged = null,
  onSyncComplete = null,
  onSyncError = null,
  onContextLost = null,
  onContextRestored = null,
  onExit = null,
  onLog = null,
}) {
  let wasmModule = null;
  let FS = null;
  let lazyFs = null;
  let bridge = null;
  let stopped = false;
  let stopping = false;
  let ctrlSkipActive = false;
  let currentSpeedPct = 100;
  let listenersAttached = false;
  let handleVisibility = null;
  let handlePageHide = null;
  let handleBeforeUnload = null;
  let handleContextLost = null;
  let handleContextRestored = null;
  let syncHookRef = null;
  let releaseWriter = null;
  let saveDb = null;
  let syncFailed = false;

  function closeSaveSession() {
    saveDb?.close();
    saveDb = null;
    releaseWriter?.();
    releaseWriter = null;
  }

  // xsystem4 dedicated AudioWorklet ring-buffer & pre-warmed playback AudioContext
  let xsystem4AudioCtx = null;
  let xsystem4WorkletLoaded = false;
  let xsystem4WorkletNode = null;
  let xsystem4WorkletBufPtr = 0;
  let xsystem4WorkletRetryTimer = null;
  const xsystem4WorkletBufPool = [];
  const xsystem4WorkletNeeds = [];
  const XSYSTEM4_WORKLET_CHUNK_FRAMES = 2048;

  const prewarmedAudioContext = launchOptions.audioContext || null;
  if (game.engine === ENGINES.XSYSTEM4) {
    xsystem4AudioCtx =
      prewarmedAudioContext && prewarmedAudioContext.state !== 'closed'
        ? prewarmedAudioContext
        : createPlaybackAudioContext(undefined, { sampleRate: 44100 });
  }

  const encoding = launchOptions.encoding || game.encoding || 'auto';
  let customFontBytes =
    launchOptions.customFontBytes instanceof Uint8Array && launchOptions.customFontBytes.byteLength > 0
      ? launchOptions.customFontBytes
      : null;
  const hasCustomFont = Boolean(customFontBytes);
  const initialMixer = launchOptions.audioMixer || null;
  let userMasterMuted = Boolean(initialMixer && ((initialMixer.muteMask | 0) & 1) !== 0);
  const initialUpscaler = launchOptions.upscaler || null;
  const initialUiScale = launchOptions.uiScale || null;
  const initialFontAdj = launchOptions.fontAdj || null;
  const initialDisplaySize = launchOptions.initialDisplaySize || null;

  const checkAborted = () => {
    if (shouldAbort?.()) {
      const err = new Error('Launch aborted');
      err.code = 'LAUNCH_ABORTED';
      throw err;
    }
  };

  function getEngineAudioContext() {
    return xsystem4AudioCtx || wasmModule?.SDL2?.audioContext || wasmModule?.AL?.currentCtx?.audioCtx || null;
  }

  function disposeXSystem4Audio() {
    if (xsystem4WorkletRetryTimer !== null) {
      clearTimeout(xsystem4WorkletRetryTimer);
      xsystem4WorkletRetryTimer = null;
    }
    xsystem4WorkletNeeds.length = 0;
    xsystem4WorkletBufPool.length = 0;
    if (xsystem4WorkletNode) {
      try {
        if (xsystem4WorkletNode.port) xsystem4WorkletNode.port.onmessage = null;
        xsystem4WorkletNode.disconnect();
      } catch {
        // ignore
      }
      xsystem4WorkletNode = null;
    }
    if (xsystem4WorkletBufPtr && wasmModule && typeof wasmModule._free === 'function') {
      try {
        wasmModule._free(xsystem4WorkletBufPtr);
      } catch {
        // ignore
      }
      xsystem4WorkletBufPtr = 0;
    }
    if (xsystem4AudioCtx) {
      const ctx = xsystem4AudioCtx;
      xsystem4AudioCtx = null;
      if (ctx.state !== 'closed' && typeof ctx.close === 'function') {
        ctx.close().catch(() => {});
      }
    }
  }

  function unlockAudio() {
    if (stopped) return;
    if (game.engine === ENGINES.XSYSTEM4) {
      const sdlCtx = getEngineAudioContext();
      if (
        sdlCtx &&
        sdlCtx.state !== 'running' &&
        sdlCtx.state !== 'closed' &&
        typeof sdlCtx.resume === 'function'
      ) {
        sdlCtx.resume().catch(() => {});
      }
      return;
    }
    bridge?.unlockAudio();
  }

  function suspendAudio() {
    if (stopped) return;
    if (game.engine === ENGINES.XSYSTEM4) {
      const sdlCtx = getEngineAudioContext();
      if (sdlCtx && sdlCtx.state === 'running' && typeof sdlCtx.suspend === 'function') {
        sdlCtx.suspend().catch(() => {});
      }
      return;
    }
    bridge?.suspendAudio?.();
  }

  function resumeAudioOnVisible() {
    if (stopped) return;
    if (game.engine === ENGINES.XSYSTEM4) {
      // Always resume xsystem4 AudioContext on foreground return so sts_mixer fade/voice
      // completion clocks keep ticking even while muted (C-side user_master_muted enforces silence).
      const sdlCtx = getEngineAudioContext();
      if (
        sdlCtx &&
        sdlCtx.state !== 'running' &&
        sdlCtx.state !== 'closed' &&
        typeof sdlCtx.resume === 'function'
      ) {
        sdlCtx.resume().catch(() => {});
      }
      return;
    }
    if (userMasterMuted) return;
    bridge?.resumeAudio?.();
  }

  const HTTP_MAX_RESPONSE_BYTES = 16 * 1024 * 1024;
  const HTTP_TIMEOUT_MS = 12000;
  const activeHttpControllers = new Map();
  const pendingHttpTimers = new Set();
  let httpRequestHookRef = null;
  let httpAbortHookRef = null;

  function disposeHttpBridge({ keepStub = false } = {}) {
    for (const timer of pendingHttpTimers) {
      clearTimeout(timer);
    }
    pendingHttpTimers.clear();
    for (const entry of activeHttpControllers.values()) {
      clearTimeout(entry.timeoutId);
      try {
        entry.controller.abort();
      } catch {
        // ignore
      }
    }
    activeHttpControllers.clear();
    if (httpRequestHookRef && globalThis.alicehubHttpRequest === httpRequestHookRef) {
      if (keepStub) {
        globalThis.alicehubHttpRequest = () => 0;
      } else {
        delete globalThis.alicehubHttpRequest;
      }
    }
    if (httpAbortHookRef && globalThis.alicehubHttpAbort === httpAbortHookRef) {
      if (keepStub) {
        globalThis.alicehubHttpAbort = () => {};
      } else {
        delete globalThis.alicehubHttpAbort;
      }
    }
  }

  function deliverHttpResult(reqId, ok, bytes) {
    if (stopped || !wasmModule) return;
    if (typeof wasmModule._alicehub_xsystem4_http_complete_wasm !== 'function') return;
    if (wasmModule.Asyncify && wasmModule.Asyncify.state !== 0) {
      const timer = setTimeout(() => {
        pendingHttpTimers.delete(timer);
        deliverHttpResult(reqId, ok, bytes);
      }, 4);
      pendingHttpTimers.add(timer);
      return;
    }
    let ptr = 0;
    const len = ok && bytes instanceof Uint8Array ? bytes.byteLength : 0;
    if (ok && len > 0) {
      if (typeof wasmModule._malloc !== 'function' || !wasmModule.HEAPU8) {
        wasmModule._alicehub_xsystem4_http_complete_wasm(reqId >>> 0, 0, 0, 0);
        return;
      }
      ptr = wasmModule._malloc(len);
      if (!ptr) {
        wasmModule._alicehub_xsystem4_http_complete_wasm(reqId >>> 0, 0, 0, 0);
        return;
      }
      wasmModule.HEAPU8.set(bytes, ptr);
    }
    try {
      wasmModule._alicehub_xsystem4_http_complete_wasm(reqId >>> 0, ok ? 1 : 0, ptr, len);
    } finally {
      if (ptr && typeof wasmModule._free === 'function') {
        wasmModule._free(ptr);
      }
    }
  }

  const cleanupOnLaunchFailure = () => {
    stopped = true;
    stopping = true;
    closeSaveSession();
    if (listenersAttached) {
      if (handleVisibility) document.removeEventListener('visibilitychange', handleVisibility);
      if (handlePageHide) window.removeEventListener('pagehide', handlePageHide);
      if (handleBeforeUnload) window.removeEventListener('beforeunload', handleBeforeUnload);
      if (canvas && typeof canvas.removeEventListener === 'function') {
        if (handleContextLost) canvas.removeEventListener('webglcontextlost', handleContextLost, false);
        if (handleContextRestored) canvas.removeEventListener('webglcontextrestored', handleContextRestored, false);
      }
      listenersAttached = false;
    }
    if (syncHookRef && globalThis.alicehubSyncFS === syncHookRef) {
      delete globalThis.alicehubSyncFS;
    }
    disposeHttpBridge();
    lazyFs?.dispose();
    lazyFs = null;
    bridge?.dispose();
    bridge = null;
    disposeXSystem4Audio();
    clearRuntimeAssetMemoryCache();
    customFontBytes = null;
  };

  try {
    checkAborted();
    onStatus?.('loadingEngine');

    // Install unified xsystem35 / system3 shell & WebAudio bridge before instantiation.
    // Skip creating audio_bridge's unused WebAudio AudioContext for xsystem4 (which uses its own worklet/SDL2 context).
    bridge = createXSystem35Bridge(() => wasmModule, {
      audioContext: game.engine !== ENGINES.XSYSTEM4 ? prewarmedAudioContext : null,
      mixerMode: game.engine === ENGINES.SYSTEM3 ? 'bridge' : 'engine',
      enableWebAudio: game.engine !== ENGINES.XSYSTEM4,
      onTitleChange,
      onWindowSizeChanged,
      onSkipStateChange,
      onSyncComplete: () => {
        syncFailed = false;
        onSyncComplete?.();
      },
      onSyncError: (err) => {
        syncFailed = true;
        onSyncError?.(err);
      },
      onExit: (code) => {
        onExit?.(code);
        return -1;
      },
    });
    if (initialMixer && game.engine === ENGINES.SYSTEM3) {
      bridge.setUserMixer(initialMixer);
    }

    // Expose global debounced save sync hook for xsystem4 WASM builds
    syncHookRef = () => {
      bridge?.shell.syncfs();
    };
    globalThis.alicehubSyncFS = syncHookRef;

    // Expose async HTTPDownloader bridge for xsystem4 WASM builds
    if (game.engine === ENGINES.XSYSTEM4) {
      httpAbortHookRef = (rawReqId) => {
        const reqId = rawReqId >>> 0;
        const entry = activeHttpControllers.get(reqId);
        if (entry) {
          activeHttpControllers.delete(reqId);
          clearTimeout(entry.timeoutId);
          try {
            entry.controller.abort();
          } catch {
            // ignore
          }
        }
      };
      httpRequestHookRef = (rawReqId, isPost, urlPtr, bodyPtr, bodyLen) => {
        if (stopped || !wasmModule || typeof globalThis.fetch !== 'function') return 0;
        const reqId = rawReqId >>> 0;
        const url = typeof wasmModule.UTF8ToString === 'function' ? wasmModule.UTF8ToString(urlPtr) : '';
        if (!/^https?:\/\//i.test(url)) return 0;
        let bodyBytes = null;
        if (isPost && bodyPtr && bodyLen > 0 && wasmModule.HEAPU8) {
          bodyBytes = wasmModule.HEAPU8.slice(bodyPtr, bodyPtr + bodyLen);
        }
        const controller = new AbortController();
        const timeoutId = setTimeout(() => {
          try {
            controller.abort();
          } catch {
            // ignore
          }
        }, HTTP_TIMEOUT_MS);
        activeHttpControllers.set(reqId, { controller, timeoutId });

        const init = {
          method: isPost ? 'POST' : 'GET',
          signal: controller.signal,
          cache: 'no-store',
          ...(isPost
            ? {
                headers: { 'Content-Type': 'application/x-www-form-urlencoded' },
                body: bodyBytes || new Uint8Array(0),
              }
            : {}),
        };

        globalThis.fetch(url, init)
          .then(async (resp) => {
            if (!resp.ok) return null;
            const ab = await resp.arrayBuffer();
            if (ab.byteLength > HTTP_MAX_RESPONSE_BYTES) return null;
            return new Uint8Array(ab);
          })
          .then((bytes) => {
            const cur = activeHttpControllers.get(reqId);
            if (!cur || cur.controller !== controller) return;
            activeHttpControllers.delete(reqId);
            clearTimeout(timeoutId);
            deliverHttpResult(reqId, bytes !== null, bytes);
          })
          .catch(() => {
            const cur = activeHttpControllers.get(reqId);
            if (!cur || cur.controller !== controller) return;
            activeHttpControllers.delete(reqId);
            clearTimeout(timeoutId);
            deliverHttpResult(reqId, false, null);
          });
        return 1;
      };
      globalThis.alicehubHttpRequest = httpRequestHookRef;
      globalThis.alicehubHttpAbort = httpAbortHookRef;
    }

    // Overlap engine JS + WASM instantiation with font fetching, System 3 MDA fetch,
    // and IDBFS schema preflight instead of serializing them into a startup waterfall.
    const needGothicFont = !hasCustomFont;
    const needCjkFont = game.engine !== ENGINES.SYSTEM3;
    const assetProgress = { gothicLoaded: 0, gothicTotal: 0, cjkLoaded: 0, cjkTotal: 0 };
    const emitAssetProgress = () => {
      if (shouldAbort?.()) return;
      const loaded = assetProgress.gothicLoaded + assetProgress.cjkLoaded;
      const total = assetProgress.gothicTotal + assetProgress.cjkTotal;
      onStatus?.('loadingAssets', {
        loaded,
        total,
        percent: total > 0 ? Math.min(100, Math.round((loaded * 100) / total)) : -1,
      });
    };

    let resolvedAssets = null;
    let envApplied = false;
    let assetsPromise = Promise.all([
      needGothicFont
        ? loadSharedGothicFont((p) => {
            assetProgress.gothicLoaded = p.loaded || 0;
            assetProgress.gothicTotal = p.total || 0;
            if (!p.fromCache) emitAssetProgress();
          })
        : Promise.resolve(null),
      needCjkFont
        ? loadSharedCjkFont((p) => {
            assetProgress.cjkLoaded = p.loaded || 0;
            assetProgress.cjkTotal = p.total || 0;
            if (!p.fromCache) emitAssetProgress();
          })
        : Promise.resolve(null),
      game.engine === ENGINES.SYSTEM3 ? loadSystem3MdaAssets() : Promise.resolve(null),
    ]).then(([gothicFontBytes, cjkFont, mdaMap]) => {
      if (stopped) {
        clearRuntimeAssetMemoryCache();
        return null;
      }
      resolvedAssets = {
        gothicFontBytes,
        cjkFont,
        cjkFontPath: cjkFont ? `/fonts/${cjkFont.filename}` : null,
        mdaMap,
      };
      return resolvedAssets;
    });

    // Hold the lock before taking a snapshot and through the final successful flush.
    const idbfsPreflightPromise = (async () => {
      const release = await acquireSaveWriter(game.saveKey);
      if (stopped) return release();
      releaseWriter = release;
      const db = await openIdbfsDb();
      if (stopped) return db.close();
      saveDb = db;
    })();

    const applyInitialEnv = (mod, assets) => {
      if (!mod?.ENV || envApplied) return;
      envApplied = true;
      const initialEnv = buildInitialEnv(game.engine, {
        customFontPath: hasCustomFont ? '/fonts/custom.ttf' : null,
        gothicFontPath: assets?.gothicFontBytes ? '/fonts/MTLc3m.ttf' : null,
        cjkFontPath: assets?.cjkFontPath || null,
        initialMixer,
        initialUpscaler,
        initialUiScale,
        initialFontAdj,
      });
      Object.assign(mod.ENV, initialEnv);
    };

    // Preload xsystem4's real-time AudioWorklet processor in parallel with WASM + fonts
    // so open_default_audio_device() can attach it synchronously without ScriptProcessorNode.
    const xsystem4WorkletPromise =
      game.engine === ENGINES.XSYSTEM4 &&
      xsystem4AudioCtx?.audioWorklet &&
      typeof xsystem4AudioCtx.audioWorklet.addModule === 'function' &&
      typeof globalThis.AudioWorkletNode === 'function' &&
      typeof globalThis.Blob === 'function' &&
      typeof globalThis.URL?.createObjectURL === 'function'
        ? (() => {
            const blob = new Blob([PCM_WORKLET_PROCESSOR_CODE], { type: 'application/javascript' });
            const workletUrl = URL.createObjectURL(blob);
            return xsystem4AudioCtx.audioWorklet
              .addModule(workletUrl)
              .then(() => {
                xsystem4WorkletLoaded = true;
              })
              .catch(() => {
                xsystem4WorkletLoaded = false;
              })
              .finally(() => {
                try {
                  URL.revokeObjectURL(workletUrl);
                } catch {
                  // ignore
                }
              });
          })()
        : Promise.resolve();

    const moduleConfig = {
      canvas,
      noInitialRun: true,
      noExitRuntime: true,
      // Pre-seed SDL2 with our playback-tuned 44.1 kHz AudioContext so even the non-HTTPS
      // ScriptProcessorNode fallback avoids 44.1->48 kHz software resampling & Safari silenceTimer.
      ...(xsystem4AudioCtx ? { SDL2: { audioContext: xsystem4AudioCtx } } : {}),
      locateFile(path) {
        if (path.startsWith('http://') || path.startsWith('https://') || path.startsWith('./') || path.startsWith('/')) {
          return path;
        }
        return `./engines/${path}`;
      },
      print(text) {
        onLog?.('info', text);
      },
      printErr(text) {
        onLog?.('warn', text);
      },
      onExit(code) {
        onExit?.(code);
      },
      preRun: [
        (mod) => {
          if (resolvedAssets) {
            applyInitialEnv(mod, resolvedAssets);
            return;
          }
          const pendingAssets = assetsPromise;
          if (
            pendingAssets &&
            typeof mod.addRunDependency === 'function' &&
            typeof mod.removeRunDependency === 'function'
          ) {
            mod.addRunDependency('alicehub-assets');
            pendingAssets.then(
              (assets) => {
                applyInitialEnv(mod, assets);
                mod.removeRunDependency('alicehub-assets');
              },
              () => {
                applyInitialEnv(mod, null);
                mod.removeRunDependency('alicehub-assets');
              },
            );
          }
        },
      ],
    };

    const wasmInitPromise = loadEngineFactory(game.engine).then((factory) => {
      checkAborted();
      return factory(moduleConfig);
    });

    const [loadedModule, assets] = await Promise.all([
      wasmInitPromise,
      assetsPromise,
      idbfsPreflightPromise,
      xsystem4WorkletPromise,
    ]);
    moduleConfig.preRun.length = 0;
    assetsPromise = null;
    checkAborted();

    wasmModule = loadedModule;
    if (game.engine === ENGINES.XSYSTEM4 && xsystem4AudioCtx) {
      const acquirePcmPair = (nFrames) => {
        for (let i = xsystem4WorkletBufPool.length - 1; i >= 0; i--) {
          const pair = xsystem4WorkletBufPool[i];
          if (
            pair.left.length === nFrames &&
            pair.right.length === nFrames &&
            pair.left.buffer.byteLength > 0 &&
            pair.right.buffer.byteLength > 0
          ) {
            xsystem4WorkletBufPool.splice(i, 1);
            return pair;
          }
        }
        return { left: new Float32Array(nFrames), right: new Float32Array(nFrames) };
      };

      const pumpXSystem4Worklet = () => {
        if (stopped || !xsystem4WorkletNode || !wasmModule || !xsystem4WorkletBufPtr) return;
        if (typeof wasmModule._alicehub_xsystem4_render_audio !== 'function' || !wasmModule.HEAPF32) return;
        while (xsystem4WorkletNeeds.length > 0) {
          if (wasmModule.Asyncify && wasmModule.Asyncify.state !== 0) {
            if (xsystem4WorkletRetryTimer === null) {
              xsystem4WorkletRetryTimer = setTimeout(() => {
                xsystem4WorkletRetryTimer = null;
                pumpXSystem4Worklet();
              }, 4);
            }
            return;
          }
          const req = xsystem4WorkletNeeds.shift();
          const nFrames = Math.min(XSYSTEM4_WORKLET_CHUNK_FRAMES, Math.max(128, req | 0));
          const rendered = wasmModule._alicehub_xsystem4_render_audio(xsystem4WorkletBufPtr, nFrames);
          if (rendered > 0) {
            const heapF32 = wasmModule.HEAPF32;
            const base = xsystem4WorkletBufPtr >>> 2;
            const { left, right } = acquirePcmPair(nFrames);
            for (let i = 0; i < nFrames; i++) {
              left[i] = heapF32[base + i * 2];
              right[i] = heapF32[base + i * 2 + 1];
            }
            xsystem4WorkletNode.port.postMessage({ left, right }, [left.buffer, right.buffer]);
          } else {
            xsystem4WorkletNode.port.postMessage({ silence: nFrames });
          }
        }
      };

      wasmModule.__alicehubStartWorklet = () => {
        if (
          stopped ||
          !xsystem4WorkletLoaded ||
          !xsystem4AudioCtx ||
          xsystem4AudioCtx.state === 'closed' ||
          typeof wasmModule._alicehub_xsystem4_render_audio !== 'function' ||
          typeof wasmModule._malloc !== 'function' ||
          !wasmModule.HEAPF32
        ) {
          return 0;
        }
        if (xsystem4WorkletNode) return 1;
        try {
          xsystem4WorkletBufPtr = wasmModule._malloc(XSYSTEM4_WORKLET_CHUNK_FRAMES * 2 * 4);
          if (!xsystem4WorkletBufPtr) return 0;
          const node = new globalThis.AudioWorkletNode(xsystem4AudioCtx, 'alicehub-pcm-processor', {
            numberOfInputs: 0,
            numberOfOutputs: 1,
            outputChannelCount: [2],
            processorOptions: { srcSampleRate: 44100 },
          });
          node.port.onmessage = (ev) => {
            const msg = ev.data;
            if (!msg || stopped) return;
            if (msg.recycle) {
              if (
                msg.left &&
                msg.right &&
                msg.left.buffer.byteLength > 0 &&
                msg.right.buffer.byteLength > 0 &&
                xsystem4WorkletBufPool.length < 8
              ) {
                xsystem4WorkletBufPool.push({ left: msg.left, right: msg.right });
              }
              return;
            }
            const frames = msg.need || XSYSTEM4_WORKLET_CHUNK_FRAMES;
            xsystem4WorkletNeeds.push(frames);
            pumpXSystem4Worklet();
          };
          node.connect(xsystem4AudioCtx.destination);
          xsystem4WorkletNode = node;
          if (xsystem4AudioCtx.state !== 'running' && typeof xsystem4AudioCtx.resume === 'function') {
            xsystem4AudioCtx.resume().catch(() => {});
          }
          // Prime 4 chunks (~186 ms) immediately so initial scene loads never underrun
          for (let i = 0; i < 4; i++) {
            xsystem4WorkletNeeds.push(XSYSTEM4_WORKLET_CHUNK_FRAMES);
          }
          pumpXSystem4Worklet();
          return 1;
        } catch {
          if (xsystem4WorkletBufPtr && typeof wasmModule._free === 'function') {
            try {
              wasmModule._free(xsystem4WorkletBufPtr);
            } catch {
              // ignore
            }
            xsystem4WorkletBufPtr = 0;
          }
          return 0;
        }
      };

      wasmModule.__alicehubPumpWorklet = () => {
        pumpXSystem4Worklet();
      };

      wasmModule.__alicehubSetWorkletPaused = (paused) => {
        if (xsystem4WorkletNode?.port) {
          try {
            xsystem4WorkletNode.port.postMessage({ paused: Boolean(paused) });
          } catch {
            // ignore
          }
        }
      };
    }
    if (!envApplied) {
      applyInitialEnv(wasmModule, assets);
    }
    FS = wasmModule.FS;
    if (!FS) {
      throw new Error('Emscripten module does not expose FS');
    }

    // Write shared fonts & System 3 MDA assets into MEMFS, then drop module-level
    // JS heap caches (~22 MiB) since Cache Storage already persists them on disk.
    let gothicFontBytes = assets?.gothicFontBytes || null;
    let cjkFont = assets?.cjkFont || null;
    const cjkFontPath = assets?.cjkFontPath || null;
    let mdaMap = assets?.mdaMap || null;
    const hasGothicFont = Boolean(gothicFontBytes);
    const hasCjkFont = Boolean(cjkFont?.bytes);

    ensureFsDir(FS, '/fonts');
    ensureFsDir(FS, '/tmp');
    if (customFontBytes) {
      FS.writeFile('/fonts/custom.ttf', customFontBytes);
      if (game.engine === ENGINES.SYSTEM3) {
        // System 3 loads /fonts/MTLc3m.ttf as its primary TTF font
        FS.writeFile('/fonts/MTLc3m.ttf', customFontBytes);
      }
    } else if (gothicFontBytes) {
      FS.writeFile('/fonts/MTLc3m.ttf', gothicFontBytes);
    } else if (cjkFont?.bytes) {
      FS.writeFile('/fonts/MTLc3m.ttf', cjkFont.bytes);
    }
    if (cjkFont?.bytes && cjkFontPath) {
      FS.writeFile(cjkFontPath, cjkFont.bytes);
    }
    if (mdaMap && mdaMap.size > 0) {
      ensureFsDir(FS, '/mda');
      for (const [name, bytes] of mdaMap.entries()) {
        FS.writeFile(`/mda/${name}`, bytes);
      }
    }
    customFontBytes = null;
    gothicFontBytes = null;
    cjkFont = null;
    mdaMap = null;
    resolvedAssets = null;
    clearRuntimeAssetMemoryCache();

    // Mount /save as IDBFS and populate from IndexedDB BEFORE launching engine
    onStatus?.('syncingSaves');
    ensureFsDir(FS, '/save');
    const idbfs = FS.filesystems?.IDBFS || wasmModule.IDBFS;
    if (!idbfs) throw new Error('Emscripten module does not expose IDBFS');
    mountGameSaves(FS, idbfs, saveDb, game.saveKey);
    await new Promise((resolve, reject) => {
      FS.syncfs(true, (err) => (err ? reject(err) : resolve()));
    });
    checkAborted();
    ensureFsDir(FS, `/save/${game.saveKey}`);

    // Mount /game via Asyncify streaming LAZYFS
    onStatus?.('mountingGame', { count: fileMap.size });
    lazyFs = createLazyFs(FS, {
      Asyncify: wasmModule.Asyncify || globalThis.Asyncify,
      ...(typeof launchOptions.remotePrefetchWindow === 'number'
        ? { remotePrefetchWindow: launchOptions.remotePrefetchWindow }
        : {}),
      ...(typeof launchOptions.onChunkAccess === 'function'
        ? { onChunkAccess: launchOptions.onChunkAccess }
        : {}),
    });
    await lazyFs.mountGameFiles(fileMap, '/game');
    checkAborted();
    if (game.engine === ENGINES.XSYSTEM4) {
      // Restore runtime-written or UI-edited MOD UID files mirrored into IDBFS (/save/<saveKey>/)
      const uidSrcPath = `/save/${game.saveKey}/AsraTest.ini`;
      const uidDstPath = `/game/AsraTest.ini`;
      const boundSrcPath = `/save/${game.saveKey}/AsraBound.ini`;
      const boundDstPath = `/game/AsraBound.ini`;
      const hasPersistedUid = Boolean(FS.analyzePath(uidSrcPath).exists);
      try {
        if (hasPersistedUid) {
          let isLaunchCfg = false;
          if (FS.analyzePath(uidDstPath).exists) {
            try {
              const existingBytes = FS.readFile(uidDstPath);
              if (existingBytes && existingBytes.byteLength <= 65536) {
                isLaunchCfg = isLaunchConfigContent(new TextDecoder('utf-8').decode(existingBytes));
              }
            } catch {
              isLaunchCfg = false;
            }
          }
          if (!isLaunchCfg) {
            FS.writeFile(uidDstPath, FS.readFile(uidSrcPath));
          }
        }
      } catch {
        // Best-effort restore
      }
      try {
        if (FS.analyzePath(boundSrcPath).exists) {
          FS.writeFile(boundDstPath, FS.readFile(boundSrcPath));
        } else if (hasPersistedUid && FS.analyzePath(boundDstPath).exists) {
          FS.unlink(boundDstPath);
        }
      } catch {
        // Best-effort restore
      }
    }
    launchOptions.onLazyFsReady?.(lazyFs);

    // Lifecycle listeners for save durability, AudioContext suspend/resume, & WebGL context recovery
    handleVisibility = () => {
      if (stopped) return;
      const isHidden = Boolean(document.hidden);
      bridge.setMuted(isHidden);
      if (game.engine === ENGINES.XSYSTEM4 && typeof wasmModule?._alicehub_xsystem4_set_backgrounded === 'function') {
        try {
          wasmModule._alicehub_xsystem4_set_backgrounded(isHidden ? 1 : 0);
        } catch {
          // ignore
        }
      }
      if (isHidden) {
        suspendAudio();
        bridge.flushSyncFs().catch(() => {});
      } else {
        resumeAudioOnVisible();
      }
    };
    handlePageHide = () => {
      if (stopped) return;
      bridge.flushSyncFs().catch(() => {});
    };
    handleBeforeUnload = (e) => {
      if (stopped || stopping) return;
      if (syncFailed || bridge?.hasPendingSync?.()) {
        bridge.flushSyncFs().catch(() => {});
        e.preventDefault();
        e.returnValue = '';
        return '';
      }
    };
    handleContextLost = (e) => {
      if (typeof e?.preventDefault === 'function') {
        e.preventDefault();
      }
      if (stopped) return;
      bridge?.flushSyncFs().catch(() => {});
      onContextLost?.(e);
    };
    handleContextRestored = (e) => {
      if (stopped) return;
      onContextRestored?.(e);
    };
    document.addEventListener('visibilitychange', handleVisibility);
    window.addEventListener('pagehide', handlePageHide);
    window.addEventListener('beforeunload', handleBeforeUnload);
    if (canvas && typeof canvas.addEventListener === 'function') {
      canvas.addEventListener('webglcontextlost', handleContextLost, false);
      canvas.addEventListener('webglcontextrestored', handleContextRestored, false);
    }
    listenersAttached = true;

    // Build exact CLI arguments & launch
    const args = buildEngineArgs(game, {
      hasGothicFont,
      hasCjkFont,
      hasCustomFont,
      encoding,
    });
    onStatus?.('starting');

    // Pre-seed System 4 UI scale before callMain() so modifier_on_config_loaded()
    // observes g_has_ui_scale_init = true even if startup suspends on LAZYFS reads.
    if (game.engine === ENGINES.XSYSTEM4 && initialUiScale && typeof wasmModule._alicehub_xsystem4_set_ui_scale === 'function') {
      const fPct = Math.max(80, Math.min(160, Math.round(initialUiScale.fontPct ?? 100)));
      const sPct = Math.max(80, Math.min(180, Math.round(initialUiScale.scrollbarPct ?? 100)));
      if (fPct !== 100 || sPct !== 100) {
        wasmModule._alicehub_xsystem4_set_ui_scale(fPct, sPct);
      }
    }

    // Pre-seed HiDPI physical drawing-buffer size so the first presented frame is already crisp.
    if (
      game.engine === ENGINES.XSYSTEM4 &&
      initialDisplaySize &&
      initialDisplaySize.width > 0 &&
      initialDisplaySize.height > 0 &&
      typeof wasmModule._alicehub_xsystem4_set_display_size === 'function'
    ) {
      wasmModule._alicehub_xsystem4_set_display_size(
        Math.round(initialDisplaySize.width),
        Math.round(initialDisplaySize.height),
      );
    }

    checkAborted();

    // callMain may return a Promise (Asyncify) or run asynchronously; catch non-ExitStatus errors
    try {
      const maybePromise = wasmModule.callMain(args);
      if (maybePromise && typeof maybePromise.catch === 'function') {
        maybePromise.catch((err) => {
          if (err && err.name === 'ExitStatus') {
            onExit?.(err.status ?? 0);
          } else if (!stopped) {
            onLog?.('error', String(err?.message || err));
          }
        });
      }
    } catch (err) {
      if (err && err.name === 'ExitStatus') {
        onExit?.(err.status ?? 0);
      } else {
        throw err;
      }
    }
  } catch (err) {
    cleanupOnLaunchFailure();
    throw err;
  }

  function setSpeed(pct) {
    const clamped = Math.max(50, Math.min(500, Math.round(pct)));
    currentSpeedPct = clamped;
    if (!wasmModule || stopped) return clamped;
    if (game.engine === ENGINES.XSYSTEM4 && typeof wasmModule._alicehub_xsystem4_set_speed === 'function') {
      wasmModule._alicehub_xsystem4_set_speed(clamped);
    } else if (game.engine === ENGINES.XSYSTEM35 && typeof wasmModule._xsystem35_set_game_speed === 'function') {
      wasmModule._xsystem35_set_game_speed(clamped);
    } else if (game.engine === ENGINES.SYSTEM3 && typeof wasmModule._system3_set_game_speed === 'function') {
      wasmModule._system3_set_game_speed(clamped);
    }
    return clamped;
  }

  function setCtrlSkip(enabled) {
    const next = Boolean(enabled);
    ctrlSkipActive = next;
    if (!wasmModule || stopped) return next;
    const flag = next ? 1 : 0;
    if (game.engine === ENGINES.XSYSTEM4 && typeof wasmModule._alicehub_xsystem4_set_ctrl_skip === 'function') {
      wasmModule._alicehub_xsystem4_set_ctrl_skip(flag);
    } else if (game.engine === ENGINES.XSYSTEM35 && typeof wasmModule._xsystem35_set_ctrl_skip === 'function') {
      wasmModule._xsystem35_set_ctrl_skip(flag);
    } else if (game.engine === ENGINES.SYSTEM3 && typeof wasmModule._system3_set_ctrl_skip === 'function') {
      wasmModule._system3_set_ctrl_skip(flag);
    } else {
      dispatchSyntheticKey(canvas, 'ControlLeft', 'Control', 17, next);
    }
    return next;
  }

  async function captureScreenshot() {
    if (!wasmModule || stopped) {
      throw new Error('Engine is not running');
    }

    // Attempt engine-native clean PNG screenshot export first
    const nativeFns = {
      [ENGINES.XSYSTEM4]: ['_alicehub_xsystem4_save_screenshot'],
      [ENGINES.XSYSTEM35]: ['_save_screenshot', '_xsystem35_save_screenshot'],
      [ENGINES.SYSTEM3]: ['_save_screenshot', '_alicehub_s3_save_screenshot'],
    }[game.engine] || [];

    for (const fnName of nativeFns) {
      const fn = wasmModule[fnName];
      if (typeof fn !== 'function') continue;
      const pathPtr = writeStringToWasm(wasmModule, SCREENSHOT_TMP_PATH);
      if (!pathPtr) continue;
      let ok = false;
      try {
        try {
          FS.unlink(SCREENSHOT_TMP_PATH);
        } catch {
          // ignore if absent
        }
        const ret = fn(pathPtr);
        ok = Boolean(ret);
      } finally {
        if (typeof wasmModule._free === 'function') {
          wasmModule._free(pathPtr);
        }
      }
      if (ok) {
        try {
          const bytes = FS.readFile(SCREENSHOT_TMP_PATH);
          try {
            FS.unlink(SCREENSHOT_TMP_PATH);
          } catch {
            // ignore
          }
          if (bytes && bytes.byteLength > 0) {
            return new Blob([bytes], { type: 'image/png' });
          }
        } catch {
          // fall through to canvas capture
        }
      }
    }

    // Fallback: direct canvas PNG capture
    if (canvas && typeof canvas.toBlob === 'function') {
      const blob = await new Promise((resolve) => canvas.toBlob(resolve, 'image/png'));
      if (blob) return blob;
    }
    throw new Error('Could not capture screenshot');
  }

  async function syncSaves() {
    if (stopped) return;
    if (typeof wasmModule?._msgskip_syncFile === 'function') {
      try {
        wasmModule._msgskip_syncFile();
      } catch {
        // ignore
      }
    }
    await bridge.flushSyncFs();
  }

  function setAudioMixer({ master = 100, bgm = 100, se = 100, voice = 100, muteMask = 0 } = {}) {
    const m = Math.max(0, Math.min(150, Math.round(master)));
    const b = Math.max(0, Math.min(200, Math.round(bgm)));
    const s = Math.max(0, Math.min(200, Math.round(se)));
    const v = Math.max(0, Math.min(200, Math.round(voice)));
    const mask = (muteMask | 0) & 0x0f;
    userMasterMuted = (mask & 1) !== 0;
    if (!wasmModule || stopped) return { master: m, bgm: b, se: s, voice: v, muteMask: mask };
    if (game.engine === ENGINES.XSYSTEM4 && typeof wasmModule._alicehub_xsystem4_set_audio_mixer === 'function') {
      wasmModule._alicehub_xsystem4_set_audio_mixer(m, b, s, v, mask);
    } else if (game.engine === ENGINES.XSYSTEM35 && typeof wasmModule._xsystem35_set_audio_mixer === 'function') {
      wasmModule._xsystem35_set_audio_mixer(m, b, s, v, mask);
    } else {
      bridge.setUserMixer({ master: m, bgm: b, se: s, voice: v, muteMask: mask });
    }
    if (!userMasterMuted && !(typeof document !== 'undefined' && document.hidden)) {
      resumeAudioOnVisible();
    }
    return { master: m, bgm: b, se: s, voice: v, muteMask: mask };
  }

  function getAudioMixer() {
    if (!wasmModule || stopped) return bridge.getUserMixer();
    if (game.engine === ENGINES.XSYSTEM4 && typeof wasmModule._alicehub_xsystem4_get_audio_mixer_json === 'function') {
      const parsed = safeParseJson(readOwnedWasmString(wasmModule, wasmModule._alicehub_xsystem4_get_audio_mixer_json()));
      if (parsed) return parsed;
    }
    if (game.engine === ENGINES.XSYSTEM35 && typeof wasmModule._xsystem35_get_audio_mixer_json === 'function') {
      const parsed = safeParseJson(readOwnedWasmString(wasmModule, wasmModule._xsystem35_get_audio_mixer_json()));
      if (parsed) return parsed;
    }
    return bridge.getUserMixer();
  }

  function setUiScale(fontPct, scrollbarPct = 100) {
    const f = Math.max(75, Math.min(160, Math.round(fontPct ?? 100)));
    const s = Math.max(75, Math.min(300, Math.round(scrollbarPct ?? 100)));
    if (!wasmModule || stopped) return { fontPct: f, scrollbarPct: s };
    if (game.engine === ENGINES.XSYSTEM4 && typeof wasmModule._alicehub_xsystem4_set_ui_scale === 'function') {
      wasmModule._alicehub_xsystem4_set_ui_scale(f, s);
    } else if (game.engine === ENGINES.XSYSTEM35 && typeof wasmModule._xsystem35_set_font_scale === 'function') {
      wasmModule._xsystem35_set_font_scale(f);
    }
    return { fontPct: f, scrollbarPct: s };
  }

  function setFontAdjustments({ letterSpacingPct = 100, lineSpacingPct = 100, overflowGuard = true } = {}) {
    const ls = Math.max(50, Math.min(200, Math.round(letterSpacingPct ?? 100)));
    const lh = Math.max(50, Math.min(200, Math.round(lineSpacingPct ?? 100)));
    const og = overflowGuard ? 1 : 0;
    if (!wasmModule || stopped) return { letterSpacingPct: ls, lineSpacingPct: lh, overflowGuard: Boolean(og) };
    if (game.engine === ENGINES.XSYSTEM4) {
      if (typeof wasmModule._alicehub_xsystem4_set_letter_spacing === 'function') wasmModule._alicehub_xsystem4_set_letter_spacing(ls);
      if (typeof wasmModule._alicehub_xsystem4_set_line_spacing === 'function') wasmModule._alicehub_xsystem4_set_line_spacing(lh);
      if (typeof wasmModule._alicehub_xsystem4_set_overflow_guard === 'function') wasmModule._alicehub_xsystem4_set_overflow_guard(og);
    } else if (game.engine === ENGINES.XSYSTEM35) {
      if (typeof wasmModule._xsystem35_set_letter_spacing === 'function') wasmModule._xsystem35_set_letter_spacing(ls);
      if (typeof wasmModule._xsystem35_set_line_spacing === 'function') wasmModule._xsystem35_set_line_spacing(lh);
      if (typeof wasmModule._xsystem35_set_overflow_guard === 'function') wasmModule._xsystem35_set_overflow_guard(og);
    }
    return { letterSpacingPct: ls, lineSpacingPct: lh, overflowGuard: Boolean(og) };
  }

  function getFontAdjustments() {
    if (!wasmModule || stopped) return { letterSpacingPct: 100, lineSpacingPct: 100, overflowGuard: true };
    if (game.engine === ENGINES.XSYSTEM4) {
      return {
        letterSpacingPct: typeof wasmModule._alicehub_xsystem4_get_letter_spacing === 'function' ? wasmModule._alicehub_xsystem4_get_letter_spacing() : 100,
        lineSpacingPct: typeof wasmModule._alicehub_xsystem4_get_line_spacing === 'function' ? wasmModule._alicehub_xsystem4_get_line_spacing() : 100,
        overflowGuard: typeof wasmModule._alicehub_xsystem4_get_overflow_guard === 'function' ? Boolean(wasmModule._alicehub_xsystem4_get_overflow_guard()) : true,
      };
    }
    if (game.engine === ENGINES.XSYSTEM35) {
      return {
        letterSpacingPct: typeof wasmModule._xsystem35_get_letter_spacing === 'function' ? wasmModule._xsystem35_get_letter_spacing() : 100,
        lineSpacingPct: typeof wasmModule._xsystem35_get_line_spacing === 'function' ? wasmModule._xsystem35_get_line_spacing() : 100,
        overflowGuard: typeof wasmModule._xsystem35_get_overflow_guard === 'function' ? Boolean(wasmModule._xsystem35_get_overflow_guard()) : true,
      };
    }
    return { letterSpacingPct: 100, lineSpacingPct: 100, overflowGuard: true };
  }

  function getUiScale() {
    if (!wasmModule || stopped) return { supported: false, hasScrollbar: false, fontPct: 100, scrollbarPct: 100 };
    if (game.engine === ENGINES.XSYSTEM4 && typeof wasmModule._alicehub_xsystem4_get_font_scale === 'function') {
      return {
        supported: true,
        hasScrollbar: true,
        fontPct: wasmModule._alicehub_xsystem4_get_font_scale(),
        scrollbarPct: typeof wasmModule._alicehub_xsystem4_get_scrollbar_scale === 'function'
          ? wasmModule._alicehub_xsystem4_get_scrollbar_scale()
          : 100,
      };
    }
    if (game.engine === ENGINES.XSYSTEM35 && typeof wasmModule._xsystem35_get_font_scale === 'function') {
      return {
        supported: true,
        hasScrollbar: false,
        fontPct: wasmModule._xsystem35_get_font_scale(),
        scrollbarPct: 100,
      };
    }
    return { supported: false, hasScrollbar: false, fontPct: 100, scrollbarPct: 100 };
  }

  function setUpscaler(cfg) {
    if (!wasmModule || stopped || game.engine !== ENGINES.XSYSTEM4) return false;
    if (typeof wasmModule._alicehub_xsystem4_set_upscaler_json !== 'function') return false;
    const payload = JSON.stringify({
      mode: cfg?.mode || 'default',
      strength: Math.round(cfg?.strength ?? 80),
      vibrance: Math.round(cfg?.vibrance ?? 0),
      gamma: Math.round(cfg?.gamma ?? 100),
      minScalePct: 100,
    });
    const ptr = writeStringToWasm(wasmModule, payload);
    if (!ptr) return false;
    try {
      return Boolean(wasmModule._alicehub_xsystem4_set_upscaler_json(ptr));
    } finally {
      if (typeof wasmModule._free === 'function') wasmModule._free(ptr);
    }
  }

  function restart() {
    if (!wasmModule || stopped) return false;
    if (game.engine === ENGINES.XSYSTEM4 && typeof wasmModule._alicehub_xsystem4_restart === 'function') {
      wasmModule._alicehub_xsystem4_restart();
      return true;
    }
    if (game.engine === ENGINES.XSYSTEM35 && typeof wasmModule._sys_restart === 'function') {
      wasmModule._sys_restart();
      return true;
    }
    if (game.engine === ENGINES.SYSTEM3 && typeof wasmModule._system3_request_restart === 'function') {
      wasmModule._system3_request_restart();
      return true;
    }
    return false;
  }

  function supportsQuickSave() {
    return (
      !stopped &&
      game.engine === ENGINES.XSYSTEM4 &&
      typeof wasmModule?._alicehub_xsystem4_quicksave_list_json === 'function' &&
      typeof wasmModule?._alicehub_xsystem4_quicksave_enqueue === 'function'
    );
  }

  function quicksaveList() {
    if (!supportsQuickSave()) {
      return { supported: false, maxSlots: 0, slots: [] };
    }
    const text = readOwnedWasmString(wasmModule, wasmModule._alicehub_xsystem4_quicksave_list_json());
    return safeParseJson(text, { supported: true, maxSlots: 10, slots: [] });
  }

  async function runQuickSaveOp(isLoad, slot, timeoutMs = 6000) {
    if (!supportsQuickSave()) {
      return { ok: false, slot, error: 'unsupported' };
    }
    const enqText = readOwnedWasmString(
      wasmModule,
      wasmModule._alicehub_xsystem4_quicksave_enqueue(isLoad ? 1 : 0, slot | 0),
    );
    const enq = safeParseJson(enqText, { ok: false, error: 'enqueue_failed' });
    if (!enq?.ok) {
      return { ok: false, slot, error: enq?.error || 'enqueue_failed' };
    }
    if (typeof wasmModule._alicehub_xsystem4_quicksave_poll_json !== 'function') {
      if (!isLoad) {
        await bridge.flushSyncFs();
      }
      return { ok: true, slot };
    }
    const deadline = Date.now() + timeoutMs;
    while (!stopped && Date.now() < deadline) {
      await new Promise((res) => setTimeout(res, 24));
      if (stopped) break;
      const pollText = readOwnedWasmString(wasmModule, wasmModule._alicehub_xsystem4_quicksave_poll_json());
      const resObj = safeParseJson(pollText, { ready: false });
      if (resObj?.ready) {
        if (!isLoad && resObj.ok) {
          await bridge.flushSyncFs();
        }
        return resObj;
      }
    }
    return { ok: false, slot, error: 'timeout' };
  }

  async function quicksaveDelete(slot) {
    if (!supportsQuickSave() || typeof wasmModule._alicehub_xsystem4_quicksave_delete_json !== 'function') {
      return { ok: false, slot, error: 'unsupported' };
    }
    const text = readOwnedWasmString(wasmModule, wasmModule._alicehub_xsystem4_quicksave_delete_json(slot | 0));
    const parsed = safeParseJson(text, { ok: false, error: 'delete_failed' });
    if (parsed?.ok) {
      await bridge.flushSyncFs();
    }
    return parsed;
  }

  function readFsBlob(path, mime = 'image/png') {
    if (!path || !FS || stopped) return null;
    try {
      const bytes = FS.readFile(path);
      if (!bytes || bytes.byteLength === 0) return null;
      return new Blob([bytes], { type: mime });
    } catch {
      return null;
    }
  }

  function getModifierGame() {
    if (!wasmModule || stopped) return '';
    if (game.engine === ENGINES.XSYSTEM4 && typeof wasmModule._alicehub_xsystem4_modifier_current_game === 'function') {
      return readBorrowedWasmString(wasmModule, wasmModule._alicehub_xsystem4_modifier_current_game());
    }
    if (game.engine === ENGINES.XSYSTEM35 && typeof wasmModule._xsystem35_modifier_current_game === 'function') {
      return readBorrowedWasmString(wasmModule, wasmModule._xsystem35_modifier_current_game());
    }
    if (game.engine === ENGINES.SYSTEM3 && typeof wasmModule._system3_mod_current_game === 'function') {
      return readBorrowedWasmString(wasmModule, wasmModule._system3_mod_current_game());
    }
    return '';
  }

  function getModifierState() {
    if (!wasmModule || stopped) return null;
    if (game.engine === ENGINES.XSYSTEM4 && typeof wasmModule._alicehub_xsystem4_modifier_get_state_json === 'function') {
      return safeParseJson(readOwnedWasmString(wasmModule, wasmModule._alicehub_xsystem4_modifier_get_state_json()));
    }
    if (game.engine === ENGINES.XSYSTEM35 && typeof wasmModule._xsystem35_modifier_live_state === 'function') {
      return safeParseJson(readOwnedWasmString(wasmModule, wasmModule._xsystem35_modifier_live_state()));
    }
    if (game.engine === ENGINES.SYSTEM3 && typeof wasmModule._system3_mod_get_live_state_json === 'function') {
      return safeParseJson(readOwnedWasmString(wasmModule, wasmModule._system3_mod_get_live_state_json()));
    }
    return null;
  }

  function getModifierLocks(gameId) {
    if (!wasmModule || stopped || !gameId) return 0;
    if (game.engine === ENGINES.XSYSTEM35) {
      return typeof wasmModule._xsystem35_modifier_get_locks === 'function'
        ? (wasmModule._xsystem35_modifier_get_locks() | 0)
        : 0;
    }
    const fn =
      game.engine === ENGINES.XSYSTEM4
        ? wasmModule._alicehub_xsystem4_modifier_get_lock_mask
        : game.engine === ENGINES.SYSTEM3
          ? wasmModule._system3_mod_get_locks
          : null;
    if (typeof fn !== 'function') return 0;
    const ptr = writeStringToWasm(wasmModule, gameId);
    if (!ptr) return 0;
    try {
      return fn(ptr) | 0;
    } finally {
      if (typeof wasmModule._free === 'function') wasmModule._free(ptr);
    }
  }

  function setModifierLocks(gameId, mask) {
    if (!wasmModule || stopped || !gameId) return false;
    if (game.engine === ENGINES.XSYSTEM35) {
      if (typeof wasmModule._xsystem35_modifier_set_locks !== 'function') return false;
      wasmModule._xsystem35_modifier_set_locks(mask | 0);
      return true;
    }
    const fn =
      game.engine === ENGINES.XSYSTEM4
        ? wasmModule._alicehub_xsystem4_modifier_set_lock_mask
        : game.engine === ENGINES.SYSTEM3
          ? wasmModule._system3_mod_set_locks
          : null;
    if (typeof fn !== 'function') return false;
    const ptr = writeStringToWasm(wasmModule, gameId);
    if (!ptr) return false;
    try {
      fn(ptr, mask | 0);
      return true;
    } finally {
      if (typeof wasmModule._free === 'function') wasmModule._free(ptr);
    }
  }

  function applyModifierAction(payload) {
    if (!wasmModule || stopped || !payload) return false;
    const fn =
      game.engine === ENGINES.XSYSTEM4
        ? wasmModule._alicehub_xsystem4_modifier_apply_action
        : game.engine === ENGINES.XSYSTEM35
          ? wasmModule._xsystem35_modifier_apply_action
          : game.engine === ENGINES.SYSTEM3
            ? wasmModule._system3_mod_apply_action
            : null;
    if (typeof fn !== 'function') return false;
    const ptr = writeStringToWasm(wasmModule, String(payload));
    if (!ptr) return false;
    try {
      fn(ptr);
      return true;
    } finally {
      if (typeof wasmModule._free === 'function') wasmModule._free(ptr);
    }
  }

  // The three WASM poll functions take an int64_t cursor local to this engine instance.
  let captureSeq = 0n;
  const capturedLines = [];

  function setAiTranslateEnabled(enabled, captureEnabled = enabled) {
    if (!captureEnabled) capturedLines.length = 0;
    if (!wasmModule || stopped) return false;
    const en = enabled ? 1 : 0;
    const cap = captureEnabled ? 1 : 0;
    if (game.engine === ENGINES.XSYSTEM4) {
      if (typeof wasmModule._alicehub_xsystem4_wasm_set_ai_enabled === 'function') wasmModule._alicehub_xsystem4_wasm_set_ai_enabled(en, 0);
      if (typeof wasmModule._alicehub_xsystem4_wasm_set_text_capture === 'function') wasmModule._alicehub_xsystem4_wasm_set_text_capture(cap);
      return true;
    }
    if (game.engine === ENGINES.XSYSTEM35) {
      if (typeof wasmModule._xsystem35_set_ai_enabled === 'function') wasmModule._xsystem35_set_ai_enabled(en, 0);
      if (typeof wasmModule._xsystem35_set_text_capture_enabled === 'function') wasmModule._xsystem35_set_text_capture_enabled(cap);
      return true;
    }
    if (game.engine === ENGINES.SYSTEM3) {
      if (typeof wasmModule._alicehub_s3_set_ai_enabled === 'function') wasmModule._alicehub_s3_set_ai_enabled(en, 0);
      if (typeof wasmModule._alicehub_s3_set_text_capture_enabled === 'function') wasmModule._alicehub_s3_set_text_capture_enabled(cap);
      return true;
    }
    return false;
  }

  function pollCapturedText() {
    if (!wasmModule || stopped) return null;
    if (capturedLines.length) return capturedLines.shift();
    let fn = null;
    if (game.engine === ENGINES.XSYSTEM4) fn = wasmModule._alicehub_xsystem4_wasm_poll_captured_text;
    else if (game.engine === ENGINES.XSYSTEM35) fn = wasmModule._xsystem35_poll_captured_text;
    else if (game.engine === ENGINES.SYSTEM3) fn = wasmModule._alicehub_s3_poll_captured_text;
    if (typeof fn !== 'function') return null;
    const batch = readOwnedWasmString(wasmModule, fn(captureSeq));
    if (!batch) return null;
    const header = /^(\d+)\n/.exec(batch);
    if (!header) return null;
    const latest = BigInt(header[1]);
    if (latest <= captureSeq) return null;
    captureSeq = latest;

    // Preserve whitespace and embedded newlines in the engine's exact cache key.
    for (const record of batch.slice(header[0].length).split('\x1e')) {
      if (!/^[LFP]\t/.test(record)) continue;
      const text = record.slice(2);
      if (text.trim()) capturedLines.push({ kind: record[0], text });
    }
    return capturedLines.shift() ?? null;
  }

  function submitAiTranslation(sourceText, translatedText) {
    if (!wasmModule || stopped || !sourceText || !translatedText) return false;
    let fn = null;
    if (game.engine === ENGINES.XSYSTEM4) fn = wasmModule._alicehub_xsystem4_wasm_submit_ai_translation;
    else if (game.engine === ENGINES.XSYSTEM35) fn = wasmModule._xsystem35_submit_ai_translation;
    else if (game.engine === ENGINES.SYSTEM3) fn = wasmModule._alicehub_s3_submit_ai_translation;
    if (typeof fn !== 'function') return false;
    const pSrc = writeStringToWasm(wasmModule, String(sourceText));
    const pDst = writeStringToWasm(wasmModule, String(translatedText));
    if (!pSrc || !pDst) {
      if (pSrc && typeof wasmModule._free === 'function') wasmModule._free(pSrc);
      if (pDst && typeof wasmModule._free === 'function') wasmModule._free(pDst);
      return false;
    }
    try {
      fn(pSrc, pDst);
      return true;
    } finally {
      if (typeof wasmModule._free === 'function') {
        wasmModule._free(pSrc);
        wasmModule._free(pDst);
      }
    }
  }

  function listLiveSaveFiles() {
    if (!FS || stopped) return [];
    const root = `/save/${game.saveKey}`;
    const out = [];
    const walk = (dir, prefix) => {
      let names = [];
      try { names = FS.readdir(dir); } catch { return; }
      for (const name of names) {
        if (name === '.' || name === '..' || name.startsWith('.')) continue;
        const full = `${dir}/${name}`;
        const rel = prefix ? `${prefix}/${name}` : name;
        try {
          const st = FS.stat(full);
          if (FS.isDir(st.mode)) walk(full, rel);
          else out.push({ name, relPath: rel, fullPath: full, size: st.size || 0 });
        } catch {
          // ignore
        }
      }
    };
    walk(root, '');
    return out;
  }

  function readLocalSaveSummary(fsPath) {
    if (!wasmModule || stopped || game.engine !== ENGINES.XSYSTEM4) return null;
    if (typeof wasmModule._alicehub_xsystem4_read_local_save_summary !== 'function') return null;
    const ptr = writeStringToWasm(wasmModule, String(fsPath || ''));
    if (!ptr) return null;
    try {
      return safeParseJson(readOwnedWasmString(wasmModule, wasmModule._alicehub_xsystem4_read_local_save_summary(ptr)));
    } finally {
      if (typeof wasmModule._free === 'function') wasmModule._free(ptr);
    }
  }

  async function writeLocalSaveMod(fsPath, modObj) {
    if (!wasmModule || stopped || game.engine !== ENGINES.XSYSTEM4) return false;
    if (typeof wasmModule._alicehub_xsystem4_write_local_save_mod !== 'function') return false;
    const pPath = writeStringToWasm(wasmModule, String(fsPath || ''));
    const pMod = writeStringToWasm(wasmModule, JSON.stringify(modObj || {}));
    if (!pPath || !pMod) return false;
    try {
      const ok = Boolean(wasmModule._alicehub_xsystem4_write_local_save_mod(pPath, pMod));
      if (ok) await syncSaves();
      return ok;
    } finally {
      if (typeof wasmModule._free === 'function') {
        wasmModule._free(pPath);
        wasmModule._free(pMod);
      }
    }
  }

  function exportPcSaveFile(fsPath) {
    if (!wasmModule || !FS || stopped || game.engine !== ENGINES.XSYSTEM4) return null;
    if (typeof wasmModule._alicehub_xsystem4_export_pc_save_file !== 'function') return null;
    const tmpDst = '/tmp/alicehub_pc_save.asd';
    const pSrc = writeStringToWasm(wasmModule, String(fsPath || ''));
    const pDst = writeStringToWasm(wasmModule, tmpDst);
    if (!pSrc || !pDst) return null;
    try {
      try { FS.unlink(tmpDst); } catch {}
      const ok = Boolean(wasmModule._alicehub_xsystem4_export_pc_save_file(pSrc, pDst));
      if (!ok) return null;
      const bytes = FS.readFile(tmpDst);
      try { FS.unlink(tmpDst); } catch {}
      return bytes ? new Uint8Array(bytes) : null;
    } finally {
      if (typeof wasmModule._free === 'function') {
        wasmModule._free(pSrc);
        wasmModule._free(pDst);
      }
    }
  }

  function isMoviePlaying() {
    if (!wasmModule || stopped || game.engine !== ENGINES.XSYSTEM4) return false;
    if (typeof wasmModule._alicehub_xsystem4_is_movie_playing !== 'function') return false;
    return Boolean(wasmModule._alicehub_xsystem4_is_movie_playing());
  }

  function skipMovie() {
    if (!wasmModule || stopped || game.engine !== ENGINES.XSYSTEM4) return false;
    if (typeof wasmModule._alicehub_xsystem4_skip_movie !== 'function') return false;
    return Boolean(wasmModule._alicehub_xsystem4_skip_movie());
  }

  async function stop({ reload = true } = {}) {
    if (stopped || stopping) return;
    stopping = true;
    try {
      await syncSaves();
    } catch (err) {
      stopping = false;
      throw err;
    }
    stopped = true;
    if (listenersAttached) {
      if (handleVisibility) document.removeEventListener('visibilitychange', handleVisibility);
      if (handlePageHide) window.removeEventListener('pagehide', handlePageHide);
      if (handleBeforeUnload) window.removeEventListener('beforeunload', handleBeforeUnload);
      if (canvas && typeof canvas.removeEventListener === 'function') {
        if (handleContextLost) canvas.removeEventListener('webglcontextlost', handleContextLost, false);
        if (handleContextRestored) canvas.removeEventListener('webglcontextrestored', handleContextRestored, false);
      }
      listenersAttached = false;
    }

    if (globalThis.alicehubSyncFS) {
      if (reload) {
        globalThis.alicehubSyncFS = () => {};
      } else if (globalThis.alicehubSyncFS === syncHookRef) {
        delete globalThis.alicehubSyncFS;
      }
    }
    disposeHttpBridge({ keepStub: Boolean(reload) });
    lazyFs?.dispose();
    bridge.dispose({ keepStub: Boolean(reload) });
    closeSaveSession();
    disposeXSystem4Audio();

    // Cleanly reset WASM/WebGL/Asyncify state when returning to Library
    if (reload && typeof window !== 'undefined' && window.location) {
      window.location.reload();
    }
  }

  function getLogicalSize() {
    if (
      !stopped &&
      game.engine === ENGINES.XSYSTEM4 &&
      typeof wasmModule?._alicehub_xsystem4_get_logical_width === 'function' &&
      typeof wasmModule?._alicehub_xsystem4_get_logical_height === 'function'
    ) {
      const w = wasmModule._alicehub_xsystem4_get_logical_width() | 0;
      const h = wasmModule._alicehub_xsystem4_get_logical_height() | 0;
      if (w > 0 && h > 0) return { width: w, height: h };
    }
    if (canvas && canvas.width > 0 && canvas.height > 0) {
      return { width: canvas.width, height: canvas.height };
    }
    return null;
  }

  function setDisplaySize(width, height) {
    const w = Math.round(Number(width) || 0);
    const h = Math.round(Number(height) || 0);
    if (w <= 0 || h <= 0 || !wasmModule || stopped) return false;
    if (
      game.engine === ENGINES.XSYSTEM4 &&
      typeof wasmModule._alicehub_xsystem4_set_display_size === 'function'
    ) {
      wasmModule._alicehub_xsystem4_set_display_size(w, h);
      return true;
    }
    return false;
  }

  return {
    engine: game.engine,
    game,
    getSpeed: () => currentSpeedPct,
    getCtrlSkip: () => ctrlSkipActive,
    setSpeed,
    setCtrlSkip,
    setAudioMixer,
    getAudioMixer,
    setUiScale,
    getUiScale,
    setFontAdjustments,
    getFontAdjustments,
    setAiTranslateEnabled,
    pollCapturedText,
    submitAiTranslation,
    listLiveSaveFiles,
    readLocalSaveSummary,
    writeLocalSaveMod,
    exportPcSaveFile,
    setUpscaler,
    supportsUpscaler: () =>
      game.engine === ENGINES.XSYSTEM4 && typeof wasmModule?._alicehub_xsystem4_set_upscaler_json === 'function',
    getLogicalSize,
    setDisplaySize,
    supportsHiDpiDisplay: () =>
      game.engine === ENGINES.XSYSTEM4 && typeof wasmModule?._alicehub_xsystem4_set_display_size === 'function',
    restart,
    supportsRestart: () =>
      (game.engine === ENGINES.XSYSTEM4 && typeof wasmModule?._alicehub_xsystem4_restart === 'function') ||
      (game.engine === ENGINES.XSYSTEM35 && typeof wasmModule?._sys_restart === 'function') ||
      (game.engine === ENGINES.SYSTEM3 && typeof wasmModule?._system3_request_restart === 'function'),
    supportsQuickSave,
    quicksaveList,
    quicksaveSave: (slot) => runQuickSaveOp(false, slot),
    quicksaveLoad: (slot) => runQuickSaveOp(true, slot),
    quicksaveDelete,
    readFsBlob,
    getModifierGame,
    getModifierState,
    getModifierLocks,
    setModifierLocks,
    applyModifierAction,
    isMoviePlaying,
    skipMovie,
    promoteLazyChunk: (file, chunkIdx, bytes) => Boolean(lazyFs?.promoteChunk?.(file, chunkIdx, bytes)),
    hasLazyChunk: (file, chunkIdx) => Boolean(lazyFs?.hasCachedChunk?.(file, chunkIdx)),
    getLazyFsStats: () => (lazyFs ? { ...lazyFs.cache.stats } : null),
    captureScreenshot,
    syncSaves,
    exportSaves: () => exportLiveSaveZip(FS, game.saveKey),
    unlockAudio,
    sendKey: (code, key, keyCode, down) => dispatchSyntheticKey(canvas, code, key, keyCode, down),
    stop,
  };
}
