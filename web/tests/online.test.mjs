import { describe, it } from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

import { createZip } from '../js/zip.js';
import {
  createPersistentChunkStore,
  createRemoteRangeFile,
  createRemoteSubRangeFile,
  inspectRemoteZipLayout,
} from '../js/remote_fs.js';
import {
  DEFAULT_CDN_BASE_URL,
  DEFAULT_STREAM_PRELOAD_MODE,
  ONLINE_TERMS,
  ONLINE_TERMS_VERSION,
  applyVirtualOverlays,
  createSha256Hasher,
  createStreamingLibraryRecord,
  createStreamingPreloader,
  downloadOnlineGameOffline,
  fetchAllCgManifest,
  fetchModReleases,
  fetchUncensoredManifest,
  getOfficialStoresForGame,
  getRemotePrefetchWindowForMode,
  installAllCgSave,
  installOnlineZipModOverlay,
  isOnlineConsentGranted,
  loadOnlineSettings,
  matchCatalogGameId,
  normalizeCdnBaseUrl,
  normalizeStreamPreloadMode,
  parseAfaTocEndOffset,
  preloadStreamingArchiveHeaders,
  readSaveBackupZip,
  removeOnlineModOverlayFiles,
  resolveLaunchTargetAfterOverlays,
  resolveOnlineStreamingFiles,
  restoreSaveBackup,
  saveOnlineSettings,
  sha256Hex,
} from '../js/online.js';
import { createLazyFs } from '../js/lazyfs.js';
import { launchCatalogEntrySync } from '../js/app.js';
import { resolveGameFiles } from '../js/storage.js';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const WEB_CATALOG_PATH = path.resolve(__dirname, '../assets/catalog.json');

function createRangeMockFetch(filesByUrl) {
  const requests = [];
  const fetchFn = async (url, init = {}) => {
    const range = init?.headers?.Range || init?.headers?.range || '';
    requests.push({ url, range });
    const entry = filesByUrl[url];
    if (!entry) {
      return new Response('Not Found', { status: 404 });
    }
    if (typeof entry === 'string') {
      return new Response(entry, { status: 200, headers: { 'Content-Type': 'application/json' } });
    }
    const bytes = entry instanceof Uint8Array ? entry : new Uint8Array(entry);
    if (range) {
      const m = /^bytes=(\d+)-(\d+)$/.exec(range);
      if (m) {
        const s = Number(m[1]);
        const e = Math.min(bytes.byteLength - 1, Number(m[2]));
        const slice = bytes.slice(s, e + 1);
        return new Response(slice, {
          status: 206,
          headers: {
            'Content-Range': `bytes ${s}-${e}/${bytes.byteLength}`,
            'Content-Length': String(slice.byteLength),
            'Accept-Ranges': 'bytes',
            ETag: '"test-etag"',
          },
        });
      }
    }
    return new Response(bytes, {
      status: 200,
      headers: { 'Content-Length': String(bytes.byteLength), ETag: '"test-etag"' },
    });
  };
  return { fetchFn, requests };
}

function createFakeIdb() {
  const stores = new Map();
  const makeReq = (fn) => {
    const req = { result: undefined, error: null, onsuccess: null, onerror: null };
    queueMicrotask(() => {
      try {
        req.result = fn();
        req.onsuccess?.();
      } catch (err) {
        req.error = err;
        req.onerror?.();
      }
    });
    return req;
  };
  const db = {
    objectStoreNames: { contains: (n) => stores.has(n) },
    createObjectStore(n) {
      const map = new Map();
      stores.set(n, map);
      return {
        indexNames: { contains: () => true },
        createIndex() {},
      };
    },
    transaction(name) {
      if (!stores.has(name)) stores.set(name, new Map());
      const map = stores.get(name);
      const tx = {
        oncomplete: null,
        onerror: null,
        onabort: null,
        objectStore() {
          return {
            indexNames: { contains: () => true },
            put(val, key) {
              return makeReq(() => {
                map.set(key, val);
                return key;
              });
            },
            get(key) {
              return makeReq(() => map.get(key));
            },
            delete(key) {
              return makeReq(() => {
                map.delete(key);
                return undefined;
              });
            },
            openCursor() {
              const req = { result: null, onsuccess: null, onerror: null };
              const entries = Array.from(map.entries());
              let idx = 0;
              const emit = () => {
                if (idx >= entries.length) {
                  req.result = null;
                  req.onsuccess?.();
                  return;
                }
                const [key, value] = entries[idx++];
                req.result = {
                  key,
                  value,
                  delete() {
                    map.delete(key);
                  },
                  continue() {
                    queueMicrotask(emit);
                  },
                };
                req.onsuccess?.();
              };
              queueMicrotask(emit);
              return req;
            },
          };
        },
      };
      setTimeout(() => tx.oncomplete?.(), 10);
      return tx;
    },
    close() {},
  };

  return {
    stores,
    open() {
      const req = {
        result: db,
        onupgradeneeded: null,
        onsuccess: null,
        onerror: null,
        onblocked: null,
      };
      queueMicrotask(() => {
        if (!stores.has('FILE_DATA')) {
          stores.set('FILE_DATA', new Map());
          req.onupgradeneeded?.();
        }
        req.onsuccess?.();
      });
      return req;
    },
  };
}

