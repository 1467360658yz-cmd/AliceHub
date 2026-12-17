import { describe, it } from 'node:test';
import assert from 'node:assert/strict';

import { openIdbfsDb, listAllSaveSlots } from '../js/storage.js';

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

  function makeStoreHandle(storeDef) {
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
      openCursor() {
        const entries = [...storeDef.records.entries()];
        let i = 0;
        const req = {};
        const step = () => {
          if (i >= entries.length) {
            req.result = null;
            req.onsuccess?.();
            return;
          }
          const [key, value] = entries[i++];
          req.result = {
            key,
            value,
            continue: () => queueMicrotask(step),
          };
          req.onsuccess?.();
        };
        queueMicrotask(step);
        return req;
      },
    };
  }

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
        return makeStoreHandle(storeDef);
      },
      transaction(storeName) {
        const storeDef = def.stores.get(storeName);
        if (!storeDef) throw new Error(`Missing store ${storeName}`);
        const tx = {
          objectStore: () => makeStoreHandle(storeDef),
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
            objectStore: (s) => makeStoreHandle(def.stores.get(s)),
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

  it('repairs an existing v21 FILE_DATA store missing the timestamp index while preserving all saves and keeping version 21', async () => {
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

    const slots = await listAllSaveSlots(idb);
    assert.equal(slots.length, 1);
    assert.equal(slots[0].saveKey, 'xsystem4/rance10');
    assert.equal(slots[0].fileCount, 1);
    assert.equal(slots[0].totalBytes, 4);

    // Must remain at version 21 (so Emscripten IDBFS.open('/save', 21) never throws VersionError)
    // and now have the `timestamp` index + preserved record.
    const repaired = idb._dbs.get('/save');
    assert.equal(repaired.version, 21);
    const fileStore = repaired.stores.get('FILE_DATA');
    assert.deepEqual(fileStore.indexes.get('timestamp'), { keyPath: 'timestamp', unique: false });
    const preserved = fileStore.records.get('/save/xsystem4/rance10/slot1.asd');
    assert.deepEqual(preserved.contents, legacyPayload);
  });
});
