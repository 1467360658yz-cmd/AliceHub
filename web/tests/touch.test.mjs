import assert from 'node:assert/strict';
import fs from 'node:fs';
import { describe, it } from 'node:test';
import {
  attachDpadController,
  computeDpadDirections,
  createRotatedCanvasInputBridge,
  detectMobileCapabilities,
  remapRotatedPoint,
  resolveOrientationLayout,
  transformDpadDelta,
} from '../js/touch.js';

function createMockElement(rect) {
  const listeners = new Map();
  const classes = new Set();
  const captured = new Set();
  return {
    classList: {
      toggle(cls, force) {
        if (force) classes.add(cls);
        else classes.delete(cls);
      },
      contains(cls) {
        return classes.has(cls);
      },
    },
    getBoundingClientRect: () => rect,
    setPointerCapture: (id) => captured.add(id),
    hasPointerCapture: (id) => captured.has(id),
    releasePointerCapture: (id) => captured.delete(id),
    addEventListener(type, fn) {
      if (!listeners.has(type)) listeners.set(type, []);
      listeners.get(type).push(fn);
    },
    emit(type, ev) {
      for (const fn of listeners.get(type) || []) {
        fn({ preventDefault() {}, ...ev });
      }
    },
  };
}

describe('touch.js — 8-way virtual D-pad math', () => {
  it('stays neutral inside deadzone and maps all 8 cardinal + diagonal directions', () => {
    assert.deepEqual(computeDpadDirections(0, 0, 60), {
      up: false,
      down: false,
      left: false,
      right: false,
    });
    assert.deepEqual(computeDpadDirections(5, -5, 60), {
      up: false,
      down: false,
      left: false,
      right: false,
    });

    // Cardinals
    assert.deepEqual(computeDpadDirections(0, -45, 60), { up: true, down: false, left: false, right: false });
    assert.deepEqual(computeDpadDirections(0, 45, 60), { up: false, down: true, left: false, right: false });
    assert.deepEqual(computeDpadDirections(-45, 0, 60), { up: false, down: false, left: true, right: false });
    assert.deepEqual(computeDpadDirections(45, 0, 60), { up: false, down: false, left: false, right: true });

    // Diagonals
    assert.deepEqual(computeDpadDirections(40, -40, 60), { up: true, down: false, left: false, right: true });
    assert.deepEqual(computeDpadDirections(-40, -40, 60), { up: true, down: false, left: true, right: false });
    assert.deepEqual(computeDpadDirections(40, 40, 60), { up: false, down: true, left: false, right: true });
    assert.deepEqual(computeDpadDirections(-40, 40, 60), { up: false, down: true, left: true, right: false });
  });
});

describe('touch.js — pointer-captured thumb-sliding D-pad controller', () => {
  it('transitions smoothly from Up to Up+Right to Right and releases all keys cleanly', () => {
    const dpadEl = createMockElement({ left: 0, top: 0, width: 120, height: 120 });
    const buttons = {
      up: createMockElement({}),
      down: createMockElement({}),
      left: createMockElement({}),
      right: createMockElement({}),
    };
    const events = [];
    const ctrl = attachDpadController({
      dpadEl,
      buttons,
      onDirectionChange: (dir, _spec, down) => events.push(`${dir}:${down ? 'down' : 'up'}`),
    });

    // Press Up button directly
    dpadEl.emit('pointerdown', { pointerId: 7, target: buttons.up, clientX: 60, clientY: 15 });
    assert.equal(buttons.up.classList.contains('is-pressed'), true);

    // Slide thumb diagonally to Up+Right
    dpadEl.emit('pointermove', { pointerId: 7, clientX: 100, clientY: 20 });
    assert.equal(buttons.up.classList.contains('is-pressed'), true);
    assert.equal(buttons.right.classList.contains('is-pressed'), true);

    // Slide thumb to pure Right
    dpadEl.emit('pointermove', { pointerId: 7, clientX: 110, clientY: 60 });
    assert.equal(buttons.up.classList.contains('is-pressed'), false);
    assert.equal(buttons.right.classList.contains('is-pressed'), true);

    // Secondary unrelated pointer events & bubbled lostpointercapture must not release active thumb
    dpadEl.emit('pointerdown', { pointerId: 99, target: buttons.down, clientX: 60, clientY: 105 });
    dpadEl.emit('pointerup', { pointerId: 99, clientX: 60, clientY: 105 });
    dpadEl.emit('lostpointercapture', { pointerId: 99 });
    assert.equal(buttons.right.classList.contains('is-pressed'), true);

    // Active pointer lostpointercapture does release held direction cleanly
    dpadEl.emit('pointermove', { pointerId: 7, clientX: 110, clientY: 60 });
    assert.equal(buttons.right.classList.contains('is-pressed'), true);
    dpadEl.emit('lostpointercapture', { pointerId: 7 });
    assert.equal(buttons.right.classList.contains('is-pressed'), false);
    assert.deepEqual(events, ['up:down', 'right:down', 'up:up', 'right:up']);

    // releaseAll() cleans up held state on blur/visibility change
    dpadEl.emit('pointerdown', { pointerId: 8, target: buttons.down, clientX: 60, clientY: 105 });
    assert.equal(buttons.down.classList.contains('is-pressed'), true);
    ctrl.releaseAll();
    assert.equal(buttons.down.classList.contains('is-pressed'), false);
  });

  it('caches dpadEl.getBoundingClientRect() on pointerdown instead of reflowing on every pointermove', () => {
    let rectCalls = 0;
    const baseEl = createMockElement({ left: 0, top: 0, width: 120, height: 120 });
    baseEl.getBoundingClientRect = () => {
      rectCalls += 1;
      return { left: 0, top: 0, width: 120, height: 120 };
    };
    const buttons = {
      up: createMockElement({}),
      down: createMockElement({}),
      left: createMockElement({}),
      right: createMockElement({}),
    };
    const ctrl = attachDpadController({ dpadEl: baseEl, buttons });

    baseEl.emit('pointerdown', { pointerId: 1, target: buttons.up, clientX: 60, clientY: 15 });
    assert.equal(rectCalls, 1);

    // 5 consecutive pointermove events must reuse cached rect with 0 additional getBoundingClientRect() calls
    for (let i = 0; i < 5; i++) {
      baseEl.emit('pointermove', { pointerId: 1, clientX: 90 + i, clientY: 60 });
    }
    assert.equal(rectCalls, 1);

    // Invalidation forces fresh rect read on next move
    ctrl.invalidateRect();
    baseEl.emit('pointermove', { pointerId: 1, clientX: 60, clientY: 110 });
    assert.equal(rectCalls, 2);

    ctrl.releaseAll();
  });
});

