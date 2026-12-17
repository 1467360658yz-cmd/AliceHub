/**
 * AliceHub Web Player — Unified WASM Runtime Launcher (xsystem4 / xsystem35 / system3)
 */

import { ENGINES } from './detect.js';
import { createLazyFs, ensureFsDir } from './lazyfs.js';
import { createXSystem35Bridge } from './audio_bridge.js';
import { openIdbfsDb } from './storage.js';

const ENGINE_SCRIPTS = Object.freeze({
  [ENGINES.XSYSTEM4]: './engines/xsystem4.js',
  [ENGINES.XSYSTEM35]: './engines/xsystem35.js',
  [ENGINES.SYSTEM3]: './engines/system3.js',
});

const GOTHIC_FONT_URL = './assets/fonts/MTLc3m.ttf';
const CJK_FALLBACK_FONT_URL = './assets/fonts/HanaMinA.ttf';
const MDA_MANIFEST_URL = './assets/mda/manifest.json';
const MDA_BASE_URL = './assets/mda/';
const SCREENSHOT_TMP_PATH = '/tmp/alicehub_shot.png';

// Session-cached shared static assets
let cachedGothicFont = null; // Uint8Array | false | null
let cachedCjkFont = null; // Uint8Array | false | null
let cachedMdaFiles = null; // Map<string, Uint8Array> | null

/**
 * Build exact verified CLI arguments for each AliceHub engine.
 * Exported as a pure function for unit testing.
 */
