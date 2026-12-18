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
 * Attach a pointer-captured, thumb-sliding 8-way virtual D-pad controller.
 */
export function attachDpadController({ dpadEl, buttons, onDirectionChange, onInteract }) {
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
    applyDirections(computeDpadDirections(e.clientX - cx, e.clientY - cy, radius));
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
