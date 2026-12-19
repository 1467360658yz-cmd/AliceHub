import { describe, it } from 'node:test';
import assert from 'node:assert/strict';

import {
  ASSET_CACHE_NAME,
  clearAssetCache,
  fetchAssetWithCache,
  getAssetCacheStats,
} from '../js/asset_cache.js';
import {
  computeCanvasBackingSize,
  computeCanvasDisplaySize,
  formatPlayerTitle,
  getModifierSpec,
  loadPlayerPrefs,
  MIXER_MUTE_BGM,
  MIXER_MUTE_MASTER,
  savePlayerPrefs,
  SYS3_MODIFIER_SPECS,
  SYS4_MODIFIER_SPECS,
  translateModifierLabel,
} from '../js/modifiers.js';
import { decodeIniBytes, detectGameFromFiles, parseIniBytes } from '../js/detect.js';
import { createLazyFs } from '../js/lazyfs.js';
import { createXSystem35Bridge } from '../js/audio_bridge.js';
import { buildEngineArgs, buildInitialEnv, dispatchSyntheticKey } from '../js/runtime.js';
import { t } from '../js/i18n.js';

function createMockCacheStorage() {
  const cachesMap = new Map();
  return {
    async has(name) {
      return cachesMap.has(name);
    },
    async open(name) {
      let store = cachesMap.get(name);
      if (!store) {
        store = new Map();
        cachesMap.set(name, store);
      }
      return {
        async match(key) {
          const k = typeof key === 'string' ? key : key.url;
          const res = store.get(k);
          return res ? res.clone() : undefined;
        },
        async put(key, res) {
          const k = typeof key === 'string' ? key : key.url;
          store.set(k, res.clone());
        },
        async keys() {
          return Array.from(store.keys()).map((url) => ({ url }));
        },
      };
    },
    async delete(name) {
      return cachesMap.delete(name);
    },
  };
}

describe('asset_cache.js — Cache Storage & streaming progress', () => {
  it('fetches once with progress, caches persistently, and serves subsequent hits offline', async () => {
    const cacheStorage = createMockCacheStorage();
    const payload = new Uint8Array([1, 2, 3, 4, 5, 6, 7, 8]);
    let networkCalls = 0;

    const fetchFn = async () => {
      networkCalls += 1;
      let idx = 0;
      const stream = new ReadableStream({
        pull(controller) {
          if (idx >= payload.length) {
            controller.close();
            return;
          }
          controller.enqueue(payload.subarray(idx, idx + 4));
          idx += 4;
        },
      });
      return new Response(stream, {
        status: 200,
        headers: {
          'Content-Type': 'font/ttf',
          'Content-Length': String(payload.length),
        },
      });
    };

    // Legacy v1 cache should be evicted automatically when opening v2 cache
    await cacheStorage.open('alicehub-static-assets-v1');
    assert.equal(await cacheStorage.has('alicehub-static-assets-v1'), true);

    const events = [];
    const first = await fetchAssetWithCache('./assets/fonts/NotoSansCJK-Regular.ttc', {
      fetchFn,
      cacheStorage,
      onProgress: (p) => events.push(p),
    });
    assert.equal(networkCalls, 1);
    assert.equal(first.fromCache, false);
    assert.deepEqual(first.bytes, payload);
    assert.ok(events.length >= 2);
    assert.equal(events[events.length - 1].percent, 100);
    assert.equal(await cacheStorage.has('alicehub-static-assets-v1'), false);

    // Second fetch MUST come from Cache Storage with 0 network requests
    const second = await fetchAssetWithCache('./assets/fonts/NotoSansCJK-Regular.ttc', {
      fetchFn,
      cacheStorage,
    });
    assert.equal(networkCalls, 1);
    assert.equal(second.fromCache, true);
    assert.deepEqual(second.bytes, payload);

    const stats = await getAssetCacheStats(cacheStorage);
    assert.equal(stats.count, 1);
    assert.equal(stats.totalBytes, payload.length);

    const cleared = await clearAssetCache(cacheStorage);
    assert.equal(cleared, true);
    assert.equal(await cacheStorage.has(ASSET_CACHE_NAME), false);
  });

  it('preallocates Uint8Array(total), throttles progress updates, and handles Content-Length overflow cleanly', async () => {
    const cacheStorage = createMockCacheStorage();
    const total = 100;
    const payload = new Uint8Array(total);
    for (let i = 0; i < total; i++) payload[i] = (i * 7) & 0xff;

    const makeStreamFetch = (declaredLength) => async () => {
      let off = 0;
      const stream = new ReadableStream({
        pull(controller) {
          if (off >= payload.length) {
            controller.close();
            return;
          }
          controller.enqueue(payload.subarray(off, off + 10));
          off += 10;
        },
      });
      return new Response(stream, {
        status: 200,
        headers: {
          'Content-Type': 'application/octet-stream',
          'Content-Length': String(declaredLength),
        },
      });
    };

    // 10 synchronous-ish chunks within < 1ms with 60ms throttle -> only first + final progress events!
    const events = [];
    const exactRes = await fetchAssetWithCache('./assets/test-prealloc.bin', {
      fetchFn: makeStreamFetch(total),
      cacheStorage,
      progressThrottleMs: 60,
      onProgress: (p) => events.push(p),
    });
    assert.deepEqual(exactRes.bytes, payload);
    assert.equal(events.length, 2, '10 rapid chunks should throttle to first + final progress event');
    assert.equal(events[0].loaded, 10);
    assert.equal(events[1].loaded, 100);
    assert.equal(events[1].percent, 100);

    // Declared Content-Length smaller than decoded body (e.g. compressed transfer) falls back cleanly
    const overflowRes = await fetchAssetWithCache('./assets/test-overflow.bin', {
      fetchFn: makeStreamFetch(32),
      cacheStorage,
    });
    assert.deepEqual(overflowRes.bytes, payload);
  });
});

