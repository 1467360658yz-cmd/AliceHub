import { describe, it } from 'node:test';
import assert from 'node:assert/strict';

import {
  clearRance10Uid,
  clearRance10UidBoundCache,
  generateAndWriteRance10Uid,
  generateRandomRance10Uid,
  isLaunchConfigContent,
  isRance10GameRecord,
  normalizeRance10UidInput,
  parseRance10UidFiles,
  RANCE10_BOUND_FILE,
  RANCE10_UID_FILE,
  readRance10UidState,
  writeRance10Uid,
} from '../js/rance10_uid.js';
import { writeSaveSlotFile } from '../js/storage.js';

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
    open(name, version) {
      const req = { result: null, error: null, transaction: null, onupgradeneeded: null, onsuccess: null, onerror: null };
      queueMicrotask(() => {
        let def = dbs.get(name);
        let needsUpgrade = false;
        if (!def) {
          def = { version: version ?? 1, stores: new Map() };
          dbs.set(name, def);
          needsUpgrade = true;
        } else if (version !== undefined && version > def.version) {
          def.version = version;
          needsUpgrade = true;
        }
        req.result = makeDbHandle(def);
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
  };
}

describe('Rance 10 MOD UID Manager', () => {
  it('normalizes raw digits and DKuid-prefixed inputs', () => {
    assert.equal(normalizeRance10UidInput('123456789012'), '123456789012');
    assert.equal(normalizeRance10UidInput('  DKuid: 908491234567 \r\n'), '908491234567');
    assert.equal(normalizeRance10UidInput('dkuid:42'), '42');
    assert.equal(normalizeRance10UidInput(''), null);
    assert.equal(normalizeRance10UidInput('DKuid:'), null);
    assert.equal(normalizeRance10UidInput('123abc'), null);
    assert.equal(normalizeRance10UidInput('1'.repeat(33)), null);
    assert.equal(normalizeRance10UidInput('1'.repeat(32)), '1'.repeat(32));
  });

  it('generates 12-digit UID matching SceneTitle@Run formula', () => {
    const dt = new Date(2026, 2, 5, 8, 30, 0); // March 5, 08:30 -> month+10=13, day+10=15, hour+10=18
    assert.equal(generateRandomRance10Uid(dt, [3, 7, 9]), '307491315189');
    const generated = generateRandomRance10Uid();
    assert.match(generated, /^\d0\d49\d{7}$/);
    assert.equal(generated.length, 12);
  });

  it('parses BOM/CRLF files and detects System 4 launch configs', () => {
    const normal = parseRance10UidFiles('\uFEFFDKuid:102491213145\r\n', 'bound:102491213145\r\n');
    assert.equal(normal.uid, '102491213145');
    assert.equal(normal.boundUid, '102491213145');
    assert.equal(normal.isBoundLocally, true);
    assert.equal(normal.isLaunchConfigConflict, false);
    assert.equal(normal.isMalformed, false);

    const launchCfg = '\uFEFFCodeName = "Rance10.ain"\r\nGameName = "Rance 10"\r\n';
    assert.equal(isLaunchConfigContent(launchCfg), true);
    assert.equal(isLaunchConfigContent('DKuid:123456\nCodeName = "foo"'), false);

    const conflict = parseRance10UidFiles(launchCfg, null);
    assert.equal(conflict.isLaunchConfigConflict, true);
    assert.equal(conflict.hasUid, false);
    assert.equal(conflict.isMalformed, false);

    const malformed = parseRance10UidFiles('not-a-uid', null);
    assert.equal(malformed.isMalformed, true);
    assert.equal(malformed.isLaunchConfigConflict, false);
  });

  it('matches only Rance 10 System 4 games', () => {
    assert.equal(isRance10GameRecord({ engine: 'xsystem4', title: 'Rance 10' }, null), true);
    assert.equal(isRance10GameRecord({ engine: 'xsystem4', title: '兰斯10 日不落' }, null), true);
    assert.equal(isRance10GameRecord({ engine: 'xsystem4', title: 'Custom' }, 'rance10'), true);
    assert.equal(isRance10GameRecord({ engine: 'xsystem4', title: 'Rance 03' }, 'rance03'), false);
    assert.equal(isRance10GameRecord({ engine: 'xsystem35', title: 'Rance 10' }, 'rance10'), false);
  });

  it('performs full IDBFS CRUD and preserves launch-config conflict protection', async () => {
    const idb = createFakeIndexedDB();
    const saveKey = 'rance10_test_slot';
    const enc = new TextEncoder();

    const empty = await readRance10UidState(saveKey, idb);
    assert.equal(empty.hasUid, false);
    assert.equal(empty.hasBound, false);

    // Write initial UID and simulate bound cache
    const written = await writeRance10Uid(saveKey, 'DKuid:111222333444', idb);
    assert.equal(written.uid, '111222333444');
    assert.equal(written.isBoundLocally, false);

    await writeSaveSlotFile(saveKey, RANCE10_BOUND_FILE, enc.encode('bound:111222333444'), Date.now(), idb);
    const bound = await readRance10UidState(saveKey, idb);
    assert.equal(bound.isBoundLocally, true);

    // Reset bind cache keeps UID
    const afterResetBind = await clearRance10UidBoundCache(saveKey, idb);
    assert.equal(afterResetBind.uid, '111222333444');
    assert.equal(afterResetBind.hasBoundFile, false);

    // Changing UID clears stale bind cache
    await writeSaveSlotFile(saveKey, RANCE10_BOUND_FILE, enc.encode('bound:111222333444'), Date.now(), idb);
    const generated = await generateAndWriteRance10Uid(saveKey, new Date(2026, 0, 2, 3), [5, 6, 7], idb);
    assert.equal(generated.uid, '506491112137');
    assert.equal(generated.hasBoundFile, false);

    // Clear removes both files
    await writeSaveSlotFile(saveKey, RANCE10_BOUND_FILE, enc.encode('bound:506491112137'), Date.now(), idb);
    const cleared = await clearRance10Uid(saveKey, idb);
    assert.equal(cleared.hasUidFile, false);
    assert.equal(cleared.hasBoundFile, false);

    // Launch-config conflict protection refuses overwrite & clear
    const launchBytes = enc.encode('CodeName = "Rance10.ain"\r\n');
    await writeSaveSlotFile(saveKey, RANCE10_UID_FILE, launchBytes, Date.now(), idb);
    const conflictState = await readRance10UidState(saveKey, idb);
    assert.equal(conflictState.isLaunchConfigConflict, true);

    await assert.rejects(() => writeRance10Uid(saveKey, '999888777666', idb), (err) => err?.code === 'conflict');
    await assert.rejects(() => clearRance10Uid(saveKey, idb), (err) => err?.code === 'conflict');

    const stillProtected = await readRance10UidState(saveKey, idb);
    assert.equal(stillProtected.isLaunchConfigConflict, true);
  });
});
