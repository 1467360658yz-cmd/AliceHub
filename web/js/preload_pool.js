/**
 * AliceHub Web Player — Multi-Threaded Preload Worker Pool & 2-Tier Priority Scheduler
 *
 * Coordinates Dedicated Web Workers (`./preload_worker.js`) for streaming games:
 *   - Tier 0 (`HOT`): In-game predictive lookahead triggered by live LAZYFS reads (sequential
 *     streams + random archive jump neighborhoods). LIFO recent-first so rapid scene changes
 *     always prioritize the latest scene, runs up to `min(2, workerCount)` threads even while
 *     a foreground read is active, and transfers `ArrayBuffer` zero-copy back to RAM cache.
 *   - Tier 1 (`IDLE`): Background archive warmup writing directly to OPFS on worker threads
 *     with ZERO main-thread payload allocation or GC. Yields immediately to foreground reads
 *     and hidden tabs, resuming instantaneously on event signal (0 ms polling delay).
 *   - Unified In-Flight Coalescing (`awaitInFlight(cacheKey)`): Foreground demand reads merge
 *     cleanly onto already-running worker fetches (upgrading them via `promote` to return bytes)
 *     so zero duplicate HTTP requests and zero OPFS read/write races ever occur.
 */

export const DEFAULT_PRELOAD_THREADS = 0; // 0 = auto based on CPU cores & mode
export const MAX_PRELOAD_THREADS = 6;
const MAX_HOT_QUEUE_LEN = 32;
const OPFS_REMOTE_CACHE_DIR = 'alicehub-remote-cache';

function clampInt(val, min, max) {
  const n = Math.floor(Number(val));
  if (!Number.isFinite(n)) return min;
  return Math.max(min, Math.min(max, n));
}

export function normalizeStreamPreloadThreads(raw) {
  if (raw === undefined || raw === null || raw === '' || raw === 'auto') {
    return DEFAULT_PRELOAD_THREADS;
  }
  const n = Math.floor(Number(raw));
  if (!Number.isFinite(n) || n <= 0) return DEFAULT_PRELOAD_THREADS;
  return clampInt(n, 1, MAX_PRELOAD_THREADS);
}

/**
 * Determine optimal OS Web Worker thread count for the given preload mode and device.
 */
export function getPreloadWorkerCount(
  mode = 'balanced',
  { hardwareConcurrency = undefined, saveData = undefined, explicitThreads = DEFAULT_PRELOAD_THREADS } = {},
) {
  const m = String(mode || 'balanced').trim().toLowerCase();
  if (m === 'off') return 0;

  const effectiveSaveData =
    saveData !== undefined
      ? Boolean(saveData)
      : Boolean(typeof navigator !== 'undefined' && navigator?.connection?.saveData);

  const explicit = normalizeStreamPreloadThreads(explicitThreads);
  if (explicit > 0) {
    return effectiveSaveData ? Math.min(2, explicit) : explicit;
  }

  const rawCores =
    hardwareConcurrency !== undefined
      ? Number(hardwareConcurrency)
      : Number((typeof navigator !== 'undefined' && navigator?.hardwareConcurrency) || 4);
  const cores = clampInt(rawCores || 4, 2, 16);

  if (m === 'aggressive') {
    return effectiveSaveData ? 2 : clampInt(Math.min(cores, MAX_PRELOAD_THREADS), 3, MAX_PRELOAD_THREADS);
  }
  // balanced
  return effectiveSaveData ? 1 : clampInt(Math.floor(cores / 2), 2, 4);
}

function defaultWorkerFactory() {
  if (typeof globalThis.Worker !== 'function') return null;
  try {
    return new globalThis.Worker(new URL('./preload_worker.js', import.meta.url));
  } catch {
    return null;
  }
}

/**
 * Create a 2-tier multi-threaded Web Worker pool for HTTP Range chunk preloading.
 */
