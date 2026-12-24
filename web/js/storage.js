/**
 * AliceHub Web Player — Browser Storage Layer
 *  1. IndexedDB (`alicehub-web-library-v1`) for game library metadata + FileSystemDirectoryHandle persistence
 *  2. OPFS (`alicehub-games/<id>/...`) for streaming ZIP / webkitdirectory persistence
 *  3. In-memory session fallback when OPFS is unavailable
 *  4. Emscripten IDBFS (`/save` DB, `FILE_DATA` store) direct Save Manager inspection / ZIP export / ZIP import / delete
 */

import { shouldSkipEntry } from './detect.js';
import { createZip, openZip, sanitizeZipPath } from './zip.js';

export const LIBRARY_DB_NAME = 'alicehub-web-library-v1';
export const LIBRARY_DB_VERSION = 1;
export const LIBRARY_STORE_NAME = 'games';

export const IDBFS_DB_NAME = '/save';
export const IDBFS_DB_VERSION = 21;
export const IDBFS_STORE_NAME = 'FILE_DATA';

const S_IFMT = 0o170000;
const S_IFDIR = 0o040000;
const S_IFREG = 0o100000;
const MODE_DIR = S_IFDIR | 0o777;
const MODE_FILE = S_IFREG | 0o666;

const OPFS_ROOT_DIR = 'alicehub-games';

// In-memory store for session-only games (browsers without OPFS)
const sessionFileStore = new Map(); // gameId -> Map<relPath, File | Blob>

export function setSessionFiles(id, fileMap) {
  sessionFileStore.set(id, fileMap);
}

export function getSessionFiles(id) {
  return sessionFileStore.get(id) || null;
}

export function deleteSessionFiles(id) {
  sessionFileStore.delete(id);
}

/* ==========================================================================
   IndexedDB — Library Store
   ========================================================================== */

let libraryDbPromise = null;

function openLibraryDb() {
  if (libraryDbPromise) return libraryDbPromise;
  const p = new Promise((resolve, reject) => {
    if (typeof indexedDB === 'undefined') {
      reject(new Error('IndexedDB is not available in this browser'));
      return;
    }
    const req = indexedDB.open(LIBRARY_DB_NAME, LIBRARY_DB_VERSION);
    req.onupgradeneeded = () => {
      const db = req.result;
      if (!db.objectStoreNames.contains(LIBRARY_STORE_NAME)) {
        db.createObjectStore(LIBRARY_STORE_NAME, { keyPath: 'id' });
      }
    };
    req.onsuccess = () => {
      const db = req.result;
      db.onversionchange = () => {
        if (libraryDbPromise === p) libraryDbPromise = null;
        db.close();
      };
      db.onclose = () => {
        if (libraryDbPromise === p) libraryDbPromise = null;
      };
      resolve(db);
    };
    req.onerror = () => {
      if (libraryDbPromise === p) libraryDbPromise = null;
      reject(req.error || new Error('Failed to open library database'));
    };
    req.onblocked = () => {
      if (libraryDbPromise === p) libraryDbPromise = null;
      reject(new Error('Library database open blocked by another tab'));
    };
  });
  libraryDbPromise = p;
  p.catch(() => {
    if (libraryDbPromise === p) libraryDbPromise = null;
  });
  return p;
}

function idbReq(request) {
  return new Promise((resolve, reject) => {
    request.onsuccess = () => resolve(request.result);
    request.onerror = () => reject(request.error || new Error('IndexedDB request failed'));
  });
}

function idbTxDone(tx) {
  return new Promise((resolve, reject) => {
    tx.oncomplete = () => resolve();
    tx.onerror = () => reject(tx.error || new Error('IndexedDB transaction failed'));
    tx.onabort = () => reject(tx.error || new Error('IndexedDB transaction aborted'));
  });
}

export async function listLibraryGames() {
  const db = await openLibraryDb();
  const tx = db.transaction(LIBRARY_STORE_NAME, 'readonly');
  const rows = await idbReq(tx.objectStore(LIBRARY_STORE_NAME).getAll());
  return rows.sort((a, b) => (b.lastPlayedAt || b.addedAt || 0) - (a.lastPlayedAt || a.addedAt || 0));
}

export async function getLibraryGame(id) {
  const db = await openLibraryDb();
  const tx = db.transaction(LIBRARY_STORE_NAME, 'readonly');
  return (await idbReq(tx.objectStore(LIBRARY_STORE_NAME).get(id))) || null;
}

export async function saveLibraryGame(record) {
  const db = await openLibraryDb();
  const tx = db.transaction(LIBRARY_STORE_NAME, 'readwrite');
  tx.objectStore(LIBRARY_STORE_NAME).put(record);
  await idbTxDone(tx);
  return record;
}

export async function removeLibraryGame(id) {
  const existing = await getLibraryGame(id).catch(() => null);
  if (existing?.sourceType === 'opfs' && existing.opfsDirName) {
    await deleteOpfsGame(existing.opfsDirName).catch(() => {});
  }
  deleteSessionFiles(id);
  const db = await openLibraryDb();
  const tx = db.transaction(LIBRARY_STORE_NAME, 'readwrite');
  tx.objectStore(LIBRARY_STORE_NAME).delete(id);
  await idbTxDone(tx);
}

/* ==========================================================================
   OPFS (Origin Private File System) Helpers
   ========================================================================== */

/**
 * Lightweight Dedicated Worker script for Safari / iOS Safari OPFS writes.
 * Safari exposes `navigator.storage.getDirectory()` on the main thread, but does
 * not implement `FileSystemFileHandle.prototype.createWritable()` on the main
 * thread — only `createSyncAccessHandle()` inside a Dedicated Worker.
 * All access handle calls use `await` so both Safari 15.2–16.3 (async) and
 * Safari 16.4+ / WHATWG standard (sync) implementations work seamlessly.
 */
