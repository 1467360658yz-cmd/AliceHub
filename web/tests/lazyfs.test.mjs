import { describe, it } from 'node:test';
import assert from 'node:assert/strict';

import { ChunkLruCache, createLazyFs } from '../js/lazyfs.js';

class MockErrnoError extends Error {
  constructor(errno) {
    super(`ErrnoError(${errno})`);
    this.errno = errno;
  }
}

function createMockEmscriptenFS() {
  let nextId = 1;
  const root = { id: nextId++, name: '/', mode: 0o040777, contents: {}, parent: null };

  function resolveDir(path) {
    const parts = path.split('/').filter(Boolean);
    let cur = root;
    for (const p of parts) {
      if (!cur.contents[p]) throw new MockErrnoError(44);
      cur = cur.contents[p];
    }
    return cur;
  }

  return {
    root,
    ErrnoError: MockErrnoError,
    writtenMemfsFiles: new Map(),
    mkdir(path) {
      const parts = path.split('/').filter(Boolean);
      const name = parts.pop();
      const parent = resolveDir('/' + parts.join('/'));
      if (parent.contents[name]) throw new MockErrnoError(20);
      parent.contents[name] = { id: nextId++, name, mode: 0o040777, contents: {}, parent };
    },
    stat(path) {
      const node = resolveDir(path);
      return { mode: node.mode };
    },
    isDir(mode) {
      return (mode & 0o170000) === 0o040000;
    },
    lookupPath(path) {
      return { node: resolveDir(path) };
    },
    createNode(parent, name, mode) {
      return { id: nextId++, name, mode, parent };
    },
    unlink(path) {
      const parts = path.split('/').filter(Boolean);
      const name = parts.pop();
      const parent = resolveDir('/' + parts.join('/'));
      delete parent.contents[name];
    },
    writeFile(path, bytes) {
      const parts = path.split('/').filter(Boolean);
      const name = parts.pop();
      const parent = resolveDir('/' + parts.join('/'));
      const node = { id: nextId++, name, mode: 0o100666, contents: bytes, parent };
      parent.contents[name] = node;
      this.writtenMemfsFiles.set(path, bytes);
    },
  };
}

function createMockAsyncify() {
  return {
    state: 0, // 0 = Normal, 1 = Unwinding, 2 = Rewinding
    sleepCalls: 0,
    rewindStops: 0,
    pendingWake: null,
    handleSleep(fn) {
      if (this.state === 2) {
        this.rewindStops += 1;
        this.state = 0;
        return 0;
      }
      this.sleepCalls += 1;
      this.state = 1;
      this.pendingWake = new Promise((resolve) => {
        fn((val) => {
          this.state = 2;
          resolve(val);
        });
      });
      return 0;
    },
  };
}

function makeSliceableFile(bytes, { fail = false } = {}) {
  let sliceCalls = 0;
  return {
    size: bytes.byteLength,
    lastModified: 1700000000000,
    get sliceCalls() {
      return sliceCalls;
    },
    async arrayBuffer() {
      return bytes.buffer.slice(bytes.byteOffset, bytes.byteOffset + bytes.byteLength);
    },
    slice(start, end) {
      sliceCalls += 1;
      return {
        async arrayBuffer() {
          if (fail) throw new Error('Simulated disk read error');
          return bytes.buffer.slice(bytes.byteOffset + start, bytes.byteOffset + end);
        },
      };
    },
  };
}

describe('lazyfs.js — ChunkLruCache', () => {
  it('evicts least-recently-used entries when exceeding maxBytes', () => {
    const cache = new ChunkLruCache(10);
    cache.set('a', new Uint8Array(4));
    cache.set('b', new Uint8Array(4));
    // Touch 'a' so 'b' becomes LRU
    assert.ok(cache.get('a'));
    cache.set('c', new Uint8Array(4)); // 12 > 10 -> evicts 'b'
    assert.equal(cache.has('b'), false);
    assert.equal(cache.has('a'), true);
    assert.equal(cache.has('c'), true);
    assert.equal(cache.stats.evictions, 1);
  });
});