export function createPreloadWorkerPool({
  workerCount = 2,
  useOpfs = true,
  opfsDirName = OPFS_REMOTE_CACHE_DIR,
  chunkStore = null,
  workerFactory = defaultWorkerFactory,
  fallbackFetchChunk = null,
  onStats = null,
} = {}) {
  const targetWorkers = clampInt(workerCount, 1, MAX_PRELOAD_THREADS);
  let stopped = false;
  let idlePaused = false;
  let hotPaused = false;
  let foregroundBusy = false;
  let nextTaskId = 1;
  let usingWorkers = false;

  // Worker slots: { id, worker, busyTaskId, failed }
  const slots = [];
  // Fallback async concurrency counter when Dedicated Workers are unavailable
  let fallbackActive = 0;

  // Tier 0 (HOT — LIFO pop from tail) & Tier 1 (IDLE — FIFO via head cursor)
  const hotQueue = [];
  const idleQueue = [];
  let idleHead = 0;
  let queuedIdleCount = 0;

  // O(1) dedup maps by sanitized cacheKey
  const queuedByKey = new Map(); // cacheKey -> task
  const inFlightByKey = new Map(); // cacheKey -> task
  const inFlightById = new Map(); // taskId -> task

  const stats = {
    workerCount: targetWorkers,
    usingWorkers: false,
    activeWorkers: 0,
    activeHot: 0,
    activeIdle: 0,
    queuedHot: 0,
    queuedIdle: 0,
    hotCompleted: 0,
    idleCompleted: 0,
    coalescedHits: 0,
    bytesFetched: 0,
    bytesFromCache: 0,
  };

  function sanitizeKey(raw) {
    return String(raw || '')
      .replace(/[^a-zA-Z0-9._-]/g, '_')
      .slice(0, 120);
  }

  function compactIdleQueue() {
    if (idleHead > 64 && idleHead * 2 >= idleQueue.length) {
      idleQueue.splice(0, idleHead);
      idleHead = 0;
    } else if (idleHead >= idleQueue.length) {
      idleQueue.length = 0;
      idleHead = 0;
    }
  }

  function syncQueueStats() {
    let activeHot = 0;
    let activeIdle = 0;
    for (const t of inFlightById.values()) {
      if (t.tier === 'hot') activeHot += 1;
      else activeIdle += 1;
    }
    stats.activeHot = activeHot;
    stats.activeIdle = activeIdle;
    stats.activeWorkers = inFlightById.size;
    stats.queuedHot = hotQueue.length;
    stats.queuedIdle = queuedIdleCount;
    stats.workerCount = usingWorkers ? slots.filter((s) => !s.failed).length : targetWorkers;
    stats.usingWorkers = usingWorkers;
    onStats?.({ ...stats });
  }

  function removeQueuedTask(task) {
    if (!task || task.state !== 'queued') return;
    task.state = 'removed';
    if (queuedByKey.get(task.cacheKey) === task) {
      queuedByKey.delete(task.cacheKey);
    }
    if (task.tier === 'hot') {
      const idx = hotQueue.indexOf(task);
      if (idx !== -1) hotQueue.splice(idx, 1);
    } else if (task.tier === 'idle') {
      queuedIdleCount = Math.max(0, queuedIdleCount - 1);
    }
    // IDLE tasks stay as tombstones in idleQueue and are skipped in O(1) on pop
  }

  function settleTask(task, outcome) {
    if (task.settled) return;
    task.settled = true;
    task.state = 'done';

    if (inFlightById.get(task.id) === task) inFlightById.delete(task.id);
    if (inFlightByKey.get(task.cacheKey) === task) inFlightByKey.delete(task.cacheKey);
    if (queuedByKey.get(task.cacheKey) === task) queuedByKey.delete(task.cacheKey);

    if (outcome.ok) {
      if (task.tier === 'hot') stats.hotCompleted += 1;
      else stats.idleCompleted += 1;

      if (outcome.fromCache) {
        stats.bytesFromCache += outcome.size || 0;
      } else {
        stats.bytesFetched += outcome.size || 0;
      }

      // Sync worker-written OPFS chunk into main-thread chunkStore LRU index (respecting clearEpoch!)
      const storeEpoch = typeof chunkStore?.getClearEpoch === 'function' ? chunkStore.getClearEpoch() : 0;
      const epochValid = task.clearEpoch === storeEpoch;
      if (epochValid && chunkStore && task.cacheKey) {
        if (outcome.opfsWritten && typeof chunkStore.registerExternalPut === 'function') {
          chunkStore.registerExternalPut(task.cacheKey, outcome.size || 0, task.clearEpoch);
        } else if (!outcome.fromCache && !outcome.opfsWritten && outcome.bytes instanceof Uint8Array) {
          // RAM fallback or OPFS-write-failed: persist via chunkStore.put()
          chunkStore.put(task.cacheKey, outcome.bytes).catch(() => {});
        }
      }
      if (!epochValid && outcome.opfsWritten && typeof chunkStore?.deleteExternalKey === 'function') {
        chunkStore.deleteExternalKey(task.cacheKey);
      }

      if (outcome.bytes instanceof Uint8Array && task.hotListeners.length > 0) {
        for (const fn of task.hotListeners) {
          try {
            fn(outcome.bytes, outcome);
          } catch {
            // non-fatal hot promotion listener error
          }
        }
      }
    }

    for (const waiter of task.waiters) {
      waiter.resolve(outcome);
    }
    task.waiters.length = 0;
    task.hotListeners.length = 0;
    syncQueueStats();
  }

  function handleWorkerMessage(slot, msg) {
    if (!msg || typeof msg !== 'object') return;
    if (msg.type !== 'result') return;

    const task = inFlightById.get(msg.taskId);
    if (slot.busyTaskId === msg.taskId) {
      slot.busyTaskId = 0;
    }
    if (!task) {
      pump();
      return;
    }

    const bytes = msg.bytes instanceof ArrayBuffer ? new Uint8Array(msg.bytes) : null;
    settleTask(task, {
      ok: Boolean(msg.ok),
      aborted: Boolean(msg.aborted),
      fromCache: Boolean(msg.fromCache),
      opfsWritten: Boolean(msg.opfsWritten),
      size: Number(msg.size || (bytes ? bytes.byteLength : 0)),
      etag: msg.etag || '',
      bytes,
      error: msg.error || '',
    });
    pump();
  }

  function handleWorkerError(slot, err) {
    slot.failed = true;
    const activeTaskId = slot.busyTaskId;
    slot.busyTaskId = 0;
    try {
      slot.worker?.terminate?.();
    } catch {
      // ignore
    }
    slot.worker = null;

    // If all workers died, switch cleanly to async fallback mode
    if (slots.every((s) => s.failed)) {
      usingWorkers = false;
    }

    if (activeTaskId) {
      const task = inFlightById.get(activeTaskId);
      if (task) {
        settleTask(task, {
          ok: false,
          aborted: false,
          fromCache: false,
          opfsWritten: false,
          size: 0,
          bytes: null,
          error: String(err?.message || err || 'Worker crashed'),
        });
      }
    }
    pump();
  }

  // Spawn Dedicated Web Workers if available
  if (typeof workerFactory === 'function') {
    for (let i = 0; i < targetWorkers; i++) {
      let worker = null;
      try {
        worker = workerFactory(i);
      } catch {
        worker = null;
      }
      if (!worker) break;
      const slot = { id: i, worker, busyTaskId: 0, failed: false };
      worker.onmessage = (ev) => handleWorkerMessage(slot, ev?.data ?? ev);
      worker.onerror = (err) => handleWorkerError(slot, err);
      try {
        worker.postMessage({
          type: 'init',
          useOpfs: Boolean(useOpfs && (chunkStore?.isOpfsEnabled ? chunkStore.isOpfsEnabled() : true)),
          opfsDirName,
        });
      } catch (err) {
        handleWorkerError(slot, err);
        continue;
      }
      slots.push(slot);
    }
    usingWorkers = slots.some((s) => !s.failed);
    stats.usingWorkers = usingWorkers;
    stats.workerCount = usingWorkers ? slots.filter((s) => !s.failed).length : targetWorkers;
  }

  function popNextTask() {
    // Tier 0 (HOT — LIFO: newest scene transition first)
    if (!hotPaused && hotQueue.length > 0) {
      const hotCap = foregroundBusy ? Math.min(2, targetWorkers) : targetWorkers;
      if (stats.activeHot < hotCap) {
        while (hotQueue.length > 0) {
          const task = hotQueue.pop();
          if (task && task.state === 'queued' && task.tier === 'hot') {
            if (queuedByKey.get(task.cacheKey) === task) queuedByKey.delete(task.cacheKey);
            return task;
          }
        }
      }
    }

    // Tier 1 (IDLE — FIFO: yields immediately to pause / foreground demand reads)
    if (!idlePaused && !foregroundBusy) {
      while (idleHead < idleQueue.length) {
        const task = idleQueue[idleHead++];
        if (task && task.state === 'queued' && task.tier === 'idle') {
          queuedIdleCount = Math.max(0, queuedIdleCount - 1);
          if (queuedByKey.get(task.cacheKey) === task) queuedByKey.delete(task.cacheKey);
          compactIdleQueue();
          return task;
        }
      }
      compactIdleQueue();
    }

    return null;
  }

  async function runFallbackTask(task) {
    fallbackActive += 1;
    const controller = new AbortController();
    task.fallbackController = controller;
    try {
      if (stopped || controller.signal.aborted) {
        settleTask(task, { ok: false, aborted: true, fromCache: false, opfsWritten: false, size: 0, bytes: null });
        return;
      }
      if (task.checkOpfsFirst && chunkStore && task.cacheKey) {
        const cached = await chunkStore.get(task.cacheKey, task.expectedLen, { bypassExternalPool: true });
        if (controller.signal.aborted || stopped) {
          settleTask(task, { ok: false, aborted: true, fromCache: false, opfsWritten: false, size: 0, bytes: null });
          return;
        }
        if (cached && cached.byteLength === task.expectedLen) {
          settleTask(task, {
            ok: true,
            aborted: false,
            fromCache: true,
            opfsWritten: false,
            size: cached.byteLength,
            bytes: task.transferBytes ? cached : null,
          });
          return;
        }
      }

      let bytes = null;
      let fromCache = false;
      if (typeof task.fallbackFn === 'function') {
        const res = await task.fallbackFn({
          signal: controller.signal,
          transferBytes: task.transferBytes,
          bypassExternalPool: true,
        });
        if (res instanceof Uint8Array) {
          bytes = res;
        } else if (res && typeof res === 'object') {
          bytes = res.bytes || null;
          fromCache = Boolean(res.fromCache);
        }
      } else if (typeof fallbackFetchChunk === 'function') {
        const res = await fallbackFetchChunk(task, controller.signal);
        bytes = res instanceof Uint8Array ? res : res?.bytes || null;
        fromCache = Boolean(res?.fromCache);
      } else if (typeof globalThis.fetch === 'function') {
        const res = await globalThis.fetch(task.url, {
          method: 'GET',
          mode: 'cors',
          cache: 'no-store',
          headers: { Range: `bytes=${task.start}-${task.end - 1}` },
          signal: controller.signal,
        });
        if (res.status !== 206 && res.status !== 200) {
          throw new Error(`HTTP ${res.status}`);
        }
        const ab = await res.arrayBuffer();
        const raw = new Uint8Array(ab);
        bytes = res.status === 200 ? raw.slice(task.start, task.end) : raw.slice(0, task.expectedLen);
      }

      if (controller.signal.aborted || stopped) {
        settleTask(task, { ok: false, aborted: true, fromCache: false, opfsWritten: false, size: 0, bytes: null });
        return;
      }

      if (!bytes && fromCache && task.transferBytes && chunkStore && task.cacheKey) {
        bytes = await chunkStore.get(task.cacheKey, task.expectedLen, { bypassExternalPool: true });
      }
      const size = bytes ? bytes.byteLength : task.expectedLen;
      if (bytes && !fromCache && chunkStore && task.cacheKey && bytes.byteLength === task.expectedLen) {
        await chunkStore.put(task.cacheKey, bytes).catch(() => {});
      }
      settleTask(task, {
        ok: Boolean(bytes || fromCache),
        aborted: false,
        fromCache,
        opfsWritten: false,
        size,
        bytes: task.transferBytes ? bytes : null,
      });
    } catch (err) {
      settleTask(task, {
        ok: false,
        aborted: Boolean(err?.name === 'AbortError' || controller.signal.aborted),
        fromCache: false,
        opfsWritten: false,
        size: 0,
        bytes: null,
        error: String(err?.message || err || 'Fallback fetch failed'),
      });
    } finally {
      fallbackActive = Math.max(0, fallbackActive - 1);
      pump();
    }
  }

  function dispatchTaskToSlot(slot, task) {
    task.state = 'inflight';
    task.slot = slot;
    task.clearEpoch = typeof chunkStore?.getClearEpoch === 'function' ? chunkStore.getClearEpoch() : 0;
    inFlightById.set(task.id, task);
    inFlightByKey.set(task.cacheKey, task);
    slot.busyTaskId = task.id;
    syncQueueStats();

    try {
      slot.worker.postMessage({
        type: 'fetchChunk',
        taskId: task.id,
        url: task.url,
        start: task.start,
        end: task.end,
        expectedLen: task.expectedLen,
        cacheKey: task.cacheKey,
        etag: task.etag || '',
        sha256: task.sha256 || '',
        fileSize: task.fileSize || 0,
        name: task.name || '',
        transferBytes: Boolean(task.transferBytes),
        checkOpfsFirst: Boolean(task.checkOpfsFirst),
        useOpfs: Boolean(useOpfs && (chunkStore?.isOpfsEnabled ? chunkStore.isOpfsEnabled() : true)),
      });
    } catch (err) {
      handleWorkerError(slot, err);
    }
  }

  function pump() {
    if (stopped) return;
    syncQueueStats();

    if (usingWorkers) {
      for (const slot of slots) {
        if (slot.failed || slot.busyTaskId !== 0) continue;
        const task = popNextTask();
        if (!task) break;
        dispatchTaskToSlot(slot, task);
      }
      return;
    }

    // Async fallback mode (e.g. Node unit tests or browsers without Worker)
    while (fallbackActive < targetWorkers) {
      const task = popNextTask();
      if (!task) break;
      task.state = 'inflight';
      task.clearEpoch = typeof chunkStore?.getClearEpoch === 'function' ? chunkStore.getClearEpoch() : 0;
      inFlightById.set(task.id, task);
      inFlightByKey.set(task.cacheKey, task);
      syncQueueStats();
      runFallbackTask(task);
    }
  }

  function createTask(desc, tier) {
    const cacheKey = sanitizeKey(desc.cacheKey);
    const task = {
      id: nextTaskId++,
      tier,
      state: 'queued',
      settled: false,
      url: desc.url,
      start: desc.start,
      end: desc.end,
      expectedLen: desc.expectedLen ?? Math.max(0, (desc.end || 0) - (desc.start || 0)),
      cacheKey,
      etag: desc.etag || '',
      sha256: desc.sha256 || '',
      fileSize: desc.fileSize || 0,
      name: desc.name || '',
      transferBytes: Boolean(desc.transferBytes ?? tier === 'hot'),
      checkOpfsFirst: Boolean(desc.checkOpfsFirst ?? true),
      fallbackFn: desc.fallbackFn || null,
      clearEpoch: 0,
      slot: null,
      fallbackController: null,
      waiters: [],
      hotListeners: typeof desc.onBytes === 'function' ? [desc.onBytes] : [],
    };
    return task;
  }

  function makeTaskPromise(task) {
    return new Promise((resolve) => {
      task.waiters.push({ resolve });
    });
  }

  function enqueueHot(desc, { deferPump = false } = {}) {
    if (stopped || !desc || !desc.url || !desc.cacheKey) {
      return Promise.resolve({ ok: false, aborted: true, fromCache: false, size: 0, bytes: null });
    }
    const cacheKey = sanitizeKey(desc.cacheKey);
    const expectedLen = desc.expectedLen ?? Math.max(0, (desc.end || 0) - (desc.start || 0));

    // 0a. Write-through pending-write fast path (OPFS enabled OR disabled): if main-thread
    //     chunkStore currently holds uncommitted bytes for this key, return them immediately
    //     without spawning a worker fetch or racing against a 0-byte OPFS file handle.
    if (desc.checkOpfsFirst !== false && chunkStore) {
      const pendingBytes = chunkStore.getPendingWrite?.(cacheKey, expectedLen);
      if (pendingBytes && pendingBytes.byteLength > 0 && (!expectedLen || pendingBytes.byteLength === expectedLen)) {
        const outcome = {
          ok: true,
          aborted: false,
          fromCache: true,
          opfsWritten: false,
          size: pendingBytes.byteLength,
          bytes: pendingBytes,
        };
        stats.hotCompleted += 1;
        stats.bytesFromCache += pendingBytes.byteLength;
        if (typeof desc.onBytes === 'function') {
          try {
            desc.onBytes(pendingBytes, outcome);
          } catch {
            // ignore
          }
        }
        syncQueueStats();
        return Promise.resolve(outcome);
      }
    }

    // 0b. Private-Browsing RAM-fallback fast path: if OPFS is disabled and chunkStore already holds
    //     this chunk in main-thread RAM, promote immediately without an unnecessary worker HTTP fetch!
    if (
      desc.checkOpfsFirst !== false &&
      chunkStore &&
      typeof chunkStore.isOpfsEnabled === 'function' &&
      !chunkStore.isOpfsEnabled() &&
      chunkStore.hasCached?.(cacheKey)
    ) {
      return chunkStore.get(cacheKey, expectedLen).then((cached) => {
        if (cached && cached.byteLength > 0 && (!expectedLen || cached.byteLength === expectedLen)) {
          const outcome = {
            ok: true,
            aborted: false,
            fromCache: true,
            opfsWritten: false,
            size: cached.byteLength,
            bytes: cached,
          };
          stats.hotCompleted += 1;
          stats.bytesFromCache += cached.byteLength;
          if (typeof desc.onBytes === 'function') {
            try {
              desc.onBytes(cached, outcome);
            } catch {
              // ignore
            }
          }
          syncQueueStats();
          return outcome;
        }
        return enqueueHot({ ...desc, checkOpfsFirst: false }, { deferPump: false });
      });
    }

    // 1. Already running in a worker -> promote to transfer bytes back for RAM cache!
    const active = inFlightByKey.get(cacheKey);
    if (active) {
      active.tier = 'hot';
      active.transferBytes = true;
      if (typeof desc.onBytes === 'function') active.hotListeners.push(desc.onBytes);
      if (active.slot?.worker && !active.slot.failed) {
        try {
          active.slot.worker.postMessage({ type: 'promote', taskId: active.id });
        } catch {
          // ignore
        }
      }
      return makeTaskPromise(active);
    }

    // 2. Already queued -> upgrade from IDLE or bump recency in HOT LIFO queue
    const existing = queuedByKey.get(cacheKey);
    if (existing) {
      if (existing.tier === 'hot') {
        const idx = hotQueue.indexOf(existing);
        if (idx !== -1) hotQueue.splice(idx, 1);
      } else {
        existing.tier = 'hot';
        queuedIdleCount = Math.max(0, queuedIdleCount - 1);
      }
      existing.transferBytes = true;
      existing.checkOpfsFirst = true;
      if (typeof desc.onBytes === 'function') existing.hotListeners.push(desc.onBytes);
      while (hotQueue.length >= MAX_HOT_QUEUE_LEN) {
        const stale = hotQueue.shift();
        if (stale && stale.state === 'queued') {
          if (queuedByKey.get(stale.cacheKey) === stale) queuedByKey.delete(stale.cacheKey);
          settleTask(stale, { ok: false, aborted: true, fromCache: false, opfsWritten: false, size: 0, bytes: null });
        }
      }
      hotQueue.push(existing);
      if (!deferPump) pump();
      return makeTaskPromise(existing);
    }

    // 3. Enforce bounded LIFO cap so rapid scene skips drop stale lookahead immediately
    while (hotQueue.length >= MAX_HOT_QUEUE_LEN) {
      const stale = hotQueue.shift();
      if (stale && stale.state === 'queued') {
        if (queuedByKey.get(stale.cacheKey) === stale) queuedByKey.delete(stale.cacheKey);
        settleTask(stale, { ok: false, aborted: true, fromCache: false, opfsWritten: false, size: 0, bytes: null });
      }
    }

    const task = createTask({ ...desc, transferBytes: true, checkOpfsFirst: true }, 'hot');
    queuedByKey.set(cacheKey, task);
    hotQueue.push(task);
    const p = makeTaskPromise(task);
    if (!deferPump) pump();
    return p;
  }

  function flush() {
    pump();
  }

  function enqueueIdle(desc) {
    if (stopped || !desc || !desc.url || !desc.cacheKey) {
      return Promise.resolve({ ok: false, aborted: true, fromCache: false, size: 0, bytes: null });
    }
    const cacheKey = sanitizeKey(desc.cacheKey);

    const active = inFlightByKey.get(cacheKey);
    if (active) return makeTaskPromise(active);

    const existing = queuedByKey.get(cacheKey);
    if (existing) return makeTaskPromise(existing);

    const task = createTask(
      {
        ...desc,
        transferBytes: Boolean(desc.transferBytes),
        checkOpfsFirst: desc.checkOpfsFirst !== undefined ? Boolean(desc.checkOpfsFirst) : true,
      },
      'idle',
    );
    queuedByKey.set(cacheKey, task);
    idleQueue.push(task);
    queuedIdleCount += 1;
    const p = makeTaskPromise(task);
    pump();
    return p;
  }

  /**
   * Coalesce a foreground demand read onto an in-flight worker download (upgrading it to return
   * `Uint8Array` bytes directly). If the chunk is merely waiting in a queue, dequeue it so the
   * foreground read fetches it immediately with zero queueing delay and zero duplicate worker I/O.
   * Returns `Promise<Uint8Array | null>`.
   */
  function awaitInFlight(rawCacheKey) {
    if (stopped || !rawCacheKey) return null;
    const cacheKey = sanitizeKey(rawCacheKey);

    const active = inFlightByKey.get(cacheKey);
    if (active) {
      stats.coalescedHits += 1;
      active.transferBytes = true;
      if (active.slot?.worker && !active.slot.failed) {
        try {
          active.slot.worker.postMessage({ type: 'promote', taskId: active.id });
        } catch {
          // ignore
        }
      }
      return makeTaskPromise(active).then((res) => (res && res.ok && res.bytes instanceof Uint8Array ? res.bytes : null));
    }

    const queued = queuedByKey.get(cacheKey);
    if (queued) {
      removeQueuedTask(queued);
      settleTask(queued, { ok: false, aborted: true, fromCache: false, opfsWritten: false, size: 0, bytes: null });
    }
    return null;
  }

  function isInFlight(rawCacheKey) {
    if (!rawCacheKey) return false;
    return inFlightByKey.has(sanitizeKey(rawCacheKey));
  }

  function setIdlePaused(paused) {
    const next = Boolean(paused);
    if (idlePaused === next) return;
    idlePaused = next;
    if (!idlePaused) pump();
  }

  function setHotPaused(paused) {
    const next = Boolean(paused);
    if (hotPaused === next) return;
    hotPaused = next;
    if (!hotPaused) pump();
  }

  function setForegroundBusy(busy) {
    const next = Boolean(busy);
    if (foregroundBusy === next) return;
    foregroundBusy = next;
    if (!foregroundBusy) pump();
  }

  /**
   * Cancel all queued & in-flight tasks and wait for workers to release any OPFS handles
   * (used by chunkStore.clear() so directory deletion never races an active worker write).
   */
  async function cancelAllAndDrain() {
    for (const task of Array.from(queuedByKey.values())) {
      removeQueuedTask(task);
      settleTask(task, { ok: false, aborted: true, fromCache: false, opfsWritten: false, size: 0, bytes: null });
    }
    hotQueue.length = 0;
    idleQueue.length = 0;
    idleHead = 0;
    queuedIdleCount = 0;

    const pending = [];
    for (const task of Array.from(inFlightById.values())) {
      pending.push(makeTaskPromise(task));
      if (task.slot?.worker && !task.slot.failed) {
        try {
          task.slot.worker.postMessage({ type: 'cancel', taskId: task.id });
        } catch {
          // ignore
        }
      }
      if (task.fallbackController) {
        try {
          task.fallbackController.abort();
        } catch {
          // ignore
        }
      }
    }
    if (pending.length > 0) {
      await Promise.race([
        Promise.allSettled(pending),
        new Promise((resolve) => setTimeout(resolve, 1500)),
      ]);
    }
    for (const slot of slots) {
      if (slot.worker && !slot.failed) {
        try {
          slot.worker.postMessage({ type: 'resetOpfs' });
        } catch {
          // ignore
        }
      }
    }
    syncQueueStats();
  }

  function stop() {
    if (stopped) return;
    stopped = true;
    for (const task of Array.from(queuedByKey.values())) {
      removeQueuedTask(task);
      settleTask(task, { ok: false, aborted: true, fromCache: false, opfsWritten: false, size: 0, bytes: null });
    }
    hotQueue.length = 0;
    idleQueue.length = 0;
    idleHead = 0;
    queuedIdleCount = 0;
    for (const task of Array.from(inFlightById.values())) {
      if (task.fallbackController) {
        try {
          task.fallbackController.abort();
        } catch {
          // ignore
        }
      }
      settleTask(task, { ok: false, aborted: true, fromCache: false, opfsWritten: false, size: 0, bytes: null });
    }
    for (const slot of slots) {
      if (slot.worker) {
        try {
          slot.worker.terminate();
        } catch {
          // ignore
        }
        slot.worker = null;
      }
      slot.busyTaskId = 0;
      slot.failed = true;
    }
    usingWorkers = false;
    syncQueueStats();
  }

  function resetOpfs() {
    for (const slot of slots) {
      if (slot.worker && !slot.failed) {
        try {
          slot.worker.postMessage({ type: 'resetOpfs' });
        } catch {
          // ignore
        }
      }
    }
  }

  return {
    enqueueHot,
    enqueueIdle,
    flush,
    awaitInFlight,
    isInFlight,
    setIdlePaused,
    setHotPaused,
    setForegroundBusy,
    cancelAllAndDrain,
    resetOpfs,
    stop,
    getStats: () => ({ ...stats }),
    isUsingWorkers: () => usingWorkers,
    getWorkerCount: () => stats.workerCount,
  };
}
