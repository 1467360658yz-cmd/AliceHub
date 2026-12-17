/**
 * AliceHub Web Player — Main UI Controller
 * Manages Library View, Drag-and-Drop / Folder / ZIP Imports, Player View HUD,
 * Virtual Touch Pad, HTML5 Gamepad API polling, and IDBFS Save Manager Modal.
 */

import {
  applyI18nToDOM,
  engineDisplayName,
  getLang,
  setLang,
  t,
} from './i18n.js';
import {
  detectGameFromFiles,
  shouldSkipEntry,
} from './detect.js';
import { openZip } from './zip.js';
import {
  deleteOpfsGame,
  deleteSaveSlot,
  exportSaveSlotZip,
  getOpfsGameDir,
  importSaveZipToSlot,
  isOpfsSupported,
  listAllSaveSlots,
  listLibraryGames,
  removeLibraryGame,
  resolveGameFiles,
  saveLibraryGame,
  scanDirectoryHandleEntries,
  setSessionFiles,
  writeFileToOpfs,
} from './storage.js';
import { launchGameRuntime } from './runtime.js';
import {
  attachDpadController,
  detectMobileCapabilities,
} from './touch.js';

/* ==========================================================================
   Application State
   ========================================================================== */
const state = {
  games: [],
  saveSlots: [],
  filterEngine: 'all',
  searchQuery: '',
  activeRuntime: null,
  activeGame: null,
  hudCollapsed: false,
  hudDrawerOpen: false,
  vpadVisible: false,
  ctrlSkipOn: false,
  saveModalTargetKey: null,
  confirmDeleteGameId: null,
  confirmDeleteSaveKey: null,
  toastTimer: null,
  gamepadRaf: 0,
  gamepadPrev: new Map(),
  dpadController: null,
  holdButtonControllers: [],
};

const els = {};

function $(id) {
  return document.getElementById(id);
}

/* ==========================================================================
   Formatting & Toast Helpers
   ========================================================================== */
function formatBytes(bytes) {
  const n = Number(bytes) || 0;
  if (n < 1024) return `${n} B`;
  if (n < 1024 * 1024) return `${(n / 1024).toFixed(1)} KB`;
  if (n < 1024 * 1024 * 1024) return `${(n / (1024 * 1024)).toFixed(1)} MB`;
  return `${(n / (1024 * 1024 * 1024)).toFixed(2)} GB`;
}

function formatDate(ts) {
  if (!ts) return '';
  try {
    const lang = getLang();
    const locale = lang === 'zh' ? 'zh-CN' : lang === 'ja' ? 'ja-JP' : 'en-US';
    return new Intl.DateTimeFormat(locale, {
      month: 'short',
      day: 'numeric',
      hour: '2-digit',
      minute: '2-digit',
    }).format(new Date(ts));
  } catch {
    return new Date(ts).toLocaleString();
  }
}

function showToast(message, { duration = 3200, persist = false } = {}) {
  const toast = els.toast;
  if (!toast) return;
  toast.textContent = message;
  toast.classList.add('is-shown');
  if (state.toastTimer) {
    clearTimeout(state.toastTimer);
    state.toastTimer = null;
  }
  if (!persist) {
    state.toastTimer = setTimeout(() => {
      toast.classList.remove('is-shown');
      state.toastTimer = null;
    }, duration);
  }
}

function hideToast() {
  if (state.toastTimer) {
    clearTimeout(state.toastTimer);
    state.toastTimer = null;
  }
  els.toast?.classList.remove('is-shown');
}

function triggerDownload(blobOrBytes, filename, mime = 'application/octet-stream') {
  const blob = blobOrBytes instanceof Blob ? blobOrBytes : new Blob([blobOrBytes], { type: mime });
  const url = URL.createObjectURL(blob);
  const a = document.createElement('a');
  a.href = url;
  a.download = filename;
  document.body.appendChild(a);
  a.click();
  a.remove();
  setTimeout(() => URL.revokeObjectURL(url), 5000);
}

function isTouchDevice() {
  return detectMobileCapabilities().isTouch;
}

function syncViewportHeight() {
  if (typeof window === 'undefined' || typeof document === 'undefined') return;
  const h = Math.round(window.visualViewport?.height || window.innerHeight || 0);
  if (h > 0) {
    document.documentElement.style.setProperty('--app-height', `${h}px`);
  }
}

function applyMobileDropzoneHints() {
  const caps = detectMobileCapabilities();
  const isMobileUi = caps.isTouch && (caps.coarsePointer || caps.isNarrowScreen);
  const preferMobileZip = caps.isTouch && (!caps.supportsDirectoryPicker || caps.coarsePointer);
  if (els.dropzoneTitle) {
    els.dropzoneTitle.textContent = t(isMobileUi ? 'drop.titleMobile' : 'drop.title');
  }
  if (els.dropzoneHint) {
    els.dropzoneHint.textContent = t(isMobileUi ? 'drop.hintMobile' : 'drop.hint');
  }
  if (els.dropBtnZip && els.dropBtnFolder) {
    els.dropBtnZip.classList.toggle('btn-primary', preferMobileZip);
    els.dropBtnZip.classList.toggle('btn-secondary', !preferMobileZip);
    els.dropBtnFolder.classList.toggle('btn-primary', !preferMobileZip);
    els.dropBtnFolder.classList.toggle('btn-secondary', preferMobileZip);
  }
}

/* ==========================================================================
   Library Data & Rendering
   ========================================================================== */
async function refreshData() {
  const [games, saveSlots] = await Promise.all([
    listLibraryGames().catch(() => []),
    listAllSaveSlots().catch(() => []),
  ]);
  state.games = games;
  state.saveSlots = saveSlots;
  renderLibrary();
  if (!els.saveModal.hidden) {
    renderSaveModal();
  }
}

function renderFilterPills() {
  const counts = { all: state.games.length, xsystem4: 0, xsystem35: 0, system3: 0 };
  for (const g of state.games) {
    if (Object.prototype.hasOwnProperty.call(counts, g.engine)) {
      counts[g.engine] += 1;
    }
  }
  for (const btn of document.querySelectorAll('.filter-pill')) {
    const engine = btn.dataset.engine;
    btn.classList.toggle('is-active', engine === state.filterEngine);
    const badge = btn.querySelector('.pill-count');
    if (badge) badge.textContent = String(counts[engine] ?? 0);
  }
}

