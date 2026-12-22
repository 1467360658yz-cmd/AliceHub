/**
 * AliceHub Web Player — Mobile Touch & Responsive Input Helpers
 * Pure, testable controllers for:
 *  - 8-way thumb-sliding virtual D-pad with pointer capture
 *  - Mobile viewport / capability detection
 */

export const DPAD_KEYS = Object.freeze({
  up: Object.freeze({ code: 'ArrowUp', key: 'ArrowUp', keyCode: 38 }),
  down: Object.freeze({ code: 'ArrowDown', key: 'ArrowDown', keyCode: 40 }),
  left: Object.freeze({ code: 'ArrowLeft', key: 'ArrowLeft', keyCode: 37 }),
  right: Object.freeze({ code: 'ArrowRight', key: 'ArrowRight', keyCode: 39 }),
});

/**
 * Compute active cardinal/diagonal D-pad directions from an offset relative to the D-pad center.
 * Uses 8-way 45° sectors (22.5° cardinal half-angle -> diagonals activate cleanly between 22.5° and 67.5°).
 */
export function computeDpadDirections(dx, dy, radius, deadzoneRatio = 0.22) {
  const result = { up: false, down: false, left: false, right: false };
  const safeRadius = Number(radius) > 0 ? Number(radius) : 1;
  const dist = Math.hypot(dx, dy);
  if (dist < safeRadius * deadzoneRatio) {
    return result;
  }

  // Angle in degrees in [-180, 180], where 0 = right, 90 = down, -90 = up
  const deg = (Math.atan2(dy, dx) * 180) / Math.PI;
  if (deg >= -67.5 && deg <= 67.5) result.right = true;
  if (deg >= 112.5 || deg <= -112.5) result.left = true;
  if (deg >= 22.5 && deg <= 157.5) result.down = true;
  if (deg <= -22.5 && deg >= -157.5) result.up = true;
  return result;
}

/**
 * Detect mobile/touch layout capabilities cleanly (works in Node tests when passed mocks).
 */
export function detectMobileCapabilities(win = globalThis.window, nav = globalThis.navigator, doc = globalThis.document) {
  const width = Number(win?.innerWidth) || 0;
  const height = Number(win?.innerHeight) || 0;
  const coarsePointer = Boolean(win?.matchMedia?.('(pointer: coarse)')?.matches);
  const isTouch = Boolean(
    coarsePointer ||
      (win && 'ontouchstart' in win) ||
      (nav && Number(nav.maxTouchPoints) > 0),
  );
  const supportsDirectoryPicker = typeof win?.showDirectoryPicker === 'function';
  const rootEl = doc?.documentElement;
  const supportsFullscreen = Boolean(
    doc?.fullscreenEnabled ||
      doc?.webkitFullscreenEnabled ||
      typeof rootEl?.requestFullscreen === 'function' ||
      typeof rootEl?.webkitRequestFullscreen === 'function',
  );
  const isCompactLandscape = width > height && height > 0 && height <= 540;
  const isPortraitMobile = width > 0 && width <= 768 && height >= width;
  const isNarrowScreen = width > 0 && width <= 860;

  return {
    width,
    height,
    isTouch,
    coarsePointer,
    supportsDirectoryPicker,
    supportsFullscreen,
    isCompactLandscape,
    isPortraitMobile,
    isNarrowScreen,
  };
}

/**
 * Transform a pointer delta (dx, dy) from screen space into local D-pad space when
 * the player container is CSS-rotated 90° clockwise for virtual landscape mode.
 * Screen +Y (downward) -> visual +X (right); screen -X (leftward) -> visual +Y (down).
 */
export function transformDpadDelta(dx, dy, rotated90 = false) {
  if (!rotated90) return { dx, dy };
  return { dx: dy, dy: -dx };
}

/**
 * Remap a screen-space pointer/touch coordinate (clientX, clientY) inside a 90° CW
 * CSS-rotated canvas bounding rect so Emscripten SDL2's standard
 * `(clientX - rect.left) / rect.width` formula lands on the exact visual canvas pixel.
 */