export const OPFS_SYNC_WORKER_CODE = `
const openHandles = new Map();

async function writeAll(access, view, startOffset) {
  let offset = startOffset;
  let pos = 0;
  while (pos < view.byteLength) {
    const written = await access.write(view.subarray(pos), { at: offset });
    if (!(written > 0)) {
      throw new Error('OPFS sync access handle wrote 0 bytes');
    }
    pos += written;
    offset += written;
  }
  return offset;
}

function assertSyncAccessHandle(fileHandle) {
  if (!fileHandle || typeof fileHandle.createSyncAccessHandle !== 'function') {
    const err = new TypeError('OPFS createSyncAccessHandle is not available in worker');
    err.code = 'OPFS_UNSUPPORTED';
    throw err;
  }
}

self.onmessage = async (ev) => {
  const msg = ev.data || {};
  const { reqId, op, streamId } = msg;
  try {
    if (op === 'writeBlob') {
      const { fileHandle, blob } = msg;
      assertSyncAccessHandle(fileHandle);
      const access = await fileHandle.createSyncAccessHandle();
      try {
        await access.truncate(0);
        const CHUNK = 4 * 1024 * 1024;
        let offset = 0;
        const size = blob ? blob.size : 0;
        while (offset < size) {
          const buf = await blob.slice(offset, Math.min(size, offset + CHUNK)).arrayBuffer();
          const u8 = new Uint8Array(buf);
          if (u8.byteLength > 0) {
            offset = await writeAll(access, u8, offset);
          } else {
            break;
          }
        }
        await access.flush();
      } finally {
        await access.close();
      }
      self.postMessage({ reqId, ok: true });
      return;
    }

    if (op === 'writeBuffer') {
      const { fileHandle, buffer } = msg;
      assertSyncAccessHandle(fileHandle);
      const access = await fileHandle.createSyncAccessHandle();
      try {
        await access.truncate(0);
        const u8 = new Uint8Array(buffer);
        if (u8.byteLength > 0) {
          await writeAll(access, u8, 0);
        }
        await access.flush();
      } finally {
        await access.close();
      }
      self.postMessage({ reqId, ok: true });
      return;
    }

    if (op === 'open') {
      const { fileHandle } = msg;
      assertSyncAccessHandle(fileHandle);
      const access = await fileHandle.createSyncAccessHandle();
      try {
        await access.truncate(0);
      } catch (e) {
        try {
          await access.close();
        } catch {}
        throw e;
      }
      openHandles.set(streamId, { access, offset: 0 });
      self.postMessage({ reqId, ok: true });
      return;
    }

    if (op === 'chunk') {
      const entry = openHandles.get(streamId);
      if (!entry) throw new Error('OPFS stream handle not open');
      const u8 = new Uint8Array(msg.buffer);
      if (u8.byteLength > 0) {
        entry.offset = await writeAll(entry.access, u8, entry.offset);
      }
      self.postMessage({ reqId, ok: true });
      return;
    }

    if (op === 'close') {
      const entry = openHandles.get(streamId);
      if (entry) {
        openHandles.delete(streamId);
        try {
          await entry.access.flush();
        } finally {
          await entry.access.close();
        }
      }
      self.postMessage({ reqId, ok: true });
      return;
    }

    if (op === 'abort') {
      const entry = openHandles.get(streamId);
      if (entry) {
        openHandles.delete(streamId);
        try {
          await entry.access.truncate(0);
        } catch {}
        try {
          await entry.access.close();
        } catch {}
      }
      self.postMessage({ reqId, ok: true });
      return;
    }

    throw new Error('Unknown OPFS worker op: ' + String(op));
  } catch (err) {
    self.postMessage({
      reqId,
      ok: false,
      name: err?.name || 'Error',
      message: err?.message || String(err),
      code: err?.code || null,
    });
  }
};
`;

let opfsWorker = null;
let opfsWorkerUrl = null;
let opfsWorkerUnavailable = false;
let opfsWorkerReqSeq = 1;
let opfsWorkerStreamSeq = 1;
let opfsWorkerActiveStreams = 0;
const opfsWorkerPending = new Map();

function teardownOpfsWorker(err = null) {
  const worker = opfsWorker;
  const url = opfsWorkerUrl;
  opfsWorker = null;
  opfsWorkerUrl = null;
  if (worker) {
    try {
      worker.onmessage = null;
      worker.onerror = null;
      worker.onmessageerror = null;
      worker.terminate?.();
    } catch {
      // ignore
    }
  }
  if (url && typeof URL?.revokeObjectURL === 'function') {
    try {
      URL.revokeObjectURL(url);
    } catch {
      // ignore
    }
  }
  if (opfsWorkerPending.size > 0) {
    const failure = err || new Error('OPFS worker terminated');
    const entries = Array.from(opfsWorkerPending.values());
    opfsWorkerPending.clear();
    for (const item of entries) {
      item.reject(failure);
    }
  }
}

export function closeOpfsWorker() {
  // Never kill the shared OPFS worker while concurrent online downloads or chunk cache puts are active
  if (opfsWorkerPending.size > 0 || opfsWorkerActiveStreams > 0) return;
  teardownOpfsWorker();
}

export function resetOpfsWorkerState() {
  teardownOpfsWorker();
  opfsWorkerActiveStreams = 0;
  opfsWorkerUnavailable = false;
}

function hasOpfsDirectoryApi() {
  return (
    typeof navigator !== 'undefined' &&
    typeof navigator.storage?.getDirectory === 'function'
  );
}

export function hasMainThreadOpfsWritable() {
  return (
    typeof FileSystemFileHandle !== 'undefined' &&
    typeof FileSystemFileHandle.prototype?.createWritable === 'function'
  );
}

function hasWorkerOpfsFallback() {
  return (
    !opfsWorkerUnavailable &&
    typeof FileSystemFileHandle !== 'undefined' &&
    typeof Worker === 'function' &&
    typeof Blob === 'function' &&
    typeof URL?.createObjectURL === 'function'
  );
}

export function isOpfsSupported() {
  if (!hasOpfsDirectoryApi()) return false;
  return hasMainThreadOpfsWritable() || hasWorkerOpfsFallback();
}

