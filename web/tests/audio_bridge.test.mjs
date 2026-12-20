import { describe, it } from 'node:test';
import assert from 'node:assert/strict';

import {
  createPlaybackAudioContext,
  createXSystem35Bridge,
  PCM_WORKLET_PROCESSOR_CODE,
  WORKLET_PROCESSOR_CODE,
} from '../js/audio_bridge.js';

function createMockAudioContextClass() {
  const instances = [];

  class MockAudioBuffer {
    constructor(channels, length, sampleRate) {
      this.numberOfChannels = channels;
      this.length = length;
      this.sampleRate = sampleRate;
      this.duration = length / sampleRate;
      this._data = Array.from({ length: channels }, () => new Float32Array(length));
    }
    getChannelData(ch) {
      return this._data[ch];
    }
  }

  class MockGainNode {
    constructor() {
      this.gain = {
        value: 1,
        cancelScheduledValues() {},
        setValueAtTime(v) { this.value = v; },
        linearRampToValueAtTime(v) { this.value = v; },
      };
      this.connected = false;
    }
    connect() { this.connected = true; }
    disconnect() { this.connected = false; }
  }

  class MockBufferSource {
    constructor() {
      this.buffer = null;
      this.loop = false;
      this.started = false;
      this.stopped = false;
      this.onended = null;
    }
    connect() {}
    disconnect() {}
    start() { this.started = true; }
    stop() { this.stopped = true; }
    triggerEnd() { this.onended?.(); }
  }

  class MockAudioContext {
    constructor() {
      this.sampleRate = 44100;
      this.state = 'running';
      this.currentTime = 10.0;
      this.destination = {};
      this.closed = false;
      this.sources = [];
      this.scriptProcessors = [];
      instances.push(this);
    }
    resume() {
      this.state = 'running';
      return Promise.resolve();
    }
    close() {
      this.closed = true;
      return Promise.resolve();
    }
    createGain() {
      return new MockGainNode();
    }
    createBuffer(ch, len, sr) {
      return new MockAudioBuffer(ch, len, sr);
    }
    createBufferSource() {
      const s = new MockBufferSource();
      this.sources.push(s);
      return s;
    }
    createScriptProcessor(bufSize, inCh, outCh) {
      const node = {
        bufferSize: bufSize,
        inCh,
        outCh,
        onaudioprocess: null,
        connected: false,
        connect() { this.connected = true; },
        disconnect() { this.connected = false; },
      };
      this.scriptProcessors.push(node);
      return node;
    }
    async decodeAudioData(arrayBuffer) {
      const u8 = new Uint8Array(arrayBuffer);
      if (u8.length === 0) throw new Error('empty');
      // Deterministic mock decoded buffer: length = 44100 (1000ms), filled with first byte / 255
      const buf = new MockAudioBuffer(2, 44100, 44100);
      buf.getChannelData(0).fill(u8[0] / 255);
      buf.getChannelData(1).fill((u8[1] ?? u8[0]) / 255);
      return buf;
    }
  }

  return { MockAudioContext, MockAudioBuffer, instances };
}

function createMockWasmModule() {
  const memory = new ArrayBuffer(65536);
  const HEAPU8 = new Uint8Array(memory);
  const HEAP16 = new Int16Array(memory);
  const HEAP32 = new Int32Array(memory);

  let nextAlloc = 1024;
  const freed = [];
  const aldCalls = [];
  const fsFiles = new Map();
  let syncCount = 0;

  return {
    HEAPU8,
    HEAP16,
    HEAP32,
    freed,
    aldCalls,
    fsFiles,
    get syncCount() { return syncCount; },
    _malloc(size) {
      const ptr = nextAlloc;
      nextAlloc += (size + 7) & ~7;
      return ptr;
    },
    _free(ptr) {
      freed.push(ptr);
    },
    _ald_getdata(type, no) {
      aldCalls.push({ type, no });
      if (no < 0 || no === 99) return 0;
      const dataPtr = this._malloc(16);
      HEAPU8[dataPtr] = (no + 1) * 10;
      HEAPU8[dataPtr + 1] = (no + 1) * 20;
      const structPtr = this._malloc(24);
      HEAP32[structPtr >>> 2] = 16; // size
      HEAP32[(structPtr >>> 2) + 1] = dataPtr; // data_raw
      HEAP32[(structPtr >>> 2) + 2] = dataPtr; // data
      return structPtr;
    },
    _ald_freedata(ptr) {
      freed.push(ptr);
    },
    _audio_callback(bufPtr, frames) {
      const base = bufPtr >>> 1;
      for (let i = 0; i < frames; i++) {
        HEAP16[base + i * 2] = 16384; // +0.5 L
        HEAP16[base + i * 2 + 1] = -16384; // -0.5 R
      }
      return 1;
    },
    FS: {
      mkdir() {},
      analyzePath(p) { return { exists: fsFiles.has(p) }; },
      writeFile(p, bytes) { fsFiles.set(p, bytes); },
      readFile(p) { return fsFiles.get(p); },
      readdir() { return ['track02.ogg']; },
      syncfs(_populate, cb) {
        syncCount += 1;
        cb(null);
      },
    },
  };
}