export function remapRotatedPoint(clientX, clientY, rect) {
  if (!rect || !(rect.width > 0) || !(rect.height > 0)) {
    return { clientX, clientY, u: 0, v: 0 };
  }
  const u = (clientY - rect.top) / rect.height;
  const v = (rect.right - clientX) / rect.width;
  return {
    clientX: rect.left + u * rect.width,
    clientY: rect.top + v * rect.height,
    u,
    v,
  };
}

/**
 * Resolve effective mobile orientation layout given viewport dimensions and user preference.
 * Automatically disables CSS virtual rotation the instant real hardware landscape is active.
 */
export function resolveOrientationLayout({
  width = 0,
  height = 0,
  preferredOrientation = null,
  isTouch = false,
} = {}) {
  const w = Number(width) || 0;
  const h = Number(height) || 0;
  const isHardwareLandscape = w > h && w > 0 && h > 0;
  const useRotatedLandscape = Boolean(isTouch && preferredOrientation === 'landscape' && h > w && w > 0);
  const effectiveOrientation = isHardwareLandscape || useRotatedLandscape ? 'landscape' : 'portrait';
  return {
    isHardwareLandscape,
    useRotatedLandscape,
    effectiveOrientation,
  };
}

const REMAPPED_INPUT_FLAG = '__alicehubRotatedRemapped';

/**
 * Capture-phase input bridge for `#canvas` that transparently remaps mouse/touch coordinates
 * whenever CSS 90° clockwise virtual landscape rotation is active. Zero overhead when unrotated.
 */