describe('detect.js — mixed Shift-JIS comment + GBK GameName INI parsing', () => {
  it('decodes GBK GameName accurately even when INI comments are Japanese Shift-JIS (Rance10_CN)', async () => {
    // Exact real-world pattern from Rance10_CN/AliceStart.ini:
    // Shift-JIS comments (`; ★ AliceStart 初期設定ファイル ★`) + GBK `GameName = "兰斯１０"`
    const raw = new Uint8Array([
      // "; ★ AliceStart 初期設定ファイル ★\r\n" in Shift-JIS
      0x3b, 0x20, 0x81, 0x9a, 0x20, 0x41, 0x6c, 0x69, 0x63, 0x65, 0x53, 0x74, 0x61, 0x72, 0x74, 0x20,
      0x8f, 0x89, 0x8a, 0xfa, 0x90, 0xdd, 0x92, 0xe8, 0x83, 0x74, 0x83, 0x40, 0x83, 0x43, 0x83, 0x8b,
      0x20, 0x81, 0x9a, 0x0d, 0x0a,
      // "; このファイルの中身は書き換えないで下さい\r\n" in Shift-JIS
      0x3b, 0x20, 0x82, 0xb1, 0x82, 0xcc, 0x83, 0x74, 0x83, 0x40, 0x83, 0x43, 0x83, 0x8b, 0x82, 0xcc,
      0x92, 0x86, 0x90, 0x67, 0x82, 0xcd, 0x8f, 0x91, 0x82, 0xab, 0x8a, 0xb7, 0x82, 0xa6, 0x82, 0xc8,
      0x82, 0xa2, 0x82, 0xc5, 0x89, 0xba, 0x82, 0xb3, 0x82, 0xa2, 0x0d, 0x0a,
      // GameName = "兰斯１０"\r\n in GBK
      0x47, 0x61, 0x6d, 0x65, 0x4e, 0x61, 0x6d, 0x65, 0x20, 0x3d, 0x20, 0x22,
      0xc0, 0xbc, 0xcb, 0xb9, 0xa3, 0xb1, 0xa3, 0xb0, 0x22, 0x0d, 0x0a,
      // CodeName = "Rance10.ain"\r\n
      ...new TextEncoder().encode('CodeName = "Rance10.ain"\r\nSaveFolder = "SaveData"\r\n'),
    ]);

    const parsed = parseIniBytes(raw);
    assert.equal(parsed.get('gamename'), '兰斯１０');
    assert.equal(parsed.get('codename'), 'Rance10.ain');
    assert.equal(parsed.get('savefolder'), 'SaveData');

    const detected = await detectGameFromFiles([
      { path: 'AliceStart.ini', size: raw.length, bytes: raw },
      { path: 'Rance10.ain', size: 1024 },
    ], { sourceName: 'Rance10_CN' });
    assert.equal(detected.title, '兰斯１０');
    assert.equal(detected.engine, 'xsystem4');
  });

  it('preserves legacy GBK decoding for 2-byte UTF-8 collision values like "漏" (C2 A9) and "一" (D2 BB)', () => {
    // Legacy GBK INI with a legacy-encoded comment and SaveFolder = 漏 (C2 A9, also valid UTF-8 "©")
    const legacyCommentAndLou = new Uint8Array([
      // "; 中文注释\r\n" in GBK (D6 D0 CE C4 D7 A2 CA CD)
      0x3b, 0x20, 0xd6, 0xd0, 0xce, 0xc4, 0xd7, 0xa2, 0xca, 0xcd, 0x0d, 0x0a,
      // SaveFolder = 漏\r\n (C2 A9)
      ...new TextEncoder().encode('SaveFolder = '), 0xc2, 0xa9, 0x0d, 0x0a,
      // GameName = 一\r\n (D2 BB, also valid UTF-8 "һ")
      ...new TextEncoder().encode('GameName = '), 0xd2, 0xbb, 0x0d, 0x0a,
    ]);
    for (const preferGbk of [true, false]) {
      const parsed = parseIniBytes(legacyCommentAndLou, { preferGbk });
      assert.equal(parsed.get('savefolder'), '漏');
      assert.equal(parsed.get('gamename'), '一');
    }

    // Even without comments, preferGbk: true must not treat C2 A9 as "©"
    const onlyLou = new Uint8Array([
      ...new TextEncoder().encode('SaveFolder = '), 0xc2, 0xa9, 0x0a,
    ]);
    assert.equal(parseIniBytes(onlyLou, { preferGbk: true }).get('savefolder'), '漏');
    assert.equal(decodeIniBytes(new Uint8Array([0xc2, 0xa9]), { preferGbk: true }), '漏');

    // Conversely, a genuine whole-file UTF-8 CJK INI preserves "©" cleanly even when preferGbk is true
    const utf8CjkWithCopy = new TextEncoder().encode('GameName = "汉化版"\nCopyright = "© AliceSoft"\n');
    const parsedUtf8 = parseIniBytes(utf8CjkWithCopy, { preferGbk: true });
    assert.equal(parsedUtf8.get('gamename'), '汉化版');
    assert.equal(parsedUtf8.get('copyright'), '© AliceSoft');

    // Mixed Shift-JIS comment + UTF-8 CJK value still decodes UTF-8 CJK cleanly
    const sjisCommentUtf8Val = new Uint8Array([
      0x3b, 0x20, 0x83, 0x51, 0x81, 0x5b, 0x83, 0x80, 0x96, 0xbc, 0x0a,
      ...new TextEncoder().encode('GameName = "兰斯 10"\n'),
    ]);
    assert.equal(parseIniBytes(sjisCommentUtf8Val, { preferGbk: true }).get('gamename'), '兰斯 10');
  });

  it('seeds XSYS35_FONT_SCALE in preRun ENV so async LAZYFS startup preserves custom font scale', () => {
    const envCustom = buildInitialEnv('xsystem35', {
      gothicFontPath: '/fonts/MTLc3m.ttf',
      cjkFontPath: '/fonts/NotoSansCJK-Regular.ttc',
      initialUiScale: { fontPct: 125, scrollbarPct: 140 },
    });
    assert.equal(envCustom.XSYS35_FONT_SCALE, '125');

    // Default 100% leaves XSYS35_FONT_SCALE unset; out-of-range values clamp to [80, 160]
    const envDefault = buildInitialEnv('xsystem35', { initialUiScale: { fontPct: 100 } });
    assert.equal(envDefault.XSYS35_FONT_SCALE, undefined);
    const envClamped = buildInitialEnv('xsystem35', { initialUiScale: { fontPct: 250 } });
    assert.equal(envClamped.XSYS35_FONT_SCALE, '160');

    // System 4 does not set XSYS35_FONT_SCALE (uses pre-callMain _alicehub_xsystem4_set_ui_scale)
    const envSys4 = buildInitialEnv('xsystem4', { initialUiScale: { fontPct: 130, scrollbarPct: 120 } });
    assert.equal(envSys4.XSYS35_FONT_SCALE, undefined);
  });
});