describe('audio_bridge.js — shell, texthook, lazy mincho font', () => {
  it('handles shell callbacks, prompt clamping, debounced syncfs, and system3 onExit', async () => {
    const mod = createMockWasmModule();
    const { MockAudioContext } = createMockAudioContextClass();
    const titles = [];
    const skipStates = [];
    const textEvents = [];
    let promptReply = 'Alice';

    const bridge = createXSystem35Bridge(mod, {
      AudioContextClass: MockAudioContext,
      syncDebounceMs: 10,
      promptFn: () => promptReply,
      onTitleChange: (title, gameId) => titles.push([title, gameId]),
      onSkipStateChange: (en, act) => skipStates.push([en, act]),
      onTextMessage: (ev) => textEvents.push(ev),
      onExit: (code) => (code === 2 ? -2 : -1),
    });

    assert.equal(globalThis.xsystem35, bridge);
    bridge.shell.setWindowTitle('Rance 4', 'rance4');
    assert.deepEqual(titles, [['Rance 4', 'rance4']]);

    bridge.shell.setSkipButtonState(1, 1);
    assert.deepEqual(skipStates, [[true, true]]);

    // inputString + maxLen clamp
    assert.equal(bridge.shell.inputString('Name', 'Old', 3), 'Ali');
    promptReply = null;
    assert.equal(bridge.shell.inputString('Name', 'Old', 10), null);

    // inputNumber handles both (min, max) and (max, min) order + cancel -> -1
    assert.equal(bridge.shell.inputNumber('Num', 1, 10, 5), -1);
    promptReply = '999';
    assert.equal(bridge.shell.inputNumber('Num', 10, 1, 5), 10);
    promptReply = '0';
    assert.equal(bridge.shell.inputNumber('Num', 1, 10, 5), 1);

    // onExit
    assert.equal(bridge.shell.onExit(0), -1);
    assert.equal(bridge.shell.onExit(2), -2);

    // texthook
    bridge.texthook.message('Hello');
    bridge.texthook.newline();
    bridge.texthook.nextpage();
    bridge.texthook.keywait();
    assert.equal(textEvents.length, 4);

    // debounced syncfs + flush
    bridge.shell.syncfs();
    bridge.shell.syncfs();
    await bridge.flushSyncFs();
    assert.equal(mod.syncCount, 1);

    // Verify globalThis.__alicehubTimers accepts engine `.push(setInterval(...))` and clears on dispose
    assert.equal(Array.isArray(globalThis.__alicehubTimers), true);
    const engineTimer = setInterval(() => {}, 60000);
    globalThis.__alicehubTimers.push(engineTimer);

    bridge.dispose();
    assert.equal(globalThis.xsystem35, undefined);
    assert.equal(globalThis.__alicehubTimers.length, 0);
  });

  it('lazily fetches mincho.ttf into /fonts/mincho.ttf and falls back cleanly on error', async () => {
    const mod = createMockWasmModule();
    const { MockAudioContext } = createMockAudioContextClass();
    let fetchCalls = 0;

    const okBridge = createXSystem35Bridge(mod, {
      AudioContextClass: MockAudioContext,
      fetchFn: async () => {
        fetchCalls += 1;
        return { ok: true, arrayBuffer: async () => new Uint8Array([1, 2, 3]).buffer };
      },
    });

    assert.equal(await okBridge.load_mincho_font(), true);
    assert.equal(await okBridge.load_mincho_font(), true); // cached in FS
    assert.equal(fetchCalls, 1);
    assert.deepEqual(mod.fsFiles.get('/fonts/mincho.ttf'), new Uint8Array([1, 2, 3]));
    okBridge.dispose();

    const mod2 = createMockWasmModule();
    const failBridge = createXSystem35Bridge(mod2, {
      AudioContextClass: MockAudioContext,
      fetchFn: async () => ({ ok: false, status: 404 }),
    });
    assert.equal(await failBridge.load_mincho_font(), false);
    failBridge.dispose();
  });
});

