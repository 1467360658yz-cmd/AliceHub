/**
 * AliceHub Web Player — HTTP Range Streaming File & Persistent OPFS Chunk Cache
 *
 * Implements the `{ size, name, slice(start, end) -> { arrayBuffer() }, arrayBuffer() }`
 * contract expected by BOTH `lazyfs.js` (Asyncify VFS) and `zip.js` (`openZip()`),
 * backed by:
 *   1. Persistent bounded OPFS chunk cache (`alicehub-remote-cache/`) with LRU eviction
 *      (falls back gracefully to bounded RAM LRU when OPFS is unavailable).
 *   2. HTTP `Range: bytes=...` + `If-Range` with in-flight deduplication and retries.
 *   3. Zero-copy sub-range slicing (`createRemoteSubRangeFile`) for Method-0 STORE `.zip`
 *      archives (e.g. 3.51 GiB Rance 10 All-Series MOD) with zero extraction.
 */

import { isOpfsSupported, writeFileToOpfs } from './storage.js';
import { openZip, sanitizeZipPath } from './zip.js';

export const DEFAULT_REMOTE_CHUNK_SIZE = 256 * 1024; // 256 KiB for random-access .afa/.ald
export const MOVIE_REMOTE_CHUNK_SIZE = 1024 * 1024; // 1 MiB for sequential .apeg movies
export const DEFAULT_REMOTE_CACHE_BYTES = 512 * 1024 * 1024; // 512 MiB persistent OPFS chunk cap

const OPFS_REMOTE_CACHE_DIR = 'alicehub-remote-cache';
const LRU_INDEX_FILE = '_lru.json';
const MAX_FETCH_ATTEMPTS = 3;

function sanitizeCacheKey(key) {
  return String(key || '')
    .replace(/[^a-zA-Z0-9._-]/g, '_')
    .slice(0, 120);
}

/**
 * Bounded persistent chunk cache stored in OPFS (or bounded RAM fallback).
 */
