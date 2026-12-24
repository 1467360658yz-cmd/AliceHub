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
import { isDiscImageName, openDiscImage } from './disc_image.js';
import {
  AI_PROVIDER_PRESETS,
  createAiTranslator,
  loadAiSettings,
  saveAiSettings,
} from './ai_translate.js';
import {
  loadWebDavSettings,
  saveWebDavSettings,
  syncSaveFilesWithWebDav,
  testWebDavConnection,
} from './webdav.js';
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
  readSaveSlotFiles,
  removeLibraryGame,
  resolveGameFiles,
  saveLibraryGame,
  scanDirectoryHandleEntries,
  setSessionFiles,
  writeFileToOpfs,
  writeSaveSlotFile,
} from './storage.js';
import { launchGameRuntime } from './runtime.js';
import {
  clearRance10Uid,
  clearRance10UidBoundCache,
  generateAndWriteRance10Uid,
  isRance10GameRecord,
  normalizeRance10UidInput,
  readRance10UidState,
  writeRance10Uid,
} from './rance10_uid.js';
import { createPlaybackAudioContext } from './audio_bridge.js';
import {
  addVpadControl,
  attachDpadController,
  computeStickAxes,
  createRotatedCanvasInputBridge,
  DEFAULT_VPAD_LAYOUT,
  detectMobileCapabilities,
  loadVpadLayout,
  removeVpadControl,
  resolveOrientationLayout,
  saveVpadLayout,
  updateVpadControl,
  VPAD_PRESET_CONTROLS,
} from './touch.js';
import {
  deleteCustomFont,
  getCustomFont,
  saveCustomFont,
} from './asset_cache.js';
import {
  computeCanvasBackingSize,
  computeCanvasDisplaySize,
  computeFontContentHash,
  DEFAULT_AUDIO_MIXER,
  DEFAULT_DISPLAY_PREFS,
  DEFAULT_FONT_ADJUSTMENT,
  DEFAULT_HUD_MENU_ORDER,
  DEFAULT_UI_SCALE,
  formatPlayerTitle,
  getFontAdjustmentForGame,
  getModifierSpec,
  loadHudMenuOrder,
  loadPlayerPrefs,
  MIXER_MUTE_MASTER,
  normalizePlayerPrefs,
  saveFontAdjustmentForGame,
  saveHudMenuOrder,
  savePlayerPrefs,
  translateModifierLabel,
  UPSCALER_MODES,
} from './modifiers.js';
import {
  applyVirtualOverlays,
  clearOnlineCoreCache,
  createStreamingLibraryRecord,
  createStreamingPreloader,
  DEFAULT_CDN_BASE_URL,
  deletePartialOfflineDownload,
  downloadOnlineGameOffline,
  fetchAllCgManifest,
  fetchModReleases,
  fetchUncensoredManifest,
  getOfficialStoresForGame,
  getRemotePrefetchWindowForMode,
  getSharedRemoteChunkStore,
  installAllCgSave,
  installOnlineZipModOverlay,
  isOnlineConsentGranted,
  loadOnlineSettings,
  loadWebCatalog,
  matchCatalogGameId,
  normalizeCatalogGameId,
  ONLINE_TERMS,
  preloadStreamingArchiveHeaders,
  readSaveBackupZip,
  removeOnlineModOverlayFiles,
  resolveLaunchTargetAfterOverlays,
  resolveOnlineStreamingFiles,
  restoreSaveBackup,
  saveOnlineSettings,
} from './online.js';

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
  exiting: false,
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
  srItemSearch: '',
  srItemCategory: 0,
  srItemOptimistic: {},
  editingGameId: null,
  editingGameFontInfo: null,
  editingUidState: null,
  editingUidConfirm: null,
  editingUidConfirmTimer: null,
  confirmDeleteGameId: null,
  confirmDeleteSaveKey: null,
  toastTimer: null,
  gamepadRaf: 0,
  gamepadPrev: new Map(),
  dpadController: null,
  rotatedInputBridge: null,
  holdButtonControllers: [],
  preferredOrientation: null,
  rotatedLandscape: false,
  nativeOrientationLocked: false,
  orientationEnteredFullscreen: false,
  orientationSeq: 0,
  canvasResizeObserver: null,
  canvasMutationObserver: null,
  lastDisplayBackingW: 0,
  lastDisplayBackingH: 0,
  onlineSettings: loadOnlineSettings(),
  catalog: null,
  onlineActiveTab: 'settings',
  onlineFilterEngine: 'all',
  onlineOnlyCn: false,
  onlineSort: 'default',
  onlineSearch: '',
  onlineDownloadAbort: null,
  onlineDownloadBusy: false,
  launchAbortController: null,
  streamHeaderAbort: null,
  streamPreloader: null,
  streamHeaderAbort: null,
  preloadPillHideTimer: null,
  lastPreloadPillUpdate: 0,
  streamIndicatorTimer: null,
  streamActiveCount: 0,
  editingCatalogId: null,
  editingModalGen: 0,
  modBusyGameId: null,
  officialModalGame: null,
  officialModalGen: 0,
  hudOrder: loadHudMenuOrder(),
  activeFontId: 'default',
  activeFontAdj: { ...DEFAULT_FONT_ADJUSTMENT },
  aiSettings: loadAiSettings(),
  aiTranslator: createAiTranslator(),
  aiPollTimer: null,
  webDavSettings: loadWebDavSettings(),
  vpadLayout: loadVpadLayout('default'),
  vpadEditMode: false,
  vpadCustomControllers: [],
  modSelectedCharGroupIdx: 0,
  modSelectedCharIdx: 0,
  modSaveSelectedFile: '',
  modSaveSummary: null,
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
  const w = Math.round(window.visualViewport?.width || window.innerWidth || 0);
  const h = Math.round(window.visualViewport?.height || window.innerHeight || 0);
  if (w > 0) {
    document.documentElement.style.setProperty('--app-width', `${w}px`);
  }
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
async function refreshLibrary() {
  state.games = await listLibraryGames().catch(() => []);
  renderLibrary();
  if (!els.saveModal.hidden) {
    renderSaveModal();
  }
}

