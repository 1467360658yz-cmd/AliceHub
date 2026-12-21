/**
 * AliceHub Web Player — Unified `globalThis.xsystem35` Shell & WebAudio Bridge
 * Supports BOTH `xsystem35` (PCM slots, CD/BGM *BA.ALD, MIDI, texthook, lazy mincho font)
 * and `system3` (PCM 3-arg `pcm_load_data`, `enable_audio_hook()` FM/ymfm pull audio, `onExit`).
 */

import { ensureFsDir } from './lazyfs.js';
import { fetchAssetWithCache } from './asset_cache.js';
import { t } from './i18n.js';

const DRIFILE_WAVE = 2;
const DRIFILE_BGM = 6;
const CD_FPS = 75;
const FM_BUFFER_FRAMES = 2048;
const FM_FALLBACK_BUFFER_FRAMES = 4096;
const AUDIO_DECODE_CACHE_MAX_BYTES = 32 * 1024 * 1024;
const AUDIO_DECODE_CACHE_MAX_INPUT = 8 * 1024 * 1024;

export function createPlaybackAudioContext(
  AudioContextClass = globalThis.AudioContext || globalThis.webkitAudioContext || null,
  { sampleRate = 0 } = {},
) {
  if (!AudioContextClass) return null;
  if (sampleRate > 0) {
    try {
      return new AudioContextClass({ latencyHint: 'playback', sampleRate });
    } catch {
      // Fall back to browser default sample rate with playback latencyHint
    }
  }
  try {
    return new AudioContextClass({ latencyHint: 'playback' });
  } catch {
    return new AudioContextClass();
  }
}

export const WORKLET_PROCESSOR_CODE = `
class AliceHubFmProcessor extends AudioWorkletProcessor {
  constructor() {
    super();
    this.cap = 16384;
    this.mask = 16383;
    this.ringL = new Float32Array(this.cap);
    this.ringR = new Float32Array(this.cap);
    this.readPos = 0;
    this.writePos = 0;
    this.queuedFrames = 0;
    this.liveFrames = 0;
    this.requested = 0;
    this.chunkFrames = 2048;
    this.silentWatermark = 4096;
    this.liveWatermark = 10240;
    this.port.onmessage = (e) => {
      const msg = e.data;
      if (!msg) return;
      if (msg.reset) {
        this.readPos = 0;
        this.writePos = 0;
        this.queuedFrames = 0;
        this.liveFrames = 0;
        this.requested = 0;
        return;
      }
      if (this.requested > 0) this.requested--;
      if (typeof msg.silence === 'number') {
        const frames = Math.min(msg.silence | 0, this.cap - this.queuedFrames);
        if (frames > 0) {
          let w = this.writePos;
          const first = Math.min(frames, this.cap - w);
          this.ringL.fill(0, w, w + first);
          this.ringR.fill(0, w, w + first);
          const rem = frames - first;
          if (rem > 0) {
            this.ringL.fill(0, 0, rem);
            this.ringR.fill(0, 0, rem);
          }
          this.writePos = (w + frames) & this.mask;
          this.queuedFrames += frames;
        }
        return;
      }
      if (!msg.left || !msg.right) return;
      const srcL = msg.left;
      const srcR = msg.right;
      // When live audio arrives after idle silence, trim excess queued silence so music starts promptly.
      if (this.liveFrames === 0 && this.queuedFrames > 256) {
        const drop = this.queuedFrames - 256;
        this.readPos = (this.readPos + drop) & this.mask;
        this.queuedFrames = 256;
      }
      const frames = Math.min(srcL.length, this.cap - this.queuedFrames);
      if (frames > 0) {
        let w = this.writePos;
        const first = Math.min(frames, this.cap - w);
        this.ringL.set(srcL.subarray(0, first), w);
        this.ringR.set(srcR.subarray(0, first), w);
        const rem = frames - first;
        if (rem > 0) {
          this.ringL.set(srcL.subarray(first, frames), 0);
          this.ringR.set(srcR.subarray(first, frames), 0);
        }
        this.writePos = (w + frames) & this.mask;
        this.queuedFrames += frames;
        this.liveFrames = this.queuedFrames;
      }
      // Return buffers to main-thread pool to avoid steady-state GC pauses.
      try {
        this.port.postMessage({ recycle: true, left: srcL, right: srcR }, [srcL.buffer, srcR.buffer]);
      } catch (_err) {
        // Ignore in mock ports that do not support transfer lists
      }
    };
  }
  process(inputs, outputs) {
    const out = outputs[0];
    if (!out || out.length === 0) return true;
    const outL = out[0];
    const outR = out[1] || out[0];
    const need = outL.length;
    const take = Math.min(need, this.queuedFrames);
    if (take > 0) {
      let r = this.readPos;
      const first = Math.min(take, this.cap - r);
      outL.set(this.ringL.subarray(r, r + first), 0);
      if (outR !== outL) outR.set(this.ringR.subarray(r, r + first), 0);
      const rem = take - first;
      if (rem > 0) {
        outL.set(this.ringL.subarray(0, rem), first);
        if (outR !== outL) outR.set(this.ringR.subarray(0, rem), first);
      }
      this.readPos = (r + take) & this.mask;
      this.queuedFrames -= take;
      if (this.liveFrames > 0) {
        this.liveFrames = Math.max(0, this.liveFrames - take);
      }
    }
    if (take < need) {
      outL.fill(0, take, need);
      if (outR !== outL) outR.fill(0, take, need);
    }
    const target = this.liveFrames > 0 ? this.liveWatermark : this.silentWatermark;
    while (this.queuedFrames + this.requested * this.chunkFrames < target && this.requested < 6) {
      this.requested++;
      this.port.postMessage({ need: this.chunkFrames });
    }
    return true;
  }
}
registerProcessor('alicehub-fm-processor', AliceHubFmProcessor);
`;