function renderLibrary() {
  renderFilterPills();
  const q = state.searchQuery.trim().toLowerCase();
  const filtered = state.games.filter((g) => {
    if (state.filterEngine !== 'all' && g.engine !== state.filterEngine) return false;
    if (!q) return true;
    return (
      g.title.toLowerCase().includes(q) ||
      g.gameId.toLowerCase().includes(q) ||
      g.engine.toLowerCase().includes(q) ||
      engineDisplayName(g.engine).toLowerCase().includes(q) ||
      (g.saveKey || '').toLowerCase().includes(q)
    );
  });

  els.libraryCount.textContent = t('library.count', { count: filtered.length });
  els.gameGrid.innerHTML = '';

  if (state.games.length === 0) {
    els.emptyState.hidden = false;
    els.emptyTitle.textContent = t('library.emptyTitle');
    els.emptyDesc.textContent = t('library.emptyDesc');
    return;
  }

  if (filtered.length === 0) {
    els.emptyState.hidden = false;
    els.emptyTitle.textContent = t('library.noMatch');
    els.emptyDesc.textContent = '';
    return;
  }

  els.emptyState.hidden = true;
  const saveByKey = new Map(state.saveSlots.map((s) => [s.saveKey, s]));

  for (const game of filtered) {
    const saveInfo = saveByKey.get(game.saveKey);
    const card = document.createElement('article');
    card.className = 'game-card';
    card.dataset.engine = game.engine;

    const head = document.createElement('div');
    head.className = 'card-head';

    const badges = document.createElement('div');
    badges.className = 'card-badges';

    const engBadge = document.createElement('span');
    engBadge.className = `badge badge-engine badge-${game.engine}`;
    engBadge.textContent = engineDisplayName(game.engine);
    badges.appendChild(engBadge);

    const srcBadge = document.createElement('span');
    srcBadge.className = `badge badge-source badge-src-${game.sourceType}`;
    srcBadge.textContent = t(`card.source.${game.sourceType}`);
    badges.appendChild(srcBadge);

    head.appendChild(badges);

    if (saveInfo && saveInfo.fileCount > 0) {
      const savePill = document.createElement('span');
      savePill.className = 'badge badge-saves';
      savePill.textContent = t('card.saveCount', { count: saveInfo.fileCount });
      head.appendChild(savePill);
    }

    const titleEl = document.createElement('h3');
    titleEl.className = 'card-title';
    titleEl.textContent = game.title;
    titleEl.title = game.title;

    const metaEl = document.createElement('div');
    metaEl.className = 'card-meta';
    const metaParts = [
      t('card.files', { count: game.fileCount || 0 }),
      formatBytes(game.totalBytes || 0),
    ];
    if (game.activeIni) metaParts.push(game.activeIni);
    metaEl.textContent = metaParts.join(' · ');

    const subEl = document.createElement('div');
    subEl.className = 'card-sub';
    subEl.textContent = game.lastPlayedAt
      ? t('card.lastPlayed', { time: formatDate(game.lastPlayedAt) })
      : t('card.neverPlayed');

    const actions = document.createElement('div');
    actions.className = 'card-actions';

    const playBtn = document.createElement('button');
    playBtn.type = 'button';
    playBtn.className = 'btn btn-primary card-play-btn';
    playBtn.textContent = t('card.play');
    playBtn.addEventListener('click', () => startGame(game));

    const savesBtn = document.createElement('button');
    savesBtn.type = 'button';
    savesBtn.className = 'btn btn-ghost';
    savesBtn.textContent = t('card.saves');
    savesBtn.addEventListener('click', () => openSaveModal(game.saveKey));

    const removeBtn = document.createElement('button');
    removeBtn.type = 'button';
    const armed = state.confirmDeleteGameId === game.id;
    removeBtn.className = armed ? 'btn btn-danger' : 'btn btn-ghost btn-remove';
    removeBtn.textContent = armed ? t('card.removeConfirm') : t('card.remove');
    removeBtn.addEventListener('click', async () => {
      if (state.confirmDeleteGameId !== game.id) {
        state.confirmDeleteGameId = game.id;
        renderLibrary();
        setTimeout(() => {
          if (state.confirmDeleteGameId === game.id) {
            state.confirmDeleteGameId = null;
            renderLibrary();
          }
        }, 4000);
        return;
      }
      state.confirmDeleteGameId = null;
      await removeLibraryGame(game.id);
      showToast(t('toast.removed', { title: game.title }));
      await refreshData();
    });

    actions.append(playBtn, savesBtn, removeBtn);
    card.append(head, titleEl, metaEl, subEl, actions);
    els.gameGrid.appendChild(card);
  }
}

/* ==========================================================================
   Import Pipelines (Directory Handle, FileList, webkitGetAsEntry, ZIP)
   ========================================================================== */
function makeUniqueId(engine, gameId, sourceType) {
  return `${engine}:${gameId}:${sourceType}`;
}

async function importFromDirectoryHandle(dirHandle) {
  showToast(t('toast.importing', { name: dirHandle.name }), { persist: true });
  try {
    const entries = await scanDirectoryHandleEntries(dirHandle);
    const detected = await detectGameFromFiles(entries, { sourceName: dirHandle.name });
    if (!detected) {
      showToast(t('toast.unrecognized'), { duration: 4200 });
      return;
    }

    const prefix = detected.rootPrefix ? `${detected.rootPrefix}/` : '';
    const gameFiles = entries.filter((e) => !prefix || e.path.startsWith(prefix));
    const totalBytes = gameFiles.reduce((acc, f) => acc + (f.size || 0), 0);

    const record = {
      id: makeUniqueId(detected.engine, detected.gameId, 'handle'),
      gameId: detected.gameId,
      title: detected.title,
      engine: detected.engine,
      saveKey: detected.saveKey,
      activeIni: detected.activeIni,
      xsystem35Gr: detected.xsystem35Gr,
      codeFile: detected.codeFile,
      saveFolder: detected.saveFolder,
      rootPrefix: detected.rootPrefix,
      sourceType: 'handle',
      dirHandle,
      opfsDirName: null,
      fileCount: gameFiles.length,
      totalBytes,
      addedAt: Date.now(),
      lastPlayedAt: null,
    };

    await saveLibraryGame(record);
    showToast(t('toast.imported', { title: record.title, engine: engineDisplayName(record.engine) }));
    await refreshData();
  } catch (err) {
    if (err?.name === 'AbortError') {
      hideToast();
      return;
    }
    showToast(t('toast.importFailed', { reason: err?.message || String(err) }), { duration: 4500 });
  }
}