export function buildEngineArgs(game, options = {}) {
  const { hasGothicFont = false, hasCjkFont = false } = options;
  const saveDir = `/save/${game.saveKey}`;

  if (game.engine === ENGINES.XSYSTEM4) {
    const args = ['--save-folder', saveDir];
    // When HanaMinA CJK font is mounted, leave CLI font overrides unset so xsystem4
    // selects Japanese Gothic (MTLc3m.ttf) vs. SC (HanaMinA.ttf) automatically via
    // XSYSTEM4_FONT_* env vars while preserving per-glyph fallback.
    if (hasGothicFont && !hasCjkFont) {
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

async function fetchBinaryOptional(url) {
  try {
    const resp = await fetch(url);
    if (!resp.ok) return null;
    return new Uint8Array(await resp.arrayBuffer());
  } catch {
    return null;
  }
}

async function loadSharedGothicFont() {
  if (cachedGothicFont === false) return null;
  if (cachedGothicFont instanceof Uint8Array) return cachedGothicFont;
  const bytes = await fetchBinaryOptional(GOTHIC_FONT_URL);
  cachedGothicFont = bytes || false;
  return bytes;
}

async function loadSharedCjkFont() {
  if (cachedCjkFont === false) return null;
  if (cachedCjkFont instanceof Uint8Array) return cachedCjkFont;
  const bytes = await fetchBinaryOptional(CJK_FALLBACK_FONT_URL);
  cachedCjkFont = bytes || false;
  return bytes;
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
        if (!rawName || rawName.includes('..') || rawName.includes('/')) continue;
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
  cachedMdaFiles = map;
  return map;
}

async function loadEngineFactory(engine) {
  const url = ENGINE_SCRIPTS[engine];
  if (!url) {
    throw new Error(`Unknown engine: ${engine}`);
  }

  // Probe availability first so 404 yields a crisp localized error
  let headOk = true;
  try {
    const check = await fetch(url, { method: 'HEAD' });
    if (!check.ok && check.status === 404) {
      headOk = false;
    }
  } catch {
    // Ignore HEAD restrictions on static servers that only allow GET
  }
  if (!headOk) {
    const err = new Error(`Engine script not found: ${url}`);
    err.code = 'ENGINE_MISSING';
    err.url = url;
    throw err;
  }

  // Try native ES module import first (Emscripten -sEXPORT_ES6=1 -sMODULARIZE=1)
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

function dispatchSyntheticKey(target, code, key, keyCode, down) {
  if (!target) return;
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
  target.dispatchEvent(ev);
  window.dispatchEvent(new KeyboardEvent(type, {
    code,
    key,
    keyCode,
    which: keyCode,
    bubbles: true,
    cancelable: true,
    ctrlKey: code === 'ControlLeft' ? down : false,
  }));
}

/**
 * Launch a game inside the provided `<canvas>` element.
 * Returns a runtime controller handle:
 *   { engine, game, setSpeed, setCtrlSkip, captureScreenshot, syncSaves, unlockAudio, sendKey, stop }
 */
export async function launchGameRuntime({
  game,
  fileMap,
  canvas,
  onStatus = null,
  onTitleChange = null,
  onSkipStateChange = null,
  onWindowSizeChanged = null,
  onSyncComplete = null,
  onSyncError = null,
  onExit = null,
  onLog = null,
}) {
  let wasmModule = null;
  let lazyFs = null;
  let stopped = false;
  let ctrlSkipActive = false;
  let currentSpeedPct = 100;

  onStatus?.('loadingEngine');
  const factory = await loadEngineFactory(game.engine);

  // Install unified xsystem35 / system3 shell & WebAudio bridge before instantiation
  const bridge = createXSystem35Bridge(() => wasmModule, {
    onTitleChange,
    onWindowSizeChanged,
    onSkipStateChange,
    onSyncComplete,
    onSyncError,
    onExit: (code) => {
      onExit?.(code);
      return -1;
    },
  });

  // Expose global debounced save sync hook for xsystem4 WASM builds
  globalThis.alicehubSyncFS = () => {
    bridge.shell.syncfs();
  };

  onStatus?.('loadingAssets');
  const [gothicFontBytes, cjkFontBytes, mdaMap] = await Promise.all([
    loadSharedGothicFont(),
    loadSharedCjkFont(),
    game.engine === ENGINES.SYSTEM3 ? loadSystem3MdaAssets() : Promise.resolve(null),
  ]);

  const moduleConfig = {
    canvas,
    noInitialRun: true,
    noExitRuntime: true,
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
        if (mod.ENV) {
          mod.ENV.HOME = '/save';
          const gothicPath = gothicFontBytes
            ? '/fonts/MTLc3m.ttf'
            : (cjkFontBytes ? '/fonts/HanaMinA.ttf' : null);
          const cjkPath = cjkFontBytes ? '/fonts/HanaMinA.ttf' : gothicPath;
          if (gothicPath) {
            mod.ENV.XSYSTEM4_FONT_GOTHIC = gothicPath;
            mod.ENV.XSYSTEM4_FONT_MINCHO = cjkPath || gothicPath;
            mod.ENV.XSYSTEM35_FONT_GOTHIC = gothicPath;
          }
          if (cjkPath) {
            mod.ENV.XSYSTEM4_FONT_GOTHIC_SC = cjkPath;
            mod.ENV.XSYSTEM4_FONT_MINCHO_SC = cjkPath;
            mod.ENV.XSYSTEM4_FONT_FALLBACK = cjkPath;
            mod.ENV.XSYSTEM35_FONT_FALLBACK = cjkPath;
          }
        }
      },
    ],
  };

  wasmModule = await factory(moduleConfig);
  const FS = wasmModule.FS;
  if (!FS) {
    bridge.dispose();
    throw new Error('Emscripten module does not expose FS');
  }

  // Write shared fonts & System 3 MDA assets
  ensureFsDir(FS, '/fonts');
  ensureFsDir(FS, '/tmp');
  if (gothicFontBytes) {
    FS.writeFile('/fonts/MTLc3m.ttf', gothicFontBytes);
  } else if (cjkFontBytes) {
    // Keep system3's default /fonts/MTLc3m.ttf lookup working if MTLc3m failed to fetch.
    FS.writeFile('/fonts/MTLc3m.ttf', cjkFontBytes);
  }
  if (cjkFontBytes) {
    FS.writeFile('/fonts/HanaMinA.ttf', cjkFontBytes);
  }
  if (mdaMap && mdaMap.size > 0) {
    ensureFsDir(FS, '/mda');
    for (const [name, bytes] of mdaMap.entries()) {
      FS.writeFile(`/mda/${name}`, bytes);
    }
  }

  // Mount /save as IDBFS and populate from IndexedDB BEFORE launching engine
  onStatus?.('syncingSaves');
  ensureFsDir(FS, '/save');
  const idbfs = FS.filesystems?.IDBFS || wasmModule.IDBFS;
  if (idbfs) {
    // Ensure `/save` IndexedDB has Emscripten's required `timestamp` index before syncfs.
    try {
      const db = await openIdbfsDb();
      db.close();
    } catch {
      // Fall back to IDBFS's own DB initialization if IndexedDB preflight fails.
    }
    FS.mount(idbfs, {}, '/save');
    await new Promise((resolve, reject) => {
      FS.syncfs(true, (err) => (err ? reject(err) : resolve()));
    });
  }
  ensureFsDir(FS, `/save/${game.saveKey}`);

  // Mount /game via Asyncify streaming LAZYFS
  onStatus?.('mountingGame', { count: fileMap.size });
  lazyFs = createLazyFs(FS, {
    Asyncify: wasmModule.Asyncify || globalThis.Asyncify,
  });
  await lazyFs.mountGameFiles(fileMap, '/game');

  // Lifecycle listeners for save durability & background mute
  const handleVisibility = () => {
    if (stopped) return;
    if (document.hidden) {
      bridge.setMuted(true);
      bridge.flushSyncFs().catch(() => {});
    } else {
      bridge.setMuted(false);
    }
  };
  const handlePageHide = () => {
    if (stopped) return;
    bridge.flushSyncFs().catch(() => {});
  };
  document.addEventListener('visibilitychange', handleVisibility);
  window.addEventListener('pagehide', handlePageHide);

  // Build exact CLI arguments & launch
  const args = buildEngineArgs(game, {
    hasGothicFont: Boolean(gothicFontBytes),
    hasCjkFont: Boolean(cjkFontBytes),
  });
  onStatus?.('starting');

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
      document.removeEventListener('visibilitychange', handleVisibility);
      window.removeEventListener('pagehide', handlePageHide);
      lazyFs?.dispose();
      bridge.dispose();
      throw err;
    }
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

  async function stop({ reload = true } = {}) {
    if (stopped) return;
    try {
      await syncSaves();
    } catch {
      // ensure teardown proceeds even if sync fails
    }
    stopped = true;
    document.removeEventListener('visibilitychange', handleVisibility);
    window.removeEventListener('pagehide', handlePageHide);

    if (globalThis.alicehubSyncFS) {
      delete globalThis.alicehubSyncFS;
    }
    lazyFs?.dispose();
    bridge.dispose();

    // Cleanly reset WASM/WebGL/Asyncify state when returning to Library
    if (reload && typeof window !== 'undefined' && window.location) {
      window.location.reload();
    }
  }

  return {
    engine: game.engine,
    game,
    getSpeed: () => currentSpeedPct,
    getCtrlSkip: () => ctrlSkipActive,
    setSpeed,
    setCtrlSkip,
    captureScreenshot,
    syncSaves,
    unlockAudio: () => bridge.unlockAudio(),
    sendKey: (code, key, keyCode, down) => dispatchSyntheticKey(canvas, code, key, keyCode, down),
    stop,
  };
}
