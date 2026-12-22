/**
 * AliceHub Web Player — HTTP Range Streaming File & Persistent OPFS Chunk Cache
 *
 * Implements the `{ size, name, slice(start, end) -> { arrayBuffer() }, arrayBuffer() }`
 * contract expected by BOTH `lazyfs.js` (Asyncify VFS) and `zip.js` (`openZip()`),
 * backed by:
 *   1. Persistent bounded OPFS chunk cache (`alicehub-remote-cache/`) with atomic write-through
 *      pending-write tracking (preventing 0-byte OPFS read races), deduplicated LRU index load,
 *      and automatic Private Browsing RAM fallback.
 *   2. HTTP `Range: bytes=...` (with strong-ETag `If-Range` only on unhashed resources),
 *      `Content-Range` verification, `200 OK` OOM protection, `412` retry, bounded concurrency,
 *      and in-flight deduplication.
 *   3. Zero-copy sub-range slicing (`createRemoteSubRangeFile`) for Method-0 STORE `.zip`
 *      archives (e.g. 3.51 GiB Rance 10 All-Series MOD) with zero extraction.
 */

import { isOpfsSupported, writeFileToOpfs } from './storage.js';
import { openZip, sanitizeZipPath } from './zip.js';

export const DEFAULT_REMOTE_CHUNK_SIZE = 256 * 1024; // 256 KiB aligned with LAZYFS
export const MOVIE_REMOTE_CHUNK_SIZE = 256 * 1024;   // Aligned with LAZYFS to avoid 4x OPFS read amplification
export const DEFAULT_REMOTE_CACHE_BYTES = 512 * 1024 * 1024; // 512 MiB persistent OPFS chunk cap

const OPFS_REMOTE_CACHE_DIR = 'alicehub-remote-cache';
const LRU_INDEX_FILE = '_lru.json';
const MAX_FETCH_ATTEMPTS = 3;
const MAX_RANGE_CONCURRENCY = 6;
const MAX_FULL_200_BUFFER_BYTES = 4 * 1024 * 1024;