async function persistExtractedFiles(detected, items, sourceLabel) {
  const useOpfs = isOpfsSupported();
  const id = makeUniqueId(detected.engine, detected.gameId, useOpfs ? 'opfs' : 'session');
  const existingGames = await listLibraryGames().catch(() => state.games);
  const existingRecord = existingGames.find((g) => g.id === id) || null;
  const previousOpfsDir = existingRecord?.opfsDirName || null;
  const stagedOpfsDirName = useOpfs
    ? `${detected.engine}-${detected.gameId}-${Date.now().toString(36)}-${Math.random().toString(36).slice(2, 8)}`
    : null;
  let opfsDir = null;
  const sessionMap = useOpfs ? null : new Map();

  if (useOpfs) {
    opfsDir = await getOpfsGameDir(stagedOpfsDirName, true);
  } else {
    showToast(t('toast.opfsFallback'), { duration: 4000 });
  }

  let totalBytes = 0;
  let record = null;
  try {
    for (let i = 0; i < items.length; i++) {
      const item = items[i];
      if (i === 0 || (i + 1) % 8 === 0 || i === items.length - 1) {
        showToast(
          t('toast.extracting', { name: sourceLabel, done: i + 1, total: items.length }),
          { persist: true },
        );
      }
      if (useOpfs) {
        const streamOrBlob = typeof item.getStream === 'function' ? await item.getStream() : item.file;
        await writeFileToOpfs(opfsDir, item.relPath, streamOrBlob);
        totalBytes += item.size || 0;
      } else {
        const blob = item.file || new Blob([await item.extract()]);
        sessionMap.set(item.relPath, blob);
        totalBytes += blob.size;
      }
    }

    record = {
      id,
      gameId: detected.gameId,
      title: detected.title,
      engine: detected.engine,
      saveKey: detected.saveKey,
      activeIni: detected.activeIni,
      xsystem35Gr: detected.xsystem35Gr,
      codeFile: detected.codeFile,
      saveFolder: detected.saveFolder,
      rootPrefix: '',
      sourceType: useOpfs ? 'opfs' : 'session',
      dirHandle: null,
      opfsDirName: stagedOpfsDirName,
      fileCount: items.length,
      totalBytes,
      addedAt: Date.now(),
      lastPlayedAt: existingRecord?.lastPlayedAt ?? null,
    };

    if (!useOpfs) {
      setSessionFiles(id, sessionMap);
    }

    await saveLibraryGame(record);
  } catch (err) {
    if (useOpfs && stagedOpfsDirName) {
      await deleteOpfsGame(stagedOpfsDirName).catch(() => {});
    }
    throw err;
  }

  if (useOpfs && previousOpfsDir && previousOpfsDir !== stagedOpfsDirName) {
    await deleteOpfsGame(previousOpfsDir).catch(() => {});
  }

  showToast(t('toast.imported', { title: record.title, engine: engineDisplayName(record.engine) }));
  await refreshData();
}

async function importFromZipFile(zipFile) {
  showToast(t('toast.importing', { name: zipFile.name }), { persist: true });
  try {
    const zip = await openZip(zipFile);
    const detected = await detectGameFromFiles(zip.entries, { sourceName: zipFile.name });
    if (!detected) {
      showToast(t('toast.unrecognized'), { duration: 4200 });
      return;
    }

    const prefix = detected.rootPrefix ? `${detected.rootPrefix}/` : '';
    const selected = [];
    for (const entry of zip.entries) {
      if (prefix && !entry.path.startsWith(prefix)) continue;
      const relPath = prefix ? entry.path.slice(prefix.length) : entry.path;
      if (!relPath) continue;
      const parts = relPath.split('/');
      let skip = false;
      for (let i = 0; i < parts.length - 1; i++) {
        if (shouldSkipEntry(parts[i], true)) {
          skip = true;
          break;
        }
      }
      if (skip || shouldSkipEntry(parts[parts.length - 1], false)) continue;
      selected.push({
        relPath,
        size: entry.size,
        getStream: () => entry.openStream(),
        extract: () => entry.extract(),
      });
    }

    await persistExtractedFiles(detected, selected, detected.title || zipFile.name);
  } catch (err) {
    showToast(t('toast.importFailed', { reason: err?.message || String(err) }), { duration: 4500 });
  }
}

async function importFromFileList(fileList, fallbackName = 'game') {
  const files = Array.from(fileList || []);
  if (files.length === 0) return;

  // Single .zip dropped or picked
  if (files.length === 1 && /\.zip$/i.test(files[0].name)) {
    await importFromZipFile(files[0]);
    return;
  }

  const firstRel = files[0].webkitRelativePath || files[0].name;
  const sourceName = firstRel.includes('/') ? firstRel.split('/')[0] : fallbackName;
  showToast(t('toast.importing', { name: sourceName }), { persist: true });

  try {
    const entries = files.map((file) => ({
      path: file.webkitRelativePath || file.name,
      size: file.size,
      file,
      readBytes: async (maxBytes = 256 * 1024) => {
        const buf = await file.slice(0, maxBytes).arrayBuffer();
        return new Uint8Array(buf);
      },
    }));

    const detected = await detectGameFromFiles(entries, { sourceName });
    if (!detected) {
      showToast(t('toast.unrecognized'), { duration: 4200 });
      return;
    }

    const prefix = detected.rootPrefix ? `${detected.rootPrefix}/` : '';
    const selected = [];
    for (const e of entries) {
      const norm = e.path.replace(/\\/g, '/').replace(/^\/+/, '');
      if (prefix && !norm.startsWith(prefix)) continue;
      const relPath = prefix ? norm.slice(prefix.length) : norm;
      if (!relPath) continue;
      const parts = relPath.split('/');
      let skip = false;
      for (let i = 0; i < parts.length - 1; i++) {
        if (shouldSkipEntry(parts[i], true)) {
          skip = true;
          break;
        }
      }
      if (skip || shouldSkipEntry(parts[parts.length - 1], false)) continue;
      selected.push({ relPath, size: e.size, file: e.file });
    }

    await persistExtractedFiles(detected, selected, detected.title || sourceName);
  } catch (err) {
    showToast(t('toast.importFailed', { reason: err?.message || String(err) }), { duration: 4500 });
  }
}