function getOpfsSyncWorker() {
  if (opfsWorker) return opfsWorker;
  if (
    opfsWorkerUnavailable ||
    typeof Worker !== 'function' ||
    typeof Blob !== 'function' ||
    typeof URL?.createObjectURL !== 'function'
  ) {
    const err = new TypeError('OPFS worker fallback is unavailable');
    err.code = 'OPFS_UNSUPPORTED';
    throw err;
  }
  const blob = new Blob([OPFS_SYNC_WORKER_CODE], { type: 'application/javascript' });
  const url = URL.createObjectURL(blob);
  let worker;
  try {
    worker = new Worker(url);
  } catch (err) {
    if (typeof URL?.revokeObjectURL === 'function') {
      try {
        URL.revokeObjectURL(url);
      } catch {
        // ignore
      }
    }
    opfsWorkerUnavailable = true;
    const wrapped = new Error(err?.message || 'Failed to start OPFS worker');
    wrapped.code = 'OPFS_UNSUPPORTED';
    wrapped.cause = err;
    throw wrapped;
  }
  opfsWorker = worker;
  opfsWorkerUrl = url;
  worker.onmessage = (ev) => {
    const data = ev?.data || {};
    const pending = opfsWorkerPending.get(data.reqId);
    if (!pending) return;
    opfsWorkerPending.delete(data.reqId);
    if (data.ok) {
      pending.resolve(data);
    } else {
      const err = new Error(data.message || 'OPFS worker write failed');
      if (data.name) err.name = data.name;
      if (data.code) err.code = data.code;
      if (data.code === 'OPFS_UNSUPPORTED') {
        opfsWorkerUnavailable = true;
      }
      pending.reject(err);
    }
  };
  worker.onerror = (ev) => {
    opfsWorkerUnavailable = true;
    const err = new Error(ev?.message || 'OPFS worker execution failed');
    err.code = 'OPFS_UNSUPPORTED';
    teardownOpfsWorker(err);
  };
  worker.onmessageerror = () => {
    const err = new Error('OPFS worker message deserialization failed');
    err.code = 'OPFS_UNSUPPORTED';
    teardownOpfsWorker(err);
  };
  return worker;
}

function callOpfsWorker(payload, transfer = undefined) {
  const worker = getOpfsSyncWorker();
  const reqId = opfsWorkerReqSeq++;
  return new Promise((resolve, reject) => {
    opfsWorkerPending.set(reqId, { resolve, reject });
    try {
      if (transfer && transfer.length > 0) {
        worker.postMessage({ ...payload, reqId }, transfer);
      } else {
        worker.postMessage({ ...payload, reqId });
      }
    } catch (err) {
      opfsWorkerPending.delete(reqId);
      reject(err);
    }
  });
}

async function writeFileHandleViaWorker(fileHandle, source) {
  if (typeof Blob !== 'undefined' && source instanceof Blob) {
    await callOpfsWorker({ op: 'writeBlob', fileHandle, blob: source });
    return;
  }
  if (source instanceof Uint8Array || ArrayBuffer.isView(source)) {
    const copy = source.buffer.slice(source.byteOffset, source.byteOffset + source.byteLength);
    await callOpfsWorker({ op: 'writeBuffer', fileHandle, buffer: copy }, [copy]);
    return;
  }
  if (source instanceof ArrayBuffer) {
    const copy = source.slice(0);
    await callOpfsWorker({ op: 'writeBuffer', fileHandle, buffer: copy }, [copy]);
    return;
  }
  if (source && (typeof source.getReader === 'function' || typeof source.stream === 'function')) {
    const streamId = opfsWorkerStreamSeq++;
    const reader = typeof source.getReader === 'function' ? source.getReader() : source.stream().getReader();
    let opened = false;
    opfsWorkerActiveStreams += 1;
    try {
      await callOpfsWorker({ op: 'open', streamId, fileHandle });
      opened = true;
      while (true) {
        const { value, done } = await reader.read();
        if (done) break;
        if (!value || value.byteLength === 0) continue;
        const buf = ArrayBuffer.isView(value)
          ? value.buffer.slice(value.byteOffset, value.byteOffset + value.byteLength)
          : value instanceof ArrayBuffer
            ? value.slice(0)
            : null;
        if (!buf) throw new TypeError('Unsupported OPFS stream chunk type');
        await callOpfsWorker({ op: 'chunk', streamId, buffer: buf }, [buf]);
      }
      await callOpfsWorker({ op: 'close', streamId });
      opened = false;
    } catch (err) {
      await reader.cancel().catch(() => {});
      if (opened) {
        await callOpfsWorker({ op: 'abort', streamId }).catch(() => {});
      }
      throw err;
    } finally {
      opfsWorkerActiveStreams = Math.max(0, opfsWorkerActiveStreams - 1);
      try {
        reader.releaseLock();
      } catch {
        // ignore
      }
    }
    return;
  }
  throw new TypeError('Unsupported OPFS write source');
}

async function getOpfsGamesRoot(create = true) {
  const root = await navigator.storage.getDirectory();
  return root.getDirectoryHandle(OPFS_ROOT_DIR, { create });
}

export async function getOpfsGameDir(opfsDirName, create = true) {
  const gamesRoot = await getOpfsGamesRoot(create);
  return gamesRoot.getDirectoryHandle(opfsDirName, { create });
}

async function resolveOpfsSubdir(gameDirHandle, parts, dirCache) {
  let dir = gameDirHandle;
  let pathKey = '';
  for (const seg of parts) {
    pathKey = pathKey ? `${pathKey}/${seg}` : seg;
    if (dirCache) {
      let pending = dirCache.get(pathKey);
      if (!pending) {
        const parentDir = dir;
        pending = parentDir.getDirectoryHandle(seg, { create: true });
        dirCache.set(pathKey, pending);
        pending.catch(() => {
          if (dirCache.get(pathKey) === pending) dirCache.delete(pathKey);
        });
      }
      dir = await pending;
    } else {
      dir = await dir.getDirectoryHandle(seg, { create: true });
    }
  }
  return dir;
}

/**
 * Stream a ReadableStream<Uint8Array>, Blob/File, or Uint8Array directly into OPFS
 * without buffering multi-GB files in RAM.
 * Uses main-thread `createWritable()` on Chromium/Firefox and automatically falls
 * back to a Dedicated Worker `createSyncAccessHandle()` writer on Safari / iOS Safari.
 */