export function createPersistentChunkStore({
  maxBytes = DEFAULT_REMOTE_CACHE_BYTES,
  useOpfs = undefined,
} = {}) {
  let limitBytes = Math.max(8 * 1024 * 1024, Number(maxBytes) || DEFAULT_REMOTE_CACHE_BYTES);
  const opfsEnabled = useOpfs !== undefined ? Boolean(useOpfs) : isOpfsSupported();

  // In-memory LRU index: key -> { size, lastUsed }
  const index = new Map();
  const memFallback = new Map(); // Only populated when !opfsEnabled
  let totalBytes = 0;
  let opfsDirPromise = null;
  let indexLoaded = false;
  let indexFlushTimer = null;
  let hits = 0;
  let misses = 0;

  async function getCacheDir() {
    if (!opfsEnabled) return null;
    if (!opfsDirPromise) {
      opfsDirPromise = (async () => {
        const root = await navigator.storage.getDirectory();
        return root.getDirectoryHandle(OPFS_REMOTE_CACHE_DIR, { create: true });
      })().catch(() => {
        opfsDirPromise = null;
        return null;
      });
    }
    return opfsDirPromise;
  }

  async function ensureIndexLoaded() {
    if (indexLoaded) return;
    indexLoaded = true;
    const dir = await getCacheDir();
    if (!dir) return;
    try {
      const fh = await dir.getFileHandle(LRU_INDEX_FILE);
      const file = await fh.getFile();
      const parsed = JSON.parse(await file.text());
      if (parsed && Array.isArray(parsed.entries)) {
        for (const item of parsed.entries) {
          if (item && typeof item.k === 'string' && typeof item.s === 'number' && item.s > 0) {
            index.set(item.k, { size: item.s, lastUsed: Number(item.t) || 0 });
            totalBytes += item.s;
          }
        }
        return;
      }
    } catch {
      // No saved index yet; reconstruct lazily from directory entries
    }
    try {
      for await (const [name, handle] of dir.entries()) {
        if (name === LRU_INDEX_FILE || handle.kind !== 'file') continue;
        try {
          const f = await handle.getFile();
          if (f.size > 0) {
            index.set(name, { size: f.size, lastUsed: f.lastModified || Date.now() });
            totalBytes += f.size;
          }
        } catch {
          // ignore unreadable chunk
        }
      }
    } catch {
      // ignore
    }
  }

  function scheduleIndexFlush() {
    if (!opfsEnabled || indexFlushTimer !== null) return;
    indexFlushTimer = setTimeout(() => {
      indexFlushTimer = null;
      flushIndexNow().catch(() => {});
    }, 2000);
  }

  async function flushIndexNow() {
    const dir = await getCacheDir();
    if (!dir) return;
    const entries = [];
    for (const [k, v] of index.entries()) {
      entries.push({ k, s: v.size, t: v.lastUsed });
    }
    const payload = new TextEncoder().encode(JSON.stringify({ v: 1, entries }));
    try {
      await writeFileToOpfs(dir, LRU_INDEX_FILE, payload);
    } catch {
      // ignore non-critical index write error
    }
  }

  async function evictIfNeeded() {
    if (totalBytes <= limitBytes) return;
    const dir = await getCacheDir();
    // Map iterates in insertion/MRU-refreshed order: oldest first
    while (totalBytes > limitBytes && index.size > 1) {
      const oldestKey = index.keys().next().value;
      const meta = index.get(oldestKey);
      index.delete(oldestKey);
      totalBytes = Math.max(0, totalBytes - (meta?.size || 0));
      if (!opfsEnabled) {
        memFallback.delete(oldestKey);
      } else if (dir) {
        try {
          await dir.removeEntry(oldestKey);
        } catch {
          // already gone
        }
      }
    }
    scheduleIndexFlush();
  }

  async function get(rawKey) {
    await ensureIndexLoaded();
    const key = sanitizeCacheKey(rawKey);
    if (!opfsEnabled) {
      const bytes = memFallback.get(key);
      if (!bytes) {
        misses += 1;
        return null;
      }
      const meta = index.get(key);
      if (meta) {
        index.delete(key);
        meta.lastUsed = Date.now();
        index.set(key, meta);
      }
      hits += 1;
      return bytes;
    }

    const dir = await getCacheDir();
    if (!dir) {
      misses += 1;
      return null;
    }
    try {
      const fh = await dir.getFileHandle(key);
      const file = await fh.getFile();
      const ab = await file.arrayBuffer();
      const bytes = new Uint8Array(ab);
      const existing = index.get(key);
      if (existing) {
        index.delete(key);
        existing.lastUsed = Date.now();
        existing.size = bytes.byteLength;
        index.set(key, existing);
      } else {
        index.set(key, { size: bytes.byteLength, lastUsed: Date.now() });
        totalBytes += bytes.byteLength;
      }
      hits += 1;
      return bytes;
    } catch {
      if (index.has(key)) {
        totalBytes = Math.max(0, totalBytes - (index.get(key)?.size || 0));
        index.delete(key);
      }
      misses += 1;
      return null;
    }
  }

  async function put(rawKey, bytes) {
    if (!(bytes instanceof Uint8Array) || bytes.byteLength === 0) return;
    await ensureIndexLoaded();
    const key = sanitizeCacheKey(rawKey);
    const prev = index.get(key);
    if (prev) {
      totalBytes = Math.max(0, totalBytes - prev.size);
      index.delete(key);
    }

    if (!opfsEnabled) {
      const cap = Math.min(limitBytes, 64 * 1024 * 1024); // Cap pure-RAM fallback at 64 MiB
      limitBytes = cap;
      memFallback.set(key, bytes);
      index.set(key, { size: bytes.byteLength, lastUsed: Date.now() });
      totalBytes += bytes.byteLength;
      await evictIfNeeded();
      return;
    }

    const dir = await getCacheDir();
    if (!dir) return;
    try {
      await writeFileToOpfs(dir, key, bytes);
      index.set(key, { size: bytes.byteLength, lastUsed: Date.now() });
      totalBytes += bytes.byteLength;
      await evictIfNeeded();
      scheduleIndexFlush();
    } catch {
      // Ignore quota/write failure; Range reads still succeed without persistent cache
    }
  }

  async function clear() {
    if (indexFlushTimer !== null) {
      clearTimeout(indexFlushTimer);
      indexFlushTimer = null;
    }
    index.clear();
    memFallback.clear();
    totalBytes = 0;
    hits = 0;
    misses = 0;
    indexLoaded = true;
    if (opfsEnabled) {
      try {
        const root = await navigator.storage.getDirectory();
        await root.removeEntry(OPFS_REMOTE_CACHE_DIR, { recursive: true });
      } catch {
        // ignore if absent
      }
      opfsDirPromise = null;
    }
  }

  async function getStats() {
    await ensureIndexLoaded();
    return {
      entries: index.size,
      totalBytes,
      maxBytes: limitBytes,
      hits,
      misses,
      opfs: opfsEnabled,
    };
  }

  function setMaxBytes(nextBytes) {
    limitBytes = Math.max(8 * 1024 * 1024, Number(nextBytes) || DEFAULT_REMOTE_CACHE_BYTES);
    evictIfNeeded().catch(() => {});
  }

  return {
    get,
    put,
    clear,
    getStats,
    setMaxBytes,
  };
}