async function readWebkitEntryTree(rootEntry) {
  const results = [];
  async function walk(entry, prefix) {
    const rel = prefix ? `${prefix}/${entry.name}` : entry.name;
    if (entry.isFile) {
      const file = await new Promise((resolve, reject) => entry.file(resolve, reject));
      results.push({ path: rel, file });
    } else if (entry.isDirectory) {
      const reader = entry.createReader();
      while (true) {
        const batch = await new Promise((resolve, reject) => reader.readEntries(resolve, reject));
        if (!batch || batch.length === 0) break;
        for (const child of batch) {
          if (shouldSkipEntry(child.name, child.isDirectory)) continue;
          await walk(child, rel);
        }
      }
    }
  }
  await walk(rootEntry, '');
  return results;
}

async function handleDropEvent(event) {
  event.preventDefault();
  els.dropzone.classList.remove('is-dragover');
  if (state.activeRuntime) return;

  const dt = event.dataTransfer;
  if (!dt) return;

  const items = Array.from(dt.items || []);
  // Prefer File System Access handle for zero-copy folders on Chromium/Edge
  if (items.length === 1 && typeof items[0].getAsFileSystemHandle === 'function') {
    try {
      const handle = await items[0].getAsFileSystemHandle();
      if (handle?.kind === 'directory') {
        await importFromDirectoryHandle(handle);
        return;
      }
      if (handle?.kind === 'file') {
        const file = await handle.getFile();
        if (/\.zip$/i.test(file.name)) {
          await importFromZipFile(file);
          return;
        }
      }
    } catch {
      // Fall through to webkitGetAsEntry / FileList
    }
  }

  // Try webkitGetAsEntry for dropped folder(s) on Safari / Firefox
  const entries = items
    .map((item) => (typeof item.webkitGetAsEntry === 'function' ? item.webkitGetAsEntry() : null))
    .filter(Boolean);
  if (entries.some((e) => e.isDirectory)) {
    const collected = [];
    for (const entry of entries) {
      const list = await readWebkitEntryTree(entry);
      for (const item of list) {
        // Attach relative path cleanly via lightweight wrapper array
        collected.push(
          Object.defineProperty(item.file, 'webkitRelativePath', {
            value: item.path,
            configurable: true,
          }),
        );
      }
    }
    await importFromFileList(collected, entries[0].name);
    return;
  }

  if (dt.files && dt.files.length > 0) {
    await importFromFileList(dt.files);
  }
}

async function openFolderPicker() {
  if (typeof window.showDirectoryPicker === 'function') {
    try {
      const handle = await window.showDirectoryPicker({ mode: 'read' });
      await importFromDirectoryHandle(handle);
      return;
    } catch (err) {
      if (err?.name === 'AbortError') return;
      // Fall back to <input webkitdirectory> if picker fails
    }
  }
  els.folderInput.value = '';
  els.folderInput.click();
}

function openZipPicker() {
  els.zipInput.value = '';
  els.zipInput.click();
}

/* ==========================================================================
   Player View Launch, HUD Controls, Virtual Pad & Gamepad
   ========================================================================== */
function setPlayerLoading(visible, message = '') {
  els.playerLoading.hidden = !visible;
  if (message) els.playerLoadingText.textContent = message;
}

function updateHudDrawerOpen(open) {
  state.hudDrawerOpen = Boolean(open);
  els.hudDrawer?.classList.toggle('is-open', state.hudDrawerOpen);
  els.btnHudMore?.classList.toggle('is-active', state.hudDrawerOpen);
  els.btnHudMore?.setAttribute('aria-expanded', state.hudDrawerOpen ? 'true' : 'false');
}

function updateHudCollapsed(collapsed) {
  state.hudCollapsed = collapsed;
  if (collapsed) updateHudDrawerOpen(false);
  els.playerHud.classList.toggle('is-collapsed', collapsed);
  els.hudRevealBtn.hidden = !collapsed;
}

function releaseAllVirtualInputs() {
  state.dpadController?.releaseAll();
  for (const ctrl of state.holdButtonControllers) {
    ctrl?.release?.();
  }
}

function updateVpadVisible(visible) {
  state.vpadVisible = visible;
  els.vpadOverlay.hidden = !visible;
  els.btnVpad.classList.toggle('is-active', visible);
  if (!visible) {
    releaseAllVirtualInputs();
  }
}

function updateCtrlSkipUi(active) {
  state.ctrlSkipOn = Boolean(active);
  els.btnCtrlSkip.classList.toggle('is-active', state.ctrlSkipOn);
  els.vpadSkipBtn.classList.toggle('is-active', state.ctrlSkipOn);
}

function updateSpeedUi(pct) {
  els.speedSlider.value = String(pct);
  els.speedValue.textContent = `${pct}%`;
  for (const btn of document.querySelectorAll('.speed-preset')) {
    btn.classList.toggle('is-active', Number(btn.dataset.speed) === pct);
  }
}