const KNOWN_GAME_SUBDIRS = new Set([
  'data', 'bgm', 'cg', 'movie', 'music', 'voice', 'sound', 'script',
  'font', 'fonts', 'nspic', 'nspicdsr', 'mai', 'flat', 'resource',
  'resources', 'system', 'se', 'wav', 'ogg', 'midi', 'savedata', 'manual',
]);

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
  let opfsEnabled = useOpfs !== undefined ? Boolean(useOpfs) : isOpfsSupported();

  // In-memory LRU index: key -> { size, lastUsed }
  const index = new Map();
  const memFallback = new Map(); // Used when !opfsEnabled (or after OPFS SecurityError degradation)
  const pendingWrites = new Map(); // key -> { bytes: Uint8Array, chain: Promise<void> }
  let totalBytes = 0;
  let opfsDirPromise = null;
  let indexLoadPromise = null;
  let indexFlushTimer = null;
  let clearEpoch = 0;
  let hits = 0;
  let misses = 0;
  let externalPool = null;

  async function getCacheDir() {
    if (!opfsEnabled) return null;
    if (!opfsDirPromise) {
      opfsDirPromise = (async () => {
        const root = await navigator.storage.getDirectory();
        return root.getDirectoryHandle(OPFS_REMOTE_CACHE_DIR, { create: true });
      })().catch(() => {
        // Degrade cleanly to bounded RAM LRU in Safari/Firefox Private Browsing
        opfsDirPromise = null;
        opfsEnabled = false;
        return null;
      });
    }
    return opfsDirPromise;
  }

  function mergeHistoricalEntries(historical) {
    // Snapshot all in-session entries (inserted before or during async load via put/registerExternalPut)
    // so historical entries load FIRST and in-session entries are re-inserted at the MRU end cleanly.
    const sessionSnapshot = Array.from(index.entries());
    index.clear();
    totalBytes = 0;
    for (const item of historical) {
      if (!item || typeof item.k !== 'string' || !(item.s > 0)) continue;
      const prev = index.get(item.k);
      if (prev) {
        totalBytes = Math.max(0, totalBytes - prev.size);
        index.delete(item.k);
      }
      index.set(item.k, { size: item.s, lastUsed: Number(item.t) || 0 });
      totalBytes += item.s;
    }
    for (const [k, meta] of sessionSnapshot) {
      if (!meta || !(meta.size > 0)) continue;
      const prev = index.get(k);
      if (prev) {
        totalBytes = Math.max(0, totalBytes - prev.size);
        index.delete(k);
      }
      index.set(k, meta);
      totalBytes += meta.size;
    }
  }

  async function ensureIndexLoaded() {
    if (indexLoadPromise) return indexLoadPromise;
    const epoch = clearEpoch;
    indexLoadPromise = (async () => {
      const dir = await getCacheDir();
      if (!dir || epoch !== clearEpoch) return;
      try {
        const fh = await dir.getFileHandle(LRU_INDEX_FILE);
        const file = await fh.getFile();
        const parsed = JSON.parse(await file.text());
        if (epoch !== clearEpoch) return;
        if (parsed && Array.isArray(parsed.entries)) {
          const historical = [];
          for (const item of parsed.entries) {
            if (item && typeof item.k === 'string' && typeof item.s === 'number' && item.s > 0) {
              historical.push({ k: item.k, s: item.s, t: Number(item.t) || 0 });
            }
          }
          mergeHistoricalEntries(historical);
          return;
        }
      } catch {
        // No saved index yet; reconstruct from OPFS directory entries sorted by lastModified
      }
      try {
        const scanned = [];
        for await (const [name, handle] of dir.entries()) {
          if (epoch !== clearEpoch) return;
          if (name === LRU_INDEX_FILE || handle.kind !== 'file') continue;
          try {
            const f = await handle.getFile();
            if (f.size > 0) {
              scanned.push({ k: name, s: f.size, t: f.lastModified || 0 });
            } else if (!pendingWrites.has(name) && !externalPool?.isInFlight?.(name)) {
              // Remove orphaned 0-byte chunk files left by interrupted writes
              dir.removeEntry(name).catch(() => {});
            }
          } catch {
            // ignore unreadable chunk
          }
        }
        if (epoch !== clearEpoch) return;
        scanned.sort((a, b) => a.t - b.t);
        mergeHistoricalEntries(scanned);
      } catch {
        // ignore
      }
    })();
    return indexLoadPromise;
  }

  function scheduleIndexFlush() {
    if (!opfsEnabled || indexFlushTimer !== null) return;
    indexFlushTimer = setTimeout(() => {
      indexFlushTimer = null;
      flushIndexNow().catch(() => {});
    }, 15000);
  }

  async function flushIndexNow() {
    const epoch = clearEpoch;
    await ensureIndexLoaded();
    if (epoch !== clearEpoch) return;
    const dir = await getCacheDir();
    if (!dir || epoch !== clearEpoch) return;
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
    await ensureIndexLoaded();
    const effectiveLimit = opfsEnabled ? limitBytes : Math.min(limitBytes, 64 * 1024 * 1024);
    if (totalBytes <= effectiveLimit) return;
    const dir = opfsEnabled ? await getCacheDir() : null;
    let evicted = 0;
    // Map iterates in insertion/MRU-refreshed order: collect keys to delete without copying the whole map
    const toDelete = [];
    for (const [oldestKey, meta] of index.entries()) {
      if (totalBytes <= effectiveLimit || index.size - toDelete.length <= 1) break;
      if (pendingWrites.has(oldestKey) || externalPool?.isInFlight?.(oldestKey)) continue;
      totalBytes = Math.max(0, totalBytes - (meta?.size || 0));
      toDelete.push(oldestKey);
    }
    for (const oldestKey of toDelete) {
      index.delete(oldestKey);
      evicted += 1;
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
    if (evicted > 0) scheduleIndexFlush();
  }

  async function get(rawKey, expectedSize = 0, { bypassExternalPool = false } = {}) {
    const key = sanitizeCacheKey(rawKey);

    // Write-through fast path (checked synchronously before any await): return in-flight
    // bytes directly from RAM instead of racing against an uncommitted 0-byte OPFS handle!
    const pending = pendingWrites.get(key);
    if (pending && pending.bytes.byteLength > 0) {
      if (!expectedSize || pending.bytes.byteLength === expectedSize) {
        hits += 1;
        return pending.bytes;
      }
    }

    // Worker-pool coalescing barrier: if a Dedicated Worker currently owns an OPFS
    // createSyncAccessHandle() lock on `key`, wait for it and take its transferred bytes directly.
    if (!bypassExternalPool && externalPool?.isInFlight?.(key)) {
      const workerBytes = await externalPool.awaitInFlight(key);
      if (workerBytes && workerBytes.byteLength > 0 && (!expectedSize || workerBytes.byteLength === expectedSize)) {
        hits += 1;
        return workerBytes;
      }
    }

    await ensureIndexLoaded();

    // Re-check pendingWrites in case a concurrent put() started while index was loading
    const pendingAfter = pendingWrites.get(key);
    if (pendingAfter && pendingAfter.bytes.byteLength > 0) {
      if (!expectedSize || pendingAfter.bytes.byteLength === expectedSize) {
        hits += 1;
        return pendingAfter.bytes;
      }
    }

    if (!opfsEnabled) {
      const bytes = memFallback.get(key);
      if (!bytes || bytes.byteLength === 0 || (expectedSize && bytes.byteLength !== expectedSize)) {
        if (bytes) {
          memFallback.delete(key);
          const prev = index.get(key);
          if (prev) {
            totalBytes = Math.max(0, totalBytes - prev.size);
            index.delete(key);
          }
        }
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
      // May have just degraded to RAM fallback
      if (!opfsEnabled) return get(rawKey, expectedSize);
      misses += 1;
      return null;
    }
    try {
      const fh = await dir.getFileHandle(key);
      const file = await fh.getFile();
      if (file.size <= 0 || (expectedSize && file.size !== expectedSize)) {
        // Corrupt or truncated chunk — evict and force clean re-fetch
        const prev = index.get(key);
        if (prev) {
          totalBytes = Math.max(0, totalBytes - prev.size);
          index.delete(key);
        }
        if (!pendingWrites.has(key)) {
          dir.removeEntry(key).catch(() => {});
        }
        misses += 1;
        return null;
      }
      const ab = await file.arrayBuffer();
      const bytes = new Uint8Array(ab);
      if (bytes.byteLength <= 0 || (expectedSize && bytes.byteLength !== expectedSize)) {
        misses += 1;
        return null;
      }
      const existing = index.get(key);
      if (existing) {
        totalBytes = Math.max(0, totalBytes - existing.size);
        index.delete(key);
      }
      index.set(key, { size: bytes.byteLength, lastUsed: Date.now() });
      totalBytes += bytes.byteLength;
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

  async function writeMemFallback(key, bytes) {
    const prev = index.get(key);
    if (prev) {
      totalBytes = Math.max(0, totalBytes - prev.size);
      index.delete(key);
    }
    memFallback.set(key, bytes);
    index.set(key, { size: bytes.byteLength, lastUsed: Date.now() });
    totalBytes += bytes.byteLength;
    await evictIfNeeded();
  }

  async function put(rawKey, bytes) {
    if (!(bytes instanceof Uint8Array) || bytes.byteLength === 0) return;
    const epoch = clearEpoch;
    const key = sanitizeCacheKey(rawKey);

    // Register in pendingWrites SYNCHRONOUSLY before any await so immediate concurrent get()
    // calls on a cold cache never race against ensureIndexLoaded() or createWritable()!
    const prevChain = pendingWrites.get(key)?.chain || Promise.resolve();
    const record = { bytes, chain: null };
    const run = prevChain
      .catch(() => {})
      .then(async () => {
        await ensureIndexLoaded();
        if (epoch !== clearEpoch) return;
        if (!opfsEnabled) {
          await writeMemFallback(key, bytes);
          return;
        }
        const dir = await getCacheDir();
        if (!dir) {
          if (!opfsEnabled && epoch === clearEpoch) {
            await writeMemFallback(key, bytes);
          }
          return;
        }
        try {
          await writeFileToOpfs(dir, key, bytes);
          if (epoch !== clearEpoch) {
            dir.removeEntry(key).catch(() => {});
            return;
          }
          const prev = index.get(key);
          if (prev) {
            totalBytes = Math.max(0, totalBytes - prev.size);
            index.delete(key);
          }
          index.set(key, { size: bytes.byteLength, lastUsed: Date.now() });
          totalBytes += bytes.byteLength;
          await evictIfNeeded();
          scheduleIndexFlush();
        } catch {
          // Non-fatal: streaming still works without persistent cache
        }
      })
      .finally(() => {
        if (pendingWrites.get(key) === record) {
          pendingWrites.delete(key);
        }
      });
    record.chain = run;
    pendingWrites.set(key, record);
    await run;
  }

  function registerExternalPut(rawKey, byteLength, expectedEpoch = clearEpoch) {
    const size = Math.floor(Number(byteLength) || 0);
    if (size <= 0 || expectedEpoch !== clearEpoch) return false;
    const key = sanitizeCacheKey(rawKey);
    const prev = index.get(key);
    if (prev) {
      totalBytes = Math.max(0, totalBytes - prev.size);
      index.delete(key);
    }
    index.set(key, { size, lastUsed: Date.now() });
    totalBytes += size;
    evictIfNeeded().catch(() => {});
    scheduleIndexFlush();
    return true;
  }

  function deleteExternalKey(rawKey) {
    if (!opfsEnabled || !rawKey) return;
    const key = sanitizeCacheKey(rawKey);
    getCacheDir()
      .then((dir) => dir?.removeEntry?.(key))
      .catch(() => {});
  }

  async function clear() {
    clearEpoch += 1;
    if (indexFlushTimer !== null) {
      clearTimeout(indexFlushTimer);
      indexFlushTimer = null;
    }
    if (externalPool && typeof externalPool.cancelAllAndDrain === 'function') {
      await externalPool.cancelAllAndDrain().catch(() => {});
    }
    const inflight = Array.from(pendingWrites.values()).map((r) => r.chain);
    pendingWrites.clear();
    if (inflight.length > 0) {
      await Promise.allSettled(inflight);
    }
    index.clear();
    memFallback.clear();
    totalBytes = 0;
    hits = 0;
    misses = 0;
    indexLoadPromise = Promise.resolve();
    if (opfsEnabled) {
      try {
        const root = await navigator.storage.getDirectory();
        await root.removeEntry(OPFS_REMOTE_CACHE_DIR, { recursive: true });
      } catch {
        // ignore if absent
      }
      opfsDirPromise = null;
      externalPool?.resetOpfs?.();
    }
  }

  async function getStats() {
    await ensureIndexLoaded();
    return {
      entries: index.size,
      totalBytes,
      maxBytes: opfsEnabled ? limitBytes : Math.min(limitBytes, 64 * 1024 * 1024),
      hits,
      misses,
      opfs: opfsEnabled,
    };
  }

  function setMaxBytes(nextBytes) {
    limitBytes = Math.max(8 * 1024 * 1024, Number(nextBytes) || DEFAULT_REMOTE_CACHE_BYTES);
    evictIfNeeded().catch(() => {});
  }

  function hasCached(rawKey) {
    const key = sanitizeCacheKey(rawKey);
    return pendingWrites.has(key) || index.has(key);
  }

  async function hasCachedAsync(rawKey) {
    const key = sanitizeCacheKey(rawKey);
    if (pendingWrites.has(key)) return true;
    await ensureIndexLoaded();
    return pendingWrites.has(key) || index.has(key);
  }

  function getPendingWrite(rawKey, expectedSize = 0) {
    const key = sanitizeCacheKey(rawKey);
    const pending = pendingWrites.get(key);
    const bytes = pending?.bytes;
    if (!(bytes instanceof Uint8Array) || bytes.byteLength <= 0) return null;
    if (expectedSize > 0 && bytes.byteLength !== expectedSize) return null;
    return bytes;
  }

  return {
    get,
    put,
    getPendingWrite,
    registerExternalPut,
    deleteExternalKey,
    hasCached,
    hasCachedAsync,
    getClearEpoch: () => clearEpoch,
    isOpfsEnabled: () => opfsEnabled,
    setExternalPool(pool) {
      externalPool = pool || null;
    },
    getExternalPool: () => externalPool,
    clear,
    getStats,
    setMaxBytes,
  };
}

function sleep(ms, signal = null) {
  if (signal?.aborted) {
    return Promise.reject(new DOMException('Aborted', 'AbortError'));
  }
  return new Promise((resolve, reject) => {
    const timer = setTimeout(() => {
      signal?.removeEventListener?.('abort', onAbort);
      resolve();
    }, ms);
    const onAbort = () => {
      clearTimeout(timer);
      reject(new DOMException('Aborted', 'AbortError'));
    };
    signal?.addEventListener?.('abort', onAbort, { once: true });
  });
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

function isStrongEtag(etag) {
  return typeof etag === 'string' && etag.length > 0 && !/^W\//i.test(etag.trim());
}

function parseContentRangeStart(header) {
  if (typeof header !== 'string') return null;
  const m = /^bytes\s+(\d+)-(\d+)\/(\d+|\*)$/i.exec(header.trim());
  if (!m) return null;
  return Number(m[1]);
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
  preloadPool = null,
  fetchFn = globalThis.fetch?.bind(globalThis),
  onNetworkActivity = null,
  onBytesFetched = null,
} = {}) {
  const fileSize = Math.max(0, Number(size) || 0);
  const cSize = Math.max(16 * 1024, Number(chunkSize) || DEFAULT_REMOTE_CHUNK_SIZE);
  const keyPrefix = sha256
    ? sha256.slice(0, 16).toLowerCase()
    : `u_${fnv1a64Hex(`${String(url || name)}\0${fileSize}`)}`;
  const inFlight = new Map(); // chunkIdx -> { promise: Promise<Uint8Array>, background: boolean }
  // Only send If-Range on unhashed mutable endpoints with strong ETags; avoids extra
  // CORS preflight variations on immutable SHA-256-addressed R2 objects.
  let activeEtag = !sha256 && isStrongEtag(etag) ? etag.trim() : '';
  let fetchedBytes = 0;
  let prefetchedBytes = 0;
  let activeForegroundCount = 0;

  function getActivePool() {
    return preloadPool || chunkStore?.getExternalPool?.() || null;
  }

  function getChunkDescriptor(chunkIdx) {
    const idx = Math.floor(Number(chunkIdx));
    if (!Number.isFinite(idx) || idx < 0) return null;
    const start = idx * cSize;
    const end = Math.min(fileSize, start + cSize);
    const expectedLen = end - start;
    if (expectedLen <= 0) return null;
    return {
      url,
      start,
      end,
      expectedLen,
      cacheKey: `${keyPrefix}_${cSize}_${idx}`,
      etag: activeEtag,
      sha256,
      fileSize,
      name: name || url,
      chunkIdx: idx,
      chunkSize: cSize,
    };
  }

  async function fetchRangeBytes(start, endExclusive, { background = false, signal = null } = {}) {
    if (typeof fetchFn !== 'function') {
      throw new Error('Fetch API unavailable');
    }
    if (signal?.aborted) {
      throw new DOMException('Aborted', 'AbortError');
    }
    const wantLen = endExclusive - start;
    if (wantLen <= 0) return new Uint8Array(0);
    const rangeHeader = `bytes=${start}-${endExclusive - 1}`;

    let lastErr = null;
    if (!background) {
      activeForegroundCount += 1;
      onNetworkActivity?.(1);
    }
    try {
      for (let attempt = 0; attempt < MAX_FETCH_ATTEMPTS; attempt++) {
        if (signal?.aborted) {
          throw new DOMException('Aborted', 'AbortError');
        }
        try {
          const headers = { Range: rangeHeader };
          if (activeEtag) headers['If-Range'] = activeEtag;
          const fetchInit = {
            method: 'GET',
            mode: 'cors',
            cache: 'no-store', // Avoid Chromium HTTP cache entry lock serializing concurrent Range requests on the same archive URL
            headers,
          };
          if (signal) fetchInit.signal = signal;
          const res = await fetchFn(url, fetchInit);

          if (res.status === 206) {
            const respEtag = res.headers?.get?.('etag');
            if (!sha256 && isStrongEtag(respEtag) && !activeEtag) {
              activeEtag = respEtag.trim();
            }
            const crStart = parseContentRangeStart(res.headers?.get?.('content-range'));
            if (crStart !== null && crStart !== start) {
              throw new Error(`Mismatched 206 Content-Range start (${crStart} != ${start})`);
            }
            const ab = await res.arrayBuffer();
            const u8 = new Uint8Array(ab);
            if (u8.byteLength === wantLen) {
              fetchedBytes += u8.byteLength;
              if (background) prefetchedBytes += u8.byteLength;
              onBytesFetched?.(u8.byteLength);
              return u8;
            }
            if (u8.byteLength > wantLen) {
              const sliced = u8.slice(0, wantLen);
              fetchedBytes += sliced.byteLength;
              if (background) prefetchedBytes += sliced.byteLength;
              onBytesFetched?.(sliced.byteLength);
              return sliced;
            }
            throw new Error(`Short 206 range response (${u8.byteLength} < ${wantLen})`);
          }

          if (res.status === 200) {
            // Guard against OOM when a server ignores Range/If-Range and streams a multi-GB 200 OK body
            const clHeader = Number(res.headers?.get?.('content-length') || 0);
            const maxSafeFull = Math.max(MAX_FULL_200_BUFFER_BYTES, wantLen * 4);
            if ((clHeader > maxSafeFull) || (!clHeader && fileSize > maxSafeFull)) {
              res.body?.cancel?.().catch(() => {});
              if (activeEtag) {
                activeEtag = '';
                lastErr = new Error('Remote object changed or rejected If-Range; retrying Range fetch');
                continue;
              }
              throw new Error(`Server returned full 200 OK for large file (${name || url}); HTTP 206 Range required`);
            }
            const respEtag = res.headers?.get?.('etag');
            if (!sha256 && isStrongEtag(respEtag)) activeEtag = respEtag.trim();
            const ab = await res.arrayBuffer();
            const u8 = new Uint8Array(ab);
            if (u8.byteLength >= endExclusive) {
              const sliced = u8.slice(start, endExclusive);
              fetchedBytes += sliced.byteLength;
              if (background) prefetchedBytes += sliced.byteLength;
              onBytesFetched?.(sliced.byteLength);
              return sliced;
            }
            throw new Error(`Short 200 response (${u8.byteLength} < ${endExclusive})`);
          }

          if (res.status === 412 && activeEtag) {
            // Retry once without stale If-Range validator
            activeEtag = '';
            lastErr = new Error(`HTTP 412 precondition failed fetching ${name || url}`);
            continue;
          }
          if (res.status >= 400 && res.status < 500 && res.status !== 408 && res.status !== 429) {
            throw new Error(`HTTP ${res.status} fetching ${name || url}`);
          }
          lastErr = new Error(`HTTP ${res.status} fetching ${name || url}`);
        } catch (err) {
          if (err?.name === 'AbortError' || signal?.aborted) {
            throw err?.name === 'AbortError' ? err : new DOMException('Aborted', 'AbortError');
          }
          lastErr = err;
          if (/HTTP 4\d\d/.test(String(err?.message || '')) && !/HTTP 4(08|12|29)/.test(String(err.message))) {
            throw err;
          }
        }
        if (attempt + 1 < MAX_FETCH_ATTEMPTS) {
          await sleep(180 * (attempt + 1), signal);
        }
      }
      throw lastErr || new Error(`Failed to fetch range ${rangeHeader} for ${name || url}`);
    } finally {
      if (!background) {
        activeForegroundCount = Math.max(0, activeForegroundCount - 1);
        onNetworkActivity?.(-1);
      }
    }
  }

  async function loadChunk(chunkIdx, { background = false, signal = null, meta = null, bypassExternalPool = false } = {}) {
    const start = chunkIdx * cSize;
    const end = Math.min(fileSize, start + cSize);
    const expectedLen = end - start;
    if (expectedLen <= 0) {
      if (meta) meta.fromCache = true;
      return new Uint8Array(0);
    }

    const cacheKey = `${keyPrefix}_${cSize}_${chunkIdx}`;
    const pool = getActivePool();
    if (!background && !bypassExternalPool && pool && typeof pool.awaitInFlight === 'function') {
      const coalesced = pool.awaitInFlight(cacheKey);
      if (coalesced) {
        const workerBytes = await coalesced;
        if (workerBytes && workerBytes.byteLength === expectedLen) {
          return workerBytes;
        }
      }
    }
    if (chunkStore) {
      const cached = await chunkStore.get(cacheKey, expectedLen, { bypassExternalPool });
      if (cached && cached.byteLength === expectedLen) {
        if (meta) meta.fromCache = true;
        return cached;
      }
    }
    const existing = inFlight.get(chunkIdx);
    if (existing) {
      if (background) {
        if (meta) meta.fromCache = true;
        return existing.promise;
      }
      // Foreground read coalescing onto a background prefetch: if that prefetch gets aborted,
      // transparently fall through and re-fetch at foreground priority!
      try {
        return await existing.promise;
      } catch (err) {
        if (err?.name !== 'AbortError' || !existing.background) throw err;
        const retryExisting = inFlight.get(chunkIdx);
        if (retryExisting && !retryExisting.background) {
          return retryExisting.promise;
        }
      }
    }

    const entry = { promise: null, background };
    const p = fetchRangeBytes(start, end, { background, signal })
      .then((bytes) => {
        if (chunkStore && bytes.byteLength === expectedLen) {
          // pendingWrites in chunkStore guarantees immediate race-free reads while OPFS writes asynchronously
          chunkStore.put(cacheKey, bytes).catch(() => {});
        }
        return bytes;
      })
      .finally(() => {
        if (inFlight.get(chunkIdx) === entry) {
          inFlight.delete(chunkIdx);
        }
      });
    entry.promise = p;
    inFlight.set(chunkIdx, entry);
    return p;
  }

  async function prefetchChunk(chunkIdx, { signal = null, bypassExternalPool = false } = {}) {
    const start = chunkIdx * cSize;
    const end = Math.min(fileSize, start + cSize);
    const expectedLen = end - start;
    if (expectedLen <= 0) return { bytesFetched: 0, fromCache: true };
    if (signal?.aborted) return { bytesFetched: 0, fromCache: false, aborted: true };

    const cacheKey = `${keyPrefix}_${cSize}_${chunkIdx}`;
    if (chunkStore) {
      const already =
        typeof chunkStore.hasCachedAsync === 'function'
          ? await chunkStore.hasCachedAsync(cacheKey)
          : Boolean(chunkStore.hasCached?.(cacheKey));
      if (already) return { bytesFetched: 0, fromCache: true };
    }
    if (inFlight.has(chunkIdx)) {
      await inFlight.get(chunkIdx).promise;
      return { bytesFetched: 0, fromCache: true };
    }
    const meta = { fromCache: false };
    const bytes = await loadChunk(chunkIdx, { background: true, signal, meta, bypassExternalPool });
    return {
      bytesFetched: meta.fromCache ? 0 : bytes.byteLength,
      fromCache: meta.fromCache,
      bytes,
    };
  }

  async function forEachChunk(first, last, concurrency, visit, stopSignal = null) {
    let next = first;
    const workerCount = Math.min(concurrency, MAX_RANGE_CONCURRENCY, last - first + 1);
    async function worker() {
      try {
        while (next <= last && !stopSignal?.aborted) {
          await visit(next++);
        }
      } catch (err) {
        // Stop assigning new work. Other readers may still need the in-flight chunks.
        next = last + 1;
        throw err;
      }
    }
    await Promise.all(Array.from({ length: workerCount }, worker));
  }

  async function prefetchRange(start = 0, end = fileSize, { signal = null, concurrency = 2 } = {}) {
    const s = Math.max(0, Math.min(fileSize, Math.floor(Number(start) || 0)));
    const e = Math.max(s, Math.min(fileSize, Math.floor(end === undefined ? fileSize : Number(end) || 0)));
    if (e <= s) return { bytesFetched: 0, chunksWarmed: 0, chunksFromCache: 0 };

    const firstChunk = Math.floor(s / cSize);
    const lastChunk = Math.floor((e - 1) / cSize);
    let bytesFetched = 0;
    let chunksWarmed = 0;
    let chunksFromCache = 0;
    const workerCount = Math.max(1, Number(concurrency) || 2);

    await forEachChunk(firstChunk, lastChunk, workerCount, async (idx) => {
      const res = await prefetchChunk(idx, { signal });
      bytesFetched += res.bytesFetched || 0;
      if (res.fromCache) chunksFromCache += 1;
      else if (!res.aborted) chunksWarmed += 1;
    }, signal);
    return { bytesFetched, chunksWarmed, chunksFromCache };
  }

  async function readRange(start, end, { background = false, signal = null } = {}) {
    if (signal?.aborted) throw new DOMException('Aborted', 'AbortError');
    const s = Math.max(0, Math.min(fileSize, Math.floor(Number(start) || 0)));
    const e = Math.max(s, Math.min(fileSize, Math.floor(end === undefined ? fileSize : Number(end) || 0)));
    const len = e - s;
    if (len <= 0) return new ArrayBuffer(0);

    const firstChunk = Math.floor(s / cSize);
    const lastChunk = Math.floor((e - 1) / cSize);

    if (firstChunk === lastChunk) {
      const chunk = await loadChunk(firstChunk, { background, signal });
      if (signal?.aborted) throw new DOMException('Aborted', 'AbortError');
      const rel = s - firstChunk * cSize;
      return chunk.buffer.slice(chunk.byteOffset + rel, chunk.byteOffset + rel + len);
    }

    // Copy as chunks arrive so a large read doesn't retain a second full set of bytes.
    const out = new Uint8Array(len);
    await forEachChunk(firstChunk, lastChunk, background ? 2 : MAX_RANGE_CONCURRENCY, async (idx) => {
      const chunk = await loadChunk(idx, { background, signal });
      const chunkStart = idx * cSize;
      const copyFrom = Math.max(0, s - chunkStart);
      const copyTo = Math.min(chunk.byteLength, e - chunkStart);
      out.set(chunk.subarray(copyFrom, copyTo), Math.max(0, chunkStart - s));
    }, signal);
    // A stopped prefetch can report partial progress, but a read must never expose gaps.
    if (signal?.aborted) throw new DOMException('Aborted', 'AbortError');
    return out.buffer;
  }

  return {
    name: name || url,
    url,
    size: fileSize,
    sha256,
    chunkSize: cSize,
    isRemoteRangeFile: true,
    getFetchedBytes: () => fetchedBytes,
    getPrefetchedBytes: () => prefetchedBytes,
    isForegroundBusy: () => activeForegroundCount > 0,
    getChunkDescriptor,
    prefetchChunk,
    prefetchRange,
    slice(start = 0, end = fileSize, opts = undefined) {
      const s = Math.max(0, Math.min(fileSize, Math.floor(Number(start) || 0)));
      const e = Math.max(s, Math.min(fileSize, Math.floor(end === undefined ? fileSize : Number(end) || 0)));
      return {
        size: e - s,
        arrayBuffer: () => readRange(s, e, opts),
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
    chunkSize: parentRangeFile.chunkSize || DEFAULT_REMOTE_CHUNK_SIZE,
    isRemoteRangeFile: true,
    isRemoteSubRangeFile: true,
    parentRangeFile,
    byteOffset: base,
    isForegroundBusy: () => Boolean(parentRangeFile.isForegroundBusy?.()),
    getParentChunkDescriptors(subChunkIdx, subChunkSize = undefined) {
      const cSize = Math.max(16 * 1024, Number(subChunkSize) || parentRangeFile.chunkSize || DEFAULT_REMOTE_CHUNK_SIZE);
      const idx = Math.floor(Number(subChunkIdx));
      if (!Number.isFinite(idx) || idx < 0) return null;
      const subStart = idx * cSize;
      const subEnd = Math.min(len, subStart + cSize);
      if (subEnd <= subStart || typeof parentRangeFile.getChunkDescriptor !== 'function') return null;
      const parentChunkSize = parentRangeFile.chunkSize || DEFAULT_REMOTE_CHUNK_SIZE;
      const parentStart = base + subStart;
      const parentEnd = base + subEnd;
      const firstParentIdx = Math.floor(parentStart / parentChunkSize);
      const lastParentIdx = Math.floor((parentEnd - 1) / parentChunkSize);
      const descriptors = [];
      for (let p = firstParentIdx; p <= lastParentIdx; p++) {
        const d = parentRangeFile.getChunkDescriptor(p);
        if (d) descriptors.push(d);
      }
      if (descriptors.length === 0) return null;
      return {
        subChunkIdx: idx,
        subStart,
        subEnd,
        expectedLen: subEnd - subStart,
        parentStart,
        parentEnd,
        descriptors,
      };
    },
    prefetchRange(start = 0, end = len, opts = undefined) {
      const s = Math.max(0, Math.min(len, Math.floor(Number(start) || 0)));
      const e = Math.max(s, Math.min(len, Math.floor(end === undefined ? len : Number(end) || 0)));
      if (typeof parentRangeFile.prefetchRange === 'function') {
        return parentRangeFile.prefetchRange(base + s, base + e, opts);
      }
      return Promise.resolve({ bytesFetched: 0, chunksWarmed: 0, chunksFromCache: 0 });
    },
    slice(start = 0, end = len, opts = undefined) {
      const s = Math.max(0, Math.min(len, Math.floor(Number(start) || 0)));
      const e = Math.max(s, Math.min(len, Math.floor(end === undefined ? len : Number(end) || 0)));
      return parentRangeFile.slice(base + s, base + e, opts);
    },
    arrayBuffer: () => parentRangeFile.slice(base, base + len).arrayBuffer(),
  };
}

/**
 * Inspect a remote `.zip` via HTTP Range (EOCD + Central Directory).
 * If ALL file entries are Method 0 (STORE / uncompressed), resolves each entry's exact
 * data byte offset in bounded parallel batches so callers can mount the entire multi-GB
 * archive via `createRemoteSubRangeFile` with ZERO extraction and ZERO disk usage.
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

  // Strip a single common top-level wrapper folder (e.g. `Rance10_Mod/...`) if all entries share it,
  // while NEVER stripping known game asset subdirectories (Data/, BGM/, CG/, Voice/, etc.).
  let stripPrefix = '';
  const topSegs = new Set(cleanEntries.map((e) => (e.path.includes('/') ? e.path.split('/')[0] : '')));
  if (topSegs.size === 1) {
    const onlyTop = Array.from(topSegs)[0];
    if (
      onlyTop &&
      !KNOWN_GAME_SUBDIRS.has(onlyTop.toLowerCase()) &&
      cleanEntries.every((e) => e.path.startsWith(`${onlyTop}/`))
    ) {
      const innerPaths = cleanEntries.map((e) => e.path.slice(onlyTop.length + 1));
      const hasRootGameAsset = innerPaths.some(
        (p) => !p.includes('/') && /\.(ain|ini|afa|ald|ex|dat|chs|tbl)$/i.test(p),
      );
      if (hasRootGameAsset) {
        stripPrefix = `${onlyTop}/`;
      }
    }
  }

  const allStoredCandidate =
    cleanEntries.length > 0 &&
    cleanEntries.every((e) => e.method === 0 && e.compressedSize === e.size && ((e.flags || 0) & 0x0001) === 0);

  const normalized = [];
  for (const entry of cleanEntries) {
    const rel = stripPrefix && entry.path.startsWith(stripPrefix) ? entry.path.slice(stripPrefix.length) : entry.path;
    const safeRel = sanitizeZipPath(rel);
    if (!safeRel) continue;
    normalized.push({ entry, safeRel });
  }

  const resolved = new Array(normalized.length);
  let nextIdx = 0;
  const concurrency = allStoredCandidate ? Math.min(MAX_RANGE_CONCURRENCY, normalized.length) : 1;

  await Promise.all(
    Array.from({ length: Math.max(1, concurrency) }, async () => {
      while (nextIdx < normalized.length) {
        const i = nextIdx++;
        const { entry, safeRel } = normalized[i];
        let dataOffset = -1;
        if (allStoredCandidate && typeof entry.localHeaderOffset === 'number' && entry.localHeaderOffset >= 0) {
          const lfhAb = await remoteRangeFile
            .slice(entry.localHeaderOffset, entry.localHeaderOffset + 30)
            .arrayBuffer();
          const view = new DataView(lfhAb);
          if (
            lfhAb.byteLength === 30 &&
            view.getUint32(0, true) === 0x04034b50 &&
            (view.getUint16(6, true) & 0x0001) === 0
          ) {
            const nameLen = view.getUint16(26, true);
            const extraLen = view.getUint16(28, true);
            const candidateOffset = entry.localHeaderOffset + 30 + nameLen + extraLen;
            if (candidateOffset + entry.size <= remoteRangeFile.size) {
              dataOffset = candidateOffset;
            }
          }
        }
        resolved[i] = {
          path: safeRel,
          size: entry.size,
          compressedSize: entry.compressedSize,
          method: entry.method,
          dataOffset,
          rawEntry: entry,
        };
      }
    }),
  );

  const canZeroExtractStream =
    allStoredCandidate && resolved.length > 0 && resolved.every((e) => e && e.dataOffset >= 0);
  return {
    allStored: canZeroExtractStream,
    entries: resolved.filter(Boolean),
  };
}