describe('touch.js — mobile viewport & capability detection', () => {
  it('classifies portrait phone, landscape phone, and desktop accurately', () => {
    const iphonePortrait = detectMobileCapabilities(
      { innerWidth: 390, innerHeight: 844, matchMedia: () => ({ matches: true }) },
      { maxTouchPoints: 5 },
      { documentElement: {} },
    );
    assert.equal(iphonePortrait.isTouch, true);
    assert.equal(iphonePortrait.isPortraitMobile, true);
    assert.equal(iphonePortrait.isCompactLandscape, false);
    assert.equal(iphonePortrait.supportsDirectoryPicker, false);
    assert.equal(iphonePortrait.supportsFullscreen, false);

    const iphoneLandscape = detectMobileCapabilities(
      { innerWidth: 932, innerHeight: 430, matchMedia: () => ({ matches: true }) },
      { maxTouchPoints: 5 },
      { fullscreenEnabled: true, documentElement: { requestFullscreen() {} } },
    );
    assert.equal(iphoneLandscape.isTouch, true);
    assert.equal(iphoneLandscape.isPortraitMobile, false);
    assert.equal(iphoneLandscape.isCompactLandscape, true);
    assert.equal(iphoneLandscape.supportsFullscreen, true);

    const desktop = detectMobileCapabilities(
      { innerWidth: 1440, innerHeight: 900, showDirectoryPicker() {}, matchMedia: () => ({ matches: false }) },
      { maxTouchPoints: 0 },
      { fullscreenEnabled: true, documentElement: { requestFullscreen() {} } },
    );
    assert.equal(desktop.isTouch, false);
    assert.equal(desktop.isPortraitMobile, false);
    assert.equal(desktop.isCompactLandscape, false);
    assert.equal(desktop.supportsDirectoryPicker, true);
  });
});