export async function writeFileToOpfs(gameDirHandle, relPath, source, options = {}) {
  const clean = sanitizeZipPath(relPath);
  if (!clean) throw new Error(`Invalid relative path: ${relPath}`);
  const parts = clean.split('/');
  const fileName = parts.pop();

  const dir = await resolveOpfsSubdir(gameDirHandle, parts, options?.dirCache || null);
  const fileHandle = await dir.getFileHandle(fileName, { create: true });

  if (typeof fileHandle.createWritable !== 'function') {
    await writeFileHandleViaWorker(fileHandle, source);
    return;
  }

  const writable = await fileHandle.createWritable();

  // Fast path: stream directly into WritableStream via native pipeTo() with backpressure
  if (source && typeof source.pipeTo === 'function' && typeof writable.getWriter === 'function') {
    await source.pipeTo(writable);
    return;
  }

  try {
    if (source && typeof source.getReader === 'function') {
      const reader = source.getReader();
      try {
        while (true) {
          const { value, done } = await reader.read();
          if (done) break;
          if (value && value.byteLength > 0) {
            await writable.write(value);
          }
        }
      } finally {
        reader.releaseLock();
      }
    } else if (typeof Blob !== 'undefined' && source instanceof Blob) {
      // Fast path: let browser copy Blob/File directly without JS chunk-pumping
      await writable.write(source);
    } else if (source && typeof source.stream === 'function') {
      if (typeof writable.getWriter === 'function') {
        await source.stream().pipeTo(writable);
        return;
      }
      const reader = source.stream().getReader();
      try {
        while (true) {
          const { value, done } = await reader.read();
          if (done) break;
          if (value && value.byteLength > 0) {
            await writable.write(value);
          }
        }
      } finally {
        reader.releaseLock();
      }
    } else if (source instanceof Uint8Array || ArrayBuffer.isView(source) || source instanceof ArrayBuffer) {
      await writable.write(source);
    } else {
      throw new TypeError('Unsupported OPFS write source');
    }
    await writable.close();
  } catch (err) {
    await writable.abort?.().catch(() => {});
    throw err;
  }
}

export async function listOpfsGameFiles(opfsDirName, rootPrefix = '') {
  let targetDir = await getOpfsGameDir(opfsDirName, false);
  if (rootPrefix) {
    for (const seg of rootPrefix.split('/').filter(Boolean)) {
      targetDir = await targetDir.getDirectoryHandle(seg, { create: false });
    }
  }
  const files = new Map();
  await collectHandleRecursive(targetDir, '', files, false);
  return files;
}

export async function deleteOpfsGame(opfsDirName) {
  if (!hasOpfsDirectoryApi() || !opfsDirName) return;
  try {
    const gamesRoot = await getOpfsGamesRoot(false);
    await gamesRoot.removeEntry(opfsDirName, { recursive: true });
  } catch {
    // ignore NotFoundError
  }
}

/* ==========================================================================
   FileSystemDirectoryHandle Helpers
   ========================================================================== */

export async function ensureDirectoryPermission(dirHandle, { request = true } = {}) {
  if (!dirHandle) return false;
  if (typeof dirHandle.queryPermission !== 'function') return true;
  const opts = { mode: 'read' };
  const status = await dirHandle.queryPermission(opts);
  if (status === 'granted') return true;
  if (!request || typeof dirHandle.requestPermission !== 'function') return false;
  const next = await dirHandle.requestPermission(opts);
  return next === 'granted';
}

async function collectHandleRecursive(dirHandle, prefix, outMap, applySkip = true) {
  for await (const [name, handle] of dirHandle.entries()) {
    const isDir = handle.kind === 'directory';
    if (applySkip && shouldSkipEntry(name, isDir)) continue;
    const relPath = prefix ? `${prefix}/${name}` : name;
    if (isDir) {
      await collectHandleRecursive(handle, relPath, outMap, applySkip);
    } else if (handle.kind === 'file') {
      const file = await handle.getFile();
      outMap.set(relPath, file);
    }
  }
}

export async function collectFilesFromDirectoryHandle(dirHandle, rootPrefix = '') {
  let targetDir = dirHandle;
  if (rootPrefix) {
    for (const seg of rootPrefix.split('/').filter(Boolean)) {
      targetDir = await targetDir.getDirectoryHandle(seg, { create: false });
    }
  }
  const files = new Map();
  await collectHandleRecursive(targetDir, '', files, true);
  return files;
}

/**
 * Scan a FileSystemDirectoryHandle into lightweight detection entries (with lazy readBytes).
 */
export async function scanDirectoryHandleEntries(dirHandle) {
  const list = [];
  async function walk(handle, prefix) {
    for await (const [name, child] of handle.entries()) {
      const isDir = child.kind === 'directory';
      if (shouldSkipEntry(name, isDir)) continue;
      const relPath = prefix ? `${prefix}/${name}` : name;
      if (isDir) {
        await walk(child, relPath);
      } else if (child.kind === 'file') {
        const file = await child.getFile();
        list.push({
          path: relPath,
          size: file.size,
          file,
          readBytes: async (maxBytes = 256 * 1024) => {
            const buf = await file.slice(0, maxBytes).arrayBuffer();
            return new Uint8Array(buf);
          },
        });
      }
    }
  }
  await walk(dirHandle, '');
  return list;
}

/**
 * Resolve all mountable files (Map<relPath, File | Blob>) for a stored library game.
 */
export async function resolveGameFiles(game) {
  if (!game) throw new Error('Invalid game entry');
  if (game.sourceType === 'handle') {
    if (!game.dirHandle) {
      throw new Error('Directory handle missing');
    }
    const granted = await ensureDirectoryPermission(game.dirHandle, { request: true });
    if (!granted) {
      const err = new Error('Permission denied');
      err.code = 'PERMISSION_DENIED';
      throw err;
    }
    return collectFilesFromDirectoryHandle(game.dirHandle, game.rootPrefix || '');
  }
  if (game.sourceType === 'opfs') {
    return listOpfsGameFiles(game.opfsDirName, game.rootPrefix || '');
  }
  if (game.sourceType === 'session') {
    const files = getSessionFiles(game.id);
    if (!files) {
      const err = new Error('Session expired');
      err.code = 'SESSION_EXPIRED';
      throw err;
    }
    return files;
  }
  throw new Error(`Unknown sourceType: ${game.sourceType}`);
}

/* ==========================================================================
   Emscripten IDBFS Save Manager (`/save` DB -> `FILE_DATA` object store)
   ========================================================================== */

const IDBFS_TIMESTAMP_INDEX = 'timestamp';

