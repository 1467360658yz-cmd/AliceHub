/**
 * AliceHub Web Player — Asyncify Streaming LAZYFS for Emscripten 7.0.5
 *
 * - Files < LAZY_THRESHOLD (16 MiB) are written directly into Emscripten MEMFS for zero-latency sync I/O.
 * - Files >= LAZY_THRESHOLD (e.g. 2GB–8GB .afa / .ald / .alk / .aar / .dlf) are mounted as custom FS nodes
 *   backed by a shared 16 MiB LRU chunk cache (1 MiB chunks) reading via File.slice().arrayBuffer().
 * - Strictly implements the Emscripten 7.0.5 Asyncify rewind protocol:
 *     - Cache hit: synchronous copy into WASM buffer.
 *     - Cache miss (Asyncify.state !== 2): Asyncify.handleSleep((wakeUp) => fetch().then(..., ...)) and return 0.
 *     - Rewind (Asyncify.state === 2): call Asyncify.handleSleep(() => {}) FIRST, check error flag
 *       (throw FS.ErrnoError(29) EIO on failure), copy from cache into buffer, return bytes read.
 */

export const LAZY_THRESHOLD = 16 * 1024 * 1024; // 16 MiB
export const DEFAULT_MAX_MEMFS_BYTES = 64 * 1024 * 1024; // 64 MiB cumulative MEMFS budget
export const DEFAULT_CHUNK_SIZE = 256 * 1024; // 256 KiB (4x lower read amplification for random audio/SE reads)
export const DEFAULT_CACHE_BYTES = 48 * 1024 * 1024; // 48 MiB shared LRU cache (192 chunks)
export const DEFAULT_REMOTE_PREFETCH_WINDOW = 4; // Adaptive up to 1 MiB sliding lookahead for HTTP Range streaming
export const IOVEC_LOOKAHEAD_BYTES = 16384; // Covers musl stdio BUFSIZ (1024) + multi-iovec fd_read tail
const MEMFS_LOAD_CONCURRENCY = 8;

const ERRNO_EINVAL = 28;
const ERRNO_EIO = 29;
const MODE_LAZY_REG = 0o100444; // S_IFREG | 0444 (read-only regular file)

export class ChunkLruCache {
  constructor(maxBytes = DEFAULT_CACHE_BYTES) {
    this.maxBytes = Math.max(1, maxBytes);
    this.currentBytes = 0;
    this.map = new Map(); // key -> Uint8Array
    this.stats = { hits: 0, misses: 0, evictions: 0, prefetches: 0, promoted: 0 };
  }

  get(key) {
    const val = this.map.get(key);
    if (val === undefined) return undefined;
    // Refresh recency (move to MRU end)
    this.map.delete(key);
    this.map.set(key, val);
    this.stats.hits += 1;
    return val;
  }

  has(key) {
    return this.map.has(key);
  }

  set(key, bytes) {
    const existing = this.map.get(key);
    if (existing !== undefined) {
      this.currentBytes -= existing.byteLength;
      this.map.delete(key);
    }
    this.map.set(key, bytes);
    this.currentBytes += bytes.byteLength;
    while (this.currentBytes > this.maxBytes && this.map.size > 1) {
      const oldestKey = this.map.keys().next().value;
      const oldestVal = this.map.get(oldestKey);
      this.map.delete(oldestKey);
      this.currentBytes -= oldestVal.byteLength;
      this.stats.evictions += 1;
    }
  }

  clear() {
    this.map.clear();
    this.currentBytes = 0;
  }
}

export function ensureFsDir(FS, fullPath) {
  if (!fullPath || fullPath === '/') return;
  const parts = fullPath.split('/').filter(Boolean);
  let cur = '';
  for (const part of parts) {
    cur += `/${part}`;
    try {
      FS.mkdir(cur);
    } catch (err) {
      // Ignore EEXIST (errno 20)
      if (!err || (err.errno !== 20 && err.code !== 'EEXIST')) {
        let isDir = false;
        try {
          const st = FS.stat(cur);
          isDir = typeof FS.isDir === 'function' ? FS.isDir(st.mode) : (st.mode & 0o170000) === 0o040000;
        } catch {
          isDir = false;
        }
        if (!isDir) throw err;
      }
    }
  }
}