describe('touch.js — mobile auto-landscape & 90° CW rotated input math', () => {
  it('resolves hardware landscape vs CSS virtual rotated landscape accurately', () => {
    // Portrait phone preferring landscape -> enables CSS virtual 90° CW rotation
    assert.deepEqual(
      resolveOrientationLayout({ width: 390, height: 844, preferredOrientation: 'landscape', isTouch: true }),
      { isHardwareLandscape: false, useRotatedLandscape: true, effectiveOrientation: 'landscape' },
    );

    // Hardware landscape automatically disables CSS virtual rotation (no double-rotate!)
    assert.deepEqual(
      resolveOrientationLayout({ width: 844, height: 390, preferredOrientation: 'landscape', isTouch: true }),
      { isHardwareLandscape: true, useRotatedLandscape: false, effectiveOrientation: 'landscape' },
    );

    // Portrait phone toggled back to portrait -> disables CSS virtual rotation
    assert.deepEqual(
      resolveOrientationLayout({ width: 390, height: 844, preferredOrientation: 'portrait', isTouch: true }),
      { isHardwareLandscape: false, useRotatedLandscape: false, effectiveOrientation: 'portrait' },
    );

    // Non-touch desktop portrait window never triggers mobile CSS rotation
    assert.deepEqual(
      resolveOrientationLayout({ width: 600, height: 900, preferredOrientation: 'landscape', isTouch: false }),
      { isHardwareLandscape: false, useRotatedLandscape: false, effectiveOrientation: 'portrait' },
    );
  });

  it('maps D-pad deltas and canvas coordinates cleanly under 90° CW virtual landscape rotation', () => {
    assert.deepEqual(transformDpadDelta(12, -34, false), { dx: 12, dy: -34 });
    // Under 90° CW rotation: screen +Y (downward) -> visual +X (right); screen -X -> visual +Y (down)
    assert.deepEqual(transformDpadDelta(0, 45, true), { dx: 45, dy: -0 });
    assert.deepEqual(transformDpadDelta(-45, 0, true), { dx: 0, dy: 45 });
    assert.deepEqual(transformDpadDelta(45, 0, true), { dx: 0, dy: -45 });
    assert.deepEqual(transformDpadDelta(0, -45, true), { dx: -45, dy: -0 });

    // Rotated canvas bounding rect on a 390x844 portrait screen: left=20, top=100, width=350, height=620, right=370, bottom=720
    const rect = { left: 20, top: 100, right: 370, bottom: 720, width: 350, height: 620 };
    // Visual top-left (u=0, v=0) is screen top-right (370, 100)
    const tl = remapRotatedPoint(370, 100, rect);
    assert.ok(Math.abs(tl.u - 0) < 1e-6 && Math.abs(tl.v - 0) < 1e-6);
    assert.ok(Math.abs((tl.clientX - rect.left) / rect.width - 0) < 1e-6);
    assert.ok(Math.abs((tl.clientY - rect.top) / rect.height - 0) < 1e-6);

    // Visual top-right (u=1, v=0) is screen bottom-right (370, 720)
    const tr = remapRotatedPoint(370, 720, rect);
    assert.ok(Math.abs(tr.u - 1) < 1e-6 && Math.abs(tr.v - 0) < 1e-6);
    assert.ok(Math.abs((tr.clientX - rect.left) / rect.width - 1) < 1e-6);
    assert.ok(Math.abs((tr.clientY - rect.top) / rect.height - 0) < 1e-6);

    // Visual bottom-left (u=0, v=1) is screen top-left (20, 100)
    const bl = remapRotatedPoint(20, 100, rect);
    assert.ok(Math.abs(bl.u - 0) < 1e-6 && Math.abs(bl.v - 1) < 1e-6);
    assert.ok(Math.abs((bl.clientX - rect.left) / rect.width - 0) < 1e-6);
    assert.ok(Math.abs((bl.clientY - rect.top) / rect.height - 1) < 1e-6);

    // Visual center (u=0.5, v=0.5) is screen center (195, 410)
    const c = remapRotatedPoint(195, 410, rect);
    assert.ok(Math.abs(c.u - 0.5) < 1e-6 && Math.abs(c.v - 0.5) < 1e-6);
  });

  it('applies rotated D-pad thumb sliding and capture-phase canvas mouse/touch remapping cleanly', () => {
    // 1. D-pad with isRotatedLandscape = true: sliding thumb in screen +Y activates visual Right!
    const dpadEl = createMockElement({ left: 0, top: 0, width: 120, height: 120 });
    const buttons = {
      up: createMockElement({}),
      down: createMockElement({}),
      left: createMockElement({}),
      right: createMockElement({}),
    };
    const dirEvents = [];
    const ctrl = attachDpadController({
      dpadEl,
      buttons,
      isRotatedLandscape: () => true,
      onDirectionChange: (dir, _spec, down) => dirEvents.push(`${dir}:${down ? 'down' : 'up'}`),
    });
    dpadEl.emit('pointerdown', { pointerId: 3, target: dpadEl, clientX: 60, clientY: 105 });
    assert.equal(buttons.right.classList.contains('is-pressed'), true);
    // Slide toward screen -X -> visual Down
    dpadEl.emit('pointermove', { pointerId: 3, clientX: 15, clientY: 60 });
    assert.equal(buttons.right.classList.contains('is-pressed'), false);
    assert.equal(buttons.down.classList.contains('is-pressed'), true);
    ctrl.releaseAll();

    // 2. Capture-phase rotated canvas input bridge
    const prevMouse = globalThis.MouseEvent;
    globalThis.MouseEvent = class MockMouseEvent extends Event {
      constructor(type, init = {}) {
        const { bubbles, cancelable, composed, ...rest } = init;
        super(type, { bubbles, cancelable, composed });
        Object.assign(this, rest);
      }
    };
    try {
      let rotated = true;
      const rect = { left: 20, top: 100, right: 370, bottom: 720, width: 350, height: 620 };
      const captureListeners = new Map();
      const dispatched = [];
      const canvas = {
        getBoundingClientRect: () => rect,
        addEventListener(type, fn) {
          if (!captureListeners.has(type)) captureListeners.set(type, []);
          captureListeners.get(type).push(fn);
        },
        removeEventListener(type, fn) {
          const arr = captureListeners.get(type) || [];
          captureListeners.set(type, arr.filter((x) => x !== fn));
        },
        dispatchEvent(ev) {
          dispatched.push(ev);
          // Re-enter capture listeners to prove __alicehubRotatedRemapped prevents infinite recursion!
          for (const fn of captureListeners.get(ev.type) || []) fn(ev);
        },
      };

      const bridge = createRotatedCanvasInputBridge({ canvas, isRotated: () => rotated });

      // Mouse event at screen bottom-right (visual top-right: u=1, v=0)
      let stopped = false;
      const mouseEv = {
        type: 'mousedown',
        clientX: 370,
        clientY: 720,
        button: 0,
        buttons: 1,
        stopImmediatePropagation() { stopped = true; },
      };
      for (const fn of captureListeners.get('mousedown') || []) fn(mouseEv);
      assert.equal(stopped, true);
      assert.equal(dispatched.length, 1);
      assert.ok(Math.abs(dispatched[0].clientX - 370) < 1e-6);
      assert.ok(Math.abs(dispatched[0].clientY - 100) < 1e-6);

      // Touch event at screen top-left (visual bottom-left: u=0, v=1)
      let touchStopped = false;
      const touchEv = {
        type: 'touchstart',
        cancelable: true,
        touches: [{ identifier: 1, clientX: 20, clientY: 100 }],
        targetTouches: [{ identifier: 1, clientX: 20, clientY: 100 }],
        changedTouches: [{ identifier: 1, clientX: 20, clientY: 100 }],
        preventDefault() {},
        stopImmediatePropagation() { touchStopped = true; },
      };
      for (const fn of captureListeners.get('touchstart') || []) fn(touchEv);
      assert.equal(touchStopped, true);
      assert.equal(dispatched.length, 2);
      assert.ok(Math.abs(dispatched[1].touches[0].clientX - 20) < 1e-6);
      assert.ok(Math.abs(dispatched[1].touches[0].clientY - 720) < 1e-6);

      // When unrotated, bridge is completely transparent (0 redispatches)
      rotated = false;
      let stoppedUnrotated = false;
      for (const fn of captureListeners.get('mousedown') || []) {
        fn({ type: 'mousedown', clientX: 100, clientY: 200, stopImmediatePropagation() { stoppedUnrotated = true; } });
      }
      assert.equal(stoppedUnrotated, false);
      assert.equal(dispatched.length, 2);

      bridge.dispose();
      assert.equal((captureListeners.get('mousedown') || []).length, 0);
      assert.equal((captureListeners.get('touchstart') || []).length, 0);
    } finally {
      if (prevMouse === undefined) delete globalThis.MouseEvent;
      else globalThis.MouseEvent = prevMouse;
    }
  });

  it('constrains .hud-drawer height and safe-area insets cleanly under .player-view.is-rotated-landscape', () => {
    const css = fs.readFileSync(new URL('../styles.css', import.meta.url), 'utf8');
    const baseIdx = css.indexOf('.hud-drawer {');
    const rotatedMatch = css.match(/\.player-view\.is-rotated-landscape\s+\.hud-drawer\s*\{([^}]*)\}/);
    assert.ok(baseIdx >= 0, 'Base .hud-drawer rule must exist');
    assert.ok(rotatedMatch, 'Missing .player-view.is-rotated-landscape .hud-drawer override');
    assert.ok(
      rotatedMatch.index > baseIdx,
      'Rotated .hud-drawer override must appear after base .hud-drawer rule',
    );
    const body = rotatedMatch[1];
    assert.match(body, /right:\s*max\(10px,\s*env\(safe-area-inset-bottom\)\);/);
    assert.match(body, /left:\s*max\(10px,\s*env\(safe-area-inset-top\)\);/);
    assert.match(
      body,
      /max-height:\s*calc\(var\(--app-width,\s*100vw\)\s*-\s*54px\s*-\s*env\(safe-area-inset-left\)\s*-\s*env\(safe-area-inset-right\)\);/,
    );
  });
});