describe('modifiers.js — title cleaning, canvas scaling, prefs & modifier catalog', () => {
  it('cleans noisy engine version banners from player window titles', () => {
    assert.equal(formatPlayerTitle('System3-sdl2 1.8.0: D.P.S - Dream Program System', 'dps'), 'D.P.S - Dream Program System');
    assert.equal(formatPlayerTitle('XSystem35 Version 2.20.0: 当たって！！KUDAKERO', 'kudakero'), '当たって！！KUDAKERO');
    assert.equal(formatPlayerTitle('兰斯１０ - XSystem4', 'Rance10'), '兰斯１０');
    assert.equal(formatPlayerTitle('', 'Fallback'), 'Fallback');
  });

  it('scales classic 640x400 / 640x480 canvases to fill viewport while preserving aspect ratio', () => {
    // Fit mode scales 640x400 up cleanly inside 1280x750 -> 1200x750
    const fit = computeCanvasDisplaySize(1280, 750, 640, 400, 'fit');
    assert.equal(fit.width, 1200);
    assert.equal(fit.height, 750);

    // Integer mode scales 640x400 inside 1920x1080 by exact 2x -> 1280x800
    const intScale = computeCanvasDisplaySize(1920, 1080, 640, 400, 'integer');
    assert.equal(intScale.width, 1280);
    assert.equal(intScale.height, 800);

    // Native 1:1 mode keeps 640x400 when smaller than stage, but shrinks if stage is smaller
    const nativeFit = computeCanvasDisplaySize(1280, 750, 640, 400, 'native');
    assert.equal(nativeFit.width, 640);
    assert.equal(nativeFit.height, 400);
    const nativeShrink = computeCanvasDisplaySize(390, 600, 640, 400, 'native');
    assert.equal(nativeShrink.width, 390);
    assert.equal(nativeShrink.height, 243);
  });

  it('computes HiDPI physical WebGL2 backing sizes cleanly across desktop, Retina, mobile, 4K, and pixelArt modes', () => {
    // 1.21x desktop (2000x927 viewport with 1547x870 canvas CSS, 1280x720 game, DPR=1)
    assert.deepEqual(computeCanvasBackingSize(1547, 870, 1280, 720, 1), { width: 1547, height: 870 });

    // 2x Retina desktop (1440x810 CSS -> capped at 2560x1440 QHD to preserve crisp 2x text without 4K fillrate waste)
    assert.deepEqual(computeCanvasBackingSize(1440, 810, 1280, 720, 2), { width: 2560, height: 1440 });

    // 3x mobile landscape phone (698x393 CSS -> DPR capped at 2 -> 1396x785, crisp >1x Lanczos-2 with 2.25x less fillrate)
    assert.deepEqual(computeCanvasBackingSize(698, 393, 1280, 720, 3, { mobile: true }), { width: 1396, height: 785 });

    // Large mobile/tablet screen with mobile: true caps at 1920x1080
    assert.deepEqual(computeCanvasBackingSize(1100, 619, 1280, 720, 2, { mobile: true }), { width: 1920, height: 1080 });

    // 4K/5K desktop caps at 2560x1440 by default (and honors explicit maxDim override)
    assert.deepEqual(computeCanvasBackingSize(2560, 1440, 1280, 720, 2), { width: 2560, height: 1440 });
    assert.deepEqual(computeCanvasBackingSize(2560, 1440, 1280, 720, 2, { maxDim: 3840 }), { width: 3840, height: 2160 });

    // Never downscales below logical game size on small 1x windows
    assert.deepEqual(computeCanvasBackingSize(800, 450, 1280, 720, 1), { width: 1280, height: 720 });

    // Classic 640x480 scaled to 1080p
    assert.deepEqual(computeCanvasBackingSize(1360, 1020, 640, 480, 1), { width: 1360, height: 1020 });

    // CSS Nearest pixel-art mode with default upscaler keeps 1:1 logical drawing buffer
    assert.deepEqual(
      computeCanvasBackingSize(1440, 810, 1280, 720, 2, { pixelArt: true, upscalerMode: 'default' }),
      { width: 1280, height: 720 },
    );
    // Explicit WebGL2 upscaler (e.g. xBRZ) still renders at full HiDPI QHD resolution
    assert.deepEqual(
      computeCanvasBackingSize(1440, 810, 1280, 720, 2, { pixelArt: true, upscalerMode: 'xbrz' }),
      { width: 2560, height: 1440 },
    );
  });

  it('persists and clamps audio/display/uiScale preferences cleanly', () => {
    const store = new Map();
    const mockStorage = {
      getItem: (k) => store.get(k) ?? null,
      setItem: (k, v) => store.set(k, v),
    };
    const saved = savePlayerPrefs({
      audioMixer: { master: 999, bgm: -10, se: 135, voice: 120, muteMask: MIXER_MUTE_BGM },
      display: { scaleMode: 'integer', pixelArt: true, upscalerMode: 'anime4k', upscalerStrength: 120 },
      uiScale: { fontPct: 125, scrollbarPct: 140 },
    }, mockStorage);
    assert.equal(saved.audioMixer.master, 150);
    assert.equal(saved.audioMixer.bgm, 0);
    assert.equal(saved.audioMixer.se, 135);
    assert.equal(saved.audioMixer.muteMask, MIXER_MUTE_BGM);
    assert.equal(saved.display.scaleMode, 'integer');
    assert.equal(saved.display.pixelArt, true);
    assert.equal(saved.display.upscalerMode, 'anime4k');
    assert.equal(saved.display.autoLandscape, true);

    const loaded = loadPlayerPrefs(mockStorage);
    assert.deepEqual(loaded, saved);

    // Explicit autoLandscape=false persists cleanly
    const disabledAuto = savePlayerPrefs({
      ...saved,
      display: { ...saved.display, autoLandscape: false },
    }, mockStorage);
    assert.equal(disabledAuto.display.autoLandscape, false);
    assert.equal(loadPlayerPrefs(mockStorage).display.autoLandscape, false);
  });

  it('exposes complete System 4 and System 3 live modifier specs with zh/ja translations', () => {
    assert.ok(Object.keys(SYS4_MODIFIER_SPECS).length >= 38);
    assert.ok(Object.keys(SYS3_MODIFIER_SPECS).length >= 3);
    const r10 = getModifierSpec('xsystem4', 'rance10');
    assert.equal(r10.locks.length, 12);
    assert.equal(r10.inverted, 1 << 11);
    assert.equal(translateModifierLabel('Lock party HP', 'zh'), '锁定队伍 HP');
    assert.equal(translateModifierLabel('Lock party HP', 'ja'), 'パーティ HP 固定');
    assert.equal(getModifierSpec('system3', 'gakuenking').actions.length, 7);
  });
});