function idbfsHasTimestampIndex(db) {
  if (!db.objectStoreNames.contains(IDBFS_STORE_NAME)) return false;
  const tx = db.transaction(IDBFS_STORE_NAME, 'readonly');
  const store = tx.objectStore(IDBFS_STORE_NAME);
  return store.indexNames.contains(IDBFS_TIMESTAMP_INDEX);
}

// Keep the writer for the whole lifetime of the mounted snapshot, including its
// final flush. Save Manager mutations use the same non-blocking per-slot lock.
const localWriters = new Set();

export async function acquireSaveWriter(saveKey, locks = globalThis.navigator?.locks) {
  const key = sanitizeZipPath(saveKey);
  if (!key) throw new Error('Invalid save key');
  const busy = () => Object.assign(new Error('This save is in use by another session'), { code: 'SAVE_BUSY' });
  if (!locks?.request) {
    // HTTP origins without Web Locks still get per-game IDBFS isolation.
    if (localWriters.has(key)) throw busy();
    localWriters.add(key);
    return () => localWriters.delete(key);
  }
  return new Promise((resolve, reject) => {
    const finished = locks.request(`alicehub:/save/${key}`, { ifAvailable: true }, (lock) => {
      if (!lock) throw busy();
      return new Promise((release) => resolve(() => {
        release();
        return finished;
      }));
    }).catch(reject);
  });
}

async function withSaveWriter(saveKey, operation) {
  const release = await acquireSaveWriter(saveKey);
  try {
    return await operation();
  } finally {
    await release();
  }
}

function openOrCreateIdbfsVersion(idb, version) {
  return new Promise((resolve, reject) => {
    const req = idb.open(IDBFS_DB_NAME, version);
    let blocked = false;
    req.onblocked = () => {
      blocked = true;
      reject(new Error('Close other AliceHub tabs and retry the save database upgrade'));
    };
    req.onupgradeneeded = () => {
      if (blocked) {
        req.transaction.abort();
        return;
      }
      const db = req.result;
      const store = db.objectStoreNames.contains(IDBFS_STORE_NAME)
        ? req.transaction.objectStore(IDBFS_STORE_NAME)
        : db.createObjectStore(IDBFS_STORE_NAME);
      if (!store.indexNames.contains(IDBFS_TIMESTAMP_INDEX)) {
        store.createIndex(IDBFS_TIMESTAMP_INDEX, IDBFS_TIMESTAMP_INDEX, { unique: false });
      }
    };
    req.onsuccess = () => {
      const db = req.result;
      if (blocked) return db.close();
      db.onversionchange = () => db.close();
      resolve(db);
    };
    req.onerror = () => reject(req.error || new Error('Failed to initialize IDBFS store'));
  });
}

export async function openIdbfsDb(idb = globalThis.indexedDB) {
  if (!idb) throw new Error('IndexedDB is unavailable');

  // Probe existing DB without version first to avoid VersionError if Emscripten uses a newer schema.
  const existing = await new Promise((resolve, reject) => {
    const req = idb.open(IDBFS_DB_NAME);
    req.onsuccess = () => {
      const db = req.result;
      db.onversionchange = () => db.close();
      resolve(db);
    };
    req.onerror = () => reject(req.error || new Error('Failed to open IDBFS database'));
  });

  if (existing.objectStoreNames.contains(IDBFS_STORE_NAME) && idbfsHasTimestampIndex(existing)) {
    return existing;
  }

  // IndexedDB version changes are atomic, even if the tab closes or index creation
  // fails. Never delete /save. The runtime shares this connection with Emscripten
  // so a repaired v21 database can safely advance beyond its hard-coded version.
  const nextVersion = Math.max(existing.version + 1, IDBFS_DB_VERSION);
  existing.close();
  return openOrCreateIdbfsVersion(idb, nextVersion);
}

// Emscripten 7.0.5 reconciles whole directory snapshots, deleting everything
// absent locally. Restrict both snapshots to this game and its parent directories.
// Keep the native /save schema and IDBFS serialization for existing saves.
export function mountGameSaves(FS, idbfs, db, saveKey) {
  const key = sanitizeZipPath(saveKey);
  if (!key || key !== saveKey) throw new Error('Invalid save key');
  const root = `/save/${key}`;
  function scope(set) {
    for (const path of set.entries.keys()) {
      if (path !== root && !path.startsWith(root + '/') && !root.startsWith(path + '/')) {
        set.entries.delete(path);
      }
    }
    return set;
  }

  // Seed IDBFS's per-module connection cache to bypass its fixed open('/save', 21).
  idbfs.dbs.set(IDBFS_DB_NAME, db);
  FS.mount({
    mount: idbfs.mount,
    syncfs(mount, populate, done) {
      idbfs.getLocalSet(mount, (err, local) => {
        if (err) return done(err);
        idbfs.getRemoteSet(mount, (err, remote) => {
          if (err) return done(err);
          scope(remote);
          scope(local);
          if (populate) {
            // Legacy stores can contain files without their directory records.
            // Reconstruct only absent parents, then persist them on the next flush.
            try {
              for (const path of remote.entries.keys()) {
                const parent = path.slice(0, path.lastIndexOf('/'));
                if (parent !== IDBFS_DB_NAME && !remote.entries.has(parent)) FS.mkdirTree(parent);
              }
            } catch (err) {
              return done(err);
            }
          }
          if (populate) idbfs.reconcile(remote, local, done);
          else idbfs.reconcile(local, remote, done);
        });
      });
    },
  }, {}, IDBFS_DB_NAME);
}

// Keep backups outside IDBFS, which removes entries that are absent in MEMFS.
// Publishing one record is atomic: quota errors leave the last backup intact.
export async function accessSaveBackup(idb, saveKey, bytes = null) {
  const req = idb.open('alicehub-web-save-backups', 1);
  req.onupgradeneeded = () => req.result.createObjectStore('backups');
  const db = await idbReq(req);
  try {
    if (bytes) {
      const tx = db.transaction('backups', 'readwrite');
      tx.objectStore('backups').put(bytes, saveKey);
      await idbTxDone(tx);
    }
    const tx = db.transaction('backups', 'readonly');
    const saved = await idbReq(tx.objectStore('backups').get(saveKey));
    if (bytes && (saved?.length !== bytes.length || !bytes.every((b, i) => b === saved[i]))) {
      throw new Error('Save backup verification failed');
    }
    return saved || null;
  } finally {
    db.close();
  }
}

