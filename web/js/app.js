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
  closeOpfsWorker,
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
import { launchGameRuntime, clearRuntimeAssetMemoryCache } from './runtime.js';
import {
  attachDpadController,
  detectMobileCapabilities,
} from './touch.js';
import {
  clearAssetCache,
  deleteCustomFont,
  getAssetCacheStats,
  getCustomFont,
  saveCustomFont,
} from './asset_cache.js';
import {
  computeCanvasBackingSize,
  computeCanvasDisplaySize,
  DEFAULT_AUDIO_MIXER,
  DEFAULT_DISPLAY_PREFS,
  DEFAULT_UI_SCALE,
  formatPlayerTitle,
  getModifierSpec,
  loadPlayerPrefs,
  MIXER_MUTE_MASTER,
  normalizePlayerPrefs,
  savePlayerPrefs,
  translateModifierLabel,
  UPSCALER_MODES,
} from './modifiers.js';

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
  launching: false,
  launchToken: 0,
  prefs: loadPlayerPrefs(),
  prefsSaveTimer: null,
  upscalerSelectLang: null,
  hudCollapsed: false,
  hudDrawerOpen: false,
  vpadVisible: false,
  ctrlSkipOn: false,
  saveModalTargetKey: null,
  panelActiveTab: 'audio',
  qsSlots: [],
  qsBusy: false,
  qsThumbUrls: [],
  qsConfirmDeleteSlot: null,
  modConfirmActionKey: null,
  modConfirmRestart: false,
  modConfirmRestartTimer: null,
  modConfirmClose: false,
  modConfirmCloseTimer: null,
  editingGameId: null,
  editingGameFontInfo: null,
  confirmDeleteGameId: null,
  confirmDeleteSaveKey: null,
  toastTimer: null,
  gamepadRaf: 0,
  gamepadPrev: new Map(),
  dpadController: null,
  holdButtonControllers: [],
  canvasResizeObserver: null,
  canvasMutationObserver: null,
  lastDisplayBackingW: 0,
  lastDisplayBackingH: 0,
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
async function refreshStorageInfo() {
  if (!els.storageInfo) return;
  let shown = false;
  if (typeof navigator !== 'undefined' && typeof navigator.storage?.estimate === 'function') {
    try {
      const est = await navigator.storage.estimate();
      if (est && typeof est.usage === 'number' && typeof est.quota === 'number' && est.quota > 0) {
        els.storageQuotaText.textContent = t('privacy.storage', {
          used: formatBytes(est.usage),
          quota: formatBytes(est.quota),
        });
        els.storageQuotaText.hidden = false;
        shown = true;
      }
    } catch {
      // ignore
    }
  }
  const cacheStats = await getAssetCacheStats().catch(() => ({ count: 0, totalBytes: 0 }));
  if (cacheStats.totalBytes > 0) {
    els.storageCacheText.textContent = t('privacy.cacheSize', { size: formatBytes(cacheStats.totalBytes) });
    els.storageCacheText.hidden = false;
    els.btnClearCache.hidden = false;
    shown = true;
  } else {
    els.storageCacheText.hidden = true;
    els.btnClearCache.hidden = true;
  }
  els.storageInfo.hidden = !shown;
}

async function refreshLibrary() {
  state.games = await listLibraryGames().catch(() => []);
  renderLibrary();
  refreshStorageInfo();
  if (!els.saveModal.hidden) {
    renderSaveModal();
  }
}

async function refreshSaves() {
  state.saveSlots = await listAllSaveSlots().catch(() => []);
  renderLibrary();
  refreshStorageInfo();
  if (!els.saveModal.hidden) {
    renderSaveModal();
  }
}

async function refreshData() {
  const [games, saveSlots] = await Promise.all([
    listLibraryGames().catch(() => []),
    listAllSaveSlots().catch(() => []),
  ]);
  state.games = games;
  state.saveSlots = saveSlots;
  renderLibrary();
  refreshStorageInfo();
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
    if (game.encoding && game.encoding !== 'auto') {
      metaParts.push(t('card.encodingTag', { enc: game.encoding.toUpperCase() }));
    }
    if (game.customFontName) {
      metaParts.push(t('card.customFont'));
    }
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

    const settingsBtn = document.createElement('button');
    settingsBtn.type = 'button';
    settingsBtn.className = 'btn btn-ghost btn-card-icon';
    settingsBtn.title = t('card.settings');
    settingsBtn.setAttribute('aria-label', t('card.settings'));
    settingsBtn.textContent = '⚙';
    settingsBtn.addEventListener('click', () => openGameSettingsModal(game));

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
      await deleteCustomFont(game.id).catch(() => {});
      await removeLibraryGame(game.id);
      showToast(t('toast.removed', { title: game.title }));
      await refreshLibrary();
    });

    actions.append(playBtn, settingsBtn, savesBtn, removeBtn);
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
    await refreshLibrary();
  } catch (err) {
    if (err?.name === 'AbortError') {
      hideToast();
      return;
    }
    showToast(t('toast.importFailed', { reason: err?.message || String(err) }), { duration: 4500 });
  }
}

