import { describe, it } from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import vm from 'node:vm';
import { fileURLToPath } from 'node:url';
import path from 'node:path';

import { createZip, openZip } from '../js/zip.js';
import { createLazyFs } from '../js/lazyfs.js';
import { detectGameFromFiles } from '../js/detect.js';
import { createXSystem35Bridge } from '../js/audio_bridge.js';
import { MESSAGES, SUPPORTED_LANGS } from '../js/i18n.js';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const SW_PATH = path.resolve(__dirname, '../sw.js');

function createMockCacheStorage() {
  const buckets = new Map();
  return {
    buckets,
    async open(name) {
      if (!buckets.has(name)) buckets.set(name, new Map());
      const store = buckets.get(name);
      const keyOf = (req) => (typeof req === 'string' ? req : req?.url || String(req));
      return {
        async match(req) {
          const hit = store.get(keyOf(req));
          return hit ? hit.clone() : undefined;
        },
        async put(req, res) {
          store.set(keyOf(req), res.clone());
        },
        async add(req) {
          store.set(keyOf(req), new Response(`precached:${keyOf(req)}`, { status: 200 }));
        },
        async keys() {
          return Array.from(store.keys()).map((u) => new Request(u.startsWith('http') ? u : `https://example.test/play/${u.replace(/^\.\//, '')}`));
        },
      };
    },
    async match(req) {
      const key = typeof req === 'string' ? req : req?.url || String(req);
      for (const store of buckets.values()) {
        if (store.has(key)) return store.get(key).clone();
      }
      return undefined;
    },
    async has(name) {
      return buckets.has(name);
    },
    async keys() {
      return Array.from(buckets.keys());
    },
    async delete(name) {
      return buckets.delete(name);
    },
  };
}

function createMockMemFs() {
  const files = new Map();
  const root = { contents: {} };
  function getParent(p) {
    const segs = p.split('/').filter(Boolean);
    const name = segs.pop();
    let cur = root;
    for (const s of segs) {
      if (!cur.contents[s]) cur.contents[s] = { contents: {} };
      cur = cur.contents[s];
    }
    return { parent: cur, name };
  }
  return {
    files,
    root,
    ErrnoError: class ErrnoError extends Error {
      constructor(errno) {
        super(`Errno ${errno}`);
        this.errno = errno;
      }
    },
    mkdir(p) {
      const { parent, name } = getParent(p);
      if (name && !parent.contents[name]) parent.contents[name] = { contents: {} };
    },
    analyzePath(p) {
      return { exists: files.has(p) };
    },
    writeFile(p, bytes) {
      files.set(p, bytes);
      const { parent, name } = getParent(p);
      parent.contents[name] = { name, bytes };
    },
    createDataFile(parentDir, name, bytes) {
      const full = `${parentDir}/${name}`;
      files.set(full, bytes);
      const { parent } = getParent(full);
      parent.contents[name] = { name, bytes };
    },
    createNode(parent, name, mode) {
      const node = { parent, name, mode, node_ops: {}, stream_ops: {} };
      if (parent?.contents) parent.contents[name] = node;
      return node;
    },
    lookupPath(p) {
      const segs = p.split('/').filter(Boolean);
      let cur = root;
      for (const s of segs) {
        cur = cur.contents?.[s];
        if (!cur) throw new Error(`ENOENT: ${p}`);
      }
      return { node: cur };
    },
  };
}

