import assert from 'node:assert/strict';
import { describe, it } from 'node:test';
import {
  attachDpadController,
  computeDpadDirections,
  detectMobileCapabilities,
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