async function persistExtractedFiles(detected, items, sourceLabel) {
  let useOpfs = isOpfsSupported();
  const existingGames = await listLibraryGames().catch(() => state.games);
  let stagedOpfsDirName = useOpfs
    ? `${detected.engine}-${detected.gameId}-${Date.now().toString(36)}-${Math.random().toString(36).slice(2, 8)}`
    : null;
  let totalBytes = 0;

  if (useOpfs) {
    try {
      const opfsDir = await getOpfsGameDir(stagedOpfsDirName, true);
      const dirCache = new Map();
      const OPFS_SMALL_FILE_LIMIT = 4 * 1024 * 1024; // 4 MiB
      const OPFS_SMALL_CONCURRENCY = 4;
      const smallItems = [];
      const largeItems = [];
      for (const item of items) {
        if ((item.size || 0) < OPFS_SMALL_FILE_LIMIT) {
          smallItems.push(item);
        } else {
          largeItems.push(item);
        }
      }

      let doneCount = 0;
      let lastToastAt = 0;
      const reportProgress = (force = false) => {
        const now = Date.now();
        if (force || doneCount === 1 || doneCount === items.length || now - lastToastAt >= 80) {
          lastToastAt = now;
          showToast(
            t('toast.extracting', { name: sourceLabel, done: doneCount, total: items.length }),
            { persist: true },
          );
        }
      };

      const writeOne = async (item) => {
        const streamOrBlob = typeof item.getStream === 'function' ? await item.getStream() : item.file;
        await writeFileToOpfs(opfsDir, item.relPath, streamOrBlob, { dirCache });
        totalBytes += item.size || 0;
        doneCount += 1;
        reportProgress();
      };

      if (smallItems.length > 0) {
        let cursor = 0;
        let firstError = null;
        const workerCount = Math.min(OPFS_SMALL_CONCURRENCY, smallItems.length);
        await Promise.all(
          Array.from({ length: workerCount }, async () => {
            while (!firstError && cursor < smallItems.length) {
              const item = smallItems[cursor++];
              try {
                await writeOne(item);
              } catch (err) {
                if (!firstError) firstError = err;
                return;
              }
            }
          }),
        );
        if (firstError) throw firstError;
      }
      for (const item of largeItems) {
        await writeOne(item);
      }
    } catch (opfsErr) {
      if (stagedOpfsDirName) {
        await deleteOpfsGame(stagedOpfsDirName).catch(() => {});
      }
      if (opfsErr?.name === 'AbortError') {
        throw opfsErr;
      }
      // Gracefully fall back to session storage if OPFS is restricted or unsupported
      // (e.g. Safari Private Browsing or missing createWritable/createSyncAccessHandle).
      useOpfs = false;
      stagedOpfsDirName = null;
      totalBytes = 0;
    } finally {
      closeOpfsWorker();
    }
  }

  const id = makeUniqueId(detected.engine, detected.gameId, useOpfs ? 'opfs' : 'session');
  const existingRecord = existingGames.find((g) => g.id === id) || null;
  const previousOpfsDir = useOpfs ? existingRecord?.opfsDirName || null : null;
  const sessionMap = useOpfs ? null : new Map();

  let record = null;
  try {
    if (!useOpfs) {
      showToast(t('toast.opfsFallback'), { duration: 4000 });
      for (let i = 0; i < items.length; i++) {
        const item = items[i];
        if (i === 0 || (i + 1) % 8 === 0 || i === items.length - 1) {
          showToast(
            t('toast.extracting', { name: sourceLabel, done: i + 1, total: items.length }),
            { persist: true },
          );
        }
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
  await refreshLibrary();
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
    if (err?.code === 'ZIP_ENCRYPTED') {
      showToast(t('toast.zipEncrypted'), { duration: 5000 });
      return;
    }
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
    if (err?.code === 'ZIP_ENCRYPTED') {
      showToast(t('toast.zipEncrypted'), { duration: 5000 });
      return;
    }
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
  if (state.activeRuntime || state.launching) return;

  const dt = event.dataTransfer;
  if (!dt) return;

  // Snapshot ALL DataTransfer data synchronously before the first `await`, because
  // browsers clear DataTransfer items/files once the drop event turn completes.
  const items = Array.from(dt.items || []);
  const droppedFiles = Array.from(dt.files || []);
  const webkitEntries = items
    .map((item) => (typeof item.webkitGetAsEntry === 'function' ? item.webkitGetAsEntry() : null))
    .filter(Boolean);
  const fsHandlePromise =
    items.length === 1 && typeof items[0].getAsFileSystemHandle === 'function'
      ? items[0].getAsFileSystemHandle().catch(() => null)
      : null;

  // Prefer File System Access handle for zero-copy folders on Chromium/Edge
  if (fsHandlePromise) {
    try {
      const handle = await fsHandlePromise;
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
      // Fall through to pre-snapshotted webkitEntries / droppedFiles
    }
  }

  // Try pre-snapshotted webkitGetAsEntry for dropped folder(s) on Safari / Firefox
  if (webkitEntries.some((e) => e.isDirectory)) {
    const collected = [];
    for (const entry of webkitEntries) {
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
    await importFromFileList(collected, webkitEntries[0].name);
    return;
  }

  if (droppedFiles.length > 0) {
    await importFromFileList(droppedFiles);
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
function setPlayerLoading(visible, message = '', progressPct = null) {
  els.playerLoading.hidden = !visible;
  if (message) els.playerLoadingText.textContent = message;
  if (els.playerLoadingProgress && els.playerLoadingBar) {
    if (visible && typeof progressPct === 'number' && progressPct >= 0) {
      els.playerLoadingProgress.hidden = false;
      els.playerLoadingBar.style.width = `${Math.max(0, Math.min(100, progressPct))}%`;
    } else {
      els.playerLoadingProgress.hidden = true;
      els.playerLoadingBar.style.width = '0%';
    }
  }
}

function fitCanvasToStage() {
  if (!els.canvas || !els.playerStage || els.playerView.hidden) return;
  const stageRect = els.playerStage.getBoundingClientRect();
  const logical = state.activeRuntime?.getLogicalSize?.();
  const cw = logical?.width || els.canvas.width || 0;
  const ch = logical?.height || els.canvas.height || 0;
  if (!stageRect.width || !stageRect.height || cw <= 0 || ch <= 0) return;
  const fitted = computeCanvasDisplaySize(
    stageRect.width,
    stageRect.height,
    cw,
    ch,
    state.prefs.display.scaleMode,
  );
  const nextStyleW = `${fitted.width}px`;
  const nextStyleH = `${fitted.height}px`;
  if (els.canvas.style.width !== nextStyleW) els.canvas.style.width = nextStyleW;
  if (els.canvas.style.height !== nextStyleH) els.canvas.style.height = nextStyleH;
  els.canvas.classList.toggle('is-pixelated', Boolean(state.prefs.display.pixelArt));

  if (state.activeRuntime?.supportsHiDpiDisplay?.()) {
    const mobileCaps = detectMobileCapabilities();
    const isMobileGpu = mobileCaps.coarsePointer || mobileCaps.isPortraitMobile || mobileCaps.isCompactLandscape;
    const backing = computeCanvasBackingSize(
      fitted.width,
      fitted.height,
      cw,
      ch,
      window.devicePixelRatio || 1,
      {
        pixelArt: state.prefs.display.pixelArt,
        upscalerMode: state.prefs.display.upscalerMode,
        mobile: isMobileGpu,
      },
    );
    if (backing.width !== state.lastDisplayBackingW || backing.height !== state.lastDisplayBackingH) {
      state.lastDisplayBackingW = backing.width;
      state.lastDisplayBackingH = backing.height;
      state.activeRuntime.setDisplaySize(backing.width, backing.height);
    }
  }
}

function startCanvasFitObservers() {
  stopCanvasFitObservers();
  if (typeof ResizeObserver === 'function' && els.playerStage) {
    state.canvasResizeObserver = new ResizeObserver(() => fitCanvasToStage());
    state.canvasResizeObserver.observe(els.playerStage);
  }
  if (typeof MutationObserver === 'function' && els.canvas) {
    state.canvasMutationObserver = new MutationObserver(() => fitCanvasToStage());
    state.canvasMutationObserver.observe(els.canvas, { attributes: true, attributeFilter: ['width', 'height'] });
  }
  fitCanvasToStage();
}

function stopCanvasFitObservers() {
  state.canvasResizeObserver?.disconnect();
  state.canvasResizeObserver = null;
  state.canvasMutationObserver?.disconnect();
  state.canvasMutationObserver = null;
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
  requestAnimationFrame(fitCanvasToStage);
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
  requestAnimationFrame(fitCanvasToStage);
}

function updateMixerHudBadge() {
  const muted = (state.prefs.audioMixer.muteMask & MIXER_MUTE_MASTER) !== 0;
  els.btnMixer?.classList.toggle('is-active', muted);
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
  if (state.activeRuntime || state.launching) return;
  state.launching = true;
  const myToken = ++state.launchToken;
  const isCancelled = () => myToken !== state.launchToken;

  try {
    let fileMap;
    try {
      fileMap = await resolveGameFiles(game);
    } catch (err) {
      if (isCancelled()) return;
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
    if (isCancelled()) return;

    // Switch to Player View
    state.activeGame = game;
    els.libraryView.hidden = true;
    els.playerView.hidden = false;
    const cleanInitialTitle = formatPlayerTitle(game.title, game.gameId);
    els.playerTitle.textContent = cleanInitialTitle;
    els.playerTitle.title = cleanInitialTitle;
    els.playerEngineBadge.textContent = engineDisplayName(game.engine);
    els.playerEngineBadge.className = `badge badge-engine badge-${game.engine}`;
    updateSpeedUi(100);
    updateCtrlSkipUi(false);
    updateMixerHudBadge();
    updateHudDrawerOpen(false);
    if (els.btnQuickSave) els.btnQuickSave.hidden = game.engine !== 'xsystem4';
    const mobileCaps = detectMobileCapabilities();
    const isMobileGpu = mobileCaps.coarsePointer || mobileCaps.isPortraitMobile || mobileCaps.isCompactLandscape;
    updateHudCollapsed(mobileCaps.isTouch && mobileCaps.isCompactLandscape);
    updateVpadVisible(mobileCaps.isTouch);
    syncViewportHeight();
    state.lastDisplayBackingW = 0;
    state.lastDisplayBackingH = 0;
    startCanvasFitObservers();
    setPlayerLoading(true, t('player.loading'));

    // Update lastPlayedAt asynchronously
    saveLibraryGame({ ...game, lastPlayedAt: Date.now() }).catch(() => {});

    // Load optional per-game custom font if configured
    const customFontRow = game.customFontName ? await getCustomFont(game.id).catch(() => null) : null;
    if (isCancelled()) {
      stopCanvasFitObservers();
      setPlayerLoading(false);
      els.playerView.hidden = true;
      els.libraryView.hidden = false;
      state.activeGame = null;
      return;
    }

    // Compute initial physical HiDPI drawing-buffer target for System 4 fit mode
    // (capped at DPR <= 2 and 2560px desktop / 1920px mobile to avoid wasteful fillrate)
    const initialStageRect = els.playerStage?.getBoundingClientRect?.();
    const initDpr = Math.max(1, Math.min(2, Number(window.devicePixelRatio) || 1));
    const initMaxDim = isMobileGpu ? 1920 : 2560;
    const initCssPixelArt =
      Boolean(state.prefs.display.pixelArt) &&
      (!state.prefs.display.upscalerMode || state.prefs.display.upscalerMode === 'default');
    let initialDisplaySize = null;
    if (
      game.engine === 'xsystem4' &&
      state.prefs.display.scaleMode === 'fit' &&
      !initCssPixelArt &&
      initialStageRect &&
      initialStageRect.width > 0 &&
      initialStageRect.height > 0
    ) {
      const rawW = Math.max(1, Math.round(initialStageRect.width * initDpr));
      const rawH = Math.max(1, Math.round(initialStageRect.height * initDpr));
      const clampScale = Math.min(1, initMaxDim / Math.max(rawW, rawH));
      initialDisplaySize = {
        width: Math.max(1, Math.round(rawW * clampScale)),
        height: Math.max(1, Math.round(rawH * clampScale)),
      };
    }

    try {
      const runtime = await launchGameRuntime({
        game,
        fileMap,
        canvas: els.canvas,
        shouldAbort: isCancelled,
        launchOptions: {
          encoding: game.encoding || 'auto',
          customFontBytes: customFontRow?.bytes || null,
          audioMixer: state.prefs.audioMixer,
          upscaler: {
            mode: state.prefs.display.upscalerMode,
            strength: state.prefs.display.upscalerStrength,
            vibrance: state.prefs.display.upscalerVibrance,
            gamma: state.prefs.display.upscalerGamma,
          },
          uiScale: state.prefs.uiScale,
          initialDisplaySize,
        },
        onStatus: (stage, vars) => {
          if (isCancelled()) return;
          if (stage === 'loadingEngine') {
            setPlayerLoading(true, t('player.loadingEngine', { engine: engineDisplayName(game.engine) }));
          } else if (stage === 'loadingAssets') {
            if (vars && vars.total > 0 && vars.percent >= 0) {
              setPlayerLoading(
                true,
                t('player.loadingAssetsProgress', {
                  loaded: formatBytes(vars.loaded),
                  total: formatBytes(vars.total),
                  pct: vars.percent,
                }),
                vars.percent,
              );
            } else if (vars && vars.loaded > 0) {
              setPlayerLoading(true, t('player.loadingAssetsBytes', { loaded: formatBytes(vars.loaded) }));
            } else {
              setPlayerLoading(true, t('player.loadingAssets'));
            }
          } else if (stage === 'syncingSaves') {
            setPlayerLoading(true, t('player.syncingSaves'));
          } else if (stage === 'mountingGame') {
            setPlayerLoading(true, t('player.mountingGame', { count: vars?.count ?? fileMap.size }));
          } else if (stage === 'starting') {
            setPlayerLoading(true, t('player.starting', { title: cleanInitialTitle }));
            setTimeout(() => {
              if (isCancelled()) return;
              setPlayerLoading(false);
              fitCanvasToStage();
            }, 650);
          }
        },
        onTitleChange: (newTitle) => {
          if (isCancelled()) return;
          const cleaned = formatPlayerTitle(newTitle, cleanInitialTitle);
          if (cleaned) {
            els.playerTitle.textContent = cleaned;
            els.playerTitle.title = cleaned;
            document.title = `${cleaned} — AliceHub`;
          }
        },
        onWindowSizeChanged: () => {
          if (isCancelled()) return;
          fitCanvasToStage();
        },
        onSkipStateChange: (_enabled, activated) => {
          if (isCancelled()) return;
          updateCtrlSkipUi(activated);
        },
        onSyncComplete: () => {
          // Subtle indicator via button pulse without noisy toast on auto-sync
          els.btnSaveSync.classList.add('is-synced');
          setTimeout(() => els.btnSaveSync.classList.remove('is-synced'), 900);
        },
        onContextLost: () => {
          if (isCancelled()) return;
          showToast(t('toast.webglContextLost'), { persist: true });
        },
        onContextRestored: () => {
          if (isCancelled()) return;
          showToast(t('toast.webglContextRestored'), { duration: 3000 });
          requestAnimationFrame(fitCanvasToStage);
        },
        onExit: (code) => {
          if (isCancelled()) return;
          showToast(t('toast.gameExited', { code: code ?? 0 }));
        },
      });

      if (isCancelled()) {
        // User exited right after WASM entered callMain(); reload cleanly so no ghost runtime leaks
        await runtime.stop({ reload: true });
        return;
      }

      state.activeRuntime = runtime;
      if (els.btnQuickSave) els.btnQuickSave.hidden = !runtime.supportsQuickSave();
      setPlayerLoading(false);
      fitCanvasToStage();
      setTimeout(() => {
        if (!isCancelled()) fitCanvasToStage();
      }, 250);
      els.canvas.focus();
      startGamepadPolling();
    } catch (err) {
      if (err?.code === 'LAUNCH_ABORTED' || isCancelled()) {
        return;
      }
      stopCanvasFitObservers();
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
  } finally {
    if (myToken === state.launchToken) {
      state.launching = false;
    }
  }
}

async function exitToLibrary() {
  state.launchToken += 1;
  state.launching = false;
  flushPersistPrefs();
  closePanelModal();
  stopGamepadPolling();
  stopCanvasFitObservers();
  setPlayerLoading(false);
  state.lastDisplayBackingW = 0;
  state.lastDisplayBackingH = 0;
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

function bindHoldKeyButton(btn, code, key, keyCode, { rightClick = false, minHoldMs = 45 } = {}) {
  if (!btn) return { release() {} };
  let activePointerId = null;
  let pressedAt = 0;
  let pendingReleaseTimer = null;

  const down = (e) => {
    e.preventDefault();
    state.activeRuntime?.unlockAudio?.();
    if (activePointerId !== null) return;
    if (pendingReleaseTimer) {
      clearTimeout(pendingReleaseTimer);
      pendingReleaseTimer = null;
    }
    activePointerId = e.pointerId;
    pressedAt = Date.now();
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
    const elapsed = Date.now() - pressedAt;
    const delay = e === null ? 0 : Math.max(0, minHoldMs - elapsed);
    if (delay > 0) {
      pendingReleaseTimer = setTimeout(() => {
        pendingReleaseTimer = null;
        state.activeRuntime?.sendKey(code, key, keyCode, false);
      }, delay);
    } else {
      state.activeRuntime?.sendKey(code, key, keyCode, false);
    }
  };
  btn.addEventListener('pointerdown', down);
  btn.addEventListener('pointerup', release);
  btn.addEventListener('pointercancel', release);
  btn.addEventListener('lostpointercapture', release);
  return {
    release: () => {
      if (pendingReleaseTimer) {
        clearTimeout(pendingReleaseTimer);
        pendingReleaseTimer = null;
        state.activeRuntime?.sendKey(code, key, keyCode, false);
      }
      release(null);
    },
  };
}

/* ==========================================================================
   HTML5 Gamepad API Polling (Event-driven RAF + Disconnect Key Release)
   ========================================================================== */
const GAMEPAD_KEY_MAP = Object.freeze([
  ['up', 'ArrowUp', 'ArrowUp', 38],
  ['down', 'ArrowDown', 'ArrowDown', 40],
  ['left', 'ArrowLeft', 'ArrowLeft', 37],
  ['right', 'ArrowRight', 'ArrowRight', 39],
  ['a', 'Enter', 'Enter', 13],
  ['b', 'Escape', 'Escape', 27],
  ['x', 'Space', ' ', 32],
  ['start', 'Escape', 'Escape', 27],
]);

function hasConnectedGamepad() {
  if (typeof navigator === 'undefined' || typeof navigator.getGamepads !== 'function') return false;
  const pads = navigator.getGamepads() || [];
  for (const pad of pads) {
    if (pad && pad.connected) return true;
  }
  return false;
}

function releaseGamepadState(padIndex) {
  const prev = state.gamepadPrev.get(padIndex);
  if (!prev) return;
  for (const [field, code, key, keyCode] of GAMEPAD_KEY_MAP) {
    if (prev[field]) {
      state.activeRuntime?.sendKey(code, key, keyCode, false);
      prev[field] = false;
    }
  }
  if (prev.rb) {
    state.activeRuntime?.setCtrlSkip(false);
    updateCtrlSkipUi(false);
    prev.rb = false;
  }
  state.gamepadPrev.delete(padIndex);
}

function startGamepadPolling() {
  if (!state.activeRuntime || !hasConnectedGamepad()) return;
  if (state.gamepadRaf) return;
  const DEADZONE = 0.35;

  function poll() {
    if (!state.activeRuntime) {
      state.gamepadRaf = 0;
      return;
    }
    const pads = navigator.getGamepads ? navigator.getGamepads() : [];
    const activeIndices = new Set();
    for (const pad of pads) {
      if (!pad || !pad.connected) continue;
      activeIndices.add(pad.index);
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

    // Release any gamepad that disappeared without firing gamepaddisconnected
    for (const idx of Array.from(state.gamepadPrev.keys())) {
      if (!activeIndices.has(idx)) {
        releaseGamepadState(idx);
      }
    }

    if (activeIndices.size === 0) {
      state.gamepadRaf = 0;
      return;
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
  for (const idx of Array.from(state.gamepadPrev.keys())) {
    releaseGamepadState(idx);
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
      await refreshSaves();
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
   Game Control Panel Modal (Audio Mixer / Quick Save / Display / Modifier / Shortcuts)
   ========================================================================== */
function revokeQuickSaveThumbUrls() {
  for (const url of state.qsThumbUrls) {
    try {
      URL.revokeObjectURL(url);
    } catch {
      // ignore
    }
  }
  state.qsThumbUrls.length = 0;
}

function clearModifierConfirmTimers() {
  if (state.modConfirmRestartTimer) {
    clearTimeout(state.modConfirmRestartTimer);
    state.modConfirmRestartTimer = null;
  }
  if (state.modConfirmCloseTimer) {
    clearTimeout(state.modConfirmCloseTimer);
    state.modConfirmCloseTimer = null;
  }
}

function openPanelModal(tab = 'audio') {
  updateHudDrawerOpen(false);
  clearModifierConfirmTimers();
  state.panelActiveTab = tab;
  state.qsConfirmDeleteSlot = null;
  state.modConfirmActionKey = null;
  state.modConfirmRestart = false;
  state.modConfirmClose = false;
  els.panelModal.hidden = false;
  selectPanelTab(tab);
}

function schedulePersistPrefs() {
  if (state.prefsSaveTimer !== null) {
    clearTimeout(state.prefsSaveTimer);
  }
  state.prefsSaveTimer = setTimeout(() => {
    state.prefsSaveTimer = null;
    state.prefs = savePlayerPrefs(state.prefs);
  }, 250);
}

function flushPersistPrefs() {
  if (state.prefsSaveTimer !== null) {
    clearTimeout(state.prefsSaveTimer);
    state.prefsSaveTimer = null;
    state.prefs = savePlayerPrefs(state.prefs);
  }
}

function closePanelModal() {
  if (!els.panelModal || els.panelModal.hidden) return;
  flushPersistPrefs();
  els.panelModal.hidden = true;
  clearModifierConfirmTimers();
  state.qsConfirmDeleteSlot = null;
  state.modConfirmActionKey = null;
  state.modConfirmRestart = false;
  state.modConfirmClose = false;
  revokeQuickSaveThumbUrls();
  els.canvas?.focus?.();
}

function selectPanelTab(tab) {
  state.panelActiveTab = tab;
  const supportsQs = Boolean(state.activeRuntime?.supportsQuickSave?.());
  if (els.tabBtnQuickSave) els.tabBtnQuickSave.hidden = !supportsQs;

  for (const btn of document.querySelectorAll('[data-panel-tab]')) {
    btn.classList.toggle('is-active', btn.dataset.panelTab === tab);
  }
  for (const paneId of ['audio', 'quicksave', 'display', 'modifier', 'shortcuts']) {
    const pane = $(`panel-tab-${paneId}`);
    if (pane) pane.hidden = paneId !== tab;
  }

  if (tab === 'audio') renderMixerTab();
  else if (tab === 'quicksave') renderQuickSaveTab();
  else if (tab === 'display') renderDisplayTab();
  else if (tab === 'modifier') renderModifierTab();
}

function applyAndPersistAudioMixer(next, { deferPersist = false } = {}) {
  if (deferPersist) {
    state.prefs = normalizePlayerPrefs({ ...state.prefs, audioMixer: { ...state.prefs.audioMixer, ...next } });
    schedulePersistPrefs();
  } else {
    flushPersistPrefs();
    state.prefs = savePlayerPrefs({ ...state.prefs, audioMixer: { ...state.prefs.audioMixer, ...next } });
  }
  state.activeRuntime?.setAudioMixer?.(state.prefs.audioMixer);
  updateMixerHudBadge();
  if (!deferPersist) {
    renderMixerTab();
  }
}

function renderMixerTab() {
  const m = state.prefs.audioMixer;
  const rtState = state.activeRuntime?.getAudioMixer?.();
  const hasVoice = rtState ? Boolean(rtState.hasVoice !== false && state.activeGame?.engine !== 'system3') : true;
  if (els.mixerVoiceRow) els.mixerVoiceRow.hidden = !hasVoice;

  const rows = [
    ['master', 1],
    ['bgm', 2],
    ['se', 4],
    ['voice', 8],
  ];
  for (const [key, bit] of rows) {
    const slider = $(`mixer-${key}`);
    const valEl = $(`mixer-${key}-val`);
    const muteBtn = $(`mixer-mute-${key}`);
    if (slider) slider.value = String(m[key]);
    if (valEl) valEl.textContent = `${m[key]}%`;
    if (muteBtn) {
      const muted = (m.muteMask & bit) !== 0;
      muteBtn.classList.toggle('is-muted', muted);
      muteBtn.textContent = t(muted ? 'mixer.unmute' : 'mixer.mute');
    }
  }
}

function renderQuickSaveTab() {
  revokeQuickSaveThumbUrls();
  const rt = state.activeRuntime;
  const supported = Boolean(rt?.supportsQuickSave?.());
  els.qsUnsupported.hidden = supported;
  els.qsSubtitle.hidden = !supported;
  els.qsGrid.innerHTML = '';
  if (!supported) return;

  const data = rt.quicksaveList();
  const slots = Array.isArray(data?.slots) ? data.slots : [];
  state.qsSlots = slots;

  for (let idx = 1; idx <= 10; idx++) {
    const slot = slots.find((s) => s.slot === idx) || { slot: idx, exists: false };
    const card = document.createElement('div');
    card.className = `qs-card${slot.exists ? ' is-populated' : ''}`;

    const thumbWrap = document.createElement('div');
    thumbWrap.className = 'qs-thumb-wrap';

    const badge = document.createElement('span');
    badge.className = 'qs-slot-badge';
    badge.textContent = t('qs.slot', { slot: idx });
    thumbWrap.appendChild(badge);

    if (slot.exists && slot.thumbnailPath) {
      const blob = rt.readFsBlob(slot.thumbnailPath, 'image/png');
      if (blob) {
        const url = URL.createObjectURL(blob);
        state.qsThumbUrls.push(url);
        const img = document.createElement('img');
        img.className = 'qs-thumb';
        img.src = url;
        img.alt = t('qs.slot', { slot: idx });
        thumbWrap.appendChild(img);
      } else {
        const empty = document.createElement('span');
        empty.className = 'qs-empty-thumb';
        empty.textContent = formatBytes(slot.sizeBytes || 0);
        thumbWrap.appendChild(empty);
      }
    } else {
      const empty = document.createElement('span');
      empty.className = 'qs-empty-thumb';
      empty.textContent = slot.exists ? formatBytes(slot.sizeBytes || 0) : t('qs.empty');
      thumbWrap.appendChild(empty);
    }

    const meta = document.createElement('div');
    meta.className = 'qs-meta';
    if (slot.exists) {
      const parts = [];
      if (slot.timestampMs) parts.push(formatDate(slot.timestampMs));
      if (slot.sizeBytes) parts.push(formatBytes(slot.sizeBytes));
      if (slot.compatible === false) parts.push(t('qs.incompatible'));
      meta.textContent = parts.join(' · ') || t('qs.slot', { slot: idx });
    } else {
      meta.textContent = t('qs.empty');
    }

    const actions = document.createElement('div');
    actions.className = 'qs-actions';

    const saveBtn = document.createElement('button');
    saveBtn.type = 'button';
    saveBtn.className = 'btn btn-primary';
    saveBtn.disabled = state.qsBusy;
    saveBtn.textContent = t('qs.save');
    saveBtn.addEventListener('click', () => handleQuickSaveOp(false, idx));

    const loadBtn = document.createElement('button');
    loadBtn.type = 'button';
    loadBtn.className = 'btn btn-secondary';
    loadBtn.disabled = state.qsBusy || !slot.exists || slot.compatible === false;
    loadBtn.textContent = t('qs.load');
    loadBtn.addEventListener('click', () => handleQuickSaveOp(true, idx));

    const delBtn = document.createElement('button');
    delBtn.type = 'button';
    const armed = state.qsConfirmDeleteSlot === idx;
    delBtn.className = armed ? 'btn btn-danger qs-del-btn' : 'btn btn-ghost btn-remove qs-del-btn';
    delBtn.disabled = state.qsBusy || !slot.exists;
    delBtn.title = t('qs.delete');
    delBtn.setAttribute('aria-label', armed ? t('qs.deleteConfirm') : t('qs.delete'));
    delBtn.textContent = armed ? t('qs.deleteConfirm') : '🗑';
    delBtn.addEventListener('click', () => handleQuickSaveDelete(idx));

    actions.append(saveBtn, loadBtn, delBtn);
    card.append(thumbWrap, meta, actions);
    els.qsGrid.appendChild(card);
  }
}

async function handleQuickSaveOp(isLoad, slot) {
  if (!state.activeRuntime || state.qsBusy) return;
  state.qsBusy = true;
  state.qsConfirmDeleteSlot = null;
  renderQuickSaveTab();
  showToast(t(isLoad ? 'qs.loading' : 'qs.saving', { slot }), { persist: true });
  try {
    const res = isLoad
      ? await state.activeRuntime.quicksaveLoad(slot)
      : await state.activeRuntime.quicksaveSave(slot);
    if (res?.ok) {
      showToast(t(isLoad ? 'qs.loaded' : 'qs.saved', { slot }));
      if (isLoad) {
        closePanelModal();
      }
    } else {
      showToast(t('qs.failed', { reason: res?.error || 'error' }), { duration: 4000 });
    }
  } catch (err) {
    showToast(t('qs.failed', { reason: err?.message || String(err) }), { duration: 4000 });
  } finally {
    state.qsBusy = false;
    if (!els.panelModal.hidden && state.panelActiveTab === 'quicksave') {
      renderQuickSaveTab();
    }
  }
}

async function handleQuickSaveDelete(slot) {
  if (!state.activeRuntime || state.qsBusy) return;
  if (state.qsConfirmDeleteSlot !== slot) {
    state.qsConfirmDeleteSlot = slot;
    renderQuickSaveTab();
    setTimeout(() => {
      if (state.qsConfirmDeleteSlot === slot) {
        state.qsConfirmDeleteSlot = null;
        if (!els.panelModal.hidden && state.panelActiveTab === 'quicksave') {
          renderQuickSaveTab();
        }
      }
    }, 4000);
    return;
  }
  state.qsConfirmDeleteSlot = null;
  state.qsBusy = true;
  try {
    const res = await state.activeRuntime.quicksaveDelete(slot);
    if (res?.ok) {
      showToast(t('qs.deleted', { slot }));
    } else {
      showToast(t('qs.failed', { reason: res?.error || 'delete_failed' }));
    }
  } finally {
    state.qsBusy = false;
    if (!els.panelModal.hidden && state.panelActiveTab === 'quicksave') {
      renderQuickSaveTab();
    }
  }
}

function populateUpscalerSelect(force = false) {
  if (!els.selectUpscaler) return;
  const lang = getLang();
  const cur = state.prefs.display.upscalerMode;
  if (force || els.selectUpscaler.options.length === 0 || state.upscalerSelectLang !== lang) {
    els.selectUpscaler.innerHTML = '';
    for (const mode of UPSCALER_MODES) {
      const opt = document.createElement('option');
      opt.value = mode.id;
      opt.textContent = mode[lang] || mode.en;
      els.selectUpscaler.appendChild(opt);
    }
    state.upscalerSelectLang = lang;
  }
  if (els.selectUpscaler.value !== cur) {
    els.selectUpscaler.value = cur;
  }
}

function applyUpscalerPrefsToRuntime() {
  const d = state.prefs.display;
  if (state.activeRuntime?.supportsUpscaler?.()) {
    state.activeRuntime.setUpscaler({
      mode: d.upscalerMode,
      strength: d.upscalerStrength,
      vibrance: d.upscalerVibrance,
      gamma: d.upscalerGamma,
    });
  }
}

function applyUiScalePrefsToRuntime() {
  const u = state.prefs.uiScale;
  state.activeRuntime?.setUiScale?.(u.fontPct, u.scrollbarPct);
}

function applyDisplayPrefsToRuntime() {
  fitCanvasToStage();
  applyUpscalerPrefsToRuntime();
  applyUiScalePrefsToRuntime();
}

function formatUpscalerReadout(prefKey, value) {
  if (prefKey === 'upscalerStrength') return `${value}%`;
  if (prefKey === 'upscalerVibrance') return value > 0 ? `+${value}` : String(value);
  if (prefKey === 'upscalerGamma') return (value / 100).toFixed(2);
  return String(value);
}

function renderDisplayTab() {
  const d = state.prefs.display;
  const u = state.prefs.uiScale;
  for (const btn of document.querySelectorAll('[data-scale-mode]')) {
    btn.classList.toggle('is-active', btn.dataset.scaleMode === d.scaleMode);
  }
  if (els.togglePixelArt) els.togglePixelArt.checked = Boolean(d.pixelArt);

  const hasUpscaler = Boolean(state.activeRuntime?.supportsUpscaler?.());
  if (els.displayUpscalerGroup) els.displayUpscalerGroup.hidden = !hasUpscaler;
  if (hasUpscaler) {
    populateUpscalerSelect();
    els.upscalerStrength.value = String(d.upscalerStrength);
    els.upscalerStrengthVal.textContent = `${d.upscalerStrength}%`;
    els.upscalerVibrance.value = String(d.upscalerVibrance);
    els.upscalerVibranceVal.textContent = d.upscalerVibrance > 0 ? `+${d.upscalerVibrance}` : String(d.upscalerVibrance);
    els.upscalerGamma.value = String(d.upscalerGamma);
    els.upscalerGammaVal.textContent = (d.upscalerGamma / 100).toFixed(2);
  }

  const uiInfo = state.activeRuntime?.getUiScale?.() || { supported: false, hasScrollbar: false };
  if (els.displayUiScaleGroup) els.displayUiScaleGroup.hidden = !uiInfo.supported;
  if (uiInfo.supported) {
    els.uiscaleFont.value = String(u.fontPct);
    els.uiscaleFontVal.textContent = `${u.fontPct}%`;
    if (els.uiscaleScrollbarRow) els.uiscaleScrollbarRow.hidden = !uiInfo.hasScrollbar;
    if (uiInfo.hasScrollbar) {
      els.uiscaleScrollbar.value = String(u.scrollbarPct);
      els.uiscaleScrollbarVal.textContent = `${u.scrollbarPct}%`;
    }
  }
}

function renderModifierTab() {
  const rt = state.activeRuntime;
  if (!rt) return;

  const canRestart = Boolean(rt.supportsRestart?.());
  if (els.btnModRestart) {
    els.btnModRestart.hidden = !canRestart;
    els.btnModRestart.className = state.modConfirmRestart ? 'btn btn-danger' : 'btn btn-ghost btn-remove';
    els.btnModRestart.textContent = t(state.modConfirmRestart ? 'mod.restartConfirm' : 'mod.restart');
  }
  if (els.btnModClose) {
    els.btnModClose.hidden = false;
    els.btnModClose.className = state.modConfirmClose ? 'btn btn-danger' : 'btn btn-ghost btn-remove';
    els.btnModClose.textContent = t(state.modConfirmClose ? 'mod.closeConfirm' : 'mod.close');
  }
  if (els.btnModSkipMovie) {
    els.btnModSkipMovie.hidden = !rt.isMoviePlaying?.();
  }

  const detectedId = rt.getModifierGame?.() || '';
  const spec = getModifierSpec(rt.engine, detectedId);
  if (!spec) {
    els.modGameLabel.hidden = true;
    els.modUnsupported.hidden = false;
    els.modContent.hidden = true;
    return;
  }

  const lang = getLang();
  els.modGameLabel.hidden = false;
  els.modGameLabel.textContent = t('mod.gameLabel', { game: detectedId });
  els.modUnsupported.hidden = true;
  els.modContent.hidden = false;

  const locks = Array.isArray(spec.locks) ? spec.locks : [];
  const inverted = spec.inverted || 0;
  const currentMask = (rt.getModifierLocks?.(detectedId) || 0) ^ inverted;
  els.modLocksSection.hidden = locks.length === 0;
  els.modLocksList.innerHTML = '';
  for (let bit = 0; bit < locks.length; bit++) {
    const label = document.createElement('label');
    label.className = 'mod-lock-item';
    const span = document.createElement('span');
    span.textContent = translateModifierLabel(locks[bit], lang);
    const input = document.createElement('input');
    input.type = 'checkbox';
    input.className = 'toggle-input';
    input.checked = Boolean(currentMask & (1 << bit));
    input.addEventListener('change', () => {
      const rawMask = rt.getModifierLocks?.(detectedId) || 0;
      const toggled = rawMask ^ (1 << bit);
      rt.setModifierLocks?.(detectedId, toggled);
    });
    label.append(span, input);
    els.modLocksList.appendChild(label);
  }

  const actions = Array.isArray(spec.actions) ? spec.actions : [];
  els.modActionsSection.hidden = actions.length === 0;
  els.modActionsList.innerHTML = '';
  for (let i = 0; i < actions.length; i++) {
    const act = actions[i];
    const key = `${detectedId}:${i}`;
    const btn = document.createElement('button');
    btn.type = 'button';
    const armed = state.modConfirmActionKey === key;
    btn.className = armed ? 'btn btn-danger' : 'btn btn-secondary';
    btn.textContent = armed ? t('mod.confirmAction') : translateModifierLabel(act.label, lang);
    btn.addEventListener('click', () => {
      if (act.confirm && state.modConfirmActionKey !== key) {
        state.modConfirmActionKey = key;
        renderModifierTab();
        setTimeout(() => {
          if (state.modConfirmActionKey === key) {
            state.modConfirmActionKey = null;
            if (!els.panelModal.hidden && state.panelActiveTab === 'modifier') renderModifierTab();
          }
        }, 4000);
        return;
      }
      state.modConfirmActionKey = null;
      rt.applyModifierAction?.(act.payload);
      showToast(t('mod.queued'));
      renderModifierTab();
    });
    els.modActionsList.appendChild(btn);
  }
}

/* ==========================================================================
   Per-Game Launch Settings Modal
   ========================================================================== */
async function openGameSettingsModal(game) {
  state.editingGameId = game.id;
  state.editingGameFontInfo = null;
  els.gameSettingsSub.textContent = `${engineDisplayName(game.engine)} · ${game.gameId}`;
  els.gsTitleInput.value = game.title || '';
  els.gsEncodingGroup.hidden = game.engine === 'system3';
  els.gsEncodingSelect.value = game.encoding || 'auto';

  const fontRow = await getCustomFont(game.id).catch(() => null);
  if (fontRow) {
    state.editingGameFontInfo = { name: fontRow.name, size: fontRow.size };
    els.gsFontStatus.textContent = `${fontRow.name} (${formatBytes(fontRow.size)})`;
    els.btnGsFontClear.hidden = false;
  } else {
    els.gsFontStatus.textContent = t('gameSettings.fontDefault');
    els.btnGsFontClear.hidden = true;
  }
  els.gameSettingsModal.hidden = false;
}

function closeGameSettingsModal() {
  if (!els.gameSettingsModal) return;
  els.gameSettingsModal.hidden = true;
  state.editingGameId = null;
  state.editingGameFontInfo = null;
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
  els.customFontInput = $('custom-font-input');
  els.storageInfo = $('storage-info');
  els.storageQuotaText = $('storage-quota-text');
  els.storageCacheText = $('storage-cache-text');
  els.btnClearCache = $('btn-clear-cache');
  els.searchInput = $('search-input');
  els.libraryCount = $('library-count');
  els.gameGrid = $('game-grid');
  els.emptyState = $('empty-state');
  els.emptyTitle = $('empty-title');
  els.emptyDesc = $('empty-desc');

  els.playerStage = $('player-stage');
  els.canvas = $('canvas');
  els.playerHud = $('player-hud');
  els.hudDrawer = $('hud-drawer');
  els.btnHudMore = $('btn-hud-more');
  els.hudRevealBtn = $('hud-reveal-btn');
  els.playerTitle = $('player-title');
  els.playerEngineBadge = $('player-engine-badge');
  els.playerLoading = $('player-loading');
  els.playerLoadingText = $('player-loading-text');
  els.playerLoadingProgress = $('player-loading-progress');
  els.playerLoadingBar = $('player-loading-bar');
  els.speedSlider = $('speed-slider');
  els.speedValue = $('speed-value');
  els.btnMixer = $('btn-mixer');
  els.btnQuickSave = $('btn-quicksave');
  els.btnPlayerPanel = $('btn-player-panel');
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

  els.panelModal = $('panel-modal');
  els.tabBtnQuickSave = $('tab-btn-quicksave');
  els.mixerVoiceRow = $('mixer-voice-row');
  els.qsSubtitle = $('qs-subtitle');
  els.qsUnsupported = $('qs-unsupported');
  els.qsGrid = $('qs-grid');
  els.togglePixelArt = $('toggle-pixel-art');
  els.displayUpscalerGroup = $('display-upscaler-group');
  els.selectUpscaler = $('select-upscaler');
  els.upscalerStrength = $('upscaler-strength');
  els.upscalerStrengthVal = $('upscaler-strength-val');
  els.upscalerVibrance = $('upscaler-vibrance');
  els.upscalerVibranceVal = $('upscaler-vibrance-val');
  els.upscalerGamma = $('upscaler-gamma');
  els.upscalerGammaVal = $('upscaler-gamma-val');
  els.displayUiScaleGroup = $('display-uiscale-group');
  els.uiscaleFont = $('uiscale-font');
  els.uiscaleFontVal = $('uiscale-font-val');
  els.uiscaleScrollbarRow = $('uiscale-scrollbar-row');
  els.uiscaleScrollbar = $('uiscale-scrollbar');
  els.uiscaleScrollbarVal = $('uiscale-scrollbar-val');
  els.btnModSkipMovie = $('btn-mod-skip-movie');
  els.btnModRestart = $('btn-mod-restart');
  els.btnModClose = $('btn-mod-close');
  els.modGameLabel = $('mod-game-label');
  els.modUnsupported = $('mod-unsupported');
  els.modContent = $('mod-content');
  els.modLocksSection = $('mod-locks-section');
  els.modLocksList = $('mod-locks-list');
  els.modActionsSection = $('mod-actions-section');
  els.modActionsList = $('mod-actions-list');

  els.gameSettingsModal = $('game-settings-modal');
  els.gameSettingsSub = $('game-settings-sub');
  els.gsTitleInput = $('gs-title-input');
  els.gsEncodingGroup = $('gs-encoding-group');
  els.gsEncodingSelect = $('gs-encoding-select');
  els.gsFontStatus = $('gs-font-status');
  els.btnGsFontUpload = $('btn-gs-font-upload');
  els.btnGsFontClear = $('btn-gs-font-clear');
  els.btnGsSave = $('btn-gs-save');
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
      refreshStorageInfo();
      if (!els.saveModal.hidden) renderSaveModal();
      if (!els.panelModal.hidden) selectPanelTab(state.panelActiveTab);
    });
  }

  // Clear static asset cache button
  els.btnClearCache?.addEventListener('click', async () => {
    await clearAssetCache();
    clearRuntimeAssetMemoryCache();
    showToast(t('toast.cacheCleared'));
    await refreshStorageInfo();
  });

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
      await refreshSaves();
    } catch (err) {
      if (err?.code === 'ZIP_ENCRYPTED') {
        showToast(t('toast.zipEncrypted'), { duration: 5000 });
        return;
      }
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
      const stamp = new Date().toISOString().replace(/[-:T.]/g, '').slice(0, 14);
      const name = `${state.activeGame.gameId}-${stamp}.png`;
      triggerDownload(blob, name, 'image/png');
      showToast(t('toast.screenshotSaved', { name }));
    } catch (err) {
      showToast(t('toast.screenshotFailed', { reason: err?.message || String(err) }));
    }
  });

  // Control Panel & Mixer / QuickSave modal triggers
  els.btnMixer?.addEventListener('click', () => openPanelModal('audio'));
  els.btnQuickSave?.addEventListener('click', () => openPanelModal('quicksave'));
  els.btnPlayerPanel?.addEventListener('click', () => openPanelModal('display'));
  for (const closeEl of document.querySelectorAll('[data-close-panel]')) {
    closeEl.addEventListener('click', closePanelModal);
  }
  for (const tabBtn of document.querySelectorAll('[data-panel-tab]')) {
    tabBtn.addEventListener('click', () => selectPanelTab(tabBtn.dataset.panelTab));
  }

  // Audio Mixer sliders & mute toggles
  for (const key of ['master', 'bgm', 'se', 'voice']) {
    const sliderEl = $(`mixer-${key}`);
    const valEl = $(`mixer-${key}-val`);
    sliderEl?.addEventListener('input', (e) => {
      const val = Number(e.target.value) || 0;
      applyAndPersistAudioMixer({ [key]: val }, { deferPersist: true });
      if (valEl) valEl.textContent = `${state.prefs.audioMixer[key]}%`;
    });
    sliderEl?.addEventListener('change', flushPersistPrefs);
  }
  for (const muteBtn of document.querySelectorAll('.mixer-mute-btn')) {
    muteBtn.addEventListener('click', () => {
      const bit = Number(muteBtn.dataset.muteBit) || 0;
      const nextMask = state.prefs.audioMixer.muteMask ^ bit;
      applyAndPersistAudioMixer({ muteMask: nextMask });
    });
  }
  $('btn-mixer-reset')?.addEventListener('click', () => {
    applyAndPersistAudioMixer({ ...DEFAULT_AUDIO_MIXER });
  });

  // Display, Upscaler & Font Scale controls (decoupled per subsystem; no <select> DOM wipe on drag)
  for (const seg of document.querySelectorAll('[data-scale-mode]')) {
    seg.addEventListener('click', () => {
      flushPersistPrefs();
      state.prefs = savePlayerPrefs({
        ...state.prefs,
        display: { ...state.prefs.display, scaleMode: seg.dataset.scaleMode },
      });
      for (const btn of document.querySelectorAll('[data-scale-mode]')) {
        btn.classList.toggle('is-active', btn.dataset.scaleMode === state.prefs.display.scaleMode);
      }
      fitCanvasToStage();
    });
  }
  els.togglePixelArt?.addEventListener('change', (e) => {
    flushPersistPrefs();
    state.prefs = savePlayerPrefs({
      ...state.prefs,
      display: { ...state.prefs.display, pixelArt: Boolean(e.target.checked) },
    });
    fitCanvasToStage();
  });
  els.selectUpscaler?.addEventListener('change', (e) => {
    flushPersistPrefs();
    state.prefs = savePlayerPrefs({
      ...state.prefs,
      display: { ...state.prefs.display, upscalerMode: e.target.value || 'default' },
    });
    fitCanvasToStage();
    applyUpscalerPrefsToRuntime();
  });
  for (const [elKey, valKey, prefKey] of [
    ['upscalerStrength', 'upscalerStrengthVal', 'upscalerStrength'],
    ['upscalerVibrance', 'upscalerVibranceVal', 'upscalerVibrance'],
    ['upscalerGamma', 'upscalerGammaVal', 'upscalerGamma'],
  ]) {
    els[elKey]?.addEventListener('input', (e) => {
      state.prefs = normalizePlayerPrefs({
        ...state.prefs,
        display: { ...state.prefs.display, [prefKey]: Number(e.target.value) },
      });
      if (els[valKey]) {
        els[valKey].textContent = formatUpscalerReadout(prefKey, state.prefs.display[prefKey]);
      }
      schedulePersistPrefs();
      applyUpscalerPrefsToRuntime();
    });
    els[elKey]?.addEventListener('change', flushPersistPrefs);
  }
  els.uiscaleFont?.addEventListener('input', (e) => {
    state.prefs = normalizePlayerPrefs({
      ...state.prefs,
      uiScale: { ...state.prefs.uiScale, fontPct: Number(e.target.value) || 100 },
    });
    if (els.uiscaleFontVal) els.uiscaleFontVal.textContent = `${state.prefs.uiScale.fontPct}%`;
    schedulePersistPrefs();
    applyUiScalePrefsToRuntime();
  });
  els.uiscaleFont?.addEventListener('change', flushPersistPrefs);
  els.uiscaleScrollbar?.addEventListener('input', (e) => {
    state.prefs = normalizePlayerPrefs({
      ...state.prefs,
      uiScale: { ...state.prefs.uiScale, scrollbarPct: Number(e.target.value) || 100 },
    });
    if (els.uiscaleScrollbarVal) els.uiscaleScrollbarVal.textContent = `${state.prefs.uiScale.scrollbarPct}%`;
    schedulePersistPrefs();
    applyUiScalePrefsToRuntime();
  });
  els.uiscaleScrollbar?.addEventListener('change', flushPersistPrefs);
  $('btn-display-reset')?.addEventListener('click', () => {
    flushPersistPrefs();
    state.prefs = savePlayerPrefs({
      ...state.prefs,
      display: { ...DEFAULT_DISPLAY_PREFS },
      uiScale: { ...DEFAULT_UI_SCALE },
    });
    applyDisplayPrefsToRuntime();
    renderDisplayTab();
  });

  // Modifier utility buttons (Skip Movie & Restart Game)
  els.btnModSkipMovie?.addEventListener('click', () => {
    const ok = state.activeRuntime?.skipMovie?.();
    showToast(t(ok ? 'mod.movieSkipped' : 'mod.noMovie'));
    if (ok) closePanelModal();
  });
  els.btnModRestart?.addEventListener('click', () => {
    if (!state.activeRuntime) return;
    if (!state.modConfirmRestart) {
      if (state.modConfirmRestartTimer) {
        clearTimeout(state.modConfirmRestartTimer);
        state.modConfirmRestartTimer = null;
      }
      state.modConfirmRestart = true;
      renderModifierTab();
      state.modConfirmRestartTimer = setTimeout(() => {
        state.modConfirmRestartTimer = null;
        if (state.modConfirmRestart) {
          state.modConfirmRestart = false;
          if (!els.panelModal.hidden && state.panelActiveTab === 'modifier') renderModifierTab();
        }
      }, 4000);
      return;
    }
    if (state.modConfirmRestartTimer) {
      clearTimeout(state.modConfirmRestartTimer);
      state.modConfirmRestartTimer = null;
    }
    state.modConfirmRestart = false;
    const ok = state.activeRuntime.restart();
    if (ok) {
      showToast(t('mod.restarted'));
      closePanelModal();
    }
  });
  els.btnModClose?.addEventListener('click', async () => {
    if (!state.activeRuntime) return;
    if (!state.modConfirmClose) {
      if (state.modConfirmCloseTimer) {
        clearTimeout(state.modConfirmCloseTimer);
        state.modConfirmCloseTimer = null;
      }
      state.modConfirmClose = true;
      renderModifierTab();
      state.modConfirmCloseTimer = setTimeout(() => {
        state.modConfirmCloseTimer = null;
        if (state.modConfirmClose) {
          state.modConfirmClose = false;
          if (!els.panelModal.hidden && state.panelActiveTab === 'modifier') renderModifierTab();
        }
      }, 4000);
      return;
    }
    if (state.modConfirmCloseTimer) {
      clearTimeout(state.modConfirmCloseTimer);
      state.modConfirmCloseTimer = null;
    }
    state.modConfirmClose = false;
    // Same teardown the HUD's back button uses: sync saves, dispose the runtime and
    // reload so the engine/WASM/WebGL state is reset and the game can be launched again.
    await exitToLibrary();
  });

  // Per-Game Launch Settings Modal
  for (const closeEl of document.querySelectorAll('[data-close-game-settings]')) {
    closeEl.addEventListener('click', closeGameSettingsModal);
  }
  els.btnGsFontUpload?.addEventListener('click', () => {
    els.customFontInput.value = '';
    els.customFontInput.click();
  });
  els.customFontInput?.addEventListener('change', async (e) => {
    const file = e.target.files?.[0];
    const gameId = state.editingGameId;
    if (!file || !gameId) return;
    try {
      const bytes = new Uint8Array(await file.arrayBuffer());
      const saved = await saveCustomFont(gameId, file.name, bytes);
      state.editingGameFontInfo = { name: saved.name, size: saved.size };
      els.gsFontStatus.textContent = `${saved.name} (${formatBytes(saved.size)})`;
      els.btnGsFontClear.hidden = false;
      const existing = state.games.find((g) => g.id === gameId);
      if (existing) {
        await saveLibraryGame({ ...existing, customFontName: saved.name });
        await refreshLibrary();
      }
      showToast(t('gameSettings.fontSaved', { name: saved.name }));
    } catch (err) {
      showToast(t('toast.importFailed', { reason: err?.message || String(err) }));
    }
  });
  els.btnGsFontClear?.addEventListener('click', async () => {
    const gameId = state.editingGameId;
    if (!gameId) return;
    await deleteCustomFont(gameId);
    state.editingGameFontInfo = null;
    els.gsFontStatus.textContent = t('gameSettings.fontDefault');
    els.btnGsFontClear.hidden = true;
    const existing = state.games.find((g) => g.id === gameId);
    if (existing) {
      await saveLibraryGame({ ...existing, customFontName: null });
      await refreshLibrary();
    }
    showToast(t('gameSettings.fontCleared'));
  });
  els.btnGsSave?.addEventListener('click', async () => {
    const gameId = state.editingGameId;
    const existing = state.games.find((g) => g.id === gameId);
    if (!existing) {
      closeGameSettingsModal();
      return;
    }
    const nextTitle = els.gsTitleInput.value.trim() || existing.title;
    const nextEncoding = els.gsEncodingSelect.value || 'auto';
    await saveLibraryGame({
      ...existing,
      title: nextTitle,
      encoding: nextEncoding,
      customFontName: state.editingGameFontInfo?.name || null,
    });
    showToast(t('gameSettings.saved', { title: nextTitle }));
    closeGameSettingsModal();
    await refreshLibrary();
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
    requestAnimationFrame(fitCanvasToStage);
  };

  els.btnFullscreen.addEventListener('click', async () => {
    updateHudDrawerOpen(false);
    // Request fullscreen on document.documentElement so sibling overlays (#panel-modal, #save-modal, #toast)
    // remain visible in the Top Layer instead of being clipped out of #player-view.
    const fsTarget = document.documentElement;
    const reqFs = fsTarget?.requestFullscreen || fsTarget?.webkitRequestFullscreen;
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
        await reqFs.call(fsTarget);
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
    fitCanvasToStage();
  });
  window.addEventListener('orientationchange', () => setTimeout(() => {
    syncViewportHeight();
    fitCanvasToStage();
  }, 120));
  window.addEventListener('blur', releaseAllVirtualInputs);
  window.addEventListener('pagehide', flushPersistPrefs);
  document.addEventListener('visibilitychange', () => {
    if (document.hidden) releaseAllVirtualInputs();
  });

  // Gamepad connect/disconnect lifecycle (event-driven polling + stuck-key release)
  window.addEventListener('gamepadconnected', (e) => {
    showToast(t('toast.gamepadConnected', { name: e.gamepad?.id || 'Gamepad' }));
    if (state.activeRuntime && !state.gamepadRaf) {
      startGamepadPolling();
    }
  });
  window.addEventListener('gamepaddisconnected', (e) => {
    if (e.gamepad && typeof e.gamepad.index === 'number') {
      releaseGamepadState(e.gamepad.index);
    }
    if (!hasConnectedGamepad()) {
      stopGamepadPolling();
    }
    showToast(t('toast.gamepadDisconnected'));
  });

  // Escape closes open modals/drawers; unlock audio for keyboard-only users; non-colliding player shortcuts
  window.addEventListener('keydown', (e) => {
    if (state.activeRuntime) {
      state.activeRuntime.unlockAudio?.();
    }
    if (e.key === 'Escape') {
      if (!els.panelModal.hidden) {
        closePanelModal();
      } else if (!els.gameSettingsModal.hidden) {
        closeGameSettingsModal();
      } else if (!els.saveModal.hidden) {
        closeSaveModal();
      } else if (state.hudDrawerOpen) {
        updateHudDrawerOpen(false);
      }
      return;
    }

    if (!state.activeRuntime) return;
    const tag = document.activeElement?.tagName;
    if (tag === 'INPUT' || tag === 'TEXTAREA' || tag === 'SELECT') return;

    if (e.key === 'F9' && state.activeRuntime.supportsQuickSave?.()) {
      e.preventDefault();
      if (!els.panelModal.hidden && state.panelActiveTab === 'quicksave') {
        closePanelModal();
      } else {
        openPanelModal('quicksave');
      }
      return;
    }

    if (e.altKey && !e.ctrlKey && !e.metaKey) {
      const lower = String(e.key || '').toLowerCase();
      if (lower === '1' || lower === '2' || lower === '3') {
        e.preventDefault();
        const pct = lower === '1' ? 100 : lower === '2' ? 200 : 300;
        updateSpeedUi(pct);
        state.activeRuntime.setSpeed(pct);
        showToast(t('toast.speedSet', { pct }), { duration: 1500 });
      } else if (lower === 'm') {
        e.preventDefault();
        const nextMask = state.prefs.audioMixer.muteMask ^ MIXER_MUTE_MASTER;
        applyAndPersistAudioMixer({ muteMask: nextMask });
        showToast(t((nextMask & MIXER_MUTE_MASTER) ? 'toast.muted' : 'toast.unmuted'), { duration: 1500 });
      } else if (lower === 's') {
        e.preventDefault();
        els.btnScreenshot?.click();
      } else if (lower === 'h') {
        e.preventDefault();
        updateHudCollapsed(!state.hudCollapsed);
      }
    }
  });
}

function registerServiceWorker() {
  if (typeof navigator === 'undefined' || !('serviceWorker' in navigator)) return;
  if (typeof window !== 'undefined' && window.location) {
    const proto = window.location.protocol;
    if (proto !== 'https:' && proto !== 'http:') return;
  }
  const register = () => {
    navigator.serviceWorker.register('./sw.js', { scope: './' }).catch(() => {});
  };
  if (typeof document !== 'undefined' && document.readyState === 'complete') {
    register();
  } else if (typeof window !== 'undefined') {
    window.addEventListener('load', register, { once: true });
  }
}

async function boot() {
  initDomRefs();
  syncViewportHeight();
  setLang(getLang());
  updateLangButtons();
  applyI18nToDOM();
  applyMobileDropzoneHints();
  bindEvents();
  registerServiceWorker();
  await refreshData();
}

if (typeof document !== 'undefined') {
  if (document.readyState === 'loading') {
    document.addEventListener('DOMContentLoaded', boot);
  } else {
    boot();
  }
}