async function startGame(game) {
  if (state.activeRuntime) return;

  let fileMap;
  try {
    fileMap = await resolveGameFiles(game);
  } catch (err) {
    if (err?.code === 'PERMISSION_DENIED') {
      showToast(t('toast.permissionDenied'), { duration: 4000 });
      return;
    }
    if (err?.code === 'SESSION_EXPIRED') {
      showToast(t('toast.sessionExpired'), { duration: 4500 });
      return;
    }
    showToast(t('toast.launchFailed', { reason: err?.message || String(err) }), { duration: 4500 });
    return;
  }

  // Switch to Player View
  state.activeGame = game;
  els.libraryView.hidden = true;
  els.playerView.hidden = false;
  els.playerTitle.textContent = game.title;
  els.playerEngineBadge.textContent = engineDisplayName(game.engine);
  els.playerEngineBadge.className = `badge badge-engine badge-${game.engine}`;
  updateSpeedUi(100);
  updateCtrlSkipUi(false);
  updateHudDrawerOpen(false);
  const mobileCaps = detectMobileCapabilities();
  updateHudCollapsed(mobileCaps.isTouch && mobileCaps.isCompactLandscape);
  updateVpadVisible(mobileCaps.isTouch);
  syncViewportHeight();
  setPlayerLoading(true, t('player.loading'));

  // Update lastPlayedAt asynchronously
  saveLibraryGame({ ...game, lastPlayedAt: Date.now() }).catch(() => {});

  try {
    const runtime = await launchGameRuntime({
      game,
      fileMap,
      canvas: els.canvas,
      onStatus: (stage, vars) => {
        if (stage === 'loadingEngine') {
          setPlayerLoading(true, t('player.loadingEngine', { engine: engineDisplayName(game.engine) }));
        } else if (stage === 'loadingAssets') {
          setPlayerLoading(true, t('player.loadingAssets'));
        } else if (stage === 'syncingSaves') {
          setPlayerLoading(true, t('player.syncingSaves'));
        } else if (stage === 'mountingGame') {
          setPlayerLoading(true, t('player.mountingGame', { count: vars?.count ?? fileMap.size }));
        } else if (stage === 'starting') {
          setPlayerLoading(true, t('player.starting', { title: game.title }));
          setTimeout(() => setPlayerLoading(false), 650);
        }
      },
      onTitleChange: (newTitle) => {
        if (newTitle) {
          els.playerTitle.textContent = newTitle;
          document.title = `${newTitle} — AliceHub`;
        }
      },
      onSkipStateChange: (_enabled, activated) => {
        updateCtrlSkipUi(activated);
      },
      onSyncComplete: () => {
        // Subtle indicator via button pulse without noisy toast on auto-sync
        els.btnSaveSync.classList.add('is-synced');
        setTimeout(() => els.btnSaveSync.classList.remove('is-synced'), 900);
      },
      onExit: (code) => {
        showToast(t('toast.gameExited', { code: code ?? 0 }));
      },
    });

    state.activeRuntime = runtime;
    setPlayerLoading(false);
    els.canvas.focus();
    startGamepadPolling();
  } catch (err) {
    setPlayerLoading(false);
    els.playerView.hidden = true;
    els.libraryView.hidden = false;
    state.activeGame = null;
    if (err?.code === 'ENGINE_MISSING') {
      showToast(
        t('toast.engineMissing', { engine: engineDisplayName(game.engine), url: err.url }),
        { duration: 6000 },
      );
    } else {
      showToast(t('toast.launchFailed', { reason: err?.message || String(err) }), { duration: 5000 });
    }
  }
}

async function exitToLibrary() {
  stopGamepadPolling();
  releaseAllVirtualInputs();
  updateHudDrawerOpen(false);
  if (!state.activeRuntime) {
    els.playerView.hidden = true;
    els.libraryView.hidden = false;
    state.activeGame = null;
    return;
  }
  showToast(t('player.backConfirm'), { persist: true });
  const rt = state.activeRuntime;
  state.activeRuntime = null;
  await rt.stop({ reload: true });
}

/* ==========================================================================
   Virtual Touch Pad Bindings
   ========================================================================== */
function sendCanvasMouseClick(button, overrideX = null, overrideY = null) {
  const rect = els.canvas.getBoundingClientRect();
  const clientX = Number.isFinite(overrideX) ? overrideX : rect.left + rect.width * 0.5;
  const clientY = Number.isFinite(overrideY) ? overrideY : rect.top + rect.height * 0.5;
  const common = {
    bubbles: true,
    cancelable: true,
    clientX,
    clientY,
    button,
    buttons: button === 2 ? 2 : 1,
  };
  els.canvas.dispatchEvent(new MouseEvent('mousedown', common));
  setTimeout(() => {
    els.canvas.dispatchEvent(new MouseEvent('mouseup', { ...common, buttons: 0 }));
  }, 45);
}

function bindHoldKeyButton(btn, code, key, keyCode, { rightClick = false } = {}) {
  if (!btn) return { release() {} };
  let activePointerId = null;
  const down = (e) => {
    e.preventDefault();
    state.activeRuntime?.unlockAudio?.();
    if (activePointerId !== null) return;
    activePointerId = e.pointerId;
    try {
      btn.setPointerCapture?.(e.pointerId);
    } catch {
      // Ignore synthetic events without active pointer id
    }
    btn.classList.add('is-pressed');
    state.activeRuntime?.sendKey(code, key, keyCode, true);
    if (rightClick) sendCanvasMouseClick(2);
  };
  const release = (e = null) => {
    if (activePointerId === null || (e && e.pointerId !== undefined && e.pointerId !== activePointerId)) return;
    e?.preventDefault?.();
    try {
      if (btn.hasPointerCapture?.(activePointerId)) {
        btn.releasePointerCapture?.(activePointerId);
      }
    } catch {
      // ignore
    }
    activePointerId = null;
    btn.classList.remove('is-pressed');
    state.activeRuntime?.sendKey(code, key, keyCode, false);
  };
  btn.addEventListener('pointerdown', down);
  btn.addEventListener('pointerup', release);
  btn.addEventListener('pointercancel', release);
  btn.addEventListener('lostpointercapture', release);
  return { release: () => release(null) };
}

/* ==========================================================================
   HTML5 Gamepad API Polling
   ========================================================================== */
function startGamepadPolling() {
  stopGamepadPolling();
  const DEADZONE = 0.35;

  function poll() {
    if (!state.activeRuntime) return;
    const pads = navigator.getGamepads ? navigator.getGamepads() : [];
    for (const pad of pads) {
      if (!pad || !pad.connected) continue;
      let prev = state.gamepadPrev.get(pad.index);
      if (!prev) {
        prev = {
          up: false,
          down: false,
          left: false,
          right: false,
          a: false,
          b: false,
          x: false,
          rb: false,
          start: false,
        };
        state.gamepadPrev.set(pad.index, prev);
      }

      const axX = pad.axes?.[0] || 0;
      const axY = pad.axes?.[1] || 0;
      const next = {
        up: Boolean(pad.buttons?.[12]?.pressed) || axY < -DEADZONE,
        down: Boolean(pad.buttons?.[13]?.pressed) || axY > DEADZONE,
        left: Boolean(pad.buttons?.[14]?.pressed) || axX < -DEADZONE,
        right: Boolean(pad.buttons?.[15]?.pressed) || axX > DEADZONE,
        a: Boolean(pad.buttons?.[0]?.pressed),
        b: Boolean(pad.buttons?.[1]?.pressed),
        x: Boolean(pad.buttons?.[2]?.pressed),
        rb: Boolean(pad.buttons?.[5]?.pressed),
        start: Boolean(pad.buttons?.[9]?.pressed),
      };

      const syncKey = (field, code, key, keyCode) => {
        if (next[field] !== prev[field]) {
          state.activeRuntime?.sendKey(code, key, keyCode, next[field]);
          prev[field] = next[field];
        }
      };

      syncKey('up', 'ArrowUp', 'ArrowUp', 38);
      syncKey('down', 'ArrowDown', 'ArrowDown', 40);
      syncKey('left', 'ArrowLeft', 'ArrowLeft', 37);
      syncKey('right', 'ArrowRight', 'ArrowRight', 39);
      syncKey('a', 'Enter', 'Enter', 13);
      if (next.b !== prev.b) {
        state.activeRuntime?.sendKey('Escape', 'Escape', 27, next.b);
        if (next.b) sendCanvasMouseClick(2);
        prev.b = next.b;
      }
      syncKey('x', 'Space', ' ', 32);
      syncKey('start', 'Escape', 'Escape', 27);

      if (next.rb !== prev.rb) {
        state.activeRuntime?.setCtrlSkip(next.rb);
        updateCtrlSkipUi(next.rb);
        prev.rb = next.rb;
      }
    }
    state.gamepadRaf = requestAnimationFrame(poll);
  }

  state.gamepadRaf = requestAnimationFrame(poll);
}

