import { describe, it } from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import vm from 'node:vm';

import {
  DEFAULT_PRELOAD_THREADS,
  MAX_PRELOAD_THREADS,
  normalizeStreamPreloadThreads,
  getPreloadWorkerCount,
  createPreloadWorkerPool,
} from '../js/preload_pool.js';
import {
  createPersistentChunkStore,
  createRemoteRangeFile,
  createRemoteSubRangeFile,
} from '../js/remote_fs.js';
import { createLazyFs } from '../js/lazyfs.js';
import {
  DEFAULT_CDN_BASE_URL,
  loadOnlineSettings,
  saveOnlineSettings,
  preloadStreamingArchiveHeaders,
  createStreamingPreloader,
} from '../js/online.js';

const WORKER_SCRIPT_SRC = fs.readFileSync(new URL('../js/preload_worker.js', import.meta.url), 'utf8');

/**
 * In-memory OPFS root supporting both main-thread `createWritable()` and worker
 * `createSyncAccessHandle()` with exclusive lock checking to catch any OPFS races!
 */
function createMockOpfsRoot() {
  let syncWrites = 0;
  let lockCollisions = 0;

  function makeDir() {
    const dirs = new Map();
    const files = new Map();
    const activeLocks = new Set();

    return {
      kind: 'directory',
      _files: files,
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
            if (activeLocks.has(name)) {
              lockCollisions += 1;
              throw new DOMException('File locked by SyncAccessHandle', 'NoModificationAllowedError');
            }
            const bytes = files.get(name) || new Uint8Array(0);
            return new Blob([bytes]);
          },
          async createSyncAccessHandle() {
            if (activeLocks.has(name)) {
              lockCollisions += 1;
              throw new DOMException('File already locked', 'NoModificationAllowedError');
            }
            activeLocks.add(name);
            let buf = new Uint8Array(files.get(name) || 0);
            let closed = false;
            return {
              truncate(newSize) {
                if (closed) throw new Error('Handle closed');
                const next = new Uint8Array(newSize);
                next.set(buf.subarray(0, Math.min(buf.byteLength, newSize)));
                buf = next;
              },
              write(view, opts = {}) {
                if (closed) throw new Error('Handle closed');
                const u8 =
                  view instanceof Uint8Array
                    ? view
                    : new Uint8Array(view.buffer || view, view.byteOffset || 0, view.byteLength || view.byteLength);
                const at = Number(opts.at || 0);
                const end = at + u8.byteLength;
                if (end > buf.byteLength) {
                  const next = new Uint8Array(end);
                  next.set(buf);
                  buf = next;
                }
                buf.set(u8, at);
                syncWrites += 1;
                return u8.byteLength;
              },
              flush() {
                if (closed) throw new Error('Handle closed');
                files.set(name, buf.slice());
              },
              close() {
                if (!closed) {
                  closed = true;
                  files.set(name, buf.slice());
                  activeLocks.delete(name);
                }
              },
            };
          },
          async createWritable() {
            if (activeLocks.has(name)) {
              lockCollisions += 1;
              throw new DOMException('File locked', 'NoModificationAllowedError');
            }
            const chunks = [];
            return {
              async write(chunk) {
                if (chunk instanceof Blob) chunks.push(new Uint8Array(await chunk.arrayBuffer()));
                else if (chunk instanceof Uint8Array) chunks.push(chunk);
                else if (ArrayBuffer.isView(chunk)) {
                  chunks.push(new Uint8Array(chunk.buffer, chunk.byteOffset, chunk.byteLength));
                } else {
                  chunks.push(new Uint8Array(chunk));
                }
              },
              async close() {
                const total = chunks.reduce((a, c) => a + c.byteLength, 0);
                const out = new Uint8Array(total);
                let off = 0;
                for (const c of chunks) {
                  out.set(c, off);
                  off += c.byteLength;
                }
                files.set(name, out);
              },
              async abort() {},
            };
          },
        };
      },
      async removeEntry(name) {
        if (activeLocks.has(name)) {
          lockCollisions += 1;
          throw new DOMException('Cannot delete locked file', 'NoModificationAllowedError');
        }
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

  const root = makeDir();
  return {
    root,
    getSyncWrites: () => syncWrites,
    getLockCollisions: () => lockCollisions,
  };
}

/**
 * Spawn an isolated VM executing the REAL `web/js/preload_worker.js` script, wired to
 * `fetchFn` and `opfsRoot` with async message passing & transfer tracking.
 */
function createVmWorkerFactory({ fetchFn, opfsRoot = null, onMessageSent = null } = {}) {
  const workers = [];
  const factory = (workerIdx) => {
    let terminated = false;
    const hostPort = {
      onmessage: null,
      onerror: null,
      terminated: false,
      postMessage(msg) {
        if (terminated) return;
        queueMicrotask(() => {
          if (terminated) return;
          try {
            workerSelf.onmessage?.({ data: msg });
          } catch (err) {
            hostPort.onerror?.(err);
          }
        });
      },
      terminate() {
        terminated = true;
        hostPort.terminated = true;
      },
    };

    const workerSelf = {
      onmessage: null,
      navigator: opfsRoot
        ? { storage: { getDirectory: async () => opfsRoot } }
        : {},
      postMessage(msg, transfer = []) {
        if (terminated) return;
        onMessageSent?.({ workerIdx, msg, transferCount: transfer.length });
        queueMicrotask(() => {
          if (terminated) return;
          hostPort.onmessage?.({ data: msg });
        });
      },
    };

    const sandbox = {
      self: workerSelf,
      fetch: fetchFn,
      AbortController,
      DOMException,
      Uint8Array,
      ArrayBuffer,
      DataView,
      Map,
      Set,
      Promise,
      Number,
      String,
      Boolean,
      Error,
      Math,
      setTimeout,
      clearTimeout,
    };
    vm.runInNewContext(WORKER_SCRIPT_SRC, sandbox);
    workers.push(hostPort);
    return hostPort;
  };
  return { factory, workers };
}