function sleep(ms) {
  return new Promise((resolve) => setTimeout(resolve, ms));
}

function fnv1a64Hex(input) {
  const bytes = new TextEncoder().encode(String(input || ''));
  let hash = 0xcbf29ce484222325n;
  const prime = 0x100000001b3n;
  const mask = 0xffffffffffffffffn;
  for (let i = 0; i < bytes.length; i++) {
    hash ^= BigInt(bytes[i]);
    hash = (hash * prime) & mask;
  }
  return hash.toString(16).padStart(16, '0');
}

/**
 * Create a Blob/File-compatible HTTP Range streaming object backed by chunk caching.
 */
export function createRemoteRangeFile({
  url,
  size,
  name = '',
  sha256 = '',
  etag = '',
  chunkSize = DEFAULT_REMOTE_CHUNK_SIZE,
  chunkStore = null,
  fetchFn = globalThis.fetch?.bind(globalThis),
  onNetworkActivity = null,
  onBytesFetched = null,
} = {}) {
  const fileSize = Math.max(0, Number(size) || 0);
  const cSize = Math.max(16 * 1024, Number(chunkSize) || DEFAULT_REMOTE_CHUNK_SIZE);
  const keyPrefix = sha256
    ? sha256.slice(0, 16).toLowerCase()
    : `u_${fnv1a64Hex(`${String(url || name)}\0${fileSize}`)}`;
  const inFlight = new Map(); // chunkIdx -> Promise<Uint8Array>
  let activeEtag = etag || '';
  let fetchedBytes = 0;

  async function fetchRangeBytes(start, endExclusive) {
    if (typeof fetchFn !== 'function') {
      throw new Error('Fetch API unavailable');
    }
    const wantLen = endExclusive - start;
    if (wantLen <= 0) return new Uint8Array(0);
    const rangeHeader = `bytes=${start}-${endExclusive - 1}`;

    let lastErr = null;
    onNetworkActivity?.(1);
    try {
      for (let attempt = 0; attempt < MAX_FETCH_ATTEMPTS; attempt++) {
        try {
          const headers = { Range: rangeHeader };
          if (activeEtag) headers['If-Range'] = activeEtag;
          const res = await fetchFn(url, {
            method: 'GET',
            mode: 'cors',
            headers,
          });

          if (res.status === 206) {
            const respEtag = res.headers?.get?.('etag');
            if (respEtag && !activeEtag) activeEtag = respEtag;
            const ab = await res.arrayBuffer();
            const u8 = new Uint8Array(ab);
            if (u8.byteLength === wantLen) {
              fetchedBytes += u8.byteLength;
              onBytesFetched?.(u8.byteLength);
              return u8;
            }
            if (u8.byteLength > wantLen) {
              const sliced = u8.subarray(0, wantLen);
              fetchedBytes += sliced.byteLength;
              onBytesFetched?.(sliced.byteLength);
              return sliced;
            }
            throw new Error(`Short 206 range response (${u8.byteLength} < ${wantLen})`);
          }

          if (res.status === 200) {
            // Some servers return 200 OK for tiny files or If-Range mismatch; slice requested range
            const respEtag = res.headers?.get?.('etag');
            if (respEtag) activeEtag = respEtag;
            const ab = await res.arrayBuffer();
            const u8 = new Uint8Array(ab);
            if (u8.byteLength >= endExclusive) {
              const sliced = u8.slice(start, endExclusive);
              fetchedBytes += sliced.byteLength;
              onBytesFetched?.(sliced.byteLength);
              return sliced;
            }
            throw new Error(`Short 200 response (${u8.byteLength} < ${endExclusive})`);
          }

          if (res.status === 412 || res.status === 416) {
            activeEtag = '';
          }
          if (res.status >= 400 && res.status < 500 && res.status !== 408 && res.status !== 429) {
            throw new Error(`HTTP ${res.status} fetching ${name || url}`);
          }
          lastErr = new Error(`HTTP ${res.status} fetching ${name || url}`);
        } catch (err) {
          lastErr = err;
          if (/HTTP 4\d\d/.test(String(err?.message || '')) && !/HTTP 4(08|29)/.test(String(err.message))) {
            throw err;
          }
        }
        if (attempt + 1 < MAX_FETCH_ATTEMPTS) {
          await sleep(180 * (attempt + 1));
        }
      }
      throw lastErr || new Error(`Failed to fetch range ${rangeHeader} for ${name || url}`);
    } finally {
      onNetworkActivity?.(-1);
    }
  }

  async function loadChunk(chunkIdx) {
    const cacheKey = `${keyPrefix}_${cSize}_${chunkIdx}`;
    if (chunkStore) {
      const cached = await chunkStore.get(cacheKey);
      if (cached) return cached;
    }
    const existing = inFlight.get(chunkIdx);
    if (existing) return existing;

    const start = chunkIdx * cSize;
    const end = Math.min(fileSize, start + cSize);
    const p = fetchRangeBytes(start, end)
      .then((bytes) => {
        if (chunkStore && bytes.byteLength > 0) {
          chunkStore.put(cacheKey, bytes).catch(() => {});
        }
        return bytes;
      })
      .finally(() => {
        inFlight.delete(chunkIdx);
      });
    inFlight.set(chunkIdx, p);
    return p;
  }

  async function readRange(start, end) {
    const s = Math.max(0, Math.min(fileSize, Math.floor(Number(start) || 0)));
    const e = Math.max(s, Math.min(fileSize, Math.floor(end === undefined ? fileSize : Number(end) || 0)));
    const len = e - s;
    if (len <= 0) return new ArrayBuffer(0);

    const firstChunk = Math.floor(s / cSize);
    const lastChunk = Math.floor((e - 1) / cSize);

    if (firstChunk === lastChunk) {
      const chunk = await loadChunk(firstChunk);
      const rel = s - firstChunk * cSize;
      return chunk.buffer.slice(chunk.byteOffset + rel, chunk.byteOffset + rel + len);
    }

    const promises = [];
    for (let idx = firstChunk; idx <= lastChunk; idx++) {
      promises.push(loadChunk(idx));
    }
    const chunks = await Promise.all(promises);
    const out = new Uint8Array(len);
    let dst = 0;
    for (let i = 0; i < chunks.length; i++) {
      const idx = firstChunk + i;
      const chunkStart = idx * cSize;
      const chunk = chunks[i];
      const copyFrom = Math.max(0, s - chunkStart);
      const copyTo = Math.min(chunk.byteLength, e - chunkStart);
      if (copyTo > copyFrom) {
        out.set(chunk.subarray(copyFrom, copyTo), dst);
        dst += copyTo - copyFrom;
      }
    }
    return out.buffer;
  }

  return {
    name: name || url,
    url,
    size: fileSize,
    sha256,
    isRemoteRangeFile: true,
    getFetchedBytes: () => fetchedBytes,
    slice(start = 0, end = fileSize) {
      const s = Math.max(0, Math.min(fileSize, Math.floor(Number(start) || 0)));
      const e = Math.max(s, Math.min(fileSize, Math.floor(end === undefined ? fileSize : Number(end) || 0)));
      return {
        size: e - s,
        arrayBuffer: () => readRange(s, e),
      };
    },
    arrayBuffer: () => readRange(0, fileSize),
  };
}

