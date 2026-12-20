/**
 * AliceHub Web Player — Dedicated Multi-Threaded Streaming Preload Worker
 *
 * Runs off the main UI/WASM thread to:
 *   1. Fetch HTTP `Range: bytes=...` chunks in parallel across OS worker threads.
 *   2. Persist chunks directly into OPFS via `createSyncAccessHandle()` (zero main-thread
 *      OPFS I/O, zero main-thread 256 KiB GC churn, Safari/iOS WebKit compatible).
 *   3. Read already-cached OPFS chunks off-thread on hot predictive lookahead and transfer
 *      the `ArrayBuffer` zero-copy back to the main thread for instant LAZYFS RAM promotion.
 *   4. Support mid-flight promotion (`promote`) so foreground demand reads coalesce onto an
 *      already-running worker download with zero duplicate HTTP requests.
 */

'use strict';

const DEFAULT_OPFS_DIR = 'alicehub-remote-cache';
const MAX_FETCH_ATTEMPTS = 3;
const MAX_FULL_200_BUFFER_BYTES = 4 * 1024 * 1024;

let opfsDirName = DEFAULT_OPFS_DIR;
let opfsEnabled = true;
let opfsDirPromise = null;

// taskId -> { controller: AbortController, transferBytes: boolean }
const activeTasks = new Map();