describe('lazyfs.js — Emscripten 7.0.5 Asyncify streaming protocol', () => {
  it('reads Uint8Array views synchronously when size or the MEMFS budget sends them to LAZYFS', async () => {
    const FS = createMockEmscriptenFS();
    const Asyncify = createMockAsyncify();
    const lazy = createLazyFs(FS, { Asyncify, threshold: 6, maxMemfsBytes: 0, chunkSize: 4 });
    const bytes = Uint8Array.of(99, 10, 11, 12, 13, 14, 15, 16, 98);
    await lazy.mountGameFiles([
      ['large.afa', bytes.subarray(1, 8)],
      ['small.bin', bytes.subarray(3, 6)],
    ]);

    const node = FS.lookupPath('/game/large.afa').node;
    const stream = { node, position: 3 };
    const dst = new Uint8Array(6);
    assert.equal(node.stream_ops.read(stream, dst, 1, 5), 4);
    assert.deepEqual(dst, Uint8Array.of(0, 13, 14, 15, 16, 0));
    assert.equal(stream.position, 7);
    assert.equal(node.stream_ops.read(stream, dst, 0, 1), 0);

    const small = FS.lookupPath('/game/small.bin').node;
    const other = { node: small, position: 0 };
    assert.equal(small.stream_ops.read(other, dst, 0, 3, 1), 2);
    assert.deepEqual(dst.subarray(0, 2), Uint8Array.of(13, 14));
    assert.equal(other.position, 0);
    assert.equal(Asyncify.sleepCalls, 0);
    assert.equal(lazy.cache.currentBytes, 0);
  });

  it('keeps a partially cached read intact when prefetch evicts the first chunk during unwind', async () => {
    const FS = createMockEmscriptenFS();
    const Asyncify = createMockAsyncify();
    const lazy = createLazyFs(FS, { Asyncify, chunkSize: 8, cacheBytes: 16 });
    const bytes = Uint8Array.from({ length: 32 }, (_, i) => i);
    const file = makeSliceableFile(bytes);
    const node = lazy.mountLazyFile('/game/Data.afa', file);
    const stream = { node, position: 6 };
    lazy.promoteChunk(file, 0, bytes.subarray(0, 8));

    const dst = new Uint8Array(4);
    assert.equal(node.stream_ops.read(stream, dst, 0, 4), 0);
    lazy.promoteChunk(file, 2, bytes.subarray(16, 24));
    lazy.promoteChunk(file, 3, bytes.subarray(24));
    await Asyncify.pendingWake;
    assert.equal(node.stream_ops.read(stream, dst, 0, 4), 4);
    assert.deepEqual(dst, Uint8Array.of(6, 7, 8, 9));
    assert.equal(stream.position, 10);
    assert.equal(file.sliceCalls, 1);
    assert.ok(lazy.cache.currentBytes <= 16);
  });

  it('keeps the next iovec synchronous when a cached lookahead chunk comes under pressure', async () => {
    const FS = createMockEmscriptenFS();
    const Asyncify = createMockAsyncify();
    const lazy = createLazyFs(FS, { Asyncify, chunkSize: 8, cacheBytes: 16, remotePrefetchWindow: 1 });
    const bytes = Uint8Array.from({ length: 32 }, (_, i) => i);
    const file = makeSliceableFile(bytes);
    file.isRemoteRangeFile = true;
    const node = lazy.mountLazyFile('/game/Music.afa', file);
    const stream = { node, position: 5 };
    lazy.promoteChunk(file, 1, bytes.subarray(8, 16));
    const dst = new Uint8Array(6);
    assert.equal(node.stream_ops.read(stream, dst, 0, 2), 0);
    lazy.promoteChunk(file, 2, bytes.subarray(16, 24));
    await Asyncify.pendingWake;
    assert.equal(node.stream_ops.read(stream, dst, 0, 2), 2);
    assert.equal(file.sliceCalls, 1, 'prefetch must reuse the retained lookahead chunk');
    assert.equal(node.stream_ops.read(stream, dst, 2, 4), 4);
    assert.deepEqual(dst, Uint8Array.of(5, 6, 7, 8, 9, 10));
    assert.equal(Asyncify.sleepCalls, 1);
  });

  it('counts each cached chunk once and does not count a cold rewind as a hit', async () => {
    const FS = createMockEmscriptenFS();
    const Asyncify = createMockAsyncify();
    const lazy = createLazyFs(FS, { Asyncify, chunkSize: 8, cacheBytes: 32 });
    const node = lazy.mountLazyFile('/game/Test.afa', makeSliceableFile(new Uint8Array(16)));
    const stream = { node, position: 0 };
    const dst = new Uint8Array(8);
    assert.equal(node.stream_ops.read(stream, dst, 0, 8, 4), 0);
    await Asyncify.pendingWake;
    assert.equal(node.stream_ops.read(stream, dst, 0, 8, 4), 8);
    assert.equal(lazy.cache.stats.misses, 2);
    assert.equal(lazy.cache.stats.hits, 0);
    assert.equal(node.stream_ops.read(stream, dst, 0, 8, 4), 8);
    assert.equal(node.stream_ops.read(stream, dst, 0, 4, 1), 4);
    assert.equal(lazy.cache.stats.hits, 3);
  });

  it('routes small files to MEMFS and large files to LAZYFS nodes discoverable in parent.contents', async () => {
    const FS = createMockEmscriptenFS();
    const Asyncify = createMockAsyncify();
    const lazy = createLazyFs(FS, { Asyncify, threshold: 16, chunkSize: 8, cacheBytes: 32 });

    const smallBytes = new Uint8Array([10, 20, 30, 40]);
    const bigBytes = new Uint8Array(24);
    for (let i = 0; i < bigBytes.length; i++) bigBytes[i] = i;

    const files = new Map([
      ['AliceStart.ini', makeSliceableFile(smallBytes)],
      ['Data/Big.afa', makeSliceableFile(bigBytes)],
    ]);

    const res = await lazy.mountGameFiles(files, '/game');
    assert.deepEqual(res, { total: 2, memfsCount: 1, lazyCount: 1 });
    assert.deepEqual(FS.writtenMemfsFiles.get('/game/AliceStart.ini'), smallBytes);

    const dataDir = FS.lookupPath('/game/Data').node;
    const lazyNode = dataDir.contents['Big.afa'];
    assert.ok(lazyNode, 'Lazy node must be attached to parent.contents for readdir');
    assert.equal(lazyNode.node_ops.getattr(lazyNode).size, 24);
  });

  it('implements cache miss -> Asyncify unwind -> rewind stop -> sync cache hit -> cross-chunk read -> pread vs read', async () => {
    const FS = createMockEmscriptenFS();
    const Asyncify = createMockAsyncify();
    const lazy = createLazyFs(FS, { Asyncify, threshold: 8, chunkSize: 8, cacheBytes: 32 });

    const payload = new Uint8Array(24);
    for (let i = 0; i < payload.length; i++) payload[i] = 100 + i;
    const mockFile = makeSliceableFile(payload);
    const node = lazy.mountLazyFile('/game/Archive.afa', mockFile);
    const stream = { node, position: 0 };

    // 1. Sequential read at offset 0 (length 6) -> cache miss -> Asyncify sleep
    const out1 = new Uint8Array(6);
    const r0 = node.stream_ops.read(stream, out1, 0, 6, undefined);
    assert.equal(r0, 0);
    assert.equal(Asyncify.sleepCalls, 1);
    assert.equal(Asyncify.state, 1);

    // Wait for async slice read to wake Asyncify (transitions state -> 2)
    await Asyncify.pendingWake;
    assert.equal(Asyncify.state, 2);

    // Rewind call MUST stop rewinding first, copy bytes, and advance stream.position
    const r1 = node.stream_ops.read(stream, out1, 0, 6, undefined);
    assert.equal(Asyncify.rewindStops, 1);
    assert.equal(Asyncify.state, 0);
    assert.equal(r1, 6);
    assert.equal(stream.position, 6);
    assert.deepEqual(out1, payload.subarray(0, 6));

    // 2. Second read within same cached chunk (pread at position 2, length 4) -> sync hit, no sleep, stream.position unchanged!
    const out2 = new Uint8Array(4);
    const r2 = node.stream_ops.read(stream, out2, 0, 4, 2);
    assert.equal(r2, 4);
    assert.equal(Asyncify.sleepCalls, 1); // no new sleep!
    assert.equal(stream.position, 6); // pread must NOT move stream.position
    assert.deepEqual(out2, payload.subarray(2, 6));

    // 3. Cross-chunk sequential read (pos 6..12 spans chunk 0 [cached] and chunk 1 [missing])
    const out3 = new Uint8Array(6);
    const r3miss = node.stream_ops.read(stream, out3, 0, 6, undefined);
    assert.equal(r3miss, 0);
    assert.equal(Asyncify.sleepCalls, 2);
    await Asyncify.pendingWake;
    const r3hit = node.stream_ops.read(stream, out3, 0, 6, undefined);
    assert.equal(r3hit, 6);
    assert.equal(stream.position, 12);
    assert.deepEqual(out3, payload.subarray(6, 12));

    // 4. llseek SEEK_SET / SEEK_CUR / SEEK_END / invalid negative offset
    assert.equal(node.stream_ops.llseek(stream, 4, 0), 4);
    assert.equal(node.stream_ops.llseek(stream, 2, 1), 14);
    assert.equal(node.stream_ops.llseek(stream, -4, 2), 20);
    assert.throws(() => node.stream_ops.llseek(stream, -1, 0), (err) => err.errno === 28);
  });

  it('throws FS.ErrnoError(29) EIO on rewind when backing File slice read fails', async () => {
    const FS = createMockEmscriptenFS();
    const Asyncify = createMockAsyncify();
    const lazy = createLazyFs(FS, { Asyncify, threshold: 4, chunkSize: 8, cacheBytes: 32 });

    const failingFile = makeSliceableFile(new Uint8Array(16), { fail: true });
    const node = lazy.mountLazyFile('/game/Corrupt.afa', failingFile);
    const stream = { node, position: 0 };

    const out = new Uint8Array(4);
    assert.equal(node.stream_ops.read(stream, out, 0, 4, 0), 0);
    await Asyncify.pendingWake;

    assert.throws(
      () => node.stream_ops.read(stream, out, 0, 4, 0),
      (err) => err.errno === 29,
    );
    assert.equal(Asyncify.rewindStops, 1, 'Must call handleSleep(() => {}) before throwing EIO');
    assert.equal(Asyncify.state, 0);
  });

  it('prevents multi-iovec fd_read stream corruption at chunk boundary via lookahead unwind on iov[0]', async () => {
    const FS = createMockEmscriptenFS();
    const Asyncify = createMockAsyncify();
    const chunkSize = 131072; // 128 KiB -> effective lookahead = 16384 bytes
    const fileSize = chunkSize * 2 + 4096;
    const payload = new Uint8Array(fileSize);
    for (let i = 0; i < fileSize; i++) payload[i] = (i * 131 + 17) & 0xff;

    const lazy = createLazyFs(FS, {
      Asyncify,
      threshold: 1024,
      chunkSize,
      cacheBytes: chunkSize * 4,
    });
    const node = lazy.mountLazyFile('/game/Rance10CG.afa', makeSliceableFile(payload));
    const stream = { node, position: 0 };

    // Warm chunk 0 ONLY (chunk 1 remains uncached)
    const warmup = new Uint8Array(64);
    assert.equal(node.stream_ops.read(stream, warmup, 0, 64, undefined), 0);
    await Asyncify.pendingWake;
    assert.equal(node.stream_ops.read(stream, warmup, 0, 64, undefined), 64);
    assert.equal(lazy.cache.has(`${node._lazyId}:0`), true);
    assert.equal(lazy.cache.has(`${node._lazyId}:1`), false);

    // Seek near the end of chunk 0 so iov[0] ends within 512 bytes of chunk 1,
    // and iov[1] (musl stdio BUFSIZ = 1024) crosses into chunk 1.
    const startPos = chunkSize - 1000;
    stream.position = startPos;
    const iov0 = new Uint8Array(600); // [chunkSize - 1000 .. chunkSize - 400) -> 400 bytes from chunk 1
    const iov1 = new Uint8Array(1024); // [chunkSize - 400 .. chunkSize + 624) -> crosses into chunk 1!

    // Simulate Emscripten's WASI fd_read multi-iovec loop (restarts from i=0 on Asyncify rewind)
    const runFdRead = () => {
      const iovs = [iov0, iov1];
      let total = 0;
      for (let i = 0; i < iovs.length; i++) {
        const n = node.stream_ops.read(stream, iovs[i], 0, iovs[i].length, undefined);
        if (Asyncify.state === 1) {
          // Unwound mid-syscall
          return { unwoundAtIov: i, total };
        }
        total += n;
      }
      return { unwoundAtIov: -1, total };
    };

    // First invocation MUST unwind on iov[0] BEFORE mutating stream.position!
    const firstPass = runFdRead();
    assert.equal(firstPass.unwoundAtIov, 0, 'Must unwind on iov[0] before stream.position advances');
    assert.equal(stream.position, startPos, 'stream.position must remain untouched before rewind');

    await Asyncify.pendingWake;
    assert.equal(Asyncify.state, 2);
    assert.equal(lazy.cache.has(`${node._lazyId}:0`), true, 'Chunk 0 must not be evicted by lookahead');
    assert.equal(lazy.cache.has(`${node._lazyId}:1`), true, 'Chunk 1 must be pre-cached by lookahead');

    // Rewind invocation MUST complete BOTH iov[0] and iov[1] synchronously with exact uncorrupted bytes!
    const rewindPass = runFdRead();
    assert.equal(rewindPass.unwoundAtIov, -1, 'Both iov[0] and iov[1] must complete without a second unwind');
    assert.equal(rewindPass.total, iov0.length + iov1.length);
    assert.equal(stream.position, startPos + iov0.length + iov1.length);
    assert.deepEqual(iov0, payload.subarray(startPos, startPos + iov0.length));
    assert.deepEqual(iov1, payload.subarray(startPos + iov0.length, startPos + iov0.length + iov1.length));
    lazy.dispose();
  });

  it('enforces cumulative MEMFS budget and routes overflow files to LAZYFS while prioritizing smallest files', async () => {
    const FS = createMockEmscriptenFS();
    const Asyncify = createMockAsyncify();
    const lazy = createLazyFs(FS, {
      Asyncify,
      threshold: 100,
      maxMemfsBytes: 60,
      chunkSize: 32,
      cacheBytes: 128,
    });

    const f50 = makeSliceableFile(new Uint8Array(50).fill(5));
    const f40 = makeSliceableFile(new Uint8Array(40).fill(4));
    const f20 = makeSliceableFile(new Uint8Array(20).fill(2));
    const f10 = makeSliceableFile(new Uint8Array(10).fill(1));
    const f120 = makeSliceableFile(new Uint8Array(120).fill(9));

    const files = new Map([
      ['mid50.dat', f50],
      ['mid40.dat', f40],
      ['small20.ain', f20],
      ['AliceStart.ini', f10],
      ['huge120.afa', f120],
    ]);

    const res = await lazy.mountGameFiles(files, '/game');
    // Smallest files (10 + 20 = 30 <= 60) fit in MEMFS; next smallest is 40 (30+40=70 > 60) so 40, 50, and 120 go to LAZYFS!
    assert.deepEqual(res, { total: 5, memfsCount: 2, lazyCount: 3 });
    assert.equal(FS.writtenMemfsFiles.has('/game/AliceStart.ini'), true);
    assert.equal(FS.writtenMemfsFiles.has('/game/small20.ain'), true);
    assert.equal(FS.writtenMemfsFiles.has('/game/mid40.dat'), false);
    assert.equal(FS.writtenMemfsFiles.has('/game/mid50.dat'), false);

    const gameDir = FS.lookupPath('/game').node;
    assert.equal(gameDir.contents['mid40.dat']._lazySize, 40);
    assert.equal(gameDir.contents['mid50.dat']._lazySize, 50);
    assert.equal(gameDir.contents['huge120.afa']._lazySize, 120);
    lazy.dispose();
  });

  it('triggers lookahead when numeric position === stream.position, keeps isRemoteRangeFile lazy, rejects short reads, and suppresses post-dispose wakeUp', async () => {
    const FS = createMockEmscriptenFS();
    const Asyncify = createMockAsyncify();
    const chunkSize = 131072;
    const payload = new Uint8Array(chunkSize * 2 + 1024).map((_, i) => (i * 53 + 9) & 0xff);
    const lazy = createLazyFs(FS, {
      Asyncify,
      threshold: 1024 * 1024,
      chunkSize,
      cacheBytes: chunkSize * 4,
    });

    // 1. Small file flagged `isRemoteRangeFile: true` MUST remain lazy instead of eagerly downloading to MEMFS
    const tinyRemote = Object.assign(makeSliceableFile(new Uint8Array(64).fill(7)), { isRemoteRangeFile: true });
    const mountStats = await lazy.mountGameFiles(new Map([['remote_small.bin', tinyRemote]]), '/game');
    assert.deepEqual(mountStats, { total: 1, memfsCount: 0, lazyCount: 1 });
    assert.equal(FS.writtenMemfsFiles.has('/game/remote_small.bin'), false);

    // 2. Numeric `position === stream.position` (Emscripten FS.read calling stream_ops.read with explicit position)
    // MUST still trigger multi-iovec chunk-boundary lookahead!
    const node = lazy.mountLazyFile('/game/Archive2.afa', makeSliceableFile(payload));
    const stream = { node, position: 0 };
    const w0 = new Uint8Array(64);
    assert.equal(node.stream_ops.read(stream, w0, 0, 64, 0), 0);
    await Asyncify.pendingWake;
    assert.equal(node.stream_ops.read(stream, w0, 0, 64, 0), 64);

    // Move stream.position near end of chunk 0 and pass numeric `position === stream.position`
    const startPos = chunkSize - 800;
    stream.position = startPos;
    const iov0 = new Uint8Array(500);
    assert.equal(node.stream_ops.read(stream, iov0, 0, iov0.length, startPos), 0, 'Must unwind for chunk-1 lookahead even with numeric position === stream.position');
    assert.equal(Asyncify.state, 1);
    await Asyncify.pendingWake;
    assert.equal(lazy.cache.has(`${node._lazyId}:1`), true);
    assert.equal(node.stream_ops.read(stream, iov0, 0, iov0.length, startPos), 500);

    // 3. Short/truncated slice read must throw EIO(29) rather than caching empty/short garbage
    const shortFile = {
      size: 64,
      slice() {
        return { async arrayBuffer() { return new Uint8Array(8).buffer; } };
      },
    };
    const shortNode = lazy.mountLazyFile('/game/Short.afa', shortFile);
    const shortStream = { node: shortNode, position: 0 };
    assert.equal(shortNode.stream_ops.read(shortStream, new Uint8Array(16), 0, 16, 0), 0);
    await Asyncify.pendingWake;
    assert.throws(
      () => shortNode.stream_ops.read(shortStream, new Uint8Array(16), 0, 16, 0),
      (err) => err.errno === 29,
    );

    // 4. dispose() suppresses pending wakeUp(0) callbacks so torn-down instances never rewind stale stacks
    let releaseRead;
    const slowFile = {
      size: 64,
      slice() {
        return {
          arrayBuffer: () => new Promise((resolve) => { releaseRead = () => resolve(new Uint8Array(64).buffer); }),
        };
      },
    };
    const slowNode = lazy.mountLazyFile('/game/Slow.afa', slowFile);
    const slowStream = { node: slowNode, position: 0 };
    let woke = false;
    Asyncify.handleSleep = (fn) => {
      Asyncify.state = 1;
      fn(() => { woke = true; });
      return 0;
    };
    slowNode.stream_ops.read(slowStream, new Uint8Array(16), 0, 16, 0);
    lazy.dispose();
    releaseRead();
    await new Promise((r) => setTimeout(r, 10));
    assert.equal(woke, false, 'Disposed LAZYFS must not wake up Asyncify after dispose()');
  });

  it('scales sliding-window remote prefetch (1 -> 2 -> remotePrefetchWindow) with background flag and honors window=0', async () => {
    const FS = createMockEmscriptenFS();
    const Asyncify = createMockAsyncify();
    const chunkSize = 8192;
    const totalChunks = 10;
    const payload = new Uint8Array(chunkSize * totalChunks);
    for (let i = 0; i < payload.length; i++) payload[i] = (i * 19 + 5) & 0xff;

    const sliceLog = [];
    const makeRemoteMockFile = () => ({
      isRemoteRangeFile: true,
      size: payload.byteLength,
      lastModified: 1700000000000,
      slice(start, end, opts = {}) {
        sliceLog.push({ chunk: Math.floor(start / chunkSize), background: Boolean(opts.background) });
        return {
          async arrayBuffer() {
            return payload.buffer.slice(start, end);
          },
        };
      },
    });

    const lazy = createLazyFs(FS, {
      Asyncify,
      threshold: 1024,
      chunkSize,
      cacheBytes: chunkSize * 32, // 32/4 = maxSafeAhead 8 >= 4
      remotePrefetchWindow: 4,
    });
    const node = lazy.mountLazyFile('/game/BgmTrack.ogg', makeRemoteMockFile());
    const stream = { node, position: 0 };
    const dst = new Uint8Array(64);

    // 1. Read header of chunk 0 (far from chunk boundary) -> medium streaming file (<= 4 MiB) warms chunk 1 in background!
    assert.equal(node.stream_ops.read(stream, dst, 0, 64, 0), 0);
    await Asyncify.pendingWake;
    assert.equal(node.stream_ops.read(stream, dst, 0, 64, 0), 64);
    await new Promise((r) => setTimeout(r, 10));
    assert.equal(lazy.cache.has(`${node._lazyId}:1`), true, 'Opening chunk 0 of medium remote file must warm chunk 1');
    assert.equal(sliceLog.find((s) => s.chunk === 1)?.background, true, 'Remote prefetch must pass { background: true }');

    // 2. Sequential read of chunk 1 -> sync hit! seqStreak === 1 -> warms chunks 2 and 3 (aheadCount = 2)
    assert.equal(node.stream_ops.read(stream, dst, 0, 64, chunkSize), 64);
    await new Promise((r) => setTimeout(r, 10));
    assert.equal(lazy.cache.has(`${node._lazyId}:2`), true);
    assert.equal(lazy.cache.has(`${node._lazyId}:3`), true);
    assert.equal(lazy.cache.has(`${node._lazyId}:4`), false);

    // 3. Sequential read of chunk 2 -> sync hit! seqStreak === 2 -> scales to full window=4 (chunks 3..6)
    assert.equal(node.stream_ops.read(stream, dst, 0, 64, chunkSize * 2), 64);
    await new Promise((r) => setTimeout(r, 10));
    assert.equal(lazy.cache.has(`${node._lazyId}:4`), true);
    assert.equal(lazy.cache.has(`${node._lazyId}:5`), true);
    assert.equal(lazy.cache.has(`${node._lazyId}:6`), true);
    assert.equal(lazy.cache.has(`${node._lazyId}:7`), false);
    assert.equal(sliceLog.filter((s) => s.chunk >= 1 && s.chunk <= 6).every((s) => s.background), true);
    lazy.dispose();

    // 4. remotePrefetchWindow: 0 disables remote speculative prefetch completely
    const FS2 = createMockEmscriptenFS();
    const Asyncify2 = createMockAsyncify();
    const lazyOff = createLazyFs(FS2, {
      Asyncify: Asyncify2,
      threshold: 1024,
      chunkSize,
      cacheBytes: chunkSize * 32,
      remotePrefetchWindow: 0,
    });
    const nodeOff = lazyOff.mountLazyFile('/game/NoPrefetch.ogg', makeRemoteMockFile());
    const streamOff = { node: nodeOff, position: 0 };
    assert.equal(nodeOff.stream_ops.read(streamOff, dst, 0, 64, 0), 0);
    await Asyncify2.pendingWake;
    assert.equal(nodeOff.stream_ops.read(streamOff, dst, 0, 64, 0), 64);
    await new Promise((r) => setTimeout(r, 10));
    assert.equal(lazyOff.cache.has(`${nodeOff._lazyId}:1`), false, 'remotePrefetchWindow: 0 must disable remote prefetch');
    lazyOff.dispose();
  });
});