export const PCM_WORKLET_PROCESSOR_CODE = `
class AliceHubPcmProcessor extends AudioWorkletProcessor {
  constructor(options) {
    super();
    const opts = (options && options.processorOptions) || {};
    this.srcSampleRate = opts.srcSampleRate > 0 ? opts.srcSampleRate : 44100;
    this.dstSampleRate = typeof sampleRate === 'number' && sampleRate > 0 ? sampleRate : this.srcSampleRate;
    this.ratio = this.srcSampleRate / this.dstSampleRate;
    this.exactRate = Math.abs(this.ratio - 1.0) < 1e-6;
    this.cap = 16384;
    this.mask = 16383;
    this.ringL = new Float32Array(this.cap);
    this.ringR = new Float32Array(this.cap);
    this.readPos = 0;
    this.writePos = 0;
    this.queuedFrames = 0;
    this.fracPos = 0;
    this.lastL = 0;
    this.lastR = 0;
    this.requested = 0;
    this.paused = false;
    this.chunkFrames = 2048;
    this.targetWatermark = 10240;
    this.port.onmessage = (e) => {
      const msg = e.data;
      if (!msg) return;
      if (typeof msg.paused === 'boolean') {
        this.paused = msg.paused;
        if (this.paused) {
          this.readPos = 0;
          this.writePos = 0;
          this.queuedFrames = 0;
          this.fracPos = 0;
          this.requested = 0;
        }
        return;
      }
      if (msg.reset) {
        this.readPos = 0;
        this.writePos = 0;
        this.queuedFrames = 0;
        this.fracPos = 0;
        this.requested = 0;
        return;
      }
      if (this.requested > 0) this.requested--;
      if (typeof msg.silence === 'number') {
        const frames = Math.min(msg.silence | 0, this.cap - this.queuedFrames);
        if (frames > 0) {
          let w = this.writePos;
          const first = Math.min(frames, this.cap - w);
          this.ringL.fill(0, w, w + first);
          this.ringR.fill(0, w, w + first);
          const rem = frames - first;
          if (rem > 0) {
            this.ringL.fill(0, 0, rem);
            this.ringR.fill(0, 0, rem);
          }
          this.writePos = (w + frames) & this.mask;
          this.queuedFrames += frames;
        }
        return;
      }
      if (!msg.left || !msg.right) return;
      const srcL = msg.left;
      const srcR = msg.right;
      const frames = Math.min(srcL.length, this.cap - this.queuedFrames);
      if (frames > 0) {
        let w = this.writePos;
        const first = Math.min(frames, this.cap - w);
        this.ringL.set(srcL.subarray(0, first), w);
        this.ringR.set(srcR.subarray(0, first), w);
        const rem = frames - first;
        if (rem > 0) {
          this.ringL.set(srcL.subarray(first, frames), 0);
          this.ringR.set(srcR.subarray(first, frames), 0);
        }
        this.writePos = (w + frames) & this.mask;
        this.queuedFrames += frames;
      }
      try {
        this.port.postMessage({ recycle: true, left: srcL, right: srcR }, [srcL.buffer, srcR.buffer]);
      } catch (_err) {
        // Ignore in mock ports
      }
    };
  }
  process(inputs, outputs) {
    const out = outputs[0];
    if (!out || out.length === 0) return true;
    const outL = out[0];
    const outR = out[1] || out[0];
    const need = outL.length;
    if (this.paused) {
      outL.fill(0);
      if (outR !== outL) outR.fill(0);
      return true;
    }
    if (this.exactRate) {
      const take = Math.min(need, this.queuedFrames);
      if (take > 0) {
        let r = this.readPos;
        const first = Math.min(take, this.cap - r);
        outL.set(this.ringL.subarray(r, r + first), 0);
        if (outR !== outL) outR.set(this.ringR.subarray(r, r + first), 0);
        const rem = take - first;
        if (rem > 0) {
          outL.set(this.ringL.subarray(0, rem), first);
          if (outR !== outL) outR.set(this.ringR.subarray(0, rem), first);
        }
        this.readPos = (r + take) & this.mask;
        this.queuedFrames -= take;
        this.lastL = outL[take - 1];
        this.lastR = outR[take - 1];
      }
      if (take < need) {
        // Smooth decay on rare underrun to avoid hard click
        let l = this.lastL;
        let r = this.lastR;
        for (let i = take; i < need; i++) {
          l *= 0.85;
          r *= 0.85;
          outL[i] = l;
          if (outR !== outL) outR[i] = r;
        }
        this.lastL = l;
        this.lastR = r;
      }
    } else {
      const mask = this.mask;
      const ringL = this.ringL;
      const ringR = this.ringR;
      let r = this.readPos;
      let q = this.queuedFrames;
      let frac = this.fracPos;
      const step = this.ratio;
      let i = 0;
      for (; i < need && q >= 2; i++) {
        const nextIdx = (r + 1) & mask;
        const l = ringL[r] + (ringL[nextIdx] - ringL[r]) * frac;
        const rv = ringR[r] + (ringR[nextIdx] - ringR[r]) * frac;
        outL[i] = l;
        if (outR !== outL) outR[i] = rv;
        frac += step;
        const adv = frac | 0;
        if (adv > 0) {
          frac -= adv;
          const consume = Math.min(adv, q);
          r = (r + consume) & mask;
          q -= consume;
        }
      }
      this.readPos = r;
      this.queuedFrames = q;
      this.fracPos = frac;
      if (i > 0) {
        this.lastL = outL[i - 1];
        this.lastR = outR[i - 1];
      }
      if (i < need) {
        let l = this.lastL;
        let rv = this.lastR;
        for (; i < need; i++) {
          l *= 0.85;
          rv *= 0.85;
          outL[i] = l;
          if (outR !== outL) outR[i] = rv;
        }
        this.lastL = l;
        this.lastR = rv;
      }
    }
    while (this.queuedFrames + this.requested * this.chunkFrames < this.targetWatermark && this.requested < 6) {
      this.requested++;
      this.port.postMessage({ need: this.chunkFrames });
    }
    return true;
  }
}
registerProcessor('alicehub-pcm-processor', AliceHubPcmProcessor);
`;

function clamp(val, min, max) {
  return Math.max(min, Math.min(max, val));
}

function setGainSmooth(gainParam, target, ctx) {
  if (!gainParam) return;
  if (ctx && typeof gainParam.setTargetAtTime === 'function' && Number.isFinite(ctx.currentTime)) {
    try {
      gainParam.setTargetAtTime(target, ctx.currentTime, 0.005);
      return;
    } catch {
      // Fall through to direct assignment
    }
  }
  gainParam.value = target;
}

function hashAudioBytes(bytes) {
  let h1 = 0x811c9dc5;
  let h2 = 0x01000193;
  const len = bytes.byteLength;
  const step = len > 4096 ? Math.floor(len / 512) : 1;
  for (let i = 0; i < len; i += step) {
    const b = bytes[i];
    h1 = Math.imul(h1 ^ b, 0x01000193) >>> 0;
    h2 = Math.imul(h2 ^ b, 0x85ebca6b) >>> 0;
  }
  // Mix tail bytes to distinguish files with identical prefixes
  const tailStart = Math.max(0, len - 32);
  for (let i = tailStart; i < len; i++) {
    const b = bytes[i];
    h1 = Math.imul(h1 ^ b, 0x01000193) >>> 0;
    h2 = Math.imul(h2 ^ (b + i), 0x85ebca6b) >>> 0;
  }
  return `${len}:${h1.toString(16)}:${h2.toString(16)}`;
}