/**
 * Zero-copy sub-range view over an existing RemoteRangeFile (used for Method-0 STORE `.zip` streaming).
 */
export function createRemoteSubRangeFile(parentRangeFile, byteOffset, byteLength, name = '') {
  const base = Math.max(0, Math.floor(Number(byteOffset) || 0));
  const len = Math.max(0, Math.min(parentRangeFile.size - base, Math.floor(Number(byteLength) || 0)));
  return {
    name: name || parentRangeFile.name,
    size: len,
    isRemoteRangeFile: true,
    slice(start = 0, end = len) {
      const s = Math.max(0, Math.min(len, Math.floor(Number(start) || 0)));
      const e = Math.max(s, Math.min(len, Math.floor(end === undefined ? len : Number(end) || 0)));
      return parentRangeFile.slice(base + s, base + e);
    },
    arrayBuffer: () => parentRangeFile.slice(base, base + len).arrayBuffer(),
  };
}

/**
 * Inspect a remote `.zip` via HTTP Range (EOCD + Central Directory).
 * If ALL file entries are Method 0 (STORE / uncompressed), resolves each entry's exact
 * data byte offset so callers can mount the entire multi-GB archive via `createRemoteSubRangeFile`
 * with ZERO extraction and ZERO disk usage.
 *
 * Returns `{ allStored, entries: [{ path, dataOffset, size, method, rawEntry }] }`.
 */