function stopGamepadPolling() {
  if (state.gamepadRaf) {
    cancelAnimationFrame(state.gamepadRaf);
    state.gamepadRaf = 0;
  }
  state.gamepadPrev.clear();
}

/* ==========================================================================
   Save Manager Modal
   ========================================================================== */
async function openSaveModal(focusSaveKey = null) {
  state.saveModalTargetKey = focusSaveKey;
  state.confirmDeleteSaveKey = null;
  els.saveModal.hidden = false;
  state.saveSlots = await listAllSaveSlots().catch(() => []);
  renderSaveModal();
}

function closeSaveModal() {
  els.saveModal.hidden = true;
  state.confirmDeleteSaveKey = null;
}

function renderSaveModal() {
  const byKey = new Map();
  for (const slot of state.saveSlots) {
    byKey.set(slot.saveKey, { ...slot, title: null });
  }
  for (const g of state.games) {
    const existing = byKey.get(g.saveKey);
    if (existing) {
      existing.title = g.title;
    } else if (state.saveModalTargetKey === g.saveKey) {
      byKey.set(g.saveKey, {
        saveKey: g.saveKey,
        engine: g.engine,
        gameId: g.gameId,
        title: g.title,
        files: [],
        fileCount: 0,
        totalBytes: 0,
        lastModified: 0,
      });
    }
  }

  const rows = Array.from(byKey.values()).sort((a, b) => {
    if (a.saveKey === state.saveModalTargetKey) return -1;
    if (b.saveKey === state.saveModalTargetKey) return 1;
    return (b.lastModified || 0) - (a.lastModified || 0);
  });

  els.saveList.innerHTML = '';
  if (rows.length === 0) {
    els.saveEmpty.hidden = false;
    return;
  }
  els.saveEmpty.hidden = true;

  for (const slot of rows) {
    const row = document.createElement('div');
    row.className = 'save-row';
    if (slot.saveKey === state.saveModalTargetKey) {
      row.classList.add('is-highlighted');
    }

    const info = document.createElement('div');
    info.className = 'save-info';

    const top = document.createElement('div');
    top.className = 'save-title-row';

    const titleSpan = document.createElement('span');
    titleSpan.className = 'save-name';
    titleSpan.textContent = slot.title || slot.gameId;

    const engSpan = document.createElement('span');
    engSpan.className = `badge badge-engine badge-${slot.engine}`;
    engSpan.textContent = engineDisplayName(slot.engine);

    top.append(titleSpan, engSpan);

    const meta = document.createElement('div');
    meta.className = 'save-meta';
    const parts = [
      slot.saveKey,
      t('saves.files', { count: slot.fileCount }),
      formatBytes(slot.totalBytes),
    ];
    if (slot.lastModified) parts.push(formatDate(slot.lastModified));
    meta.textContent = parts.join(' · ');

    info.append(top, meta);

    const actions = document.createElement('div');
    actions.className = 'save-actions';

    const exportBtn = document.createElement('button');
    exportBtn.type = 'button';
    exportBtn.className = 'btn btn-ghost';
    exportBtn.disabled = slot.fileCount === 0;
    exportBtn.textContent = t('saves.export');
    exportBtn.addEventListener('click', () => handleExportSave(slot.saveKey, slot.gameId));

    const importBtn = document.createElement('button');
    importBtn.type = 'button';
    importBtn.className = 'btn btn-ghost';
    importBtn.textContent = t('saves.import');
    importBtn.addEventListener('click', () => {
      els.saveZipInput.dataset.saveKey = slot.saveKey;
      els.saveZipInput.value = '';
      els.saveZipInput.click();
    });

    const delBtn = document.createElement('button');
    delBtn.type = 'button';
    const armed = state.confirmDeleteSaveKey === slot.saveKey;
    delBtn.className = armed ? 'btn btn-danger' : 'btn btn-ghost btn-remove';
    delBtn.disabled = slot.fileCount === 0;
    delBtn.textContent = armed ? t('saves.deleteConfirm') : t('saves.delete');
    delBtn.addEventListener('click', async () => {
      if (state.confirmDeleteSaveKey !== slot.saveKey) {
        state.confirmDeleteSaveKey = slot.saveKey;
        renderSaveModal();
        setTimeout(() => {
          if (state.confirmDeleteSaveKey === slot.saveKey) {
            state.confirmDeleteSaveKey = null;
            if (!els.saveModal.hidden) renderSaveModal();
          }
        }, 4000);
        return;
      }
      state.confirmDeleteSaveKey = null;
      await deleteSaveSlot(slot.saveKey);
      showToast(t('toast.saveDeleted', { key: slot.saveKey }));
      await refreshData();
    });

    actions.append(exportBtn, importBtn, delBtn);
    row.append(info, actions);
    els.saveList.appendChild(row);
  }
}

async function handleExportSave(saveKey, gameId) {
  if (state.activeRuntime && state.activeGame?.saveKey === saveKey) {
    await state.activeRuntime.syncSaves().catch(() => {});
  }
  const zipBytes = await exportSaveSlotZip(saveKey);
  if (!zipBytes) {
    showToast(t('toast.saveNoFiles'));
    return;
  }
  const fileName = `${gameId || 'game'}-saves.zip`;
  triggerDownload(zipBytes, fileName, 'application/zip');
  showToast(t('toast.saveExported', { name: fileName }));
}

/* ==========================================================================
   Initialization & Event Wiring
   ========================================================================== */
function updateLangButtons() {
  const active = getLang();
  for (const btn of document.querySelectorAll('.lang-btn')) {
    btn.classList.toggle('is-active', btn.dataset.lang === active);
  }
}