async function refreshSaves() {
  state.saveSlots = await listAllSaveSlots().catch(() => []);
  renderLibrary();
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
  for (const btn of document.querySelectorAll('.filter-pill[data-engine]')) {
    const engine = btn.dataset.engine;
    const active = engine === state.filterEngine;
    btn.classList.toggle('is-active', active);
    btn.setAttribute('aria-pressed', active ? 'true' : 'false');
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

    if (game.onlineOverlays?.uncensored?.enabled) {
      const uncBadge = document.createElement('span');
      uncBadge.className = 'badge badge-overlay';
      uncBadge.textContent = t('card.tagUncensored');
      badges.appendChild(uncBadge);
    }
    if (game.onlineOverlays?.mod) {
      const modBadge = document.createElement('span');
      modBadge.className = 'badge badge-overlay';
      modBadge.textContent = t('card.tagMod');
      badges.appendChild(modBadge);
    }

    head.appendChild(badges);

    const headRight = document.createElement('div');
    headRight.className = 'card-head-right';

    if (saveInfo && saveInfo.fileCount > 0) {
      const savePill = document.createElement('span');
      savePill.className = 'badge badge-saves';
      savePill.textContent = t('card.saveCount', { count: saveInfo.fileCount });
      headRight.appendChild(savePill);
    }

    const officialBtn = document.createElement('button');
    officialBtn.type = 'button';
    officialBtn.className = 'card-official-btn';
    officialBtn.title = t('card.official');
    officialBtn.setAttribute('aria-label', `${t('card.official')}: ${game.title}`);
    officialBtn.innerHTML =
      '<svg viewBox="0 0 24 24" width="12" height="12" fill="none" stroke="currentColor" stroke-width="2.1" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M20.84 4.61a5.5 5.5 0 0 0-7.78 0L12 5.67l-1.06-1.06a5.5 5.5 0 0 0-7.78 7.78l1.06 1.06L12 21.23l7.78-7.78 1.06-1.06a5.5 5.5 0 0 0 0-7.78z"/></svg>';
    officialBtn.addEventListener('click', () => openOfficialModal(game));
    headRight.appendChild(officialBtn);

    head.appendChild(headRight);

    const titleEl = document.createElement('h3');
    titleEl.className = 'card-title';
    titleEl.textContent = game.title;
    titleEl.title = game.title;

    const metaEl = document.createElement('div');
    metaEl.className = 'card-meta';
    const metaParts = [];
    if (game.fileCount > 0) {
      metaParts.push(t('card.files', { count: game.fileCount }));
    }
    if (game.totalBytes > 0) {
      metaParts.push(formatBytes(game.totalBytes));
    }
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
      await removeOnlineModOverlayFiles(game.id).catch(() => {});
      if (game.catalogSlug) {
        await clearOnlineCoreCache(game.catalogSlug).catch(() => {});
        if (game.sourceType === 'online-stream') {
          await deletePartialOfflineDownload(game.catalogSlug).catch(() => {});
        }
      }
      await removeLibraryGame(game.id);
      showToast(t('toast.removed', { title: game.title }));
      await refreshLibrary();
      if (!els.onlineModal?.hidden && state.onlineActiveTab === 'catalog') {
        renderOnlineCatalog();
      }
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
    const archive = isDiscImageName(zipFile.name) ? await openDiscImage(zipFile) : await openZip(zipFile);
    const detected = await detectGameFromFiles(archive.entries, { sourceName: zipFile.name });
    if (!detected) {
      showToast(t('toast.unrecognized'), { duration: 4200 });
      return;
    }

    const prefix = detected.rootPrefix ? `${detected.rootPrefix}/` : '';
    const selected = [];
    for (const entry of archive.entries) {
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

  // Single .zip / .iso / .mdf dropped or picked
  if (files.length === 1 && (/\.zip$/i.test(files[0].name) || isDiscImageName(files[0].name))) {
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
        if (/\.zip$/i.test(file.name) || isDiscImageName(file.name)) {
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

function getStageLayoutSize() {
  if (!els.playerStage) return { width: 0, height: 0 };
  const cw = els.playerStage.clientWidth || 0;
  const ch = els.playerStage.clientHeight || 0;
  if (cw > 0 && ch > 0) return { width: cw, height: ch };
  const rect = els.playerStage.getBoundingClientRect?.();
  return { width: rect?.width || 0, height: rect?.height || 0 };
}

function isMobileOrientationUi() {
  const caps = detectMobileCapabilities();
  return Boolean(caps.isTouch || caps.isPortraitMobile || caps.isCompactLandscape || caps.isNarrowScreen);
}

function applyPlayerOrientationUi() {
  if (!els.playerView) return;
  const mobileUi = isMobileOrientationUi();
  els.playerView.classList.toggle('is-mobile-device', mobileUi);
  const vw = Math.round(window.visualViewport?.width || window.innerWidth || 0);
  const vh = Math.round(window.visualViewport?.height || window.innerHeight || 0);
  const activeInPlayer = !els.playerView.hidden;
  const layout = resolveOrientationLayout({
    width: vw,
    height: vh,
    preferredOrientation: activeInPlayer ? state.preferredOrientation : null,
    isTouch: mobileUi,
  });

  state.rotatedLandscape = activeInPlayer && layout.useRotatedLandscape;
  els.playerView.classList.toggle('is-rotated-landscape', state.rotatedLandscape);
  document.body?.classList?.toggle('is-player-rotated-landscape', state.rotatedLandscape);

  if (els.btnOrientation) {
    const isLandscape = layout.effectiveOrientation === 'landscape';
    const tip = t(isLandscape ? 'player.rotatePortrait' : 'player.rotateLandscape');
    const shortLabel = t(isLandscape ? 'player.portraitShort' : 'player.landscapeShort');
    els.btnOrientation.classList.toggle('is-active', isLandscape);
    els.btnOrientation.title = tip;
    els.btnOrientation.setAttribute('aria-label', tip);
    if (els.btnOrientationLabel) els.btnOrientationLabel.textContent = shortLabel;
  }

  state.dpadController?.invalidateRect?.();
  if (activeInPlayer) {
    requestAnimationFrame(fitCanvasToStage);
  }
}

async function requestPlayerOrientation(targetOrientation, { fromUserGesture = false, enterFullscreen = false, announce = false } = {}) {
  const seq = (state.orientationSeq += 1);
  const wantLandscape = targetOrientation === 'landscape';
  state.preferredOrientation = wantLandscape ? 'landscape' : 'portrait';
  const fsTarget = document.documentElement;
  const reqFs = fsTarget?.requestFullscreen || fsTarget?.webkitRequestFullscreen;
  const exitFs = document.exitFullscreen || document.webkitExitFullscreen;
  const getFsEl = () => document.fullscreenElement || document.webkitFullscreenElement || null;

  if (wantLandscape) {
    let enteredFs = false;
    let lockedNative = false;
    try {
      if (fromUserGesture && enterFullscreen && !getFsEl() && typeof reqFs === 'function') {
        await reqFs.call(fsTarget);
        enteredFs = true;
      }
      if (seq !== state.orientationSeq) {
        if (enteredFs && getFsEl() && typeof exitFs === 'function') {
          exitFs.call(document).catch?.(() => {});
        }
        return;
      }
      if (typeof screen?.orientation?.lock === 'function') {
        await screen.orientation.lock('landscape');
        lockedNative = true;
      }
    } catch {
      lockedNative = false;
    }
    if (seq !== state.orientationSeq) {
      if (lockedNative && typeof screen?.orientation?.unlock === 'function') {
        try { screen.orientation.unlock(); } catch { /* ignore */ }
      }
      if (enteredFs && getFsEl() && typeof exitFs === 'function') {
        exitFs.call(document).catch?.(() => {});
      }
      return;
    }
    state.nativeOrientationLocked = lockedNative;
    if (enteredFs) {
      state.orientationEnteredFullscreen = true;
    }
    syncViewportHeight();
    applyPlayerOrientationUi();
    if (announce && !els.playerView.hidden) {
      showToast(t('player.rotatedLandscapeHint'), { duration: 2400 });
    }
    return;
  }

  // Switching back to portrait
  try {
    if (typeof screen?.orientation?.unlock === 'function') {
      screen.orientation.unlock();
    }
  } catch {
    // ignore
  }
  const shouldExitFs = Boolean((state.nativeOrientationLocked || state.orientationEnteredFullscreen) && getFsEl());
  if (shouldExitFs && typeof exitFs === 'function') {
    try {
      await exitFs.call(document);
    } catch {
      // ignore
    }
  }
  if (seq !== state.orientationSeq) return;
  state.nativeOrientationLocked = false;
  state.orientationEnteredFullscreen = false;
  syncViewportHeight();
  applyPlayerOrientationUi();
  if (announce && !els.playerView.hidden) {
    showToast(t('player.rotatedPortraitHint'), { duration: 2000 });
  }
}

function resetPlayerOrientation() {
  state.orientationSeq += 1;
  state.preferredOrientation = null;
  state.rotatedLandscape = false;
  els.playerView?.classList?.remove('is-rotated-landscape');
  document.body?.classList?.remove('is-player-rotated-landscape');
  try {
    if (typeof screen?.orientation?.unlock === 'function') {
      screen.orientation.unlock();
    }
  } catch {
    // ignore
  }
  if (state.nativeOrientationLocked || state.orientationEnteredFullscreen) {
    const fsEl = document.fullscreenElement || document.webkitFullscreenElement || null;
    const exitFs = document.exitFullscreen || document.webkitExitFullscreen;
    if (fsEl && typeof exitFs === 'function') {
      exitFs.call(document).catch?.(() => {});
    }
    state.nativeOrientationLocked = false;
    state.orientationEnteredFullscreen = false;
  }
}

function fitCanvasToStage() {
  if (!els.canvas || !els.playerStage || els.playerView.hidden) return;
  const stageRect = getStageLayoutSize();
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
  for (const ctrl of state.vpadCustomControllers) {
    ctrl?.release?.();
  }
}

function updateVpadVisible(visible) {
  state.vpadVisible = visible;
  els.vpadOverlay.hidden = !visible;
  els.btnVpad.classList.toggle('is-active', visible);
  if (!visible) {
    state.vpadEditMode = false;
    releaseAllVirtualInputs();
  } else {
    renderVpadLayout();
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

function updatePreloadHudPill(stats) {
  const pill = els.playerPreloadPill;
  if (!pill) return;
  if (state.preloadPillHideTimer) {
    clearTimeout(state.preloadPillHideTimer);
    state.preloadPillHideTimer = null;
  }
  if (!stats || els.playerView?.hidden || !state.streamPreloader || stats.mode === 'off') {
    pill.hidden = true;
    return;
  }
  const now = Date.now();
  const isFinal = Boolean(stats.done && !stats.active);
  if (!isFinal && now - state.lastPreloadPillUpdate < 220) {
    return;
  }
  state.lastPreloadPillUpdate = now;

  const totalWarmed = (stats.preloadedBytes || 0) + (stats.cachedBytes || 0);
  if (!stats.active && totalWarmed <= 0 && !(stats.ramPromotedChunks > 0)) {
    pill.hidden = true;
    return;
  }
  const threads = Math.max(1, Number(stats.workerCount) || 1);
  pill.textContent = t('player.preloading', {
    threads,
    size: formatBytes(totalWarmed),
  });
  pill.hidden = false;
  if (isFinal) {
    state.preloadPillHideTimer = setTimeout(() => {
      state.preloadPillHideTimer = null;
      if (els.playerPreloadPill) els.playerPreloadPill.hidden = true;
    }, 1500);
  }
}

function stopStreamingPreload() {
  state.streamHeaderAbort?.abort();
  state.streamHeaderAbort = null;
  state.streamPreloader?.stop?.();
  state.streamPreloader = null;
  if (state.preloadPillHideTimer) {
    clearTimeout(state.preloadPillHideTimer);
    state.preloadPillHideTimer = null;
  }
  state.lastPreloadPillUpdate = 0;
  if (els.playerPreloadPill) {
    els.playerPreloadPill.hidden = true;
  }
}

function resetStreamIndicator() {
  if (state.streamIndicatorTimer) {
    clearTimeout(state.streamIndicatorTimer);
    state.streamIndicatorTimer = null;
  }
  state.streamActiveCount = 0;
  if (els.playerStreamIndicator) {
    els.playerStreamIndicator.hidden = true;
  }
  if (els.playerPreloadPill) {
    els.playerPreloadPill.hidden = true;
  }
}

function handleStreamNetworkActivity(delta) {
  state.streamActiveCount = Math.max(0, state.streamActiveCount + Number(delta || 0));
  if (state.streamActiveCount > 0) {
    // Pause IDLE archive warmup immediately while keeping up to 2 HOT workers alive for scene lookahead
    state.streamPreloader?.setForegroundBusy?.(true);
    if (els.playerStreamIndicator && !state.streamIndicatorTimer && els.playerStreamIndicator.hidden) {
      state.streamIndicatorTimer = setTimeout(() => {
        state.streamIndicatorTimer = null;
        if (state.streamActiveCount > 0 && els.playerStreamIndicator && !els.playerView.hidden) {
          els.playerStreamIndicator.hidden = false;
        }
      }, 250);
    }
  } else {
    state.streamPreloader?.setForegroundBusy?.(false);
    if (!document.hidden) {
      state.streamPreloader?.resume?.();
    }
    if (state.streamIndicatorTimer) {
      clearTimeout(state.streamIndicatorTimer);
      state.streamIndicatorTimer = null;
    }
    if (els.playerStreamIndicator) {
      els.playerStreamIndicator.hidden = true;
    }
  }
}

async function startGame(game, options = {}) {
  const { getInitialPersist = null } = options;
  if (state.activeRuntime || state.launching) return;
  if (game.sourceType === 'online-stream' && !isOnlineConsentGranted(state.onlineSettings)) {
    showToast(t('online.consentRequired'), { duration: 4000 });
    openOnlineModal('settings');
    return;
  }
  state.launching = true;
  const myToken = ++state.launchToken;
  const isCancelled = () => myToken !== state.launchToken;

  // Synchronously capture user gesture activation for WebAudio (especially Safari/iOS)
  // AND mobile auto-landscape fullscreen/orientation lock before any async awaits run.
  let prewarmedAudioCtx = createPlaybackAudioContext(undefined, {
    sampleRate: game.engine === 'xsystem4' ? 44100 : 0,
  });
  if (prewarmedAudioCtx && prewarmedAudioCtx.state !== 'running' && typeof prewarmedAudioCtx.resume === 'function') {
    prewarmedAudioCtx.resume().catch(() => {});
  }
  let handedOffAudioCtx = false;

  const launchMobileCaps = detectMobileCapabilities();
  const shouldAutoLandscape = Boolean(
    state.prefs.display.autoLandscape &&
      (launchMobileCaps.isTouch || launchMobileCaps.isPortraitMobile || launchMobileCaps.isCompactLandscape),
  );
  if (shouldAutoLandscape) {
    requestPlayerOrientation('landscape', {
      fromUserGesture: true,
      enterFullscreen: launchMobileCaps.supportsFullscreen && launchMobileCaps.isPortraitMobile,
      announce: false,
    }).catch(() => {});
  }

  try {
    let fileMap = null;
    if (game.sourceType !== 'online-stream') {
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
    }

    // Switch to Player View
    let launchGame = game;
    state.activeGame = launchGame;
    resetStreamIndicator();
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
    if (els.btnQuickRestart) els.btnQuickRestart.hidden = true;
    const mobileCaps = detectMobileCapabilities();
    const isMobileGpu = mobileCaps.coarsePointer || mobileCaps.isPortraitMobile || mobileCaps.isCompactLandscape;
    syncViewportHeight();
    applyPlayerOrientationUi();
    updateHudCollapsed(mobileCaps.isTouch && (mobileCaps.isCompactLandscape || state.rotatedLandscape));
    updateVpadVisible(mobileCaps.isTouch);
    state.lastDisplayBackingW = 0;
    state.lastDisplayBackingH = 0;
    startCanvasFitObservers();
    setPlayerLoading(true, t(game.sourceType === 'online-stream' ? 'player.loadingManifest' : 'player.loading'));

    const abortBackToLibrary = () => {
      if (isCancelled()) return;
      stopStreamingPreload();
      stopCanvasFitObservers();
      resetPlayerOrientation();
      resetStreamIndicator();
      setPlayerLoading(false);
      els.playerView.hidden = true;
      els.libraryView.hidden = false;
      state.activeGame = null;
      document.title = t('app.title');
    };

    const onNetworkActivity = (event) => {
      if (!isCancelled()) handleStreamNetworkActivity(event);
    };
    const chunkStore = getSharedRemoteChunkStore(state.onlineSettings.cacheLimitMb);

    if (game.sourceType === 'online-stream') {
      state.launchAbortController?.abort();
      const controller = new AbortController();
      state.launchAbortController = controller;
      try {
        const resolved = await resolveOnlineStreamingFiles(game, {
          cdnBaseUrl: state.onlineSettings.cdnBaseUrl,
          chunkStore,
          signal: controller.signal,
          onNetworkActivity,
          onProgress: (info) => {
            if (isCancelled()) return;
            if (info?.phase === 'manifest') {
              setPlayerLoading(true, t('player.loadingManifest'));
            } else if (info?.phase === 'core') {
              const pct = info.total > 0 ? Math.min(100, Math.round((info.done / info.total) * 100)) : null;
              setPlayerLoading(
                true,
                t('player.loadingCore', {
                  done: formatBytes(info.done || 0),
                  total: formatBytes(info.total || 0),
                }),
                pct,
              );
            }
          },
        });
        if (isCancelled()) return;
        fileMap = resolved.fileMap;
        const det = resolved.detected;
        launchGame = {
          ...game,
          engine: det?.engine || game.engine,
          codeFile: det?.codeFile || game.codeFile || '',
          activeIni: det?.activeIni || game.activeIni || null,
          xsystem35Gr: det?.xsystem35Gr || game.xsystem35Gr || null,
          rootPrefix: '',
          saveKey: det?.saveKey || game.saveKey,
          fileCount: fileMap.size,
          totalBytes: resolved.manifest?.totalBytes || game.totalBytes || 0,
          lastPlayedAt: Date.now(),
        };
        state.activeGame = launchGame;
        els.playerEngineBadge.textContent = engineDisplayName(launchGame.engine);
        els.playerEngineBadge.className = `badge badge-engine badge-${launchGame.engine}`;
        if (els.btnQuickSave) els.btnQuickSave.hidden = launchGame.engine !== 'xsystem4';
        if (els.btnQuickRestart) els.btnQuickRestart.hidden = true;
        Promise.resolve(typeof getInitialPersist === 'function' ? getInitialPersist() : null)
          .catch(() => {})
          .then(() => saveLibraryGame(launchGame))
          .then(() => refreshLibrary())
          .catch(() => {});
      } catch (err) {
        if (isCancelled() || err?.name === 'AbortError') {
          abortBackToLibrary();
          return;
        }
        abortBackToLibrary();
        showToast(t('toast.launchFailed', { reason: err?.message || String(err) }), { duration: 5000 });
        return;
      } finally {
        if (state.launchAbortController === controller) state.launchAbortController = null;
      }
    } else {
      // Update lastPlayedAt asynchronously for local games
      saveLibraryGame({ ...game, lastPlayedAt: Date.now() }).catch(() => {});
    }

    // Apply virtual overlays (Mod/CN-Patch + Uncensored CG) without mutating local game files
    if (launchGame.onlineOverlays) {
      const consent = isOnlineConsentGranted(state.onlineSettings);
      const safeOverlays = {
        mod:
          launchGame.onlineOverlays.mod &&
          (launchGame.onlineOverlays.mod.mode === 'opfs' || consent)
            ? launchGame.onlineOverlays.mod
            : null,
        uncensored:
          launchGame.onlineOverlays.uncensored?.enabled && consent
            ? launchGame.onlineOverlays.uncensored
            : null,
      };
      if (safeOverlays.mod || safeOverlays.uncensored) {
        setPlayerLoading(true, t('player.loadingOverlays'));
        try {
          fileMap = await applyVirtualOverlays(
            { ...launchGame, onlineOverlays: safeOverlays },
            fileMap,
            { chunkStore, onNetworkActivity },
          );
          launchGame = await resolveLaunchTargetAfterOverlays(launchGame, fileMap);
          if (isCancelled()) return;
          state.activeGame = launchGame;
        } catch (err) {
          if (isCancelled()) {
            abortBackToLibrary();
            return;
          }
          showToast(t('online.failed', { reason: err?.message || String(err) }), { duration: 4000 });
        }
      }
    }

    // Load optional per-game custom font if configured
    const customFontRow = launchGame.customFontName ? await getCustomFont(launchGame.id).catch(() => null) : null;
    if (isCancelled()) {
      abortBackToLibrary();
      return;
    }
    const fontKey = launchGame.gameId || launchGame.id || 'default';
    state.activeFontId = computeFontContentHash(customFontRow?.bytes);
    state.activeFontAdj = getFontAdjustmentForGame(fontKey, state.activeFontId);
    state.vpadLayout = loadVpadLayout(fontKey);
    state.vpadEditMode = false;
    applyHudMenuOrder();
    if (state.vpadVisible) renderVpadLayout();

    // Compute initial physical HiDPI drawing-buffer target for System 4 fit mode
    // (capped at DPR <= 2 and 2560px desktop / 1920px mobile to avoid wasteful fillrate)
    const initialStageRect = getStageLayoutSize();
    const initDpr = Math.max(1, Math.min(2, Number(window.devicePixelRatio) || 1));
    const initMaxDim = isMobileGpu ? 1920 : 2560;
    const initCssPixelArt =
      Boolean(state.prefs.display.pixelArt) &&
      (!state.prefs.display.upscalerMode || state.prefs.display.upscalerMode === 'default');
    let initialDisplaySize = null;
    if (
      launchGame.engine === 'xsystem4' &&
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

    // Start multi-threaded Web Worker pool + boot archive header & .afa TOC warmup in parallel
    // with WASM + font startup so archive_open() and early gameplay hit OPFS/RAM cache with 0 stall.
    stopStreamingPreload();
    const preloadMode = state.onlineSettings.streamPreloadMode || 'balanced';
    let hasRemoteFiles = false;
    for (const f of fileMap.values()) {
      if (f?.isRemoteRangeFile) {
        hasRemoteFiles = true;
        break;
      }
    }
    let activePreloader = null;
    let activeLazyFs = null;
    let headerWarmPromise = null;
    const promoteChunkToRam = (fileObj, chunkIdx, bytes) =>
      activeLazyFs?.promoteChunk?.(fileObj, chunkIdx, bytes) ??
      state.activeRuntime?.promoteLazyChunk?.(fileObj, chunkIdx, bytes) ??
      false;
    const isChunkInRam = (fileObj, chunkIdx) =>
      Boolean(
        activeLazyFs?.hasCachedChunk?.(fileObj, chunkIdx) ||
          state.activeRuntime?.hasLazyChunk?.(fileObj, chunkIdx),
      );
    if (hasRemoteFiles && preloadMode !== 'off') {
      activePreloader = createStreamingPreloader(fileMap, {
        mode: preloadMode,
        threads: state.onlineSettings.streamPreloadThreads,
        cacheLimitMb: state.onlineSettings.cacheLimitMb,
        chunkStore,
        isPaused: () => Boolean(document.hidden || state.streamActiveCount > 0),
        onHotChunk: promoteChunkToRam,
        isChunkInRam,
        onProgress: updatePreloadHudPill,
      });
      state.streamPreloader = activePreloader;
      state.streamHeaderAbort = new AbortController();
      headerWarmPromise = preloadStreamingArchiveHeaders(fileMap, {
        mode: preloadMode,
        signal: state.streamHeaderAbort.signal,
        preloadPool: activePreloader.getPool(),
        promoteToRam: promoteChunkToRam,
      }).catch(() => {});
    }

    try {
      handedOffAudioCtx = true;
      const runtime = await launchGameRuntime({
        game: launchGame,
        fileMap,
        canvas: els.canvas,
        shouldAbort: isCancelled,
        launchOptions: {
          encoding: launchGame.encoding || 'auto',
          customFontBytes: customFontRow?.bytes || null,
          audioContext: prewarmedAudioCtx,
          audioMixer: state.prefs.audioMixer,
          upscaler: {
            mode: state.prefs.display.upscalerMode,
            strength: state.prefs.display.upscalerStrength,
            vibrance: state.prefs.display.upscalerVibrance,
            gamma: state.prefs.display.upscalerGamma,
          },
          uiScale: {
            ...state.prefs.uiScale,
            fontPct: state.activeFontAdj?.fontPct ?? state.prefs.uiScale.fontPct,
          },
          fontAdj: state.activeFontAdj,
          initialDisplaySize,
          remotePrefetchWindow: getRemotePrefetchWindowForMode(preloadMode),
          onChunkAccess: (ev) => Boolean(state.streamPreloader?.notifyAccess?.(ev)),
          onLazyFsReady: (lfs) => {
            activeLazyFs = lfs;
          },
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
        onSyncError: (err) => {
          if (!isCancelled()) showSaveError(err);
        },
        onSyncComplete: () => {
          if (isCancelled()) return;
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
      const supportsQuickSave = runtime.supportsQuickSave();
      if (els.btnQuickSave) els.btnQuickSave.hidden = !supportsQuickSave;
      if (els.btnQuickRestart) els.btnQuickRestart.hidden = !supportsQuickSave || !runtime.supportsRestart?.();
      runtime.setFontAdjustments?.(state.activeFontAdj);
      syncAiTranslationRuntime();
      setPlayerLoading(false);
      fitCanvasToStage();
      setTimeout(() => {
        if (!isCancelled()) fitCanvasToStage();
      }, 250);
      els.canvas.focus();
      startGamepadPolling();

      // After boot header warmup finishes, transition the shared Web Worker pool into
      // idle background archive preloading while live HOT lookahead keeps serving gameplay.
      if (activePreloader) {
        Promise.resolve(headerWarmPromise)
          .catch(() => {})
          .finally(() => {
            if (!isCancelled() && state.streamPreloader === activePreloader) {
              activePreloader.start().catch(() => {});
            }
          });
      }
    } catch (err) {
      if (err?.code === 'LAUNCH_ABORTED' || isCancelled()) return;
      stopStreamingPreload();
      stopCanvasFitObservers();
      resetPlayerOrientation();
      setPlayerLoading(false);
      els.playerView.hidden = true;
      els.libraryView.hidden = false;
      state.activeGame = null;
      document.title = t('app.title');
      if (err?.code === 'SAVE_BUSY') {
        showSaveError(err);
      } else if (err?.code === 'ENGINE_MISSING') {
        showToast(
          t('toast.engineMissing', { engine: engineDisplayName(game.engine), url: err.url }),
          { duration: 6000 },
        );
      } else {
        showToast(t('toast.launchFailed', { reason: err?.message || String(err) }), { duration: 5000 });
      }
    }
  } finally {
    if (!handedOffAudioCtx && prewarmedAudioCtx && prewarmedAudioCtx.state !== 'closed') {
      prewarmedAudioCtx.close?.().catch(() => {});
    }
    prewarmedAudioCtx = null;
    if (!isCancelled() && !state.activeRuntime && els.playerView?.hidden) {
      resetPlayerOrientation();
    }
    if (myToken === state.launchToken) {
      state.launching = false;
    }
  }
}

function showSaveError(err) {
  const message = err?.code === 'SAVE_BUSY'
    ? t('toast.saveBusy')
    : t('toast.saveFailed', { reason: err?.message || String(err) });
  showToast(message, { duration: 6500 });
}

async function exitToLibrary() {
  if (state.exiting) return;
  if (state.activeRuntime) {
    // Keep the player, its controls and launch token intact until the flush commits.
    state.exiting = true;
    flushPersistPrefs();
    showToast(t('player.backConfirm'), { persist: true });
    try {
      await state.activeRuntime.stop({ reload: true });
    } catch (err) {
      state.exiting = false;
      showSaveError(err);
    }
    return;
  }
  state.launchToken += 1;
  state.launching = false;
  state.launchAbortController?.abort();
  state.launchAbortController = null;
  stopAiTranslationPoller();
  stopStreamingPreload();
  resetStreamIndicator();
  flushPersistPrefs();
  closePanelModal();
  stopGamepadPolling();
  stopCanvasFitObservers();
  resetPlayerOrientation();
  setPlayerLoading(false);
  state.lastDisplayBackingW = 0;
  state.lastDisplayBackingH = 0;
  releaseAllVirtualInputs();
  updateHudDrawerOpen(false);
  els.playerView.hidden = true;
  els.libraryView.hidden = false;
  state.activeGame = null;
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
  syncModalOpenClass();
  renderWebDavConfigForm();
  state.saveSlots = await listAllSaveSlots().catch(() => []);
  renderSaveModal();
}

function closeSaveModal() {
  els.saveModal.hidden = true;
  state.confirmDeleteSaveKey = null;
  syncModalOpenClass();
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

    const syncBtn = document.createElement('button');
    syncBtn.type = 'button';
    syncBtn.className = 'btn btn-ghost';
    syncBtn.textContent = t('webdav.sync');
    syncBtn.addEventListener('click', () => handleWebDavSyncSlot(slot));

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
      try {
        await deleteSaveSlot(slot.saveKey);
        showToast(t('toast.saveDeleted', { key: slot.saveKey }));
        await refreshSaves();
      } catch (err) {
        showSaveError(err);
      }
    });

    actions.append(exportBtn, importBtn, syncBtn, delBtn);
    row.append(info, actions);
    els.saveList.appendChild(row);
  }
}

async function handleExportSave(saveKey, gameId) {
  try {
    const runtime = state.activeGame?.saveKey === saveKey ? state.activeRuntime : null;
    let syncFailed = false;
    if (runtime) {
      try {
        await runtime.syncSaves();
      } catch {
        syncFailed = true;
      }
    }
    // Even after a failed write, allow an emergency download of the live files.
    const zipBytes = runtime ? runtime.exportSaves() : await exportSaveSlotZip(saveKey);
    if (!zipBytes) {
      showToast(t('toast.saveNoFiles'));
      return;
    }
    const fileName = `${gameId || 'game'}-saves.zip`;
    triggerDownload(zipBytes, fileName, 'application/zip');
    showToast(t(syncFailed ? 'toast.saveExportedUnsynced' : 'toast.saveExported', { name: fileName }));
  } catch (err) {
    showSaveError(err);
  }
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

function armRestartConfirmation() {
  if (state.modConfirmRestartTimer) clearTimeout(state.modConfirmRestartTimer);
  state.modConfirmRestart = true;
  state.modConfirmRestartTimer = setTimeout(() => {
    state.modConfirmRestartTimer = null;
    state.modConfirmRestart = false;
    if (!els.panelModal.hidden && state.panelActiveTab === 'modifier') renderModifierTab();
  }, 4000);
}

function openPanelModal(tab = 'audio', { confirmRestart = false } = {}) {
  updateHudDrawerOpen(false);
  clearModifierConfirmTimers();
  state.panelActiveTab = tab;
  state.qsConfirmDeleteSlot = null;
  state.modConfirmActionKey = null;
  state.modConfirmRestart = false;
  if (confirmRestart) armRestartConfirmation();
  state.modConfirmClose = false;
  state.srItemOptimistic = {};
  els.panelModal.hidden = false;
  syncModalOpenClass();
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
  syncModalOpenClass();
  els.canvas?.focus?.();
}

function selectPanelTab(tab) {
  state.panelActiveTab = tab;
  const supportsQs = Boolean(state.activeRuntime?.supportsQuickSave?.());
  if (els.tabBtnQuickSave) els.tabBtnQuickSave.hidden = !supportsQs;

  for (const btn of document.querySelectorAll('[data-panel-tab]')) {
    const active = btn.dataset.panelTab === tab;
    btn.classList.toggle('is-active', active);
    btn.setAttribute('aria-selected', active ? 'true' : 'false');
  }
  for (const paneId of ['audio', 'quicksave', 'display', 'modifier', 'ai', 'shortcuts']) {
    const pane = $(`panel-tab-${paneId}`);
    if (pane) pane.hidden = paneId !== tab;
  }

  if (tab === 'audio') renderMixerTab();
  else if (tab === 'quicksave') renderQuickSaveTab();
  else if (tab === 'display') renderDisplayTab();
  else if (tab === 'modifier') renderModifierTab();
  else if (tab === 'ai') renderAiTab();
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
  } catch (err) {
    showSaveError(err);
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
  state.activeRuntime?.setUiScale?.(state.activeFontAdj?.fontPct ?? u.fontPct, u.scrollbarPct);
  state.activeRuntime?.setFontAdjustments?.(state.activeFontAdj);
}

const HUD_MENU_META = Object.freeze([
  { id: 'quicksave', btnId: 'btn-quicksave', labelKey: 'player.quicksave' },
  { id: 'restart', btnId: 'btn-quick-restart', labelKey: 'mod.restart' },
  { id: 'mixer', btnId: 'btn-mixer', labelKey: 'player.mixer' },
  { id: 'panel', btnId: 'btn-player-panel', labelKey: 'player.settings' },
  { id: 'screenshot', btnId: 'btn-screenshot', labelKey: 'player.screenshot' },
  { id: 'save_sync', btnId: 'btn-save-sync', labelKey: 'player.saveSync' },
  { id: 'save_export', btnId: 'btn-save-export', labelKey: 'player.saveExport' },
  { id: 'fullscreen', btnId: 'btn-fullscreen', labelKey: 'player.fullscreen' },
]);

function applyHudMenuOrder() {
  const order = Array.isArray(state.hudOrder) ? state.hudOrder : DEFAULT_HUD_MENU_ORDER;
  for (let i = 0; i < order.length; i++) {
    const meta = HUD_MENU_META.find((m) => m.id === order[i]);
    if (!meta) continue;
    const btn = $(meta.btnId);
    if (btn) btn.style.order = String(i);
  }
}

function renderHudOrderList() {
  if (!els.hudOrderList) return;
  const order = Array.isArray(state.hudOrder) ? state.hudOrder : [...DEFAULT_HUD_MENU_ORDER];
  els.hudOrderList.innerHTML = '';
  for (let i = 0; i < order.length; i++) {
    const id = order[i];
    const meta = HUD_MENU_META.find((m) => m.id === id);
    if (!meta) continue;
    const row = document.createElement('div');
    row.className = 'hud-order-item';
    const lbl = document.createElement('span');
    lbl.textContent = t(meta.labelKey);
    const btns = document.createElement('div');
    btns.className = 'hud-order-btns';

    const up = document.createElement('button');
    up.type = 'button';
    up.className = 'btn btn-ghost btn-sm';
    up.textContent = '↑';
    up.title = t('display.moveUp');
    up.disabled = i === 0;
    up.addEventListener('click', () => {
      if (i <= 0) return;
      const next = [...order];
      [next[i - 1], next[i]] = [next[i], next[i - 1]];
      state.hudOrder = saveHudMenuOrder(next);
      applyHudMenuOrder();
      renderHudOrderList();
    });

    const down = document.createElement('button');
    down.type = 'button';
    down.className = 'btn btn-ghost btn-sm';
    down.textContent = '↓';
    down.title = t('display.moveDown');
    down.disabled = i === order.length - 1;
    down.addEventListener('click', () => {
      if (i >= order.length - 1) return;
      const next = [...order];
      [next[i], next[i + 1]] = [next[i + 1], next[i]];
      state.hudOrder = saveHudMenuOrder(next);
      applyHudMenuOrder();
      renderHudOrderList();
    });

    btns.append(up, down);
    row.append(lbl, btns);
    els.hudOrderList.appendChild(row);
  }
}

function persistActiveFontAdj(patch) {
  const key = state.activeGame?.gameId || state.activeGame?.id || 'default';
  state.activeFontAdj = saveFontAdjustmentForGame(key, state.activeFontId || 'default', {
    ...state.activeFontAdj,
    ...patch,
  });
  applyUiScalePrefsToRuntime();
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
  if (els.toggleAutoLandscape) els.toggleAutoLandscape.checked = Boolean(d.autoLandscape);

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
    const fAdj = state.activeFontAdj || DEFAULT_FONT_ADJUSTMENT;
    els.uiscaleFont.value = String(fAdj.fontPct);
    els.uiscaleFontVal.textContent = `${fAdj.fontPct}%`;
    if (els.uiscaleLetterSpacing) {
      els.uiscaleLetterSpacing.value = String(fAdj.letterSpacingPct);
      if (els.uiscaleLetterSpacingVal) els.uiscaleLetterSpacingVal.textContent = `${fAdj.letterSpacingPct}%`;
    }
    if (els.uiscaleLineSpacing) {
      els.uiscaleLineSpacing.value = String(fAdj.lineSpacingPct);
      if (els.uiscaleLineSpacingVal) els.uiscaleLineSpacingVal.textContent = `${fAdj.lineSpacingPct}%`;
    }
    if (els.toggleOverflowGuard) {
      els.toggleOverflowGuard.checked = fAdj.overflowGuard !== false;
    }
    if (els.uiscaleScrollbarRow) els.uiscaleScrollbarRow.hidden = !uiInfo.hasScrollbar;
    if (uiInfo.hasScrollbar) {
      els.uiscaleScrollbar.value = String(u.scrollbarPct);
      els.uiscaleScrollbarVal.textContent = `${u.scrollbarPct}%`;
    }
  }
  renderHudOrderList();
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

  const locksLoc = Array.isArray(spec.locksLocalized) && spec.locksLocalized.length > 0 ? spec.locksLocalized : null;
  const locks = locksLoc ? locksLoc : (Array.isArray(spec.locks) ? spec.locks : []);
  const inverted = spec.inverted || 0;
  const currentMask = (rt.getModifierLocks?.(detectedId) || 0) ^ inverted;
  els.modLocksSection.hidden = locks.length === 0;
  els.modLocksList.innerHTML = '';
  for (let i = 0; i < locks.length; i++) {
    const item = locks[i];
    const bitVal = locksLoc ? (Number(item.bit) || (1 << i)) : (1 << i);
    const labelText = locksLoc
      ? (item[lang] || item.en || item.zh || '')
      : translateModifierLabel(item, lang);
    const label = document.createElement('label');
    label.className = 'mod-lock-item';
    const span = document.createElement('span');
    span.textContent = labelText;
    const input = document.createElement('input');
    input.type = 'checkbox';
    input.className = 'toggle-input';
    input.checked = Boolean(currentMask & bitVal);
    input.addEventListener('change', () => {
      const rawMask = rt.getModifierLocks?.(detectedId) || 0;
      const toggled = rawMask ^ bitVal;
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
    const actText = act[lang] || act.en || act.zh || translateModifierLabel(act.label, lang);
    btn.className = armed ? 'btn btn-danger' : 'btn btn-secondary';
    btn.textContent = armed ? t('mod.confirmAction') : actText;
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

  if (els.modCheatSection) els.modCheatSection.hidden = !spec.cheatCodes;
  if (els.modEncounterSection) els.modEncounterSection.hidden = !spec.encounterControl;

  const live = rt.getModifierState?.() || null;
  renderModifierResources(spec, live, lang);
  renderModifierCharacters(spec, live, lang);
  renderModifierSaveTools(rt, detectedId);
  renderSrItemsPicker(detectedId);
}

function renderModifierResources(spec, live, lang) {
  if (!els.modResourcesSection || !els.modResourcesList) return;
  const resources = Array.isArray(spec?.resources) ? spec.resources : [];
  els.modResourcesSection.hidden = resources.length === 0;
  if (resources.length === 0) return;
  els.modResourcesList.innerHTML = '';
  for (const res of resources) {
    const actionKey = res.actionKey || res.key;
    const stateKey = res.stateKey || res.key || actionKey;
    const card = document.createElement('div');
    card.className = 'mod-field-card';
    const lbl = document.createElement('label');
    lbl.textContent = res[lang] || res.en || res.zh || actionKey;
    const input = document.createElement('input');
    input.type = 'number';
    input.className = 'panel-input';
    input.dataset.resKey = actionKey;
    if (res.min != null) input.min = String(res.min);
    if (res.max != null) input.max = String(res.max);
    const liveVal = live && live[stateKey] !== undefined ? live[stateKey] : '';
    input.value = liveVal !== '' && liveVal !== null ? String(liveVal) : '';
    input.placeholder = liveVal !== '' ? String(liveVal) : '0';
    card.append(lbl, input);
    els.modResourcesList.appendChild(card);
  }
}

function renderModifierCharacters(spec, live, lang) {
  if (!els.modCharsSection || !els.modCharGroupSelect || !els.modCharSelect || !els.modCharFields) return;
  const groups = Array.isArray(spec?.charGroups) ? spec.charGroups : [];
  els.modCharsSection.hidden = groups.length === 0;
  if (groups.length === 0) return;

  if (state.modSelectedCharGroupIdx >= groups.length) state.modSelectedCharGroupIdx = 0;
  els.modCharGroupSelect.innerHTML = '';
  groups.forEach((g, idx) => {
    const opt = document.createElement('option');
    opt.value = String(idx);
    opt.textContent = g[lang] || g.en || g.zh || g.listKey;
    els.modCharGroupSelect.appendChild(opt);
  });
  els.modCharGroupSelect.value = String(state.modSelectedCharGroupIdx);
  els.modCharGroupSelect.hidden = groups.length <= 1;

  const group = groups[state.modSelectedCharGroupIdx];
  const arr = live && Array.isArray(live[group.listKey]) ? live[group.listKey] : [];
  els.modCharSelect.innerHTML = '';
  els.modCharFields.innerHTML = '';

  if (arr.length === 0) {
    const empty = document.createElement('div');
    empty.className = 'save-empty';
    empty.textContent = t('mod.charsEmpty');
    els.modCharFields.appendChild(empty);
    if (els.btnModCharApply) els.btnModCharApply.disabled = true;
    return;
  }
  if (els.btnModCharApply) els.btnModCharApply.disabled = false;

  if (state.modSelectedCharIdx >= arr.length) state.modSelectedCharIdx = 0;
  arr.forEach((ch, idx) => {
    const opt = document.createElement('option');
    opt.value = String(idx);
    const idVal = ch.charIdx ?? ch.index ?? idx;
    const nm = String(ch.name || ch.charName || `#${idVal}`).trim();
    const scopeTag = ch.scope === 1 ? ' [Garage]' : '';
    opt.textContent = `${nm}${scopeTag} (#${idVal})`;
    els.modCharSelect.appendChild(opt);
  });
  els.modCharSelect.value = String(state.modSelectedCharIdx);

  const selected = arr[state.modSelectedCharIdx] || arr[0];
  for (const field of group.fields || []) {
    const card = document.createElement('div');
    card.className = 'mod-field-card';
    const lbl = document.createElement('label');
    lbl.textContent = field[lang] || field.en || field.zh || field.key;
    const input = document.createElement('input');
    input.type = 'number';
    input.className = 'panel-input';
    input.dataset.charFieldKey = field.key;
    if (field.min != null) input.min = String(field.min);
    if (field.max != null) input.max = String(field.max);
    const curVal = selected?.[field.key];
    input.value = curVal !== undefined && curVal !== null ? String(curVal) : '';
    card.append(lbl, input);
    els.modCharFields.appendChild(card);
  }
}

const R10_SAVE_EDIT_FIELDS = [
  ['turn', 'Turn'],
  ['foodTicket', 'Food Tickets'],
  ['honor', 'Honor'],
  ['friendPoint', 'Friend Pts'],
  ['totalExp', 'Total EXP'],
  ['partyRank', 'Party Rank'],
  ['partyHp', 'Party HP'],
  ['partyMaxHp', 'Party Max HP'],
  ['rareLuck', 'Rare Luck'],
  ['hannyZippo', 'Hanny Zippo'],
  ['allStatusPer', 'All Status %'],
];

function renderModifierSaveTools(rt, detectedId) {
  if (!els.modSaveToolsSection || !els.modSaveFileSelect || !els.modSaveFields) return;
  const files = rt?.engine === 'xsystem4' ? (rt.listLiveSaveFiles?.() || []) : [];
  const show = rt?.engine === 'xsystem4' && (detectedId === 'rance10' || files.length > 0);
  els.modSaveToolsSection.hidden = !show;
  if (!show) return;

  els.modSaveFileSelect.innerHTML = '';
  for (const f of files) {
    const opt = document.createElement('option');
    opt.value = f.fullPath;
    opt.textContent = `${f.relPath} (${formatBytes(f.size)})`;
    els.modSaveFileSelect.appendChild(opt);
  }
  if (!files.some((f) => f.fullPath === state.modSaveSelectedFile)) {
    state.modSaveSelectedFile = files[0]?.fullPath || '';
  }
  els.modSaveFileSelect.value = state.modSaveSelectedFile;

  els.modSaveFields.innerHTML = '';
  const isR10 = detectedId === 'rance10' && Boolean(state.modSaveSelectedFile);
  if (els.btnModSaveWrite) els.btnModSaveWrite.hidden = !isR10;
  if (els.btnModSaveExportPc) els.btnModSaveExportPc.disabled = !state.modSaveSelectedFile;

  if (!isR10) {
    if (els.modSaveSummaryHint) els.modSaveSummaryHint.textContent = files.length === 0 ? t('saves.empty') : '';
    return;
  }
  const summary = rt.readLocalSaveSummary?.(state.modSaveSelectedFile);
  state.modSaveSummary = summary;
  if (!summary || !summary.valid) {
    if (els.modSaveSummaryHint) els.modSaveSummaryHint.textContent = '';
    return;
  }
  if (els.modSaveSummaryHint) {
    els.modSaveSummaryHint.textContent = `${summary.comment || ''} · Ch.${summary.chapter ?? 0} · Cards ${summary.cardCount ?? 0}`;
  }
  for (const [key, label] of R10_SAVE_EDIT_FIELDS) {
    if (summary[key] === undefined) continue;
    const card = document.createElement('div');
    card.className = 'mod-field-card';
    const lbl = document.createElement('label');
    lbl.textContent = label;
    const input = document.createElement('input');
    input.type = 'number';
    input.className = 'panel-input';
    input.dataset.saveFieldKey = key;
    input.value = String(summary[key]);
    card.append(lbl, input);
    els.modSaveFields.appendChild(card);
  }
}

/* ==========================================================================
   Built-in 3-Engine AI Live Translation Controller
   ========================================================================== */
function stopAiTranslationPoller() {
  if (state.aiPollTimer !== null) {
    clearInterval(state.aiPollTimer);
    state.aiPollTimer = null;
  }
  if (els.aiSubtitleBar) {
    els.aiSubtitleBar.hidden = true;
    els.aiSubtitleBar.textContent = '';
  }
}

function syncAiTranslationRuntime() {
  const rt = state.activeRuntime;
  const enabled = Boolean(state.aiSettings?.enabled && rt);
  rt?.setAiTranslateEnabled?.(enabled && state.aiSettings.mode !== 'subtitle', enabled);
  stopAiTranslationPoller();
  if (!enabled) return;

  let latestSubtitle = 0;
  const timer = setInterval(() => {
    const activeRt = state.activeRuntime;
    if (!activeRt || !state.aiSettings?.enabled) {
      stopAiTranslationPoller();
      return;
    }
    for (let i = 0; i < 4; i++) {
      const record = activeRt.pollCapturedText?.();
      if (!record) break;
      const src = record.text;
      const subtitle = record.kind === 'P' ? 0 : ++latestSubtitle;
      const snapshotSettings = { ...state.aiSettings };
      state.aiTranslator
        .translate(src, snapshotSettings)
        .then((translated) => {
          if (!translated || state.aiPollTimer !== timer || state.activeRuntime !== activeRt || !state.aiSettings?.enabled) return;
          if (snapshotSettings.mode === 'inject' || snapshotSettings.mode === 'both') {
            activeRt.submitAiTranslation?.(src, translated);
          }
          if (subtitle && subtitle === latestSubtitle && els.aiSubtitleBar &&
              (snapshotSettings.mode === 'subtitle' || snapshotSettings.mode === 'both')) {
            els.aiSubtitleBar.textContent = translated;
            els.aiSubtitleBar.hidden = false;
          }
        })
        .catch(() => {});
    }
  }, 220);
  state.aiPollTimer = timer;
}

function renderAiTab() {
  const s = state.aiSettings;
  if (els.aiToggleEnable) els.aiToggleEnable.checked = Boolean(s.enabled);
  if (els.aiModeSelect) els.aiModeSelect.value = s.mode || 'both';
  if (els.aiPresetSelect) els.aiPresetSelect.value = s.preset || 'deepseek';
  if (els.aiApiUrl) els.aiApiUrl.value = s.apiUrl || '';
  if (els.aiApiKey) els.aiApiKey.value = s.apiKey || '';
  if (els.aiModel) els.aiModel.value = s.model || '';
  if (els.aiTargetLang) els.aiTargetLang.value = s.targetLanguage || '简体中文';
  if (els.aiPrompt) els.aiPrompt.value = s.prompt || '';
}

function readAiFormSettings() {
  return {
    enabled: Boolean(els.aiToggleEnable?.checked),
    mode: els.aiModeSelect?.value || 'both',
    preset: els.aiPresetSelect?.value || 'deepseek',
    apiUrl: els.aiApiUrl?.value || '',
    apiKey: els.aiApiKey?.value || '',
    model: els.aiModel?.value || '',
    targetLanguage: els.aiTargetLang?.value || '简体中文',
    prompt: els.aiPrompt?.value || '',
  };
}

/* ==========================================================================
   WebDAV Cloud Save Sync UI Helpers
   ========================================================================== */
function renderWebDavConfigForm() {
  const w = state.webDavSettings;
  if (els.webdavUrl) els.webdavUrl.value = w.url || '';
  if (els.webdavRemotePath) els.webdavRemotePath.value = w.remotePath || '/AliceHub/Saves';
  if (els.webdavUsername) els.webdavUsername.value = w.username || '';
  if (els.webdavPassword) els.webdavPassword.value = w.password || '';
}

function readWebDavFormSettings() {
  return {
    enabled: Boolean((els.webdavUrl?.value || '').trim()),
    url: els.webdavUrl?.value || '',
    remotePath: els.webdavRemotePath?.value || '/AliceHub/Saves',
    username: els.webdavUsername?.value || '',
    password: els.webdavPassword?.value || '',
  };
}

async function handleWebDavSyncSlot(slot) {
  const settings = saveWebDavSettings(readWebDavFormSettings());
  state.webDavSettings = settings;
  if (!settings.url) {
    if (els.webdavConfigSection) els.webdavConfigSection.open = true;
    showToast(t('webdav.testFailed', { reason: 'URL required' }));
    return;
  }
  showToast(t('webdav.syncing'), { persist: true });
  try {
    if (state.activeGame?.saveKey === slot.saveKey && state.activeRuntime) {
      await state.activeRuntime.syncSaves().catch(() => {});
    }
    const localFiles = await readSaveSlotFiles(slot.saveKey);
    const res = await syncSaveFilesWithWebDav({
      settings,
      gameName: slot.gameId || slot.saveKey,
      localFiles,
      onWriteLocal: async (relPath, bytes, ts) => {
        await writeSaveSlotFile(slot.saveKey, relPath, bytes, ts);
      },
    });
    await refreshSaves();
    showToast(t('webdav.syncDone', res), { duration: 4200 });
  } catch (err) {
    showToast(t('webdav.syncFailed', { reason: err?.message || String(err) }), { duration: 4800 });
  }
}

/* ==========================================================================
   Free Virtual Gamepad Layout Editor Renderer & Analog Stick Driver
   ========================================================================== */
const KEY_SPEC_MAP = Object.freeze({
  ArrowUp: { code: 'ArrowUp', key: 'ArrowUp', keyCode: 38 },
  ArrowDown: { code: 'ArrowDown', key: 'ArrowDown', keyCode: 40 },
  ArrowLeft: { code: 'ArrowLeft', key: 'ArrowLeft', keyCode: 37 },
  ArrowRight: { code: 'ArrowRight', key: 'ArrowRight', keyCode: 39 },
  KeyW: { code: 'KeyW', key: 'w', keyCode: 87 },
  KeyS: { code: 'KeyS', key: 's', keyCode: 83 },
  KeyA: { code: 'KeyA', key: 'a', keyCode: 65 },
  KeyD: { code: 'KeyD', key: 'd', keyCode: 68 },
});

function populateVpadPresetSelect() {
  if (!els.vpadAddSelect || els.vpadAddSelect.options.length > 0) return;
  for (const preset of VPAD_PRESET_CONTROLS) {
    const opt = document.createElement('option');
    opt.value = preset.id;
    opt.textContent = preset.label;
    els.vpadAddSelect.appendChild(opt);
  }
}

function bindStickControl(el, knob, keys) {
  const dirs = ['up', 'down', 'left', 'right'];
  const held = { up: false, down: false, left: false, right: false };
  const keySpecs = (Array.isArray(keys) && keys.length === 4 ? keys : ['ArrowUp', 'ArrowDown', 'ArrowLeft', 'ArrowRight']).map(
    (k) => KEY_SPEC_MAP[k] || KEY_SPEC_MAP.ArrowUp,
  );
  let activePid = null;

  const setDir = (idx, active) => {
    const d = dirs[idx];
    if (held[d] === active) return;
    held[d] = active;
    const sp = keySpecs[idx];
    state.activeRuntime?.sendKey(sp.code, sp.key, sp.keyCode, active);
  };

  const release = () => {
    activePid = null;
    for (let i = 0; i < 4; i++) setDir(i, false);
    if (knob) knob.style.transform = 'translate(0px, 0px)';
  };

  const update = (e) => {
    const rect = el.getBoundingClientRect();
    const radius = Math.max(16, rect.width * 0.42);
    const dx = e.clientX - (rect.left + rect.width * 0.5);
    const dy = e.clientY - (rect.top + rect.height * 0.5);
    const axes = computeStickAxes(dx, dy, radius, 0.22);
    if (knob) {
      knob.style.transform = `translate(${Math.round(axes.x * radius * 0.65)}px, ${Math.round(axes.y * radius * 0.65)}px)`;
    }
    setDir(0, axes.up);
    setDir(1, axes.down);
    setDir(2, axes.left);
    setDir(3, axes.right);
  };

  el.addEventListener('pointerdown', (e) => {
    e.preventDefault();
    state.activeRuntime?.unlockAudio?.();
    activePid = e.pointerId;
    try { el.setPointerCapture?.(e.pointerId); } catch {}
    update(e);
  });
  el.addEventListener('pointermove', (e) => {
    if (e.pointerId !== activePid) return;
    e.preventDefault();
    update(e);
  });
  const end = (e) => {
    if (e.pointerId !== activePid) return;
    e.preventDefault();
    release();
  };
  el.addEventListener('pointerup', end);
  el.addEventListener('pointercancel', end);
  el.addEventListener('lostpointercapture', release);
  return { release };
}

function renderVpadLayout() {
  for (const c of state.vpadCustomControllers) c?.release?.();
  state.vpadCustomControllers = [];

  populateVpadPresetSelect();
  const layout = state.vpadLayout;
  if (els.btnVpadEdit) {
    els.btnVpadEdit.textContent = t(state.vpadEditMode ? 'vpad.doneEdit' : 'vpad.editLayout');
    els.btnVpadEdit.classList.toggle('is-active', state.vpadEditMode);
  }
  if (els.vpadEditTools) els.vpadEditTools.hidden = !state.vpadEditMode;
  if (els.vpadAbxySwap) els.vpadAbxySwap.checked = Boolean(layout.abxySwap);
  if (els.vpadOpacity) els.vpadOpacity.value = String(Math.round((layout.opacity ?? 0.8) * 100));

  const useCustom = Boolean(layout.customMode || state.vpadEditMode);
  const staticActions = els.vpadOverlay?.querySelector('.vpad-actions');
  if (els.vpadDpad) els.vpadDpad.hidden = useCustom;
  if (staticActions) staticActions.hidden = useCustom;
  if (!els.vpadCustomLayer) return;
  els.vpadCustomLayer.hidden = !useCustom;
  els.vpadCustomLayer.innerHTML = '';
  if (!useCustom) return;

  const gameKey = state.activeGame?.gameId || state.activeGame?.id || 'default';
  for (const ctrl of layout.controls) {
    const el = document.createElement('div');
    el.className = `vpad-custom-ctrl${ctrl.kind === 'stick' ? ' is-stick' : ''}${ctrl.kind === 'dpad' ? ' is-dpad' : ''}${state.vpadEditMode ? ' is-editing' : ''}`;
    el.style.left = `${(ctrl.x * 100).toFixed(2)}%`;
    el.style.top = `${(ctrl.y * 100).toFixed(2)}%`;
    el.style.opacity = String(layout.opacity ?? 0.8);
    el.style.transform = `translate(-50%, -50%) scale(${ctrl.scale || 1})`;

    let knob = null;
    if (ctrl.kind === 'stick' || ctrl.kind === 'dpad') {
      knob = document.createElement('div');
      knob.className = 'vpad-stick-knob';
      el.appendChild(knob);
    } else {
      let labelText = ctrl.label;
      if (layout.abxySwap && ctrl.id === 'confirm') labelText = 'B / 取消';
      else if (layout.abxySwap && ctrl.id === 'cancel') labelText = 'A / 确认';
      el.textContent = labelText;
    }

    if (state.vpadEditMode) {
      const del = document.createElement('button');
      del.type = 'button';
      del.className = 'vpad-ctrl-del';
      del.textContent = '×';
      del.addEventListener('pointerdown', (e) => e.stopPropagation());
      del.addEventListener('click', (e) => {
        e.stopPropagation();
        state.vpadLayout = saveVpadLayout(gameKey, removeVpadControl(state.vpadLayout, ctrl.id));
        renderVpadLayout();
      });
      el.appendChild(del);

      let dragPid = null;
      el.addEventListener('pointerdown', (e) => {
        e.preventDefault();
        dragPid = e.pointerId;
        try { el.setPointerCapture?.(e.pointerId); } catch {}
      });
      el.addEventListener('pointermove', (e) => {
        if (e.pointerId !== dragPid) return;
        e.preventDefault();
        const w = window.innerWidth || 1;
        const h = window.innerHeight || 1;
        const nx = Math.max(0.06, Math.min(0.94, e.clientX / w));
        const ny = Math.max(0.14, Math.min(0.90, e.clientY / h));
        el.style.left = `${(nx * 100).toFixed(2)}%`;
        el.style.top = `${(ny * 100).toFixed(2)}%`;
        state.vpadLayout = updateVpadControl(state.vpadLayout, ctrl.id, { x: nx, y: ny });
      });
      const finishDrag = (e) => {
        if (e.pointerId !== dragPid) return;
        dragPid = null;
        state.vpadLayout = saveVpadLayout(gameKey, state.vpadLayout);
      };
      el.addEventListener('pointerup', finishDrag);
      el.addEventListener('pointercancel', finishDrag);
    } else if (ctrl.kind === 'stick' || ctrl.kind === 'dpad') {
      state.vpadCustomControllers.push(bindStickControl(el, knob, ctrl.keys));
    } else if (ctrl.kind === 'toggle_skip') {
      el.addEventListener('pointerdown', (e) => {
        e.preventDefault();
        const next = !state.ctrlSkipOn;
        state.activeRuntime?.setCtrlSkip(next);
        updateCtrlSkipUi(next);
      });
    } else if (ctrl.kind === 'hide_hud') {
      el.addEventListener('pointerdown', (e) => {
        e.preventDefault();
        updateHudCollapsed(!state.hudCollapsed);
      });
    } else {
      let code = ctrl.code || 'Enter';
      let key = ctrl.key || 'Enter';
      let keyCode = ctrl.keyCode || 13;
      let rightClick = Boolean(ctrl.rightClick);
      if (layout.abxySwap && ctrl.id === 'confirm') {
        code = 'Escape'; key = 'Escape'; keyCode = 27; rightClick = true;
      } else if (layout.abxySwap && ctrl.id === 'cancel') {
        code = 'Enter'; key = 'Enter'; keyCode = 13; rightClick = false;
      }
      state.vpadCustomControllers.push(bindHoldKeyButton(el, code, key, keyCode, { rightClick }));
    }

    els.vpadCustomLayer.appendChild(el);
  }
}

const SR_ITEM_CATS = [
  { id: 0, key: 'mod.srCatAll' },
  { id: 1, key: 'mod.srCatConsumable' },
  { id: 2, key: 'mod.srCatEquip' },
  { id: 3, key: 'mod.srCatFixed' },
  { id: 9, key: 'mod.srCatEvent' },
  { id: -1, key: 'mod.srCatOwned' },
];

function srItemTypeText(type) {
  if (type === 1) return t('mod.srCatConsumable');
  if (type === 2) return t('mod.srCatEquip');
  if (type === 3) return t('mod.srCatFixed');
  if (type === 9) return t('mod.srCatEvent');
  return t('mod.srCatOther');
}

const UNIFIED_PICKER_GAMES = new Set([
  'sengokurance',
  'dohnadohna',
  'evenicle',
  'eveniclerance',
  'eveniclegaiden',
  'evenicle2',
  'evenicle2rance',
  'rance01',
  'rance03',
  'rance10',
]);

function unifiedCategoryLabel(cat, type, isSr) {
  if (isSr) return srItemTypeText(type);
  if (cat === 'consumable') return t('mod.srCatConsumable');
  if (cat === 'equip') return t('mod.srCatEquip');
  if (cat === 'badge') return t('mod.catBadge');
  if (cat === 'card') return t('mod.catCard');
  if (cat === 'key') return t('mod.srCatEvent');
  return t('mod.catItem');
}

function renderSrItemsPicker(detectedIdOverride = null) {
  if (!els.modSrItemsSection) return;
  const rt = state.activeRuntime;
  const detectedId = detectedIdOverride ?? (rt?.getModifierGame?.() || '');
  const live = rt?.getModifierState?.();
  const hasModItems = Boolean(live && live.inGame && Array.isArray(live.modItems));
  if (!rt || (!UNIFIED_PICKER_GAMES.has(detectedId) && !hasModItems)) {
    els.modSrItemsSection.hidden = true;
    return;
  }

  const isCardMode = live?.modItemKind === 'card' || detectedId === 'rance10';
  const isSr = detectedId === 'sengokurance';
  const headingEl = els.modSrItemsSection.querySelector('.setting-heading');
  if (headingEl) headingEl.textContent = t(isCardMode ? 'mod.cardsTitle' : 'mod.srItemsTitle');
  if (els.modSrItemsSearch) {
    els.modSrItemsSearch.placeholder = t(isCardMode ? 'mod.cardsSearch' : 'mod.srItemsSearch');
  }

  els.modSrItemsSection.hidden = false;
  if (els.modSrItemsSearch && document.activeElement !== els.modSrItemsSearch) {
    els.modSrItemsSearch.value = state.srItemSearch;
  }

  const rawItems =
    live && live.inGame
      ? Array.isArray(live.modItems)
        ? live.modItems
        : Array.isArray(live.srItems)
          ? live.srItems
          : []
      : [];
  const useUnified = Boolean(live && live.inGame && Array.isArray(live.modItems));

  if (rawItems.length === 0) {
    if (els.modSrItemsSummary) els.modSrItemsSummary.textContent = '';
    if (els.modSrItemsCats) els.modSrItemsCats.innerHTML = '';
    if (els.modSrItemsList) {
      els.modSrItemsList.innerHTML = '';
      const empty = document.createElement('div');
      empty.className = 'save-empty';
      empty.textContent = t(isCardMode ? 'mod.cardsNotInGame' : 'mod.srItemsNotInGame');
      els.modSrItemsList.appendChild(empty);
    }
    return;
  }

  const items = rawItems
    .filter((it) => it && String(it.name || '').trim().length > 0 && (useUnified ? String(it.id || '').length > 0 : Number(it.itemId) >= 1))
    .map((it) => {
      const key = useUnified ? String(it.id) : String(Number(it.itemId) | 0);
      const itemId = Number(it.itemId ?? 0) | 0;
      const liveCnt = Number(it.count) | 0;
      const opt = state.srItemOptimistic[key];
      const count = typeof opt === 'number' ? opt : liveCnt;
      const maxCount = Math.max(1, Number(it.maxCount ?? (it.stackable ? 99 : 1)) | 0);
      const category = String(it.category || (isSr ? (it.type === 1 ? 'consumable' : it.type === 2 ? 'equip' : 'key') : 'item'));
      return {
        key,
        itemId,
        name: String(it.name || '').trim(),
        desc: String(it.desc || '').trim(),
        type: Number(it.type) | 0,
        category,
        count,
        maxCount,
        stackable: Boolean(it.stackable),
        owner: count === 0 ? '' : String(it.owner || '').trim(),
        atk: it.atk != null ? Number(it.atk) | 0 : null,
        hp: it.hp != null ? Number(it.hp) | 0 : null,
      };
    });

  const cats = isSr
    ? SR_ITEM_CATS.map((c) => ({ id: String(c.id), label: t(c.key) }))
    : [
        { id: 'all', label: t('mod.srCatAll') },
        ...Array.from(new Set(items.map((it) => it.category))).map((cat) => ({
          id: `cat:${cat}`,
          label: unifiedCategoryLabel(cat, 0, false),
        })),
        { id: 'owned', label: t('mod.srCatOwned') },
      ];
  const curCat = String(state.srItemCategory ?? (isSr ? '0' : 'all'));
  const validCat = cats.some((c) => c.id === curCat) ? curCat : cats[0].id;
  if (validCat !== curCat) state.srItemCategory = isSr ? 0 : 'all';

  if (els.modSrItemsCats) {
    els.modSrItemsCats.innerHTML = '';
    for (const cat of cats) {
      const pill = document.createElement('button');
      pill.type = 'button';
      const active = validCat === cat.id;
      pill.className = active ? 'filter-pill is-active' : 'filter-pill';
      pill.setAttribute('aria-pressed', active ? 'true' : 'false');
      pill.textContent = cat.label;
      pill.addEventListener('click', () => {
        state.srItemCategory = isSr ? Number(cat.id) : cat.id;
        renderSrItemsPicker(detectedId);
      });
      els.modSrItemsCats.appendChild(pill);
    }
  }

  const q = state.srItemSearch.trim().toLowerCase();
  const ownedCount = items.filter((it) => it.count > 0).length;
  const filtered = items.filter((it) => {
    let catOk = true;
    if (isSr) {
      const cid = Number(validCat);
      catOk = cid === 0 ? true : cid === -1 ? it.count > 0 : it.type === cid;
    } else if (validCat === 'owned') {
      catOk = it.count > 0;
    } else if (validCat.startsWith('cat:')) {
      catOk = it.category === validCat.slice(4);
    }
    if (!catOk) return false;
    if (!q) return true;
    const idStr = String(it.itemId || '');
    return (
      it.name.toLowerCase().includes(q) ||
      it.desc.toLowerCase().includes(q) ||
      it.key.toLowerCase().includes(q) ||
      (idStr && (idStr === q || `#${idStr}` === q))
    );
  });

  if (els.modSrItemsSummary) {
    els.modSrItemsSummary.textContent = t('mod.srItemsSummary', {
      owned: ownedCount,
      total: items.length,
      shown: filtered.length,
    });
  }

  if (!els.modSrItemsList) return;
  els.modSrItemsList.innerHTML = '';
  if (filtered.length === 0) {
    const empty = document.createElement('div');
    empty.className = 'save-empty';
    empty.textContent = t(isCardMode ? 'mod.cardsEmpty' : 'mod.srItemsEmpty');
    els.modSrItemsList.appendChild(empty);
    return;
  }

  const sendItemCount = (item, nextCount) => {
    const clamped = Math.max(0, Math.min(item.maxCount, nextCount | 0));
    state.srItemOptimistic[item.key] = clamped;
    const payload = useUnified
      ? { modItemEdit: { id: item.key, count: clamped } }
      : { srItemEdit: { itemId: item.itemId, count: clamped } };
    rt.applyModifierAction?.(JSON.stringify(payload));
    showToast(
      clamped === 0
        ? `${t('mod.srRemove')}: ${item.name}`
        : item.stackable
          ? `${item.name} → ×${clamped}`
          : `${t('mod.srGive')}: ${item.name}`
    );
    renderSrItemsPicker(detectedId);
    setTimeout(() => {
      if (state.srItemOptimistic[item.key] === clamped) {
        delete state.srItemOptimistic[item.key];
      }
      if (!els.panelModal.hidden && state.panelActiveTab === 'modifier') {
        renderSrItemsPicker(detectedId);
      }
    }, 350);
  };

  for (const item of filtered.slice(0, 200)) {
    const card = document.createElement('div');
    card.className = item.count > 0 ? 'mod-sr-item-card is-owned' : 'mod-sr-item-card';

    const top = document.createElement('div');
    top.className = 'mod-sr-item-top';
    const title = document.createElement('span');
    title.textContent = item.itemId > 0 && isSr ? `#${item.itemId} ${item.name}` : item.name;
    const status = document.createElement('span');
    status.className = 'mod-sr-item-status';
    status.textContent =
      item.count <= 0 ? t('mod.srNotOwned') : item.stackable ? `×${item.count}` : t('mod.srOwned');
    top.append(title, status);
    card.appendChild(top);

    const metaParts = [unifiedCategoryLabel(item.category, item.type, isSr)];
    if (item.atk != null && item.hp != null) metaParts.push(`ATK ${item.atk} · HP ${item.hp}`);
    if (item.owner) metaParts.push(t('mod.srEquippedBy', { owner: item.owner }));
    if (item.desc) metaParts.push(item.desc);
    const meta = document.createElement('div');
    meta.className = 'mod-sr-item-meta';
    meta.textContent = metaParts.join(' · ');
    card.appendChild(meta);

    const actRow = document.createElement('div');
    actRow.className = 'mod-sr-item-actions';
    const mkBtn = (label, cls, disabled, onClick) => {
      const b = document.createElement('button');
      b.type = 'button';
      b.className = `btn ${cls} mod-sr-item-btn`;
      b.textContent = label;
      b.disabled = disabled;
      b.addEventListener('click', onClick);
      return b;
    };
    const cap99 = Math.min(99, item.maxCount);
    if (item.stackable) {
      actRow.append(
        mkBtn('+1', 'btn-primary', item.count >= item.maxCount, () => sendItemCount(item, item.count + 1)),
        mkBtn('+10', 'btn-secondary', item.count >= item.maxCount, () => sendItemCount(item, item.count + 10)),
        mkBtn(String(cap99), 'btn-secondary', item.count >= cap99, () => sendItemCount(item, cap99)),
        mkBtn(t('mod.srClear'), 'btn-ghost btn-remove', item.count <= 0, () => sendItemCount(item, 0))
      );
    } else if (item.count > 0) {
      actRow.append(mkBtn(t('mod.srRemove'), 'btn-ghost btn-remove', false, () => sendItemCount(item, 0)));
    } else {
      actRow.append(mkBtn(t('mod.srGive'), 'btn-primary', false, () => sendItemCount(item, 1)));
    }
    card.appendChild(actRow);
    els.modSrItemsList.appendChild(card);
  }
}

/* ==========================================================================
   Optional Online Resources Center & Per-Game Official / Online Extensions
   ========================================================================== */
function syncModalOpenClass() {
  if (typeof document === 'undefined' || !document.body) return;
  const anyOpen =
    (els.saveModal && !els.saveModal.hidden) ||
    (els.panelModal && !els.panelModal.hidden) ||
    (els.gameSettingsModal && !els.gameSettingsModal.hidden) ||
    (els.onlineModal && !els.onlineModal.hidden) ||
    (els.officialModal && !els.officialModal.hidden);
  document.body.classList.toggle('has-open-modal', Boolean(anyOpen));
}

async function renderOfficialModalContent(game, modalGen) {
  if (!els.officialGameSection || !els.officialGameHeading || !els.officialGameLinks) return;
  els.officialGameLinks.innerHTML = '';
  if (!game) {
    els.officialGameSection.hidden = true;
    return;
  }
  const catalog = await ensureCatalogLoaded();
  if (state.officialModalGen !== modalGen) return;
  const catalogId = matchCatalogGameId(game, [], catalog);
  const lang = getLang();
  const stores = catalogId ? getOfficialStoresForGame(catalogId, catalog, lang) : [];
  if (stores.length === 0) {
    els.officialGameSection.hidden = true;
    return;
  }
  els.officialGameHeading.textContent = t('official.gameHeading', { title: game.title || game.gameId || catalogId });
  for (const s of stores) {
    const a = createSafeExternalLink(s.url, s.label);
    if (a) els.officialGameLinks.appendChild(a);
  }
  els.officialGameSection.hidden = false;
}

function openOfficialModal(game = null) {
  if (!els.officialModal) return;
  const modalGen = ++state.officialModalGen;
  state.officialModalGame = game || null;
  if (els.officialGameSection) els.officialGameSection.hidden = true;
  if (els.officialGameLinks) els.officialGameLinks.innerHTML = '';
  els.officialModal.hidden = false;
  syncModalOpenClass();
  if (game) {
    renderOfficialModalContent(game, modalGen);
  }
}

function closeOfficialModal() {
  if (!els.officialModal) return;
  state.officialModalGen += 1;
  state.officialModalGame = null;
  els.officialModal.hidden = true;
  syncModalOpenClass();
}

function syncOnlineNavUi() {
  const consented = isOnlineConsentGranted(state.onlineSettings);
  els.btnOnlineCenter?.classList.toggle('is-enabled', consented);
  if (els.navOnlineDot) {
    els.navOnlineDot.hidden = !consented;
  }
}

async function ensureCatalogLoaded() {
  if (state.catalog) return state.catalog;
  try {
    state.catalog = await loadWebCatalog();
    return state.catalog;
  } catch {
    return null;
  }
}

function getCatalogEntry(catalogId) {
  if (!catalogId || !state.catalog?.games) return null;
  const norm = normalizeCatalogGameId(catalogId);
  return (
    state.catalog.games.find(
      (g) => g.id === catalogId || g.slug === catalogId || normalizeCatalogGameId(g.id) === norm,
    ) || null
  );
}

function getCatalogTitle(entry, lang = getLang()) {
  if (!entry) return '';
  return entry.titles?.[lang] || entry.titles?.zh || entry.titles?.en || entry.titles?.ja || entry.id;
}

function createSafeExternalLink(url, label, className = 'gs-store-link') {
  if (typeof url !== 'string' || !/^https?:\/\//i.test(url)) return null;
  const a = document.createElement('a');
  a.className = className;
  a.href = url;
  a.target = '_blank';
  a.rel = 'noopener noreferrer';
  a.textContent = label;
  return a;
}

async function refreshOnlineCacheStats() {
  if (!els.onlineCacheStats) return;
  try {
    const store = getSharedRemoteChunkStore(state.onlineSettings.cacheLimitMb);
    const stats = await store.getStats();
    els.onlineCacheStats.textContent = t('online.cacheStats', {
      used: formatBytes(stats.totalBytes || 0),
      limit: formatBytes(stats.maxBytes || state.onlineSettings.cacheLimitMb * 1024 * 1024),
      chunks: stats.entries || 0,
    });
  } catch {
    els.onlineCacheStats.textContent = '';
  }
}

function renderOnlineSettingsPane() {
  const consented = isOnlineConsentGranted(state.onlineSettings);
  const lang = getLang();
  if (els.onlineStatusLabel) {
    els.onlineStatusLabel.textContent = t(consented ? 'online.statusOn' : 'online.statusOff');
  }
  const statusBar = els.onlineStatusLabel?.closest('.online-status-bar');
  statusBar?.classList.toggle('is-enabled', consented);
  if (els.btnOnlineDisable) els.btnOnlineDisable.hidden = !consented;
  if (els.btnOnlineCancel) els.btnOnlineCancel.hidden = consented;
  if (els.btnOnlineAccept) els.btnOnlineAccept.hidden = consented;
  if (els.onlineTermsBox) {
    els.onlineTermsBox.textContent = ONLINE_TERMS[lang] || ONLINE_TERMS.zh;
  }
  if (els.onlineCdnInput) {
    els.onlineCdnInput.value = state.onlineSettings.cdnBaseUrl || DEFAULT_CDN_BASE_URL;
  }
  if (els.onlineCacheLimit) {
    els.onlineCacheLimit.value = String(state.onlineSettings.cacheLimitMb || 512);
  }
  if (els.onlinePreloadMode) {
    els.onlinePreloadMode.value = state.onlineSettings.streamPreloadMode || 'balanced';
  }
  if (els.onlinePreloadThreads) {
    els.onlinePreloadThreads.value = String(state.onlineSettings.streamPreloadThreads || 0);
  }
  refreshOnlineCacheStats();
}

function selectOnlineTab(tab) {
  const consented = isOnlineConsentGranted(state.onlineSettings);
  if (tab === 'catalog' && !consented) {
    showToast(t('online.consentRequired'), { duration: 3600 });
    tab = 'settings';
  }
  state.onlineActiveTab = tab;
  for (const btn of document.querySelectorAll('[data-online-tab]')) {
    const active = btn.dataset.onlineTab === tab;
    btn.classList.toggle('is-active', active);
    btn.setAttribute('aria-selected', active ? 'true' : 'false');
  }
  if (els.onlinePaneCatalog) els.onlinePaneCatalog.hidden = tab !== 'catalog';
  if (els.onlinePaneSettings) els.onlinePaneSettings.hidden = tab !== 'settings';
  if (tab === 'catalog') {
    renderOnlineCatalog();
  } else {
    renderOnlineSettingsPane();
  }
}

async function openOnlineModal(preferredTab = null) {
  if (!els.onlineModal) return;
  const consented = isOnlineConsentGranted(state.onlineSettings);
  const tab = preferredTab || (consented ? 'catalog' : 'settings');
  els.onlineModal.hidden = false;
  syncModalOpenClass();
  selectOnlineTab(tab);
}

function closeOnlineModal() {
  if (!els.onlineModal) return;
  els.onlineModal.hidden = true;
  syncModalOpenClass();
}

export function launchCatalogEntrySync({
  entry,
  existing = null,
  uiLang = getLang(),
  closeModal = closeOnlineModal,
  launch = startGame,
  saveGame = saveLibraryGame,
  refresh = refreshLibrary,
  isLaunching = () => state.launching,
  isBusy = () => state.launching || Boolean(state.activeRuntime),
  isModalHidden = () => Boolean(els.onlineModal?.hidden),
}) {
  if (isModalHidden() || isBusy()) return null;
  const record = existing || createStreamingLibraryRecord(entry, uiLang);
  closeModal();
  let initialPersist = null;
  launch(record, { getInitialPersist: () => initialPersist });
  if (!existing && isLaunching()) {
    initialPersist = Promise.resolve()
      .then(() => saveGame(record))
      .then(() => refresh())
      .catch(() => {});
  }
  return { record, initialPersist };
}

function renderOnlineEnginePills() {
  for (const btn of document.querySelectorAll('.filter-pill[data-online-engine]')) {
    const active = btn.dataset.onlineEngine === state.onlineFilterEngine;
    btn.classList.toggle('is-active', active);
    btn.setAttribute('aria-pressed', active ? 'true' : 'false');
  }
}

async function renderOnlineCatalog() {
  if (!els.onlineCatalogList) return;
  renderOnlineEnginePills();
  if (!state.catalog) {
    els.onlineCatalogMeta.textContent = t('online.catalogLoading');
    els.onlineCatalogList.innerHTML = '';
    const loaded = await ensureCatalogLoaded();
    if (!loaded) {
      els.onlineCatalogMeta.textContent = t('online.catalogError', { reason: 'catalog.json' });
      return;
    }
  }

  const lang = getLang();
  const allGames = state.catalog.games || [];
  const q = state.onlineSearch.trim().toLowerCase();
  let list = allGames.filter((entry) => {
    if (state.onlineFilterEngine !== 'all' && entry.engine !== state.onlineFilterEngine) return false;
    if (state.onlineOnlyCn && !entry.hasChinese) return false;
    if (!q) return true;
    const hay = [
      entry.id,
      entry.slug,
      entry.titles?.zh,
      entry.titles?.en,
      entry.titles?.ja,
      ...(entry.aliases || []),
    ]
      .filter(Boolean)
      .join(' ')
      .toLowerCase();
    return hay.includes(q);
  });

  if (state.onlineSort === 'rating') {
    list = [...list].sort((a, b) => (Number(b.rating) || 0) - (Number(a.rating) || 0));
  } else if (state.onlineSort === 'date') {
    list = [...list].sort((a, b) => String(b.releaseDate || '').localeCompare(String(a.releaseDate || '')));
  } else if (state.onlineSort === 'size') {
    list = [...list].sort((a, b) => (Number(a.sizeBytes) || 0) - (Number(b.sizeBytes) || 0));
  }

  els.onlineCatalogMeta.textContent = t('online.catalogMeta', {
    shown: list.length,
    total: allGames.length,
  });
  els.onlineCatalogList.innerHTML = '';

  if (list.length === 0) {
    const empty = document.createElement('p');
    empty.className = 'save-empty';
    empty.textContent = t('online.catalogEmpty');
    els.onlineCatalogList.appendChild(empty);
    return;
  }

  const libByCatalogId = new Map();
  for (const g of state.games) {
    if (g.catalogGameId) libByCatalogId.set(g.catalogGameId, g);
  }
  const opfsOk = isOpfsSupported();
  const frag = document.createDocumentFragment();

  for (const entry of list) {
    const existing = libByCatalogId.get(entry.id) || null;
    const isOffline = existing && existing.sourceType === 'opfs';
    const card = document.createElement('article');
    card.className = 'online-card';

    const top = document.createElement('div');
    top.className = 'online-card-top';
    const tags = document.createElement('div');
    tags.className = 'online-card-tags';

    const engBadge = document.createElement('span');
    engBadge.className = `badge badge-engine badge-${entry.engine}`;
    engBadge.textContent = engineDisplayName(entry.engine);
    tags.appendChild(engBadge);

    if (entry.hasChinese) {
      const cnBadge = document.createElement('span');
      cnBadge.className = 'badge badge-saves';
      cnBadge.textContent = t('online.cnTag');
      tags.appendChild(cnBadge);
    }
    if (entry.hasUncensored) {
      const uncBadge = document.createElement('span');
      uncBadge.className = 'badge badge-overlay';
      uncBadge.textContent = t('online.uncensoredTag');
      tags.appendChild(uncBadge);
    }
    if (entry.hasMods) {
      const modBadge = document.createElement('span');
      modBadge.className = 'badge badge-source';
      modBadge.textContent = t('online.modsTag');
      tags.appendChild(modBadge);
    }
    top.appendChild(tags);

    if (isOffline) {
      const st = document.createElement('span');
      st.className = 'badge badge-saves';
      st.textContent = t('online.offlineReady');
      top.appendChild(st);
    } else if (existing) {
      const st = document.createElement('span');
      st.className = 'badge badge-src-online-stream';
      st.textContent = t('online.inLibrary');
      top.appendChild(st);
    }

    const title = getCatalogTitle(entry, lang);
    const titleEl = document.createElement('h4');
    titleEl.className = 'online-card-title';
    titleEl.textContent = title;
    titleEl.title = title;

    const metaParts = [];
    if (entry.sizeBytes > 0) metaParts.push(formatBytes(entry.sizeBytes));
    if (entry.releaseDate) metaParts.push(entry.releaseDate);
    if (entry.rating > 0) metaParts.push(`★ ${(Number(entry.rating) / 10).toFixed(2)}`);
    const metaEl = document.createElement('div');
    metaEl.className = 'online-card-meta';
    metaEl.textContent = metaParts.join(' · ');

    const actions = document.createElement('div');
    actions.className = 'online-card-actions';

    const playBtn = document.createElement('button');
    playBtn.type = 'button';
    playBtn.className = 'btn btn-primary online-card-stream-btn';
    playBtn.textContent = existing ? t('online.playNow') : t('online.streamPlay');
    playBtn.addEventListener('click', () => {
      launchCatalogEntrySync({ entry, existing });
    });
    actions.appendChild(playBtn);

    if (!isOffline && opfsOk) {
      const dlBtn = document.createElement('button');
      dlBtn.type = 'button';
      dlBtn.className = 'btn btn-secondary';
      dlBtn.textContent = t('online.downloadOffline');
      dlBtn.disabled = state.onlineDownloadBusy;
      dlBtn.addEventListener('click', () => startOfflineDownload(entry));
      actions.appendChild(dlBtn);
    }

    const stores = getOfficialStoresForGame(entry.id, state.catalog, lang);
    if (stores.length > 0) {
      const link = createSafeExternalLink(stores[0].url, t('online.official'), 'btn btn-ghost');
      if (link) {
        link.title = stores[0].label;
        actions.appendChild(link);
      }
    }

    card.append(top, titleEl, metaEl, actions);
    frag.appendChild(card);
  }
  els.onlineCatalogList.appendChild(frag);
}

async function startOfflineDownload(catalogEntry) {
  if (!isOnlineConsentGranted(state.onlineSettings)) {
    showToast(t('online.consentRequired'), { duration: 3600 });
    openOnlineModal('settings');
    return;
  }
  if (state.onlineDownloadBusy) return;
  state.onlineDownloadBusy = true;
  state.onlineDownloadAbort = new AbortController();
  const title = getCatalogTitle(catalogEntry, getLang());

  if (els.onlineDlBanner) {
    els.onlineDlBanner.hidden = false;
    els.onlineDlLabel.textContent = t('online.downloadingTitle', { title });
    els.onlineDlBar.style.width = '0%';
    els.onlineDlDetail.textContent = '';
  }
  if (!els.onlineModal.hidden && state.onlineActiveTab === 'catalog') {
    renderOnlineCatalog();
  }

  try {
    const record = await downloadOnlineGameOffline(catalogEntry, {
      cdnBaseUrl: state.onlineSettings.cdnBaseUrl,
      uiLang: getLang(),
      signal: state.onlineDownloadAbort.signal,
      onProgress: (p) => {
        if (!els.onlineDlBar || !els.onlineDlDetail) return;
        const pct = p.total > 0 ? Math.min(100, Math.round((p.done / p.total) * 100)) : 0;
        els.onlineDlBar.style.width = `${pct}%`;
        els.onlineDlDetail.textContent = t('online.downloadingDetail', {
          done: formatBytes(p.done || 0),
          total: formatBytes(p.total || 0),
          filesDone: p.filesDone || 0,
          filesTotal: p.filesTotal || 0,
          file: p.currentFile || '',
        });
      },
    });
    const prev = state.games.find((g) => g.id === record.id);
    const merged = prev
      ? {
          ...record,
          title: prev.title || record.title,
          encoding: prev.encoding || record.encoding,
          customFontName: prev.customFontName || null,
          onlineOverlays: prev.onlineOverlays || {},
          lastPlayedAt: prev.lastPlayedAt || 0,
        }
      : record;
    await saveLibraryGame(merged);
    await refreshLibrary();
    showToast(t('online.downloadComplete', { title: merged.title }), { duration: 4200 });
  } catch (err) {
    if (err?.name === 'AbortError') {
      showToast(t('online.downloadCancelled'), { duration: 3600 });
    } else if (err?.code === 'STORAGE_QUOTA_LOW') {
      showToast(
        t('online.quotaLow', {
          need: formatBytes(err.requiredBytes || 0),
          free: formatBytes(err.freeBytes || 0),
        }),
        { duration: 5500 },
      );
    } else {
      showToast(t('online.failed', { reason: err?.message || String(err) }), { duration: 4800 });
    }
  } finally {
    state.onlineDownloadBusy = false;
    state.onlineDownloadAbort = null;
    if (els.onlineDlBanner) els.onlineDlBanner.hidden = true;
    if (!els.onlineModal.hidden && state.onlineActiveTab === 'catalog') {
      renderOnlineCatalog();
    }
  }
}

function clearRance10UidConfirm() {
  state.editingUidConfirm = null;
  if (state.editingUidConfirmTimer) {
    clearTimeout(state.editingUidConfirmTimer);
    state.editingUidConfirmTimer = null;
  }
  if (els.btnGsR10UidGenerate) els.btnGsR10UidGenerate.textContent = t('gameSettings.r10UidGenerate');
  if (els.btnGsR10UidClear) els.btnGsR10UidClear.textContent = t('gameSettings.r10UidClear');
}

function armRance10UidConfirm(kind) {
  clearRance10UidConfirm();
  state.editingUidConfirm = kind;
  if (kind === 'generate' && els.btnGsR10UidGenerate) {
    els.btnGsR10UidGenerate.textContent = t('gameSettings.r10UidGenerateConfirm');
  } else if (kind === 'clear' && els.btnGsR10UidClear) {
    els.btnGsR10UidClear.textContent = t('gameSettings.r10UidClearConfirm');
  }
  state.editingUidConfirmTimer = setTimeout(() => {
    clearRance10UidConfirm();
  }, 4000);
}

function setGameSettingsSubpage(subpage = 'main') {
  clearRance10UidConfirm();
  const isUid = subpage === 'r10-uid';
  if (els.gsPageMain) els.gsPageMain.hidden = isUid;
  if (els.gsPageR10Uid) els.gsPageR10Uid.hidden = !isUid;
  if (els.gameSettingsTitle) {
    els.gameSettingsTitle.textContent = t(isUid ? 'gameSettings.r10UidTitle' : 'gameSettings.title');
  }
  const dialog = els.gameSettingsModal?.querySelector('.modal-dialog');
  if (dialog) dialog.scrollTop = 0;
}

function applyRance10UidView(uidState, { syncInput = true } = {}) {
  state.editingUidState = uidState;
  if (!els.gsR10UidGroup) return;
  if (!uidState) {
    els.gsR10UidGroup.hidden = true;
    setGameSettingsSubpage('main');
    return;
  }
  els.gsR10UidGroup.hidden = false;
  let label = t('gameSettings.r10UidUnset');
  let warn = false;
  if (uidState.isLaunchConfigConflict) {
    label = t('gameSettings.r10UidConflict');
    warn = true;
  } else if (uidState.hasUid) {
    label = t('gameSettings.r10UidValue', { uid: uidState.uid });
  } else if (uidState.isMalformed) {
    label = t('gameSettings.r10UidMalformed');
    warn = true;
  }
  if (els.gsR10UidSummary) {
    els.gsR10UidSummary.textContent = label;
    els.gsR10UidSummary.classList.toggle('is-warning', warn);
  }
  if (els.gsR10UidValue) {
    els.gsR10UidValue.textContent = label;
    els.gsR10UidValue.classList.toggle('is-warning', warn);
  }
  let bindLabel = t('gameSettings.r10UidBindNone');
  if (uidState.isBoundLocally) {
    bindLabel = t('gameSettings.r10UidBindCached');
  } else if (uidState.hasBound) {
    bindLabel = t('gameSettings.r10UidBindMismatch', { uid: uidState.boundUid });
  }
  if (els.gsR10UidSummaryBind) {
    els.gsR10UidSummaryBind.textContent = bindLabel;
  }
  if (els.gsR10UidBind) {
    els.gsR10UidBind.textContent = bindLabel;
  }
  if (syncInput && els.gsR10UidInput) {
    els.gsR10UidInput.value = uidState.uid || '';
  }
  const locked = Boolean(uidState.isLaunchConfigConflict);
  if (els.gsR10UidInput) els.gsR10UidInput.disabled = locked;
  if (els.btnGsR10UidSave) els.btnGsR10UidSave.disabled = locked;
  if (els.btnGsR10UidCopy) els.btnGsR10UidCopy.disabled = !uidState.hasUid;
  if (els.btnGsR10UidGenerate) els.btnGsR10UidGenerate.disabled = locked;
  if (els.btnGsR10UidResetBind) els.btnGsR10UidResetBind.disabled = !uidState.hasBoundFile;
  if (els.btnGsR10UidClear) {
    els.btnGsR10UidClear.disabled = locked || (!uidState.hasUidFile && !uidState.hasBoundFile);
  }
}

async function renderGameSettingsRance10Uid(game, catalogId, modalGen = state.editingModalGen, { syncInput = true } = {}) {
  if (!els.gsR10UidGroup) return;
  if (!isRance10GameRecord(game, catalogId)) {
    state.editingUidState = null;
    els.gsR10UidGroup.hidden = true;
    return;
  }
  const editingId = game.id;
  try {
    const uidState = await readRance10UidState(game.saveKey);
    if (state.editingModalGen !== modalGen || state.editingGameId !== editingId) return;
    applyRance10UidView(uidState, { syncInput });
  } catch {
    if (state.editingModalGen !== modalGen || state.editingGameId !== editingId) return;
    els.gsR10UidGroup.hidden = true;
  }
}

function resetGameSettingsOnlineRows() {
  setGameSettingsSubpage('main');
  state.editingUidState = null;
  if (els.gsR10UidGroup) els.gsR10UidGroup.hidden = true;
  if (els.gsR10UidInput) els.gsR10UidInput.value = '';
  if (els.gsOfficialGroup) els.gsOfficialGroup.hidden = true;
  if (els.gsStoreLinks) els.gsStoreLinks.innerHTML = '';
  if (els.gsOnlineGroup) els.gsOnlineGroup.hidden = true;
  if (els.gsOnlinePromptRow) els.gsOnlinePromptRow.hidden = true;
  if (els.gsAllCgRow) els.gsAllCgRow.hidden = true;
  if (els.btnGsRestoreBackup) els.btnGsRestoreBackup.hidden = true;
  if (els.gsUncensoredRow) els.gsUncensoredRow.hidden = true;
  if (els.gsModsRow) els.gsModsRow.hidden = true;
  if (els.btnGsModsRemove) els.btnGsModsRemove.hidden = true;
  if (els.gsModsList) {
    els.gsModsList.hidden = true;
    els.gsModsList.innerHTML = '';
  }
  if (els.gsOfflineRow) els.gsOfflineRow.hidden = true;
}

async function renderGameSettingsOnlineSection(game, catalogId, modalGen = state.editingModalGen) {
  const editingId = game.id;
  renderGameSettingsRance10Uid(game, catalogId, modalGen);
  const catalog = await ensureCatalogLoaded();
  if (state.editingModalGen !== modalGen || state.editingGameId !== editingId) return;

  const lang = getLang();
  // Official store links ("支持正版") — powered purely by local static catalog.json
  if (els.gsOfficialGroup && els.gsStoreLinks) {
    const stores = getOfficialStoresForGame(catalogId, catalog, lang);
    els.gsStoreLinks.innerHTML = '';
    if (stores.length > 0) {
      for (const s of stores) {
        const a = createSafeExternalLink(s.url, s.label);
        if (a) els.gsStoreLinks.appendChild(a);
      }
      els.gsOfficialGroup.hidden = false;
    } else {
      els.gsOfficialGroup.hidden = true;
    }
  }

  if (!els.gsOnlineGroup) return;
  els.gsOnlineGroup.hidden = false;
  const consented = isOnlineConsentGranted(state.onlineSettings);

  if (!consented) {
    if (els.gsOnlinePromptRow) els.gsOnlinePromptRow.hidden = false;
    if (els.gsAllCgRow) els.gsAllCgRow.hidden = true;
    if (els.gsUncensoredRow) els.gsUncensoredRow.hidden = true;
    if (els.gsModsRow) els.gsModsRow.hidden = true;
    if (els.gsOfflineRow) els.gsOfflineRow.hidden = true;
    return;
  }

  if (els.gsOnlinePromptRow) els.gsOnlinePromptRow.hidden = true;
  const catEntry = getCatalogEntry(catalogId);
  const modBusy = state.modBusyGameId === game.id;

  // Render synchronous rows FIRST (Uncensored, Mods, Offline) so previous game's state
  // never lingers visibly while async All-CG manifest fetch is in flight.
  if (els.gsUncensoredRow) {
    if (catEntry?.hasUncensored) {
      els.gsUncensoredRow.hidden = false;
      const unc = game.onlineOverlays?.uncensored;
      const active = Boolean(unc?.enabled);
      els.gsUncensoredStatus.textContent = active
        ? t('online.uncensoredEnabled', { file: unc.fileName || '', size: formatBytes(unc.size || 0) })
        : t('online.uncensoredDisabled');
      els.btnGsUncensored.textContent = t(active ? 'online.disableUncensored' : 'online.enableUncensored');
      els.btnGsUncensored.className = active ? 'btn btn-ghost' : 'btn btn-secondary';
      els.btnGsUncensored.disabled = false;
    } else {
      els.gsUncensoredRow.hidden = true;
    }
  }

  if (els.gsModsRow) {
    if (catEntry?.hasMods) {
      els.gsModsRow.hidden = false;
      const isCnPatch = Boolean(catEntry.isCnPatch);
      if (els.gsModsHeading) {
        els.gsModsHeading.textContent = t(isCnPatch ? 'online.cnPatchTitle' : 'online.modsTitle');
      }
      const mod = game.onlineOverlays?.mod;
      if (mod) {
        const modeLabel = t(mod.mode === 'remote-store' ? 'online.modsModeStream' : 'online.modsModeOpfs');
        els.gsModsStatus.textContent = t('online.modsInstalled', { version: mod.version || mod.fileName, mode: modeLabel });
        if (els.btnGsModsRemove) {
          els.btnGsModsRemove.hidden = false;
          els.btnGsModsRemove.disabled = modBusy;
        }
      } else {
        els.gsModsStatus.textContent = t('online.modsNone');
        if (els.btnGsModsRemove) els.btnGsModsRemove.hidden = true;
      }
      if (els.btnGsModsLoad) els.btnGsModsLoad.disabled = modBusy;
      if (els.gsModsList) {
        els.gsModsList.hidden = true;
        els.gsModsList.innerHTML = '';
      }
    } else {
      els.gsModsRow.hidden = true;
    }
  }

  if (els.gsOfflineRow) {
    els.gsOfflineRow.hidden = !(game.sourceType === 'online-stream' && catEntry && isOpfsSupported());
    if (els.btnGsDownloadOffline) els.btnGsDownloadOffline.disabled = state.onlineDownloadBusy;
  }

  // Async row: All-CG Save manifest + backup check
  if (els.gsAllCgRow) {
    const normId = normalizeCatalogGameId(catalogId);
    if (normId) {
      els.gsAllCgRow.hidden = false;
      els.btnGsAllCg.disabled = true;
      els.gsAllCgStatus.textContent = '…';
      if (els.btnGsRestoreBackup) els.btnGsRestoreBackup.hidden = true;
      const [manifest, backupZip] = await Promise.all([
        fetchAllCgManifest(state.onlineSettings.cdnBaseUrl).catch(() => null),
        readSaveBackupZip(game.saveKey).catch(() => null),
      ]);
      if (state.editingModalGen !== modalGen || state.editingGameId !== editingId) return;
      const pack = manifest?.packsById?.get(normId) || null;
      if (pack) {
        els.gsAllCgStatus.textContent = t('online.allCgAvailable', { size: formatBytes(pack.size) });
        els.btnGsAllCg.disabled = false;
      } else {
        els.gsAllCgStatus.textContent = t('online.allCgUnavailable');
        els.btnGsAllCg.disabled = true;
      }
      if (els.btnGsRestoreBackup) els.btnGsRestoreBackup.hidden = !backupZip;
    } else {
      els.gsAllCgRow.hidden = true;
    }
  }
}

/* ==========================================================================
   Per-Game Launch Settings Modal
   ========================================================================== */
async function openGameSettingsModal(game) {
  const modalGen = ++state.editingModalGen;
  state.editingGameId = game.id;
  state.editingGameFontInfo = null;
  state.editingCatalogId = null;
  resetGameSettingsOnlineRows();
  els.gameSettingsSub.textContent = `${engineDisplayName(game.engine)} · ${game.gameId}`;
  els.gsTitleInput.value = game.title || '';
  els.gsEncodingGroup.hidden = game.engine === 'system3';
  els.gsEncodingSelect.value = game.encoding || 'auto';

  const [fontRow, catalog] = await Promise.all([
    getCustomFont(game.id).catch(() => null),
    ensureCatalogLoaded(),
  ]);
  if (state.editingModalGen !== modalGen || state.editingGameId !== game.id) return;

  if (fontRow) {
    state.editingGameFontInfo = { name: fontRow.name, size: fontRow.size };
    els.gsFontStatus.textContent = `${fontRow.name} (${formatBytes(fontRow.size)})`;
    els.btnGsFontClear.hidden = false;
  } else {
    els.gsFontStatus.textContent = t('gameSettings.fontDefault');
    els.btnGsFontClear.hidden = true;
  }

  const catalogId = matchCatalogGameId(game, [], catalog);
  state.editingCatalogId = catalogId;
  els.gameSettingsModal.hidden = false;
  syncModalOpenClass();
  renderGameSettingsOnlineSection(game, catalogId, modalGen);
}

function closeGameSettingsModal() {
  if (!els.gameSettingsModal) return;
  state.editingModalGen += 1;
  els.gameSettingsModal.hidden = true;
  resetGameSettingsOnlineRows();
  state.editingGameId = null;
  state.editingGameFontInfo = null;
  state.editingCatalogId = null;
  syncModalOpenClass();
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
  els.playerStreamIndicator = $('player-stream-indicator');
  els.playerPreloadPill = $('player-preload-pill');
  els.playerLoading = $('player-loading');
  els.playerLoadingText = $('player-loading-text');
  els.playerLoadingProgress = $('player-loading-progress');
  els.playerLoadingBar = $('player-loading-bar');
  els.speedSlider = $('speed-slider');
  els.speedValue = $('speed-value');
  els.btnMixer = $('btn-mixer');
  els.btnQuickSave = $('btn-quicksave');
  els.btnQuickRestart = $('btn-quick-restart');
  els.btnPlayerPanel = $('btn-player-panel');
  els.btnCtrlSkip = $('btn-ctrl-skip');
  els.btnScreenshot = $('btn-screenshot');
  els.btnVpad = $('btn-vpad');
  els.btnOrientation = $('btn-orientation');
  els.btnOrientationLabel = $('btn-orientation-label');
  els.btnSaveSync = $('btn-save-sync');
  els.btnSaveExport = $('btn-save-export');
  els.btnFullscreen = $('btn-fullscreen');
  els.btnBackLibrary = $('btn-back-library');
  els.btnHudCollapse = $('btn-hud-collapse');

  els.vpadOverlay = $('vpad-overlay');
  els.vpadDpad = $('vpad-dpad');
  els.vpadSkipBtn = $('vpad-skip');
  els.vpadHideHudBtn = $('vpad-hide-hud');
  els.vpadCustomLayer = $('vpad-custom-layer');
  els.btnVpadEdit = $('btn-vpad-edit');
  els.vpadEditTools = $('vpad-edit-tools');
  els.vpadAddSelect = $('vpad-add-select');
  els.btnVpadAdd = $('btn-vpad-add');
  els.vpadAbxySwap = $('vpad-abxy-swap');
  els.vpadOpacity = $('vpad-opacity');
  els.btnVpadReset = $('btn-vpad-reset');
  els.aiSubtitleBar = $('ai-subtitle-bar');

  els.saveModal = $('save-modal');
  els.saveList = $('save-list');
  els.saveEmpty = $('save-empty');
  els.webdavConfigSection = $('webdav-config-section');
  els.webdavUrl = $('webdav-url');
  els.webdavRemotePath = $('webdav-remote-path');
  els.webdavUsername = $('webdav-username');
  els.webdavPassword = $('webdav-password');
  els.webdavStatus = $('webdav-status');
  els.btnWebdavTest = $('btn-webdav-test');
  els.btnWebdavSave = $('btn-webdav-save');

  els.panelModal = $('panel-modal');
  els.tabBtnQuickSave = $('tab-btn-quicksave');
  els.mixerVoiceRow = $('mixer-voice-row');
  els.qsSubtitle = $('qs-subtitle');
  els.qsUnsupported = $('qs-unsupported');
  els.qsGrid = $('qs-grid');
  els.togglePixelArt = $('toggle-pixel-art');
  els.toggleAutoLandscape = $('toggle-auto-landscape');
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
  els.uiscaleLetterSpacing = $('uiscale-letter-spacing');
  els.uiscaleLetterSpacingVal = $('uiscale-letter-spacing-val');
  els.uiscaleLineSpacing = $('uiscale-line-spacing');
  els.uiscaleLineSpacingVal = $('uiscale-line-spacing-val');
  els.toggleOverflowGuard = $('toggle-overflow-guard');
  els.hudOrderList = $('hud-order-list');
  els.btnHudOrderReset = $('btn-hud-order-reset');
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
  els.modCheatSection = $('mod-cheat-section');
  els.modCheatInput = $('mod-cheat-input');
  els.btnModCheatSubmit = $('btn-mod-cheat-submit');
  els.modEncounterSection = $('mod-encounter-section');
  els.btnModEncClear = $('btn-mod-enc-clear');
  els.btnModEncTrigger = $('btn-mod-enc-trigger');
  els.modResourcesSection = $('mod-resources-section');
  els.modResourcesList = $('mod-resources-list');
  els.btnModResourcesApply = $('btn-mod-resources-apply');
  els.modCharsSection = $('mod-chars-section');
  els.modCharGroupSelect = $('mod-char-group-select');
  els.modCharSelect = $('mod-char-select');
  els.modCharFields = $('mod-char-fields');
  els.btnModCharRefresh = $('btn-mod-char-refresh');
  els.btnModCharApply = $('btn-mod-char-apply');
  els.modSaveToolsSection = $('mod-save-tools-section');
  els.modSaveFileSelect = $('mod-save-file-select');
  els.modSaveFields = $('mod-save-fields');
  els.modSaveSummaryHint = $('mod-save-summary-hint');
  els.btnModSaveReload = $('btn-mod-save-reload');
  els.btnModSaveWrite = $('btn-mod-save-write');
  els.btnModSaveExportPc = $('btn-mod-save-export-pc');
  els.modSrItemsSection = $('mod-sr-items-section');
  els.modSrItemsSummary = $('mod-sr-items-summary');
  els.btnModSrItemsRefresh = $('btn-mod-sr-items-refresh');
  els.modSrItemsSearch = $('mod-sr-items-search');
  els.modSrItemsCats = $('mod-sr-items-cats');
  els.modSrItemsList = $('mod-sr-items-list');
  els.aiToggleEnable = $('ai-toggle-enable');
  els.aiModeSelect = $('ai-mode-select');
  els.aiPresetSelect = $('ai-preset-select');
  els.aiApiUrl = $('ai-api-url');
  els.aiApiKey = $('ai-api-key');
  els.aiModel = $('ai-model');
  els.aiTargetLang = $('ai-target-lang');
  els.aiPrompt = $('ai-prompt');
  els.aiStatus = $('ai-status');
  els.btnAiClearCache = $('btn-ai-clear-cache');
  els.btnAiTest = $('btn-ai-test');
  els.btnAiSave = $('btn-ai-save');

  els.gameSettingsModal = $('game-settings-modal');
  els.gameSettingsSub = $('game-settings-sub');
  els.gsTitleInput = $('gs-title-input');
  els.gsEncodingGroup = $('gs-encoding-group');
  els.gsEncodingSelect = $('gs-encoding-select');
  els.gsFontStatus = $('gs-font-status');
  els.btnGsFontUpload = $('btn-gs-font-upload');
  els.btnGsFontClear = $('btn-gs-font-clear');
  els.btnGsSave = $('btn-gs-save');
  els.gsOfficialGroup = $('gs-official-group');
  els.gsStoreLinks = $('gs-store-links');
  els.gameSettingsTitle = $('game-settings-title');
  els.gsPageMain = $('gs-page-main');
  els.gsPageR10Uid = $('gs-page-r10-uid');
  els.gsR10UidGroup = $('gs-r10-uid-group');
  els.gsR10UidSummary = $('gs-r10-uid-summary');
  els.gsR10UidSummaryBind = $('gs-r10-uid-summary-bind');
  els.btnGsR10UidOpen = $('btn-gs-r10-uid-open');
  els.btnGsR10UidBack = $('btn-gs-r10-uid-back');
  els.gsR10UidValue = $('gs-r10-uid-value');
  els.gsR10UidBind = $('gs-r10-uid-bind');
  els.gsR10UidInput = $('gs-r10-uid-input');
  els.btnGsR10UidSave = $('btn-gs-r10-uid-save');
  els.btnGsR10UidCopy = $('btn-gs-r10-uid-copy');
  els.btnGsR10UidGenerate = $('btn-gs-r10-uid-generate');
  els.btnGsR10UidResetBind = $('btn-gs-r10-uid-reset-bind');
  els.btnGsR10UidClear = $('btn-gs-r10-uid-clear');
  els.gsOnlineGroup = $('gs-online-group');
  els.gsOnlinePromptRow = $('gs-online-prompt-row');
  els.btnGsOpenOnline = $('btn-gs-open-online');
  els.gsAllCgRow = $('gs-allcg-row');
  els.gsAllCgStatus = $('gs-allcg-status');
  els.btnGsAllCg = $('btn-gs-allcg');
  els.btnGsRestoreBackup = $('btn-gs-restore-backup');
  els.gsUncensoredRow = $('gs-uncensored-row');
  els.gsUncensoredStatus = $('gs-uncensored-status');
  els.btnGsUncensored = $('btn-gs-uncensored');
  els.gsModsRow = $('gs-mods-row');
  els.gsModsHeading = $('gs-mods-heading');
  els.gsModsStatus = $('gs-mods-status');
  els.btnGsModsLoad = $('btn-gs-mods-load');
  els.btnGsModsRemove = $('btn-gs-mods-remove');
  els.gsModsList = $('gs-mods-list');
  els.gsOfflineRow = $('gs-offline-row');
  els.btnGsDownloadOffline = $('btn-gs-download-offline');

  els.btnOfficialSupport = $('btn-official-support');
  els.btnPanelOfficial = $('btn-panel-official');
  els.officialModal = $('official-modal');
  els.officialGameSection = $('official-game-section');
  els.officialGameHeading = $('official-game-heading');
  els.officialGameLinks = $('official-game-links');

  els.btnOnlineCenter = $('btn-online-center');
  els.navOnlineDot = $('nav-online-dot');
  els.onlineModal = $('online-modal');
  els.onlineDlBanner = $('online-dl-banner');
  els.onlineDlLabel = $('online-dl-label');
  els.onlineDlBar = $('online-dl-bar');
  els.onlineDlDetail = $('online-dl-detail');
  els.btnOnlineDlCancel = $('btn-online-dl-cancel');
  els.onlinePaneCatalog = $('online-pane-catalog');
  els.onlinePaneSettings = $('online-pane-settings');
  els.onlineOnlyCn = $('online-only-cn');
  els.onlineSort = $('online-sort');
  els.onlineSearch = $('online-search');
  els.onlineCatalogMeta = $('online-catalog-meta');
  els.onlineCatalogList = $('online-catalog-list');
  els.onlineStatusLabel = $('online-status-label');
  els.onlineCacheStats = $('online-cache-stats');
  els.btnOnlineDisable = $('btn-online-disable');
  els.btnOnlineClearCache = $('btn-online-clear-cache');
  els.onlineTermsBox = $('online-terms-box');
  els.btnOnlineCancel = $('btn-online-cancel');
  els.btnOnlineAccept = $('btn-online-accept');
  els.onlineCdnInput = $('online-cdn-input');
  els.onlineCacheLimit = $('online-cache-limit');
  els.onlinePreloadMode = $('online-preload-mode');
  els.onlinePreloadThreads = $('online-preload-threads');
  els.btnOnlineSaveSettings = $('btn-online-save-settings');
}

function bindEvents() {
  // Language switcher
  for (const btn of document.querySelectorAll('.lang-btn')) {
    btn.addEventListener('click', () => {
      setLang(btn.dataset.lang);
      updateLangButtons();
      applyI18nToDOM();
      applyMobileDropzoneHints();
      applyPlayerOrientationUi();
      renderLibrary();
      if (!els.saveModal.hidden) renderSaveModal();
      if (!els.panelModal.hidden) selectPanelTab(state.panelActiveTab);
      if (els.onlineModal && !els.onlineModal.hidden) {
        selectOnlineTab(state.onlineActiveTab);
      }
      if (els.officialModal && !els.officialModal.hidden && state.officialModalGame) {
        renderOfficialModalContent(state.officialModalGame, state.officialModalGen);
      }
      if (els.gameSettingsModal && !els.gameSettingsModal.hidden && state.editingGameId) {
        if (state.editingGameFontInfo && els.gsFontStatus) {
          els.gsFontStatus.textContent = `${state.editingGameFontInfo.name} (${formatBytes(state.editingGameFontInfo.size)})`;
        }
        const g = state.games.find((x) => x.id === state.editingGameId);
        if (g) renderGameSettingsOnlineSection(g, state.editingCatalogId, state.editingModalGen);
      }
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
  for (const pill of document.querySelectorAll('.filter-pill[data-engine]')) {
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
      if (err?.code === 'SAVE_BUSY') return showSaveError(err);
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
  els.btnQuickRestart?.addEventListener('click', () => {
    const rt = state.activeRuntime;
    if (!rt?.supportsQuickSave?.() || !rt.supportsRestart?.() || state.qsBusy) return;
    openPanelModal('modifier', { confirmRestart: true });
    els.btnModRestart?.focus();
  });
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
  els.toggleAutoLandscape?.addEventListener('change', (e) => {
    flushPersistPrefs();
    state.prefs = savePlayerPrefs({
      ...state.prefs,
      display: { ...state.prefs.display, autoLandscape: Boolean(e.target.checked) },
    });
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
    const val = Number(e.target.value) || 100;
    state.prefs = normalizePlayerPrefs({
      ...state.prefs,
      uiScale: { ...state.prefs.uiScale, fontPct: val },
    });
    if (els.uiscaleFontVal) els.uiscaleFontVal.textContent = `${val}%`;
    schedulePersistPrefs();
    persistActiveFontAdj({ fontPct: val });
  });
  els.uiscaleFont?.addEventListener('change', flushPersistPrefs);
  els.uiscaleLetterSpacing?.addEventListener('input', (e) => {
    const val = Number(e.target.value) || 100;
    if (els.uiscaleLetterSpacingVal) els.uiscaleLetterSpacingVal.textContent = `${val}%`;
    persistActiveFontAdj({ letterSpacingPct: val });
  });
  els.uiscaleLineSpacing?.addEventListener('input', (e) => {
    const val = Number(e.target.value) || 100;
    if (els.uiscaleLineSpacingVal) els.uiscaleLineSpacingVal.textContent = `${val}%`;
    persistActiveFontAdj({ lineSpacingPct: val });
  });
  els.toggleOverflowGuard?.addEventListener('change', (e) => {
    persistActiveFontAdj({ overflowGuard: Boolean(e.target.checked) });
  });
  els.btnHudOrderReset?.addEventListener('click', () => {
    state.hudOrder = saveHudMenuOrder([...DEFAULT_HUD_MENU_ORDER]);
    applyHudMenuOrder();
    renderHudOrderList();
  });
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
    persistActiveFontAdj({ ...DEFAULT_FONT_ADJUSTMENT });
    applyDisplayPrefsToRuntime();
    renderDisplayTab();
  });

  // WebDAV Cloud Save Settings buttons
  els.btnWebdavSave?.addEventListener('click', () => {
    state.webDavSettings = saveWebDavSettings(readWebDavFormSettings());
    if (els.webdavStatus) els.webdavStatus.textContent = t('webdav.saved');
    showToast(t('webdav.saved'));
  });
  els.btnWebdavTest?.addEventListener('click', async () => {
    const s = saveWebDavSettings(readWebDavFormSettings());
    state.webDavSettings = s;
    try {
      await testWebDavConnection(s);
      if (els.webdavStatus) els.webdavStatus.textContent = t('webdav.testOk');
      showToast(t('webdav.testOk'));
    } catch (err) {
      const msg = t('webdav.testFailed', { reason: err?.message || String(err) });
      if (els.webdavStatus) els.webdavStatus.textContent = msg;
      showToast(msg, { duration: 4200 });
    }
  });

  // AI Live Translation Tab events
  els.aiPresetSelect?.addEventListener('change', (e) => {
    const preset = AI_PROVIDER_PRESETS[e.target.value];
    if (preset) {
      if (els.aiApiUrl) els.aiApiUrl.value = preset.apiUrl;
      if (els.aiModel) els.aiModel.value = preset.model;
    }
  });
  els.btnAiSave?.addEventListener('click', () => {
    state.aiSettings = saveAiSettings(readAiFormSettings());
    syncAiTranslationRuntime();
    if (els.aiStatus) els.aiStatus.textContent = t('ai.saved');
    showToast(t('ai.saved'));
  });
  els.btnAiClearCache?.addEventListener('click', () => {
    state.aiTranslator.clearCache();
    showToast(t('ai.cacheCleared'));
  });
  els.btnAiTest?.addEventListener('click', async () => {
    const s = readAiFormSettings();
    if (els.aiStatus) els.aiStatus.textContent = t('ai.testing');
    try {
      const result = await state.aiTranslator.translate('おはようございます。', s);
      const msg = t('ai.testOk', { result });
      if (els.aiStatus) els.aiStatus.textContent = msg;
      showToast(msg, { duration: 4200 });
    } catch (err) {
      const msg = t('ai.testFailed', { reason: err?.message || String(err) });
      if (els.aiStatus) els.aiStatus.textContent = msg;
      showToast(msg, { duration: 4500 });
    }
  });

  // Extended Modifier events (Cheat codes, Encounter rate, Resources, Characters, Save tools)
  els.btnModCheatSubmit?.addEventListener('click', () => {
    const code = (els.modCheatInput?.value || '').trim();
    if (!code || !state.activeRuntime) return;
    state.activeRuntime.applyModifierAction?.(JSON.stringify({ cheatCode: code }));
    els.modCheatInput.value = '';
    showToast(t('mod.queued'));
  });
  for (const btn of document.querySelectorAll('[data-r02-enc]')) {
    btn.addEventListener('click', () => {
      const rate = Number(btn.dataset.r02Enc);
      state.activeRuntime?.applyModifierAction?.(JSON.stringify({ r02EncountRate: rate }));
      showToast(t('mod.queued'));
    });
  }
  els.btnModEncClear?.addEventListener('click', () => {
    state.activeRuntime?.applyModifierAction?.(JSON.stringify({ r02EncountClear: true }));
    showToast(t('mod.queued'));
  });
  els.btnModEncTrigger?.addEventListener('click', () => {
    state.activeRuntime?.applyModifierAction?.(JSON.stringify({ r02EncountTrigger: true }));
    showToast(t('mod.queued'));
  });
  els.btnModResourcesApply?.addEventListener('click', () => {
    if (!state.activeRuntime || !els.modResourcesList) return;
    const payload = {};
    for (const inp of els.modResourcesList.querySelectorAll('input[data-res-key]')) {
      const val = inp.value.trim();
      if (val !== '' && Number.isFinite(Number(val))) {
        payload[inp.dataset.resKey] = Math.trunc(Number(val));
      }
    }
    if (Object.keys(payload).length > 0) {
      state.activeRuntime.applyModifierAction?.(JSON.stringify(payload));
      showToast(t('mod.queued'));
    }
  });
  els.modCharGroupSelect?.addEventListener('change', (e) => {
    state.modSelectedCharGroupIdx = Number(e.target.value) || 0;
    state.modSelectedCharIdx = 0;
    renderModifierTab();
  });
  els.modCharSelect?.addEventListener('change', (e) => {
    state.modSelectedCharIdx = Number(e.target.value) || 0;
    renderModifierTab();
  });
  els.btnModCharRefresh?.addEventListener('click', () => renderModifierTab());
  els.btnModCharApply?.addEventListener('click', () => {
    const rt = state.activeRuntime;
    if (!rt || !els.modCharFields) return;
    const detectedId = rt.getModifierGame?.() || '';
    const spec = getModifierSpec(rt.engine, detectedId);
    const groups = Array.isArray(spec?.charGroups) ? spec.charGroups : [];
    const group = groups[state.modSelectedCharGroupIdx];
    const live = rt.getModifierState?.();
    const arr = group && live && Array.isArray(live[group.listKey]) ? live[group.listKey] : [];
    const selected = arr[state.modSelectedCharIdx];
    if (!group || !selected) return;
    const idxKey = group.indexKey || 'target';
    const idVal = selected.charIdx ?? selected.index ?? state.modSelectedCharIdx;
    const editObj = { [idxKey]: idVal };
    if (group.editKey === 'ddWorkerEdit' && selected.scope !== undefined) {
      editObj.scope = selected.scope;
    }
    if (group.editKey === 'srCharEdit' && selected.factionIdx !== undefined) {
      editObj.factionIdx = selected.factionIdx;
    }
    for (const inp of els.modCharFields.querySelectorAll('input[data-char-field-key]')) {
      const val = inp.value.trim();
      if (val !== '' && Number.isFinite(Number(val))) {
        editObj[inp.dataset.charFieldKey] = Math.trunc(Number(val));
      }
    }
    rt.applyModifierAction?.(JSON.stringify({ [group.editKey]: editObj }));
    showToast(t('mod.queued'));
  });
  els.modSaveFileSelect?.addEventListener('change', (e) => {
    state.modSaveSelectedFile = e.target.value || '';
    renderModifierSaveTools(state.activeRuntime, state.activeRuntime?.getModifierGame?.() || '');
  });
  els.btnModSaveReload?.addEventListener('click', () => {
    renderModifierSaveTools(state.activeRuntime, state.activeRuntime?.getModifierGame?.() || '');
  });
  els.btnModSaveWrite?.addEventListener('click', async () => {
    const rt = state.activeRuntime;
    if (!rt || !state.modSaveSelectedFile || !els.modSaveFields) return;
    const modObj = {};
    for (const inp of els.modSaveFields.querySelectorAll('input[data-save-field-key]')) {
      const val = inp.value.trim();
      if (val !== '' && Number.isFinite(Number(val))) {
        modObj[inp.dataset.saveFieldKey] = Math.trunc(Number(val));
      }
    }
    const ok = await rt.writeLocalSaveMod?.(state.modSaveSelectedFile, modObj);
    if (ok) {
      showToast(t('mod.saveWritten'));
      renderModifierSaveTools(rt, rt.getModifierGame?.() || '');
    } else {
      showToast(t('toast.saveFailed', { reason: 'write failed' }));
    }
  });
  els.btnModSaveExportPc?.addEventListener('click', () => {
    const rt = state.activeRuntime;
    if (!rt || !state.modSaveSelectedFile) return;
    const bytes = rt.exportPcSaveFile?.(state.modSaveSelectedFile);
    if (!bytes) {
      showToast(t('toast.saveNoFiles'));
      return;
    }
    const base = state.modSaveSelectedFile.split('/').pop() || 'save.asd';
    const outName = base.replace(/\.asd$/i, '') + '-pc.asd';
    triggerDownload(bytes, outName, 'application/octet-stream');
    showToast(t('mod.saveExportedPc', { name: outName }));
  });

  // Virtual Gamepad Free Layout Editor events
  els.btnVpadEdit?.addEventListener('click', () => {
    state.vpadEditMode = !state.vpadEditMode;
    renderVpadLayout();
  });
  els.btnVpadAdd?.addEventListener('click', () => {
    const presetId = els.vpadAddSelect?.value;
    const preset = VPAD_PRESET_CONTROLS.find((p) => p.id === presetId);
    if (!preset) return;
    const gameKey = state.activeGame?.gameId || state.activeGame?.id || 'default';
    state.vpadLayout = saveVpadLayout(gameKey, addVpadControl(state.vpadLayout, preset));
    renderVpadLayout();
  });
  els.vpadAbxySwap?.addEventListener('change', (e) => {
    const gameKey = state.activeGame?.gameId || state.activeGame?.id || 'default';
    state.vpadLayout = saveVpadLayout(gameKey, { ...state.vpadLayout, abxySwap: Boolean(e.target.checked), customMode: true });
    renderVpadLayout();
  });
  els.vpadOpacity?.addEventListener('input', (e) => {
    const op = Math.max(0.2, Math.min(1.0, (Number(e.target.value) || 80) / 100));
    const gameKey = state.activeGame?.gameId || state.activeGame?.id || 'default';
    state.vpadLayout = saveVpadLayout(gameKey, { ...state.vpadLayout, opacity: op, customMode: true });
    renderVpadLayout();
  });
  els.btnVpadReset?.addEventListener('click', () => {
    const gameKey = state.activeGame?.gameId || state.activeGame?.id || 'default';
    state.vpadLayout = saveVpadLayout(gameKey, { ...DEFAULT_VPAD_LAYOUT, customMode: false });
    state.vpadEditMode = false;
    renderVpadLayout();
  });

  // Modifier utility buttons (Skip Movie & Restart Game)
  els.btnModSkipMovie?.addEventListener('click', () => {
    const ok = state.activeRuntime?.skipMovie?.();
    showToast(t(ok ? 'mod.movieSkipped' : 'mod.noMovie'));
    if (ok) closePanelModal();
  });
  els.modSrItemsSearch?.addEventListener('input', () => {
    state.srItemSearch = els.modSrItemsSearch.value || '';
    renderSrItemsPicker();
  });
  els.btnModSrItemsRefresh?.addEventListener('click', () => {
    state.srItemOptimistic = {};
    renderSrItemsPicker();
  });
  els.btnModRestart?.addEventListener('click', () => {
    if (!state.activeRuntime?.supportsRestart?.() || state.qsBusy) return;
    if (!state.modConfirmRestart) {
      armRestartConfirmation();
      renderModifierTab();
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
    } else {
      renderModifierTab();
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

  // Per-Game Settings: Rance 10 MOD UID Management (secondary page)
  els.btnGsR10UidOpen?.addEventListener('click', () => {
    if (!state.editingUidState) return;
    if (els.gsR10UidInput) {
      els.gsR10UidInput.value = state.editingUidState.uid || '';
    }
    setGameSettingsSubpage('r10-uid');
  });
  els.btnGsR10UidBack?.addEventListener('click', () => {
    setGameSettingsSubpage('main');
  });
  const handleR10UidSave = async () => {
    clearRance10UidConfirm();
    const modalGen = state.editingModalGen;
    const gameId = state.editingGameId;
    const game = state.games.find((g) => g.id === gameId);
    if (!game) return;
    const normalized = normalizeRance10UidInput(els.gsR10UidInput?.value || '');
    if (!normalized) {
      showToast(t('gameSettings.r10UidInvalid'), { duration: 3500 });
      els.gsR10UidInput?.focus();
      return;
    }
    try {
      const next = await writeRance10Uid(game.saveKey, normalized);
      await refreshSaves();
      if (state.editingModalGen === modalGen && state.editingGameId === gameId) {
        applyRance10UidView(next, { syncInput: true });
      }
      showToast(t('gameSettings.r10UidSaved', { uid: normalized }));
    } catch (err) {
      if (err?.code === 'SAVE_BUSY') return showSaveError(err);
      if (err?.code === 'conflict') {
        showToast(t('gameSettings.r10UidConflictToast'), { duration: 4200 });
      } else {
        showToast(t('gameSettings.r10UidFailed', { reason: err?.message || String(err) }), { duration: 4000 });
      }
    }
  };
  els.btnGsR10UidSave?.addEventListener('click', handleR10UidSave);
  els.gsR10UidInput?.addEventListener('keydown', (e) => {
    if (e.key === 'Enter') {
      e.preventDefault();
      handleR10UidSave();
    }
  });
  els.btnGsR10UidCopy?.addEventListener('click', async () => {
    const uid = state.editingUidState?.uid;
    if (!uid) return;
    try {
      if (navigator.clipboard?.writeText) {
        await navigator.clipboard.writeText(uid);
        showToast(t('gameSettings.r10UidCopied', { uid }));
        return;
      }
    } catch {
      // Fall through to input selection fallback
    }
    try {
      if (els.gsR10UidInput && !els.gsR10UidInput.disabled) {
        els.gsR10UidInput.value = uid;
        els.gsR10UidInput.focus();
        els.gsR10UidInput.select();
        if (document.execCommand?.('copy')) {
          showToast(t('gameSettings.r10UidCopied', { uid }));
          return;
        }
      }
    } catch {
      // Fall through to failure toast
    }
    showToast(t('gameSettings.r10UidCopyFailed'), { duration: 3800 });
  });
  els.btnGsR10UidGenerate?.addEventListener('click', async () => {
    const modalGen = state.editingModalGen;
    const gameId = state.editingGameId;
    const game = state.games.find((g) => g.id === gameId);
    if (!game) return;
    if (state.editingUidState?.hasUidFile && state.editingUidConfirm !== 'generate') {
      armRance10UidConfirm('generate');
      return;
    }
    clearRance10UidConfirm();
    try {
      const next = await generateAndWriteRance10Uid(game.saveKey);
      await refreshSaves();
      if (state.editingModalGen === modalGen && state.editingGameId === gameId) {
        applyRance10UidView(next, { syncInput: true });
      }
      showToast(t('gameSettings.r10UidGenerated', { uid: next.uid || '' }));
    } catch (err) {
      if (err?.code === 'SAVE_BUSY') return showSaveError(err);
      if (err?.code === 'conflict') {
        showToast(t('gameSettings.r10UidConflictToast'), { duration: 4200 });
      } else {
        showToast(t('gameSettings.r10UidFailed', { reason: err?.message || String(err) }), { duration: 4000 });
      }
    }
  });
  els.btnGsR10UidResetBind?.addEventListener('click', async () => {
    clearRance10UidConfirm();
    const modalGen = state.editingModalGen;
    const gameId = state.editingGameId;
    const game = state.games.find((g) => g.id === gameId);
    if (!game) return;
    try {
      const next = await clearRance10UidBoundCache(game.saveKey);
      await refreshSaves();
      if (state.editingModalGen === modalGen && state.editingGameId === gameId) {
        applyRance10UidView(next, { syncInput: false });
      }
      showToast(t('gameSettings.r10UidBindReset'));
    } catch (err) {
      if (err?.code === 'SAVE_BUSY') return showSaveError(err);
      showToast(t('gameSettings.r10UidFailed', { reason: err?.message || String(err) }), { duration: 4000 });
    }
  });
  els.btnGsR10UidClear?.addEventListener('click', async () => {
    const modalGen = state.editingModalGen;
    const gameId = state.editingGameId;
    const game = state.games.find((g) => g.id === gameId);
    if (!game) return;
    if (state.editingUidConfirm !== 'clear') {
      armRance10UidConfirm('clear');
      return;
    }
    clearRance10UidConfirm();
    try {
      const next = await clearRance10Uid(game.saveKey);
      await refreshSaves();
      if (state.editingModalGen === modalGen && state.editingGameId === gameId) {
        applyRance10UidView(next, { syncInput: true });
      }
      showToast(t('gameSettings.r10UidCleared'));
    } catch (err) {
      if (err?.code === 'SAVE_BUSY') return showSaveError(err);
      if (err?.code === 'conflict') {
        showToast(t('gameSettings.r10UidConflictToast'), { duration: 4200 });
      } else {
        showToast(t('gameSettings.r10UidFailed', { reason: err?.message || String(err) }), { duration: 4000 });
      }
    }
  });

  // Per-Game Settings: Online Resources & Extensions
  els.btnGsOpenOnline?.addEventListener('click', () => {
    closeGameSettingsModal();
    openOnlineModal('settings');
  });
  els.btnGsAllCg?.addEventListener('click', async () => {
    if (!isOnlineConsentGranted(state.onlineSettings)) return;
    const modalGen = state.editingModalGen;
    const gameId = state.editingGameId;
    const catalogId = state.editingCatalogId;
    const game = state.games.find((g) => g.id === gameId);
    if (!game || !catalogId) return;
    els.btnGsAllCg.disabled = true;
    showToast(t('online.allCgInstalling'), { persist: true });
    try {
      const res = await installAllCgSave({
        saveKey: game.saveKey,
        catalogGameId: catalogId,
        cdnBaseUrl: state.onlineSettings.cdnBaseUrl,
      });
      await refreshSaves();
      showToast(
        t(res.backedUp ? 'online.allCgInstalledBackup' : 'online.allCgInstalled', { count: res.count }),
        { duration: 4200 },
      );
      if (state.editingModalGen === modalGen && state.editingGameId === gameId) {
        const latest = state.games.find((g) => g.id === gameId);
        if (latest) await renderGameSettingsOnlineSection(latest, catalogId, modalGen);
      }
    } catch (err) {
      if (err?.code === 'SAVE_BUSY') return showSaveError(err);
      showToast(t('online.failed', { reason: err?.message || String(err) }), { duration: 4500 });
      if (state.editingModalGen === modalGen && state.editingGameId === gameId) {
        els.btnGsAllCg.disabled = false;
      }
    }
  });
  els.btnGsRestoreBackup?.addEventListener('click', async () => {
    const gameId = state.editingGameId;
    const game = state.games.find((g) => g.id === gameId);
    if (!game) return;
    try {
      const res = await restoreSaveBackup(game.saveKey);
      await refreshSaves();
      showToast(t('online.backupRestored', { count: res.count }), { duration: 4000 });
    } catch (err) {
      if (err?.code === 'SAVE_BUSY') return showSaveError(err);
      showToast(t('online.failed', { reason: err?.message || String(err) }), { duration: 4200 });
    }
  });
  els.btnGsUncensored?.addEventListener('click', async () => {
    if (!isOnlineConsentGranted(state.onlineSettings)) return;
    const modalGen = state.editingModalGen;
    const gameId = state.editingGameId;
    const catalogId = state.editingCatalogId;
    const existing = state.games.find((g) => g.id === gameId);
    if (!existing || !catalogId) return;
    const currentlyOn = Boolean(existing.onlineOverlays?.uncensored?.enabled);
    els.btnGsUncensored.disabled = true;
    try {
      let nextUncensored;
      if (currentlyOn) {
        nextUncensored = { ...(existing.onlineOverlays?.uncensored || {}), enabled: false };
      } else {
        const man = await fetchUncensoredManifest(catalogId, state.onlineSettings.cdnBaseUrl);
        nextUncensored = {
          enabled: true,
          version: man.version,
          fileName: man.fileName,
          size: man.size,
          sha256: man.sha256,
          url: man.url,
        };
      }
      // Re-read fresh record after await so we never clobber concurrent edits or resurrect deleted games
      const latest = state.games.find((g) => g.id === gameId);
      if (!latest) return;
      const updated = {
        ...latest,
        catalogGameId: catalogId,
        onlineOverlays: { ...(latest.onlineOverlays || {}), uncensored: nextUncensored },
      };
      await saveLibraryGame(updated);
      await refreshLibrary();
      showToast(t(currentlyOn ? 'online.uncensoredDisabledToast' : 'online.uncensoredEnabledToast'), { duration: 3600 });
      if (state.editingModalGen === modalGen && state.editingGameId === gameId) {
        await renderGameSettingsOnlineSection(updated, catalogId, modalGen);
      }
    } catch (err) {
      showToast(t('online.failed', { reason: err?.message || String(err) }), { duration: 4500 });
    } finally {
      if (state.editingModalGen === modalGen && state.editingGameId === gameId) {
        els.btnGsUncensored.disabled = false;
      }
    }
  });
  els.btnGsModsLoad?.addEventListener('click', async () => {
    if (!isOnlineConsentGranted(state.onlineSettings)) return;
    const modalGen = state.editingModalGen;
    const gameId = state.editingGameId;
    const catalogId = state.editingCatalogId;
    const catEntry = getCatalogEntry(catalogId);
    const existing = state.games.find((g) => g.id === gameId);
    if (!existing || !catalogId || !catEntry) return;
    els.gsModsList.hidden = false;
    els.gsModsList.innerHTML = `<p class="panel-hint">${t('online.modsLoading')}</p>`;
    try {
      const releases = await fetchModReleases(catalogId, {
        isCnPatch: Boolean(catEntry.isCnPatch),
        cdnBaseUrl: state.onlineSettings.cdnBaseUrl,
      });
      if (state.editingModalGen !== modalGen || state.editingGameId !== gameId) return;
      els.gsModsList.innerHTML = '';
      if (releases.length === 0) {
        const empty = document.createElement('p');
        empty.className = 'panel-hint';
        empty.textContent = t('online.modsEmpty');
        els.gsModsList.appendChild(empty);
        return;
      }
      const currentGame = state.games.find((g) => g.id === gameId) || existing;
      const activeFile = currentGame.onlineOverlays?.mod?.fileName || '';
      const isBusy = state.modBusyGameId === gameId;
      for (const rel of releases) {
        const row = document.createElement('div');
        row.className = 'gs-mod-item';
        const info = document.createElement('div');
        info.className = 'gs-mod-item-info';
        const titleEl = document.createElement('span');
        titleEl.className = 'gs-mod-item-title';
        titleEl.textContent = rel.group ? `${rel.version} · ${rel.group}` : rel.version;
        titleEl.title = rel.fileName;
        const metaEl = document.createElement('span');
        metaEl.className = 'gs-mod-item-meta';
        metaEl.textContent = `${rel.fileName}${rel.size ? ` · ${formatBytes(rel.size)}` : ''}`;
        metaEl.title = metaEl.textContent;
        info.append(titleEl, metaEl);

        const btn = document.createElement('button');
        btn.type = 'button';
        if (!rel.webSupported) {
          btn.className = 'btn btn-ghost btn-sm';
          btn.disabled = true;
          btn.textContent = t('online.modRarDesktopOnly');
        } else if (activeFile && activeFile === rel.fileName) {
          btn.className = 'btn btn-ghost btn-sm';
          btn.disabled = true;
          btn.textContent = t('online.modInstalled');
        } else {
          btn.className = 'btn btn-secondary btn-sm';
          btn.textContent = t('online.modInstall');
          btn.disabled = isBusy;
          btn.addEventListener('click', async () => {
            if (state.modBusyGameId === gameId || !isOnlineConsentGranted(state.onlineSettings)) return;
            state.modBusyGameId = gameId;
            for (const b of els.gsModsList.querySelectorAll('button')) b.disabled = true;
            if (els.btnGsModsRemove) els.btnGsModsRemove.disabled = true;
            showToast(t('online.modInstalling', { name: rel.fileName }), { persist: true });
            try {
              const modOverlay = await installOnlineZipModOverlay({
                gameRecordId: gameId,
                release: rel,
                chunkStore: getSharedRemoteChunkStore(state.onlineSettings.cacheLimitMb),
                onProgress: (p) => {
                  if (p?.phase === 'extract') {
                    const pct = p.total > 0 ? Math.round((p.done / p.total) * 100) : 0;
                    showToast(`${t('online.modInstalling', { name: rel.fileName })} (${pct}%)`, { persist: true });
                  }
                },
              });
              // Re-read fresh record after await; if user deleted the game mid-install, clean up OPFS & bail
              const latest = state.games.find((g) => g.id === gameId);
              if (!latest) {
                await removeOnlineModOverlayFiles(gameId).catch(() => {});
                hideToast();
                return;
              }
              const updated = {
                ...latest,
                catalogGameId: catalogId,
                onlineOverlays: { ...(latest.onlineOverlays || {}), mod: modOverlay },
              };
              await saveLibraryGame(updated);
              await removeOnlineModOverlayFiles(gameId, {
                keepSubDir: modOverlay.opfsSubDir || null,
              }).catch(() => {});
              await refreshLibrary();
              showToast(
                t('online.modInstalledToast', { version: rel.version, count: modOverlay.entryCount || 0 }),
                { duration: 4200 },
              );
              if (state.editingModalGen === modalGen && state.editingGameId === gameId) {
                await renderGameSettingsOnlineSection(updated, catalogId, modalGen);
              }
            } catch (err) {
              if (err?.code === 'STORAGE_QUOTA_LOW') {
                showToast(
                  t('online.quotaLow', {
                    need: formatBytes(err.requiredBytes || 0),
                    free: formatBytes(err.freeBytes || 0),
                  }),
                  { duration: 5200 },
                );
              } else {
                showToast(t('online.failed', { reason: err?.message || String(err) }), { duration: 4500 });
              }
              if (state.editingModalGen === modalGen && state.editingGameId === gameId) {
                const latest = state.games.find((g) => g.id === gameId);
                if (latest) await renderGameSettingsOnlineSection(latest, catalogId, modalGen);
              }
            } finally {
              if (state.modBusyGameId === gameId) state.modBusyGameId = null;
            }
          });
        }
        row.append(info, btn);
        els.gsModsList.appendChild(row);
      }
    } catch (err) {
      if (state.editingModalGen === modalGen && state.editingGameId === gameId) {
        els.gsModsList.innerHTML = '';
      }
      showToast(t('online.failed', { reason: err?.message || String(err) }), { duration: 4200 });
    }
  });
  els.btnGsModsRemove?.addEventListener('click', async () => {
    const modalGen = state.editingModalGen;
    const gameId = state.editingGameId;
    const catalogId = state.editingCatalogId;
    if (!gameId || state.modBusyGameId === gameId) return;
    state.modBusyGameId = gameId;
    els.btnGsModsRemove.disabled = true;
    try {
      await removeOnlineModOverlayFiles(gameId).catch(() => {});
      const latest = state.games.find((g) => g.id === gameId);
      if (!latest) return;
      const nextOverlays = { ...(latest.onlineOverlays || {}) };
      delete nextOverlays.mod;
      const updated = { ...latest, onlineOverlays: nextOverlays };
      await saveLibraryGame(updated);
      await refreshLibrary();
      showToast(t('online.modRemovedToast'));
      if (state.editingModalGen === modalGen && state.editingGameId === gameId) {
        await renderGameSettingsOnlineSection(updated, catalogId, modalGen);
      }
    } finally {
      if (state.modBusyGameId === gameId) state.modBusyGameId = null;
    }
  });
  els.btnGsDownloadOffline?.addEventListener('click', () => {
    if (state.onlineDownloadBusy) {
      showToast(t('online.downloadBusy'));
      return;
    }
    const catEntry = getCatalogEntry(state.editingCatalogId);
    if (!catEntry) return;
    closeGameSettingsModal();
    openOnlineModal('catalog');
    startOfflineDownload(catEntry);
  });

  // Official Support Modal
  els.btnOfficialSupport?.addEventListener('click', () => openOfficialModal(null));
  els.btnPanelOfficial?.addEventListener('click', () => openOfficialModal(state.activeGame));
  for (const closeEl of document.querySelectorAll('[data-close-official]')) {
    closeEl.addEventListener('click', closeOfficialModal);
  }

  // Online Resources Center Modal
  els.btnOnlineCenter?.addEventListener('click', () => openOnlineModal());
  for (const closeEl of document.querySelectorAll('[data-close-online]')) {
    closeEl.addEventListener('click', closeOnlineModal);
  }
  for (const tabBtn of document.querySelectorAll('[data-online-tab]')) {
    tabBtn.addEventListener('click', () => selectOnlineTab(tabBtn.dataset.onlineTab));
  }
  for (const pill of document.querySelectorAll('.filter-pill[data-online-engine]')) {
    pill.addEventListener('click', () => {
      state.onlineFilterEngine = pill.dataset.onlineEngine || 'all';
      renderOnlineCatalog();
    });
  }
  els.onlineOnlyCn?.addEventListener('change', (e) => {
    state.onlineOnlyCn = Boolean(e.target.checked);
    renderOnlineCatalog();
  });
  els.onlineSort?.addEventListener('change', (e) => {
    state.onlineSort = e.target.value || 'default';
    renderOnlineCatalog();
  });
  els.onlineSearch?.addEventListener('input', (e) => {
    state.onlineSearch = e.target.value || '';
    renderOnlineCatalog();
  });
  els.btnOnlineCancel?.addEventListener('click', () => {
    closeOnlineModal();
  });
  els.btnOnlineAccept?.addEventListener('click', () => {
    state.onlineSettings = saveOnlineSettings({
      ...state.onlineSettings,
      enabled: true,
      termsAccepted: true,
    });
    syncOnlineNavUi();
    showToast(t('online.enabledToast'));
    selectOnlineTab('catalog');
  });
  els.btnOnlineDisable?.addEventListener('click', () => {
    state.onlineDownloadAbort?.abort();
    state.onlineSettings = saveOnlineSettings({
      ...state.onlineSettings,
      enabled: false,
    });
    syncOnlineNavUi();
    showToast(t('online.disabledToast'));
    renderOnlineSettingsPane();
  });
  els.btnOnlineClearCache?.addEventListener('click', async () => {
    stopStreamingPreload();
    const store = getSharedRemoteChunkStore(state.onlineSettings.cacheLimitMb);
    await store.clear().catch(() => {});
    await clearOnlineCoreCache().catch(() => {});
    await refreshOnlineCacheStats();
    showToast(t('online.cacheCleared'));
  });
  els.btnOnlineSaveSettings?.addEventListener('click', () => {
    const cdnBaseUrl = els.onlineCdnInput?.value || DEFAULT_CDN_BASE_URL;
    const cacheLimitMb = Number(els.onlineCacheLimit?.value) || 512;
    const streamPreloadMode = els.onlinePreloadMode?.value || 'balanced';
    const streamPreloadThreads = Number(els.onlinePreloadThreads?.value || 0);
    state.onlineSettings = saveOnlineSettings({
      ...state.onlineSettings,
      cdnBaseUrl,
      cacheLimitMb,
      streamPreloadMode,
      streamPreloadThreads,
    });
    getSharedRemoteChunkStore(state.onlineSettings.cacheLimitMb);
    if (streamPreloadMode === 'off') {
      stopStreamingPreload();
    }
    renderOnlineSettingsPane();
    showToast(t('online.configSaved'));
  });
  els.btnOnlineDlCancel?.addEventListener('click', () => {
    state.onlineDownloadAbort?.abort();
  });

  els.btnVpad.addEventListener('click', () => updateVpadVisible(!state.vpadVisible));
  els.btnOrientation?.addEventListener('click', () => {
    updateHudDrawerOpen(false);
    const vw = Math.round(window.visualViewport?.width || window.innerWidth || 0);
    const vh = Math.round(window.visualViewport?.height || window.innerHeight || 0);
    const curLayout = resolveOrientationLayout({
      width: vw,
      height: vh,
      preferredOrientation: state.preferredOrientation,
      isTouch: isMobileOrientationUi(),
    });
    const next = curLayout.effectiveOrientation === 'landscape' ? 'portrait' : 'landscape';
    const caps = detectMobileCapabilities();
    requestPlayerOrientation(next, {
      fromUserGesture: true,
      enterFullscreen: next === 'landscape' && caps.supportsFullscreen,
      announce: true,
    });
  });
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
      showSaveError(err);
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
    if (!isFs) {
      state.orientationEnteredFullscreen = false;
    }
    const fsLabel = t(isFs ? 'player.exitFullscreen' : 'player.fullscreen');
    els.btnFullscreen.classList.toggle('is-active', isFs);
    els.btnFullscreen.title = fsLabel;
    els.btnFullscreen.setAttribute('aria-label', fsLabel);
    const label = els.btnFullscreen.querySelector('.hud-drawer-only-label');
    if (label) label.textContent = fsLabel;
    syncViewportHeight();
    applyPlayerOrientationUi();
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

  // Capture-phase coordinate remapping for CSS 90° virtual rotated landscape mode on #canvas
  state.rotatedInputBridge = createRotatedCanvasInputBridge({
    canvas: els.canvas,
    isRotated: () => state.rotatedLandscape,
  });

  // Virtual touch D-pad (8-way thumb-sliding with pointer capture) & action buttons
  state.dpadController = attachDpadController({
    dpadEl: els.vpadDpad,
    buttons: {
      up: $('vpad-up'),
      down: $('vpad-down'),
      left: $('vpad-left'),
      right: $('vpad-right'),
    },
    isRotatedLandscape: () => state.rotatedLandscape,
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
  window.visualViewport?.addEventListener('resize', () => {
    syncViewportHeight();
    applyPlayerOrientationUi();
  });
  window.addEventListener('resize', () => {
    syncViewportHeight();
    applyMobileDropzoneHints();
    applyPlayerOrientationUi();
    fitCanvasToStage();
  });
  window.addEventListener('orientationchange', () => setTimeout(() => {
    syncViewportHeight();
    applyPlayerOrientationUi();
    fitCanvasToStage();
  }, 120));
  window.addEventListener('blur', releaseAllVirtualInputs);
  window.addEventListener('pagehide', flushPersistPrefs);
  document.addEventListener('visibilitychange', () => {
    if (document.hidden) {
      releaseAllVirtualInputs();
      state.streamPreloader?.setTabHidden?.(true);
    } else {
      state.streamPreloader?.setTabHidden?.(false);
      if (state.streamActiveCount === 0) {
        state.streamPreloader?.resume?.();
      }
    }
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
      if (els.officialModal && !els.officialModal.hidden) {
        closeOfficialModal();
      } else if (!els.panelModal.hidden) {
        closePanelModal();
      } else if (els.onlineModal && !els.onlineModal.hidden) {
        closeOnlineModal();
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
  syncOnlineNavUi();
  applyI18nToDOM();
  applyMobileDropzoneHints();
  applyPlayerOrientationUi();
  applyHudMenuOrder();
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