export function createRotatedCanvasInputBridge({ canvas, isRotated }) {
  if (!canvas || typeof canvas.addEventListener !== 'function') {
    return { dispose() {} };
  }
  const checkRotated = typeof isRotated === 'function' ? isRotated : () => Boolean(isRotated);

  const mouseTypes = ['mousedown', 'mousemove', 'mouseup', 'click', 'dblclick', 'contextmenu'];
  const touchTypes = ['touchstart', 'touchmove', 'touchend', 'touchcancel'];

  const handleMouse = (e) => {
    if (!checkRotated() || e[REMAPPED_INPUT_FLAG]) return;
    const rect = canvas.getBoundingClientRect?.();
    if (!rect || !(rect.width > 0) || !(rect.height > 0)) return;
    e.stopImmediatePropagation();
    const mapped = remapRotatedPoint(e.clientX, e.clientY, rect);
    const cloned = new MouseEvent(e.type, {
      bubbles: true,
      cancelable: true,
      view: e.view || (typeof window !== 'undefined' ? window : null),
      detail: e.detail || 0,
      screenX: mapped.clientX,
      screenY: mapped.clientY,
      clientX: mapped.clientX,
      clientY: mapped.clientY,
      ctrlKey: e.ctrlKey,
      altKey: e.altKey,
      shiftKey: e.shiftKey,
      metaKey: e.metaKey,
      button: e.button,
      buttons: e.buttons,
      relatedTarget: e.relatedTarget || null,
    });
    Object.defineProperty(cloned, REMAPPED_INPUT_FLAG, { value: true });
    canvas.dispatchEvent(cloned);
  };

  const cloneTouch = (touch, rect, scrollX, scrollY) => {
    const mapped = remapRotatedPoint(touch.clientX, touch.clientY, rect);
    const pageX = mapped.clientX + scrollX;
    const pageY = mapped.clientY + scrollY;
    if (typeof Touch === 'function') {
      try {
        return new Touch({
          identifier: touch.identifier,
          target: touch.target || canvas,
          clientX: mapped.clientX,
          clientY: mapped.clientY,
          pageX,
          pageY,
          screenX: mapped.clientX,
          screenY: mapped.clientY,
          radiusX: touch.radiusX || 1,
          radiusY: touch.radiusY || 1,
          rotationAngle: touch.rotationAngle || 0,
          force: touch.force || 0,
        });
      } catch {
        // Fall through to lightweight object clone
      }
    }
    return {
      identifier: touch.identifier,
      target: touch.target || canvas,
      clientX: mapped.clientX,
      clientY: mapped.clientY,
      pageX,
      pageY,
      screenX: mapped.clientX,
      screenY: mapped.clientY,
      radiusX: touch.radiusX || 1,
      radiusY: touch.radiusY || 1,
      rotationAngle: touch.rotationAngle || 0,
      force: touch.force || 0,
    };
  };

  const handleTouch = (e) => {
    if (!checkRotated() || e[REMAPPED_INPUT_FLAG]) return;
    const rect = canvas.getBoundingClientRect?.();
    if (!rect || !(rect.width > 0) || !(rect.height > 0)) return;
    e.stopImmediatePropagation();
    if (typeof e.preventDefault === 'function' && e.cancelable !== false) {
      e.preventDefault();
    }
    const scrollX = typeof window !== 'undefined' ? window.scrollX || 0 : 0;
    const scrollY = typeof window !== 'undefined' ? window.scrollY || 0 : 0;
    const mapList = (list) => Array.from(list || []).map((pt) => cloneTouch(pt, rect, scrollX, scrollY));
    const touches = mapList(e.touches);
    const targetTouches = mapList(e.targetTouches);
    const changedTouches = mapList(e.changedTouches);

    let cloned = null;
    if (typeof TouchEvent === 'function' && typeof Touch === 'function') {
      try {
        cloned = new TouchEvent(e.type, {
          bubbles: true,
          cancelable: true,
          touches,
          targetTouches,
          changedTouches,
          ctrlKey: e.ctrlKey,
          altKey: e.altKey,
          shiftKey: e.shiftKey,
          metaKey: e.metaKey,
        });
      } catch {
        cloned = null;
      }
    }
    if (!cloned) {
      cloned = new Event(e.type, { bubbles: true, cancelable: true });
      Object.defineProperties(cloned, {
        touches: { value: touches },
        targetTouches: { value: targetTouches },
        changedTouches: { value: changedTouches },
        ctrlKey: { value: Boolean(e.ctrlKey) },
        altKey: { value: Boolean(e.altKey) },
        shiftKey: { value: Boolean(e.shiftKey) },
        metaKey: { value: Boolean(e.metaKey) },
      });
    }
    Object.defineProperty(cloned, REMAPPED_INPUT_FLAG, { value: true });
    canvas.dispatchEvent(cloned);
  };

  for (const type of mouseTypes) {
    canvas.addEventListener(type, handleMouse, true);
  }
  for (const type of touchTypes) {
    canvas.addEventListener(type, handleTouch, { capture: true, passive: false });
  }

  return {
    dispose() {
      for (const type of mouseTypes) {
        canvas.removeEventListener(type, handleMouse, true);
      }
      for (const type of touchTypes) {
        canvas.removeEventListener(type, handleTouch, true);
      }
    },
  };
}

/**
 * Attach a pointer-captured, thumb-sliding 8-way virtual D-pad controller.
 */
