import { describe, it } from 'node:test';
import assert from 'node:assert/strict';

import {
  acquireSaveWriter,
  closeOpfsWorker,
  deleteSaveSlot,
  exportSaveSlotZip,
  hasMainThreadOpfsWritable,
  importSaveZipToSlot,
  isOpfsSupported,
  mountGameSaves,
  listAllSaveSlots,
  listOpfsGameFiles,
  openIdbfsDb,
  OPFS_SYNC_WORKER_CODE,
  resetOpfsWorkerState,
  resolveGameFiles,
  writeFileToOpfs,
} from '../js/storage.js';
import { createZip, openZip } from '../js/zip.js';

function createFakeIndexedDB() {
  const dbs = new Map();

  function makeNameList(arr) {
    return {
      contains: (name) => arr.includes(name),
      get length() {
        return arr.length;
      },
      [Symbol.iterator]: () => arr[Symbol.iterator](),
    };
  }

  function matchesKeyOrRange(key, query) {
    if (query === undefined || query === null) return true;
    if (typeof query === 'object' && 'lower' in query && 'upper' in query) {
      const aboveLower = query.lowerOpen ? key > query.lower : key >= query.lower;
      const belowUpper = query.upperOpen ? key < query.upper : key <= query.upper;
      return aboveLower && belowUpper;
    }
    return key === query;
  }

  function makeStoreHandle(storeDef, stats) {
    return {
      get indexNames() {
        return makeNameList([...storeDef.indexes.keys()]);
      },
      createIndex(name, keyPath, opts = {}) {
        storeDef.indexes.set(name, { keyPath, unique: !!opts.unique });
        return { name, keyPath };
      },
      put(value, key) {
        storeDef.records.set(key, value);
        const req = {};
        queueMicrotask(() => req.onsuccess?.());
        return req;
      },
      count(query) {
        const req = { result: 0 };
        let c = 0;
        for (const k of storeDef.records.keys()) {
          if (matchesKeyOrRange(k, query)) c += 1;
        }
        req.result = c;
        queueMicrotask(() => req.onsuccess?.());
        return req;
      },
      delete(query) {
        for (const k of [...storeDef.records.keys()]) {
          if (matchesKeyOrRange(k, query)) {
            storeDef.records.delete(k);
          }
        }
        const req = {};
        queueMicrotask(() => req.onsuccess?.());
        return req;
      },
      openCursor(query) {
        const entries = [...storeDef.records.entries()]
          .filter(([k]) => matchesKeyOrRange(k, query))
          .sort(([a], [b]) => (a < b ? -1 : a > b ? 1 : 0));
        let i = 0;
        const req = {};
        const step = () => {
          if (i >= entries.length) {
            req.result = null;
            req.onsuccess?.();
            return;
          }
          const [key, value] = entries[i++];
          stats.cursorVisitedKeys.push(key);
          req.result = {
            key,
            value,
            delete: () => storeDef.records.delete(key),
            continue: () => queueMicrotask(step),
          };
          req.onsuccess?.();
        };
        queueMicrotask(step);
        return req;
      },
    };
  }

  const stats = { cursorVisitedKeys: [] };

  function makeDbHandle(def) {
    return {
      get version() {
        return def.version;
      },
      get objectStoreNames() {
        return makeNameList([...def.stores.keys()]);
      },
      createObjectStore(name) {
        const storeDef = { records: new Map(), indexes: new Map() };
        def.stores.set(name, storeDef);
        return makeStoreHandle(storeDef, stats);
      },
      transaction(storeName) {
        const storeDef = def.stores.get(storeName);
        if (!storeDef) throw new Error(`Missing store ${storeName}`);
        const tx = {
          objectStore: () => makeStoreHandle(storeDef, stats),
          oncomplete: null,
          onerror: null,
          onabort: null,
        };
        queueMicrotask(() => tx.oncomplete?.());
        return tx;
      },
      close() {},
    };
  }

  return {
    _dbs: dbs,
    _stats: stats,
    open(name, version) {
      const req = { result: null, error: null, transaction: null, onupgradeneeded: null, onsuccess: null, onerror: null };
      queueMicrotask(() => {
        let def = dbs.get(name);
        let needsUpgrade = false;
        if (!def) {
          def = { version: version ?? 1, stores: new Map() };
          dbs.set(name, def);
          needsUpgrade = true;
        } else if (version !== undefined) {
          if (version < def.version) {
            req.error = new Error(`VersionError: ${version} < ${def.version}`);
            req.onerror?.();
            return;
          }
          if (version > def.version) {
            def.version = version;
            needsUpgrade = true;
          }
        }
        const handle = makeDbHandle(def);
        req.result = handle;
        if (needsUpgrade && req.onupgradeneeded) {
          req.transaction = {
            objectStore: (s) => makeStoreHandle(def.stores.get(s), stats),
          };
          req.onupgradeneeded();
        }
        req.onsuccess?.();
      });
      return req;
    },
    deleteDatabase(name) {
      const req = { onsuccess: null, onerror: null, onblocked: null };
      queueMicrotask(() => {
        dbs.delete(name);
        req.onsuccess?.();
      });
      return req;
    },
  };
}