describe('remote_fs.js — HTTP Range streaming, chunk LRU cache & remote Stored-ZIP layout', () => {
  for (const prefetch of [false, true]) {
    it(`stops scheduling after a failed ${prefetch ? 'prefetch' : 'read'} without cancelling shared chunks`, async () => {
      const chunkSize = 16 * 1024;
      const requests = [];
      let release;
      const gate = new Promise((resolve) => { release = resolve; });
      const file = createRemoteRangeFile({
        url: 'https://example.com/stream.afa',
        size: 24 * chunkSize,
        chunkSize,
        async fetchFn(url, { headers }) {
          requests.push(headers.Range);
          if (headers.Range.startsWith('bytes=0-')) return new Response(null, { status: 404 });
          await gate;
          return new Response(new Uint8Array(chunkSize).fill(42), { status: 206 });
        },
      });

      const failed = prefetch ? file.prefetchRange() : file.arrayBuffer();
      const shared = file.slice(chunkSize, chunkSize + 3).arrayBuffer();
      await assert.rejects(failed, /HTTP 404/);
      const started = requests.length;
      release();
      assert.deepEqual(new Uint8Array(await shared), Uint8Array.of(42, 42, 42));
      await new Promise((resolve) => setImmediate(resolve));
      assert.equal(requests.length, started, 'failed ranges must not keep downloading in the background');
      assert.equal(file.isForegroundBusy(), false);
    });
  }

  it('rejects cancelled reads even when all requested chunks are cached', async () => {
    const chunkSize = 16 * 1024;
    const url = 'https://example.com/cached.afa';
    const bytes = new Uint8Array(chunkSize * 3);
    const { fetchFn } = createRangeMockFetch({ [url]: bytes });
    const file = createRemoteRangeFile({
      url, size: bytes.length, chunkSize, fetchFn,
      chunkStore: createPersistentChunkStore({ useOpfs: false }),
    });
    await file.prefetchRange();
    const controller = new AbortController();
    controller.abort();
    const slice = file.slice(0, bytes.length, { signal: controller.signal });
    await assert.rejects(slice.arrayBuffer(), { name: 'AbortError' });

    for (const end of [chunkSize, bytes.length]) {
      const duringRead = new AbortController();
      const pending = file.slice(0, end, { signal: duringRead.signal }).arrayBuffer();
      duringRead.abort();
      await assert.rejects(pending, { name: 'AbortError' });
    }
  });

  it('assembles unaligned ranges by offset when the first chunk finishes last', async () => {
    const chunkSize = 16 * 1024;
    const bytes = Uint8Array.from({ length: chunkSize * 9 + 51 }, (_, i) => i % 251);
    const url = 'https://example.com/music.ogg';
    const { fetchFn } = createRangeMockFetch({ [url]: bytes });
    const file = createRemoteRangeFile({
      url, size: bytes.length, chunkSize,
      async fetchFn(url, init) {
        if (init.headers.Range.startsWith('bytes=0-')) await new Promise((resolve) => setImmediate(resolve));
        return fetchFn(url, init);
      },
    });
    const slice = file.slice(111, bytes.length - 7);
    assert.deepEqual(new Uint8Array(await slice.arrayBuffer()), bytes.subarray(111, bytes.length - 7));
  });

  it('fetches byte ranges on demand, caches chunks across slices, and supports zero-copy sub-ranges', async () => {
    const payload = new Uint8Array(64 * 1024);
    for (let i = 0; i < payload.length; i++) payload[i] = i & 0xff;
    const url = 'https://alicehub.000.moe/rance10/files/test.afa';
    const { fetchFn, requests } = createRangeMockFetch({ [url]: payload });
    const chunkStore = createPersistentChunkStore({ maxBytes: 16 * 1024 * 1024, useOpfs: false });

    let activeCount = 0;
    let peakActive = 0;
    const rf = createRemoteRangeFile({
      url,
      size: payload.byteLength,
      name: 'test.afa',
      sha256: 'a'.repeat(64),
      chunkSize: 16 * 1024,
      chunkStore,
      fetchFn,
      onNetworkActivity: (delta) => {
        activeCount += delta;
        peakActive = Math.max(peakActive, activeCount);
      },
    });

    // Cross-chunk slice [16380 .. 16390) fetches chunks 0 and 1
    const ab1 = await rf.slice(16380, 16390).arrayBuffer();
    assert.deepEqual(new Uint8Array(ab1), payload.subarray(16380, 16390));
    assert.equal(requests.length, 2);
    assert.equal(activeCount, 0);
    assert.ok(peakActive >= 1);

    // Repeat read inside cached chunks hits chunkStore with ZERO additional network requests!
    const ab2 = await rf.slice(100, 200).arrayBuffer();
    assert.deepEqual(new Uint8Array(ab2), payload.subarray(100, 200));
    assert.equal(requests.length, 2);

    // Sub-range view over RemoteRangeFile reads exact bytes without extra copies
    const sub = createRemoteSubRangeFile(rf, 16384, 512, 'inner.afa');
    const ab3 = await sub.slice(4, 20).arrayBuffer();
    assert.deepEqual(new Uint8Array(ab3), payload.subarray(16388, 16404));
    assert.equal(requests.length, 2);
  });

  it('inspects a remote Method-0 STORE ZIP via Range and exposes inner files for zero-extract streaming', async () => {
    const afaBytes = new Uint8Array(12000).map((_, i) => (i * 7) & 0xff);
    const iniBytes = new TextEncoder().encode('CodeName = "Rance10.ain"\n');
    const zipBytes = createZip([
      { name: 'Rance10Mod/Rance10.ain', data: new Uint8Array([0x41, 0x49, 0x4e, 0x30]) },
      { name: 'Rance10Mod/AliceStart.ini', data: iniBytes },
      { name: 'Rance10Mod/Rance10ModCG.afa', data: afaBytes },
    ]);
    const url = 'https://alicehub.000.moe/rance10/files/mods/bfyy-test.zip';
    const { fetchFn } = createRangeMockFetch({ [url]: zipBytes });
    const remoteZip = createRemoteRangeFile({
      url,
      size: zipBytes.byteLength,
      name: 'bfyy-test.zip',
      chunkSize: 16 * 1024,
      fetchFn,
    });

    const layout = await inspectRemoteZipLayout(remoteZip);
    assert.equal(layout.allStored, true);
    assert.equal(layout.entries.length, 3);
    // Common wrapper directory `Rance10Mod/` was stripped automatically
    const cgEntry = layout.entries.find((e) => e.path === 'Rance10ModCG.afa');
    assert.ok(cgEntry);
    assert.equal(cgEntry.size, afaBytes.byteLength);
    assert.ok(cgEntry.dataOffset > 0);

    const sub = createRemoteSubRangeFile(remoteZip, cgEntry.dataOffset, cgEntry.size, cgEntry.path);
    const sample = new Uint8Array(await sub.slice(1000, 1064).arrayBuffer());
    assert.deepEqual(sample, afaBytes.subarray(1000, 1064));

    // Known game subdirectory `Data/` must NOT be stripped as a wrapper directory!
    const dataZip = createZip([
      { name: 'Data/Rance10CG.afa', data: new Uint8Array([1, 2, 3, 4]) },
      { name: 'Data/Rance10BGM.afa', data: new Uint8Array([5, 6, 7, 8]) },
    ]);
    const dataUrl = 'https://alicehub.000.moe/rance10/files/mods/data-only.zip';
    const { fetchFn: dataFetch } = createRangeMockFetch({ [dataUrl]: dataZip });
    const dataRemote = createRemoteRangeFile({ url: dataUrl, size: dataZip.byteLength, name: 'data-only.zip', chunkSize: 16 * 1024, fetchFn: dataFetch });
    const dataLayout = await inspectRemoteZipLayout(dataRemote);
    assert.equal(dataLayout.allStored, true);
    assert.equal(dataLayout.entries.some((e) => e.path === 'Data/Rance10CG.afa'), true);
    assert.equal(dataLayout.entries.some((e) => e.path === 'Data/Rance10BGM.afa'), true);
  });

  it('prevents OPFS 0-byte write/read race via pendingWrites write-through map and expectedSize guard', async () => {
    // Simulate Chrome OPFS where getFileHandle({create:true}) + createWritable() immediately exposes a
    // 0-byte file on disk until writable.close() resolves asynchronously 25ms later.
    const diskFiles = new Map();
    const fakeDir = {
      async getDirectoryHandle() { return fakeDir; },
      async getFileHandle(name, opts = {}) {
        if (!diskFiles.has(name)) {
          if (!opts.create) throw new DOMException('NotFound', 'NotFoundError');
          diskFiles.set(name, new Uint8Array(0));
        }
        return {
          async getFile() {
            const bytes = diskFiles.get(name) || new Uint8Array(0);
            return new Blob([bytes]);
          },
          async createWritable() {
            // Immediately truncate file on disk to 0 bytes like Chrome's OPFS FileSystemWritableFileStream
            diskFiles.set(name, new Uint8Array(0));
            let pendingBuf = new Uint8Array(0);
            return {
              async write(chunk) {
                pendingBuf = chunk instanceof Uint8Array ? chunk.slice() : new Uint8Array(chunk);
              },
              async close() {
                await new Promise((r) => setTimeout(r, 25));
                diskFiles.set(name, pendingBuf);
              },
              async abort() {},
            };
          },
        };
      },
      async removeEntry(name) { diskFiles.delete(name); },
      async *entries() {
        for (const [k] of diskFiles.entries()) yield [k, await this.getFileHandle(k)];
      },
    };
    const prevNav = Object.getOwnPropertyDescriptor(globalThis, 'navigator');
    Object.defineProperty(globalThis, 'navigator', {
      configurable: true,
      value: { storage: { getDirectory: async () => fakeDir } },
    });
    try {
      const store = createPersistentChunkStore({ maxBytes: 4 * 1024 * 1024, useOpfs: true });
      const chunk0 = new Uint8Array(4096).map((_, i) => (i * 3 + 7) & 0xff);
      // Fire put() WITHOUT awaiting, then immediately read the same key while OPFS holds 0 bytes
      const putPromise = store.put('race-key-0', chunk0);
      const immediateRead = await store.get('race-key-0', chunk0.byteLength);
      assert.deepEqual(immediateRead, chunk0, 'Write-through pendingWrites must serve full bytes during in-flight OPFS write');
      await putPromise;

      // After OPFS write completes, stats report totalBytes & entries cleanly
      const stats = await store.getStats();
      assert.equal(stats.totalBytes, chunk0.byteLength);
      assert.equal(stats.entries, 1);
      // If disk somehow held a truncated file, expectedSize rejects it (returns null -> refetches)
      diskFiles.set('race-key-0', new Uint8Array(0));
      const truncated = await store.get('race-key-0', chunk0.byteLength);
      assert.equal(truncated, null);
    } finally {
      if (prevNav) Object.defineProperty(globalThis, 'navigator', prevNav);
      else delete globalThis.navigator;
    }
  });
});