export function attachDpadController({
  dpadEl,
  buttons,
  isRotatedLandscape = null,
  onDirectionChange,
  onInteract,
}) {
  if (!dpadEl) return { releaseAll() {}, invalidateRect() {}, dispose() {} };

  const held = { up: false, down: false, left: false, right: false };
  let activePointerId = null;
  let cachedRect = null;
  let directTapDir = null;
  let downX = 0;
  let downY = 0;
  const DRAG_THRESHOLD_SQ = 7 * 7;

  function invalidateRect() {
    cachedRect = null;
  }

  function getDpadRect() {
    if (!cachedRect || !cachedRect.width || !cachedRect.height) {
      cachedRect = dpadEl.getBoundingClientRect();
    }
    return cachedRect;
  }

  if (typeof window !== 'undefined' && typeof window.addEventListener === 'function') {
    window.addEventListener('resize', invalidateRect);
    window.addEventListener('orientationchange', invalidateRect);
  }

  function applyDirections(next) {
    for (const dir of ['up', 'down', 'left', 'right']) {
      const want = Boolean(next[dir]);
      if (want !== held[dir]) {
        held[dir] = want;
        buttons?.[dir]?.classList.toggle('is-pressed', want);
        const spec = DPAD_KEYS[dir];
        onDirectionChange?.(dir, spec, want);
      }
    }
  }

  function releaseAll() {
    activePointerId = null;
    cachedRect = null;
    directTapDir = null;
    applyDirections({ up: false, down: false, left: false, right: false });
  }

  function updateFromPointer(e, directButtonDir = null) {
    if (directButtonDir) {
      const next = { up: false, down: false, left: false, right: false };
      next[directButtonDir] = true;
      applyDirections(next);
      return;
    }
    const rect = getDpadRect();
    if (!rect || !rect.width || !rect.height) return;
    const cx = rect.left + rect.width * 0.5;
    const cy = rect.top + rect.height * 0.5;
    const radius = Math.min(rect.width, rect.height) * 0.5;
    const rotated = typeof isRotatedLandscape === 'function' ? Boolean(isRotatedLandscape()) : Boolean(isRotatedLandscape);
    const delta = transformDpadDelta(e.clientX - cx, e.clientY - cy, rotated);
    applyDirections(computeDpadDirections(delta.dx, delta.dy, radius));
  }

  function resolveDirectDir(target) {
    if (!target || !buttons) return null;
    for (const dir of ['up', 'down', 'left', 'right']) {
      if (buttons[dir] && (target === buttons[dir] || buttons[dir].contains?.(target))) {
        return dir;
      }
    }
    return null;
  }

  const onPointerDown = (e) => {
    e.preventDefault();
    onInteract?.();
    if (activePointerId !== null && activePointerId !== e.pointerId) return;
    activePointerId = e.pointerId;
    downX = e.clientX || 0;
    downY = e.clientY || 0;
    // Snapshot geometry once on gesture start so 120 Hz pointermove never forces reflow
    cachedRect = dpadEl.getBoundingClientRect();
    try {
      dpadEl.setPointerCapture?.(e.pointerId);
    } catch {
      // Ignore synthetic events without active pointer id
    }
    directTapDir = resolveDirectDir(e.target);
    updateFromPointer(e, directTapDir);
  };

  const onPointerMove = (e) => {
    if (activePointerId !== e.pointerId) return;
    e.preventDefault();
    if (directTapDir) {
      const dx = (e.clientX || 0) - downX;
      const dy = (e.clientY || 0) - downY;
      if (dx * dx + dy * dy < DRAG_THRESHOLD_SQ) return;
      directTapDir = null;
    }
    updateFromPointer(e, null);
  };

  const endPointer = (e) => {
    if (activePointerId !== e.pointerId) return;
    e.preventDefault();
    try {
      if (dpadEl.hasPointerCapture?.(e.pointerId)) {
        dpadEl.releasePointerCapture?.(e.pointerId);
      }
    } catch {
      // ignore
    }
    releaseAll();
  };

  const onLostCapture = (e) => {
    if (activePointerId !== null && e.pointerId === activePointerId) {
      releaseAll();
    }
  };

  dpadEl.addEventListener('pointerdown', onPointerDown);
  dpadEl.addEventListener('pointermove', onPointerMove);
  dpadEl.addEventListener('pointerup', endPointer);
  dpadEl.addEventListener('pointercancel', endPointer);
  dpadEl.addEventListener('lostpointercapture', onLostCapture);

  function dispose() {
    releaseAll();
    dpadEl.removeEventListener('pointerdown', onPointerDown);
    dpadEl.removeEventListener('pointermove', onPointerMove);
    dpadEl.removeEventListener('pointerup', endPointer);
    dpadEl.removeEventListener('pointercancel', endPointer);
    dpadEl.removeEventListener('lostpointercapture', onLostCapture);
    if (typeof window !== 'undefined' && typeof window.removeEventListener === 'function') {
      window.removeEventListener('resize', invalidateRect);
      window.removeEventListener('orientationchange', invalidateRect);
    }
  }

  return { releaseAll, invalidateRect, dispose };
}

/* ==========================================================================
   Free Virtual Touch Gamepad Layout Editor (Per-Game, Buttons + Analog Sticks)
   ========================================================================== */

export const VPAD_LAYOUT_STORAGE_PREFIX = 'alicehub.web.vpad_layout.v1.';