describe('lazyfs.js — sequential read-ahead prefetch & in-flight deduplication', () => {
  it('prefetches the next chunk on sequential reads and deduplicates concurrent reads', async () => {
    const chunkSize = 4096;
    const totalSize = chunkSize * 4;
    const backing = new Uint8Array(totalSize);
    for (let i = 0; i < totalSize; i++) backing[i] = i & 0xff;

    let sliceCalls = 0;
    const mockFile = {
      size: totalSize,
      slice(start, end) {
        sliceCalls += 1;
        return {
          async arrayBuffer() {
            await new Promise((r) => setTimeout(r, 5));
            return backing.slice(start, end).buffer;
          },
        };
      },
    };

    const rootNode = { contents: {} };
    const fakeFs = {
      mkdir() {},
      lookupPath() {
        return { node: rootNode };
      },
      createNode(parent, name, mode) {
        return { id: 1, name, mode, parent };
      },
      ErrnoError: class ErrnoError extends Error {
        constructor(errno) {
          super(`errno ${errno}`);
          this.errno = errno;
        }
      },
    };

    let sleepPromise = null;
    const fakeAsyncify = {
      state: 0,
      handleSleep(cb) {
        if (this.state === 2) return;
        sleepPromise = new Promise((resolve) => cb(resolve));
      },
    };

    const lazy = createLazyFs(fakeFs, {
      Asyncify: fakeAsyncify,
      threshold: 1024,
      chunkSize,
      cacheBytes: chunkSize * 8,
    });
    const node = lazy.mountLazyFile('/game/big.afa', mockFile);
    const stream = { node, position: 0 };
    const dst = new Uint8Array(chunkSize);

    // Read chunk 0 (miss -> unwind -> rewind)
    node.stream_ops.read(stream, dst, 0, chunkSize, 0);
    await sleepPromise;
    fakeAsyncify.state = 2;
    assert.equal(node.stream_ops.read(stream, dst, 0, chunkSize, 0), chunkSize);
    fakeAsyncify.state = 0;

    // Read chunk 1 sequentially -> triggers speculative prefetch of chunk 2!
    node.stream_ops.read(stream, dst, 0, chunkSize, chunkSize);
    await sleepPromise;
    fakeAsyncify.state = 2;
    assert.equal(node.stream_ops.read(stream, dst, 0, chunkSize, chunkSize), chunkSize);
    fakeAsyncify.state = 0;

    // Allow background prefetch of chunk 2 to settle
    await new Promise((r) => setTimeout(r, 30));
    assert.ok(lazy.cache.stats.prefetches >= 1);
    assert.equal(lazy.cache.has(`${node._lazyId}:2`), true);

    // Reading chunk 2 is now an INSTANT synchronous cache hit (no Asyncify sleep!)
    const prevCalls = sliceCalls;
    const n2 = node.stream_ops.read(stream, dst, 0, chunkSize, chunkSize * 2);
    assert.equal(n2, chunkSize);
    assert.equal(dst[0], backing[chunkSize * 2]);
    assert.equal(sliceCalls, prevCalls + 1); // only chunk 3 prefetched, chunk 2 hit cache
    lazy.dispose();
  });
});

