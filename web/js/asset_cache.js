/**
 * AliceHub Web Player — Persistent Static Asset Cache (Cache API) & Custom Font Store (IndexedDB)
 *
 * Eliminates repeated 11–22 MB font downloads after short CDN HTTP cache lifetimes
 * (e.g. GitHub Pages' 10-minute max-age) and provides byte-level streaming progress.
 */

export const ASSET_CACHE_NAME = 'alicehub-static-assets-v2';
const LEGACY_ASSET_CACHE_NAMES = Object.freeze(['alicehub-static-assets-v1']);
let legacyCachesCleaned = false;
export const CUSTOM_FONT_DB_NAME = 'alicehub-web-fonts-v1';
export const CUSTOM_FONT_STORE_NAME = 'fonts';

function resolveCacheStorage(explicit) {
  if (explicit !== undefined) return explicit;
  return typeof globalThis.caches !== 'undefined' ? globalThis.caches : null;
}

/**
 * Fetch a static binary asset (e.g. NotoSansCJK-Regular.ttc, MTLc3m.ttf) using persistent Cache Storage,
 * falling back cleanly to network fetch with ReadableStream byte-level progress.
 */
export async function fetchAssetWithCache(url, options = {}) {
  const {
    fetchFn = globalThis.fetch?.bind(globalThis),
    cacheStorage = resolveCacheStorage(undefined),
    onProgress = null,
    forceRefresh = false,
    progressThrottleMs = 60,
  } = options;

  let cache = null;
  if (cacheStorage && typeof cacheStorage.open === 'function') {
    if (!legacyCachesCleaned && typeof cacheStorage.delete === 'function') {
      legacyCachesCleaned = true;
      for (const oldName of LEGACY_ASSET_CACHE_NAMES) {
        cacheStorage.delete(oldName).catch?.(() => {});
      }
    }
    try {
      cache = await cacheStorage.open(ASSET_CACHE_NAME);
      if (!forceRefresh) {
        const cached = await cache.match(url);
        if (cached && cached.ok) {
          const buf = await cached.arrayBuffer();
          const bytes = new Uint8Array(buf);
          if (bytes.byteLength > 0) {
            onProgress?.({
              url,
              loaded: bytes.byteLength,
              total: bytes.byteLength,
              percent: 100,
              fromCache: true,
            });
            return { bytes, fromCache: true, byteLength: bytes.byteLength };
          }
        }
      }
    } catch {
      cache = null;
    }
  }

  if (typeof fetchFn !== 'function') {
    return null;
  }

  const resp = await fetchFn(url);
  if (!resp || !resp.ok) {
    return null;
  }

  const contentLengthHdr = resp.headers?.get?.('content-length');
  const total = contentLengthHdr ? Number.parseInt(contentLengthHdr, 10) || 0 : 0;

  let bytes;
  if (resp.body && typeof resp.body.getReader === 'function') {
    const reader = resp.body.getReader();
    let prealloc = total > 0 ? new Uint8Array(total) : null;
    let chunks = prealloc ? null : [];
    let loaded = 0;
    let lastProgressAt = 0;
    let lastReportedLoaded = -1;
    const throttleMs = Math.max(0, Number(progressThrottleMs) || 0);
    const emitProgress = (force = false) => {
      if (typeof onProgress !== 'function') return;
      const now = typeof performance !== 'undefined' && typeof performance.now === 'function'
        ? performance.now()
        : Date.now();
      if (!force && lastReportedLoaded >= 0 && throttleMs > 0 && now - lastProgressAt < throttleMs) {
        return;
      }
      lastProgressAt = now;
      lastReportedLoaded = loaded;
      onProgress({
        url,
        loaded,
        total,
        percent: total > 0 ? Math.min(100, Math.round((loaded * 100) / total)) : force ? 100 : -1,
        fromCache: false,
      });
    };
    try {
      while (true) {
        const { value, done } = await reader.read();
        if (done) break;
        if (!value || value.byteLength === 0) continue;
        if (prealloc) {
          if (loaded + value.byteLength <= prealloc.byteLength) {
            prealloc.set(value, loaded);
          } else {
            chunks = [prealloc.subarray(0, loaded), value];
            prealloc = null;
          }
        } else {
          chunks.push(value);
        }
        loaded += value.byteLength;
        emitProgress(false);
      }
    } finally {
      try {
        reader.releaseLock();
      } catch {
        // ignore
      }
    }
    if (loaded !== lastReportedLoaded) {
      emitProgress(true);
    }
    if (prealloc) {
      bytes = loaded === prealloc.byteLength ? prealloc : prealloc.slice(0, loaded);
    } else {
      bytes = new Uint8Array(loaded);
      let offset = 0;
      for (const chunk of chunks) {
        bytes.set(chunk, offset);
        offset += chunk.byteLength;
      }
    }
  } else {
    const buf = await resp.arrayBuffer();
    bytes = new Uint8Array(buf);
    onProgress?.({
      url,
      loaded: bytes.byteLength,
      total: total || bytes.byteLength,
      percent: 100,
      fromCache: false,
    });
  }

  if (cache && bytes.byteLength > 0 && typeof Response === 'function') {
    try {
      const headers = new Headers();
      const ct = resp.headers?.get?.('content-type') || 'application/octet-stream';
      headers.set('Content-Type', ct);
      headers.set('Content-Length', String(bytes.byteLength));
      await cache.put(url, new Response(bytes, { status: 200, headers }));
    } catch {
      // Ignore quota / opaque / private-browsing cache errors
    }
  }

  return { bytes, fromCache: false, byteLength: bytes.byteLength };
}