export async function inspectRemoteZipLayout(remoteRangeFile) {
  const { entries } = await openZip(remoteRangeFile);
  const cleanEntries = entries.filter(
    (e) =>
      e.path &&
      !e.path.startsWith('__MACOSX/') &&
      !e.path.split('/').some((seg) => seg.startsWith('.')),
  );

  // Strip a single common top-level wrapper folder (e.g. `Rance10_Mod/...`) if all entries share it
  let stripPrefix = '';
  const topSegs = new Set(cleanEntries.map((e) => (e.path.includes('/') ? e.path.split('/')[0] : '')));
  if (topSegs.size === 1) {
    const onlyTop = Array.from(topSegs)[0];
    if (onlyTop && cleanEntries.every((e) => e.path.startsWith(`${onlyTop}/`))) {
      // Only strip if it looks like a wrapper folder (contains an .ain/.ini/.afa/.ald inside, not a game subdir like SaveData/Manual)
      const innerPaths = cleanEntries.map((e) => e.path.slice(onlyTop.length + 1));
      const hasRootGameAsset = innerPaths.some(
        (p) => !p.includes('/') && /\.(ain|ini|afa|ald|ex|dat|chs|tbl)$/i.test(p),
      );
      if (hasRootGameAsset) {
        stripPrefix = `${onlyTop}/`;
      }
    }
  }

  const allStored = cleanEntries.length > 0 && cleanEntries.every((e) => e.method === 0);
  const resolved = [];

  for (const entry of cleanEntries) {
    const rel = stripPrefix && entry.path.startsWith(stripPrefix) ? entry.path.slice(stripPrefix.length) : entry.path;
    const safeRel = sanitizeZipPath(rel);
    if (!safeRel) continue;

    let dataOffset = -1;
    if (allStored && typeof entry.localHeaderOffset === 'number') {
      const lfhAb = await remoteRangeFile.slice(entry.localHeaderOffset, entry.localHeaderOffset + 30).arrayBuffer();
      const view = new DataView(lfhAb);
      if (lfhAb.byteLength === 30 && view.getUint32(0, true) === 0x04034b50) {
        const nameLen = view.getUint16(26, true);
        const extraLen = view.getUint16(28, true);
        dataOffset = entry.localHeaderOffset + 30 + nameLen + extraLen;
      }
    }
    resolved.push({
      path: safeRel,
      size: entry.size,
      compressedSize: entry.compressedSize,
      method: entry.method,
      dataOffset,
      rawEntry: entry,
    });
  }

  const canZeroExtractStream = allStored && resolved.length > 0 && resolved.every((e) => e.dataOffset >= 0);
  return {
    allStored: canZeroExtractStream,
    entries: resolved,
  };
}