function createMockRangeServer(resources, { delayMs = 0, gate = null } = {}) {
  const requests = [];
  let inFlightNow = 0;
  let maxConcurrent = 0;

  const fetchFn = async (url, init = {}) => {
    const u = String(url);
    const range = init?.headers?.Range || init?.headers?.range || '';
    const rec = { url: u, range, cache: init?.cache || '', ts: Date.now() };
    requests.push(rec);
    inFlightNow += 1;
    if (inFlightNow > maxConcurrent) maxConcurrent = inFlightNow;

    try {
      if (gate) {
        await gate(rec, init.signal);
      } else if (delayMs > 0) {
        await new Promise((resolve, reject) => {
          const timer = setTimeout(resolve, delayMs);
          init.signal?.addEventListener(
            'abort',
            () => {
              clearTimeout(timer);
              reject(new DOMException('Aborted', 'AbortError'));
            },
            { once: true },
          );
        });
      }
      if (init.signal?.aborted) {
        throw new DOMException('Aborted', 'AbortError');
      }
      const data = resources[u];
      if (!data) return new Response('Not Found', { status: 404 });
      const m = /^bytes=(\d+)-(\d+)$/.exec(range);
      if (m) {
        const start = Number(m[1]);
        const end = Math.min(data.byteLength - 1, Number(m[2]));
        const slice = data.subarray(start, end + 1);
        return new Response(slice, {
          status: 206,
          headers: {
            'Content-Range': `bytes ${start}-${end}/${data.byteLength}`,
            'Content-Length': String(slice.byteLength),
          },
        });
      }
      return new Response(data, {
        status: 200,
        headers: { 'Content-Length': String(data.byteLength) },
      });
    } finally {
      inFlightNow -= 1;
    }
  };

  return {
    fetchFn,
    requests,
    getMaxConcurrent: () => maxConcurrent,
  };
}

function createMockEmscriptenFS() {
  let nextId = 1;
  const root = { id: nextId++, name: '/', mode: 0o040777, contents: {}, parent: null };
  function resolveDir(path) {
    const parts = path.split('/').filter(Boolean);
    let cur = root;
    for (const p of parts) {
      if (!cur.contents[p]) {
        const e = new Error('ENOENT');
        e.errno = 44;
        throw e;
      }
      cur = cur.contents[p];
    }
    return cur;
  }
  return {
    root,
    ErrnoError: class ErrnoError extends Error {
      constructor(errno) {
        super(`ErrnoError(${errno})`);
        this.errno = errno;
      }
    },
    mkdir(path) {
      const parts = path.split('/').filter(Boolean);
      const name = parts.pop();
      const parent = resolveDir('/' + parts.join('/'));
      if (parent.contents[name]) {
        const e = new Error('EEXIST');
        e.errno = 20;
        throw e;
      }
      parent.contents[name] = { id: nextId++, name, mode: 0o040777, contents: {}, parent };
    },
    stat(path) {
      return { mode: resolveDir(path).mode };
    },
    isDir(mode) {
      return (mode & 0o170000) === 0o040000;
    },
    lookupPath(path) {
      return { node: resolveDir(path) };
    },
    createNode(parent, name, mode) {
      return { id: nextId++, name, mode, parent };
    },
    unlink(path) {
      const parts = path.split('/').filter(Boolean);
      const name = parts.pop();
      delete resolveDir('/' + parts.join('/')).contents[name];
    },
    writeFile(path, bytes) {
      const parts = path.split('/').filter(Boolean);
      const name = parts.pop();
      const parent = resolveDir('/' + parts.join('/'));
      parent.contents[name] = { id: nextId++, name, mode: 0o100666, contents: bytes, parent };
    },
  };
}

function createMockAsyncify() {
  return {
    state: 0,
    sleepCalls: 0,
    pendingWake: null,
    handleSleep(fn) {
      if (this.state === 2) {
        this.state = 0;
        return 0;
      }
      this.sleepCalls += 1;
      this.state = 1;
      this.pendingWake = new Promise((resolve) => {
        fn((val) => {
          this.state = 2;
          resolve(val);
        });
      });
      return 0;
    },
  };
}