function initDomRefs() {
  els.toast = $('toast');
  els.libraryView = $('library-view');
  els.playerView = $('player-view');
  els.dropzone = $('dropzone');
  els.dropzoneTitle = $('dropzone-title');
  els.dropzoneHint = $('dropzone-hint');
  els.dropBtnFolder = $('drop-btn-folder');
  els.dropBtnZip = $('drop-btn-zip');
  els.folderInput = $('folder-input');
  els.zipInput = $('zip-input');
  els.saveZipInput = $('save-zip-input');
  els.searchInput = $('search-input');
  els.libraryCount = $('library-count');
  els.gameGrid = $('game-grid');
  els.emptyState = $('empty-state');
  els.emptyTitle = $('empty-title');
  els.emptyDesc = $('empty-desc');

  els.canvas = $('canvas');
  els.playerHud = $('player-hud');
  els.hudDrawer = $('hud-drawer');
  els.btnHudMore = $('btn-hud-more');
  els.hudRevealBtn = $('hud-reveal-btn');
  els.playerTitle = $('player-title');
  els.playerEngineBadge = $('player-engine-badge');
  els.playerLoading = $('player-loading');
  els.playerLoadingText = $('player-loading-text');
  els.speedSlider = $('speed-slider');
  els.speedValue = $('speed-value');
  els.btnCtrlSkip = $('btn-ctrl-skip');
  els.btnScreenshot = $('btn-screenshot');
  els.btnVpad = $('btn-vpad');
  els.btnSaveSync = $('btn-save-sync');
  els.btnSaveExport = $('btn-save-export');
  els.btnFullscreen = $('btn-fullscreen');
  els.btnBackLibrary = $('btn-back-library');
  els.btnHudCollapse = $('btn-hud-collapse');

  els.vpadOverlay = $('vpad-overlay');
  els.vpadDpad = $('vpad-dpad');
  els.vpadSkipBtn = $('vpad-skip');
  els.vpadHideHudBtn = $('vpad-hide-hud');

  els.saveModal = $('save-modal');
  els.saveList = $('save-list');
  els.saveEmpty = $('save-empty');
}