// The running engine may be ahead of IndexedDB, especially after a failed flush.
export function exportLiveSaveZip(FS, saveKey) {
  const entries = [];
  const root = `/save/${saveKey}`;
  function walk(dir) {
    for (const name of FS.readdir(dir)) {
      if (name === '.' || name === '..') continue;
      const path = `${dir}/${name}`;
      const stat = FS.lstat(path);
      if (FS.isDir(stat.mode)) walk(path);
      else if (FS.isFile(stat.mode)) {
        entries.push({ name: path.slice(root.length + 1), data: FS.readFile(path), mtime: stat.mtime });
      }
    }
  }
  walk(root);
  return entries.length ? createZip(entries) : null;
}

export function parseSaveRecordPath(fullKey) {
  const key = String(fullKey || '');
  if (!key.startsWith('/save/')) return null;
  const rest = key.slice('/save/'.length);
  if (!rest) return null;

  // xsystem4/.launch-entries/<gameId>/<hash>/<relPath>
  const launchEntryMatch = rest.match(/^(xsystem4\/\.launch-entries\/[^/]+\/[^/]+)\/(.+)$/);
  if (launchEntryMatch) {
    const saveKey = launchEntryMatch[1];
    const parts = saveKey.split('/');
    return {
      saveKey,
      engine: 'xsystem4',
      gameId: parts[2],
      relPath: launchEntryMatch[2],
    };
  }

  // <engine>/<gameId>/<relPath>
  const stdMatch = rest.match(/^((xsystem4|xsystem35|system3)\/[^/]+)\/(.+)$/);
  if (stdMatch) {
    const saveKey = stdMatch[1];
    const parts = saveKey.split('/');
    return {
      saveKey,
      engine: stdMatch[2],
      gameId: parts[1],
      relPath: stdMatch[3],
    };
  }

  // Fallback for custom save trees under /save/<slot>/<file>
  const parts = rest.split('/').filter(Boolean);
  if (parts.length < 2) return null;
  return {
    saveKey: parts[0],
    engine: 'unknown',
    gameId: parts[0],
    relPath: parts.slice(1).join('/'),
  };
}

function isRegularIdbfsEntry(val) {
  if (!val || typeof val !== 'object') return false;
  if (typeof val.mode === 'number') {
    return (val.mode & S_IFMT) === S_IFREG;
  }
  return val.contents instanceof Uint8Array || ArrayBuffer.isView(val.contents);
}

/**
 * List all populated save slots in Emscripten's IDBFS (`/save` DB).
 */
export async function listAllSaveSlots(idb = globalThis.indexedDB) {
  const db = await openIdbfsDb(idb);
  try {
    const tx = db.transaction(IDBFS_STORE_NAME, 'readonly');
    const store = tx.objectStore(IDBFS_STORE_NAME);
    const groups = new Map();

    await new Promise((resolve, reject) => {
      const req = store.openCursor();
      req.onsuccess = () => {
        const cursor = req.result;
        if (!cursor) {
          resolve();
          return;
        }
        const key = String(cursor.key);
        const val = cursor.value;
        if (isRegularIdbfsEntry(val)) {
          const parsed = parseSaveRecordPath(key);
          if (parsed) {
            const size = val.contents ? val.contents.byteLength : 0;
            const ts = val.timestamp instanceof Date ? val.timestamp.getTime() : Number(val.timestamp) || 0;
            let group = groups.get(parsed.saveKey);
            if (!group) {
              group = {
                saveKey: parsed.saveKey,
                engine: parsed.engine,
                gameId: parsed.gameId,
                files: [],
                fileCount: 0,
                totalBytes: 0,
                lastModified: 0,
              };
              groups.set(parsed.saveKey, group);
            }
            group.files.push({
              key,
              relPath: parsed.relPath,
              size,
              timestamp: ts,
            });
            group.fileCount += 1;
            group.totalBytes += size;
            if (ts > group.lastModified) group.lastModified = ts;
          }
        }
        cursor.continue();
      };
      req.onerror = () => reject(req.error || new Error('Failed to iterate IDBFS saves'));
    });

    return Array.from(groups.values()).sort((a, b) => b.lastModified - a.lastModified);
  } finally {
    db.close();
  }
}

/**
 * Export all files under `/save/<saveKey>/...` into a Uint8Array ZIP archive.
 */
export async function exportSaveSlotZip(saveKey, idb = globalThis.indexedDB) {
  const cleanKey = sanitizeZipPath(saveKey);
  if (!cleanKey) throw new Error(`Invalid saveKey: ${saveKey}`);
  const prefix = `/save/${cleanKey}/`;

  const db = await openIdbfsDb(idb);
  try {
    const tx = db.transaction(IDBFS_STORE_NAME, 'readonly');
    const store = tx.objectStore(IDBFS_STORE_NAME);
    const zipEntries = [];

    const prefixRange =
      typeof globalThis.IDBKeyRange?.bound === 'function'
        ? globalThis.IDBKeyRange.bound(prefix, `${prefix}\uffff`)
        : undefined;

    await new Promise((resolve, reject) => {
      const req = prefixRange ? store.openCursor(prefixRange) : store.openCursor();
      req.onsuccess = () => {
        const cursor = req.result;
        if (!cursor) {
          resolve();
          return;
        }
        const key = String(cursor.key);
        const val = cursor.value;
        if (key.startsWith(prefix) && isRegularIdbfsEntry(val)) {
          const relPath = key.slice(prefix.length);
          const bytes =
            val.contents instanceof Uint8Array
              ? val.contents
              : val.contents
                ? new Uint8Array(val.contents)
                : new Uint8Array(0);
          zipEntries.push({
            name: relPath,
            data: bytes,
            mtime: val.timestamp instanceof Date ? val.timestamp : new Date(),
          });
        }
        cursor.continue();
      };
      req.onerror = () => reject(req.error || new Error('Failed to read IDBFS saves'));
    });

    if (zipEntries.length === 0) return null;
    return createZip(zipEntries);
  } finally {
    db.close();
  }
}

/**
 * Import a ZIP archive directly into `/save/<saveKey>/...` inside Emscripten's IDBFS.
 * Returns { count, totalBytes }.
 */