describe('preload_pool.js — Thread scaling & settings persistence', () => {
  it('computes adaptive worker counts for off/balanced/aggressive, explicit overrides, and saveData', () => {
    assert.equal(normalizeStreamPreloadThreads('auto'), DEFAULT_PRELOAD_THREADS);
    assert.equal(normalizeStreamPreloadThreads(0), 0);
    assert.equal(normalizeStreamPreloadThreads(4), 4);
    assert.equal(normalizeStreamPreloadThreads(99), MAX_PRELOAD_THREADS);
    assert.equal(normalizeStreamPreloadThreads(-3), 0);

    assert.equal(getPreloadWorkerCount('off', { hardwareConcurrency: 8, saveData: false }), 0);
    assert.equal(getPreloadWorkerCount('balanced', { hardwareConcurrency: 4, saveData: false }), 2);
    assert.equal(getPreloadWorkerCount('balanced', { hardwareConcurrency: 8, saveData: false }), 4);
    assert.equal(getPreloadWorkerCount('balanced', { hardwareConcurrency: 16, saveData: false }), 4);
    assert.equal(getPreloadWorkerCount('balanced', { hardwareConcurrency: 8, saveData: true }), 1);

    assert.equal(getPreloadWorkerCount('aggressive', { hardwareConcurrency: 4, saveData: false }), 4);
    assert.equal(getPreloadWorkerCount('aggressive', { hardwareConcurrency: 8, saveData: false }), 6);
    assert.equal(getPreloadWorkerCount('aggressive', { hardwareConcurrency: 8, saveData: true }), 2);

    assert.equal(getPreloadWorkerCount('balanced', { hardwareConcurrency: 2, saveData: false, explicitThreads: 6 }), 6);
    assert.equal(getPreloadWorkerCount('balanced', { hardwareConcurrency: 8, saveData: true, explicitThreads: 6 }), 2);

    const store = new Map();
    const mockStorage = {
      getItem: (k) => store.get(k) ?? null,
      setItem: (k, v) => store.set(k, v),
    };
    const saved = saveOnlineSettings({ enabled: true, termsAccepted: true, streamPreloadThreads: 4 }, mockStorage);
    assert.equal(saved.streamPreloadThreads, 4);
    const loaded = loadOnlineSettings(mockStorage);
    assert.equal(loaded.streamPreloadThreads, 4);
  });
});