/**
 * Inspect how many assets and bytes are cached in Cache Storage.
 */
export async function getAssetCacheStats(cacheStorage = resolveCacheStorage(undefined)) {
  if (!cacheStorage || typeof cacheStorage.open !== 'function') {
    return { count: 0, totalBytes: 0 };
  }
  try {
    const has = typeof cacheStorage.has === 'function' ? await cacheStorage.has(ASSET_CACHE_NAME) : true;
    if (!has) return { count: 0, totalBytes: 0 };
    const cache = await cacheStorage.open(ASSET_CACHE_NAME);
    const keys = await cache.keys();
    let totalBytes = 0;
    for (const req of keys) {
      const res = await cache.match(req);
      if (!res) continue;
      const cl = Number.parseInt(res.headers?.get?.('content-length') || '0', 10);
      if (cl > 0) {
        totalBytes += cl;
      } else {
        const buf = await res.arrayBuffer();
        totalBytes += buf.byteLength;
      }
    }
    return { count: keys.length, totalBytes };
  } catch {
    return { count: 0, totalBytes: 0 };
  }
}

/**
 * Clear all cached static fonts / assets.
 */
export async function clearAssetCache(cacheStorage = resolveCacheStorage(undefined)) {
  if (!cacheStorage || typeof cacheStorage.delete !== 'function') return false;
  try {
    return await cacheStorage.delete(ASSET_CACHE_NAME);
  } catch {
    return false;
  }
}

/* ==========================================================================
   Custom User Font Store (IndexedDB: `alicehub-web-fonts-v1`)
   ========================================================================== */

let fontDbPromise = null;

function openFontDb(idb = globalThis.indexedDB) {
  if (!idb) return Promise.reject(new Error('IndexedDB unavailable'));
  const isGlobal = idb === globalThis.indexedDB;
  if (isGlobal && fontDbPromise) return fontDbPromise;
  const p = new Promise((resolve, reject) => {
    const req = idb.open(CUSTOM_FONT_DB_NAME, 1);
    req.onupgradeneeded = () => {
      const db = req.result;
      if (!db.objectStoreNames.contains(CUSTOM_FONT_STORE_NAME)) {
        db.createObjectStore(CUSTOM_FONT_STORE_NAME, { keyPath: 'id' });
      }
    };
    req.onsuccess = () => {
      const db = req.result;
      db.onversionchange = () => {
        if (isGlobal && fontDbPromise === p) fontDbPromise = null;
        db.close();
      };
      db.onclose = () => {
        if (isGlobal && fontDbPromise === p) fontDbPromise = null;
      };
      resolve(db);
    };
    req.onerror = () => {
      if (isGlobal && fontDbPromise === p) fontDbPromise = null;
      reject(req.error || new Error('Failed to open custom font database'));
    };
    req.onblocked = () => {
      if (isGlobal && fontDbPromise === p) fontDbPromise = null;
      reject(new Error('Custom font database open blocked by another tab'));
    };
  });
  if (isGlobal) {
    fontDbPromise = p;
    p.catch(() => {
      if (fontDbPromise === p) fontDbPromise = null;
    });
  }
  return p;
}

export async function saveCustomFont(id, name, bytes, idb = globalThis.indexedDB) {
  const db = await openFontDb(idb);
  const data = bytes instanceof Uint8Array ? bytes : new Uint8Array(bytes);
  const record = {
    id: String(id || 'global'),
    name: String(name || 'custom.ttf'),
    size: data.byteLength,
    bytes: data,
    updatedAt: Date.now(),
  };
  await new Promise((resolve, reject) => {
    const tx = db.transaction(CUSTOM_FONT_STORE_NAME, 'readwrite');
    tx.objectStore(CUSTOM_FONT_STORE_NAME).put(record);
    tx.oncomplete = () => resolve();
    tx.onerror = () => reject(tx.error || new Error('Failed to save custom font'));
    tx.onabort = () => reject(tx.error || new Error('Custom font write aborted'));
  });
  if (idb !== globalThis.indexedDB) db.close();
  return { id: record.id, name: record.name, size: record.size, updatedAt: record.updatedAt };
}

export async function getCustomFont(id, idb = globalThis.indexedDB) {
  try {
    const db = await openFontDb(idb);
    const row = await new Promise((resolve, reject) => {
      const tx = db.transaction(CUSTOM_FONT_STORE_NAME, 'readonly');
      const req = tx.objectStore(CUSTOM_FONT_STORE_NAME).get(String(id || 'global'));
      req.onsuccess = () => resolve(req.result || null);
      req.onerror = () => reject(req.error);
    });
    if (idb !== globalThis.indexedDB) db.close();
    return row;
  } catch {
    return null;
  }
}

export async function deleteCustomFont(id, idb = globalThis.indexedDB) {
  try {
    const db = await openFontDb(idb);
    await new Promise((resolve, reject) => {
      const tx = db.transaction(CUSTOM_FONT_STORE_NAME, 'readwrite');
      tx.objectStore(CUSTOM_FONT_STORE_NAME).delete(String(id || 'global'));
      tx.oncomplete = () => resolve();
      tx.onerror = () => reject(tx.error);
    });
    if (idb !== globalThis.indexedDB) db.close();
    return true;
  } catch {
    return false;
  }
}