export const VPAD_PRESET_CONTROLS = Object.freeze([
  { id: 'dpad', kind: 'dpad', label: 'D-Pad', x: 0.14, y: 0.72, scale: 1.0 },
  { id: 'lstick', kind: 'stick', label: 'L-Stick', x: 0.16, y: 0.42, scale: 1.0, keys: ['ArrowUp', 'ArrowDown', 'ArrowLeft', 'ArrowRight'] },
  { id: 'rstick', kind: 'stick', label: 'R-Stick', x: 0.84, y: 0.42, scale: 1.0, keys: ['KeyW', 'KeyS', 'KeyA', 'KeyD'] },
  { id: 'confirm', kind: 'button', label: 'A / 确认', x: 0.88, y: 0.74, scale: 1.0, code: 'Enter', key: 'Enter', keyCode: 13 },
  { id: 'cancel', kind: 'button', label: 'B / 取消', x: 0.76, y: 0.78, scale: 1.0, code: 'Escape', key: 'Escape', keyCode: 27, rightClick: true },
  { id: 'skip', kind: 'toggle_skip', label: 'Ctrl 快进', x: 0.76, y: 0.58, scale: 1.0, code: 'ControlLeft', key: 'Control', keyCode: 17 },
  { id: 'space', kind: 'button', label: 'Space', x: 0.64, y: 0.78, scale: 1.0, code: 'Space', key: ' ', keyCode: 32 },
  { id: 'shift', kind: 'button', label: 'Shift', x: 0.64, y: 0.62, scale: 1.0, code: 'ShiftLeft', key: 'Shift', keyCode: 16 },
  { id: 'pageup', kind: 'button', label: 'PgUp', x: 0.34, y: 0.82, scale: 0.9, code: 'PageUp', key: 'PageUp', keyCode: 33 },
  { id: 'pagedown', kind: 'button', label: 'PgDn', x: 0.46, y: 0.82, scale: 0.9, code: 'PageDown', key: 'PageDown', keyCode: 34 },
  { id: 'hide_hud', kind: 'hide_hud', label: 'HUD', x: 0.88, y: 0.58, scale: 0.95 },
]);

export const DEFAULT_VPAD_LAYOUT = Object.freeze({
  opacity: 0.8,
  abxySwap: false,
  customMode: false,
  controls: Object.freeze([
    { id: 'dpad', kind: 'dpad', label: 'D-Pad', x: 0.14, y: 0.72, scale: 1.0 },
    { id: 'confirm', kind: 'button', label: 'A / 确认', x: 0.88, y: 0.74, scale: 1.0, code: 'Enter', key: 'Enter', keyCode: 13 },
    { id: 'cancel', kind: 'button', label: 'B / 取消', x: 0.76, y: 0.78, scale: 1.0, code: 'Escape', key: 'Escape', keyCode: 27, rightClick: true },
    { id: 'skip', kind: 'toggle_skip', label: 'Ctrl 快进', x: 0.76, y: 0.58, scale: 1.0, code: 'ControlLeft', key: 'Control', keyCode: 17 },
    { id: 'hide_hud', kind: 'hide_hud', label: 'HUD', x: 0.88, y: 0.58, scale: 0.95 },
  ]),
});

function clampRange(val, min, max, fallback) {
  const n = Number(val);
  if (!Number.isFinite(n)) return fallback;
  return Math.max(min, Math.min(max, n));
}

export function normalizeVpadControl(raw) {
  if (!raw || typeof raw !== 'object') return null;
  const id = String(raw.id || '').trim();
  const kind = ['dpad', 'stick', 'button', 'toggle_skip', 'hide_hud'].includes(raw.kind) ? raw.kind : 'button';
  if (!id) return null;
  return {
    id,
    kind,
    label: String(raw.label || id).slice(0, 24),
    x: Math.round(clampRange(raw.x, 0.06, 0.94, 0.5) * 1000) / 1000,
    y: Math.round(clampRange(raw.y, 0.14, 0.90, 0.7) * 1000) / 1000,
    scale: Math.round(clampRange(raw.scale, 0.6, 1.6, 1.0) * 100) / 100,
    code: raw.code ? String(raw.code) : undefined,
    key: raw.key ? String(raw.key) : undefined,
    keyCode: Number.isFinite(Number(raw.keyCode)) ? Number(raw.keyCode) : undefined,
    rightClick: Boolean(raw.rightClick),
    keys: Array.isArray(raw.keys) && raw.keys.length === 4 ? raw.keys.map(String) : undefined,
  };
}