describe('preload_worker.js + preload_pool.js — Multi-threaded OPFS direct write, priority & coalescing', () => {
  it('runs multiple real preload_worker.js threads concurrently, writes directly to OPFS with zero main-thread payload transfer, and terminates cleanly', async () => {
    const chunkSize = 16 * 1024;
    const payload = new Uint8Array(chunkSize * 8);
    for (let i = 0; i < payload.byteLength; i++) payload[i] = (i * 37 + 11) & 0xff;
    const url = `${DEFAULT_CDN_BASE_URL}/test/files/CG.afa`;

    const opfs = createMockOpfsRoot();
    const server = createMockRangeServer({ [url]: payload }, { delayMs: 25 });
    const workerTransfers = [];
    const { factory, workers } = createVmWorkerFactory({
      fetchFn: server.fetchFn,
      opfsRoot: opfs.root,
      onMessageSent: (info) => {
        if (info.msg?.type === 'result') workerTransfers.push(info);
      },
    });

    const prevNav = Object.getOwnPropertyDescriptor(globalThis, 'navigator');
    const prevFsfh = Object.getOwnPropertyDescriptor(globalThis, 'FileSystemFileHandle');
    Object.defineProperty(globalThis, 'FileSystemFileHandle', {
      configurable: true,
      value: { prototype: { createWritable() {} } },
    });
    Object.defineProperty(globalThis, 'navigator', {
      configurable: true,
      value: { storage: { getDirectory: async () => opfs.root } },
    });

    try {
      const chunkStore = createPersistentChunkStore({ useOpfs: true, maxBytes: 16 * 1024 * 1024 });
      const pool = createPreloadWorkerPool({
        workerCount: 4,
        useOpfs: true,
        chunkStore,
        workerFactory: factory,
      });
      chunkStore.setExternalPool(pool);
      assert.equal(pool.isUsingWorkers(), true);
      assert.equal(pool.getWorkerCount(), 4);

      const rf = createRemoteRangeFile({ url, size: payload.byteLength, name: 'CG.afa', chunkSize, chunkStore, fetchFn: server.fetchFn });

      // Enqueue 8 IDLE chunks across 4 workers -> must run in parallel and transfer 0 payload bytes to main thread!
      const idlePromises = [];
      for (let i = 0; i < 8; i++) {
        const desc = rf.getChunkDescriptor(i);
        idlePromises.push(pool.enqueueIdle({ ...desc, transferBytes: false, checkOpfsFirst: true }));
      }
      const results = await Promise.all(idlePromises);
      assert.equal(results.every((r) => r.ok && r.opfsWritten && r.bytes === null), true);
      assert.ok(server.getMaxConcurrent() >= 3, `Expected >=3 parallel workers, observed ${server.getMaxConcurrent()}`);
      assert.equal(server.requests.every((r) => r.cache === 'no-store'), true, 'Worker Range fetches must pass cache: no-store to bypass Chromium HTTP cache lock');
      assert.equal(workerTransfers.every((t) => t.transferCount === 0), true, 'IDLE OPFS writes must transfer 0 bytes to main thread');
      assert.ok(opfs.getSyncWrites() >= 8, 'Workers must use createSyncAccessHandle() for direct OPFS writes');
      assert.equal(opfs.getLockCollisions(), 0, 'Must have zero OPFS lock collisions');

      // Main-thread chunkStore LRU index MUST already know about all 8 worker-written chunks!
      const storeStats = await chunkStore.getStats();
      assert.equal(storeStats.entries, 8);
      assert.equal(storeStats.totalBytes, payload.byteLength);

      // Foreground read hits OPFS written by workers with 0 extra HTTP requests!
      const reqBefore = server.requests.length;
      const readAb = await rf.slice(chunkSize * 3 + 100, chunkSize * 3 + 228).arrayBuffer();
      assert.equal(server.requests.length, reqBefore, 'Foreground read must hit worker-populated OPFS cache');
      assert.deepEqual(new Uint8Array(readAb), payload.subarray(chunkSize * 3 + 100, chunkSize * 3 + 228));

      // HOT task on an already OPFS-cached chunk reads from OPFS off-thread (0 HTTP requests) and transfers bytes zero-copy!
      const hotRes = await pool.enqueueHot({
        ...rf.getChunkDescriptor(5),
        transferBytes: true,
        checkOpfsFirst: true,
      });
      assert.equal(hotRes.ok, true);
      assert.equal(hotRes.fromCache, true);
      assert.equal(server.requests.length, reqBefore, 'HOT OPFS-to-RAM staging must not trigger HTTP');
      assert.deepEqual(hotRes.bytes, payload.subarray(chunkSize * 5, chunkSize * 6));

      pool.stop();
      assert.equal(workers.every((w) => w.terminated), true, 'stop() must terminate every Dedicated Worker');
    } finally {
      if (prevNav) Object.defineProperty(globalThis, 'navigator', prevNav);
      else delete globalThis.navigator;
      if (prevFsfh) Object.defineProperty(globalThis, 'FileSystemFileHandle', prevFsfh);
      else delete globalThis.FileSystemFileHandle;
    }
  });

  it('coalesces foreground demand reads onto in-flight worker downloads via promote (0 duplicate HTTP, 0 OPFS race) and handles clearEpoch safely', async () => {
    const chunkSize = 16 * 1024;
    const payload = new Uint8Array(chunkSize * 4);
    for (let i = 0; i < payload.byteLength; i++) payload[i] = (i * 73 + 5) & 0xff;
    const url = `${DEFAULT_CDN_BASE_URL}/coalesce/files/Voice.afa`;

    const opfs = createMockOpfsRoot();
    let releaseFirst = null;
    const server = createMockRangeServer(
      { [url]: payload },
      {
        gate: async (rec, signal) => {
          if (rec.range === `bytes=0-${chunkSize - 1}` && !releaseFirst) {
            await new Promise((resolve, reject) => {
              releaseFirst = resolve;
              signal?.addEventListener('abort', () => reject(new DOMException('Aborted', 'AbortError')), { once: true });
            });
          }
        },
      },
    );
    const { factory } = createVmWorkerFactory({ fetchFn: server.fetchFn, opfsRoot: opfs.root });

    const prevNav = Object.getOwnPropertyDescriptor(globalThis, 'navigator');
    const prevFsfh = Object.getOwnPropertyDescriptor(globalThis, 'FileSystemFileHandle');
    Object.defineProperty(globalThis, 'FileSystemFileHandle', {
      configurable: true,
      value: { prototype: { createWritable() {} } },
    });
    Object.defineProperty(globalThis, 'navigator', {
      configurable: true,
      value: { storage: { getDirectory: async () => opfs.root } },
    });

    try {
      const chunkStore = createPersistentChunkStore({ useOpfs: true, maxBytes: 8 * 1024 * 1024 });
      const pool = createPreloadWorkerPool({
        workerCount: 2,
        useOpfs: true,
        chunkStore,
        workerFactory: factory,
      });
      chunkStore.setExternalPool(pool);

      const rf = createRemoteRangeFile({ url, size: payload.byteLength, name: 'Voice.afa', chunkSize, chunkStore, fetchFn: server.fetchFn });

      // Start an IDLE worker download of chunk 0 (transferBytes: false)
      const idleP = pool.enqueueIdle({ ...rf.getChunkDescriptor(0), transferBytes: false, checkOpfsFirst: false });
      await new Promise((r) => setTimeout(r, 15));
      assert.equal(server.requests.length, 1);

      // Foreground WASM read of chunk 0 arrives while worker is mid-download -> MUST coalesce & promote!
      const fg1 = rf.slice(0, 128).arrayBuffer();
      const fg2 = rf.slice(128, 256).arrayBuffer();
      releaseFirst();

      const [idleRes, ab1, ab2] = await Promise.all([idleP, fg1, fg2]);
      assert.equal(idleRes.ok, true);
      assert.equal(server.requests.length, 1, 'Foreground reads must coalesce onto the single in-flight worker HTTP fetch');
      assert.deepEqual(new Uint8Array(ab1), payload.subarray(0, 128));
      assert.deepEqual(new Uint8Array(ab2), payload.subarray(128, 256));
      assert.ok(pool.getStats().coalescedHits >= 2);
      assert.equal(opfs.getLockCollisions(), 0);

      // clear() drains active worker tasks safely and invalidates stale epoch writes
      await chunkStore.clear();
      const statsAfterClear = await chunkStore.getStats();
      assert.equal(statsAfterClear.entries, 0);
      assert.equal(opfs.getLockCollisions(), 0);

      pool.stop();
    } finally {
      if (prevNav) Object.defineProperty(globalThis, 'navigator', prevNav);
      else delete globalThis.navigator;
      if (prevFsfh) Object.defineProperty(globalThis, 'FileSystemFileHandle', prevFsfh);
      else delete globalThis.FileSystemFileHandle;
    }
  });

  it('preempts IDLE with LIFO HOT tasks, allows HOT lookahead during foregroundBusy while yielding IDLE, and enforces MAX_HOT_QUEUE_LEN', async () => {
    const chunkSize = 16 * 1024;
    const payload = new Uint8Array(chunkSize * 45);
    for (let i = 0; i < payload.byteLength; i++) payload[i] = i & 0xff;
    const url = `${DEFAULT_CDN_BASE_URL}/prio/files/Flat.afa`;

    const order = [];
    const server = createMockRangeServer(
      { [url]: payload },
      {
        gate: async (rec) => {
          order.push(rec.range);
          await new Promise((r) => setTimeout(r, 5));
        },
      },
    );
    const { factory } = createVmWorkerFactory({ fetchFn: server.fetchFn });

    const pool = createPreloadWorkerPool({
      workerCount: 2,
      useOpfs: false,
      workerFactory: factory,
    });
    const rf = createRemoteRangeFile({ url, size: payload.byteLength, name: 'Flat.afa', chunkSize, fetchFn: server.fetchFn });

    // Pause both while queuing so we deterministically verify scheduling order
    pool.setIdlePaused(true);
    pool.setHotPaused(true);

    // Enqueue IDLE chunk 0, then upgrade it via enqueueHot -> must execute in HOT tier even while foregroundBusy!
    const idleUpgraded = pool.enqueueIdle({ ...rf.getChunkDescriptor(0), transferBytes: false });
    const hotUpgraded = pool.enqueueHot({ ...rf.getChunkDescriptor(0), transferBytes: true });

    // Enqueue 35 HOT chunks (chunks 1..35) -> oldest 3 must be dropped by MAX_HOT_QUEUE_LEN=32!
    const hotBurst = [];
    for (let i = 1; i <= 35; i++) {
      hotBurst.push(pool.enqueueHot({ ...rf.getChunkDescriptor(i), transferBytes: true }));
    }
    const idleHeld = pool.enqueueIdle({ ...rf.getChunkDescriptor(40), transferBytes: false });

    // Foreground busy: IDLE must remain paused, HOT must run LIFO (newest chunk 35 first!)
    pool.setForegroundBusy(true);
    pool.setIdlePaused(false);
    pool.setHotPaused(false);

    const burstRes = await Promise.all(hotBurst);
    const [upA, upB] = await Promise.all([idleUpgraded, hotUpgraded]);
    assert.equal(upA.aborted, true, 'Oldest upgraded chunk 0 evicted when 35 newer HOT chunks arrived');
    assert.equal(upB.aborted, true);
    assert.equal(burstRes.filter((r) => r.aborted).length, 3, 'Oldest 3 burst chunks dropped by LIFO cap (32)');
    assert.equal(burstRes.filter((r) => r.ok).length, 32);
    assert.equal(order[0], `bytes=${35 * chunkSize}-${36 * chunkSize - 1}`, 'Newest scene chunk must dispatch FIRST (LIFO)');
    assert.equal(
      order.some((r) => r.startsWith(`bytes=${40 * chunkSize}-`)),
      false,
      'IDLE chunk must yield while foregroundBusy is true',
    );

    // Release foregroundBusy -> IDLE chunk 40 runs immediately!
    pool.setForegroundBusy(false);
    const idle40 = await idleHeld;
    assert.equal(idle40.ok, true);
    assert.equal(order.includes(`bytes=${40 * chunkSize}-${41 * chunkSize - 1}`), true);

    pool.stop();
  });
});