describe('storage.js — Emscripten IDBFS schema & repair', () => {
  it('creates FILE_DATA at version 21 with non-unique timestamp index on fresh DB', async () => {
    const idb = createFakeIndexedDB();
    const db = await openIdbfsDb(idb);
    assert.equal(db.version, 21);
    assert.equal(db.objectStoreNames.contains('FILE_DATA'), true);

    const store = db.transaction('FILE_DATA', 'readonly').objectStore('FILE_DATA');
    assert.equal(store.indexNames.contains('timestamp'), true);
    const rawIndex = idb._dbs.get('/save').stores.get('FILE_DATA').indexes.get('timestamp');
    assert.deepEqual(rawIndex, { keyPath: 'timestamp', unique: false });
    db.close();
  });

  it('upgrades a broken v21 timestamp index in place and reuses the repaired connection in IDBFS', async () => {
    const idb = createFakeIndexedDB();
    // Simulate a legacy v21 database created without the `timestamp` index
    const legacyPayload = new Uint8Array([1, 2, 3, 4]);
    const ts = new Date('2026-12-17T00:00:00Z');
    idb._dbs.set('/save', {
      version: 21,
      stores: new Map([
        [
          'FILE_DATA',
          {
            records: new Map([
              ['/save/xsystem4/rance10/slot1.asd', { timestamp: ts, mode: 0o100644, contents: legacyPayload }],
            ]),
            indexes: new Map(), // Missing `timestamp` index!
          },
        ],
      ]),
    });

    idb.deleteDatabase = () => assert.fail('Never delete the legacy database');
    const slots = await listAllSaveSlots(idb);
    assert.equal(slots.length, 1);
    assert.equal(slots[0].saveKey, 'xsystem4/rance10');
    assert.equal(slots[0].fileCount, 1);
    assert.equal(slots[0].totalBytes, 4);

    const repaired = idb._dbs.get('/save');
    assert.equal(repaired.version, 22);
    const db = await openIdbfsDb(idb);
    const idbfs = { dbs: new Map() };
    mountGameSaves({ mount() {} }, idbfs, db, 'xsystem4/rance10');
    assert.equal(idbfs.dbs.get('/save'), db);
    db.close();
    const fileStore = repaired.stores.get('FILE_DATA');
    assert.deepEqual(fileStore.indexes.get('timestamp'), { keyPath: 'timestamp', unique: false });
    const preserved = fileStore.records.get('/save/xsystem4/rance10/slot1.asd');
    assert.deepEqual(preserved.contents, legacyPayload);
  });

  it('scopes both IDBFS snapshots to one slot, preserving parents and missing directory records', () => {
    const root = '/save/xsystem4/.launch-entries/demo/hash';
    const key = root.slice('/save/'.length);
    const other = [root + '2/foo.sav', '/save/system3/other/slot.sav', '/save/xsystem4/demo/slot.sav'];
    const paths = ['/save/xsystem4', root, root + '/saves/file.sav'];
    let driver;
    const dirs = [];
    const fs = {
      mount(type) { driver = type; },
      mkdirTree(dir) { dirs.push(dir); },
    };
    const snapshot = (type) => ({ type, entries: new Map([...paths, ...other].map(p => [p, {}])) });
    const idbfs = {
      dbs: new Map(),
      getLocalSet: (_, cb) => cb(null, snapshot('local')),
      getRemoteSet: (_, cb) => cb(null, snapshot('remote')),
      reconcile(src, dst, cb) {
        assert.deepEqual([...src.entries.keys()], paths);
        assert.deepEqual([...dst.entries.keys()], paths);
        cb(null, src.type);
      },
    };
    mountGameSaves(fs, idbfs, {}, key);
    for (const populate of [true, false]) {
      let result;
      driver.syncfs({}, populate, (err, source) => {
        assert.ifError(err);
        result = source;
      });
      assert.equal(result, populate ? 'remote' : 'local');
    }
    assert.deepEqual(dirs, [root.slice(0, root.lastIndexOf('/')), root + '/saves']);
  });

  it('prevents imports and deletes while the same slot has a writer and releases after errors', async () => {
    const idb = createFakeIndexedDB();
    const slot = 'xsystem4/game';
    const release = await acquireSaveWriter(slot);
    const zip = createZip([{ name: 'state.sav', data: 'original' }]);
    try {
      await assert.rejects(importSaveZipToSlot(slot, zip, idb), { code: 'SAVE_BUSY' });
      await assert.rejects(deleteSaveSlot(slot, idb), { code: 'SAVE_BUSY' });
      await importSaveZipToSlot(slot + '2', zip, idb);
    } finally {
      await release();
    }
    await assert.rejects(importSaveZipToSlot(slot, new Uint8Array(), idb), /Invalid ZIP/);
    assert.equal((await importSaveZipToSlot(slot, zip, idb)).count, 1);
  });

  it('round-trips Quick Save state, metadata and thumbnails and rejects a corrupt batch before writes', async () => {
    const idb = createFakeIndexedDB();
    const key = 'xsystem4/test';
    const quick = ['ahqs', 'meta.json', 'png'].map(ext => ({
      name: `.alicehub_quicksave/slot_1.${ext}`, data: ext,
    }));
    const only = await importSaveZipToSlot(key, createZip(quick), idb);
    assert.equal(only.count, 3);
    const mixed = createZip([...quick, { name: 'slot.sav', data: 'old' }, { name: '.DS_Store', data: 'ignored' }]);
    assert.equal((await importSaveZipToSlot(key, mixed, idb)).count, 4);
    const backup = await exportSaveSlotZip(key, idb);
    await deleteSaveSlot(key, idb);
    const restored = await importSaveZipToSlot(key, backup, idb, { clearExisting: true });
    assert.equal(restored.count, 4);
    const records = idb._dbs.get('/save').stores.get('FILE_DATA').records;
    for (const { name, data } of quick) {
      assert.equal(new TextDecoder().decode(records.get(`/save/${key}/${name}`).contents), data);
    }
    const broken = createZip([{ name: 'slot.sav', data: 'new' }, { name: 'bad.sav', data: 'oops' }]);
    const second = (await openZip(broken)).entries[1];
    broken[second.localHeaderOffset + 30 + second.path.length] ^= 1;
    await assert.rejects(importSaveZipToSlot(key, broken, idb, { clearExisting: true }), /CRC32/);
    assert.equal(new TextDecoder().decode(records.get('/save/xsystem4/test/slot.sav').contents), 'old');
    assert.equal(records.has('/save/xsystem4/test/bad.sav'), false);
  });

  it('scopes exportSaveSlotZip() and deleteSaveSlot() via IDBKeyRange without scanning other games', async () => {
    const prevKeyRange = globalThis.IDBKeyRange;
    globalThis.IDBKeyRange = {
      bound(lower, upper, lowerOpen = false, upperOpen = false) {
        return { lower, upper, lowerOpen, upperOpen };
      },
    };
    try {
      const idb = createFakeIndexedDB();
      const ts = new Date('2026-12-17T00:00:00Z');
      const r10Payload = new Uint8Array([10, 20, 30, 40]);
      const otherPayload = new Uint8Array([99, 98, 97]);
      const siblingPayload = new Uint8Array([55, 66]);

      idb._dbs.set('/save', {
        version: 21,
        stores: new Map([
          [
            'FILE_DATA',
            {
              records: new Map([
                ['/save/xsystem4/rance10', { timestamp: ts, mode: 0o040777 }],
                ['/save/xsystem4/rance10/slot1.asd', { timestamp: ts, mode: 0o100644, contents: r10Payload }],
                ['/save/xsystem4/rance10_2/slot1.asd', { timestamp: ts, mode: 0o100644, contents: siblingPayload }],
                ['/save/xsystem4/huge_other/quicksave.qsv', { timestamp: ts, mode: 0o100644, contents: otherPayload }],
              ]),
              indexes: new Map([['timestamp', { keyPath: 'timestamp', unique: false }]]),
            },
          ],
        ]),
      });

      // 1. Export only xsystem4/rance10 -> cursor MUST visit ONLY /save/xsystem4/rance10/*
      const zipBytes = await exportSaveSlotZip('xsystem4/rance10', idb);
      assert.ok(zipBytes);
      assert.deepEqual(idb._stats.cursorVisitedKeys, ['/save/xsystem4/rance10/slot1.asd']);

      const zip = await openZip(zipBytes);
      assert.equal(zip.entries.length, 1);
      assert.equal(zip.entries[0].path, 'slot1.asd');
      assert.deepEqual(await zip.entries[0].extract(), r10Payload);

      // 2. Delete xsystem4/rance10 -> MUST NOT open a value cursor, MUST return exact deleted count (2),
      //    and MUST leave both rance10_2 (prefix sibling) and huge_other untouched!
      idb._stats.cursorVisitedKeys.length = 0;
      const deletedCount = await deleteSaveSlot('xsystem4/rance10', idb);
      assert.equal(deletedCount, 2);
      assert.equal(idb._stats.cursorVisitedKeys.length, 0, 'deleteSaveSlot must not scan via value cursor');

      const remaining = [...idb._dbs.get('/save').stores.get('FILE_DATA').records.keys()].sort();
      assert.deepEqual(remaining, [
        '/save/xsystem4/huge_other/quicksave.qsv',
        '/save/xsystem4/rance10_2/slot1.asd',
      ]);
    } finally {
      globalThis.IDBKeyRange = prevKeyRange;
    }
  });

  it('caches OPFS directory handles and uses fast Blob write / pipeTo(writable) paths', async () => {
    let dirLookupCount = 0;
    const writtenBlobs = [];
    const pipedPayloads = [];

    function makeDirHandle() {
      const subdirs = new Map();
      const files = new Map();
      return {
        async getDirectoryHandle(name) {
          dirLookupCount += 1;
          if (!subdirs.has(name)) subdirs.set(name, makeDirHandle());
          return subdirs.get(name);
        },
        async getFileHandle(name) {
          if (!files.has(name)) {
            files.set(name, {
              async createWritable() {
                const chunks = [];
                const ws = new WritableStream({
                  write(chunk) {
                    chunks.push(chunk);
                  },
                  close() {
                    pipedPayloads.push({ name, chunks });
                  },
                });
                ws.write = async (data) => {
                  writtenBlobs.push({ name, data });
                };
                ws.close = async () => {};
                return ws;
              },
            });
          }
          return files.get(name);
        },
      };
    }

    const rootDir = makeDirHandle();
    const dirCache = new Map();

    // Two files in the same nested directory share cached dir handles (only 2 lookups total, not 4!)
    const blob = new Blob([new Uint8Array([1, 2, 3])]);
    await writeFileToOpfs(rootDir, 'Data/Sub/a.dat', blob, { dirCache });
    await writeFileToOpfs(rootDir, 'Data/Sub/b.dat', new ReadableStream({
      start(c) {
        c.enqueue(new Uint8Array([4, 5]));
        c.close();
      },
    }), { dirCache });

    assert.equal(dirLookupCount, 2, 'dirCache must reuse Data and Data/Sub directory handles');
    assert.equal(writtenBlobs.length, 1);
    assert.equal(writtenBlobs[0].name, 'a.dat');
    assert.equal(writtenBlobs[0].data, blob, 'Blob source must be written directly via writable.write(blob)');
    assert.equal(pipedPayloads.length, 1);
    assert.equal(pipedPayloads[0].name, 'b.dat');
    assert.deepEqual(pipedPayloads[0].chunks[0], new Uint8Array([4, 5]));
  });

  it('detects Safari OPFS capability accurately and writes Blob, TypedArray, and ReadableStream via Dedicated Worker createSyncAccessHandle', async () => {
    const prevNavigator = Object.getOwnPropertyDescriptor(globalThis, 'navigator');
    const prevFileHandle = Object.getOwnPropertyDescriptor(globalThis, 'FileSystemFileHandle');
    const prevWorker = Object.getOwnPropertyDescriptor(globalThis, 'Worker');
    const prevCreateObjUrl = URL.createObjectURL;
    const prevRevokeObjUrl = URL.revokeObjectURL;

    const restore = (name, desc) => {
      if (desc) Object.defineProperty(globalThis, name, desc);
      else delete globalThis[name];
    };

    const setGlobal = (name, value) => {
      Object.defineProperty(globalThis, name, {
        value,
        configurable: true,
        writable: true,
      });
    };

    const revokedUrls = [];
    let workerSpawnCount = 0;
    let workerTerminatedCount = 0;

    // Compile and execute the real OPFS_SYNC_WORKER_CODE inside an in-process mock Worker
    class InProcessOpfsWorker {
      constructor(url) {
        workerSpawnCount += 1;
        this.url = url;
        this.onmessage = null;
        this.onerror = null;
        this.onmessageerror = null;
        this._self = {
          onmessage: null,
          postMessage: (data) => {
            queueMicrotask(() => this.onmessage?.({ data }));
          },
        };
        const fn = new Function('self', OPFS_SYNC_WORKER_CODE);
        fn(this._self);
      }
      postMessage(data) {
        queueMicrotask(() => this._self.onmessage?.({ data }));
      }
      terminate() {
        workerTerminatedCount += 1;
      }
    }

    const storedFiles = new Map();
    function makeSafariDirHandle({ asyncSyncAccess = false, allowSyncAccess = true } = {}) {
      const subdirs = new Map();
      const files = new Map();
      return {
        async getDirectoryHandle(name) {
          if (!subdirs.has(name)) {
            subdirs.set(name, makeSafariDirHandle({ asyncSyncAccess, allowSyncAccess }));
          }
          return subdirs.get(name);
        },
        async getFileHandle(name) {
          if (!files.has(name)) {
            const state = { bytes: new Uint8Array(0), flushed: false, closed: false };
            storedFiles.set(name, state);
            const handle = {};
            // Safari main thread has NO createWritable(); only createSyncAccessHandle() inside a Worker!
            if (allowSyncAccess) {
              handle.createSyncAccessHandle = async () => {
                const wrap = (v) => (asyncSyncAccess ? Promise.resolve(v) : v);
                return {
                  truncate(size) {
                    const next = new Uint8Array(size);
                    next.set(state.bytes.subarray(0, Math.min(size, state.bytes.length)));
                    state.bytes = next;
                    return wrap(undefined);
                  },
                  write(view, opts = {}) {
                    const at = opts.at || 0;
                    const src = new Uint8Array(view.buffer, view.byteOffset, view.byteLength);
                    // Simulate partial write to verify writeAll loop handles short writes cleanly
                    const toWrite = Math.min(src.byteLength, 3);
                    const end = at + toWrite;
                    if (end > state.bytes.length) {
                      const next = new Uint8Array(end);
                      next.set(state.bytes);
                      state.bytes = next;
                    }
                    state.bytes.set(src.subarray(0, toWrite), at);
                    return wrap(toWrite);
                  },
                  flush() {
                    state.flushed = true;
                    return wrap(undefined);
                  },
                  close() {
                    state.closed = true;
                    return wrap(undefined);
                  },
                };
              };
            }
            files.set(name, handle);
          }
          return files.get(name);
        },
      };
    }

    try {
      resetOpfsWorkerState();
      setGlobal('navigator', { storage: { getDirectory: async () => ({}) } });
      URL.createObjectURL = () => 'blob:alicehub-opfs-worker';
      URL.revokeObjectURL = (u) => revokedUrls.push(u);

      // 1. Chrome / Edge / Firefox: FileSystemFileHandle.prototype.createWritable exists
      class ChromeFileHandle {
        createWritable() {}
      }
      setGlobal('FileSystemFileHandle', ChromeFileHandle);
      setGlobal('Worker', undefined);
      assert.equal(hasMainThreadOpfsWritable(), true);
      assert.equal(isOpfsSupported(), true);

      // 2. Safari-like without Worker: NOT supported (must NOT falsely report true!)
      class SafariFileHandle {}
      setGlobal('FileSystemFileHandle', SafariFileHandle);
      setGlobal('Worker', undefined);
      assert.equal(hasMainThreadOpfsWritable(), false);
      assert.equal(isOpfsSupported(), false);

      // 3. Safari / iOS Safari with Dedicated Worker: supported via Worker createSyncAccessHandle
      setGlobal('Worker', InProcessOpfsWorker);
      assert.equal(hasMainThreadOpfsWritable(), false);
      assert.equal(isOpfsSupported(), true);

      // Test Safari 16.4+ synchronous access handle: Blob, sub-view Uint8Array, ReadableStream, and empty Blob
      const safariDir = makeSafariDirHandle({ asyncSyncAccess: false });
      const blobData = new Uint8Array([10, 20, 30, 40, 50, 60, 70]);
      await writeFileToOpfs(safariDir, 'Data/blob.dat', new Blob([blobData]));
      assert.deepEqual(storedFiles.get('blob.dat').bytes, blobData);
      assert.equal(storedFiles.get('blob.dat').flushed, true);
      assert.equal(storedFiles.get('blob.dat').closed, true);

      const backing = new Uint8Array([99, 1, 2, 3, 4, 5, 88]);
      const sliceView = backing.subarray(1, 6);
      await writeFileToOpfs(safariDir, 'Data/typed.dat', sliceView);
      assert.deepEqual(storedFiles.get('typed.dat').bytes, new Uint8Array([1, 2, 3, 4, 5]));
      assert.equal(backing.byteLength, 7, 'Caller backing ArrayBuffer must NOT be detached');

      await writeFileToOpfs(
        safariDir,
        'Data/stream.dat',
        new ReadableStream({
          start(c) {
            c.enqueue(new Uint8Array([11, 22, 33, 44]));
            c.enqueue(new Uint8Array([55, 66, 77]));
            c.close();
          },
        }),
      );
      assert.deepEqual(storedFiles.get('stream.dat').bytes, new Uint8Array([11, 22, 33, 44, 55, 66, 77]));
      assert.equal(storedFiles.get('stream.dat').flushed, true);
      assert.equal(storedFiles.get('stream.dat').closed, true);

      await writeFileToOpfs(safariDir, 'empty.dat', new Blob([]));
      assert.deepEqual(storedFiles.get('empty.dat').bytes, new Uint8Array(0));

      // Test Safari 15.2–16.3 async Promise-returning access handle
      const oldSafariDir = makeSafariDirHandle({ asyncSyncAccess: true });
      await writeFileToOpfs(oldSafariDir, 'legacy.dat', new Uint8Array([7, 8, 9, 10, 11]));
      assert.deepEqual(storedFiles.get('legacy.dat').bytes, new Uint8Array([7, 8, 9, 10, 11]));
      assert.equal(storedFiles.get('legacy.dat').closed, true);

      // Single reusable worker spawned and cleanly torn down + Blob URL revoked on closeOpfsWorker()
      assert.equal(workerSpawnCount, 1);
      closeOpfsWorker();
      assert.equal(workerTerminatedCount, 1);
      assert.deepEqual(revokedUrls, ['blob:alicehub-opfs-worker']);

      // 4. When worker reports missing createSyncAccessHandle, reject with OPFS_UNSUPPORTED and disable future OPFS attempts
      const unsupportedDir = makeSafariDirHandle({ allowSyncAccess: false });
      await assert.rejects(
        () => writeFileToOpfs(unsupportedDir, 'fail.dat', new Uint8Array([1, 2])),
        (err) => err?.code === 'OPFS_UNSUPPORTED',
      );
      assert.equal(isOpfsSupported(), false);
    } finally {
      resetOpfsWorkerState();
      restore('navigator', prevNavigator);
      restore('FileSystemFileHandle', prevFileHandle);
      restore('Worker', prevWorker);
      URL.createObjectURL = prevCreateObjUrl;
      URL.revokeObjectURL = prevRevokeObjUrl;
    }
  });

  it('guards closeOpfsWorker() via opfsWorkerActiveStreams while a Safari ReadableStream write is paused or aborting', async () => {
    const prevNavigator = Object.getOwnPropertyDescriptor(globalThis, 'navigator');
    const prevFileHandle = Object.getOwnPropertyDescriptor(globalThis, 'FileSystemFileHandle');
    const prevWorker = Object.getOwnPropertyDescriptor(globalThis, 'Worker');
    const prevCreateObjUrl = URL.createObjectURL;
    const prevRevokeObjUrl = URL.revokeObjectURL;

    const restore = (name, desc) => {
      if (desc) Object.defineProperty(globalThis, name, desc);
      else delete globalThis[name];
    };
    const setGlobal = (name, value) => {
      Object.defineProperty(globalThis, name, { value, configurable: true, writable: true });
    };

    let workerSpawnCount = 0;
    let workerTerminatedCount = 0;
    class InProcessOpfsWorker {
      constructor() {
        workerSpawnCount += 1;
        this.onmessage = null;
        this.onerror = null;
        this.onmessageerror = null;
        this._self = {
          onmessage: null,
          postMessage: (data) => queueMicrotask(() => this.onmessage?.({ data })),
        };
        new Function('self', OPFS_SYNC_WORKER_CODE)(this._self);
      }
      postMessage(data) {
        queueMicrotask(() => this._self.onmessage?.({ data }));
      }
      terminate() {
        workerTerminatedCount += 1;
      }
    }

    const storedFiles = new Map();
    function makeDir() {
      const subdirs = new Map();
      const files = new Map();
      return {
        async getDirectoryHandle(name) {
          if (!subdirs.has(name)) subdirs.set(name, makeDir());
          return subdirs.get(name);
        },
        async getFileHandle(name) {
          if (!files.has(name)) {
            const state = { bytes: new Uint8Array(0), flushed: false, closed: false };
            storedFiles.set(name, state);
            files.set(name, {
              async createSyncAccessHandle() {
                return {
                  truncate(size) {
                    const next = new Uint8Array(size);
                    next.set(state.bytes.subarray(0, Math.min(size, state.bytes.length)));
                    state.bytes = next;
                  },
                  write(view, opts = {}) {
                    const at = opts.at || 0;
                    const src = new Uint8Array(view.buffer, view.byteOffset, view.byteLength);
                    const end = at + src.byteLength;
                    if (end > state.bytes.length) {
                      const next = new Uint8Array(end);
                      next.set(state.bytes);
                      state.bytes = next;
                    }
                    state.bytes.set(src, at);
                    return src.byteLength;
                  },
                  flush() {
                    state.flushed = true;
                  },
                  close() {
                    state.closed = true;
                  },
                };
              },
            });
          }
          return files.get(name);
        },
      };
    }

    try {
      resetOpfsWorkerState();
      setGlobal('navigator', { storage: { getDirectory: async () => ({}) } });
      class SafariFileHandle {}
      setGlobal('FileSystemFileHandle', SafariFileHandle);
      setGlobal('Worker', InProcessOpfsWorker);
      URL.createObjectURL = () => 'blob:alicehub-opfs-stream-guard';
      URL.revokeObjectURL = () => {};

      const dir = makeDir();

      // 1. Stream pauses between chunks so opfsWorkerPending.size === 0 while worker handle is still open
      let releaseSecondChunk;
      let firstChunkConsumed;
      const firstChunkDone = new Promise((r) => { firstChunkConsumed = r; });
      let pulls = 0;
      const pausedStream = new ReadableStream({
        async pull(controller) {
          pulls += 1;
          if (pulls === 1) {
            controller.enqueue(new Uint8Array([1, 2, 3, 4]));
            return;
          }
          if (pulls === 2) {
            firstChunkConsumed();
            await new Promise((r) => { releaseSecondChunk = r; });
            controller.enqueue(new Uint8Array([5, 6, 7]));
            controller.close();
          }
        },
      });

      const writePromise = writeFileToOpfs(dir, 'Data/paused.afa', pausedStream);
      await firstChunkDone;
      // Drain microtasks so open + chunk 1 RPCs finish completely (opfsWorkerPending.size === 0)
      await new Promise((r) => setTimeout(r, 15));

      closeOpfsWorker();
      assert.equal(workerTerminatedCount, 0, 'closeOpfsWorker() must NOT kill worker while stream is active');

      releaseSecondChunk();
      await writePromise;
      assert.equal(workerSpawnCount, 1);
      assert.deepEqual(storedFiles.get('paused.afa').bytes, new Uint8Array([1, 2, 3, 4, 5, 6, 7]));
      assert.equal(storedFiles.get('paused.afa').flushed, true);
      assert.equal(storedFiles.get('paused.afa').closed, true);

      // After stream completes, closeOpfsWorker() tears down cleanly
      closeOpfsWorker();
      assert.equal(workerTerminatedCount, 1);

      // 2. Failing stream still decrements opfsWorkerActiveStreams in finally after abort completes
      let failPulls = 0;
      let releaseFail;
      let failPausedResolve;
      const failPaused = new Promise((r) => { failPausedResolve = r; });
      const failingStream = new ReadableStream({
        async pull(controller) {
          failPulls += 1;
          if (failPulls === 1) {
            controller.enqueue(new Uint8Array([9, 8]));
            return;
          }
          failPausedResolve();
          await new Promise((r) => { releaseFail = r; });
          throw new Error('network reset');
        },
      });

      const failPromise = writeFileToOpfs(dir, 'Data/broken.afa', failingStream);
      await failPaused;
      await new Promise((r) => setTimeout(r, 15));
      closeOpfsWorker();
      assert.equal(workerTerminatedCount, 1, 'closeOpfsWorker() must stay guarded before stream abort finishes');

      releaseFail();
      await assert.rejects(() => failPromise, /network reset/);
      assert.equal(storedFiles.get('broken.afa').closed, true);

      closeOpfsWorker();
      assert.equal(workerTerminatedCount, 2, 'closeOpfsWorker() must tear down once failed stream finishes abort');
    } finally {
      resetOpfsWorkerState();
      restore('navigator', prevNavigator);
      restore('FileSystemFileHandle', prevFileHandle);
      restore('Worker', prevWorker);
      URL.createObjectURL = prevCreateObjUrl;
      URL.revokeObjectURL = prevRevokeObjUrl;
    }
  });

  it('listOpfsGameFiles() and resolveGameFiles() traverse rootPrefix with create:false for wrapped OPFS games', async () => {
    const prevNavigator = Object.getOwnPropertyDescriptor(globalThis, 'navigator');
    const restore = (name, desc) => {
      if (desc) Object.defineProperty(globalThis, name, desc);
      else delete globalThis[name];
    };

    const dirCalls = [];
    function makeTree(spec) {
      return {
        kind: 'directory',
        async getDirectoryHandle(name, opts) {
          dirCalls.push({ name, create: opts?.create });
          const child = spec[name];
          if (!child || child.kind !== 'directory') {
            const err = new Error(`NotFoundError: ${name}`);
            err.name = 'NotFoundError';
            throw err;
          }
          return child;
        },
        async *entries() {
          for (const [k, v] of Object.entries(spec)) {
            yield [k, v];
          }
        },
      };
    }
    function makeFile(name, text) {
      const blob = new Blob([text]);
      return {
        kind: 'file',
        async getFile() {
          return blob;
        },
      };
    }

    const opfsRoot = makeTree({
      'alicehub-games': makeTree({
        'online-wrapped': makeTree({
          'README.txt': makeFile('README.txt', 'outside'),
          Sub: makeTree({
            GameRoot: makeTree({
              'AliceStart.ini': makeFile('AliceStart.ini', 'GameName = "Test"'),
              Data: makeTree({
                'cg.afa': makeFile('cg.afa', 'AFAH'),
              }),
            }),
          }),
        }),
      }),
    });

    try {
      Object.defineProperty(globalThis, 'navigator', {
        value: { storage: { getDirectory: async () => opfsRoot } },
        configurable: true,
        writable: true,
      });

      // Without rootPrefix, all files in the OPFS directory are returned
      const fullMap = await listOpfsGameFiles('online-wrapped');
      assert.deepEqual(
        [...fullMap.keys()].sort(),
        ['README.txt', 'Sub/GameRoot/AliceStart.ini', 'Sub/GameRoot/Data/cg.afa'],
      );

      // With rootPrefix, traverses via { create: false } and returns paths rooted inside Sub/GameRoot
      dirCalls.length = 0;
      const scopedMap = await listOpfsGameFiles('online-wrapped', '/Sub/GameRoot/');
      assert.deepEqual([...scopedMap.keys()].sort(), ['AliceStart.ini', 'Data/cg.afa']);
      assert.deepEqual(dirCalls, [
        { name: 'alicehub-games', create: false },
        { name: 'online-wrapped', create: false },
        { name: 'Sub', create: false },
        { name: 'GameRoot', create: false },
      ]);

      // resolveGameFiles() forwards game.rootPrefix for sourceType === 'opfs'
      const resolved = await resolveGameFiles({
        id: 'online:wrapped',
        sourceType: 'opfs',
        opfsDirName: 'online-wrapped',
        rootPrefix: 'Sub/GameRoot',
      });
      assert.deepEqual([...resolved.keys()].sort(), ['AliceStart.ini', 'Data/cg.afa']);

      // Missing prefix throws cleanly without creating directories
      await assert.rejects(
        () => listOpfsGameFiles('online-wrapped', 'Sub/Missing'),
        /NotFoundError/,
      );
    } finally {
      restore('navigator', prevNavigator);
    }
  });
});