describe('online.js — Opt-in consent, 173-game catalog matching, All-CG saves, overlays & streaming', () => {
  const catalog = JSON.parse(fs.readFileSync(WEB_CATALOG_PATH, 'utf8'));

  it('ships complete 173-game web catalog with sizes, official stores, and opt-in disabled by default', () => {
    assert.equal(catalog.version, 1);
    assert.equal(catalog.defaultCdnBaseUrl, DEFAULT_CDN_BASE_URL);
    assert.ok(catalog.games.length >= 170);
    assert.equal(catalog.games.filter((g) => g.sizeBytes > 0).length, catalog.games.length);
    assert.ok(ONLINE_TERMS.zh.length > 200 && ONLINE_TERMS.en.length > 200 && ONLINE_TERMS.ja.length > 200);

    const mem = new Map();
    const fakeStorage = {
      getItem: (k) => mem.get(k) ?? null,
      setItem: (k, v) => mem.set(k, String(v)),
    };
    const initial = loadOnlineSettings(fakeStorage);
    assert.equal(initial.enabled, false);
    assert.equal(initial.termsAccepted, false);
    assert.equal(isOnlineConsentGranted(initial), false);

    // Enabling without accepting terms still denies consent
    const half = saveOnlineSettings({ enabled: true, termsAccepted: false }, fakeStorage);
    assert.equal(isOnlineConsentGranted(half), false);

    const accepted = saveOnlineSettings(
      { enabled: true, termsAccepted: true, cdnBaseUrl: 'https://cdn.example.com///' },
      fakeStorage,
    );
    assert.equal(isOnlineConsentGranted(accepted), true);
    assert.equal(accepted.cdnBaseUrl, 'https://cdn.example.com');
    assert.equal(normalizeCdnBaseUrl('javascript:alert(1)'), DEFAULT_CDN_BASE_URL);
  });

  it('matches local games to catalog IDs accurately while excluding spin-offs, and resolves official stores', () => {
    assert.equal(
      matchCatalogGameId({ engine: 'xsystem4', title: 'Rance10_CN', codeFile: 'Rance10.ain' }, ['Rance10.ain'], catalog),
      'rance10',
    );
    assert.equal(
      matchCatalogGameId({ engine: 'xsystem4', title: 'Sengoku', codeFile: '战国兰斯.ain' }, ['战国兰斯.ain'], catalog),
      'sengokurance',
    );
    assert.equal(
      matchCatalogGameId({ engine: 'xsystem35', title: 'Rance5D' }, ['R5D_SA.ALD'], catalog),
      'rance5d',
    );
    // Spin-off exclusion must NOT match parent `rance06` or `evenicle`
    assert.notEqual(
      matchCatalogGameId({ engine: 'xsystem4', title: 'Rance 6 After' }, ['rance6after.ain', 'rance6.ain'], catalog),
      'rance06',
    );

    const r10Stores = getOfficialStoresForGame('rance10', catalog, 'zh');
    assert.ok(r10Stores.length >= 3);
    assert.ok(r10Stores.some((s) => s.url.startsWith('https://www.alicesoft.com/')));
    const fallbackStores = getOfficialStoresForGame('nonexistent_game', catalog, 'zh');
    assert.equal(fallbackStores.length, 2);
  });

  it('installs SHA-256 verified All-CG save with pre-overwrite backup, restore, and Rance 10 SaveData mirror', async () => {
    const saveZip = createZip([
      { name: 'CommonSystemData.sav', data: new Uint8Array([1, 2, 3, 4]) },
      { name: 'AFCGMode.asd', data: new Uint8Array([9, 8, 7, 6]) },
    ]);
    const sha = await sha256Hex(saveZip);
    const manifestUrl = `${DEFAULT_CDN_BASE_URL}/allcgsaves/manifest.json`;
    const payloadUrl = `${DEFAULT_CDN_BASE_URL}/allcgsaves/files/rance10.zip`;
    const { fetchFn } = createRangeMockFetch({
      [manifestUrl]: JSON.stringify({
        packs: [{ gameId: 'rance10', key: 'rance10.zip', size: saveZip.byteLength, sha256: sha, fileCount: 2 }],
      }),
      [payloadUrl]: saveZip,
    });

    const fakeIdb = createFakeIdb();
    // Seed existing user save + stale SaveData/AFCGMode.asd so backup, overwrite & restore all trigger
    const seedStore = fakeIdb.stores.get('FILE_DATA') || new Map();
    fakeIdb.stores.set('FILE_DATA', seedStore);
    seedStore.set('/save/s4_rance10/SaveData/slot01.asd', {
      timestamp: new Date(),
      mode: 0o100666,
      contents: new Uint8Array([42, 43]),
    });
    seedStore.set('/save/s4_rance10/SaveData/AFCGMode.asd', {
      timestamp: new Date(),
      mode: 0o100666,
      contents: new Uint8Array([0, 0, 0, 0]),
    });

    const manifest = await fetchAllCgManifest(DEFAULT_CDN_BASE_URL, fetchFn);
    assert.equal(manifest.count, 1);

    const res = await installAllCgSave({
      saveKey: 's4_rance10',
      catalogGameId: 'rance10',
      cdnBaseUrl: DEFAULT_CDN_BASE_URL,
      fetchFn,
      idb: fakeIdb,
    });
    assert.equal(res.count, 2);
    assert.equal(res.backedUp, true);
    assert.ok((await readSaveBackupZip('s4_rance10', fakeIdb))?.length);
    assert.ok(seedStore.has('/save/s4_rance10/CommonSystemData.sav'));
    assert.ok(seedStore.has('/save/s4_rance10/SaveData/CommonSystemData.sav'), 'Rance 10 unlock file should mirror into SaveData/');
    assert.deepEqual(
      seedStore.get('/save/s4_rance10/SaveData/AFCGMode.asd').contents,
      new Uint8Array([9, 8, 7, 6]),
      'Rance 10 mirror must overwrite stale pre-existing SaveData/AFCGMode.asd',
    );

    // Restore backup clears All-CG files and recovers original slot01.asd + old AFCGMode.asd
    seedStore.delete('/save/s4_rance10/SaveData/slot01.asd');
    await restoreSaveBackup('s4_rance10', fakeIdb);
    assert.deepEqual(seedStore.get('/save/s4_rance10/SaveData/slot01.asd').contents, new Uint8Array([42, 43]));
    assert.deepEqual(seedStore.get('/save/s4_rance10/SaveData/AFCGMode.asd').contents, new Uint8Array([0, 0, 0, 0]));
    assert.equal(seedStore.has('/save/s4_rance10/CommonSystemData.sav'), false, 'Restore backup must remove injected All-CG files');
  });

  it('leaves existing progress untouched when durable backup fails', async () => {
    const idb = createFakeIdb();
    const old = { timestamp: new Date(), mode: 0o100666, contents: new Uint8Array([1]) };
    const path = '/save/xsystem4/game/slot.sav';
    idb.stores.set('FILE_DATA', new Map([[path, old]]));
    const open = idb.open;
    idb.open = (name, ...args) => {
      if (name !== '/save') throw new DOMException('Backup storage full', 'QuotaExceededError');
      return open(name, ...args);
    };
    const bytes = createZip([{ name: 'slot.sav', data: 'replacement' }]);
    const pack = { gameId: 'game', key: 'save.zip', size: bytes.length, sha256: await sha256Hex(bytes) };
    const fetchFn = async url => url.endsWith('manifest.json')
      ? Response.json({ packs: [pack] }) : new Response(bytes);
    await assert.rejects(installAllCgSave({
      saveKey: 'xsystem4/game', catalogGameId: 'game', cdnBaseUrl: 'https://backup.test', idb, fetchFn,
    }), /Backup storage full/);
    assert.equal(idb.stores.get('FILE_DATA').get(path), old);
  });

  it('passes the launch abort signal to the manifest request', async () => {
    const controller = new AbortController();
    const fetchFn = (_, { signal }) => {
      assert.equal(signal, controller.signal);
      controller.abort();
      throw signal.reason;
    };
    await assert.rejects(resolveOnlineStreamingFiles({ catalogSlug: 'demo' }, {
      fetchFn, signal: controller.signal,
    }), { name: 'AbortError' });
  });

  it('validates Uncensored CG & Mod manifests, tags .rar unsupported, mounts zero-extract STORE mod + uncensored overlay', async () => {
    const uncSha = 'b'.repeat(64);
    const modZip = createZip([
      { name: 'Rance10.ain', data: new Uint8Array([1, 2, 3, 4]) },
      { name: 'Rance10CG.afa', data: new Uint8Array(8192).fill(0x5a) },
    ]);
    const uncBytes = new Uint8Array(4096).fill(0x3c);

    const uncManifestUrl = `${DEFAULT_CDN_BASE_URL}/rance10/files/uncensored/manifest.json`;
    const uncPayloadUrl = `${DEFAULT_CDN_BASE_URL}/rance10/files/uncensored/AliceHubUncensoredCG.afa`;
    const modsUrl = `${DEFAULT_CDN_BASE_URL}/rance10/files/mods/index.json`;
    const modZipUrl = `${DEFAULT_CDN_BASE_URL}/rance10/files/mods/bfyy-0.62-full.zip`;

    const { fetchFn } = createRangeMockFetch({
      [uncManifestUrl]: JSON.stringify({
        gameId: 'rance10',
        version: '1.0',
        key: 'uncensored/AliceHubUncensoredCG.afa',
        fileName: 'AliceHubUncensoredCG.afa',
        size: uncBytes.byteLength,
        sha256: uncSha,
      }),
      [uncPayloadUrl]: uncBytes,
      [modsUrl]: JSON.stringify({
        releases: [
          {
            fileId: 1,
            version: '0.62',
            group: '全系列MOD',
            fileName: 'bfyy-0.62-full.zip',
            key: 'mods/bfyy-0.62-full.zip',
            size: modZip.byteLength,
            sha256: 'c'.repeat(64),
          },
          {
            fileId: 2,
            version: '0.491',
            group: '日不落MOD',
            fileName: '0.491-full.rar',
            key: 'mods/0.491-full.rar',
            size: 1828700000,
            sha256: 'd'.repeat(64),
          },
        ],
      }),
      [modZipUrl]: modZip,
    });

    const unc = await fetchUncensoredManifest('rance10', DEFAULT_CDN_BASE_URL, fetchFn);
    assert.equal(unc.fileName, 'AliceHubUncensoredCG.afa');

    const mods = await fetchModReleases('rance10', { cdnBaseUrl: DEFAULT_CDN_BASE_URL, fetchFn });
    assert.equal(mods.length, 2);
    assert.equal(mods[0].webSupported, true);
    assert.equal(mods[1].webSupported, false);
    assert.equal(mods[1].unsupportedReason, 'rar');

    const modDescriptor = await installOnlineZipModOverlay({
      gameRecordId: 'online:rance10',
      release: mods[0],
      chunkStore: createPersistentChunkStore({ useOpfs: false }),
      fetchFn,
    });
    assert.equal(modDescriptor.mode, 'remote-store');
    assert.equal(modDescriptor.entryCount, 2);

    // Apply both Mod + Uncensored overlays case-insensitively over base fileMap
    const baseFiles = new Map([
      ['rance10.ain', new Uint8Array([9, 9, 9])],
      ['AliceStart.ini', new Uint8Array([65])],
    ]);
    const merged = await applyVirtualOverlays(
      {
        id: 'online:rance10',
        onlineOverlays: {
          mod: modDescriptor,
          uncensored: { enabled: true, ...unc },
        },
      },
      baseFiles,
      { chunkStore: createPersistentChunkStore({ useOpfs: false }), fetchFn },
    );

    // Case-insensitive replacement removed lowercase `rance10.ain` and replaced with `Rance10.ain`
    assert.equal(merged.has('rance10.ain'), false);
    assert.equal(merged.has('Rance10.ain'), true);
    assert.equal(merged.has('Rance10CG.afa'), true);
    assert.equal(merged.has('AliceHubUncensoredCG.afa'), true);
    assert.deepEqual(new Uint8Array(await merged.get('AliceHubUncensoredCG.afa').slice(0, 4).arrayBuffer()), new Uint8Array([0x3c, 0x3c, 0x3c, 0x3c]));
  });

  it('resolves streaming online games by preloading core/audio files, skipping Manual.zip, and Range-mounting large archives into LAZYFS', async () => {
    const iniBytes = new TextEncoder().encode('CodeName = "Rance10.ain"\nGameName = "Rance 10"\n');
    const ainBytes = new Uint8Array([0x41, 0x49, 0x4e, 0x49]);
    const bgmBytes = new Uint8Array([0x4f, 0x67, 0x67, 0x53]);
    const bigAfaSize = 20 * 1024 * 1024; // 20 MiB virtual archive (never fetched in full!)
    const manifestUrl = `${DEFAULT_CDN_BASE_URL}/rance10/manifest.json`;

    const { fetchFn, requests } = createRangeMockFetch({
      [manifestUrl]: JSON.stringify({
        gameName: 'Rance10',
        baseName: 'Rance10',
        files: [
          { path: 'AliceStart.ini', key: 'AliceStart.ini', size: iniBytes.byteLength, sha256: await sha256Hex(iniBytes) },
          { path: 'Rance10.ain', key: 'Rance10.ain', size: ainBytes.byteLength, sha256: await sha256Hex(ainBytes) },
          { path: 'BGM/title.ogg', key: 'BGM/title.ogg', size: bgmBytes.byteLength, sha256: await sha256Hex(bgmBytes) },
          { path: 'Manual.zip', key: 'Manual.zip', size: 6500000, extract: true },
          { path: 'Rance10CG.afa', key: 'Rance10CG.afa', size: bigAfaSize, sha256: 'e'.repeat(64) },
        ],
      }),
      [`${DEFAULT_CDN_BASE_URL}/rance10/files/AliceStart.ini`]: iniBytes,
      [`${DEFAULT_CDN_BASE_URL}/rance10/files/Rance10.ain`]: ainBytes,
      [`${DEFAULT_CDN_BASE_URL}/rance10/files/BGM/title.ogg`]: bgmBytes,
    });

    const entry = catalog.games.find((g) => g.id === 'rance10');
    const gameRec = createStreamingLibraryRecord(entry, 'zh');
    assert.equal(gameRec.sourceType, 'online-stream');

    const { fileMap, detected } = await resolveOnlineStreamingFiles(gameRec, {
      cdnBaseUrl: DEFAULT_CDN_BASE_URL,
      chunkStore: createPersistentChunkStore({ useOpfs: false }),
      fetchFn,
    });

    assert.equal(fileMap.has('Manual.zip'), false, 'Manual.zip must be skipped during streaming');
    assert.equal(fileMap.has('AliceStart.ini'), true);
    assert.equal(fileMap.has('Rance10.ain'), true);
    assert.equal(fileMap.has('BGM/title.ogg'), true);
    assert.equal(fileMap.get('BGM/title.ogg').isRemoteRangeFile, undefined, 'Loose audio must be preloaded, not Range-streamed');
    assert.equal(fileMap.get('Rance10CG.afa').isRemoteRangeFile, true);
    assert.equal(fileMap.get('Rance10CG.afa').size, bigAfaSize);
    assert.equal(detected?.engine, 'xsystem4');
    assert.equal(detected?.codeFile, 'Rance10.ain');
    assert.equal(detected?.activeIni, 'AliceStart.ini');
    assert.notEqual(detected?.saveKey, 'xsystem4/game', 'Streaming games must derive distinct per-game saveKey');
    // Confirm 20 MiB Rance10CG.afa was NOT downloaded during launch prep!
    assert.equal(requests.some((r) => r.url.includes('Rance10CG.afa')), false);

    // Verify large loose audio (> 1 MiB) streams via RemoteRangeFile instead of eager RAM preload,
    // and resolveLaunchTargetAfterOverlays refreshes activeIni / codeFile after a mod swap.
    const bigMp3Size = 3 * 1024 * 1024;
    const modIni = new TextEncoder().encode('CodeName = "Rance10Mod.ain"\n');
    const overlaid = new Map(fileMap);
    overlaid.set('AliceStart.CHS', modIni);
    overlaid.set('CHS.TBL', new Uint8Array([1, 2, 3, 4]));
    overlaid.set('Rance10Mod.ain', new Uint8Array([0x41, 0x49, 0x4e, 0x32]));
    const refreshed = await resolveLaunchTargetAfterOverlays(
      { ...gameRec, activeIni: detected.activeIni, codeFile: detected.codeFile },
      overlaid,
    );
    assert.equal(refreshed.activeIni, 'AliceStart.CHS');
    assert.equal(refreshed.codeFile, 'Rance10Mod.ain');

    const fontBytes = new Uint8Array(4 * 1024 * 1024 + 1024).fill(0x54);
    const { fetchFn: audioFetch } = createRangeMockFetch({
      [`${DEFAULT_CDN_BASE_URL}/kichikuou/manifest.json`]: JSON.stringify({
        gameName: 'Kichikuou',
        files: [
          { path: 'kichiku_SA.ALD', key: 'kichiku_SA.ALD', size: 1024 },
          { path: 'simhei.ttf', key: 'simhei.ttf', size: fontBytes.byteLength },
          { path: 'bgm/kichiku_01.mp3', key: 'bgm/kichiku_01.mp3', size: bigMp3Size },
        ],
      }),
      [`${DEFAULT_CDN_BASE_URL}/kichikuou/files/kichiku_SA.ALD`]: new Uint8Array(1024),
      [`${DEFAULT_CDN_BASE_URL}/kichikuou/files/simhei.ttf`]: fontBytes,
    });
    const kichiEntry = catalog.games.find((g) => g.id === 'kichikuou');
    const kichiRec = createStreamingLibraryRecord(kichiEntry, 'zh');
    const kichiRes = await resolveOnlineStreamingFiles(kichiRec, {
      cdnBaseUrl: DEFAULT_CDN_BASE_URL,
      chunkStore: createPersistentChunkStore({ useOpfs: false }),
      fetchFn: audioFetch,
    });
    assert.equal(kichiRes.fileMap.get('bgm/kichiku_01.mp3').isRemoteRangeFile, true, 'Large loose MP3 BGM must stream on demand');
    assert.equal(kichiRes.fileMap.get('simhei.ttf').isRemoteRangeFile, undefined, 'Bundled TTF game fonts (<=32 MiB) must preload in a single GET');

    // Verify `fileMap` mounts directly into existing `LAZYFS` with zero changes!
    const root = { contents: {} };
    const memFiles = new Map();
    const getParent = (p) => {
      const segs = p.split('/').filter(Boolean);
      const name = segs.pop();
      let cur = root;
      for (const s of segs) {
        if (!cur.contents[s]) cur.contents[s] = { contents: {} };
        cur = cur.contents[s];
      }
      return { parent: cur, name };
    };
    const mockFs = {
      mkdir(p) {
        const { parent, name } = getParent(p);
        if (name && !parent.contents[name]) parent.contents[name] = { contents: {} };
      },
      analyzePath: (p) => ({ exists: memFiles.has(p) }),
      writeFile(p, b) {
        memFiles.set(p, b);
        const { parent, name } = getParent(p);
        parent.contents[name] = { name, bytes: b };
      },
      createDataFile(d, n, b) {
        const full = `${d}/${n}`;
        memFiles.set(full, b);
        const { parent } = getParent(full);
        parent.contents[n] = { name: n, bytes: b };
      },
      createNode(parent, name, mode) {
        const node = { parent, name, mode, node_ops: {}, stream_ops: {} };
        if (parent?.contents) parent.contents[name] = node;
        return node;
      },
      lookupPath(p) {
        const segs = p.split('/').filter(Boolean);
        let cur = root;
        for (const s of segs) cur = cur.contents[s];
        return { node: cur };
      },
    };
    const lazyFs = createLazyFs(mockFs);
    const stats = await lazyFs.mountGameFiles(fileMap, '/game');
    assert.equal(stats.memfsCount, 3);
    assert.equal(stats.lazyCount, 1);
    lazyFs.dispose();
  });

  it('wires Online Resources UI, Service Worker precache, and 100% zh/en/ja i18n parity', async () => {
    const html = fs.readFileSync(new URL('../index.html', import.meta.url), 'utf8');
    const sw = fs.readFileSync(new URL('../sw.js', import.meta.url), 'utf8');
    const { MESSAGES } = await import('../js/i18n.js');

    for (const id of [
      'id="btn-official-support"',
      'id="btn-panel-official"',
      'id="official-modal"',
      'id="official-game-section"',
      'https://www.alicesoft.com/',
      'https://www.dlsite.com/pro/circle/profile/=/maker_id/VG01540.html',
      'id="btn-online-center"',
      'id="nav-online-dot"',
      'id="player-stream-indicator"',
      'id="gs-official-group"',
      'id="gs-online-group"',
      'id="online-modal"',
      'id="online-pane-catalog"',
      'id="online-pane-settings"',
      'id="online-terms-box"',
      'id="btn-online-cancel"',
      'id="btn-online-accept"',
      'id="online-preload-mode"',
      'id="online-preload-threads"',
      'id="player-preload-pill"',
      'id="btn-orientation"',
      'id="toggle-auto-landscape"',
    ]) {
      assert.equal(html.includes(id), true, `Missing required online UI element: ${id}`);
    }

    for (const asset of [
      './assets/catalog.json',
      './js/remote_fs.js',
      './js/preload_pool.js',
      './js/preload_worker.js',
      './js/online.js',
    ]) {
      assert.equal(sw.includes(asset), true, `sw.js must precache ${asset}`);
    }

    // Verify every data-i18n* key referenced in web/index.html exists in zh, en, and ja
    const attrRe = /data-i18n(?:-[a-z]+)?="([^"]+)"/g;
    let m;
    const keys = new Set();
    while ((m = attrRe.exec(html)) !== null) {
      keys.add(m[1]);
    }
    assert.ok(keys.size > 80);
    for (const key of keys) {
      for (const lang of ['zh', 'en', 'ja']) {
        assert.ok(
          Object.prototype.hasOwnProperty.call(MESSAGES[lang], key),
          `Missing i18n key "${key}" in locale "${lang}"`,
        );
      }
    }

    // Verify all 3 locales share identical key sets
    const zhKeys = Object.keys(MESSAGES.zh).sort();
    assert.deepEqual(Object.keys(MESSAGES.en).sort(), zhKeys, 'en locale keys must match zh');
    assert.deepEqual(Object.keys(MESSAGES.ja).sort(), zhKeys, 'ja locale keys must match zh');

    // Verify app.js matches catalog.json schema fields & persistent chunk store stats keys
    const appSrc = fs.readFileSync(new URL('../js/app.js', import.meta.url), 'utf8');
    assert.equal(appSrc.includes('entry.hasChinese'), true);
    assert.equal(appSrc.includes('catEntry.isCnPatch'), true);
    assert.equal(appSrc.includes('entry.cn'), false);
    assert.equal(appSrc.includes('modsType'), false);
    assert.equal(appSrc.includes('stats.totalBytes'), true);
    assert.equal(appSrc.includes('stats.entries'), true);

    // Verify catalog.json only emits `ain` for xsystem4 entries (not xsystem35/system3) and deduplicates fallback stores
    for (const g of catalog.games) {
      if (g.engine !== 'xsystem4') {
        assert.equal('ain' in g, false, `Non-xsystem4 catalog game "${g.id}" must not carry an ain field`);
      }
    }
    const escalayer = catalog.games.find((g) => g.id === 'escalayer');
    assert.ok(escalayer && !('ain' in escalayer));
    assert.ok(Array.isArray(catalog.fallbackStores) && catalog.fallbackStores.length >= 2);

    // Verify incremental pure-JS FIPS 180-4 SHA-256 hasher against NIST vectors & crypto.subtle
    const hEmpty = createSha256Hasher();
    assert.equal(hEmpty.digestHex(), 'e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855');
    const hAbc = createSha256Hasher();
    hAbc.update(new TextEncoder().encode('ab'));
    hAbc.update(new TextEncoder().encode('c'));
    assert.equal(hAbc.digestHex(), 'ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad');
    const multiBlock = new Uint8Array(131077).map((_, i) => (i * 31 + 13) & 0xff);
    const hStream = createSha256Hasher();
    hStream.update(multiBlock.subarray(0, 61));
    hStream.update(multiBlock.subarray(61, 65537));
    hStream.update(multiBlock.subarray(65537));
    assert.equal(hStream.digestHex(), await sha256Hex(multiBlock));
  });

  it('prevents chunk-cache collisions between hashless files with identical name and size from different URLs', async () => {
    const aBytes = new Uint8Array(64 * 1024).fill(0x11);
    const bBytes = new Uint8Array(64 * 1024).fill(0x22);
    const urlA = `${DEFAULT_CDN_BASE_URL}/gameA/files/Data.afa`;
    const urlB = `${DEFAULT_CDN_BASE_URL}/gameB/files/Data.afa`;
    const { fetchFn } = createRangeMockFetch({ [urlA]: aBytes, [urlB]: bBytes });
    const sharedStore = createPersistentChunkStore({ useOpfs: false, maxBytes: 4 * 1024 * 1024 });

    const rfA = createRemoteRangeFile({ url: urlA, size: aBytes.byteLength, name: 'Data.afa', chunkStore: sharedStore, fetchFn });
    const rfB = createRemoteRangeFile({ url: urlB, size: bBytes.byteLength, name: 'Data.afa', chunkStore: sharedStore, fetchFn });

    const sliceA = new Uint8Array(await rfA.slice(0, 16).arrayBuffer());
    const sliceB = new Uint8Array(await rfB.slice(0, 16).arrayBuffer());
    assert.deepEqual(sliceA, new Uint8Array(16).fill(0x11));
    assert.deepEqual(sliceB, new Uint8Array(16).fill(0x22));
  });

  it('stores offline download directory under opfsDirName (resolvable via resolveGameFiles) and stages compressed mod updates safely', async () => {
    function makeDir() {
      const dirs = new Map();
      const files = new Map();
      return {
        kind: 'directory',
        async getDirectoryHandle(name, opts = {}) {
          if (!dirs.has(name)) {
            if (!opts.create) throw new DOMException('NotFound', 'NotFoundError');
            dirs.set(name, makeDir());
          }
          return dirs.get(name);
        },
        async getFileHandle(name, opts = {}) {
          if (!files.has(name)) {
            if (!opts.create) throw new DOMException('NotFound', 'NotFoundError');
            files.set(name, new Uint8Array(0));
          }
          return {
            kind: 'file',
            async getFile() {
              const bytes = files.get(name) || new Uint8Array(0);
              return new Blob([bytes]);
            },
            async createWritable() {
              const chunks = [];
              return {
                async write(chunk) {
                  if (chunk instanceof Blob) chunks.push(new Uint8Array(await chunk.arrayBuffer()));
                  else if (chunk instanceof Uint8Array) chunks.push(chunk);
                  else if (ArrayBuffer.isView(chunk)) chunks.push(new Uint8Array(chunk.buffer, chunk.byteOffset, chunk.byteLength));
                  else chunks.push(new Uint8Array(chunk));
                },
                async close() {
                  const total = chunks.reduce((a, c) => a + c.byteLength, 0);
                  const out = new Uint8Array(total);
                  let off = 0;
                  for (const c of chunks) { out.set(c, off); off += c.byteLength; }
                  files.set(name, out);
                },
              };
            },
          };
        },
        async removeEntry(name) {
          dirs.delete(name);
          files.delete(name);
        },
        async *entries() {
          for (const [k, d] of dirs.entries()) yield [k, d];
          for (const [k] of files.entries()) {
            const fh = await this.getFileHandle(k);
            yield [k, fh];
          }
        },
      };
    }

    const opfsRoot = makeDir();
    const prevNav = Object.getOwnPropertyDescriptor(globalThis, 'navigator');
    const prevFsfh = Object.getOwnPropertyDescriptor(globalThis, 'FileSystemFileHandle');
    Object.defineProperty(globalThis, 'FileSystemFileHandle', {
      configurable: true,
      value: { prototype: { createWritable() {} } },
    });
    Object.defineProperty(globalThis, 'navigator', {
      configurable: true,
      value: {
        storage: {
          getDirectory: async () => opfsRoot,
          persist: async () => true,
          estimate: async () => ({ quota: 10e9, usage: 0 }),
        },
      },
    });

    try {
      const iniBytes = new TextEncoder().encode('CodeName = "Rance10.ain"\nGameName = "Rance 10"\n');
      const ainBytes = new Uint8Array([0x41, 0x49, 0x4e, 0x49]);
      const { fetchFn } = createRangeMockFetch({
        [`${DEFAULT_CDN_BASE_URL}/rance10/manifest.json`]: JSON.stringify({
          gameName: 'Rance10',
          files: [
            { path: 'AliceStart.ini', key: 'AliceStart.ini', size: iniBytes.byteLength },
            { path: 'Rance10.ain', key: 'Rance10.ain', size: ainBytes.byteLength },
          ],
        }),
        [`${DEFAULT_CDN_BASE_URL}/rance10/files/AliceStart.ini`]: iniBytes,
        [`${DEFAULT_CDN_BASE_URL}/rance10/files/Rance10.ain`]: ainBytes,
      });

      const entry = catalog.games.find((g) => g.id === 'rance10');
      const offlineRec = await downloadOnlineGameOffline(entry, {
        cdnBaseUrl: DEFAULT_CDN_BASE_URL,
        fetchFn,
      });
      assert.equal(offlineRec.sourceType, 'opfs');
      assert.equal(offlineRec.opfsDirName, 'online_rance10');
      assert.equal('opfsDir' in offlineRec, false);
      const resolvedFiles = await resolveGameFiles(offlineRec);
      assert.equal(resolvedFiles.has('AliceStart.ini'), true);
      assert.equal(resolvedFiles.has('Rance10.ain'), true);

      // Same URL and size, different digest. Both OPFS paths must refresh once.
      const game = { id: 'cache-test', engine: 'xsystem4' };
      for (const [value, expected] of [['old', 2], ['new', 2], ['new', 0]]) {
        const data = new TextEncoder().encode(value);
        const item = { path: 'Test.ain', key: 'Test.ain', size: data.length, sha256: await sha256Hex(data) };
        const mock = createRangeMockFetch({
          [`${DEFAULT_CDN_BASE_URL}/cache-test/manifest.json`]: JSON.stringify({ files: [item] }),
          [`${DEFAULT_CDN_BASE_URL}/cache-test/files/Test.ain`]: data,
        });
        const streamed = await resolveOnlineStreamingFiles(createStreamingLibraryRecord(game), mock);
        const downloaded = await resolveGameFiles(await downloadOnlineGameOffline(game, mock));
        assert.equal(await streamed.fileMap.get(item.path).text(), value);
        assert.equal(await downloaded.get(item.path).text(), value);
        assert.equal(mock.requests.filter(r => r.url.endsWith(item.key)).length, expected);
      }

      const zlib = await import('node:zlib');
      function buildDeflateZip(items) {
        const localParts = [];
        const cdParts = [];
        let offset = 0;
        for (const item of items) {
          const nameBytes = new TextEncoder().encode(item.name);
          const raw = item.data;
          const comp = zlib.deflateRawSync(raw);
          const lfh = new Uint8Array(30 + nameBytes.length);
          const lv = new DataView(lfh.buffer);
          lv.setUint32(0, 0x04034b50, true);
          lv.setUint16(4, 20, true);
          lv.setUint16(8, 8, true);
          lv.setUint32(18, comp.length, true);
          lv.setUint32(22, raw.length, true);
          lv.setUint16(26, nameBytes.length, true);
          lfh.set(nameBytes, 30);
          localParts.push(lfh, comp);

          const cdh = new Uint8Array(46 + nameBytes.length);
          const cv = new DataView(cdh.buffer);
          cv.setUint32(0, 0x02014b50, true);
          cv.setUint16(4, 20, true);
          cv.setUint16(6, 20, true);
          cv.setUint16(10, 8, true);
          cv.setUint32(20, comp.length, true);
          cv.setUint32(24, raw.length, true);
          cv.setUint16(28, nameBytes.length, true);
          cv.setUint32(42, offset, true);
          cdh.set(nameBytes, 46);
          cdParts.push(cdh);
          offset += lfh.length + comp.length;
        }
        const cdSize = cdParts.reduce((a, c) => a + c.length, 0);
        const eocd = new Uint8Array(22);
        const ev = new DataView(eocd.buffer);
        ev.setUint32(0, 0x06054b50, true);
        ev.setUint16(8, items.length, true);
        ev.setUint16(10, items.length, true);
        ev.setUint32(12, cdSize, true);
        ev.setUint32(16, offset, true);
        const all = [...localParts, ...cdParts, eocd];
        const out = new Uint8Array(all.reduce((a, c) => a + c.length, 0));
        let p = 0;
        for (const c of all) { out.set(c, p); p += c.length; }
        return out;
      }

      const v1Zip = buildDeflateZip([{ name: 'Rance10.ain', data: new Uint8Array([1, 1, 1, 1]) }]);
      const v2Zip = buildDeflateZip([
        { name: 'Rance10.ain', data: new Uint8Array([2, 2, 2, 2]) },
        { name: 'Extra.ex', data: new Uint8Array([3, 3, 3, 3]) },
      ]);
      const v1Url = `${DEFAULT_CDN_BASE_URL}/rance10/files/mods/v1.zip`;
      const v2Url = `${DEFAULT_CDN_BASE_URL}/rance10/files/mods/v2.zip`;
      const { fetchFn: modFetch } = createRangeMockFetch({ [v1Url]: v1Zip, [v2Url]: v2Zip });

      const mod1 = await installOnlineZipModOverlay({
        gameRecordId: 'online:rance10',
        release: { webSupported: true, url: v1Url, size: v1Zip.byteLength, fileName: 'v1.zip', version: 'v1', group: 'Test', sha256: '' },
        chunkStore: createPersistentChunkStore({ useOpfs: false }),
        fetchFn: modFetch,
      });
      assert.equal(mod1.mode, 'opfs');
      assert.ok(mod1.opfsSubDir.startsWith('mod_'));

      // Abort a v2 update midway: v1 overlay MUST remain completely intact!
      const ac = new AbortController();
      await assert.rejects(
        () =>
          installOnlineZipModOverlay({
            gameRecordId: 'online:rance10',
            release: { webSupported: true, url: v2Url, size: v2Zip.byteLength, fileName: 'v2.zip', version: 'v2', group: 'Test', sha256: '' },
            chunkStore: createPersistentChunkStore({ useOpfs: false }),
            fetchFn: modFetch,
            signal: ac.signal,
            onProgress: (p) => { if (p.phase === 'extract') ac.abort(); },
          }),
        { name: 'AbortError' },
      );

      const mountedAfterFailedUpdate = await applyVirtualOverlays(
        { id: 'online:rance10', onlineOverlays: { mod: mod1 } },
        new Map([['Rance10.ain', new Uint8Array([0])]]),
        { chunkStore: createPersistentChunkStore({ useOpfs: false }), fetchFn: modFetch },
      );
      assert.deepEqual(
        new Uint8Array(await mountedAfterFailedUpdate.get('Rance10.ain').arrayBuffer()),
        new Uint8Array([1, 1, 1, 1]),
      );

      // Install v2 cleanly, then prune old mod dirs keeping only mod2.opfsSubDir
      const mod2 = await installOnlineZipModOverlay({
        gameRecordId: 'online:rance10',
        release: { webSupported: true, url: v2Url, size: v2Zip.byteLength, fileName: 'v2.zip', version: 'v2', group: 'Test', sha256: '' },
        chunkStore: createPersistentChunkStore({ useOpfs: false }),
        fetchFn: modFetch,
      });
      assert.notEqual(mod2.opfsSubDir, mod1.opfsSubDir);
      await removeOnlineModOverlayFiles('online:rance10', { keepSubDir: mod2.opfsSubDir });

      const mountedV2 = await applyVirtualOverlays(
        { id: 'online:rance10', onlineOverlays: { mod: mod2 } },
        new Map([['Rance10.ain', new Uint8Array([0])]]),
        { chunkStore: createPersistentChunkStore({ useOpfs: false }), fetchFn: modFetch },
      );
      assert.deepEqual(
        new Uint8Array(await mountedV2.get('Rance10.ain').arrayBuffer()),
        new Uint8Array([2, 2, 2, 2]),
      );
    } finally {
      if (prevNav) Object.defineProperty(globalThis, 'navigator', prevNav);
      else delete globalThis.navigator;
      if (prevFsfh) Object.defineProperty(globalThis, 'FileSystemFileHandle', prevFsfh);
      else delete globalThis.FileSystemFileHandle;
    }
  });

  it('matches Android 7-article online_disclaimer_msg verbatim in zh/en/ja and requires re-consent for v1 settings', () => {
    assert.equal(ONLINE_TERMS_VERSION, 2);
    const androidStrings = {
      zh: path.resolve(__dirname, '../../project/app/src/main/res/values-zh/strings.xml'),
      en: path.resolve(__dirname, '../../project/app/src/main/res/values/strings.xml'),
      ja: path.resolve(__dirname, '../../project/app/src/main/res/values-ja/strings.xml'),
    };
    for (const [lang, xmlPath] of Object.entries(androidStrings)) {
      if (!fs.existsSync(xmlPath)) continue;
      const xml = fs.readFileSync(xmlPath, 'utf8');
      const m = /<string name="online_disclaimer_msg">([\s\S]*?)<\/string>/.exec(xml);
      assert.ok(m, `Android strings.xml (${lang}) must contain online_disclaimer_msg`);
      const decoded = m[1]
        .replace(/\\n/g, '\n')
        .replace(/\\'/g, "'")
        .replace(/\\"/g, '"')
        .replace(/&amp;/g, '&')
        .replace(/&lt;/g, '<')
        .replace(/&gt;/g, '>');
      assert.equal(ONLINE_TERMS[lang], decoded, `Web ONLINE_TERMS.${lang} must match Android verbatim`);
    }

    // Stored v1 consent must be invalidated after bumping ONLINE_TERMS_VERSION to 2
    const legacyStore = new Map([
      ['alicehub.web.online.v1', JSON.stringify({ enabled: true, termsAccepted: true, termsVersion: 1 })],
    ]);
    const mockStorage = {
      getItem: (k) => legacyStore.get(k) ?? null,
      setItem: (k, v) => legacyStore.set(k, v),
    };
    const loadedLegacy = loadOnlineSettings(mockStorage);
    assert.equal(loadedLegacy.termsAccepted, false);
    assert.equal(isOnlineConsentGranted(loadedLegacy), false);
    assert.equal(loadedLegacy.streamPreloadMode, DEFAULT_STREAM_PRELOAD_MODE);

    // Persisting streamPreloadMode + normalizing invalid values + prefetch window mapping
    const savedAgg = saveOnlineSettings({ enabled: true, termsAccepted: true, streamPreloadMode: 'aggressive' }, mockStorage);
    assert.equal(savedAgg.termsVersion, 2);
    assert.equal(savedAgg.streamPreloadMode, 'aggressive');
    assert.equal(loadOnlineSettings(mockStorage).streamPreloadMode, 'aggressive');
    assert.equal(normalizeStreamPreloadMode('OFF'), 'off');
    assert.equal(normalizeStreamPreloadMode('invalid'), 'balanced');
    assert.equal(getRemotePrefetchWindowForMode('off'), 0);
    assert.equal(getRemotePrefetchWindowForMode('balanced'), 4);
    assert.equal(getRemotePrefetchWindowForMode('aggressive'), 6);
  });

  it('supports silent background prefetchRange, accurate concurrent accounting, and abort-safe foreground retry in remote_fs.js', async () => {
    const chunkSize = 16 * 1024;
    const payload = new Uint8Array(chunkSize * 4);
    for (let i = 0; i < payload.length; i++) payload[i] = (i * 29 + 3) & 0xff;
    const url = `${DEFAULT_CDN_BASE_URL}/test/files/Archive.afa`;

    const store = createPersistentChunkStore({ useOpfs: false, maxBytes: 4 * 1024 * 1024 });
    let activityEvents = 0;
    const { fetchFn, requests } = createRangeMockFetch({ [url]: payload });
    const rf = createRemoteRangeFile({
      url,
      size: payload.byteLength,
      name: 'Archive.afa',
      chunkSize,
      chunkStore: store,
      fetchFn,
      onNetworkActivity: () => { activityEvents += 1; },
    });

    // Silent background prefetchRange warms 3 chunks with concurrency=2 and 0 foreground activity events
    const firstRes = await rf.prefetchRange(0, chunkSize * 3, { concurrency: 2 });
    assert.equal(activityEvents, 0, 'Background prefetch must not trigger foreground network indicator');
    assert.equal(firstRes.chunksWarmed, 3);
    assert.equal(firstRes.chunksFromCache, 0);
    assert.equal(firstRes.bytesFetched, chunkSize * 3);
    assert.equal(rf.getPrefetchedBytes(), chunkSize * 3);
    assert.equal(rf.isForegroundBusy(), false);
    assert.equal(requests.length, 3);

    // Second prefetchRange on same range hits cache with 0 network requests
    const secondRes = await rf.prefetchRange(0, chunkSize * 3, { concurrency: 2 });
    assert.equal(secondRes.chunksWarmed, 0);
    assert.equal(secondRes.chunksFromCache, 3);
    assert.equal(secondRes.bytesFetched, 0);
    assert.equal(requests.length, 3);

    // Sub-range file prefetchRange delegates cleanly to backing remote file
    const sub = createRemoteSubRangeFile(rf, chunkSize * 2, chunkSize * 2, 'sub.bin');
    const subRes = await sub.prefetchRange(0, chunkSize * 2, { concurrency: 2 });
    assert.equal(subRes.chunksFromCache, 1); // chunk 2 was cached
    assert.equal(subRes.chunksWarmed, 1); // chunk 3 newly warmed
    assert.equal(requests.length, 4);

    // Foreground read coalescing onto a background prefetch that gets aborted MUST retry cleanly!
    const retryStore = createPersistentChunkStore({ useOpfs: false, maxBytes: 4 * 1024 * 1024 });
    let fetchAttempt = 0;
    const abortableFetch = async (_u, init = {}) => {
      fetchAttempt += 1;
      const attemptNo = fetchAttempt;
      if (attemptNo === 1) {
        return new Promise((_resolve, reject) => {
          init.signal?.addEventListener('abort', () => reject(new DOMException('Aborted', 'AbortError')), { once: true });
        });
      }
      return new Response(payload.slice(0, chunkSize), {
        status: 206,
        headers: { 'Content-Range': `bytes 0-${chunkSize - 1}/${payload.byteLength}` },
      });
    };
    const rfRetry = createRemoteRangeFile({
      url,
      size: payload.byteLength,
      name: 'Retry.afa',
      chunkSize,
      chunkStore: retryStore,
      fetchFn: abortableFetch,
    });
    const bgAbort = new AbortController();
    const bgPromise = rfRetry.prefetchRange(0, chunkSize, { signal: bgAbort.signal }).catch((e) => e);
    await new Promise((r) => setTimeout(r, 10));
    // Two concurrent foreground reads coalesce onto the in-flight background fetch, then bg aborts
    const fg1 = rfRetry.slice(0, 64).arrayBuffer();
    const fg2 = rfRetry.slice(64, 128).arrayBuffer();
    bgAbort.abort();
    const [errOrBg, ab1, ab2] = await Promise.all([bgPromise, fg1, fg2]);
    assert.equal(errOrBg?.name, 'AbortError');
    assert.deepEqual(new Uint8Array(ab1), payload.subarray(0, 64));
    assert.deepEqual(new Uint8Array(ab2), payload.subarray(64, 128));
    assert.equal(fetchAttempt, 2, 'Concurrent foreground readers must coalesce onto a single foreground retry');
  });

  it('parses .afa INFO TOC length, warms archive headers in parallel, and runs prioritized background preloader with pause/budget/stop', async () => {
    const chunkSize = 16 * 1024;
    // Build a valid .afa v2 header whose INFO TOC ends at 28 + (40 KiB) = 40988 bytes (> 2 chunks)
    function makeAfaBytes(totalSize, infoSize) {
      const buf = new Uint8Array(totalSize);
      const enc = new TextEncoder();
      buf.set(enc.encode('AFAH'), 0);
      const dv = new DataView(buf.buffer);
      dv.setUint32(4, 0x1c, true);
      buf.set(enc.encode('AlicArch'), 8);
      buf.set(enc.encode('INFO'), 28);
      dv.setUint32(32, infoSize, true);
      return buf;
    }

    const validAfa = makeAfaBytes(chunkSize * 8, 40 * 1024);
    assert.equal(parseAfaTocEndOffset(validAfa.subarray(0, 44)), 28 + 40 * 1024);
    assert.equal(parseAfaTocEndOffset(new Uint8Array(44)), 0);
    assert.equal(parseAfaTocEndOffset(new Uint8Array(10)), 0);

    const scriptAfa = makeAfaBytes(chunkSize * 5, 1024); // priority 0 (small / script)
    const bgmAfa = makeAfaBytes(chunkSize * 6, 1024); // priority 1 (audio)
    const cgAfa = validAfa; // priority 2 (CG, multi-chunk TOC)
    const movieBytes = new Uint8Array(chunkSize * 5).fill(0xaa); // priority 3 (movie)

    const urls = {
      script: `${DEFAULT_CDN_BASE_URL}/g/files/Script.afa`,
      bgm: `${DEFAULT_CDN_BASE_URL}/g/files/GameBGM.afa`,
      cg: `${DEFAULT_CDN_BASE_URL}/g/files/GameCG.afa`,
      movie: `${DEFAULT_CDN_BASE_URL}/g/files/Intro.mpg`,
    };
    const { fetchFn, requests } = createRangeMockFetch({
      [urls.script]: scriptAfa,
      [urls.bgm]: bgmAfa,
      [urls.cg]: cgAfa,
      [urls.movie]: movieBytes,
    });
    const store = createPersistentChunkStore({ useOpfs: false, maxBytes: 16 * 1024 * 1024 });
    const mkRf = (url, bytes, name) =>
      createRemoteRangeFile({ url, size: bytes.byteLength, name, chunkSize, chunkStore: store, fetchFn });

    const fileMap = new Map([
      ['Script.afa', mkRf(urls.script, scriptAfa, 'Script.afa')],
      ['GameBGM.afa', mkRf(urls.bgm, bgmAfa, 'GameBGM.afa')],
      ['GameCG.afa', mkRf(urls.cg, cgAfa, 'GameCG.afa')],
      ['Intro.mpg', mkRf(urls.movie, movieBytes, 'Intro.mpg')],
    ]);

    // Mode 'off' does zero network requests
    const offRes = await preloadStreamingArchiveHeaders(fileMap, { mode: 'off' });
    assert.equal(offRes.filesWarmed, 0);
    assert.equal(requests.length, 0);

    // Mode 'balanced' warms Script.afa (chunk 0), GameBGM.afa (chunk 0), GameCG.afa (chunks 0..2 for 40 KiB TOC), skips Intro.mpg!
    const headerRes = await preloadStreamingArchiveHeaders(fileMap, { mode: 'balanced', concurrency: 2 });
    assert.equal(headerRes.filesWarmed, 3);
    assert.equal(headerRes.bytesFetched, chunkSize * 5);
    assert.equal(requests.some((r) => r.url.includes('Intro.mpg')), false);
    assert.equal(requests.filter((r) => r.url.includes('GameCG.afa')).length, 3);

    // Repeating header warmup hits cache with 0 additional bytesFetched
    const reqCountBefore = requests.length;
    const headerRes2 = await preloadStreamingArchiveHeaders(fileMap, { mode: 'balanced', concurrency: 2 });
    assert.equal(headerRes2.bytesFetched, 0);
    assert.ok(headerRes2.chunksFromCache >= 3);
    assert.equal(requests.length, reqCountBefore);

    // Idle background preloader in balanced mode: skips movie, respects pause/resume, warms remaining Script -> BGM -> CG chunks
    let paused = true;
    const preloader = createStreamingPreloader(fileMap, {
      mode: 'balanced',
      cacheLimitMb: 64,
      saveData: false,
      isPaused: () => paused,
    });
    const runPromise = preloader.start();
    await new Promise((r) => setTimeout(r, 30));
    assert.equal(requests.length, reqCountBefore, 'Preloader must remain idle while isPaused() returns true');
    paused = false;
    preloader.resume();
    await runPromise;
    assert.equal(preloader.getStats().done, true);
    assert.equal(requests.some((r) => r.url.includes('Intro.mpg')), false, 'Balanced mode must skip movies');

    // Aggressive mode DOES include movies and supports clean mid-flight stop()
    const aggPreloader = createStreamingPreloader(fileMap, {
      mode: 'aggressive',
      cacheLimitMb: 64,
      saveData: false,
    });
    await aggPreloader.start();
    assert.equal(requests.some((r) => r.url.includes('Intro.mpg')), true, 'Aggressive mode includes movie preloading');
  });

  it('launches first-time online catalog streaming synchronously before IndexedDB persist and serializes launchGame save after initial record', async () => {
    const entry = {
      id: 'rance10',
      slug: 'rance10',
      engine: 'xsystem4',
      ain: 'Rance10.ain',
      defaultDir: 'Rance10',
      sizeBytes: 123456,
      titles: { zh: '兰斯10', en: 'Rance X' },
    };

    // 1. First-time streaming: closeModal + launch MUST run synchronously inside click turn,
    //    before saveLibraryGame(record) begins; launchGame persistence waits for initialPersist
    //    so a slow initial save never overwrites the enriched launchGame record.
    const events = [];
    let releaseInitialSave;
    const initialSaveGate = new Promise((r) => { releaseInitialSave = r; });
    let modalHidden = false;
    let launching = false;
    let launchDoneResolve;
    const launchSaveDone = new Promise((r) => { launchDoneResolve = r; });

    const res = launchCatalogEntrySync({
      entry,
      existing: null,
      uiLang: 'zh',
      isModalHidden: () => modalHidden,
      isBusy: () => launching,
      isLaunching: () => launching,
      closeModal: () => {
        modalHidden = true;
        events.push('closeModal');
      },
      launch: (record, { getInitialPersist }) => {
        launching = true;
        events.push(`launch:sync:${record.id}:${record.sourceType}`);
        // Simulate fast resolveOnlineStreamingFiles finishing on microtask 1 before slow initialSave finishes
        Promise.resolve().then(() => {
          const enriched = { ...record, activeIni: 'AliceStart.ini', fileCount: 42, lastPlayedAt: 9999 };
          return Promise.resolve(getInitialPersist?.())
            .catch(() => {})
            .then(() => {
              events.push(`save:launchGame:${enriched.fileCount}`);
              launchDoneResolve();
            });
        });
      },
      saveGame: async (record) => {
        events.push(`save:initial:start:${record.fileCount}`);
        await initialSaveGate;
        events.push(`save:initial:end:${record.fileCount}`);
      },
      refresh: async () => {
        events.push('refresh');
      },
    });

    // Synchronously right after click handler returns: modal closed + startGame already invoked!
    assert.ok(res && res.record);
    assert.equal(res.record.id, 'online:rance10');
    assert.equal(res.record.sourceType, 'online-stream');
    assert.deepEqual(events, ['closeModal', 'launch:sync:online:rance10:online-stream']);

    // Flush microtasks: initial save starts, launchGame save MUST wait for it
    await new Promise((r) => setTimeout(r, 10));
    assert.deepEqual(events, [
      'closeModal',
      'launch:sync:online:rance10:online-stream',
      'save:initial:start:0',
    ]);

    releaseInitialSave();
    await launchSaveDone;
    assert.deepEqual(events, [
      'closeModal',
      'launch:sync:online:rance10:online-stream',
      'save:initial:start:0',
      'save:initial:end:0',
      'refresh',
      'save:launchGame:42',
    ]);

    // 2. Existing library record: skips initial save/refresh and launches synchronously
    const existingEvents = [];
    const existing = { id: 'online:rance10', sourceType: 'online-stream', title: '兰斯10' };
    let existingLaunching = false;
    const res2 = launchCatalogEntrySync({
      entry,
      existing,
      isModalHidden: () => false,
      isBusy: () => false,
      isLaunching: () => existingLaunching,
      closeModal: () => existingEvents.push('closeModal'),
      launch: (rec) => {
        existingLaunching = true;
        existingEvents.push(`launch:${rec === existing}`);
      },
      saveGame: () => existingEvents.push('unexpectedSave'),
      refresh: () => existingEvents.push('unexpectedRefresh'),
    });
    assert.equal(res2.initialPersist, null);
    assert.deepEqual(existingEvents, ['closeModal', 'launch:true']);

    // 3. Consent rejected inside startGame (isLaunching stays false): does NOT persist record
    const deniedEvents = [];
    const res3 = launchCatalogEntrySync({
      entry,
      existing: null,
      isModalHidden: () => false,
      isBusy: () => false,
      isLaunching: () => false,
      closeModal: () => deniedEvents.push('closeModal'),
      launch: () => deniedEvents.push('launch:denied'),
      saveGame: () => deniedEvents.push('unexpectedSave'),
      refresh: () => deniedEvents.push('unexpectedRefresh'),
    });
    assert.equal(res3.initialPersist, null);
    assert.deepEqual(deniedEvents, ['closeModal', 'launch:denied']);

    // Verify app.js playBtn click handler wires launchCatalogEntrySync without pre-launch awaits
    const appSrc = fs.readFileSync(new URL('../js/app.js', import.meta.url), 'utf8');
    assert.equal(appSrc.includes('launchCatalogEntrySync({ entry, existing })'), true);
    assert.equal(appSrc.includes('streamLaunchPending'), false);
  });

  it('resolveLaunchTargetAfterOverlays ignores DKuid AsraTest.ini but promotes launch-config AsraTest.ini', async () => {
    const enc = new TextEncoder();
    const baseGame = {
      engine: 'xsystem4',
      catalogGameId: 'rance10',
      activeIni: 'AliceStart.ini',
      codeFile: 'Rance10.ain',
    };

    const uidMap = new Map([
      ['AliceStart.ini', enc.encode('CodeName = "Rance10.ain"\r\n')],
      ['Rance10.ain', new Uint8Array([1, 2, 3, 4])],
      ['AsraTest.ini', enc.encode('DKuid:123456789012\n')],
    ]);
    const afterUid = await resolveLaunchTargetAfterOverlays(baseGame, uidMap);
    assert.equal(afterUid.activeIni, 'AliceStart.ini');
    assert.equal(afterUid.codeFile, 'Rance10.ain');

    const cfgMap = new Map([
      ['AliceStart.ini', enc.encode('CodeName = "Rance10.ain"\r\n')],
      ['Rance10.ain', new Uint8Array([1, 2, 3, 4])],
      ['Rance10Mod.ain', new Uint8Array([5, 6, 7, 8])],
      ['AsraTest.ini', enc.encode('CodeName = "Rance10Mod.ain"\r\n')],
    ]);
    const afterCfg = await resolveLaunchTargetAfterOverlays(baseGame, cfgMap);
    assert.equal(afterCfg.activeIni, 'AsraTest.ini');
    assert.equal(afterCfg.codeFile, 'Rance10Mod.ain');
  });
});
