// Run the actual service with controlled native completion order. Node >= 22.13.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { stripTypeScriptTypes } from 'node:module';
import { setImmediate as tick } from 'node:timers/promises';

async function loadModule(path) {
  const file = new URL('../../../ohos/entry/src/main/ets/' + path, import.meta.url);
  const source = readFileSync(file, 'utf8').replace(/^import [^;]+;/gm, '');
  const js = stripTypeScriptTypes(source);
  return import('data:text/javascript;base64,' + Buffer.from(js).toString('base64'));
}

globalThis.hilog = { info() {} };
globalThis.ConfigurationConstant = { ColorMode: { COLOR_MODE_DARK: 1 } };
globalThis.DEFAULT_CUSTOM_PALETTE_COLOR = '#D84374';
let reads = 0;
globalThis.AppStorage = { get() { reads++; return undefined; } };
const theme = await loadModule('model/Theme.ets');
const dark = theme.resolveActivePalette(1, 'auto', 'indigo', '#123456');
assert.equal(dark.isDark, true);
assert.equal(reads, 0);
assert.equal(theme.resolveActivePalette(1), dark);
assert.equal(reads, 3);
assert.notEqual(theme.computeReadableAccent('#ffffff', true), theme.computeReadableAccent('#ffffff', false));

const { IconCacheService } = await loadModule('services/IconCacheService.ets');
const cache = new IconCacheService();
const starts = [];
const pending = [];
let active = 0;
let peak = 0;
cache.decodeThumbnailAsync = async (file) => {
  starts.push(file);
  peak = Math.max(++active, peak);
  return new Promise(resolve => pending.push(pm => { active--; resolve(pm); }));
};
function complete() {
  const pm = { releases: 0, async release() { this.releases++; } };
  pending.shift()(pm);
  return pm;
}

// Fling across the catalogue while the first two reads are still in flight.
// Keep one cached off-screen neighbour and move the visible window backwards.
let current = 0;
const rows = Array.from({length: 173}, (_, i) => {
  current = i;
  return cache.loadAndRetainThumbnail(String(i), 192, () => i === current || i === 2);
});
cache.setVisibleIcons(['172']);
assert.deepEqual(starts, ['0', '1']);
const stale = complete();
await tick();
assert.equal(stale.releases, 1);
assert.deepEqual(starts, ['0', '1', '172']);
current = 80;
cache.setVisibleIcons(['80']);
const duplicate = cache.loadAndRetainThumbnail('80');
complete();
await tick();
assert.equal(starts.at(-1), '80');
complete();
await tick();
const shared = complete();
await tick();
const neighbour = complete();
const results = await Promise.all(rows);
assert.equal(peak, 2);
assert.deepEqual(starts, ['0', '1', '172', '80', '2']);
assert.equal(results.filter(Boolean).length, 2);
assert.equal(results[80], shared);
assert.equal(await duplicate, shared);
assert.equal(results[2], neighbour);
assert.equal(cache.getCached('172'), undefined);
cache.releaseAll();
cache.releasePixelMap(shared);
assert.equal(shared.releases, 0);
cache.releasePixelMap(shared);
cache.releasePixelMap(neighbour);
assert.equal(shared.releases, 1);
assert.equal(neighbour.releases, 1);

// Memory pressure must settle queued callers and preserve the new same-key load.
const old = ['A', 'B', 'C'].map(k => cache.loadAndRetainThumbnail(k));
cache.releaseAll();
assert.deepEqual(await Promise.all(old), [null, null, null]);
const fresh = cache.loadAndRetainThumbnail('A');
assert.equal(active, 2);
const retired = complete();
await tick();
assert.equal(retired.releases, 1);
assert.equal(cache.getCached('A'), undefined);
complete();
const pm = complete();
assert.equal(await fresh, pm);
assert.equal(cache.getCached('A'), pm);
cache.releasePixelMap(pm);
cache.releaseAll();
assert.equal(pm.releases, 1);
assert.equal(peak, 2);
assert.equal(active, 0);

// A whole ArrayBuffer can be used directly. A subview must exclude adjacent bytes.
const full = new Uint8Array([1, 2, 3, 4]);
let bytes = full;
globalThis.AppStorage = { get: () => ({resourceManager: {getRawFileContent: async () => bytes}}) };
let received;
globalThis.image = {
  PixelMapFormat: { RGBA_8888: 0 },
  createImageSource(buffer) {
    received = buffer;
    return {async createPixelMap() { return null; }, async release() {}};
  }
};
const buffers = new IconCacheService();
await buffers.loadThumbnail('full');
assert.equal(received, full.buffer);
bytes = full.subarray(1, 3);
await buffers.loadThumbnail('offset');
assert.deepEqual([...new Uint8Array(received)], [2, 3]);