describe('audio_bridge.js — bridge mixer, boost valance & reload stub', () => {
  it('supports independent Master/BGM/SE gain buses in bridge mode and safe stub on reload dispose', () => {
    const gains = [];
    class MockGainNode {
      constructor() {
        this.gain = { value: 1 };
        gains.push(this);
      }
      connect() {}
      disconnect() {}
    }
    class MockAudioCtx {
      constructor() {
        this.state = 'running';
        this.destination = {};
      }
      createGain() {
        return new MockGainNode();
      }
    }

    const bridge = createXSystem35Bridge(() => null, {
      AudioContextClass: MockAudioCtx,
      mixerMode: 'bridge',
    });
    bridge.unlockAudio();
    // gains: [0]=masterGain, [1]=bgmBusGain, [2]=seBusGain
    assert.equal(gains.length, 3);

    bridge.setUserMixer({ master: 120, bgm: 150, se: 60, muteMask: 0 });
    assert.ok(Math.abs(gains[0].gain.value - 1.2) < 1e-6);
    assert.ok(Math.abs(gains[1].gain.value - 1.5) < 1e-6);
    assert.ok(Math.abs(gains[2].gain.value - 0.6) < 1e-6);

    bridge.setUserMixer({ master: 120, bgm: 150, se: 60, muteMask: MIXER_MUTE_MASTER });
    assert.equal(gains[0].gain.value, 0);

    // Disposing with keepStub=true keeps globalThis.xsystem35 safe during page reload
    bridge.dispose({ keepStub: true });
    assert.ok(globalThis.xsystem35);
    assert.doesNotThrow(() => {
      globalThis.xsystem35.shell.syncfs();
      globalThis.xsystem35.cdPlayer.getPosition();
      globalThis.xsystem35.audio.pcm_stop(0);
    });
    delete globalThis.xsystem35;
  });
});