export function createXSystem35Bridge(moduleRef, options = {}) {
  const {
    AudioContextClass = globalThis.AudioContext || globalThis.webkitAudioContext || null,
    audioContext: prewarmedAudioContext = null,
    fetchFn = globalThis.fetch?.bind(globalThis),
    cacheStorage = undefined,
    promptFn = typeof globalThis.prompt === 'function' ? globalThis.prompt.bind(globalThis) : null,
    minchoFontUrl = './assets/fonts/mincho.ttf',
    mixerMode = 'engine', // 'bridge' applies user master/bgm/se/mute directly (System 3); 'engine' delegates to C volume_set_user_overrides
    enableWebAudio = true, // false for xsystem4 (which manages its own SDL2/OpenAL AudioContext)
    syncDebounceMs = 400,
    onTitleChange = null,
    onWindowSizeChanged = null,
    onSkipStateChange = null,
    onMouseMoveEffect = null,
    onTextMessage = null,
    onSyncComplete = null,
    onSyncError = null,
    onExit = null,
  } = options;

  let disposed = false;
  let audioCtx = null;
  let masterGain = null;
  let bgmBusGain = null;
  let seBusGain = null;
  let bgMuted = false;
  let userMixer = { master: 100, bgm: 100, se: 100, voice: 100, muteMask: 0 };

  // Track timers globally as an Array (shared with xsystem35/system3 EM_ASM `.push(setInterval(...))`)
  if (!Array.isArray(globalThis.__alicehubTimers)) {
    globalThis.__alicehubTimers = [];
  }
  const ownedTimers = new Set();

  function trackTimeout(fn, ms) {
    const id = setTimeout(() => {
      ownedTimers.delete(id);
      if (Array.isArray(globalThis.__alicehubTimers)) {
        const idx = globalThis.__alicehubTimers.indexOf(id);
        if (idx >= 0) globalThis.__alicehubTimers.splice(idx, 1);
      }
      if (!disposed) fn();
    }, ms);
    ownedTimers.add(id);
    globalThis.__alicehubTimers.push(id);
    return id;
  }

  function clearTrackedTimer(id) {
    if (id == null) return;
    clearTimeout(id);
    clearInterval(id);
    ownedTimers.delete(id);
    if (Array.isArray(globalThis.__alicehubTimers)) {
      const idx = globalThis.__alicehubTimers.indexOf(id);
      if (idx >= 0) globalThis.__alicehubTimers.splice(idx, 1);
    }
  }

  function getModule() {
    return typeof moduleRef === 'function' ? moduleRef() : moduleRef;
  }

  function applyBusGains() {
    if (!masterGain) return;
    if (bgMuted) {
      setGainSmooth(masterGain.gain, 0, audioCtx);
      return;
    }
    if (mixerMode === 'bridge') {
      const mMuted = (userMixer.muteMask & 1) !== 0;
      const bMuted = (userMixer.muteMask & 2) !== 0;
      const sMuted = (userMixer.muteMask & 4) !== 0;
      setGainSmooth(masterGain.gain, mMuted ? 0 : clamp(userMixer.master, 0, 150) / 100, audioCtx);
      if (bgmBusGain) {
        setGainSmooth(bgmBusGain.gain, bMuted ? 0 : clamp(userMixer.bgm, 0, 200) / 100, audioCtx);
      }
      if (seBusGain) {
        setGainSmooth(seBusGain.gain, sMuted ? 0 : clamp(userMixer.se, 0, 200) / 100, audioCtx);
      }
    } else {
      setGainSmooth(masterGain.gain, 1.0, audioCtx);
      if (bgmBusGain) setGainSmooth(bgmBusGain.gain, 1.0, audioCtx);
      if (seBusGain) setGainSmooth(seBusGain.gain, 1.0, audioCtx);
    }
  }

  function ensureAudioContext() {
    if (disposed || !enableWebAudio) return null;
    if (!audioCtx) {
      const candidate =
        prewarmedAudioContext && prewarmedAudioContext.state !== 'closed'
          ? prewarmedAudioContext
          : createPlaybackAudioContext(AudioContextClass);
      if (candidate) {
        audioCtx = candidate;
        masterGain = audioCtx.createGain();
        bgmBusGain = audioCtx.createGain();
        seBusGain = audioCtx.createGain();
        bgmBusGain.connect(masterGain);
        seBusGain.connect(masterGain);
        masterGain.connect(audioCtx.destination);
        applyBusGains();
      }
    }
    if (
      audioCtx &&
      audioCtx.state !== 'running' &&
      audioCtx.state !== 'closed' &&
      typeof audioCtx.resume === 'function'
    ) {
      audioCtx.resume().catch(() => {});
    }
    return audioCtx;
  }

  /* ------------------------------------------------------------------------
     ALD Data Reader (wasm32 struct _dridata layout: [size, data_raw, data])
     Note: xsystem35's pcm.emscripten.c and bgm.emscripten.c load ALD entries
     on the C side before calling JS so LAZYFS Asyncify reads never nest.
     This fallback supports direct JS callers safely via async ccall when
     Asyncify is idle.
     ------------------------------------------------------------------------ */
  async function readAldData(type, no) {
    const mod = getModule();
    if (!mod || typeof mod._ald_getdata !== 'function' || !mod.HEAPU8) {
      return null;
    }
    if (no < 0) return null;

    let ptr = 0;
    if (mod.Asyncify) {
      // Never re-enter an Asyncify-instrumented export while another unwind/sleep is active.
      if (mod.Asyncify.state !== 0 || mod.Asyncify.currData) return null;
      if (typeof mod.ccall === 'function') {
        ptr = await mod.ccall('ald_getdata', 'number', ['number', 'number'], [type, no], { async: true });
      } else {
        ptr = mod._ald_getdata(type, no);
        if (mod.Asyncify.currData && typeof mod.Asyncify.whenDone === 'function') {
          ptr = await mod.Asyncify.whenDone();
        }
      }
    } else {
      ptr = mod._ald_getdata(type, no);
    }
    if (!ptr) return null;
    try {
      const base32 = ptr >>> 2;
      let size = 0;
      let dataPtr = 0;
      if (mod.HEAP32) {
        size = mod.HEAP32[base32] | 0;
        dataPtr = mod.HEAP32[base32 + 2] >>> 0;
      } else if (mod.HEAPU32) {
        size = mod.HEAPU32[base32] | 0;
        dataPtr = mod.HEAPU32[base32 + 2] >>> 0;
      } else if (typeof mod.getValue === 'function') {
        size = mod.getValue(ptr, 'i32') | 0;
        dataPtr = mod.getValue(ptr + 8, '*') >>> 0;
      }
      if (size <= 0 || !dataPtr) return null;
      return mod.HEAPU8.slice(dataPtr, dataPtr + size);
    } finally {
      if (typeof mod._ald_freedata === 'function') {
        mod._ald_freedata(ptr);
      }
    }
  }

  // Bounded decoded AudioBuffer LRU cache for short repeated SE/voice clips
  const decodedAudioCache = new Map(); // key -> { buffer, bytes }
  let decodedAudioCacheBytes = 0;

  function estimateDecodedBufferBytes(buf) {
    if (!buf) return 0;
    const ch = Math.max(1, buf.numberOfChannels || 1);
    const len = Math.max(0, buf.length || 0);
    return ch * len * 4;
  }

  function getCachedDecodedAudio(key) {
    const entry = decodedAudioCache.get(key);
    if (!entry) return null;
    decodedAudioCache.delete(key);
    decodedAudioCache.set(key, entry);
    return entry.buffer;
  }

  function putCachedDecodedAudio(key, buffer) {
    const estBytes = estimateDecodedBufferBytes(buffer);
    if (estBytes <= 0 || estBytes > AUDIO_DECODE_CACHE_MAX_BYTES / 2) return;
    if (decodedAudioCache.has(key)) {
      decodedAudioCacheBytes -= decodedAudioCache.get(key).bytes;
      decodedAudioCache.delete(key);
    }
    decodedAudioCache.set(key, { buffer, bytes: estBytes });
    decodedAudioCacheBytes += estBytes;
    while (decodedAudioCacheBytes > AUDIO_DECODE_CACHE_MAX_BYTES && decodedAudioCache.size > 1) {
      const oldestKey = decodedAudioCache.keys().next().value;
      const oldest = decodedAudioCache.get(oldestKey);
      decodedAudioCache.delete(oldestKey);
      decodedAudioCacheBytes -= oldest?.bytes || 0;
    }
  }

  async function decodeAudioBytes(bytes, { owned = false } = {}) {
    if (!bytes || bytes.byteLength === 0) return null;
    const ctx = ensureAudioContext();
    if (!ctx || typeof ctx.decodeAudioData !== 'function') return null;
    const cacheable = bytes.byteLength <= AUDIO_DECODE_CACHE_MAX_INPUT;
    const cacheKey = cacheable ? hashAudioBytes(bytes) : null;
    if (cacheKey) {
      const cached = getCachedDecodedAudio(cacheKey);
      if (cached) return cached;
    }
    try {
      const copy = (owned && bytes.byteOffset === 0 && bytes.byteLength === bytes.buffer.byteLength)
        ? bytes.buffer
        : bytes.buffer.slice(bytes.byteOffset, bytes.byteOffset + bytes.byteLength);
      const decoded = await ctx.decodeAudioData(copy);
      if (decoded && cacheKey) {
        putCachedDecodedAudio(cacheKey, decoded);
      }
      return decoded;
    } catch {
      return null;
    }
  }

  /* ------------------------------------------------------------------------
     IDBFS Leading-Edge Sync (immediate flush when idle, coalesced follow-ups)
     ------------------------------------------------------------------------ */
  let syncTimer = null;
  let syncPendingMicrotask = false;
  let syncInFlight = false;
  let syncQueuedAgain = false;
  const syncWaiters = [];

  function settleSyncWaiters(err) {
    while (syncWaiters.length) {
      const w = syncWaiters.shift();
      if (err) w.reject(err);
      else w.resolve();
    }
  }

  function runSyncNow() {
    const mod = getModule();
    if (!mod?.FS || typeof mod.FS.syncfs !== 'function') {
      syncQueuedAgain = false;
      settleSyncWaiters(null);
      return;
    }
    if (syncInFlight) {
      syncQueuedAgain = true;
      return;
    }
    syncInFlight = true;
    try {
      mod.FS.syncfs(false, (err) => {
        syncInFlight = false;
        if (err) {
          onSyncError?.(err);
        } else {
          onSyncComplete?.();
        }
        if (syncQueuedAgain && !disposed) {
          syncQueuedAgain = false;
          runSyncNow();
          return;
        }
        syncQueuedAgain = false;
        settleSyncWaiters(err || null);
      });
    } catch (err) {
      syncInFlight = false;
      syncQueuedAgain = false;
      onSyncError?.(err);
      settleSyncWaiters(err);
    }
  }

  function scheduleSyncFs() {
    if (disposed) return;
    if (syncInFlight) {
      // Coalesce all writes arriving while an IDB sync is already running
      syncQueuedAgain = true;
      return;
    }
    if (syncPendingMicrotask) {
      // Coalesce burst writes within the same JS turn before starting leading-edge sync
      return;
    }
    if (syncTimer !== null) {
      clearTrackedTimer(syncTimer);
      syncTimer = null;
    }
    syncPendingMicrotask = true;
    queueMicrotask(() => {
      if (!syncPendingMicrotask) return;
      syncPendingMicrotask = false;
      if (!disposed) {
        runSyncNow();
      }
    });
  }

  function flushSyncFs() {
    syncPendingMicrotask = false;
    if (syncTimer !== null) {
      clearTrackedTimer(syncTimer);
      syncTimer = null;
    }
    return new Promise((resolve, reject) => {
      syncWaiters.push({ resolve, reject });
      runSyncNow();
    });
  }

  function hasPendingSync() {
    return Boolean(syncInFlight || syncQueuedAgain || syncPendingMicrotask || syncTimer !== null);
  }

  /* ------------------------------------------------------------------------
     Multi-slot PCM Manager + System 3 FM/ymfm Audio Hook
     ------------------------------------------------------------------------ */
  const valance = new Int32Array(16).fill(100);
  const pcmSlots = new Map(); // slot -> state

  let fmHookNode = null;
  let fmHookPending = false;
  let fmWorkletUrl = null;
  let fmWasmBufPtr = 0;
  let fmWasmBufFrames = FM_BUFFER_FRAMES;
  const fmBufPool = []; // Recycled { left: Float32Array, right: Float32Array } pairs
  const fmPendingRetries = []; // { frames, attempts } deferred while Asyncify is mid-unwind/rewind
  let fmRetryTimer = null;

  function acquireFmPair(nFrames) {
    for (let i = fmBufPool.length - 1; i >= 0; i--) {
      const pair = fmBufPool[i];
      if (pair.left.length === nFrames && pair.right.length === nFrames && pair.left.buffer.byteLength > 0 && pair.right.buffer.byteLength > 0) {
        fmBufPool.splice(i, 1);
        return pair;
      }
    }
    return { left: new Float32Array(nFrames), right: new Float32Array(nFrames) };
  }

  function recycleFmPair(left, right) {
    if (!left || !right || left.buffer.byteLength === 0 || right.buffer.byteLength === 0) return;
    if (fmBufPool.length < 8) {
      fmBufPool.push({ left, right });
    }
  }

  function computeSlotGain(slotState) {
    const ch = slotState.ch >= 0 && slotState.ch < valance.length ? slotState.ch : 1;
    // Allow valance up to 300 so xsystem35's user mixer boost (>100%) is preserved accurately.
    return clamp(valance[ch], 0, 300) * clamp(slotState.volume, 0, 100) / 10000;
  }

  function resolveSlotWaiters(slotState) {
    if (!slotState?.waiters?.length) return;
    const list = slotState.waiters.splice(0, slotState.waiters.length);
    for (const resolve of list) resolve();
  }

  function stopSlotSource(slotState) {
    if (!slotState) return;
    if (slotState.fadeTimer !== null) {
      clearTrackedTimer(slotState.fadeTimer);
      slotState.fadeTimer = null;
    }
    slotState.playing = false;
    slotState.remainingLoops = 0;
    if (slotState.source) {
      const src = slotState.source;
      slotState.source = null;
      src.onended = null;
      try {
        src.stop();
      } catch {
        // already stopped
      }
      try {
        src.disconnect();
      } catch {
        // ignore
      }
    }
    if (slotState.gainNode) {
      try {
        slotState.gainNode.disconnect();
      } catch {
        // ignore
      }
      slotState.gainNode = null;
    }
    resolveSlotWaiters(slotState);
  }

  function storeDecodedSlot(slot, buffer, ch) {
    if (!buffer) return false;
    const prev = pcmSlots.get(slot);
    if (prev) stopSlotSource(prev);
    pcmSlots.set(slot, {
      buffer,
      ch: typeof ch === 'number' ? ch : 1,
      volume: prev ? prev.volume : 100,
      source: null,
      gainNode: null,
      playing: false,
      startTime: 0,
      loopInfinite: false,
      remainingLoops: 0,
      fadeTimer: null,
      waiters: [],
    });
    return true;
  }

  function startSlotPlayback(slotState, loop) {
    const ctx = ensureAudioContext();
    if (!ctx || !slotState?.buffer) return false;

    const src = ctx.createBufferSource();
    src.buffer = slotState.buffer;
    const gain = ctx.createGain();
    gain.gain.value = computeSlotGain(slotState);
    src.connect(gain);
    const destBus = slotState.ch === 0 ? bgmBusGain : seBusGain;
    gain.connect(destBus || masterGain || ctx.destination);

    slotState.source = src;
    slotState.gainNode = gain;
    slotState.playing = true;
    slotState.startTime = ctx.currentTime;

    let scheduledEndTime = null;
    if (loop === 0) {
      src.loop = true;
      slotState.loopInfinite = true;
      slotState.remainingLoops = 0;
    } else if (
      loop > 1 &&
      slotState.buffer.duration > 0 &&
      typeof globalThis.AudioBufferSourceNode === 'function' &&
      src instanceof globalThis.AudioBufferSourceNode
    ) {
      // Sample-accurate finite looping on WebAudio render thread (zero main-thread gap)
      src.loop = true;
      slotState.loopInfinite = false;
      slotState.remainingLoops = 0;
      scheduledEndTime = slotState.startTime + (loop | 0) * slotState.buffer.duration;
    } else {
      src.loop = false;
      slotState.loopInfinite = false;
      slotState.remainingLoops = Math.max(0, (loop | 0) - 1);
    }

    src.onended = () => {
      if (slotState.source !== src) return;
      if (!disposed && slotState.playing && slotState.remainingLoops > 0) {
        const nextLoops = slotState.remainingLoops;
        slotState.source = null;
        try {
          gain.disconnect();
        } catch {
          // ignore
        }
        slotState.gainNode = null;
        startSlotPlayback(slotState, nextLoops);
        return;
      }
      slotState.playing = false;
      slotState.source = null;
      try {
        gain.disconnect();
      } catch {
        // ignore
      }
      slotState.gainNode = null;
      resolveSlotWaiters(slotState);
    };

    if (scheduledEndTime !== null) {
      src.start(slotState.startTime);
      try {
        src.stop(scheduledEndTime);
      } catch {
        // Fallback to sequential loop re-trigger if stop scheduling is unsupported
        src.loop = false;
        slotState.remainingLoops = Math.max(0, (loop | 0) - 1);
      }
    } else {
      src.start(0);
    }
    return true;
  }

  function pumpFmBufferDetailed(frames) {
    const mod = getModule();
    if (disposed || !mod || typeof mod._audio_callback !== 'function' || !fmWasmBufPtr || frames <= 0) {
      return { status: 'silent', samples: null };
    }
    // Never re-enter WASM exports (_malloc / _audio_callback) while an Asyncify unwind/rewind is active.
    if (mod.Asyncify && mod.Asyncify.state !== 0) {
      return { status: 'asyncify', samples: null };
    }
    let nFrames = frames | 0;
    if (nFrames > fmWasmBufFrames) {
      if (typeof mod._malloc === 'function') {
        const nextPtr = mod._malloc(nFrames * 4);
        if (nextPtr) {
          if (typeof mod._free === 'function') {
            try {
              mod._free(fmWasmBufPtr);
            } catch {
              // ignore
            }
          }
          fmWasmBufPtr = nextPtr;
          fmWasmBufFrames = nFrames;
        } else {
          nFrames = fmWasmBufFrames;
        }
      } else {
        nFrames = fmWasmBufFrames;
      }
    }
    const rendered = mod._audio_callback(fmWasmBufPtr, nFrames);
    if (rendered === 0 || rendered === false) {
      return { status: 'silent', samples: null };
    }
    const heap16 = mod.HEAP16;
    if (!heap16) return { status: 'silent', samples: null };
    const { left, right } = acquireFmPair(nFrames);
    const base = fmWasmBufPtr >>> 1;
    const inv = 1 / 32768;
    for (let i = 0; i < nFrames; i++) {
      left[i] = heap16[base + i * 2] * inv;
      right[i] = heap16[base + i * 2 + 1] * inv;
    }
    return { status: 'ok', samples: { left, right } };
  }

  function pumpFmBuffer(frames) {
    const res = pumpFmBufferDetailed(frames);
    return res.status === 'ok' ? res.samples : null;
  }

  function attachScriptProcessorFmHook(ctx) {
    if (typeof ctx.createScriptProcessor !== 'function') return;
    const sp = ctx.createScriptProcessor(FM_FALLBACK_BUFFER_FRAMES, 0, 2);
    sp.onaudioprocess = (ev) => {
      const outL = ev.outputBuffer.getChannelData(0);
      const outR = ev.outputBuffer.numberOfChannels > 1 ? ev.outputBuffer.getChannelData(1) : outL;
      const samples = pumpFmBuffer(outL.length);
      if (samples) {
        outL.set(samples.left);
        if (outR !== outL) outR.set(samples.right);
        recycleFmPair(samples.left, samples.right);
      } else {
        outL.fill(0);
        if (outR !== outL) outR.fill(0);
      }
    };
    sp.connect(bgmBusGain || masterGain || ctx.destination);
    fmHookNode = sp;
  }

  const audioApi = {
    pcm_reset() {
      for (const st of pcmSlots.values()) {
        stopSlotSource(st);
      }
      pcmSlots.clear();
    },

    async pcm_load(slot, no, ch = 1) {
      const bytes = await readAldData(DRIFILE_WAVE, no - 1);
      if (!bytes) return false;
      const buf = await decodeAudioBytes(bytes);
      return storeDecodedSlot(slot, buf, ch);
    },

    async pcm_load_bgm(slot, no, ch = 0) {
      const bytes = await readAldData(DRIFILE_BGM, no - 1);
      if (!bytes) return false;
      const buf = await decodeAudioBytes(bytes);
      return storeDecodedSlot(slot, buf, ch);
    },

    pcm_load_data_cached(slot, ptr, len, ch = 1) {
      const mod = getModule();
      if (!mod?.HEAPU8 || !ptr || len <= 0 || (len >>> 0) > AUDIO_DECODE_CACHE_MAX_INPUT) return false;
      const start = ptr >>> 0;
      const view = mod.HEAPU8.subarray(start, start + (len >>> 0));
      const cached = getCachedDecodedAudio(hashAudioBytes(view));
      if (!cached) return false;
      return storeDecodedSlot(slot, cached, ch);
    },

    async pcm_load_data(slot, ptr, len, ch = 1) {
      const mod = getModule();
      if (!mod?.HEAPU8 || !ptr || len <= 0) return false;
      const bytes = mod.HEAPU8.slice(ptr >>> 0, (ptr >>> 0) + (len >>> 0));
      const buf = await decodeAudioBytes(bytes, { owned: true });
      return storeDecodedSlot(slot, buf, ch);
    },

    async pcm_load_mixlr_data(slot, ptrL, lenL, ptrR, lenR, ch = 1) {
      const mod = getModule();
      const ctx = ensureAudioContext();
      if (!mod?.HEAPU8 || !ctx || !ptrL || lenL <= 0 || !ptrR || lenR <= 0) return false;
      const bytesL = mod.HEAPU8.slice(ptrL >>> 0, (ptrL >>> 0) + (lenL >>> 0));
      const bytesR = mod.HEAPU8.slice(ptrR >>> 0, (ptrR >>> 0) + (lenR >>> 0));
      const [bufL, bufR] = await Promise.all([decodeAudioBytes(bytesL, { owned: true }), decodeAudioBytes(bytesR, { owned: true })]);
      if (!bufL || !bufR) return false;

      const length = Math.max(bufL.length, bufR.length);
      const sampleRate = bufL.sampleRate || ctx.sampleRate || 44100;
      const mixed = ctx.createBuffer(2, length, sampleRate);
      const outL = mixed.getChannelData(0);
      const outR = mixed.getChannelData(1);
      const srcL = bufL.getChannelData(0);
      const srcR = bufR.getChannelData(bufR.numberOfChannels > 1 ? 1 : 0);
      outL.set(srcL.subarray(0, Math.min(srcL.length, length)), 0);
      outR.set(srcR.subarray(0, Math.min(srcR.length, length)), 0);

      return storeDecodedSlot(slot, mixed, ch);
    },

    async pcm_load_mixlr(slot, noL, noR, ch = 1) {
      const ctx = ensureAudioContext();
      if (!ctx) return false;
      const bytesL = await readAldData(DRIFILE_WAVE, noL - 1);
      if (!bytesL) return false;
      const bytesR = await readAldData(DRIFILE_WAVE, noR - 1);
      if (!bytesR) return false;
      const [bufL, bufR] = await Promise.all([decodeAudioBytes(bytesL), decodeAudioBytes(bytesR)]);
      if (!bufL || !bufR) return false;

      const length = Math.max(bufL.length, bufR.length);
      const sampleRate = bufL.sampleRate || ctx.sampleRate || 44100;
      const mixed = ctx.createBuffer(2, length, sampleRate);
      const outL = mixed.getChannelData(0);
      const outR = mixed.getChannelData(1);
      const srcL = bufL.getChannelData(0);
      const srcR = bufR.getChannelData(bufR.numberOfChannels > 1 ? 1 : 0);
      outL.set(srcL.subarray(0, Math.min(srcL.length, length)), 0);
      outR.set(srcR.subarray(0, Math.min(srcR.length, length)), 0);

      return storeDecodedSlot(slot, mixed, ch);
    },

    pcm_unload(slot) {
      const st = pcmSlots.get(slot);
      if (!st) return;
      stopSlotSource(st);
      pcmSlots.delete(slot);
    },

    pcm_start(slot, loop = 1) {
      const st = pcmSlots.get(slot);
      if (!st || !st.buffer) return false;
      stopSlotSource(st);
      return startSlotPlayback(st, loop);
    },

    pcm_stop(slot) {
      const st = pcmSlots.get(slot);
      if (!st) return;
      stopSlotSource(st);
    },

    pcm_fadeout(slot, msec) {
      const st = pcmSlots.get(slot);
      if (!st || !st.playing) return;
      if (msec <= 0 || !audioCtx || !st.gainNode) {
        stopSlotSource(st);
        return;
      }
      const now = audioCtx.currentTime;
      try {
        st.gainNode.gain.cancelScheduledValues(now);
        st.gainNode.gain.setValueAtTime(st.gainNode.gain.value, now);
        st.gainNode.gain.linearRampToValueAtTime(0, now + msec / 1000);
      } catch {
        // ignore audio param scheduling errors in mock contexts
      }
      if (st.fadeTimer !== null) clearTrackedTimer(st.fadeTimer);
      st.fadeTimer = trackTimeout(() => {
        st.fadeTimer = null;
        stopSlotSource(st);
      }, msec);
    },

    pcm_getpos(slot) {
      const st = pcmSlots.get(slot);
      if (!st || !st.playing || !audioCtx) return 0;
      let elapsedMs = Math.floor((audioCtx.currentTime - st.startTime) * 1000);
      if (st.loopInfinite && st.buffer?.duration > 0) {
        const durMs = Math.max(1, Math.round(st.buffer.duration * 1000));
        elapsedMs = elapsedMs % durMs;
      }
      return elapsedMs <= 0 ? 1 : elapsedMs;
    },

    pcm_setvol(slot, lv) {
      const vol = clamp(lv | 0, 0, 100);
      let st = pcmSlots.get(slot);
      if (!st) {
        st = {
          buffer: null,
          ch: 1,
          volume: vol,
          source: null,
          gainNode: null,
          playing: false,
          startTime: 0,
          loopInfinite: false,
          remainingLoops: 0,
          fadeTimer: null,
          waiters: [],
        };
        pcmSlots.set(slot, st);
        return;
      }
      st.volume = vol;
      if (st.gainNode) {
        setGainSmooth(st.gainNode.gain, computeSlotGain(st), audioCtx);
      }
    },

    pcm_getwavelen(slot) {
      const st = pcmSlots.get(slot);
      if (!st?.buffer) return 0;
      return Math.round(st.buffer.duration * 1000);
    },

    pcm_isplaying(slot) {
      const st = pcmSlots.get(slot);
      return Boolean(st && st.playing);
    },

    pcm_waitend(slot) {
      const st = pcmSlots.get(slot);
      if (!st || !st.playing) return Promise.resolve();
      return new Promise((resolve) => {
        st.waiters.push(resolve);
      });
    },

    setValance(vols) {
      if (!vols) return;
      const n = Math.min(valance.length, vols.length);
      for (let i = 0; i < n; i++) {
        valance[i] = clamp(vols[i] | 0, 0, 300);
      }
      for (const st of pcmSlots.values()) {
        if (st.gainNode) {
          setGainSmooth(st.gainNode.gain, computeSlotGain(st), audioCtx);
        }
      }
    },

    enable_audio_hook() {
      const ctx = ensureAudioContext();
      if (!ctx) return 44100;
      const mod = getModule();
      if (!fmWasmBufPtr && mod && typeof mod._malloc === 'function') {
        fmWasmBufPtr = mod._malloc(FM_BUFFER_FRAMES * 4);
        fmWasmBufFrames = FM_BUFFER_FRAMES;
      }
      if (fmHookNode || fmHookPending) {
        return ctx.sampleRate || 44100;
      }

      const canWorklet =
        Boolean(ctx.audioWorklet && typeof ctx.audioWorklet.addModule === 'function') &&
        typeof globalThis.AudioWorkletNode === 'function' &&
        typeof globalThis.Blob === 'function' &&
        typeof globalThis.URL?.createObjectURL === 'function';

      if (canWorklet) {
        fmHookPending = true;
        const blob = new Blob([WORKLET_PROCESSOR_CODE], { type: 'application/javascript' });
        const workletUrl = URL.createObjectURL(blob);
        fmWorkletUrl = workletUrl;
        ctx.audioWorklet
          .addModule(workletUrl)
          .then(() => {
            if (disposed || fmHookNode) return;
            const node = new globalThis.AudioWorkletNode(ctx, 'alicehub-fm-processor', {
              numberOfInputs: 0,
              numberOfOutputs: 1,
              outputChannelCount: [2],
            });
            const flushFmRetries = () => {
              fmRetryTimer = null;
              if (disposed || fmHookNode !== node) {
                fmPendingRetries.length = 0;
                return;
              }
              while (fmPendingRetries.length > 0) {
                const req = fmPendingRetries[0];
                const res = pumpFmBufferDetailed(req.frames);
                if (res.status === 'ok' && res.samples) {
                  fmPendingRetries.shift();
                  node.port.postMessage(res.samples, [res.samples.left.buffer, res.samples.right.buffer]);
                } else if (res.status === 'asyncify' && req.attempts < 25) {
                  req.attempts += 1;
                  if (fmRetryTimer === null) {
                    fmRetryTimer = trackTimeout(flushFmRetries, 4);
                  }
                  return;
                } else {
                  fmPendingRetries.shift();
                  node.port.postMessage({ silence: req.frames });
                }
              }
            };
            const postFmChunk = (nFrames) => {
              const res = pumpFmBufferDetailed(nFrames);
              if (res.status === 'ok' && res.samples) {
                node.port.postMessage(res.samples, [res.samples.left.buffer, res.samples.right.buffer]);
              } else if (res.status === 'asyncify') {
                // Defer briefly instead of splicing a 42.7 ms silence gap into playing FM music
                fmPendingRetries.push({ frames: nFrames, attempts: 0 });
                if (fmRetryTimer === null) {
                  fmRetryTimer = trackTimeout(flushFmRetries, 4);
                }
              } else {
                node.port.postMessage({ silence: nFrames });
              }
            };
            node.port.onmessage = (ev) => {
              const msg = ev.data;
              if (!msg) return;
              if (msg.recycle) {
                recycleFmPair(msg.left, msg.right);
                return;
              }
              const frames = msg.need || FM_BUFFER_FRAMES;
              postFmChunk(frames);
            };
            node.connect(bgmBusGain || masterGain || ctx.destination);
            fmHookNode = node;
            // Prime two buffers immediately
            for (let i = 0; i < 2; i++) {
              postFmChunk(FM_BUFFER_FRAMES);
            }
          })
          .catch(() => {
            if (!disposed && !fmHookNode) {
              attachScriptProcessorFmHook(ctx);
            }
          })
          .finally(() => {
            fmHookPending = false;
            if (workletUrl) {
              try {
                URL.revokeObjectURL(workletUrl);
              } catch {
                // ignore
              }
              if (fmWorkletUrl === workletUrl) {
                fmWorkletUrl = null;
              }
            }
          });
      } else {
        attachScriptProcessorFmHook(ctx);
      }

      return ctx.sampleRate || 44100;
    },
  };

  /* ------------------------------------------------------------------------
     CD / BGM (*BA.ALD or /game/trackXX.*) Player
     ------------------------------------------------------------------------ */
  let cdBgmLoader = null; // { type, baseNo }
  let cdCurrentTrack = 0;
  let cdPlaying = false;
  let cdStartTime = 0;
  let cdSource = null;
  let cdGain = null;
  let cdVolume = 1.0; // 0..1
  let cdValance = 100; // 0..100
  let cdStopTimer = null;
  let cdPlayGen = 0;
  let cdPendingFade = null; // { timeMs, targetVol } if fade() arrives before decode completes

  function effectiveCdGain() {
    return clamp(cdVolume, 0, 1) * clamp(cdValance, 0, 300) / 100;
  }

  function stopCdImmediate() {
    cdPlayGen += 1;
    cdPendingFade = null;
    if (cdStopTimer !== null) {
      clearTrackedTimer(cdStopTimer);
      cdStopTimer = null;
    }
    cdPlaying = false;
    cdCurrentTrack = 0;
    if (cdSource) {
      const s = cdSource;
      cdSource = null;
      s.onended = null;
      try {
        s.stop();
      } catch {
        // ignore
      }
      try {
        s.disconnect();
      } catch {
        // ignore
      }
    }
    if (cdGain) {
      try {
        cdGain.disconnect();
      } catch {
        // ignore
      }
      cdGain = null;
    }
  }

  const AUDIO_TRACK_RE = /\.(ogg|mp3|wav|flac|m4a|opus)$/i;

  function collectGameFsFiles(FS, rootDir = '/game', maxDepth = 2) {
    const found = [];
    const walk = (dir, depth) => {
      let names;
      try {
        names = FS.readdir(dir);
      } catch {
        return;
      }
      for (const name of names) {
        if (!name || name === '.' || name === '..') continue;
        const full = `${dir}/${name}`;
        let isDir = false;
        try {
          if (typeof FS.stat === 'function' && typeof FS.isDir === 'function') {
            isDir = FS.isDir(FS.stat(full).mode);
          } else if (typeof FS.lookupPath === 'function') {
            const node = FS.lookupPath(full)?.node;
            isDir = Boolean(node && node.contents && typeof node.contents === 'object' && !node._lazyFile);
          }
        } catch {
          isDir = false;
        }
        if (isDir) {
          if (depth < maxDepth) walk(full, depth + 1);
        } else {
          found.push({ name, fullPath: full });
        }
      }
    };
    walk(rootDir, 0);
    return found;
  }

  async function readGameFsFileBytes(FS, fullPath) {
    if (typeof FS.lookupPath === 'function') {
      const node = FS.lookupPath(fullPath)?.node;
      const lazyBlob = node?._lazyFile;
      if (lazyBlob && typeof lazyBlob.arrayBuffer === 'function') {
        const ab = await lazyBlob.arrayBuffer();
        return new Uint8Array(ab);
      }
    }
    return FS.readFile(fullPath);
  }

  async function findTrackFileInGameFs(track) {
    const mod = getModule();
    const FS = mod?.FS;
    if (!FS) return null;
    const allFiles = collectGameFsFiles(FS, '/game', 2);
    if (allFiles.length === 0) return null;

    // 1. Consult playlist.txt if present (1-based track index -> line entry)
    const playlistEntry = allFiles.find((f) => f.name.toLowerCase() === 'playlist.txt');
    if (playlistEntry) {
      try {
        const raw = await readGameFsFileBytes(FS, playlistEntry.fullPath);
        const lines = new TextDecoder('utf-8', { fatal: false })
          .decode(raw)
          .split(/\r?\n/)
          .map((l) => l.trim());
        const target = lines[track - 1] || '';
        if (target && !target.startsWith('#')) {
          const cleanTarget = target.replace(/\\/g, '/').replace(/^\/+/, '');
          const baseDir = playlistEntry.fullPath.slice(0, playlistEntry.fullPath.lastIndexOf('/')) || '/game';
          const directPath = `${baseDir}/${cleanTarget}`;
          const rootPath = `/game/${cleanTarget}`;
          const lowerTarget = cleanTarget.toLowerCase();
          const matched =
            allFiles.find((f) => f.fullPath.toLowerCase() === directPath.toLowerCase()) ||
            allFiles.find((f) => f.fullPath.toLowerCase() === rootPath.toLowerCase()) ||
            allFiles.find((f) => f.name.toLowerCase() === lowerTarget.split('/').pop());
          if (matched) {
            return await readGameFsFileBytes(FS, matched.fullPath);
          }
        }
      } catch {
        // Fall through to filename matching
      }
    }

    // 2. Pattern match audio tracks across /game and bounded-depth subdirectories (e.g. bgm/kichiku_01.mp3)
    const pad2 = String(track).padStart(2, '0');
    const rawNum = String(track);
    const patterns = [
      new RegExp(`^(?:track|bgm|cd|audio)?[_-]?0*${rawNum}\\.(?:ogg|mp3|wav|flac|m4a|opus)$`, 'i'),
      new RegExp(`(?:track|bgm|cd)[_-]?${pad2}\\.(?:ogg|mp3|wav|flac|m4a|opus)$`, 'i'),
      new RegExp(`[_-]0*${rawNum}\\.(?:ogg|mp3|wav|flac|m4a|opus)$`, 'i'),
    ];
    for (const pat of patterns) {
      for (const item of allFiles) {
        if (!AUDIO_TRACK_RE.test(item.name)) continue;
        if (pat.test(item.name)) {
          try {
            return await readGameFsFileBytes(FS, item.fullPath);
          } catch {
            // continue searching
          }
        }
      }
    }
    return null;
  }

  function startCdPlaybackFromBytes(gen, bytes, loop, loopStartSec = 0, loopEndSec = 0, fadeMs = 0, targetVol = null) {
    if (!bytes) {
      if (gen === cdPlayGen) {
        cdPlaying = false;
        cdCurrentTrack = 0;
      }
      return;
    }
    if (targetVol !== null && targetVol !== undefined && Number.isFinite(targetVol)) {
      cdVolume = targetVol > 1 ? clamp(targetVol / 100, 0, 1) : clamp(targetVol, 0, 1);
    }
    if (fadeMs > 0) {
      cdPendingFade = { timeMs: fadeMs, targetVol: cdVolume };
    }
    decodeAudioBytes(bytes).then((buffer) => {
      if (disposed || gen !== cdPlayGen || !buffer) {
        if (gen === cdPlayGen) {
          cdPlaying = false;
          cdCurrentTrack = 0;
        }
        return;
      }
      const activeCtx = ensureAudioContext();
      if (!activeCtx) return;
      const src = activeCtx.createBufferSource();
      src.buffer = buffer;
      src.loop = Boolean(loop);
      if (src.loop && loopEndSec > loopStartSec && loopStartSec >= 0) {
        const dur = buffer.duration || 0;
        if (dur <= 0 || loopStartSec < dur) {
          src.loopStart = loopStartSec;
          src.loopEnd = dur > 0 ? Math.min(loopEndSec, dur) : loopEndSec;
        }
      }
      const gain = activeCtx.createGain();
      const pendingFade = cdPendingFade;
      cdPendingFade = null;
      const finalGain = effectiveCdGain();
      if (pendingFade && pendingFade.timeMs > 0) {
        const now = activeCtx.currentTime;
        try {
          gain.gain.setValueAtTime(0, now);
          gain.gain.linearRampToValueAtTime(finalGain, now + pendingFade.timeMs / 1000);
        } catch {
          gain.gain.value = finalGain;
        }
      } else {
        gain.gain.value = finalGain;
      }
      src.connect(gain);
      gain.connect(bgmBusGain || masterGain || activeCtx.destination);
      cdSource = src;
      cdGain = gain;
      cdStartTime = activeCtx.currentTime;
      src.onended = () => {
        if (cdSource !== src) return;
        cdPlaying = false;
        cdCurrentTrack = 0;
        cdSource = null;
        try {
          gain.disconnect();
        } catch {
          // ignore
        }
        cdGain = null;
      };
      src.start(0);
    });
  }

  function hasFsAudioTrack() {
    const mod = getModule();
    const FS = mod?.FS;
    if (!FS) return false;
    try {
      const files = collectGameFsFiles(FS, '/game', 2);
      return files.some((f) => AUDIO_TRACK_RE.test(f.name) || f.name.toLowerCase() === 'playlist.txt');
    } catch {
      return false;
    }
  }

  const cdPlayerApi = {
    setBGMLoader(type, baseNo) {
      cdBgmLoader = { type: type | 0, baseNo: baseNo | 0 };
    },

    playData(track, ptr, len, loop, loopStartSec = 0, loopEndSec = 0, fadeMs = 0, targetVol = null) {
      stopCdImmediate();
      const trk = track | 0;
      const mod = getModule();
      if (trk <= 0 || !mod?.HEAPU8 || !ptr || len <= 0) return;
      const gen = ++cdPlayGen;
      const ctx = ensureAudioContext();
      cdCurrentTrack = trk;
      cdPlaying = true;
      cdStartTime = ctx ? ctx.currentTime : Date.now() / 1000;
      const bytes = mod.HEAPU8.slice(ptr >>> 0, (ptr >>> 0) + (len >>> 0));
      startCdPlaybackFromBytes(gen, bytes, loop, loopStartSec, loopEndSec, fadeMs, targetVol);
    },

    play(track, loop, loopStartSec = 0, loopEndSec = 0, fadeMs = 0, targetVol = null) {
      stopCdImmediate();
      const trk = track | 0;
      if (trk <= 0) return;
      const gen = ++cdPlayGen;
      const ctx = ensureAudioContext();
      cdCurrentTrack = trk;
      cdPlaying = true;
      cdStartTime = ctx ? ctx.currentTime : Date.now() / 1000;

      (async () => {
        let bytes = null;
        if (cdBgmLoader) {
          bytes = await readAldData(cdBgmLoader.type, trk + cdBgmLoader.baseNo - 1);
        }
        if (!bytes) {
          bytes = await readAldData(DRIFILE_BGM, trk - 1);
        }
        if (!bytes) {
          bytes = await findTrackFileInGameFs(trk);
        }
        if (disposed || gen !== cdPlayGen) return;
        startCdPlaybackFromBytes(gen, bytes, loop, loopStartSec, loopEndSec, fadeMs, targetVol);
      })();
    },

    stop(fadeMs = 0) {
      if (!cdPlaying) return;
      if (fadeMs > 0 && cdGain && audioCtx) {
        this.fade(fadeMs, 0);
        if (cdStopTimer !== null) clearTrackedTimer(cdStopTimer);
        cdStopTimer = trackTimeout(() => {
          cdStopTimer = null;
          stopCdImmediate();
        }, fadeMs);
      } else {
        stopCdImmediate();
      }
    },

    fade(timeMs, vol) {
      const targetVol = vol > 1 ? clamp(vol / 100, 0, 1) : clamp(vol, 0, 1);
      cdVolume = targetVol;
      if (!cdGain || !audioCtx) {
        if (cdPlaying && timeMs > 0) {
          cdPendingFade = { timeMs, targetVol };
        }
        return;
      }
      const targetGain = effectiveCdGain();
      const now = audioCtx.currentTime;
      try {
        cdGain.gain.cancelScheduledValues(now);
        cdGain.gain.setValueAtTime(cdGain.gain.value, now);
        if (timeMs > 0) {
          cdGain.gain.linearRampToValueAtTime(targetGain, now + timeMs / 1000);
        } else {
          cdGain.gain.setValueAtTime(targetGain, now);
        }
      } catch {
        cdGain.gain.value = targetGain;
      }
    },

    getPosition() {
      if (!cdPlaying || cdCurrentTrack <= 0) return 0;
      const nowSec = audioCtx ? audioCtx.currentTime : Date.now() / 1000;
      const elapsedSec = Math.max(0, nowSec - cdStartTime);
      const frames = Math.floor(elapsedSec * CD_FPS);
      return ((frames << 8) | (cdCurrentTrack & 0xff)) | 0;
    },

    setValance(vol) {
      cdValance = clamp(vol | 0, 0, 300);
      if (cdGain) {
        setGainSmooth(cdGain.gain, effectiveCdGain(), audioCtx);
      }
    },

    hasAudioTrack() {
      return cdBgmLoader !== null || hasFsAudioTrack() ? 1 : 0;
    },
  };

  /* ------------------------------------------------------------------------
     MIDI Player (clean timing & fade state machine so games never deadlock)
     ------------------------------------------------------------------------ */
  let midiPlaying = false;
  let midiPaused = false;
  let midiStartMs = 0;
  let midiPausedElapsedMs = 0;
  let midiFadeEndMs = 0;
  let midiFadeStop = false;
  let midiValance = 100;

  const midiPlayerApi = {
    play(_loop, _dataPtr, _dataLen) {
      midiPlaying = true;
      midiPaused = false;
      midiStartMs = Date.now();
      midiPausedElapsedMs = 0;
      midiFadeEndMs = 0;
      midiFadeStop = false;
    },

    stop() {
      midiPlaying = false;
      midiPaused = false;
      midiFadeEndMs = 0;
      midiFadeStop = false;
    },

    pause() {
      if (!midiPlaying || midiPaused) return;
      midiPausedElapsedMs = Date.now() - midiStartMs;
      midiPaused = true;
    },

    resume() {
      if (!midiPlaying || !midiPaused) return;
      midiStartMs = Date.now() - midiPausedElapsedMs;
      midiPaused = false;
    },

    fadeStart(timeMs, _volume, stop) {
      const dur = Math.max(0, timeMs | 0);
      if (dur === 0) {
        midiFadeEndMs = 0;
        if (stop) this.stop();
        return;
      }
      midiFadeEndMs = Date.now() + dur;
      midiFadeStop = Boolean(stop);
    },

    isFading() {
      if (!midiFadeEndMs) return false;
      if (Date.now() < midiFadeEndMs) return true;
      midiFadeEndMs = 0;
      if (midiFadeStop) {
        midiFadeStop = false;
        this.stop();
      }
      return false;
    },

    getPosition() {
      // Advance fade completion if due
      this.isFading();
      if (!midiPlaying) return -1;
      if (midiPaused) return Math.max(0, midiPausedElapsedMs | 0);
      return Math.max(0, (Date.now() - midiStartMs) | 0);
    },

    setValance(vol) {
      midiValance = clamp(vol | 0, 0, 100);
    },

    getValance() {
      return midiValance;
    },
  };

  /* ------------------------------------------------------------------------
     Shell & Texthook API
     ------------------------------------------------------------------------ */
  let wheelDisabledUntil = 0;
  let minchoLoadPromise = null;

  const shellApi = {
    setWindowTitle(title, gameId) {
      const text = String(title || '').trim();
      onTitleChange?.(text, gameId);
    },

    syncfs() {
      scheduleSyncFs();
    },

    windowSizeChanged() {
      onWindowSizeChanged?.();
    },

    setSkipButtonState(enabled, activated) {
      onSkipStateChange?.(Boolean(enabled), Boolean(activated));
    },

    showMouseMoveEffect(x, y) {
      onMouseMoveEffect?.(x, y);
    },

    inputString(title, oldVal = '', maxLen = 0) {
      if (!promptFn) return oldVal || null;
      const result = promptFn(String(title || t('prompt.inputString')), String(oldVal || ''));
      if (result === null || result === undefined) return null;
      const str = String(result);
      return maxLen > 0 && str.length > maxLen ? str.slice(0, maxLen) : str;
    },

    inputNumber(title, a, b, def = 0) {
      const min = Math.min(a | 0, b | 0);
      const max = Math.max(a | 0, b | 0);
      const fallback = clamp(def | 0, min, max);
      if (!promptFn) return fallback;
      const label = title ? `${title} (${min} - ${max})` : t('prompt.inputNumber', { min, max });
      const result = promptFn(label, String(fallback));
      if (result === null || result === undefined || String(result).trim() === '') {
        return -1; // cancelled (input_modal.c treats < 0 as cancel)
      }
      const parsed = Number.parseInt(String(result).trim(), 10);
      if (Number.isNaN(parsed)) return -1;
      return clamp(parsed, min, max);
    },

    onExit(code) {
      const res = onExit?.(code);
      // System 3 expects -1 (halt) or -2 (restart)
      return res === -2 ? -2 : -1;
    },
  };

  const texthookApi = {
    message(s) {
      onTextMessage?.({ type: 'message', text: String(s ?? '') });
    },
    newline() {
      onTextMessage?.({ type: 'newline' });
    },
    nextpage() {
      onTextMessage?.({ type: 'nextpage' });
    },
    keywait() {
      onTextMessage?.({ type: 'keywait' });
    },
    disableWheelEvent(ms) {
      wheelDisabledUntil = Date.now() + Math.max(0, ms | 0);
    },
    isWheelDisabled() {
      return Date.now() < wheelDisabledUntil;
    },
  };

  async function loadMinchoFont() {
    const mod = getModule();
    const FS = mod?.FS;
    if (!FS) return false;

    try {
      const stat = FS.analyzePath?.('/fonts/mincho.ttf');
      if (stat?.exists) return true;
    } catch {
      // continue to fetch
    }

    if (minchoLoadPromise) return minchoLoadPromise;
    minchoLoadPromise = (async () => {
      try {
        const res = await fetchAssetWithCache(minchoFontUrl, {
          fetchFn,
          cacheStorage,
        });
        const bytes = res?.bytes;
        if (!bytes || bytes.byteLength === 0) return false;
        ensureFsDir(FS, '/fonts');
        FS.writeFile('/fonts/mincho.ttf', bytes);
        return true;
      } catch {
        return false;
      } finally {
        minchoLoadPromise = null;
      }
    })();
    return minchoLoadPromise;
  }

  function unlockAudio() {
    ensureAudioContext();
  }

  function suspendAudio() {
    if (disposed || !audioCtx) return;
    if (audioCtx.state === 'running' && typeof audioCtx.suspend === 'function') {
      audioCtx.suspend().catch(() => {});
    }
  }

  function resumeAudio() {
    if (disposed || !enableWebAudio) return;
    if (bgMuted) return;
    if (mixerMode === 'bridge' && (userMixer.muteMask & 1) !== 0) return;
    if (
      audioCtx &&
      audioCtx.state !== 'running' &&
      audioCtx.state !== 'closed' &&
      typeof audioCtx.resume === 'function'
    ) {
      audioCtx.resume().catch(() => {});
    }
  }

  function setMuted(muted) {
    bgMuted = Boolean(muted);
    applyBusGains();
  }

  function setUserMixer({ master = 100, bgm = 100, se = 100, voice = 100, muteMask = 0 } = {}) {
    userMixer = {
      master: clamp(Math.round(Number(master) || 0), 0, 150),
      bgm: clamp(Math.round(Number(bgm) || 0), 0, 200),
      se: clamp(Math.round(Number(se) || 0), 0, 200),
      voice: clamp(Math.round(Number(voice) || 0), 0, 200),
      muteMask: (Number(muteMask) | 0) & 0x0f,
    };
    applyBusGains();
    if (!bgMuted && (userMixer.muteMask & 1) === 0) {
      resumeAudio();
    }
    return { ...userMixer };
  }

  function getUserMixer() {
    return {
      supported: true,
      hasVoice: false,
      ...userMixer,
    };
  }

  function createDisposedStub() {
    const noop = () => {};
    const noopZero = () => 0;
    const noopFalse = () => false;
    const noopPromise = () => Promise.resolve(false);
    return {
      shell: {
        setWindowTitle: noop,
        syncfs: noop,
        windowSizeChanged: noop,
        setSkipButtonState: noop,
        showMouseMoveEffect: noop,
        inputString: () => null,
        inputNumber: () => -1,
        onExit: () => -1,
      },
      texthook: {
        message: noop,
        newline: noop,
        nextpage: noop,
        keywait: noop,
        disableWheelEvent: noop,
        isWheelDisabled: noopFalse,
      },
      audio: {
        pcm_reset: noop,
        pcm_load: noopPromise,
        pcm_load_bgm: noopPromise,
        pcm_load_data: noopPromise,
        pcm_load_mixlr: noopPromise,
        pcm_load_mixlr_data: noopPromise,
        pcm_unload: noop,
        pcm_start: noopFalse,
        pcm_stop: noop,
        pcm_fadeout: noop,
        pcm_getpos: noopZero,
        pcm_setvol: noop,
        pcm_getwavelen: noopZero,
        pcm_isplaying: noopFalse,
        pcm_waitend: () => Promise.resolve(),
        setValance: noop,
        enable_audio_hook: () => 44100,
      },
      cdPlayer: {
        setBGMLoader: noop,
        play: noop,
        playData: noop,
        stop: noop,
        fade: noop,
        getPosition: noopZero,
        setValance: noop,
        hasAudioTrack: noopZero,
      },
      midiPlayer: {
        play: noop,
        stop: noop,
        pause: noop,
        resume: noop,
        fadeStart: noop,
        isFading: noopFalse,
        getPosition: () => -1,
        setValance: noop,
        getValance: noopZero,
      },
      load_mincho_font: noopPromise,
    };
  }

  function dispose({ keepStub = false } = {}) {
    if (disposed) return;
    disposed = true;
    syncPendingMicrotask = false;
    syncQueuedAgain = false;
    fmHookPending = false;

    audioApi.pcm_reset();
    stopCdImmediate();
    midiPlayerApi.stop();
    decodedAudioCache.clear();
    decodedAudioCacheBytes = 0;
    fmPendingRetries.length = 0;
    fmBufPool.length = 0;
    if (fmRetryTimer !== null) {
      clearTrackedTimer(fmRetryTimer);
      fmRetryTimer = null;
    }

    for (const id of Array.from(ownedTimers)) {
      clearTrackedTimer(id);
    }
    if (globalThis.xsystem35 === bridge && Array.isArray(globalThis.__alicehubTimers)) {
      for (const id of globalThis.__alicehubTimers) {
        clearInterval(id);
        clearTimeout(id);
      }
      globalThis.__alicehubTimers.length = 0;
    }

    if (fmHookNode) {
      try {
        if (fmHookNode.port) fmHookNode.port.onmessage = null;
        fmHookNode.disconnect();
      } catch {
        // ignore
      }
      fmHookNode = null;
    }
    if (fmWorkletUrl) {
      try {
        URL.revokeObjectURL(fmWorkletUrl);
      } catch {
        // ignore
      }
      fmWorkletUrl = null;
    }
    const mod = getModule();
    if (fmWasmBufPtr && mod && typeof mod._free === 'function') {
      try {
        mod._free(fmWasmBufPtr);
      } catch {
        // ignore
      }
      fmWasmBufPtr = 0;
      fmWasmBufFrames = FM_BUFFER_FRAMES;
    }

    const ctxToClose = audioCtx || prewarmedAudioContext;
    if (ctxToClose) {
      audioCtx = null;
      masterGain = null;
      bgmBusGain = null;
      seBusGain = null;
      if (ctxToClose.state !== 'closed' && typeof ctxToClose.close === 'function') {
        ctxToClose.close().catch(() => {});
      }
    }

    if (globalThis.xsystem35 === bridge) {
      if (keepStub) {
        // Keep a silent no-op shell while window.location.reload() completes so
        // late Asyncify ticks never raise `ReferenceError: xsystem35 is not defined`.
        globalThis.xsystem35 = createDisposedStub();
      } else {
        delete globalThis.xsystem35;
      }
    }
  }

  const bridge = {
    shell: shellApi,
    texthook: texthookApi,
    audio: audioApi,
    cdPlayer: cdPlayerApi,
    midiPlayer: midiPlayerApi,
    load_mincho_font: loadMinchoFont,
    flushSyncFs,
    hasPendingSync,
    unlockAudio,
    suspendAudio,
    resumeAudio,
    setMuted,
    setUserMixer,
    getUserMixer,
    dispose,
  };

  globalThis.xsystem35 = bridge;
  return bridge;
}
