import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { test } from 'node:test';
import { runInNewContext } from 'node:vm';
import { ENGINES } from '../js/detect.js';

// Run the production handlers without starting a game or mounting IndexedDB.
const runtime = readFileSync(new URL('../js/runtime.js', import.meta.url), 'utf8');
const app = readFileSync(new URL('../js/app.js', import.meta.url), 'utf8');
function between(source, start, end) {
  const from = source.indexOf(start);
  const to = source.indexOf(end, from);
  assert.ok(from >= 0 && to > from);
  return source.slice(from, to);
}

function controls(engine, wasmModule, extras = {}) {
  const scope = { ENGINES, game: { engine, saveKey: 'game' }, wasmModule, stopped: false, ...extras };
  runInNewContext([
    between(runtime, 'function writeStringToWasm(', 'function readBorrowedWasmString('),
    between(runtime, 'function setUiScale(', 'function getFontAdjustments('),
    between(runtime, 'function setModifierLocks(', 'function readLocalSaveSummary('),
  ].join('\n'), scope);
  return scope;
}

test('font defaults and per-font changes reach the engine as numeric values', () => {
  const values = [];
  const rt = controls('xsystem4', {
    _alicehub_xsystem4_set_letter_spacing: n => values.push(n),
    _alicehub_xsystem4_set_line_spacing: n => values.push(n),
    _alicehub_xsystem4_set_overflow_guard: n => values.push(n),
  });
  const state = { activeRuntime: rt, prefs: { uiScale: {} }, activeFontAdj: {} };
  const scope = { state };
  runInNewContext(between(app, 'function applyUiScalePrefsToRuntime(', 'const HUD_MENU_META'), scope);
  scope.applyUiScalePrefsToRuntime();
  state.activeFontAdj = { letterSpacingPct: 119, lineSpacingPct: 138, overflowGuard: false };
  scope.applyUiScalePrefsToRuntime();
  assert.deepEqual(values, [100, 100, 1, 119, 138, 0]);
});

test('Rance 10 editor selects full paths and retains the selected nested save', () => {
  const paths = [];
  const rt = controls('xsystem4', {}, {
    engine: 'xsystem4',
    FS: {
      readdir: dir => dir === '/save/game' ? ['a.asd', 'sub'] : ['b.asd'],
      stat: path => ({ mode: path.endsWith('/sub') ? 'dir' : 'file' }),
      isDir: mode => mode === 'dir',
    },
    readLocalSaveSummary: path => { paths.push(path); },
  });
  const options = [];
  const els = {
    modSaveFileSelect: { appendChild: opt => options.push(opt.value) },
    modSaveToolsSection: {}, modSaveFields: {}, btnModSaveWrite: {}, btnModSaveExportPc: {},
  };
  const scope = { state: {}, els, document: { createElement: () => ({}) }, formatBytes: String };
  runInNewContext(between(app, 'function renderModifierSaveTools(', 'function stopAiTranslationPoller('), scope);
  scope.renderModifierSaveTools(rt, 'rance10');
  assert.deepEqual(options, ['/save/game/a.asd', '/save/game/sub/b.asd']);
  assert.equal(els.btnModSaveWrite.hidden, false);
  assert.equal(els.btnModSaveExportPc.disabled, false);
  scope.state.modSaveSelectedFile = options[1];
  scope.renderModifierSaveTools(rt, 'rance10');
  assert.deepEqual(paths, options.slice(0, 2));
});

for (const [engine, prefix] of [
  ['xsystem4', '_alicehub_xsystem4_wasm'],
  ['xsystem35', '_xsystem35'],
  ['system3', '_alicehub_s3'],
]) {
  test(engine + ' consumes each capture once and injects the exact dialogue key', async () => {
    const cursors = [], injected = [], translated = [], freed = [];
    const frames = ['5\nL\t 一 \x1eF\t二\n三\x1eL\t四\x1eL\t五\x1eP\t六', '5\nL\told', '6\nL\t七'];
    const rt = controls(engine, {
      [prefix + '_poll_captured_text'](seq) {
        cursors.push(seq);
        return frames.shift() || 0;
      },
      [prefix + '_submit_ai_translation'](src, dst) { injected.push([src, dst]); },
      UTF8ToString: ptr => ptr,
      stringToNewUTF8: text => text,
      _free: ptr => freed.push(ptr),
    });
    const state = {
      activeRuntime: rt, aiSettings: { enabled: true, mode: 'both' }, aiPollTimer: null,
      aiTranslator: { async translate(src) { translated.push(src); return '+' + src; } },
    };
    const els = { aiSubtitleBar: {} };
    const scope = { state, els, setInterval: fn => fn, clearInterval() {} };
    runInNewContext(between(app, 'function stopAiTranslationPoller(', 'function renderAiTab('), scope);
    scope.syncAiTranslationRuntime();
    state.aiPollTimer();
    await Promise.resolve();
    assert.deepEqual(translated, [' 一 ', '二\n三', '四', '五']);
    state.aiPollTimer();
    await Promise.resolve();
    assert.equal(els.aiSubtitleBar.textContent, '+五');
    state.aiPollTimer();
    await Promise.resolve();
    assert.deepEqual(translated, [' 一 ', '二\n三', '四', '五', '六', '七']);
    assert.deepEqual(injected, translated.map(src => [src, '+' + src]));
    assert.deepEqual(cursors.slice(0, 3), [0n, 5n, 5n]);
    assert.equal(cursors.at(-1), 6n);
    assert.equal(freed.length, 3 + 2 * injected.length);
  });
}