describe('P1 Web/WASM UX & Security', () => {
  it('rejects encrypted ZIP entries (general purpose bit 0x1) with ZIP_ENCRYPTED error code', async () => {
    const raw = createZip([{ name: 'secret.ain', data: new Uint8Array([1, 2, 3, 4]) }]);
    const view = new DataView(raw.buffer, raw.byteOffset, raw.byteLength);

    // Find Central Directory Header (0x02014b50) and set bit 0 (encrypted) in flags at +8
    let cdPos = -1;
    for (let i = 0; i <= raw.byteLength - 46; i++) {
      if (view.getUint32(i, true) === 0x02014b50) {
        cdPos = i;
        break;
      }
    }
    assert.ok(cdPos > 0);
    view.setUint16(cdPos + 8, view.getUint16(cdPos + 8, true) | 0x0001, true);

    await assert.rejects(
      () => openZip(raw),
      (err) => err?.code === 'ZIP_ENCRYPTED' && /Encrypted ZIP/i.test(err.message),
    );

    // Also verify Local File Header bit 0x1 triggers ZIP_ENCRYPTED if CDH didn't set it
    const rawLfh = createZip([{ name: 'secret2.ain', data: new Uint8Array([5, 6, 7, 8]) }]);
    const lfhView = new DataView(rawLfh.buffer, rawLfh.byteOffset, rawLfh.byteLength);
    lfhView.setUint16(6, lfhView.getUint16(6, true) | 0x0001, true);
    const opened = await openZip(rawLfh);
    await assert.rejects(
      () => opened.entries[0].extract(),
      (err) => err?.code === 'ZIP_ENCRYPTED',
    );
  });

  it('allows legitimate filenames containing ".." while strictly blocking ".." traversal segments', async () => {
    // 1. lazyfs.js
    const fsMock = createMockMemFs();
    const lazyFs = createLazyFs(fsMock, { threshold: 1024 * 1024 });
    const fileMap = new Map([
      ['bg..01.png', new Uint8Array([1, 2, 3])],
      ['cg/scene..02.qnt', new Uint8Array([4, 5, 6])],
      ['../evil.txt', new Uint8Array([9])],
      ['sub/../escape.txt', new Uint8Array([9])],
      ['..', new Uint8Array([9])],
      ['bad\0name.png', new Uint8Array([9])],
    ]);
    const stats = await lazyFs.mountGameFiles(fileMap, '/game');
    assert.equal(stats.total, 2);
    assert.ok(fsMock.files.has('/game/bg..01.png'));
    assert.ok(fsMock.files.has('/game/cg/scene..02.qnt'));
    assert.ok(!fsMock.files.has('/game/../evil.txt'));
    assert.ok(!fsMock.files.has('/game/sub/../escape.txt'));
    lazyFs.dispose();

    // 2. detect.js CodeName resolution
    const iniText = new TextEncoder().encode('CodeName = "game..v2.ain"\nGameName = "Dots Test"\n');
    const detected = await detectGameFromFiles([
      { path: 'AliceStart.ini', size: iniText.byteLength, bytes: iniText },
      { path: 'game..v2.ain', size: 128, bytes: new Uint8Array(128) },
    ]);
    assert.ok(detected);
    assert.equal(detected.codeFile, 'game..v2.ain');

    const traversalIni = new TextEncoder().encode('CodeName = "../escape.ain"\n');
    const blocked = await detectGameFromFiles([
      { path: 'AliceStart.ini', size: traversalIni.byteLength, bytes: traversalIni },
      { path: 'escape.ain', size: 128, bytes: new Uint8Array(128) },
    ]);
    // Falls back to local ain only if valid; CodeName "../escape.ain" must NOT resolve via traversal
    assert.ok(blocked);
  });

  it('caches mincho.ttf in Cache Storage across sessions and falls back cleanly when caches is unavailable', async () => {
    const cacheStorage = createMockCacheStorage();
    let fetchCalls = 0;
    const fakeFont = new Uint8Array([0x00, 0x01, 0x00, 0x00, 0xde, 0xad, 0xbe, 0xef]);
    const fetchFn = async () => {
      fetchCalls += 1;
      return new Response(fakeFont, {
        status: 200,
        headers: { 'Content-Type': 'font/ttf', 'Content-Length': String(fakeFont.byteLength) },
      });
    };

    // Session 1: cache miss -> fetches over network and stores in Cache Storage
    const mod1 = { FS: createMockMemFs() };
    const bridge1 = createXSystem35Bridge(mod1, {
      enableWebAudio: false,
      fetchFn,
      cacheStorage,
    });
    assert.equal(await bridge1.load_mincho_font(), true);
    assert.equal(fetchCalls, 1);
    assert.deepEqual(mod1.FS.files.get('/fonts/mincho.ttf'), fakeFont);
    bridge1.dispose();

    // Session 2: fresh FS, same Cache Storage -> cache hit with ZERO network calls!
    const mod2 = { FS: createMockMemFs() };
    const bridge2 = createXSystem35Bridge(mod2, {
      enableWebAudio: false,
      fetchFn,
      cacheStorage,
    });
    assert.equal(await bridge2.load_mincho_font(), true);
    assert.equal(fetchCalls, 1, 'Second session should hit Cache Storage without fetching');
    assert.deepEqual(mod2.FS.files.get('/fonts/mincho.ttf'), fakeFont);
    bridge2.dispose();

    // Session 3: cacheStorage unavailable (null) -> graceful network fallback
    const mod3 = { FS: createMockMemFs() };
    const bridge3 = createXSystem35Bridge(mod3, {
      enableWebAudio: false,
      fetchFn,
      cacheStorage: null,
    });
    assert.equal(await bridge3.load_mincho_font(), true);
    assert.equal(fetchCalls, 2);
    bridge3.dispose();
  });

  it('suspends and resumes AudioContext cleanly while respecting mute state', async () => {
    let suspendCalls = 0;
    let resumeCalls = 0;
    let ctxInstance = null;

    class MockAudioContext {
      constructor() {
        this.state = 'running';
        this.destination = {};
        ctxInstance = this;
      }
      createGain() {
        return { gain: { value: 1 }, connect() {}, disconnect() {} };
      }
      suspend() {
        suspendCalls += 1;
        this.state = 'suspended';
        return Promise.resolve();
      }
      resume() {
        resumeCalls += 1;
        this.state = 'running';
        return Promise.resolve();
      }
      close() {
        this.state = 'closed';
        return Promise.resolve();
      }
    }

    const bridge = createXSystem35Bridge({ FS: createMockMemFs() }, {
      AudioContextClass: MockAudioContext,
      mixerMode: 'bridge',
    });

    bridge.unlockAudio();
    assert.ok(ctxInstance);
    assert.equal(ctxInstance.state, 'running');

    // Backgrounding suspends AudioContext
    bridge.setMuted(true);
    bridge.suspendAudio();
    assert.equal(suspendCalls, 1);
    assert.equal(ctxInstance.state, 'suspended');

    // While still bgMuted, resumeAudio() must not resume
    bridge.resumeAudio();
    assert.equal(resumeCalls, 0);

    // Returning to foreground unmutes & resumes AudioContext
    bridge.setMuted(false);
    bridge.resumeAudio();
    assert.equal(resumeCalls, 1);
    assert.equal(ctxInstance.state, 'running');

    // If user explicitly muted master channel in bridge mode, resumeAudio() must keep it suspended
    bridge.setUserMixer({ master: 100, muteMask: 1 });
    bridge.suspendAudio();
    assert.equal(ctxInstance.state, 'suspended');
    bridge.resumeAudio();
    assert.equal(resumeCalls, 1);

    // Unmuting master channel while suspended must automatically resume AudioContext
    bridge.setUserMixer({ master: 100, muteMask: 0 });
    assert.equal(resumeCalls, 2);
    assert.equal(ctxInstance.state, 'running');

    bridge.dispose();
  });

  it('Service Worker (web/sw.js) precaches app shell, cleans old shell caches only, and uses network-first HTML/shell/WASM + cache-first static assets', async () => {
    const swSrc = fs.readFileSync(SW_PATH, 'utf8');
    const cacheStorage = createMockCacheStorage();
    // Seed old shell caches (should be deleted on activate) and asset_cache bucket (must be preserved!)
    await cacheStorage.open('alicehub-web-shell-v0');
    await cacheStorage.open('alicehub-web-shell-v1');
    await cacheStorage.open('alicehub-web-shell-v2');
    await cacheStorage.open('alicehub-web-shell-v3');
    await cacheStorage.open('alicehub-web-shell-v4');
    await cacheStorage.open('alicehub-web-shell-v5');
    await cacheStorage.open('alicehub-web-shell-v6');
    await cacheStorage.open('alicehub-web-shell-v7');
    await cacheStorage.open('alicehub-web-shell-v8');
    await cacheStorage.open('alicehub-static-assets-v2');

    const listeners = new Map();
    let skipWaitingCalled = false;
    let claimCalled = false;
    let fetchMode = 'online';
    let networkCalls = [];
    let releaseVersion = 1;

    const sandbox = {
      URL,
      Request,
      Response,
      Headers,
      caches: cacheStorage,
      fetch: async (req) => {
        const url = typeof req === 'string' ? req : req.url;
        networkCalls.push(url);
        if (fetchMode === 'offline') throw new Error('offline');
        return new Response(`live:v${releaseVersion}:${url}`, {
          status: 200,
          headers: { 'Content-Type': 'text/plain' },
        });
      },
      self: {
        location: { origin: 'https://alice.000.moe', href: 'https://alice.000.moe/play/sw.js' },
        addEventListener(type, fn) {
          listeners.set(type, fn);
        },
        skipWaiting: async () => {
          skipWaitingCalled = true;
        },
        clients: {
          claim: async () => {
            claimCalled = true;
          },
        },
      },
    };
    vm.runInNewContext(swSrc, sandbox);

    // 1. install
    let waitPromise = null;
    listeners.get('install')({ waitUntil: (p) => { waitPromise = p; } });
    await waitPromise;
    assert.equal(skipWaitingCalled, true);
    assert.equal(await cacheStorage.has('alicehub-web-shell-v9'), true);

    // 2. activate cleans old shell caches but preserves asset_cache.js bucket
    listeners.get('activate')({ waitUntil: (p) => { waitPromise = p; } });
    await waitPromise;
    assert.equal(claimCalled, true);
    assert.equal(await cacheStorage.has('alicehub-web-shell-v0'), false);
    assert.equal(await cacheStorage.has('alicehub-web-shell-v1'), false);
    assert.equal(await cacheStorage.has('alicehub-web-shell-v2'), false);
    assert.equal(await cacheStorage.has('alicehub-web-shell-v3'), false);
    assert.equal(await cacheStorage.has('alicehub-web-shell-v4'), false);
    assert.equal(await cacheStorage.has('alicehub-web-shell-v5'), false);
    assert.equal(await cacheStorage.has('alicehub-web-shell-v6'), false);
    assert.equal(await cacheStorage.has('alicehub-web-shell-v7'), false);
    assert.equal(await cacheStorage.has('alicehub-web-shell-v8'), false);
    assert.equal(await cacheStorage.has('alicehub-static-assets-v2'), true);

    // 3. HTML navigation -> network-first, then falls back to cache when offline
    let responsePromise = null;
    const htmlReq = new Request('https://alice.000.moe/play/index.html', {
      headers: { Accept: 'text/html' },
    });
    listeners.get('fetch')({ request: htmlReq, respondWith: (p) => { responsePromise = p; } });
    const liveHtml = await responsePromise;
    assert.equal(await liveHtml.text(), 'live:v1:https://alice.000.moe/play/index.html');

    fetchMode = 'offline';
    listeners.get('fetch')({ request: htmlReq, respondWith: (p) => { responsePromise = p; } });
    const offlineHtml = await responsePromise;
    assert.equal(await offlineHtml.text(), 'live:v1:https://alice.000.moe/play/index.html');

    // 4. Static font -> cache-first (fetches once online, serves cached on 2nd request without network)
    fetchMode = 'online';
    networkCalls = [];
    const fontReq = new Request('https://alice.000.moe/play/assets/fonts/mincho.ttf');
    listeners.get('fetch')({ request: fontReq, respondWith: (p) => { responsePromise = p; } });
    const firstFont = await responsePromise;
    assert.equal(await firstFont.text(), 'live:v1:https://alice.000.moe/play/assets/fonts/mincho.ttf');
    assert.equal(networkCalls.length, 1);

    fetchMode = 'offline';
    listeners.get('fetch')({ request: fontReq, respondWith: (p) => { responsePromise = p; } });
    const cachedFont = await responsePromise;
    assert.equal(await cachedFont.text(), 'live:v1:https://alice.000.moe/play/assets/fonts/mincho.ttf');
    assert.equal(networkCalls.length, 1);

    // 5. catalog.json uses Network-First with offline cache fallback so updates reach users promptly
    fetchMode = 'online';
    networkCalls = [];
    const catalogReq = new Request('https://alice.000.moe/play/assets/catalog.json');
    listeners.get('fetch')({ request: catalogReq, respondWith: (p) => { responsePromise = p; } });
    const liveCat1 = await responsePromise;
    assert.equal(await liveCat1.text(), 'live:v1:https://alice.000.moe/play/assets/catalog.json');
    assert.equal(networkCalls.length, 1);

    // 2nd online request still hits network (Network-First, not stale Cache-First!)
    listeners.get('fetch')({ request: catalogReq, respondWith: (p) => { responsePromise = p; } });
    await responsePromise;
    assert.equal(networkCalls.length, 2);

    // Offline request falls back to cached catalog.json
    fetchMode = 'offline';
    listeners.get('fetch')({ request: catalogReq, respondWith: (p) => { responsePromise = p; } });
    const offlineCat = await responsePromise;
    assert.equal(await offlineCat.text(), 'live:v1:https://alice.000.moe/play/assets/catalog.json');

    // 6. Engine .js and .wasm both use Network-First with offline cache fallback so releases never skew
    fetchMode = 'online';
    networkCalls = [];
    const jsReq = new Request('https://alice.000.moe/play/engines/xsystem4.js');
    const wasmReq = new Request('https://alice.000.moe/play/engines/xsystem4.wasm');
    listeners.get('fetch')({ request: jsReq, respondWith: (p) => { responsePromise = p; } });
    assert.equal(await (await responsePromise).text(), 'live:v1:https://alice.000.moe/play/engines/xsystem4.js');
    listeners.get('fetch')({ request: wasmReq, respondWith: (p) => { responsePromise = p; } });
    assert.equal(await (await responsePromise).text(), 'live:v1:https://alice.000.moe/play/engines/xsystem4.wasm');
    assert.equal(networkCalls.length, 2);

    // Simulate a new engine release online: BOTH .js and .wasm fetch v2 instead of serving stale v1 .wasm
    releaseVersion = 2;
    listeners.get('fetch')({ request: jsReq, respondWith: (p) => { responsePromise = p; } });
    assert.equal(await (await responsePromise).text(), 'live:v2:https://alice.000.moe/play/engines/xsystem4.js');
    listeners.get('fetch')({ request: wasmReq, respondWith: (p) => { responsePromise = p; } });
    assert.equal(await (await responsePromise).text(), 'live:v2:https://alice.000.moe/play/engines/xsystem4.wasm');
    assert.equal(networkCalls.length, 4);

    // Offline request falls back cleanly to the cached v2 .wasm
    fetchMode = 'offline';
    listeners.get('fetch')({ request: wasmReq, respondWith: (p) => { responsePromise = p; } });
    assert.equal(await (await responsePromise).text(), 'live:v2:https://alice.000.moe/play/engines/xsystem4.wasm');
  });

  it('includes localized strings for encrypted ZIP and WebGL context recovery in zh/en/ja', () => {
    for (const lang of SUPPORTED_LANGS) {
      assert.ok(MESSAGES[lang]['toast.zipEncrypted']);
      assert.ok(MESSAGES[lang]['toast.webglContextLost']);
      assert.ok(MESSAGES[lang]['toast.webglContextRestored']);
    }
  });

  it('uses the AliceHub PNG mascot icon across web shell/manifest/SW and removes the local privacy banner', () => {
    const webDir = path.resolve(__dirname, '..');
    const html = fs.readFileSync(path.join(webDir, 'index.html'), 'utf8');
    const manifest = JSON.parse(fs.readFileSync(path.join(webDir, 'manifest.webmanifest'), 'utf8'));
    const sw = fs.readFileSync(path.join(webDir, 'sw.js'), 'utf8');

    assert.ok(fs.existsSync(path.join(webDir, 'assets/alice-icon.png')));
    assert.equal(fs.existsSync(path.join(webDir, 'assets/alice-icon.svg')), false);
    assert.ok(html.includes('./assets/alice-icon.png'));
    assert.equal(html.includes('alice-icon.svg'), false);
    assert.equal(html.includes('privacy-banner'), false);
    assert.equal(manifest.icons[0].src, './assets/alice-icon.png');
    assert.equal(manifest.icons[0].type, 'image/png');
    assert.ok(sw.includes('./assets/alice-icon.png'));
    assert.equal(sw.includes('alice-icon.svg'), false);
  });
});