export async function importSaveZipToSlot(
  saveKey,
  zipBlobOrBytes,
  idb = globalThis.indexedDB,
  options = {},
) {
  return withSaveWriter(saveKey, () => writeSaveZip(saveKey, zipBlobOrBytes, idb, options));
}

async function writeSaveZip(saveKey, zipBlobOrBytes, idb, {
  stripSaveDataWrapper = true, clearExisting = false, beforeWrite, afterWrite,
}) {
  const cleanKey = sanitizeZipPath(saveKey);
  if (!cleanKey) throw new Error(`Invalid saveKey: ${saveKey}`);

  const { entries } = await openZip(zipBlobOrBytes, { strictPaths: clearExisting });
  // Internal backups must round-trip every file, including hidden engine state.
  const filtered = clearExisting ? entries : entries.filter(({ path }) => {
    if (/^\.alicehub_quicksave\/slot_\d+\.(?:ahqs|meta\.json|png)$/.test(path)) return true;
    return !path.startsWith('__MACOSX/') && !path.split('/').some((s) => s.startsWith('.'));
  });
  if (filtered.length === 0) {
    throw new Error('ZIP archive contains no save files');
  }

  // Strip a single common SaveData / SaveDataDSR wrapper folder if all entries sit inside it
  let stripPrefix = '';
  if (stripSaveDataWrapper) {
    const topSegments = new Set(filtered.map((e) => (e.path.includes('/') ? e.path.split('/')[0] : '')));
    if (topSegments.size === 1) {
      const onlyTop = Array.from(topSegments)[0];
      if (onlyTop && /^savedata/i.test(onlyTop)) {
        stripPrefix = `${onlyTop}/`;
      }
    }
  }

  const extracted = [];
  let totalBytes = 0;
  for (const entry of filtered) {
    const relPath = stripPrefix && entry.path.startsWith(stripPrefix)
      ? entry.path.slice(stripPrefix.length)
      : entry.path;
    const safeRel = sanitizeZipPath(relPath);
    if (!safeRel) throw new Error('Invalid save file path');
    const contents = await entry.extract();
    totalBytes += contents.byteLength;
    extracted.push({ relPath: safeRel, contents });
  }

  if (extracted.length === 0) {
    throw new Error('ZIP archive contains no valid save paths');
  }

  // Validate the entire archive before replacing the backup or changing the slot.
  await beforeWrite?.();
  const db = await openIdbfsDb(idb);
  try {
    const tx = db.transaction(IDBFS_STORE_NAME, 'readwrite');
    const txDone = idbTxDone(tx);
    const store = tx.objectStore(IDBFS_STORE_NAME);
    const now = new Date();
    const createdDirs = new Set();

    const ensureDirsForPath = (fullPath) => {
      const segs = fullPath.split('/').filter(Boolean);
      segs.pop(); // drop filename
      let cur = '';
      for (const seg of segs) {
        cur += `/${seg}`;
        if (!createdDirs.has(cur)) {
          createdDirs.add(cur);
          store.put({ timestamp: now, mode: MODE_DIR }, cur);
        }
      }
    };

    const writeAllEntries = () => {
      // Always ensure /save and /save/<saveKey> parent chain exist
      ensureDirsForPath(`/save/${cleanKey}/_placeholder`);

      for (const item of extracted) {
        const fullPath = `/save/${cleanKey}/${item.relPath}`;
        ensureDirsForPath(fullPath);
        store.put(
          {
            timestamp: now,
            mode: MODE_FILE,
            contents: item.contents,
          },
          fullPath,
        );
      }
    };

    // Optionally clear existing slot records atomically inside the same readwrite tx
    // without yielding a microtask between delete and put (preventing IndexedDB auto-commit).
    if (clearExisting) {
      const exact = `/save/${cleanKey}`;
      const prefix = `${exact}/`;
      const range =
        typeof globalThis.IDBKeyRange?.bound === 'function'
          ? globalThis.IDBKeyRange.bound(exact, `${prefix}\uffff`)
          : undefined;
      if (range && typeof store.delete === 'function') {
        store.delete(exact);
        store.delete(globalThis.IDBKeyRange.bound(prefix, `${prefix}\uffff`));
        writeAllEntries();
      } else {
        await new Promise((resolve, reject) => {
          const req = range ? store.openCursor(range) : store.openCursor();
          req.onsuccess = () => {
            try {
              const cursor = req.result;
              if (!cursor) {
                writeAllEntries();
                resolve();
                return;
              }
              const k = String(cursor.key);
              if (k === exact || k.startsWith(prefix)) {
                if (typeof cursor.delete === 'function') {
                  cursor.delete();
                } else if (typeof store.delete === 'function') {
                  store.delete(cursor.key);
                }
              }
              cursor.continue();
            } catch (err) {
              reject(err);
            }
          };
          req.onerror = () => reject(req.error || new Error('Failed clearing existing save slot'));
        });
      }
    } else {
      writeAllEntries();
    }

    await txDone;
    await afterWrite?.();
    return { count: extracted.length, totalBytes };
  } finally {
    db.close();
  }
}

/**
 * Read all files belonging to a save slot as { relPath, bytes, timestampMs } array (for WebDAV sync).
 */
export async function readSaveSlotFiles(saveKey, idb = globalThis.indexedDB) {
  const cleanKey = sanitizeZipPath(saveKey);
  if (!cleanKey) throw new Error(`Invalid saveKey: ${saveKey}`);
  const prefix = `/save/${cleanKey}/`;
  const db = await openIdbfsDb(idb);
  try {
    const tx = db.transaction(IDBFS_STORE_NAME, 'readonly');
    const store = tx.objectStore(IDBFS_STORE_NAME);
    const out = [];
    const prefixRange =
      typeof globalThis.IDBKeyRange?.bound === 'function'
        ? globalThis.IDBKeyRange.bound(prefix, `${prefix}\uffff`)
        : undefined;
    await new Promise((resolve, reject) => {
      const req = prefixRange ? store.openCursor(prefixRange) : store.openCursor();
      req.onsuccess = () => {
        const cursor = req.result;
        if (!cursor) {
          resolve();
          return;
        }
        const key = String(cursor.key);
        const val = cursor.value;
        if (key.startsWith(prefix) && isRegularIdbfsEntry(val)) {
          const relPath = key.slice(prefix.length);
          const bytes =
            val.contents instanceof Uint8Array
              ? new Uint8Array(val.contents)
              : val.contents
                ? new Uint8Array(val.contents)
                : new Uint8Array(0);
          const ts = val.timestamp instanceof Date ? val.timestamp.getTime() : Number(val.timestamp) || 0;
          out.push({ relPath, bytes, timestampMs: ts });
        }
        cursor.continue();
      };
      req.onerror = () => reject(req.error || new Error('Failed to read IDBFS save files'));
    });
    return out;
  } finally {
    db.close();
  }
}