export function normalizeVpadLayout(raw = {}) {
  const controls = [];
  const seen = new Set();
  if (Array.isArray(raw?.controls) && raw.controls.length > 0) {
    for (const c of raw.controls) {
      const norm = normalizeVpadControl(c);
      if (norm && !seen.has(norm.id)) {
        seen.add(norm.id);
        controls.push(norm);
      }
    }
  }
  if (controls.length === 0) {
    for (const c of DEFAULT_VPAD_LAYOUT.controls) controls.push({ ...c });
  }
  return {
    opacity: Math.round(clampRange(raw?.opacity, 0.2, 1.0, DEFAULT_VPAD_LAYOUT.opacity) * 100) / 100,
    abxySwap: Boolean(raw?.abxySwap),
    customMode: Boolean(raw?.customMode),
    controls,
  };
}

export function loadVpadLayout(gameKey, storage = globalThis.localStorage) {
  const k = `${VPAD_LAYOUT_STORAGE_PREFIX}${String(gameKey || 'default').trim().toLowerCase() || 'default'}`;
  try {
    const raw = storage?.getItem?.(k);
    if (!raw) return normalizeVpadLayout();
    return normalizeVpadLayout(JSON.parse(raw));
  } catch {
    return normalizeVpadLayout();
  }
}

export function saveVpadLayout(gameKey, layout, storage = globalThis.localStorage) {
  const k = `${VPAD_LAYOUT_STORAGE_PREFIX}${String(gameKey || 'default').trim().toLowerCase() || 'default'}`;
  const norm = normalizeVpadLayout(layout);
  try {
    storage?.setItem?.(k, JSON.stringify(norm));
  } catch {
    // ignore
  }
  return norm;
}

export function addVpadControl(layout, presetOrControl) {
  const base = normalizeVpadLayout(layout);
  const cand = normalizeVpadControl(presetOrControl);
  if (!cand) return base;
  let uniqueId = cand.id;
  let suffix = 2;
  const ids = new Set(base.controls.map((c) => c.id));
  while (ids.has(uniqueId)) {
    uniqueId = `${cand.id}_${suffix++}`;
  }
  return normalizeVpadLayout({
    ...base,
    customMode: true,
    controls: [...base.controls, { ...cand, id: uniqueId }],
  });
}

export function removeVpadControl(layout, controlId) {
  const base = normalizeVpadLayout(layout);
  const next = base.controls.filter((c) => c.id !== controlId);
  return normalizeVpadLayout({
    ...base,
    customMode: true,
    controls: next.length > 0 ? next : base.controls,
  });
}

export function updateVpadControl(layout, controlId, patch) {
  const base = normalizeVpadLayout(layout);
  return normalizeVpadLayout({
    ...base,
    customMode: true,
    controls: base.controls.map((c) => (c.id === controlId ? { ...c, ...patch, id: c.id } : c)),
  });
}

/**
 * Compute normalized analog stick axes [-1..1] with deadzone and directional booleans.
 */
export function computeStickAxes(dx, dy, radius, deadzoneRatio = 0.22) {
  const r = Number(radius) > 0 ? Number(radius) : 1;
  const dist = Math.hypot(dx, dy);
  const clampedDist = Math.min(dist, r);
  const normMag = clampedDist / r;
  if (normMag < deadzoneRatio) {
    return { x: 0, y: 0, up: false, down: false, left: false, right: false };
  }
  const angle = Math.atan2(dy, dx);
  const x = Math.cos(angle) * normMag;
  const y = Math.sin(angle) * normMag;
  const dirs = computeDpadDirections(dx, dy, r, deadzoneRatio);
  return { x, y, ...dirs };
}