describe('audio_bridge.js — PCM, FM audio hook, CD/BGM, and MIDI', () => {
  it('loads PCM via ALD/data/mixlr, plays with loop semantics, tracks position & waitend', async () => {
    const mod = createMockWasmModule();
    const { MockAudioContext, instances } = createMockAudioContextClass();
    const bridge = createXSystem35Bridge(mod, { AudioContextClass: MockAudioContext });

    // pcm_load uses 1-based no -> 0-based _ald_getdata(DRIFILE_WAVE=2, no - 1)
    assert.equal(await bridge.audio.pcm_load(1, 5, 2), true);
    assert.deepEqual(mod.aldCalls[0], { type: 2, no: 4 });
    assert.equal(mod.freed.length, 1);
    assert.equal(bridge.audio.pcm_getwavelen(1), 1000);

    // 3-arg pcm_load_data (system3 style)
    const ptr = mod._malloc(8);
    mod.HEAPU8.set([77, 88, 1, 2, 3, 4, 5, 6], ptr);
    assert.equal(await bridge.audio.pcm_load_data(2, ptr, 8), true);

    // pcm_load_mixlr combines L channel of noL and R channel of noR
    assert.equal(await bridge.audio.pcm_load_mixlr(3, 1, 2, 1), true);
    assert.deepEqual(mod.aldCalls.slice(1), [{ type: 2, no: 0 }, { type: 2, no: 1 }]);

    // Start slot 1 once (loop=1)
    assert.equal(bridge.audio.pcm_start(1, 1), true);
    assert.equal(bridge.audio.pcm_isplaying(1), true);
    const ctx = instances[0];
    ctx.currentTime = 10.25;
    assert.equal(bridge.audio.pcm_getpos(1), 250);

    // pcm_waitend resolves when source ends
    let ended = false;
    const waitPromise = bridge.audio.pcm_waitend(1).then(() => { ended = true; });
    ctx.sources[0].triggerEnd();
    await waitPromise;
    assert.equal(ended, true);
    assert.equal(bridge.audio.pcm_isplaying(1), false);
    assert.equal(bridge.audio.pcm_getpos(1), 0);

    // Start slot 2 with loop=0 (infinite)
    assert.equal(bridge.audio.pcm_start(2, 0), true);
    assert.equal(ctx.sources[1].loop, true);

    // Volume & valance update
    bridge.audio.pcm_setvol(2, 50);
    bridge.audio.setValance(new Int32Array(16).fill(50));
    bridge.audio.pcm_stop(2);
    assert.equal(bridge.audio.pcm_isplaying(2), false);

    bridge.dispose();
    assert.equal(ctx.closed, true);
  });

  it('enables System 3 FM/ymfm audio hook via ScriptProcessorNode fallback and converts int16 stereo PCM', () => {
    const mod = createMockWasmModule();
    const { MockAudioContext, MockAudioBuffer, instances } = createMockAudioContextClass();
    const bridge = createXSystem35Bridge(mod, { AudioContextClass: MockAudioContext });

    const rate = bridge.audio.enable_audio_hook();
    assert.equal(rate, 44100);
    const ctx = instances[0];
    assert.equal(ctx.scriptProcessors.length, 1);

    const outBuf = new MockAudioBuffer(2, 128, 44100);
    ctx.scriptProcessors[0].onaudioprocess({ outputBuffer: outBuf });
    assert.equal(outBuf.getChannelData(0)[0], 0.5);
    assert.equal(outBuf.getChannelData(1)[0], -0.5);

    // When stop_music() causes _audio_callback to return 0 without overwriting the WASM buffer,
    // ScriptProcessorNode MUST emit zeros instead of buzzing with stale PCM samples.
    mod._audio_callback = () => 0;
    ctx.scriptProcessors[0].onaudioprocess({ outputBuffer: outBuf });
    assert.equal(outBuf.getChannelData(0)[0], 0);
    assert.equal(outBuf.getChannelData(1)[0], 0);

    const freedBefore = mod.freed.length;
    bridge.dispose();
    assert.equal(mod.freed.length, freedBefore + 1, 'Must free WASM audio buffer on dispose');
  });

  it('prevents System 3 FM stale buzz & AudioWorklet permanent silence deadlock, guards addModule race, and revokes Blob URL', async () => {
    const mod = createMockWasmModule();
    let playingFm = false;
    mod._audio_callback = (bufPtr, frames) => {
      if (!playingFm) return 0; // stop_music() leaves previous buffer untouched and returns false/0
      const base = bufPtr >>> 1;
      for (let i = 0; i < frames; i++) {
        mod.HEAP16[base + i * 2] = 16384;
        mod.HEAP16[base + i * 2 + 1] = -16384;
      }
      return 1;
    };

    // Instantiate the actual AliceHubFmProcessor class from WORKLET_PROCESSOR_CODE
    let RegisteredProcessor = null;
    class FakeAudioWorkletProcessor {
      constructor() {
        this.port = {
          onmessage: null,
          postMessage: () => {},
        };
      }
    }
    const loader = new Function('AudioWorkletProcessor', 'registerProcessor', WORKLET_PROCESSOR_CODE);
    loader(FakeAudioWorkletProcessor, (name, cls) => {
      assert.equal(name, 'alicehub-fm-processor');
      RegisteredProcessor = cls;
    });
    assert.ok(RegisteredProcessor);

    const { MockAudioContext, instances } = createMockAudioContextClass();
    let addModuleCalls = 0;
    let resolveAddModule;
    class WorkletAudioContext extends MockAudioContext {
      constructor() {
        super();
        this.audioWorklet = {
          addModule() {
            addModuleCalls += 1;
            return new Promise((resolve) => {
              resolveAddModule = resolve;
            });
          },
        };
      }
    }

    const postedToWorklet = [];
    let activeProcessor = null;
    const prevWorkletNode = globalThis.AudioWorkletNode;
    const prevCreateObjUrl = URL.createObjectURL;
    const prevRevokeObjUrl = URL.revokeObjectURL;
    const revokedUrls = [];

    globalThis.AudioWorkletNode = class MockAudioWorkletNode {
      constructor() {
        activeProcessor = new RegisteredProcessor();
        this.port = {
          onmessage: null,
          postMessage: (msg) => {
            postedToWorklet.push(msg);
            activeProcessor.port.onmessage?.({ data: msg });
          },
        };
        activeProcessor.port.postMessage = (msg) => {
          this.port.onmessage?.({ data: msg });
        };
      }
      connect() {}
      disconnect() {}
    };
    URL.createObjectURL = () => 'blob:alicehub-test-worklet';
    URL.revokeObjectURL = (u) => {
      revokedUrls.push(u);
    };

    const bridge = createXSystem35Bridge(mod, { AudioContextClass: WorkletAudioContext });
    try {
      // Concurrent enable_audio_hook() calls must only invoke addModule() ONCE (fmHookPending guard)
      assert.equal(bridge.audio.enable_audio_hook(), 44100);
      assert.equal(bridge.audio.enable_audio_hook(), 44100);
      assert.equal(addModuleCalls, 1);

      resolveAddModule();
      await new Promise((r) => setTimeout(r, 10));
      assert.deepEqual(revokedUrls, ['blob:alicehub-test-worklet'], 'Blob URL must be revoked in .finally()');
      assert.ok(activeProcessor);

      // Priming while silent posts { silence: 2048 } (no Float32Array allocations!)
      assert.equal(postedToWorklet.length, 2);
      assert.deepEqual(postedToWorklet[0], { silence: 2048 });
      assert.deepEqual(postedToWorklet[1], { silence: 2048 });

      // Drive 48 render quanta (6144 frames > 4096 queued) while music is stopped:
      // processor MUST keep requesting & decrementing `requested` back to 0, outputting pure zeros!
      const outL = new Float32Array(128).fill(99);
      const outR = new Float32Array(128).fill(99);
      for (let q = 0; q < 48; q++) {
        activeProcessor.process([], [[outL, outR]]);
        assert.equal(outL[0], 0);
        assert.equal(outR[0], 0);
        assert.equal(activeProcessor.requested, 0, 'requested must decrement on { silence } replies (no deadlock)');
      }
      assert.ok(postedToWorklet.every((m) => typeof m.silence === 'number' && !m.left));

      // Now start FM music -> subsequent chunks deliver live PCM and worklet outputs +0.5 / -0.5!
      playingFm = true;
      let sawLiveAudio = false;
      for (let q = 0; q < 40; q++) {
        activeProcessor.process([], [[outL, outR]]);
        if (outL[0] === 0.5 && outR[0] === -0.5) {
          sawLiveAudio = true;
          break;
        }
      }
      assert.equal(sawLiveAudio, true, 'AudioWorklet must resume live FM playback after silence without deadlock');

      // Stop FM music again -> previously filled HEAP16 stays non-zero, but worklet MUST return to silence!
      // Ring buffer watermark is 10240 frames (~232ms), so drain 96 quanta (12288 frames).
      playingFm = false;
      let returnedToSilence = false;
      for (let q = 0; q < 96; q++) {
        activeProcessor.process([], [[outL, outR]]);
        if (outL[0] === 0 && outR[0] === 0) {
          returnedToSilence = true;
        }
      }
      assert.equal(returnedToSilence, true, 'Stopping FM music must output zeros instead of stale-buffer buzz');
      assert.equal(activeProcessor.requested, 0);
    } finally {
      bridge.dispose();
      globalThis.AudioWorkletNode = prevWorkletNode;
      URL.createObjectURL = prevCreateObjUrl;
      URL.revokeObjectURL = prevRevokeObjUrl;
      assert.equal(instances[0].closed, true);
    }
  });

  it('skips dead AudioContext when enableWebAudio is false, resumes interrupted iOS Safari context, and handles syncfs errors cleanly', async () => {
    const mod = createMockWasmModule();
    const { MockAudioContext, instances } = createMockAudioContextClass();

    // 1. xsystem4 mode (enableWebAudio: false) must NEVER allocate an unused AudioContext
    const s4Bridge = createXSystem35Bridge(mod, {
      AudioContextClass: MockAudioContext,
      enableWebAudio: false,
    });
    s4Bridge.unlockAudio();
    assert.equal(instances.length, 0);
    s4Bridge.dispose();

    // 2. iOS Safari 'interrupted' state must be resumed by unlockAudio()
    let resumeCalls = 0;
    class InterruptedAudioCtx extends MockAudioContext {
      constructor() {
        super();
        this.state = 'interrupted';
      }
      resume() {
        resumeCalls += 1;
        this.state = 'running';
        return Promise.resolve();
      }
    }
    const iosBridge = createXSystem35Bridge(mod, { AudioContextClass: InterruptedAudioCtx });
    iosBridge.unlockAudio();
    assert.equal(resumeCalls, 1);

    // 3. Leading-edge syncfs coalescing + hasPendingSync + synchronous throw recovery
    let pendingCb = null;
    let asyncSyncCalls = 0;
    mod.FS.syncfs = (_pop, cb) => {
      asyncSyncCalls += 1;
      pendingCb = cb;
    };
    assert.equal(iosBridge.hasPendingSync(), false);
    iosBridge.shell.syncfs();
    assert.equal(iosBridge.hasPendingSync(), true);
    await Promise.resolve(); // leading-edge microtask fires immediately (no 400ms wait!)
    assert.equal(asyncSyncCalls, 1);
    assert.equal(iosBridge.hasPendingSync(), true);

    // Follow-up write during in-flight sync coalesces via syncQueuedAgain
    iosBridge.shell.syncfs();
    iosBridge.shell.syncfs();
    assert.equal(asyncSyncCalls, 1);
    pendingCb(null); // finishes sync 1 -> immediately launches coalesced sync 2
    assert.equal(asyncSyncCalls, 2);
    pendingCb(null); // finishes sync 2
    assert.equal(iosBridge.hasPendingSync(), false);

    // Synchronous throw inside FS.syncfs must clear syncInFlight and reject waiters instead of hanging
    mod.FS.syncfs = () => {
      throw new Error('IDB unavailable');
    };
    await assert.rejects(() => iosBridge.flushSyncFs(), /IDB unavailable/);
    assert.equal(iosBridge.hasPendingSync(), false);

    iosBridge.dispose();
  });

  it('encodes cdPlayer.getPosition() as (frames << 8) | track and tracks MIDI state cleanly', async () => {
    const mod = createMockWasmModule();
    const { MockAudioContext, instances } = createMockAudioContextClass();
    const bridge = createXSystem35Bridge(mod, { AudioContextClass: MockAudioContext });

    bridge.cdPlayer.setBGMLoader(6, 0);
    assert.equal(bridge.cdPlayer.hasAudioTrack(), 1);
    bridge.cdPlayer.play(3, true);
    // Allow microtask decode to finish
    await new Promise((r) => setTimeout(r, 10));
    const ctx = instances[0];
    ctx.currentTime = 12.0; // 2 seconds elapsed => 150 CD frames
    const pos = bridge.cdPlayer.getPosition();
    assert.equal(pos & 0xff, 3);
    assert.equal(pos >> 8, 150);

    bridge.cdPlayer.stop(0);
    assert.equal(bridge.cdPlayer.getPosition(), 0);

    // MIDI state machine
    assert.equal(bridge.midiPlayer.getPosition(), -1);
    bridge.midiPlayer.play(1, 0, 0);
    assert.ok(bridge.midiPlayer.getPosition() >= 0);
    bridge.midiPlayer.pause();
    const pausedPos = bridge.midiPlayer.getPosition();
    bridge.midiPlayer.resume();
    assert.ok(bridge.midiPlayer.getPosition() >= pausedPos);
    bridge.midiPlayer.fadeStart(0, 0, 1);
    assert.equal(bridge.midiPlayer.isFading(), false);
    assert.equal(bridge.midiPlayer.getPosition(), -1);

    bridge.dispose();
  });

  it('supports C-preloaded pcm_load_mixlr_data, cdPlayer.playData, async ccall ald_getdata, and LAZYFS tracks', async () => {
    const mod = createMockWasmModule();
    const { MockAudioContext, instances } = createMockAudioContextClass();
    // Simulate Asyncify runtime where ccall({async:true}) awaits LAZYFS reads cleanly
    let asyncCcallCount = 0;
    mod.Asyncify = { state: 0 };
    mod.ccall = async (name, _ret, _argTypes, args, opts) => {
      assert.equal(name, 'ald_getdata');
      assert.equal(opts?.async, true);
      asyncCcallCount += 1;
      await Promise.resolve();
      return mod._ald_getdata(args[0], args[1]);
    };

    // Mount a LAZYFS-style _lazyFile track in /game/track05.ogg
    mod.FS.readdir = () => ['track05.ogg'];
    mod.FS.lookupPath = (p) =>
      p === '/game/track05.ogg'
        ? { node: { _lazyFile: new Blob([new Uint8Array([9, 8, 7, 6])]) } }
        : { node: null };

    const bridge = createXSystem35Bridge(mod, { AudioContextClass: MockAudioContext });

    // C-side preloaded stereo mixlr buffer (zero re-entrant _ald_getdata)
    mod.HEAPU8.set([1, 2, 3, 4], 400);
    mod.HEAPU8.set([5, 6, 7, 8], 420);
    assert.equal(await bridge.audio.pcm_load_mixlr_data(7, 400, 4, 420, 4, 1), true);
    assert.equal(asyncCcallCount, 0);

    // C-side preloaded BGM buffer via cdPlayer.playData
    bridge.cdPlayer.playData(4, 400, 4, 1);
    await new Promise((r) => setTimeout(r, 10));
    const ctx = instances[0];
    ctx.currentTime = 11.0;
    assert.equal(bridge.cdPlayer.getPosition() & 0xff, 4);
    assert.equal(asyncCcallCount, 0);

    // Direct JS fallback uses async ccall when Asyncify is idle
    assert.equal(await bridge.audio.pcm_load(8, 1, 1), true);
    assert.equal(asyncCcallCount, 1);

    // Direct JS fallback refuses nested unwind while Asyncify is active
    mod.Asyncify.state = 1;
    assert.equal(await bridge.audio.pcm_load(9, 1, 1), false);
    assert.equal(asyncCcallCount, 1);

    // External LAZYFS track plays via _lazyFile.arrayBuffer() without calling sync FS.readFile
    mod.Asyncify.state = 0;
    mod._ald_getdata = () => 0;
    bridge.cdPlayer.play(5, true);
    await new Promise((r) => setTimeout(r, 15));
    assert.equal(bridge.cdPlayer.getPosition() & 0xff, 5);

    bridge.dispose();
  });

  it('guards System 3 FM pumpFmBuffer against re-entering WASM while Asyncify is suspended', () => {
    const mod = createMockWasmModule();
    let audioCallbackCalls = 0;
    let mallocCalls = 0;
    const origMalloc = mod._malloc.bind(mod);
    const origAudioCallback = mod._audio_callback.bind(mod);
    mod._malloc = (size) => {
      mallocCalls += 1;
      return origMalloc(size);
    };
    mod._audio_callback = (ptr, frames) => {
      audioCallbackCalls += 1;
      return origAudioCallback(ptr, frames);
    };
    mod.Asyncify = { state: 0 };

    const { MockAudioContext, MockAudioBuffer, instances } = createMockAudioContextClass();
    const bridge = createXSystem35Bridge(mod, { AudioContextClass: MockAudioContext });

    bridge.audio.enable_audio_hook();
    const ctx = instances[0];
    const sp = ctx.scriptProcessors[0];
    const mallocAfterEnable = mallocCalls;

    // 1. Normal state (Asyncify.state === 0): renders live PCM
    const outBuf = new MockAudioBuffer(2, 128, 44100);
    sp.onaudioprocess({ outputBuffer: outBuf });
    assert.equal(audioCallbackCalls, 1);
    assert.equal(outBuf.getChannelData(0)[0], 0.5);
    assert.equal(outBuf.getChannelData(1)[0], -0.5);

    // 2. Asyncify unwinding (state === 1): must NOT call _audio_callback or _malloc (even for oversized buffer!)
    mod.Asyncify.state = 1;
    const bigBuf = new MockAudioBuffer(2, 4096, 44100);
    bigBuf.getChannelData(0).fill(99);
    bigBuf.getChannelData(1).fill(99);
    sp.onaudioprocess({ outputBuffer: bigBuf });
    assert.equal(audioCallbackCalls, 1, 'Must not re-enter _audio_callback while Asyncify is unwinding');
    assert.equal(mallocCalls, mallocAfterEnable, 'Must not call _malloc while Asyncify is unwinding');
    assert.equal(bigBuf.getChannelData(0)[0], 0);
    assert.equal(bigBuf.getChannelData(1)[0], 0);

    // 3. Asyncify rewinding (state === 2): also guarded cleanly
    mod.Asyncify.state = 2;
    outBuf.getChannelData(0).fill(99);
    outBuf.getChannelData(1).fill(99);
    sp.onaudioprocess({ outputBuffer: outBuf });
    assert.equal(audioCallbackCalls, 1, 'Must not re-enter _audio_callback while Asyncify is rewinding');
    assert.equal(outBuf.getChannelData(0)[0], 0);
    assert.equal(outBuf.getChannelData(1)[0], 0);

    // 4. Asyncify idle again (state === 0): live FM resumes immediately
    mod.Asyncify.state = 0;
    sp.onaudioprocess({ outputBuffer: outBuf });
    assert.equal(audioCallbackCalls, 2);
    assert.equal(outBuf.getChannelData(0)[0], 0.5);
    assert.equal(outBuf.getChannelData(1)[0], -0.5);

    bridge.dispose();
  });

  it('runs xsystem4 AliceHubPcmProcessor ring buffer at native 44.1kHz & resampled 48kHz with recycling and pause flush', () => {
    class FakeAudioWorkletProcessor {
      constructor() {
        this.port = { onmessage: null, postMessage: () => {} };
      }
    }

    // 1. Native 44100 Hz fast path
    let PcmProc44 = null;
    new Function('AudioWorkletProcessor', 'registerProcessor', 'sampleRate', PCM_WORKLET_PROCESSOR_CODE)(
      FakeAudioWorkletProcessor,
      (name, cls) => {
        assert.equal(name, 'alicehub-pcm-processor');
        PcmProc44 = cls;
      },
      44100,
    );
    assert.ok(PcmProc44);
    const p44 = new PcmProc44({ processorOptions: { srcSampleRate: 44100 } });
    const msgs44 = [];
    p44.port.postMessage = (m) => msgs44.push(m);
    const chunkL = new Float32Array(2048).fill(0.25);
    const chunkR = new Float32Array(2048).fill(-0.25);
    p44.port.onmessage({ data: { left: chunkL, right: chunkR } });
    assert.equal(msgs44.some((m) => m.recycle === true), true, 'Worklet should recycle Float32Array buffers');

    const outL = new Float32Array(128);
    const outR = new Float32Array(128);
    p44.process([], [[outL, outR]]);
    assert.equal(outL[0], 0.25);
    assert.equal(outR[0], -0.25);
    assert.equal(msgs44.some((m) => m.need === 2048), true, 'Worklet should request refill up to watermark');

    // Pausing flushes queued audio and outputs silence
    p44.port.onmessage({ data: { paused: true } });
    p44.process([], [[outL, outR]]);
    assert.equal(outL[0], 0);
    assert.equal(outR[0], 0);

    // 2. Resampled 48000 Hz device path preserves pitch via linear interpolation
    let PcmProc48 = null;
    new Function('AudioWorkletProcessor', 'registerProcessor', 'sampleRate', PCM_WORKLET_PROCESSOR_CODE)(
      FakeAudioWorkletProcessor,
      (_name, cls) => {
        PcmProc48 = cls;
      },
      48000,
    );
    const p48 = new PcmProc48({ processorOptions: { srcSampleRate: 44100 } });
    const rampL = new Float32Array(2048);
    const rampR = new Float32Array(2048);
    for (let i = 0; i < 2048; i++) {
      rampL[i] = i / 2048;
      rampR[i] = -i / 2048;
    }
    p48.port.onmessage({ data: { left: rampL, right: rampR } });
    p48.process([], [[outL, outR]]);
    assert.equal(outL[0], 0);
    assert.ok(outL[1] > 0 && outL[1] < 1 / 2048, '48kHz linear interpolation step must be < 1 source sample');
    assert.ok(outR[1] < 0);
  });

  it('defers System 3 FM worklet refill during Asyncify unwind instead of splicing silence, caches decoded PCM, and applies BGI loop points + fade-in', async () => {
    const mod = createMockWasmModule();
    mod.Asyncify = { state: 0 };
    const { MockAudioContext, instances } = createMockAudioContextClass();
    let decodeCalls = 0;
    class CountingAudioContext extends MockAudioContext {
      constructor(opts) {
        super();
        this.ctorOpts = opts;
      }
      async decodeAudioData(ab) {
        decodeCalls += 1;
        return super.decodeAudioData(ab);
      }
    }

    const prewarmed = createPlaybackAudioContext(CountingAudioContext, { sampleRate: 44100 });
    assert.equal(prewarmed.ctorOpts.latencyHint, 'playback');
    assert.equal(prewarmed.ctorOpts.sampleRate, 44100);

    const bridge = createXSystem35Bridge(mod, {
      AudioContextClass: CountingAudioContext,
      audioContext: prewarmed,
    });

    // 1. Identical short PCM payloads hit the decoded AudioBuffer LRU cache
    const ptr = mod._malloc(16);
    mod.HEAPU8.set([11, 22, 33, 44, 55, 66, 77, 88], ptr);
    assert.equal(await bridge.audio.pcm_load_data(1, ptr, 8), true);
    assert.equal(await bridge.audio.pcm_load_data(2, ptr, 8), true);
    assert.equal(decodeCalls, 1, 'Second decode of identical SE bytes should hit LRU cache');

    // 2. cdPlayer.playData applies BGI loopStart / loopEnd and fade-in cleanly
    bridge.cdPlayer.playData(6, ptr, 8, 1, 0.1, 0.9, 500, 0.8);
    await new Promise((r) => setTimeout(r, 15));
    const cdSrc = prewarmed.sources[prewarmed.sources.length - 1];
    assert.equal(cdSrc.loop, true);
    assert.equal(cdSrc.loopStart, 0.1);
    assert.equal(cdSrc.loopEnd, 0.9);

    bridge.dispose();
    assert.equal(instances.length, 1);
  });

  it('handles finite PCM loop > 1 without hanging waitend, guards Asyncify.currData, resolves playlist.txt + subdirs, and closes unused prewarmed AudioContext on dispose', async () => {
    const mod = createMockWasmModule();
    mod.Asyncify = { state: 0, currData: 0 };
    let asyncCcallCount = 0;
    mod.ccall = async (name, _ret, _argTypes, args) => {
      asyncCcallCount += 1;
      return mod._ald_getdata(args[0], args[1]);
    };

    // Mount bgm/playlist.txt with /game-relative path (real R2 rance41 format) + bgm/kichiku_02.mp3 via LAZYFS node
    const playlistBytes = new TextEncoder().encode('# ignored\nbgm/kichiku_02.mp3\n');
    const mp3Bytes = new Uint8Array([33, 44, 55, 66]);
    mod.FS.analyzePath = (p) => ({ exists: p === '/game/bgm/playlist.txt' });
    mod.FS.readFile = (p) => (p === '/game/bgm/playlist.txt' ? playlistBytes : undefined);
    mod.FS.readdir = (p) => {
      if (p === '/game') return ['.', '..', 'bgm'];
      if (p === '/game/bgm') return ['.', '..', 'playlist.txt', 'kichiku_02.mp3'];
      return [];
    };
    mod.FS.stat = (p) => ({ mode: p === '/game/bgm' ? 0o040777 : 0o100666 });
    mod.FS.isDir = (m) => (m & 0o170000) === 0o040000;
    mod.FS.lookupPath = (p) =>
      p === '/game/bgm/kichiku_02.mp3'
        ? { node: { _lazyFile: new Blob([mp3Bytes]) } }
        : { node: null };

    const { MockAudioContext, instances } = createMockAudioContextClass();
    const bridge = createXSystem35Bridge(mod, { AudioContextClass: MockAudioContext });

    // 1. Finite loop > 1 with real AudioBufferSourceNode attaches onended BEFORE start/stop and resolves pcm_waitend cleanly
    const ptr = mod._malloc(8);
    mod.HEAPU8.set([10, 20, 30, 40, 50, 60, 70, 80], ptr);
    assert.equal(await bridge.audio.pcm_load_data(1, ptr, 8), true);
    const prevNodeCtor = globalThis.AudioBufferSourceNode;
    try {
      // Trigger once to obtain MockBufferSource constructor
      assert.equal(bridge.audio.pcm_start(1, 1), true);
      const ctx = instances[0];
      const probeSrc = ctx.sources[ctx.sources.length - 1];
      probeSrc.triggerEnd();
      globalThis.AudioBufferSourceNode = probeSrc.constructor;

      assert.equal(bridge.audio.pcm_start(1, 3), true);
      const loopSrc = ctx.sources[ctx.sources.length - 1];
      assert.equal(loopSrc.loop, true);
      assert.equal(typeof loopSrc.onended, 'function', 'Finite loop > 1 must attach onended');
      let waited = false;
      const waitP = bridge.audio.pcm_waitend(1).then(() => { waited = true; });
      loopSrc.triggerEnd();
      await waitP;
      assert.equal(waited, true);
      assert.equal(bridge.audio.pcm_isplaying(1), false);
    } finally {
      globalThis.AudioBufferSourceNode = prevNodeCtor;
    }

    // 2. Asyncify.currData non-zero blocks re-entrant readAldData even if state === 0
    mod.Asyncify.currData = 12345;
    assert.equal(await bridge.audio.pcm_load(2, 1, 1), false);
    assert.equal(asyncCcallCount, 0);
    mod.Asyncify.currData = 0;

    // 3. playlist.txt + bgm/ subdir discovery works for hasAudioTrack and cdPlayer.play(2)
    assert.equal(bridge.cdPlayer.hasAudioTrack(), 1);
    bridge.cdPlayer.play(2, true);
    await new Promise((r) => setTimeout(r, 15));
    assert.equal(bridge.cdPlayer.getPosition() & 0xff, 2);

    bridge.dispose();

    // 4. Prewarmed AudioContext is closed on dispose() even if unlockAudio() was never called
    const unusedCtx = new MockAudioContext();
    const bridge2 = createXSystem35Bridge(mod, { AudioContextClass: MockAudioContext, audioContext: unusedCtx });
    bridge2.dispose();
    assert.equal(unusedCtx.closed, true);

    // 5. Superseded/cancelled bridge.dispose() must NOT clear globalThis.__alicehubTimers of a newer active bridge
    const prevTimers = globalThis.__alicehubTimers;
    try {
      const oldBridge = createXSystem35Bridge(mod, { AudioContextClass: MockAudioContext });
      const newBridge = createXSystem35Bridge(mod, { AudioContextClass: MockAudioContext });
      assert.equal(globalThis.xsystem35, newBridge);

      let newGameTimerFired = false;
      const newTimerId = setTimeout(() => { newGameTimerFired = true; }, 25);
      globalThis.__alicehubTimers = [newTimerId];

      // Disposing the superseded oldBridge must leave newBridge's timers intact
      oldBridge.dispose();
      assert.equal(globalThis.xsystem35, newBridge);
      assert.deepEqual(globalThis.__alicehubTimers, [newTimerId]);

      await new Promise((r) => setTimeout(r, 40));
      assert.equal(newGameTimerFired, true, 'New bridge timer must still fire after superseded bridge.dispose()');

      // Disposing the active newBridge MUST clear globalThis.__alicehubTimers
      let clearedTimerFired = false;
      const cancelMeId = setTimeout(() => { clearedTimerFired = true; }, 30);
      globalThis.__alicehubTimers = [cancelMeId];
      newBridge.dispose();
      assert.deepEqual(globalThis.__alicehubTimers, []);
      await new Promise((r) => setTimeout(r, 45));
      assert.equal(clearedTimerFired, false, 'Active bridge dispose() must clear globalThis.__alicehubTimers');
    } finally {
      globalThis.__alicehubTimers = prevTimers;
    }
  });
});