/**
 * Create a LAZYFS controller bound to an Emscripten FS + Asyncify instance.
 */
export function createLazyFs(FS, options = {}) {
  const {
    Asyncify = globalThis.Asyncify,
    threshold = LAZY_THRESHOLD,
    maxMemfsBytes = DEFAULT_MAX_MEMFS_BYTES,
    chunkSize = DEFAULT_CHUNK_SIZE,
    cacheBytes = DEFAULT_CACHE_BYTES,
    lookaheadBytes = undefined,
    remotePrefetchWindow = DEFAULT_REMOTE_PREFETCH_WINDOW,
    onChunkAccess = null,
  } = options;

  const cache = new ChunkLruCache(cacheBytes);
  const effectiveRemoteWindow = Math.max(0, Math.min(8, Math.floor(Number(remotePrefetchWindow ?? DEFAULT_REMOTE_PREFETCH_WINDOW))));
  // Leave room for at least 1 extra lookahead chunk (plus unaligned boundary span) so LRU never evicts firstChunk.
  const maxSingleReadBytes = Math.max(
    chunkSize,
    Math.min(Math.floor(cache.maxBytes / 2), Math.max(chunkSize, cache.maxBytes - 2 * chunkSize)),
  );
  const effectiveLookaheadBytes =
    typeof lookaheadBytes === 'number'
      ? Math.max(0, Math.min(lookaheadBytes, chunkSize))
      : Math.min(IOVEC_LOOKAHEAD_BYTES, Math.floor(chunkSize / 8));
  const inFlight = new Map(); // key -> Promise<Uint8Array>
  const fileToNodes = new WeakMap(); // file -> Array<node>
  let disposed = false;
  let nextNodeKey = 1;

  function makeErrnoError(errno) {
    if (typeof FS.ErrnoError === 'function') {
      return new FS.ErrnoError(errno);
    }
    const err = new Error(`FS ErrnoError(${errno})`);
    err.errno = errno;
    return err;
  }

  function makeChunkKey(nodeId, chunkIdx) {
    return `${nodeId}:${chunkIdx}`;
  }

  function fetchChunkDedup(node, idx, { background = false } = {}) {
    const key = makeChunkKey(node._lazyId, idx);
    const cached = cache.map.get(key);
    if (cached) return Promise.resolve(cached);
    const existing = inFlight.get(key);
    if (existing) return existing;
    const start = idx * chunkSize;
    const end = Math.min(start + chunkSize, node._lazySize);
    const expectedLen = end - start;
    const promise = readSlice(node._lazyFile, start, end, { background })
      .then((data) => {
        if (expectedLen > 0 && (!data || data.byteLength < expectedLen)) {
          throw new Error(`Short LAZYFS chunk read (${data ? data.byteLength : 0} < ${expectedLen})`);
        }
        if (!disposed) {
          cache.set(key, data);
        }
        return data;
      })
      .finally(() => {
        inFlight.delete(key);
      });
    inFlight.set(key, promise);
    return promise;
  }

  function maybePrefetchNext(node, firstChunk, lastChunk, { isMiss = false } = {}) {
    if (disposed) return;
    const prevLast = node._lazyLastChunk;
    const isSeq = prevLast !== undefined && firstChunk <= prevLast + 1 && lastChunk >= prevLast;
    const isJump = prevLast !== undefined && !isSeq;
    node._lazyLastChunk = lastChunk;
    node._lazySeqStreak = isSeq ? (node._lazySeqStreak || 0) + 1 : 0;

    const isRemote = Boolean(node._lazyFile?.isRemoteRangeFile);
    if (typeof onChunkAccess === 'function') {
      try {
        const handled = onChunkAccess({
          nodeId: node._lazyId,
          file: node._lazyFile,
          firstChunk,
          lastChunk,
          chunkSize,
          fileSize: node._lazySize,
          seqStreak: node._lazySeqStreak,
          isMiss,
          isJump,
          isRemote,
        });
        if (handled === true && isRemote) {
          return;
        }
      } catch {
        // Non-fatal observer/preloader callback error
      }
    }

    let aheadCount = 0;
    if (isRemote) {
      if (effectiveRemoteWindow <= 0) return;
      if (node._lazySeqStreak >= 2) {
        aheadCount = effectiveRemoteWindow;
      } else if (node._lazySeqStreak === 1) {
        aheadCount = Math.min(2, effectiveRemoteWindow);
      } else if (firstChunk === 0 && node._lazySize > chunkSize && node._lazySize <= 4 * 1024 * 1024) {
        // Warm chunk 1 immediately on opening medium streaming audio/CG files so playback starts stutter-free
        aheadCount = 1;
      }
    } else if (node._lazySeqStreak >= 2) {
      aheadCount = 2;
    } else if (node._lazySeqStreak >= 1) {
      aheadCount = 1;
    }

    if (aheadCount <= 0) return;
    // Never prefetch more than 1/4 of the RAM LRU cache in a single burst
    const maxSafeAhead = Math.max(1, Math.floor(cache.maxBytes / (chunkSize * 4)));
    aheadCount = Math.min(aheadCount, maxSafeAhead);

    for (let step = 1; step <= aheadCount; step++) {
      const nextIdx = lastChunk + step;
      if (nextIdx * chunkSize >= node._lazySize) break;
      const key = makeChunkKey(node._lazyId, nextIdx);
      if (cache.has(key) || inFlight.has(key)) continue;
      cache.stats.prefetches += 1;
      fetchChunkDedup(node, nextIdx, { background: isRemote }).catch(() => {
        // Speculative prefetch failures are non-fatal; foreground read will retry if needed
      });
    }
  }

  async function readSlice(file, start, end, { background = false } = {}) {
    if (typeof file.slice === 'function') {
      const sliced = file.isRemoteRangeFile ? file.slice(start, end, { background }) : file.slice(start, end);
      const buf = await sliced.arrayBuffer();
      return new Uint8Array(buf);
    }
    if (file instanceof Uint8Array) {
      return file.subarray(start, end);
    }
    throw new Error('LAZYFS source file does not support slice().arrayBuffer()');
  }

  function copyCachedRange(node, buffer, offset, readPos, toRead) {
    let copied = 0;
    while (copied < toRead) {
      const absPos = readPos + copied;
      const chunkIdx = Math.floor(absPos / chunkSize);
      const chunk = cache.get(makeChunkKey(node._lazyId, chunkIdx));
      if (!chunk) {
        break;
      }
      const chunkOff = absPos - chunkIdx * chunkSize;
      const avail = chunk.byteLength - chunkOff;
      if (avail <= 0) break;
      const take = Math.min(toRead - copied, avail);
      buffer.set(chunk.subarray(chunkOff, chunkOff + take), offset + copied);
      copied += take;
    }
    return copied;
  }

  const lazyNodeOps = {
    getattr(node) {
      const size = node._lazySize;
      const ts = node._lazyMtime || new Date();
      return {
        dev: 1,
        ino: node.id || node._lazyId,
        mode: node.mode || MODE_LAZY_REG,
        nlink: 1,
        uid: 0,
        gid: 0,
        rdev: 0,
        size,
        atime: ts,
        mtime: ts,
        ctime: ts,
        blksize: 4096,
        blocks: Math.ceil(size / 4096),
      };
    },
    setattr() {
      // Read-only mounted game file — ignore metadata updates safely
    },
  };

  const lazyStreamOps = {
    llseek(stream, offset, whence) {
      const size = stream.node._lazySize;
      let position = offset;
      if (whence === 1) {
        position += stream.position || 0;
      } else if (whence === 2) {
        position += size;
      } else if (whence !== 0) {
        throw makeErrnoError(ERRNO_EINVAL);
      }
      if (position < 0) {
        throw makeErrnoError(ERRNO_EINVAL);
      }
      return position;
    },

    read(stream, buffer, offset, length, position) {
      const node = stream.node;
      const fileSize = node._lazySize;
      const hasPosition = position !== undefined;
      const readPos = hasPosition ? position : (stream.position || 0);

      const asyncify = typeof Asyncify === 'function' ? Asyncify() : Asyncify;
      const isRewinding = Boolean(asyncify && asyncify.state === 2);

      // Rewind path MUST stop rewinding FIRST via Asyncify.handleSleep(() => {})
      if (isRewinding) {
        asyncify.handleSleep(() => {});
        if (node._lazyError) {
          node._lazyError = null;
          throw makeErrnoError(ERRNO_EIO);
        }
        if (readPos >= fileSize || length <= 0) {
          return 0;
        }
        const toRead = Math.min(length, fileSize - readPos, maxSingleReadBytes);
        const copied = copyCachedRange(node, buffer, offset, readPos, toRead);
        if (copied === 0 && toRead > 0) {
          throw makeErrnoError(ERRNO_EIO);
        }
        if (!hasPosition) {
          stream.position = readPos + copied;
        }
        return copied;
      }

      // Normal path
      if (readPos >= fileSize || length <= 0) {
        return 0;
      }

      const toRead = Math.min(length, fileSize - readPos, maxSingleReadBytes);
      const firstChunk = Math.floor(readPos / chunkSize);
      const lastChunk = Math.floor((readPos + toRead - 1) / chunkSize);

      // Check cache for all needed chunks; pin hits via get() so LRU keeps them warm
      const missing = [];
      for (let idx = firstChunk; idx <= lastChunk; idx++) {
        const key = makeChunkKey(node._lazyId, idx);
        if (!cache.has(key)) {
          missing.push(idx);
        } else {
          cache.get(key);
        }
      }

      // Multi-iovec fd_read guard: musl stdio fread() issues readv(iov[0]=userBuf, iov[1]=BUFSIZ).
      // Emscripten's FS.read passes numeric `stream.position` as `position` for sequential reads,
      // so match either `position === undefined` OR `position === (stream.position || 0)`.
      // Including lastChunk + 1 ensures Asyncify unwinds BEFORE stream.position mutates.
      if (
        (!hasPosition || readPos === (stream.position || 0)) &&
        effectiveLookaheadBytes > 0 &&
        asyncify &&
        typeof asyncify.handleSleep === 'function'
      ) {
        const nextChunk = lastChunk + 1;
        const nextChunkStart = nextChunk * chunkSize;
        if (
          nextChunkStart < fileSize &&
          nextChunkStart - (readPos + toRead) <= effectiveLookaheadBytes &&
          (nextChunk - firstChunk + 1) * chunkSize <= cache.maxBytes &&
          !cache.has(makeChunkKey(node._lazyId, nextChunk))
        ) {
          missing.push(nextChunk);
        }
      }

      if (missing.length === 0) {
        // Fast synchronous cache hit
        const copied = copyCachedRange(node, buffer, offset, readPos, toRead);
        if (!hasPosition) {
          stream.position = readPos + copied;
        }
        maybePrefetchNext(node, firstChunk, lastChunk, { isMiss: false });
        return copied;
      }

      // Cache miss — suspend via Asyncify and fetch missing chunk(s)
      cache.stats.misses += missing.length;
      if (!asyncify || typeof asyncify.handleSleep !== 'function') {
        throw makeErrnoError(ERRNO_EIO);
      }

      node._lazyError = null;
      asyncify.handleSleep((wakeUp) => {
        Promise.all(missing.map((idx) => fetchChunkDedup(node, idx))).then(
          () => {
            if (disposed) return;
            maybePrefetchNext(node, firstChunk, lastChunk, { isMiss: true });
            wakeUp(0);
          },
          (err) => {
            if (disposed) return;
            node._lazyError = err || new Error('LAZYFS slice read failed');
            wakeUp(0);
          },
        );
      });
      return 0;
    },
  };

  function mountLazyFile(mountPath, file) {
    const slashIdx = mountPath.lastIndexOf('/');
    const dirPath = slashIdx > 0 ? mountPath.slice(0, slashIdx) : '/';
    const fileName = mountPath.slice(slashIdx + 1);
    ensureFsDir(FS, dirPath);

    const parent = FS.lookupPath(dirPath).node;
    // Replace existing node cleanly if present
    if (parent && parent.contents && Object.prototype.hasOwnProperty.call(parent.contents, fileName)) {
      try {
        FS.unlink(mountPath);
      } catch {
        delete parent.contents[fileName];
      }
    }

    const fileSize = typeof file.size === 'number' ? file.size : file.byteLength || 0;
    const node = FS.createNode(parent, fileName, MODE_LAZY_REG, 0);
    node.node_ops = lazyNodeOps;
    node.stream_ops = lazyStreamOps;
    node._lazyId = nextNodeKey++;
    node._lazyFile = file;
    node._lazySize = fileSize;
    node._lazyMtime = file.lastModified ? new Date(file.lastModified) : new Date();
    node._lazyError = null;

    // Ensure MEMFS readdir() discovers this node alongside regular files
    if (parent && parent.contents && typeof parent.contents === 'object') {
      parent.contents[fileName] = node;
    }
    if (file && (typeof file === 'object' || typeof file === 'function')) {
      let list = fileToNodes.get(file);
      if (!list) {
        list = [];
        fileToNodes.set(file, list);
      }
      list.push(node);
    }
    return node;
  }

  /**
   * Promote a worker-prefetched chunk directly into LAZYFS's synchronous RAM LRU cache
   * so upcoming WASM reads complete in 0 ms without Asyncify unwind/OPFS latency.
   */
  function promoteChunk(file, chunkIdx, bytes) {
    if (disposed || !file || !(bytes instanceof Uint8Array) || bytes.byteLength <= 0) return false;
    const idx = Math.floor(Number(chunkIdx));
    if (!Number.isFinite(idx) || idx < 0) return false;
    const nodes = fileToNodes.get(file);
    if (!nodes || nodes.length === 0) return false;
    let promotedAny = false;
    for (const node of nodes) {
      const start = idx * chunkSize;
      if (start >= node._lazySize) continue;
      const expectedLen = Math.min(chunkSize, node._lazySize - start);
      if (bytes.byteLength !== expectedLen) continue;
      const key = makeChunkKey(node._lazyId, idx);
      if (cache.has(key)) {
        promotedAny = true;
        continue;
      }
      cache.set(key, bytes);
      cache.stats.prefetches += 1;
      cache.stats.promoted += 1;
      promotedAny = true;
    }
    return promotedAny;
  }

  function hasCachedChunk(file, chunkIdx) {
    if (disposed || !file) return false;
    const idx = Math.floor(Number(chunkIdx));
    if (!Number.isFinite(idx) || idx < 0) return false;
    const nodes = fileToNodes.get(file);
    if (!nodes || nodes.length === 0) return false;
    for (const node of nodes) {
      if (cache.has(makeChunkKey(node._lazyId, idx))) return true;
    }
    return false;
  }

  /**
   * Mount a map/iterable of [relPath, File | Blob | Uint8Array] under `mountRoot` (default `/game`).
   * Small files (< threshold) go into MEMFS up to the cumulative `maxMemfsBytes` budget (smallest
   * files prioritized so config/scripts stay in MEMFS); large or overflow files use LAZYFS nodes.
   */
  async function mountGameFiles(filesIterable, mountRoot = '/game', onProgress = null) {
    const cleanRoot = mountRoot.replace(/\/+$/, '') || '/game';
    ensureFsDir(FS, cleanRoot);

    const rawEntries = filesIterable instanceof Map ? Array.from(filesIterable.entries()) : Array.from(filesIterable);
    const smallCandidates = [];
    const lazyQueue = [];

    for (let i = 0; i < rawEntries.length; i++) {
      const [relPath, file] = rawEntries[i];
      const normalized = String(relPath || '').replace(/\\/g, '/').replace(/^\/+/, '');
      const segments = normalized.split('/');
      if (!normalized || normalized.includes('\0') || segments.includes('..')) continue;

      const fullPath = `${cleanRoot}/${normalized}`;
      const size = typeof file.size === 'number' ? file.size : file.byteLength || 0;

      // Always keep RemoteRangeFile entries lazy so streaming launches never eagerly
      // download multi-MB remote archives/movies/overlays into MEMFS before boot.
      if (file?.isRemoteRangeFile || size >= threshold) {
        lazyQueue.push({ normalized, fullPath, file, size });
      } else {
        smallCandidates.push({ normalized, fullPath, file, size });
      }
    }

    // Prioritize smallest files for MEMFS so .ini / .gr / .ain / small assets never spill to LAZYFS
    smallCandidates.sort((a, b) => a.size - b.size);
    const memfsQueue = [];
    let memfsBytes = 0;
    const budget = Math.max(0, Number(maxMemfsBytes) || 0);
    for (const item of smallCandidates) {
      if (memfsBytes + item.size <= budget) {
        memfsBytes += item.size;
        memfsQueue.push(item);
      } else {
        lazyQueue.push(item);
      }
    }

    const totalValid = lazyQueue.length + memfsQueue.length;
    let doneCount = 0;
    let memfsCount = 0;
    let lazyCount = 0;

    for (const item of lazyQueue) {
      if (disposed) break;
      mountLazyFile(item.fullPath, item.file);
      lazyCount += 1;
      doneCount += 1;
      if (typeof onProgress === 'function') {
        onProgress(doneCount, totalValid, item.normalized);
      }
    }

    let cursor = 0;
    let firstError = null;
    const workerCount = Math.min(MEMFS_LOAD_CONCURRENCY, memfsQueue.length);
    async function memfsWorker() {
      while (!disposed && !firstError && cursor < memfsQueue.length) {
        const item = memfsQueue[cursor++];
        try {
          const bytes =
            item.file instanceof Uint8Array
              ? item.file
              : new Uint8Array(await item.file.arrayBuffer());
          if (disposed || firstError) break;
          const slashIdx = item.fullPath.lastIndexOf('/');
          const dirPath = slashIdx > 0 ? item.fullPath.slice(0, slashIdx) : '/';
          ensureFsDir(FS, dirPath);
          FS.writeFile(item.fullPath, bytes);
          memfsCount += 1;
          doneCount += 1;
          if (typeof onProgress === 'function') {
            onProgress(doneCount, totalValid, item.normalized);
          }
        } catch (err) {
          if (!firstError) firstError = err;
          return;
        }
      }
    }

    if (workerCount > 0) {
      await Promise.all(Array.from({ length: workerCount }, () => memfsWorker()));
      if (firstError) throw firstError;
    }

    return { total: memfsCount + lazyCount, memfsCount, lazyCount };
  }

  return {
    cache,
    threshold,
    maxMemfsBytes,
    chunkSize,
    mountLazyFile,
    mountGameFiles,
    promoteChunk,
    hasCachedChunk,
    dispose() {
      disposed = true;
      inFlight.clear();
      cache.clear();
    },
  };
}