describe('runtime.js & i18n.js — encoding args, single key dispatch & English plurals', () => {
  it('passes --encoding / -encoding and registers uploaded custom fonts as explicit CLI overrides while keeping CJK fallback', () => {
    const s4Custom = buildEngineArgs(
      { engine: 'xsystem4', saveKey: 'xsystem4/r10', activeIni: 'AliceStart.ini' },
      { hasGothicFont: true, hasCjkFont: true, hasCustomFont: true, encoding: 'gbk' },
    );
    assert.deepEqual(s4Custom, [
      '--save-folder', '/save/xsystem4/r10',
      '--encoding', 'gbk',
      '--font-gothic', '/fonts/custom.ttf',
      '--font-mincho', '/fonts/custom.ttf',
      '/game/AliceStart.ini',
    ]);

    // Without custom font, HanaMinA CJK font defers to ENV so SC vs JP auto-selection works
    const s4DefaultCjk = buildEngineArgs(
      { engine: 'xsystem4', saveKey: 'xsystem4/r10', activeIni: 'AliceStart.ini' },
      { hasGothicFont: true, hasCjkFont: true, hasCustomFont: false, encoding: 'auto' },
    );
    assert.deepEqual(s4DefaultCjk, ['--save-folder', '/save/xsystem4/r10', '/game/AliceStart.ini']);

    const s35 = buildEngineArgs(
      { engine: 'xsystem35', saveKey: 'xsystem35/kuda', xsystem35Gr: null },
      { encoding: 'sjis', hasCustomFont: true },
    );
    assert.deepEqual(s35, [
      '-gamedir', '/game',
      '-savedir', '/save/xsystem35/kuda',
      '-encoding', 'sjis',
      '-ttfont_gothic', '/fonts/custom.ttf',
      '-ttfont_mincho', '/fonts/custom.ttf',
    ]);

    // Fallback env stays pointed at bundled Noto Sans CJK font when custom font is mounted
    const envWithCustom = buildInitialEnv('xsystem4', {
      customFontPath: '/fonts/custom.ttf',
      gothicFontPath: '/fonts/MTLc3m.ttf',
      cjkFontPath: '/fonts/NotoSansCJK-Regular.ttc',
    });
    assert.equal(envWithCustom.XSYSTEM4_FONT_FALLBACK, '/fonts/NotoSansCJK-Regular.ttc');
    assert.equal(envWithCustom.XSYSTEM35_FONT_FALLBACK, '/fonts/NotoSansCJK-Regular.ttc');

    const envDefaultNoto = buildInitialEnv('xsystem4', {
      gothicFontPath: '/fonts/MTLc3m.ttf',
      cjkFontPath: '/fonts/NotoSansCJK-Regular.ttc',
    });
    assert.equal(envDefaultNoto.XSYSTEM4_FONT_GOTHIC, '/fonts/MTLc3m.ttf');
    assert.equal(envDefaultNoto.XSYSTEM4_FONT_GOTHIC_SC, '/fonts/NotoSansCJK-Regular.ttc');
    assert.equal(envDefaultNoto.XSYSTEM4_FONT_FALLBACK, '/fonts/NotoSansCJK-Regular.ttc');
  });

  it('dispatches synthetic keys ONCE on connected target (no double input)', () => {
    const prevKb = globalThis.KeyboardEvent;
    globalThis.KeyboardEvent = class MockKeyboardEvent {
      constructor(type, init) {
        this.type = type;
        Object.assign(this, init);
      }
    };
    try {
      let targetCount = 0;
      const mockTarget = {
        isConnected: true,
        dispatchEvent() {
          targetCount += 1;
        },
      };
      dispatchSyntheticKey(mockTarget, 'Enter', 'Enter', 13, true);
      assert.equal(targetCount, 1);
    } finally {
      globalThis.KeyboardEvent = prevKb;
    }
  });

  it('uses singular English labels when count === 1', () => {
    assert.equal(t('library.count', { count: 1 }, 'en'), '1 game');
    assert.equal(t('library.count', { count: 2 }, 'en'), '2 games');
    assert.equal(t('card.files', { count: 1 }, 'en'), '1 file');
    assert.equal(t('card.files', { count: 7 }, 'en'), '7 files');
    assert.equal(t('card.saveCount', { count: 1 }, 'en'), '1 save file');
    assert.equal(t('card.saveCount', { count: 3 }, 'en'), '3 save files');
  });
});