function sleep(ms, signal) {
  if (signal && signal.aborted) {
    return Promise.reject(new DOMException('Aborted', 'AbortError'));
  }
  return new Promise((resolve, reject) => {
    const timer = setTimeout(() => {
      if (signal) signal.removeEventListener('abort', onAbort);
      resolve();
    }, ms);
    function onAbort() {
      clearTimeout(timer);
      reject(new DOMException('Aborted', 'AbortError'));
    }
    if (signal) signal.addEventListener('abort', onAbort, { once: true });
  });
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

async function getOpfsDir() {
  if (!opfsEnabled) return null;
  if (!opfsDirPromise) {
    opfsDirPromise = (async () => {
      if (!self.navigator || !self.navigator.storage || typeof self.navigator.storage.getDirectory !== 'function') {
        opfsEnabled = false;
        return null;
      }
      const root = await self.navigator.storage.getDirectory();
      return root.getDirectoryHandle(opfsDirName, { create: true });
    })().catch(() => {
      opfsDirPromise = null;
      opfsEnabled = false;
      return null;
    });
  }
  return opfsDirPromise;
}

async function readOpfsChunk(dir, cacheKey, expectedLen) {
  if (!dir || !cacheKey) return null;
  try {
    const fh = await dir.getFileHandle(cacheKey);
    const file = await fh.getFile();
    if (file.size <= 0 || (expectedLen && file.size !== expectedLen)) {
      return null;
    }
    const ab = await file.arrayBuffer();
    if (ab.byteLength <= 0 || (expectedLen && ab.byteLength !== expectedLen)) {
      return null;
    }
    return new Uint8Array(ab);
  } catch {
    return null;
  }
}

async function writeOpfsChunk(dir, cacheKey, bytes) {
  if (!dir || !cacheKey || !(bytes instanceof Uint8Array) || bytes.byteLength <= 0) return false;
  try {
    const fh = await dir.getFileHandle(cacheKey, { create: true });
    if (typeof fh.createSyncAccessHandle === 'function') {
      const syncHandle = await fh.createSyncAccessHandle();
      try {
        await syncHandle.truncate(0);
        let written = 0;
        while (written < bytes.byteLength) {
          const view = written === 0 ? bytes : bytes.subarray(written);
          const n = await syncHandle.write(view, { at: written });
          if (!(n > 0)) {
            throw new Error('Short OPFS sync write');
          }
          written += n;
        }
        await syncHandle.flush();
      } finally {
        try {
          await syncHandle.close();
        } catch {
          // ignore close error
        }
      }
      return true;
    }
    if (typeof fh.createWritable === 'function') {
      const writable = await fh.createWritable();
      try {
        await writable.write(bytes);
        await writable.close();
      } catch (err) {
        try {
          await writable.abort();
        } catch {
          // ignore abort error
        }
        throw err;
      }
      return true;
    }
    return false;
  } catch {
    return false;
  }
}

async function fetchRangeChunk(msg, signal) {
  const { url, start, end, expectedLen, fileSize = 0, name = '', sha256 = '' } = msg;
  const wantLen = expectedLen || Math.max(0, end - start);
  if (wantLen <= 0) {
    return { bytes: new Uint8Array(0), etag: '' };
  }
  const rangeHeader = `bytes=${start}-${end - 1}`;
  let activeEtag = !sha256 && isStrongEtag(msg.etag) ? msg.etag.trim() : '';
  let lastErr = null;

  for (let attempt = 0; attempt < MAX_FETCH_ATTEMPTS; attempt++) {
    if (signal.aborted) {
      throw new DOMException('Aborted', 'AbortError');
    }
    try {
      const headers = { Range: rangeHeader };
      if (activeEtag) headers['If-Range'] = activeEtag;
      const res = await fetch(url, {
        method: 'GET',
        mode: 'cors',
        cache: 'no-store', // Bypass Chromium's per-URL HTTP cache lock so workers fetch distinct Ranges truly in parallel
        headers,
        signal,
      });

      if (res.status === 206) {
        const respEtag = res.headers && res.headers.get ? res.headers.get('etag') : '';
        if (!sha256 && isStrongEtag(respEtag) && !activeEtag) {
          activeEtag = respEtag.trim();
        }
        const crHeader = res.headers && res.headers.get ? res.headers.get('content-range') : '';
        const crStart = parseContentRangeStart(crHeader);
        if (crStart !== null && crStart !== start) {
          throw new Error(`Mismatched 206 Content-Range start (${crStart} != ${start})`);
        }
        const ab = await res.arrayBuffer();
        const u8 = new Uint8Array(ab);
        if (u8.byteLength === wantLen) {
          return { bytes: u8, etag: activeEtag };
        }
        if (u8.byteLength > wantLen) {
          return { bytes: u8.slice(0, wantLen), etag: activeEtag };
        }
        throw new Error(`Short 206 range response (${u8.byteLength} < ${wantLen})`);
      }

      if (res.status === 200) {
        const clHeader = Number((res.headers && res.headers.get ? res.headers.get('content-length') : 0) || 0);
        const maxSafeFull = Math.max(MAX_FULL_200_BUFFER_BYTES, wantLen * 4);
        if (clHeader > maxSafeFull || (!clHeader && fileSize > maxSafeFull)) {
          if (res.body && typeof res.body.cancel === 'function') {
            res.body.cancel().catch(() => {});
          }
          if (activeEtag) {
            activeEtag = '';
            lastErr = new Error('Remote object changed or rejected If-Range; retrying Range fetch');
            continue;
          }
          throw new Error(`Server returned full 200 OK for large file (${name || url}); HTTP 206 Range required`);
        }
        const respEtag = res.headers && res.headers.get ? res.headers.get('etag') : '';
        if (!sha256 && isStrongEtag(respEtag)) activeEtag = respEtag.trim();
        const ab = await res.arrayBuffer();
        const u8 = new Uint8Array(ab);
        if (u8.byteLength >= end) {
          return { bytes: u8.slice(start, end), etag: activeEtag };
        }
        throw new Error(`Short 200 response (${u8.byteLength} < ${end})`);
      }

      if (res.status === 412 && activeEtag) {
        activeEtag = '';
        lastErr = new Error(`HTTP 412 precondition failed fetching ${name || url}`);
        continue;
      }
      if (res.status >= 400 && res.status < 500 && res.status !== 408 && res.status !== 429) {
        throw new Error(`HTTP ${res.status} fetching ${name || url}`);
      }
      lastErr = new Error(`HTTP ${res.status} fetching ${name || url}`);
    } catch (err) {
      if ((err && err.name === 'AbortError') || signal.aborted) {
        throw err && err.name === 'AbortError' ? err : new DOMException('Aborted', 'AbortError');
      }
      lastErr = err;
      const msgStr = String((err && err.message) || '');
      if (/HTTP 4\d\d/.test(msgStr) && !/HTTP 4(08|12|29)/.test(msgStr)) {
        throw err;
      }
    }
    if (attempt + 1 < MAX_FETCH_ATTEMPTS) {
      await sleep(180 * (attempt + 1), signal);
    }
  }
  throw lastErr || new Error(`Failed to fetch range ${rangeHeader} for ${name || url}`);
}

function toStandaloneBuffer(u8) {
  if (u8.byteOffset === 0 && u8.byteLength === u8.buffer.byteLength) {
    return u8.buffer;
  }
  return u8.buffer.slice(u8.byteOffset, u8.byteOffset + u8.byteLength);
}

async function handleFetchChunk(msg) {
  const { taskId, cacheKey, expectedLen, checkOpfsFirst = true, useOpfs = true } = msg;
  const controller = new AbortController();
  const state = {
    controller,
    transferBytes: Boolean(msg.transferBytes),
  };
  activeTasks.set(taskId, state);

  try {
    const dir = useOpfs && opfsEnabled ? await getOpfsDir() : null;
    if (controller.signal.aborted) {
      throw new DOMException('Aborted', 'AbortError');
    }

    // Fast path: chunk already exists in OPFS — zero network traffic!
    if (dir && checkOpfsFirst && cacheKey) {
      const cached = await readOpfsChunk(dir, cacheKey, expectedLen);
      if (controller.signal.aborted) {
        throw new DOMException('Aborted', 'AbortError');
      }
      if (cached) {
        if (state.transferBytes) {
          const buf = toStandaloneBuffer(cached);
          self.postMessage(
            {
              type: 'result',
              taskId,
              ok: true,
              fromCache: true,
              opfsWritten: false,
              size: cached.byteLength,
              bytes: buf,
            },
            [buf],
          );
        } else {
          self.postMessage({
            type: 'result',
            taskId,
            ok: true,
            fromCache: true,
            opfsWritten: false,
            size: cached.byteLength,
          });
        }
        return;
      }
    }

    const { bytes, etag } = await fetchRangeChunk(msg, controller.signal);
    if (controller.signal.aborted) {
      throw new DOMException('Aborted', 'AbortError');
    }

    // Persist to OPFS directly on this worker thread BEFORE transferring/detaching the buffer
    let opfsWritten = false;
    if (dir && cacheKey && bytes.byteLength > 0 && (!expectedLen || bytes.byteLength === expectedLen)) {
      opfsWritten = await writeOpfsChunk(dir, cacheKey, bytes);
    }

    if (controller.signal.aborted) {
      throw new DOMException('Aborted', 'AbortError');
    }

    const shouldTransfer = state.transferBytes || !opfsWritten;
    if (shouldTransfer) {
      const buf = toStandaloneBuffer(bytes);
      self.postMessage(
        {
          type: 'result',
          taskId,
          ok: true,
          fromCache: false,
          opfsWritten,
          size: bytes.byteLength,
          etag,
          bytes: buf,
        },
        [buf],
      );
    } else {
      self.postMessage({
        type: 'result',
        taskId,
        ok: true,
        fromCache: false,
        opfsWritten,
        size: bytes.byteLength,
        etag,
      });
    }
  } catch (err) {
    const aborted = Boolean((err && err.name === 'AbortError') || controller.signal.aborted);
    self.postMessage({
      type: 'result',
      taskId,
      ok: false,
      aborted,
      error: String((err && err.message) || err || 'Worker fetch failed'),
    });
  } finally {
    if (activeTasks.get(taskId) === state) {
      activeTasks.delete(taskId);
    }
  }
}

self.onmessage = (ev) => {
  const msg = ev && ev.data;
  if (!msg || typeof msg !== 'object') return;

  if (msg.type === 'init') {
    if (typeof msg.opfsDirName === 'string' && msg.opfsDirName) {
      opfsDirName = msg.opfsDirName;
    }
    if (msg.useOpfs !== undefined) {
      opfsEnabled = Boolean(msg.useOpfs);
    }
    opfsDirPromise = null;
    self.postMessage({ type: 'ready', opfsEnabled });
    return;
  }

  if (msg.type === 'fetchChunk') {
    handleFetchChunk(msg);
    return;
  }

  if (msg.type === 'promote') {
    const active = activeTasks.get(msg.taskId);
    if (active) {
      active.transferBytes = true;
    }
    return;
  }

  if (msg.type === 'cancel') {
    const active = activeTasks.get(msg.taskId);
    if (active) {
      active.controller.abort();
    }
    return;
  }

  if (msg.type === 'resetOpfs') {
    opfsDirPromise = null;
  }
};