/**
 * Write a single file directly into `/save/<saveKey>/<relPath>` inside Emscripten IDBFS.
 */
export async function writeSaveSlotFile(saveKey, relPath, bytes, timestampMs = Date.now(), idb = globalThis.indexedDB) {
  const cleanKey = sanitizeZipPath(saveKey);
  const safeRel = sanitizeZipPath(relPath);
  if (!cleanKey || !safeRel) throw new Error('Invalid save file path');
  return withSaveWriter(cleanKey, async () => {
    const db = await openIdbfsDb(idb);
    try {
      const tx = db.transaction(IDBFS_STORE_NAME, 'readwrite');
      const txDone = idbTxDone(tx);
      const store = tx.objectStore(IDBFS_STORE_NAME);
      const ts = new Date(timestampMs || Date.now());
      const fullPath = `/save/${cleanKey}/${safeRel}`;
      const segs = fullPath.split('/').filter(Boolean);
      segs.pop();
      let cur = '';
      for (const seg of segs) {
        cur += `/${seg}`;
        store.put({ timestamp: ts, mode: MODE_DIR }, cur);
      }
      const payload = bytes instanceof Uint8Array ? bytes : new Uint8Array(bytes);
      store.put({ timestamp: ts, mode: MODE_FILE, contents: payload }, fullPath);
      await txDone;
    } finally {
      db.close();
    }
  });
}

/**
 * Delete a single file `/save/<saveKey>/<relPath>` inside Emscripten IDBFS.
 */
export async function deleteSaveSlotFile(saveKey, relPath, idb = globalThis.indexedDB) {
  const cleanKey = sanitizeZipPath(saveKey);
  const safeRel = sanitizeZipPath(relPath);
  if (!cleanKey || !safeRel) throw new Error('Invalid save file path');
  return withSaveWriter(cleanKey, async () => {
    const db = await openIdbfsDb(idb);
    try {
      const tx = db.transaction(IDBFS_STORE_NAME, 'readwrite');
      const txDone = idbTxDone(tx);
      const store = tx.objectStore(IDBFS_STORE_NAME);
      store.delete(`/save/${cleanKey}/${safeRel}`);
      await txDone;
    } finally {
      db.close();
    }
  });
}

/**
 * Delete all IDBFS records belonging to `/save/<saveKey>`.
 * Returns count of removed records.
 */
export async function deleteSaveSlot(saveKey, idb = globalThis.indexedDB) {
  return withSaveWriter(saveKey, () => removeSaveRecords(saveKey, idb));
}

async function removeSaveRecords(saveKey, idb) {
  const cleanKey = sanitizeZipPath(saveKey);
  if (!cleanKey) throw new Error(`Invalid saveKey: ${saveKey}`);
  const exact = `/save/${cleanKey}`;
  const prefix = `${exact}/`;

  const db = await openIdbfsDb(idb);
  try {
    const tx = db.transaction(IDBFS_STORE_NAME, 'readwrite');
    const txDone = idbTxDone(tx);
    const store = tx.objectStore(IDBFS_STORE_NAME);
    const prefixRange =
      typeof globalThis.IDBKeyRange?.bound === 'function'
        ? globalThis.IDBKeyRange.bound(prefix, `${prefix}\uffff`)
        : null;
    let deleted = 0;

    if (prefixRange && typeof store.delete === 'function' && typeof store.count === 'function') {
      // Queue counts + range deletes synchronously in FIFO order on the same transaction
      // so zero record values are deserialized and the transaction never auto-commits mid-op.
      const exactCountReq = store.count(exact);
      const prefixCountReq = store.count(prefixRange);
      store.delete(exact);
      store.delete(prefixRange);
      const [exactCount, prefixCount] = await Promise.all([
        idbReq(exactCountReq),
        idbReq(prefixCountReq),
        txDone,
      ]);
      deleted = (Number(exactCount) || 0) + (Number(prefixCount) || 0);
      return deleted;
    }

    if (typeof store.openKeyCursor === 'function') {
      // Key-only cursor fallback: never deserializes multi-MB file payloads.
      const exactRange =
        prefixRange && typeof globalThis.IDBKeyRange?.bound === 'function'
          ? globalThis.IDBKeyRange.bound(exact, `${prefix}\uffff`)
          : undefined;
      await new Promise((resolve, reject) => {
        const req = exactRange ? store.openKeyCursor(exactRange) : store.openKeyCursor();
        req.onsuccess = () => {
          const cursor = req.result;
          if (!cursor) {
            resolve();
            return;
          }
          const key = String(cursor.key);
          if (key === exact || key.startsWith(prefix)) {
            if (typeof store.delete === 'function') {
              store.delete(cursor.key);
            } else if (typeof cursor.delete === 'function') {
              cursor.delete();
            }
            deleted += 1;
          }
          cursor.continue();
        };
        req.onerror = () => reject(req.error || new Error('Failed to delete IDBFS saves'));
      });
      await txDone;
      return deleted;
    }

    await new Promise((resolve, reject) => {
      const req = prefixRange ? store.openCursor(globalThis.IDBKeyRange.bound(exact, `${prefix}\uffff`)) : store.openCursor();
      req.onsuccess = () => {
        const cursor = req.result;
        if (!cursor) {
          resolve();
          return;
        }
        const key = String(cursor.key);
        if (key === exact || key.startsWith(prefix)) {
          cursor.delete();
          deleted += 1;
        }
        cursor.continue();
      };
      req.onerror = () => reject(req.error || new Error('Failed to delete IDBFS saves'));
    });

    await txDone;
    return deleted;
  } finally {
    db.close();
  }
}