function bindEvents() {
  // Language switcher
  for (const btn of document.querySelectorAll('.lang-btn')) {
    btn.addEventListener('click', () => {
      setLang(btn.dataset.lang);
      updateLangButtons();
      applyI18nToDOM();
      applyMobileDropzoneHints();
      renderLibrary();
      if (!els.saveModal.hidden) renderSaveModal();
    });
  }

  // Import triggers
  $('btn-import-folder')?.addEventListener('click', openFolderPicker);
  $('btn-import-zip')?.addEventListener('click', openZipPicker);
  $('drop-btn-folder')?.addEventListener('click', openFolderPicker);
  $('drop-btn-zip')?.addEventListener('click', openZipPicker);

  els.folderInput.addEventListener('change', (e) => {
    if (e.target.files?.length) importFromFileList(e.target.files);
  });
  els.zipInput.addEventListener('change', (e) => {
    const file = e.target.files?.[0];
    if (file) importFromZipFile(file);
  });

  // Drag-and-drop on dropzone & library view
  let dragDepth = 0;
  els.libraryView.addEventListener('dragenter', (e) => {
    e.preventDefault();
    dragDepth += 1;
    els.dropzone.classList.add('is-dragover');
  });
  els.libraryView.addEventListener('dragover', (e) => {
    e.preventDefault();
    if (e.dataTransfer) e.dataTransfer.dropEffect = 'copy';
  });
  els.libraryView.addEventListener('dragleave', (e) => {
    e.preventDefault();
    dragDepth = Math.max(0, dragDepth - 1);
    if (dragDepth === 0) els.dropzone.classList.remove('is-dragover');
  });
  els.libraryView.addEventListener('drop', (e) => {
    dragDepth = 0;
    handleDropEvent(e);
  });

  // Filters & search
  for (const pill of document.querySelectorAll('.filter-pill')) {
    pill.addEventListener('click', () => {
      state.filterEngine = pill.dataset.engine || 'all';
      renderLibrary();
    });
  }
  els.searchInput.addEventListener('input', (e) => {
    state.searchQuery = e.target.value || '';
    renderLibrary();
  });

  // Save Manager modal triggers
  $('btn-open-saves')?.addEventListener('click', () => openSaveModal(null));
  $('btn-refresh-saves')?.addEventListener('click', () => openSaveModal(state.saveModalTargetKey));
  for (const closeEl of document.querySelectorAll('[data-close-saves]')) {
    closeEl.addEventListener('click', closeSaveModal);
  }
  els.saveZipInput.addEventListener('change', async (e) => {
    const file = e.target.files?.[0];
    const saveKey = e.target.dataset.saveKey;
    if (!file || !saveKey) return;
    try {
      const res = await importSaveZipToSlot(saveKey, file);
      showToast(t('toast.saveImported', { count: res.count }));
      await refreshData();
    } catch (err) {
      showToast(t('toast.saveImportFailed', { reason: err?.message || String(err) }), { duration: 4500 });
    }
  });

  // Player HUD controls
  els.btnBackLibrary.addEventListener('click', exitToLibrary);
  els.btnHudCollapse.addEventListener('click', () => updateHudCollapsed(true));
  els.hudRevealBtn.addEventListener('click', () => updateHudCollapsed(false));
  els.btnHudMore?.addEventListener('click', (e) => {
    e.stopPropagation();
    updateHudDrawerOpen(!state.hudDrawerOpen);
  });
  document.addEventListener('pointerdown', (e) => {
    if (!state.hudDrawerOpen) return;
    const target = e.target;
    if (els.hudDrawer?.contains(target) || els.btnHudMore?.contains(target)) return;
    updateHudDrawerOpen(false);
  });

  els.canvas.addEventListener('pointerdown', () => {
    if (state.hudDrawerOpen) updateHudDrawerOpen(false);
    state.activeRuntime?.unlockAudio?.();
    els.canvas.focus();
  });
  els.canvas.addEventListener('contextmenu', (e) => e.preventDefault());

  els.speedSlider.addEventListener('input', (e) => {
    const pct = Number(e.target.value) || 100;
    updateSpeedUi(pct);
    state.activeRuntime?.setSpeed(pct);
  });
  for (const presetBtn of document.querySelectorAll('.speed-preset')) {
    presetBtn.addEventListener('click', () => {
      const pct = Number(presetBtn.dataset.speed) || 100;
      updateSpeedUi(pct);
      state.activeRuntime?.setSpeed(pct);
      showToast(t('toast.speedSet', { pct }), { duration: 1500 });
    });
  }

  const toggleCtrlSkip = () => {
    const next = !state.ctrlSkipOn;
    state.activeRuntime?.setCtrlSkip(next);
    updateCtrlSkipUi(next);
    showToast(t(next ? 'toast.skipOn' : 'toast.skipOff'), { duration: 1500 });
  };
  els.btnCtrlSkip.addEventListener('click', toggleCtrlSkip);
  els.vpadSkipBtn.addEventListener('click', (e) => {
    e.preventDefault();
    toggleCtrlSkip();
  });

  els.btnScreenshot.addEventListener('click', async () => {
    updateHudDrawerOpen(false);
    if (!state.activeRuntime || !state.activeGame) return;
    try {
      const blob = await state.activeRuntime.captureScreenshot();
      const stamp = new Date().toISOString().replace(/[-:T]/g, '').slice(0, 15);
      const name = `${state.activeGame.gameId}-${stamp}.png`;
      triggerDownload(blob, name, 'image/png');
      showToast(t('toast.screenshotSaved', { name }));
    } catch (err) {
      showToast(t('toast.screenshotFailed', { reason: err?.message || String(err) }));
    }
  });

  els.btnVpad.addEventListener('click', () => updateVpadVisible(!state.vpadVisible));
  els.vpadHideHudBtn.addEventListener('click', (e) => {
    e.preventDefault();
    updateHudCollapsed(!state.hudCollapsed);
  });

  els.btnSaveSync.addEventListener('click', async () => {
    if (!state.activeRuntime) return;
    try {
      await state.activeRuntime.syncSaves();
      showToast(t('toast.saveSynced'));
    } catch (err) {
      showToast(t('toast.launchFailed', { reason: err?.message || String(err) }));
    }
  });

  els.btnSaveExport.addEventListener('click', () => {
    updateHudDrawerOpen(false);
    if (!state.activeGame) return;
    handleExportSave(state.activeGame.saveKey, state.activeGame.gameId);
  });

  const getFullscreenElement = () =>
    document.fullscreenElement || document.webkitFullscreenElement || null;

  const syncFullscreenUi = () => {
    const isFs = Boolean(getFullscreenElement());
    els.btnFullscreen.classList.toggle('is-active', isFs);
    els.btnFullscreen.title = t(isFs ? 'player.exitFullscreen' : 'player.fullscreen');
    const label = els.btnFullscreen.querySelector('.hud-drawer-only-label');
    if (label) label.textContent = t(isFs ? 'player.exitFullscreen' : 'player.fullscreen');
  };

  els.btnFullscreen.addEventListener('click', async () => {
    updateHudDrawerOpen(false);
    const reqFs = els.playerView.requestFullscreen || els.playerView.webkitRequestFullscreen;
    const exitFs = document.exitFullscreen || document.webkitExitFullscreen;
    if (typeof reqFs !== 'function') {
      // iPhone Safari fallback: toggle clean immersive HUD collapse
      updateHudCollapsed(true);
      window.scrollTo?.(0, 1);
      showToast(t('player.immersiveHint'), { duration: 2800 });
      return;
    }
    try {
      if (!getFullscreenElement()) {
        await reqFs.call(els.playerView);
        if (isTouchDevice()) {
          screen.orientation?.lock?.('landscape').catch(() => {});
        }
      } else if (typeof exitFs === 'function') {
        await exitFs.call(document);
        screen.orientation?.unlock?.();
      }
    } catch {
      // Fallback gracefully on mobile browsers that deny fullscreen
      if (isTouchDevice()) {
        updateHudCollapsed(true);
        showToast(t('player.immersiveHint'), { duration: 2800 });
      }
    }
  });

  document.addEventListener('fullscreenchange', syncFullscreenUi);
  document.addEventListener('webkitfullscreenchange', syncFullscreenUi);

  // Virtual touch D-pad (8-way thumb-sliding with pointer capture) & action buttons
  state.dpadController = attachDpadController({
    dpadEl: els.vpadDpad,
    buttons: {
      up: $('vpad-up'),
      down: $('vpad-down'),
      left: $('vpad-left'),
      right: $('vpad-right'),
    },
    onInteract: () => state.activeRuntime?.unlockAudio?.(),
    onDirectionChange: (_dir, spec, down) => {
      state.activeRuntime?.sendKey(spec.code, spec.key, spec.keyCode, down);
    },
  });
  state.holdButtonControllers = [
    bindHoldKeyButton($('vpad-confirm'), 'Enter', 'Enter', 13),
    bindHoldKeyButton($('vpad-cancel'), 'Escape', 'Escape', 27, { rightClick: true }),
  ];

  // Viewport height sync (iOS Safari / Android Chrome dynamic address bars) & blur cleanup
  syncViewportHeight();
  window.visualViewport?.addEventListener('resize', syncViewportHeight);
  window.addEventListener('resize', () => {
    syncViewportHeight();
    applyMobileDropzoneHints();
  });
  window.addEventListener('orientationchange', () => setTimeout(syncViewportHeight, 120));
  window.addEventListener('blur', releaseAllVirtualInputs);
  document.addEventListener('visibilitychange', () => {
    if (document.hidden) releaseAllVirtualInputs();
  });

  // Gamepad connect/disconnect notifications
  window.addEventListener('gamepadconnected', (e) => {
    showToast(t('toast.gamepadConnected', { name: e.gamepad?.id || 'Gamepad' }));
  });
  window.addEventListener('gamepaddisconnected', () => {
    showToast(t('toast.gamepadDisconnected'));
  });

  // Escape closes Save Manager modal or mobile HUD drawer
  window.addEventListener('keydown', (e) => {
    if (e.key === 'Escape') {
      if (!els.saveModal.hidden) {
        closeSaveModal();
      } else if (state.hudDrawerOpen) {
        updateHudDrawerOpen(false);
      }
    }
  });
}

async function boot() {
  initDomRefs();
  syncViewportHeight();
  setLang(getLang());
  updateLangButtons();
  applyI18nToDOM();
  applyMobileDropzoneHints();
  bindEvents();
  await refreshData();
}

if (typeof document !== 'undefined') {
  if (document.readyState === 'loading') {
    document.addEventListener('DOMContentLoaded', boot);
  } else {
    boot();
  }
}
