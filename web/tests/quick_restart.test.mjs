import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { test } from 'node:test';
import { runInNewContext } from 'node:vm';

test('the HUD places Quick Save, Restart and Mixer together after speed', () => {
  const html = readFileSync(new URL('../index.html', import.meta.url), 'utf8');
  const drawer = html.slice(html.indexOf('id="speed-slider"'), html.indexOf('id="btn-player-panel"'));
  const buttons = [...drawer.matchAll(/<button [^>]*id="([^"]+)"/g)];
  assert.deepEqual(buttons.map(match => match[1]), ['btn-quicksave', 'btn-quick-restart', 'btn-mixer']);
});

test('the HUD can only arm a restart, which expires, cancels and respects pending saves', () => {
  const app = readFileSync(new URL('../js/app.js', import.meta.url), 'utf8');
  const between = (start, end) => app.slice(app.indexOf(start), app.indexOf(end, app.indexOf(start)));
  const noop = () => {};
  let restarts = 0;
  const state = {
    activeRuntime: {
      supportsQuickSave: () => true, supportsRestart: () => true,
      restart() { restarts++; return true; },
    },
  };
  const els = { panelModal: { hidden: true }, btnQuickRestart: new EventTarget(), btnModRestart: new EventTarget() };
  els.btnModRestart.focus = noop;
  const scope = {
    state, els, clearTimeout: noop, setTimeout: fn => fn, syncModalOpenClass: noop,
    updateHudDrawerOpen: noop, selectPanelTab: noop, renderModifierTab: noop,
    flushPersistPrefs: noop, revokeQuickSaveThumbUrls: noop, showToast: noop, t: noop,
  };
  runInNewContext([
    between('function clearModifierConfirmTimers(', 'function schedulePersistPrefs('),
    between('function closePanelModal(', 'function selectPanelTab('),
    between('els.btnQuickRestart?.addEventListener', 'els.btnPlayerPanel?.addEventListener'),
    between('els.btnModRestart?.addEventListener', 'els.btnModClose?.addEventListener'),
  ].join('\n'), scope);

  const shortcut = () => els.btnQuickRestart.dispatchEvent(new Event('click'));
  const confirm = () => els.btnModRestart.dispatchEvent(new Event('click'));
  state.qsBusy = true;
  shortcut();
  assert.equal(els.panelModal.hidden, true);
  state.qsBusy = false;
  shortcut();
  shortcut();
  assert.equal(state.panelActiveTab, 'modifier');
  assert.equal(state.modConfirmRestart, true);
  assert.equal(restarts, 0);
  scope.closePanelModal();
  assert.equal(state.modConfirmRestart, false);
  assert.equal(state.modConfirmRestartTimer, null);

  shortcut();
  state.modConfirmRestartTimer();
  assert.equal(state.modConfirmRestart, false);
  confirm();
  assert.equal(restarts, 0);
  state.qsBusy = true;
  confirm();
  assert.equal(restarts, 0);
  state.qsBusy = false;
  confirm();
  assert.equal(restarts, 1);
  assert.equal(els.panelModal.hidden, true);
});