describe('In-game predictive LAZYFS RAM promotion + multi-threaded headers + STORE .zip sub-range', () => {
  it('promotes random-jump neighborhoods & sequential lookahead directly into LAZYFS RAM for 0-sleep sync reads, including STORE .zip sub-ranges', async () => {
    const chunkSize = 16 * 1024;
    // Build a valid .afa v2 archive + an unaligned sub-range inside a parent STORE .zip
    const afaBytes = new Uint8Array(chunkSize * 12);
    for (let i = 0; i < afaBytes.byteLength; i++) afaBytes[i] = (i * 29 + 3) & 0xff;
    new TextEncoder().encodeInto('AFAH', afaBytes.subarray(0, 4));
    new DataView(afaBytes.buffer).setUint32(4, 0x1c, true);
    new TextEncoder().encodeInto('AlicArch', afaBytes.subarray(8, 16));
    new TextEncoder().encodeInto('INFO', afaBytes.subarray(28, 32));
    new DataView(afaBytes.buffer).setUint32(32, 36 * 1024, true); // TOC ends in chunk 2

    const zipBytes = new Uint8Array(chunkSize * 8);
    for (let i = 0; i < zipBytes.byteLength; i++) zipBytes[i] = (i * 41 + 7) & 0xff;

    const afaUrl = `${DEFAULT_CDN_BASE_URL}/ingame/files/Rance10CG.afa`;
    const zipUrl = `${DEFAULT_CDN_BASE_URL}/ingame/mods/Rance10Mod.zip`;
    const server = createMockRangeServer({ [afaUrl]: afaBytes, [zipUrl]: zipBytes });
    const { factory } = createVmWorkerFactory({ fetchFn: server.fetchFn });

    const chunkStore = createPersistentChunkStore({ useOpfs: false, maxBytes: 16 * 1024 * 1024 });
    const afaRf = createRemoteRangeFile({ url: afaUrl, size: afaBytes.byteLength, name: 'Rance10CG.afa', chunkSize, chunkStore, fetchFn: server.fetchFn });
    const zipParent = createRemoteRangeFile({ url: zipUrl, size: zipBytes.byteLength, name: 'Rance10Mod.zip', chunkSize, chunkStore, fetchFn: server.fetchFn });
    // Unaligned sub-file starting at offset 1234 inside STORE .zip!
    const modSubFile = createRemoteSubRangeFile(zipParent, 1234, chunkSize * 4, 'Data/ModCG.afa');

    const fileMap = new Map([
      ['Rance10CG.afa', afaRf],
      ['Data/ModCG.afa', modSubFile],
    ]);

    const FS = createMockEmscriptenFS();
    const Asyncify = createMockAsyncify();
    let preloader = null;
    const lazy = createLazyFs(FS, {
      Asyncify,
      threshold: 1024,
      chunkSize,
      cacheBytes: chunkSize * 64,
      remotePrefetchWindow: 4,
      onChunkAccess: (ev) => Boolean(preloader?.notifyAccess(ev)),
    });
    await lazy.mountGameFiles(fileMap, '/game');

    preloader = createStreamingPreloader(fileMap, {
      mode: 'balanced',
      threads: 4,
      cacheLimitMb: 64,
      chunkStore,
      workerFactory: factory,
      saveData: false,
      onHotChunk: (f, idx, bytes) => lazy.promoteChunk(f, idx, bytes),
      isChunkInRam: (f, idx) => lazy.hasCachedChunk(f, idx),
    });

    // 1. Boot archive header warmup through worker pool: warms chunk 0 + TOC chunks 1..2 and promotes into LAZYFS RAM!
    const hdrRes = await preloadStreamingArchiveHeaders(fileMap, {
      mode: 'balanced',
      preloadPool: preloader.getPool(),
      promoteToRam: (f, idx, bytes) => lazy.promoteChunk(f, idx, bytes),
    });
    assert.equal(hdrRes.filesWarmed, 2);
    assert.equal(lazy.hasCachedChunk(afaRf, 0), true, 'Header warmup must promote .afa chunk 0 into RAM');
    assert.equal(lazy.hasCachedChunk(afaRf, 1), true, 'Header warmup must promote .afa TOC chunk 1 into RAM');
    assert.equal(lazy.hasCachedChunk(afaRf, 2), true, 'Header warmup must promote .afa TOC chunk 2 into RAM');

    // Reading .afa header in WASM hits RAM synchronously with ZERO Asyncify sleeps!
    const afaNode = FS.lookupPath('/game/Rance10CG.afa').node;
    const afaStream = { node: afaNode, position: 0 };
    const hdrOut = new Uint8Array(64);
    assert.equal(afaNode.stream_ops.read(afaStream, hdrOut, 0, 64, 0), 64);
    assert.equal(Asyncify.sleepCalls, 0, 'Boot header read must be 100% synchronous RAM hit');

    // 2. Random scene jump to chunk 6 (miss -> 1 Asyncify sleep) -> HOT workers MUST auto-promote chunks 7 & 8 into RAM!
    const jumpOut = new Uint8Array(64);
    assert.equal(afaNode.stream_ops.read(afaStream, jumpOut, 0, 64, chunkSize * 6), 0);
    assert.equal(Asyncify.sleepCalls, 1);
    await Asyncify.pendingWake;
    assert.equal(afaNode.stream_ops.read(afaStream, jumpOut, 0, 64, chunkSize * 6), 64);
    assert.deepEqual(jumpOut, afaBytes.subarray(chunkSize * 6, chunkSize * 6 + 64));

    // Give background workers a tick to finish HOT neighborhood promotion
    await new Promise((r) => setTimeout(r, 40));
    assert.equal(lazy.hasCachedChunk(afaRf, 7), true, 'Random jump must auto-promote chunk +1 into LAZYFS RAM');
    assert.equal(lazy.hasCachedChunk(afaRf, 8), true, 'Random jump must auto-promote chunk +2 into LAZYFS RAM');
    assert.ok(preloader.getStats().ramPromotedChunks >= 2);

    // Subsequent reads of chunks 7 & 8 MUST be 100% synchronous RAM hits (0 Asyncify sleep)!
    const nextOut = new Uint8Array(64);
    assert.equal(afaNode.stream_ops.read(afaStream, nextOut, 0, 64, chunkSize * 7), 64);
    assert.deepEqual(nextOut, afaBytes.subarray(chunkSize * 7, chunkSize * 7 + 64));
    assert.equal(afaNode.stream_ops.read(afaStream, nextOut, 0, 64, chunkSize * 8), 64);
    assert.deepEqual(nextOut, afaBytes.subarray(chunkSize * 8, chunkSize * 8 + 64));
    assert.equal(Asyncify.sleepCalls, 1, 'Reading worker-promoted chunks 7 & 8 must cause ZERO Asyncify stutters');

    // 3. Unaligned STORE .zip sub-range file: reading chunk 0 promotes sub-chunk 1 & 2 with exact unaligned bytes!
    const modNode = FS.lookupPath('/game/Data/ModCG.afa').node;
    const modStream = { node: modNode, position: 0 };
    const modOut = new Uint8Array(64);
    assert.equal(modNode.stream_ops.read(modStream, modOut, 0, 64, 0), 64); // chunk 0 already promoted by header warmup!
    await new Promise((r) => setTimeout(r, 40));
    assert.equal(lazy.hasCachedChunk(modSubFile, 1), true, 'STORE .zip sub-range chunk +1 must be assembled & promoted');
    assert.equal(modNode.stream_ops.read(modStream, modOut, 0, 64, chunkSize), 64);
    assert.deepEqual(
      modOut,
      zipBytes.subarray(1234 + chunkSize, 1234 + chunkSize + 64),
      'Promoted STORE .zip sub-range bytes must match exact unaligned parent slice',
    );
    assert.equal(Asyncify.sleepCalls, 1, 'STORE .zip sub-range chunk 1 read must be 0-stall RAM hit');

    preloader.stop();
    lazy.dispose();
  });

  it('gracefully falls back when Worker is unavailable with a registered chunkStore (no self-deadlock) and persists IDLE worker bytes when OPFS is disabled', async () => {
    const chunkSize = 16 * 1024;
    const payload = new Uint8Array(chunkSize * 3);
    for (let i = 0; i < payload.byteLength; i++) payload[i] = (i * 59 + 17) & 0xff;
    const url = `${DEFAULT_CDN_BASE_URL}/fallback/files/Data.afa`;

    // 1. Regression test for P1 finding: Worker unavailable (workerFactory: () => null) +
    //    real RAM-backed chunkStore registered with the pool via createStreamingPreloader().
    //    Fallback tasks AND concurrent foreground reads must complete with zero deadlock!
    const server1 = createMockRangeServer({ [url]: payload }, { delayMs: 15 });
    const ramStore1 = createPersistentChunkStore({ useOpfs: false, maxBytes: 8 * 1024 * 1024 });
    const rf1 = createRemoteRangeFile({
      url,
      size: payload.byteLength,
      name: 'Data.afa',
      chunkSize,
      chunkStore: ramStore1,
      fetchFn: server1.fetchFn,
    });
    const preloader1 = createStreamingPreloader(new Map([['Data.afa', rf1]]), {
      mode: 'balanced',
      threads: 2,
      chunkStore: ramStore1,
      workerFactory: () => null,
      saveData: false,
    });
    assert.equal(preloader1.getPool().isUsingWorkers(), false);
    assert.equal(ramStore1.getExternalPool(), preloader1.getPool());

    // Run both IDLE preload and a concurrent foreground read on chunk 0
    const idleRun = preloader1.start();
    const fgAb = await rf1.slice(0, 64).arrayBuffer();
    await idleRun;
    assert.deepEqual(new Uint8Array(fgAb), payload.subarray(0, 64));
    assert.equal(preloader1.getStats().done, true);
    assert.equal((await ramStore1.getStats()).entries, 3, 'All 3 chunks must be cached in RAM fallback without deadlock');

    // Subsequent reads hit RAM store with zero additional HTTP requests
    const reqAfterFallback = server1.requests.length;
    const cachedChunk2 = new Uint8Array(await rf1.slice(chunkSize * 2, chunkSize * 2 + 64).arrayBuffer());
    assert.deepEqual(cachedChunk2, payload.subarray(chunkSize * 2, chunkSize * 2 + 64));
    assert.equal(server1.requests.length, reqAfterFallback);
    preloader1.stop();

    // 2. Regression test for P2 finding: real preload_worker.js threads + RAM-backed chunkStore
    //    (useOpfs: false) running IDLE preload (transferBytes: false) MUST still transfer bytes
    //    back when !opfsWritten so settleTask() populates the RAM cache!
    const server2 = createMockRangeServer({ [url]: payload });
    const { factory } = createVmWorkerFactory({ fetchFn: server2.fetchFn, opfsRoot: null });
    const ramStore2 = createPersistentChunkStore({ useOpfs: false, maxBytes: 8 * 1024 * 1024 });
    const rf2 = createRemoteRangeFile({
      url,
      size: payload.byteLength,
      name: 'Data.afa',
      chunkSize,
      chunkStore: ramStore2,
      fetchFn: server2.fetchFn,
    });
    const preloader2 = createStreamingPreloader(new Map([['Data.afa', rf2]]), {
      mode: 'balanced',
      threads: 2,
      chunkStore: ramStore2,
      workerFactory: factory,
      saveData: false,
    });
    assert.equal(preloader2.getPool().isUsingWorkers(), true);
    await preloader2.start();
    assert.equal(server2.requests.length, 3);

    // Every IDLE-preloaded chunk MUST now exist in RAM chunkStore with 0 extra HTTP fetches!
    for (let i = 0; i < 3; i++) {
      const desc = rf2.getChunkDescriptor(i);
      const cached = await ramStore2.get(desc.cacheKey, chunkSize);
      assert.ok(cached instanceof Uint8Array, `Chunk ${i} must be populated in RAM store when OPFS is disabled`);
      assert.deepEqual(cached, payload.subarray(i * chunkSize, (i + 1) * chunkSize));
    }
    assert.equal(server2.requests.length, 3, 'Subsequent reads must hit RAM cache populated by IDLE workers');
    preloader2.stop();
  });

  it('dispatches nearest lookahead chunks (+1, +2) before distant ones (+3, +4) and deduplicates repeated pending promotions', async () => {
    const chunkSize = 16 * 1024;
    const payload = new Uint8Array(chunkSize * 10);
    for (let i = 0; i < payload.byteLength; i++) payload[i] = (i * 17 + 3) & 0xff;
    const afaUrl = `${DEFAULT_CDN_BASE_URL}/order/files/Audio.afa`;
    const zipUrl = `${DEFAULT_CDN_BASE_URL}/order/mods/Mod.zip`;

    const dispatchOrder = [];
    const gates = [];
    const server = createMockRangeServer(
      { [afaUrl]: payload, [zipUrl]: payload },
      {
        gate: async (rec) => {
          dispatchOrder.push(`${rec.url.endsWith('.zip') ? 'zip' : 'afa'}:${rec.range}`);
          await new Promise((resolve) => gates.push(resolve));
        },
      },
    );
    const { factory } = createVmWorkerFactory({ fetchFn: server.fetchFn });

    const chunkStore = createPersistentChunkStore({ useOpfs: false, maxBytes: 8 * 1024 * 1024 });
    const afaRf = createRemoteRangeFile({ url: afaUrl, size: payload.byteLength, name: 'Audio.afa', chunkSize, chunkStore, fetchFn: server.fetchFn });
    const zipParent = createRemoteRangeFile({ url: zipUrl, size: payload.byteLength, name: 'Mod.zip', chunkSize, chunkStore, fetchFn: server.fetchFn });
    const subFile = createRemoteSubRangeFile(zipParent, 1000, chunkSize * 6, 'Sub.afa');

    const promotedCounts = new Map();
    const preloader = createStreamingPreloader(
      new Map([
        ['Audio.afa', afaRf],
        ['Sub.afa', subFile],
      ]),
      {
        mode: 'balanced',
        threads: 2,
        chunkStore,
        workerFactory: factory,
        saveData: false,
        onHotChunk: (file, idx) => {
          const k = `${file.name}:${idx}`;
          promotedCounts.set(k, (promotedCounts.get(k) || 0) + 1);
          return true;
        },
        isChunkInRam: () => false,
      },
    );

    // 1. Trigger sustained sequential lookahead (aheadCount = 4) with 2 free workers ->
    //    workers MUST immediately start chunks +1 and +2 (NOT +4 and +3)!
    preloader.notifyAccess({ file: afaRf, firstChunk: 2, lastChunk: 2, chunkSize, fileSize: afaRf.size, seqStreak: 3, isMiss: false, isJump: false });
    await new Promise((r) => setTimeout(r, 15));
    assert.deepEqual(
      dispatchOrder.slice(0, 2),
      [
        `afa:bytes=${3 * chunkSize}-${4 * chunkSize - 1}`,
        `afa:bytes=${4 * chunkSize}-${5 * chunkSize - 1}`,
      ],
      'Free workers must dispatch nearest lookahead chunks (+1, +2) before distant ones (+3, +4)',
    );

    // 2. Spam 200 repeated accesses to both afaRf and unaligned STORE .zip subFile while lookahead is still pending ->
    //    each upcoming chunk MUST promote AT MOST ONCE (zero duplicate assemblies or callback storms)!
    for (let i = 0; i < 200; i++) {
      preloader.notifyAccess({ file: afaRf, firstChunk: 2, lastChunk: 2, chunkSize, fileSize: afaRf.size, seqStreak: 3, isMiss: false, isJump: false });
      preloader.notifyAccess({ file: subFile, firstChunk: 0, lastChunk: 0, chunkSize, fileSize: subFile.size, seqStreak: 0, isMiss: true, isJump: false });
    }

    // Drain all gated HTTP responses
    for (let round = 0; round < 20; round++) {
      while (gates.length > 0) gates.shift()();
      await new Promise((r) => setTimeout(r, 10));
    }

    // Verify exact order (+1, +2 before +3, +4) and single promotion per chunk!
    const afaDispatches = dispatchOrder.filter((s) => s.startsWith('afa:'));
    assert.deepEqual(afaDispatches, [
      `afa:bytes=${3 * chunkSize}-${4 * chunkSize - 1}`,
      `afa:bytes=${4 * chunkSize}-${5 * chunkSize - 1}`,
      `afa:bytes=${5 * chunkSize}-${6 * chunkSize - 1}`,
      `afa:bytes=${6 * chunkSize}-${7 * chunkSize - 1}`,
    ]);
    assert.equal(promotedCounts.get('Audio.afa:3'), 1, 'Chunk +1 must promote exactly once despite 200 accesses');
    assert.equal(promotedCounts.get('Audio.afa:4'), 1, 'Chunk +2 must promote exactly once despite 200 accesses');
    assert.equal(promotedCounts.get('Sub.afa:1'), 1, 'STORE .zip sub-chunk +1 must assemble & promote exactly once despite 200 accesses');
    assert.equal(promotedCounts.get('Sub.afa:2'), 1, 'STORE .zip sub-chunk +2 must assemble & promote exactly once despite 200 accesses');
    preloader.stop();
  });
});
