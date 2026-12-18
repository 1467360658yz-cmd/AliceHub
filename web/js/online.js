/**
 * AliceHub Web Player — Optional Online Resource Engine (Phases 1 & 2)
 *
 * Strictly opt-in (OFF by default) behind the full localized online download terms.
 * Supports:
 *  - Static 173-game catalog loading & local-game -> catalogGameId matching
 *  - Official AliceSoft store links ("支持正版") for every matched game
 *  - Online All-CG Save installation (72 games, SHA-256 verified, auto-backup, Rance 10 mirror)
 *  - Virtual Uncensored CG Overlay (12 titles, zero-extract RemoteRangeFile or OPFS cache)
 *  - Instant Range-Streaming Online Game Play (166+ unpacked games + auxiliary ZIPs)
 *  - Optional Full Offline OPFS Download (resumable, quota pre-check, Wake Lock, persist())
 *  - Online `.zip` CN Patches & Stored-ZIP Mods (zero-extract STORE streaming or O(1)-RAM Deflate->OPFS)
 */

import { detectGameFromFiles, deriveSaveKey } from './detect.js';
import {
  DEFAULT_REMOTE_CHUNK_SIZE,
  MOVIE_REMOTE_CHUNK_SIZE,
  createPersistentChunkStore,
  createRemoteRangeFile,
  createRemoteSubRangeFile,
  inspectRemoteZipLayout,
} from './remote_fs.js';
import {
  exportSaveSlotZip,
  getOpfsGameDir,
  importSaveZipToSlot,
  isOpfsSupported,
  listOpfsGameFiles,
  openIdbfsDb,
  writeFileToOpfs,
  IDBFS_STORE_NAME,
} from './storage.js';
import { openZip, sanitizeZipPath } from './zip.js';

export const DEFAULT_CDN_BASE_URL = 'https://alicehub.000.moe';
export const ONLINE_SETTINGS_KEY = 'alicehub.web.online.v1';
export const ONLINE_TERMS_VERSION = 1;

const MAX_ALLCG_ZIP_BYTES = 64 * 1024 * 1024;
const CORE_PRELOAD_MAX_BYTES = 4 * 1024 * 1024;
const AUX_ZIP_MAX_EXTRACT_BYTES = 80 * 1024 * 1024;
const OPFS_CORE_CACHE_ROOT = 'alicehub-online-core';
const OPFS_OVERLAYS_ROOT = 'alicehub-overlays';
const OPFS_BACKUPS_ROOT = 'alicehub-save-backups';

const LOOSE_AUDIO_RE = /\.(?:ogg|wav|mp3|opus|flac|mid|midi|m4a)$/i;
const CORE_CONFIG_RE = /\.(?:ini|ex|ain|chs|tbl|inc|slk|txt|bgi|wai|fnl|dat|cfg|xml|json)$/i;
const MOVIE_RE = /\.(?:apeg|mpg|mpeg|ogv|webm|mp4)$/i;
const MANUAL_ZIP_RE = /^manual\.zip$/i;

// Ported directly from OverlayCatalog.cs for high-precision local folder identification
const OVERLAY_TITLE_MARKERS = [
  { id: 'rance10', engine: 'xsystem4', markers: ['rance10.ain'] },
  { id: 'evenicle2', engine: 'xsystem4', markers: ['evenicle2.ain'] },
  { id: 'evenicle', engine: 'xsystem4', markers: ['evenicle.ain', 'eveniclecg.afa'] },
  {
    id: 'sengokurance',
    engine: 'xsystem4',
    markers: [
      'rance7.ain', 'sengokurance.ain', 'daisengoku.ain', 'daisengokuga.ald',
      '戦国ランス.ain', '戦国ランスga.ald', '战国兰斯.ain', '战国兰斯ga.ald',
      '愴崙儔儞僗.ain', '愴崙儔儞僗ga.ald',
    ],
  },
  { id: 'dohnadohna', engine: 'xsystem4', markers: ['dohnadohna.ain', 'dohnadohnacg.afa'] },
  {
    id: 'haruka',
    engine: 'xsystem4',
    markers: [
      'haruka.ain', 'beatbladesharuka.ain', 'choukousenninharuka.ain',
      '超昂閃忍ハルカ.ain', '超昂閃忍ハルカga.ald', 'ハルカ.ain',
      '超昂闪忍遥.ain', '超昂闪忍遥ga.ald', '超昂閃忍遥.ain',
      '挻峍慚擡僴儖僇.ain', '挻峍慚擡僴儖僇ga.ald',
    ],
  },
  { id: 'rance01', engine: 'xsystem4', markers: ['rance01.ain'] },
  { id: 'rance02', engine: 'xsystem4', markers: ['rance02.ain', 'ランス０２.ain', 'ランス０２ga.ald', '儔儞僗俷俲.ain', '儔儞僗俷俲ga.ald'] },
  { id: 'rance03', engine: 'xsystem4', markers: ['rance03.ain'] },
  { id: 'rance5d', engine: 'xsystem35', markers: ['r5d_sa.ald'] },
  { id: 'rance06', engine: 'xsystem4', markers: ['rance6.ain', 'rance06.ain', 'rance6.chs', 'rance6ga.ald', 'rance6cg.afa', 'rance6dll.inc'] },
  {
    id: 'rance08',
    engine: 'xsystem4',
    markers: [
      'rance8.ain', 'rance08.ain', 'rancequest.ain',
      'ランス・クエスト.ain', 'ランス・クエストcg.afa',
      '儔儞僗丒僋僄僗僩.ain', '儔儞僗丒僋僄僗僩cg.afa',
    ],
  },
  { id: 'rance09', engine: 'xsystem4', markers: ['rance9.ain', 'rance09.ain'] },
];

const OVERLAY_EXCLUSION_MARKERS = new Set([
  'rance6after.ain', 'rance1.ain', 'evenicle2rance.ain', 'eveniclerance.ain',
  'evenicleapc.ain', 'eveniclegaiden.ain', 'eveniclegaiten.ain',
  'ハルカvs.ain', '疾風!?忍者大作戦.ain',
]);

const RANCE10_MIRROR_FILES = new Set([
  'commonsystemdata.sav',
  'rance10common.asd',
  'alicecg.asd',
  'rance10savecommon.asd',
]);

export const ONLINE_TERMS = {
  zh: `开启并使用「在线资源」功能前，请完整阅读并确认以下条款（与客户端在线下载协议一致）：

1. 应用性质与非商业声明：AliceHub 为免费开源的跨平台引擎运行环境，本身不包含、不内置任何商业游戏本体或受版权保护资产，不提供任何收费或代下载服务。
2. 默认关闭与知识产权归属：「在线资源」默认关闭，仅在您主动阅读同意并触发操作后按指令连接远程节点。所有游戏作品、美术、音乐、文本及商标之知识产权均归原著作权人（AliceSoft 等）与对应制作团队所有。
3. 合法授权与禁止行为：您确认仅在已通过合法渠道获得对应正版授权的前提下，将本功能用于个人跨平台运行验证、兼容性测试与个人备份恢复；如尚未拥有正版授权，请前往官方渠道购买正版，严禁商业倒卖或二次传播。
4. 年龄与地区合规：部分作品可能包含仅面向成年人的内容，您确认已满所在司法辖区法定成年年龄（不低于 18 周岁）并遵守当地法律法规。
5. 隐私与免责：开启后仅在您主动浏览、流式读取或下载时发起必要网络请求，不上传任何本地文件或存档。远程节点按现状提供，因网络、浏览器存储清理或第三方补丁产生的数据损失由用户自行承担；您可随时关闭并清理本地缓存。`,
  en: `Before enabling Optional Online Resources, please read and accept the following terms:

1. Open-Source Launcher: AliceHub is a free, non-commercial open-source engine runtime. It bundles no copyrighted commercial games or assets and provides no paid services.
2. Opt-In & Intellectual Property: Online resources are disabled by default and only connect to remote endpoints when explicitly enabled and triggered by you. All copyrights and trademarks belong strictly to their original owners (AliceSoft, etc.) and respective patch/mod authors.
3. Lawful Ownership: You confirm that you only use online resources for personal cross-platform compatibility testing and backup restoration of titles you lawfully own. Please purchase official releases to support the creators; commercial resale or redistribution is strictly prohibited.
4. Age & Legal Compliance: Some titles contain mature content. You confirm you have reached the legal age of majority (18+) in your jurisdiction and comply with all applicable local laws.
5. Privacy & Disclaimer: Your local game files and saves are never uploaded. Remote endpoints and third-party patches/mods are provided "as is" without warranty. You may disable this feature and clear cached chunks at any time.`,
  ja: `「オンラインリソース」機能を有効にする前に、以下の規約をご確認のうえ同意してください：

1. 非商用オープンソース：AliceHub は無料のオープンソース実行環境であり、商用のゲーム本体や著作物を含みません。
2. オプトインと知的財産権：本機能は初期状態で無効です。利用者が明示的に同意・操作した場合のみリモート先へ接続します。すべての著作権・商標権は原権利者（アリスソフト等）および各制作者に帰属します。
3. 正当な所持と禁止事項：正規版を合法的に所持している作品の個人的な動作確認・バックアップ復元目的に限り利用してください。未所持の作品は公式ストアにて正規版をご購入ください。商用利用・再配布は禁止です。
4. 年齢・法令遵守：一部作品には成人向け表現が含まれます。お住まいの地域の法定成人年齢（18歳以上）に達しており、関係法令を遵守することを確認します。
5. プライバシーと免責：ローカルのゲームデータやセーブが外部送信されることはありません。オンライン機能およびサードパーティ製パッチ／MODは無保証で提供され、いつでも無効化・キャッシュ削除が可能です。`,
};

/* ==========================================================================
   Settings & Persistence
   ========================================================================== */

export function normalizeCdnBaseUrl(raw) {
  const trimmed = String(raw || '').trim().replace(/\/+$/, '');
  if (!trimmed) return DEFAULT_CDN_BASE_URL;
  try {
    const u = new URL(trimmed);
    if (u.protocol === 'https:' || (u.protocol === 'http:' && (u.hostname === 'localhost' || u.hostname === '127.0.0.1'))) {
      return u.origin + u.pathname.replace(/\/+$/, '');
    }
  } catch {
    // invalid URL -> fall back to default
  }
  return DEFAULT_CDN_BASE_URL;
}

export function loadOnlineSettings(storage = globalThis.localStorage) {
  const defaults = {
    enabled: false,
    termsAccepted: false,
    termsVersion: 0,
    cdnBaseUrl: DEFAULT_CDN_BASE_URL,
    cacheLimitMb: 512,
  };
  try {
    const raw = storage?.getItem?.(ONLINE_SETTINGS_KEY);
    if (!raw) return defaults;
    const parsed = JSON.parse(raw);
    return {
      enabled: Boolean(parsed.enabled),
      termsAccepted: Boolean(parsed.termsAccepted) && Number(parsed.termsVersion || 0) >= ONLINE_TERMS_VERSION,
      termsVersion: Number(parsed.termsVersion || 0),
      cdnBaseUrl: normalizeCdnBaseUrl(parsed.cdnBaseUrl),
      cacheLimitMb: Math.max(64, Math.min(4096, Math.round(Number(parsed.cacheLimitMb) || 512))),
    };
  } catch {
    return defaults;
  }
}

export function saveOnlineSettings(next, storage = globalThis.localStorage) {
  const clean = {
    enabled: Boolean(next?.enabled),
    termsAccepted: Boolean(next?.termsAccepted),
    termsVersion: next?.termsAccepted ? ONLINE_TERMS_VERSION : 0,
    cdnBaseUrl: normalizeCdnBaseUrl(next?.cdnBaseUrl),
    cacheLimitMb: Math.max(64, Math.min(4096, Math.round(Number(next?.cacheLimitMb) || 512))),
  };
  try {
    storage?.setItem?.(ONLINE_SETTINGS_KEY, JSON.stringify(clean));
  } catch {
    // ignore storage quota errors
  }
  return clean;
}

export function isOnlineConsentGranted(settings) {
  return Boolean(settings?.enabled && settings?.termsAccepted);
}

/* ==========================================================================
   Shared Remote Chunk Store Singleton & Catalog Loader
   ========================================================================== */

let sharedChunkStore = null;
let catalogPromise = null;
const memoryBackups = new Map(); // saveKey -> Uint8Array fallback when OPFS unavailable

export function getSharedRemoteChunkStore(cacheLimitMb = 512) {
  const bytes = Math.max(64, Number(cacheLimitMb) || 512) * 1024 * 1024;
  if (!sharedChunkStore) {
    sharedChunkStore = createPersistentChunkStore({ maxBytes: bytes });
  } else {
    sharedChunkStore.setMaxBytes(bytes);
  }
  return sharedChunkStore;
}

export async function loadWebCatalog(fetchFn = globalThis.fetch?.bind(globalThis)) {
  if (catalogPromise) return catalogPromise;
  catalogPromise = (async () => {
    const res = await fetchFn('./assets/catalog.json');
    if (!res || !res.ok) {
      throw new Error(`Failed to load web catalog (HTTP ${res?.status || 'ERR'})`);
    }
    return res.json();
  })().catch((err) => {
    catalogPromise = null;
    throw err;
  });
  return catalogPromise;
}

export function normalizeCatalogGameId(id) {
  if (!id) return null;
  const low = String(id).trim().toLowerCase();
  if (!low) return null;
  if (low === 'escalayer_reboot') return 'escalayerreboot';
  return low;
}

function normalizeMatchText(s) {
  return String(s || '')
    .toLowerCase()
    .replace(/[\s_\-.:：・～~!?！？()（）[\]【】「」『』/\\]+/g, '');
}

/**
 * Match a locally imported or online library game to its canonical 173-game catalog ID.
 */
export function matchCatalogGameId(game, fileNames = [], catalog = null) {
  if (!game) return null;
  if (game.catalogGameId) {
    return normalizeCatalogGameId(game.catalogGameId);
  }

  const lowerNames = new Set();
  for (const name of fileNames || []) {
    const base = String(name || '').replace(/\\/g, '/').split('/').pop()?.toLowerCase();
    if (base) lowerNames.add(base);
  }
  if (game.codeFile) {
    const base = String(game.codeFile).replace(/\\/g, '/').split('/').pop()?.toLowerCase();
    if (base) lowerNames.add(base);
  }

  // 1. High-precision overlay/canonical file markers (respecting spin-off exclusions)
  let excluded = false;
  for (const ex of OVERLAY_EXCLUSION_MARKERS) {
    if (lowerNames.has(ex)) {
      excluded = true;
      break;
    }
  }
  if (!excluded && lowerNames.size > 0) {
    for (const rule of OVERLAY_TITLE_MARKERS) {
      if (game.engine && game.engine !== rule.engine) continue;
      if (rule.markers.some((m) => lowerNames.has(m))) {
        return rule.id;
      }
    }
  }

  // 2. Match against static catalog (expected .ain, slug, defaultDir, localized titles, aliases)
  const games = catalog?.games || [];
  if (games.length === 0) return null;

  // 2a. Exact .ain filename match (for xsystem4)
  if (lowerNames.size > 0) {
    for (const entry of games) {
      if (game.engine && entry.engine !== game.engine) continue;
      if (entry.ain && lowerNames.has(entry.ain.toLowerCase())) {
        return entry.id;
      }
    }
  }

  // 2b. Normalized title / folder / saveKey / alias match
  const candidates = [game.title, game.sourceName, game.saveKey]
    .map(normalizeMatchText)
    .filter(Boolean);
  if (candidates.length === 0) return null;

  for (const entry of games) {
    if (game.engine && entry.engine !== game.engine) continue;
    const entryKeys = [
      entry.id,
      entry.slug,
      entry.defaultDir,
      entry.titles?.zh,
      entry.titles?.en,
      entry.titles?.ja,
      ...(entry.aliases || []),
    ]
      .map(normalizeMatchText)
      .filter((k) => k.length >= 2);

    for (const cand of candidates) {
      if (entryKeys.includes(cand)) {
        return entry.id;
      }
    }
  }
  return null;
}

const STORE_LABELS = {
  alicesoft: { zh: 'AliceSoft 官网', en: 'AliceSoft Official', ja: 'アリスソフト公式' },
  dlsite: { zh: 'DLsite', en: 'DLsite', ja: 'DLsite' },
  dlsite_maker: { zh: 'DLsite 官方商店', en: 'DLsite Official Store', ja: 'DLsite 公式ストア' },
  fanza: { zh: 'FANZA / DMM', en: 'FANZA / DMM', ja: 'FANZA / DMM' },
  steam: { zh: 'Steam', en: 'Steam', ja: 'Steam' },
  mangagamer: { zh: 'MangaGamer', en: 'MangaGamer', ja: 'MangaGamer' },
  gog: { zh: 'GOG', en: 'GOG', ja: 'GOG' },
  johren: { zh: 'Johren', en: 'Johren', ja: 'Johren' },
  jast: { zh: 'JAST USA', en: 'JAST USA', ja: 'JAST USA' },
  kagura: { zh: 'Kagura Games', en: 'Kagura Games', ja: 'Kagura Games' },
  dmm_pkg: { zh: 'DMM 实体版', en: 'DMM Package', ja: 'DMM パッケージ' },
};

const STORE_LANG_TAGS = {
  'zh-Hans': { zh: '简中', en: 'CN', ja: '簡体字' },
  'zh-Hant': { zh: '繁中', en: 'TC', ja: '繁体字' },
  ja: { zh: '日文', en: 'JP', ja: '日本語' },
  en: { zh: '英文', en: 'EN', ja: '英語' },
};

export function formatOfficialStoreLabel(store, lang, uiLang = 'zh') {
  const base = STORE_LABELS[store]?.[uiLang] || STORE_LABELS[store]?.en || store;
  if (store === 'alicesoft' || store === 'dlsite_maker') return base;
  const tag = STORE_LANG_TAGS[lang]?.[uiLang] || '';
  return tag ? `${base} (${tag})` : base;
}

export function getOfficialStoresForGame(catalogGameId, catalog, uiLang = 'zh') {
  const norm = normalizeCatalogGameId(catalogGameId);
  const entry = (catalog?.games || []).find((g) => g.id === norm || normalizeCatalogGameId(g.id) === norm);
  const rawList = entry?.stores?.length ? entry.stores : (catalog?.fallbackStores || []);
  return rawList.map((item) => ({
    store: item.s,
    lang: item.l,
    url: item.u,
    label: formatOfficialStoreLabel(item.s, item.l, uiLang),
  }));
}

/* ==========================================================================
   SHA-256 & Key Validation Helpers
   ========================================================================== */

export function isValidSha256(s) {
  return typeof s === 'string' && /^[0-9a-fA-F]{64}$/.test(s);
}

export function isSafeRemoteKey(key) {
  if (typeof key !== 'string' || !key) return false;
  if (key.includes('\\') || key.includes(':') || /[\x00-\x1f]/.test(key)) return false;
  const segs = key.split('/');
  return segs.every((seg) => seg.length > 0 && seg !== '.' && seg !== '..');
}

export async function sha256Hex(bytes) {
  const subtle = globalThis.crypto?.subtle;
  if (!subtle || typeof subtle.digest !== 'function') {
    return null; // Non-secure context (e.g. plain HTTP LAN)
  }
  const view = bytes instanceof Uint8Array ? bytes : new Uint8Array(bytes);
  const digest = await subtle.digest('SHA-256', view);
  const arr = new Uint8Array(digest);
  let hex = '';
  for (let i = 0; i < arr.length; i++) {
    hex += arr[i].toString(16).padStart(2, '0');
  }
  return hex;
}

function buildPayloadUrl(cdnBaseUrl, slug, key) {
  const base = normalizeCdnBaseUrl(cdnBaseUrl);
  const encodedKey = key
    .split('/')
    .map((seg) => encodeURIComponent(seg))
    .join('/');
  return `${base}/${encodeURIComponent(slug)}/files/${encodedKey}`;
}

export async function requestPersistentStorage() {
  try {
    if (typeof navigator !== 'undefined' && typeof navigator.storage?.persist === 'function') {
      return await navigator.storage.persist();
    }
  } catch {
    // ignore
  }
  return false;
}

export async function checkStorageHeadroom(requiredBytes) {
  if (typeof navigator === 'undefined' || typeof navigator.storage?.estimate !== 'function') {
    return { ok: true, freeBytes: null, quotaBytes: null, usageBytes: null };
  }
  try {
    const est = await navigator.storage.estimate();
    const quota = Number(est?.quota || 0);
    const usage = Number(est?.usage || 0);
    if (quota <= 0) return { ok: true, freeBytes: null, quotaBytes: null, usageBytes: null };
    const freeBytes = Math.max(0, quota - usage);
    const needed = Math.round(requiredBytes * 1.1);
    return { ok: freeBytes >= needed, freeBytes, quotaBytes: quota, usageBytes: usage };
  } catch {
    return { ok: true, freeBytes: null, quotaBytes: null, usageBytes: null };
  }
}

/* ==========================================================================
   Phase 1: Online All-CG Saves (72 games) + Auto-Backup + Rance 10 Mirror
   ========================================================================== */

const allCgManifestCache = new Map(); // cdnBaseUrl -> { data, expiresAt }

export async function fetchAllCgManifest(cdnBaseUrl = DEFAULT_CDN_BASE_URL, fetchFn = globalThis.fetch?.bind(globalThis)) {
  const base = normalizeCdnBaseUrl(cdnBaseUrl);
  const cached = allCgManifestCache.get(base);
  if (cached && cached.expiresAt > Date.now()) {
    return cached.data;
  }
  const url = `${base}/allcgsaves/manifest.json`;
  const res = await fetchFn(url, { mode: 'cors' });
  if (!res || !res.ok) {
    throw new Error(`All-CG manifest HTTP ${res?.status || 'ERR'}`);
  }
  const doc = await res.json();
  const rawPacks = Array.isArray(doc?.packs) ? doc.packs : Array.isArray(doc?.games) ? doc.games : [];
  const packsById = new Map();
  for (const row of rawPacks) {
    const gid = normalizeCatalogGameId(row?.gameId || row?.id);
    const key = String(row?.key || '').trim();
    const sha256 = String(row?.sha256 || '').trim().toLowerCase();
    const size = Number(row?.size || 0);
    if (!gid || !isSafeRemoteKey(key) || (sha256 && !isValidSha256(sha256)) || size <= 0 || size > MAX_ALLCG_ZIP_BYTES) {
      continue;
    }
    packsById.set(gid, {
      gameId: gid,
      key,
      size,
      sha256,
      fileCount: Number(row?.fileCount || 0),
      url: buildPayloadUrl(base, 'allcgsaves', key),
    });
  }
  const parsed = { packsById, count: packsById.size };
  allCgManifestCache.set(base, { data: parsed, expiresAt: Date.now() + 10 * 60 * 1000 });
  return parsed;
}

async function saveBackupZip(saveKey, zipBytes) {
  const safeName = `${saveKey.replace(/[^a-zA-Z0-9._-]/g, '_')}.zip`;
  memoryBackups.set(saveKey, zipBytes);
  if (isOpfsSupported()) {
    try {
      const root = await navigator.storage.getDirectory();
      const dir = await root.getDirectoryHandle(OPFS_BACKUPS_ROOT, { create: true });
      await writeFileToOpfs(dir, safeName, zipBytes);
    } catch {
      // memory fallback already saved
    }
  }
}

export async function readSaveBackupZip(saveKey) {
  if (memoryBackups.has(saveKey)) return memoryBackups.get(saveKey);
  if (isOpfsSupported()) {
    try {
      const safeName = `${saveKey.replace(/[^a-zA-Z0-9._-]/g, '_')}.zip`;
      const root = await navigator.storage.getDirectory();
      const dir = await root.getDirectoryHandle(OPFS_BACKUPS_ROOT);
      const fh = await dir.getFileHandle(safeName);
      const f = await fh.getFile();
      return new Uint8Array(await f.arrayBuffer());
    } catch {
      return null;
    }
  }
  return null;
}

async function mirrorRance10UnlockFilesInIdbfs(saveKey, idb = globalThis.indexedDB) {
  const cleanKey = sanitizeZipPath(saveKey);
  if (!cleanKey) return;
  const prefix = `/save/${cleanKey}/`;
  const db = await openIdbfsDb(idb);
  try {
    const tx = db.transaction(IDBFS_STORE_NAME, 'readwrite');
    const store = tx.objectStore(IDBFS_STORE_NAME);
    const topFiles = [];
    let hasSaveDataDir = false;
    const existingSubNames = new Set();

    await new Promise((resolve, reject) => {
      const range =
        typeof globalThis.IDBKeyRange?.bound === 'function'
          ? globalThis.IDBKeyRange.bound(prefix, `${prefix}\uffff`)
          : undefined;
      const req = range ? store.openCursor(range) : store.openCursor();
      req.onsuccess = () => {
        const cursor = req.result;
        if (!cursor) {
          resolve();
          return;
        }
        const key = String(cursor.key);
        if (key.startsWith(prefix)) {
          const rel = key.slice(prefix.length);
          if (rel.toLowerCase().startsWith('savedata/')) {
            hasSaveDataDir = true;
            existingSubNames.add(rel.slice('savedata/'.length).toLowerCase());
          } else if (!rel.includes('/') && RANCE10_MIRROR_FILES.has(rel.toLowerCase()) && cursor.value?.contents) {
            topFiles.push({ name: rel, entry: cursor.value });
          }
        }
        cursor.continue();
      };
      req.onerror = () => reject(req.error || new Error('Failed scanning IDBFS for Rance 10 mirror'));
    });

    if (hasSaveDataDir && topFiles.length > 0) {
      const now = new Date();
      store.put({ timestamp: now, mode: 0o040777 }, `${prefix}SaveData`);
      for (const item of topFiles) {
        if (!existingSubNames.has(item.name.toLowerCase())) {
          store.put(
            {
              timestamp: now,
              mode: item.entry.mode || 0o100666,
              contents: item.entry.contents,
            },
            `${prefix}SaveData/${item.name}`,
          );
        }
      }
    }

    await new Promise((resolve, reject) => {
      tx.oncomplete = () => resolve();
      tx.onerror = () => reject(tx.error || new Error('IDBFS mirror transaction failed'));
      tx.onabort = () => reject(tx.error || new Error('IDBFS mirror transaction aborted'));
    });
  } finally {
    db.close();
  }
}

export async function installAllCgSave({
  saveKey,
  catalogGameId,
  cdnBaseUrl = DEFAULT_CDN_BASE_URL,
  fetchFn = globalThis.fetch?.bind(globalThis),
  idb = globalThis.indexedDB,
} = {}) {
  const gid = normalizeCatalogGameId(catalogGameId);
  if (!gid) throw new Error('Game not matched to online catalog');
  const manifest = await fetchAllCgManifest(cdnBaseUrl, fetchFn);
  const pack = manifest.packsById.get(gid);
  if (!pack) {
    throw new Error(`No All-CG save available for ${gid}`);
  }

  const res = await fetchFn(pack.url, { mode: 'cors' });
  if (!res || !res.ok) {
    throw new Error(`Failed to download All-CG save (HTTP ${res?.status || 'ERR'})`);
  }
  const bytes = new Uint8Array(await res.arrayBuffer());
  if (bytes.byteLength === 0 || bytes.byteLength > MAX_ALLCG_ZIP_BYTES) {
    throw new Error('Downloaded All-CG save has invalid size');
  }
  if (pack.sha256) {
    const actual = await sha256Hex(bytes);
    if (actual && actual !== pack.sha256) {
      throw new Error('All-CG save SHA-256 verification failed');
    }
  }

  // Backup any existing save slot before overwriting
  let backedUp = false;
  try {
    const existingZip = await exportSaveSlotZip(saveKey, idb);
    if (existingZip && existingZip.byteLength > 0) {
      await saveBackupZip(saveKey, existingZip);
      backedUp = true;
    }
  } catch {
    // non-fatal if slot was empty
  }

  const imported = await importSaveZipToSlot(saveKey, bytes, idb);
  if (gid === 'rance10') {
    await mirrorRance10UnlockFilesInIdbfs(saveKey, idb).catch(() => {});
  }
  requestPersistentStorage().catch(() => {});
  return { ...imported, backedUp, pack };
}

export async function restoreSaveBackup(saveKey, idb = globalThis.indexedDB) {
  const backup = await readSaveBackupZip(saveKey);
  if (!backup) {
    throw new Error('No saved backup found for this slot');
  }
  return importSaveZipToSlot(saveKey, backup, idb, { stripSaveDataWrapper: false });
}

/* ==========================================================================
   Phase 1: Virtual Uncensored CG Overlay (12 titles)
   ========================================================================== */

export async function fetchUncensoredManifest(
  catalogGameId,
  cdnBaseUrl = DEFAULT_CDN_BASE_URL,
  fetchFn = globalThis.fetch?.bind(globalThis),
) {
  const gid = normalizeCatalogGameId(catalogGameId);
  if (!gid) throw new Error('Invalid game ID');
  const url = buildPayloadUrl(cdnBaseUrl, gid, 'uncensored/manifest.json');
  const res = await fetchFn(url, { mode: 'cors' });
  if (!res || !res.ok) {
    throw new Error(`Uncensored manifest HTTP ${res?.status || 'ERR'}`);
  }
  const doc = await res.json();
  const key = String(doc?.key || '').trim();
  const fileName = String(doc?.fileName || '').trim();
  const sha256 = String(doc?.sha256 || '').trim().toLowerCase();
  const size = Number(doc?.size || 0);
  if (
    normalizeCatalogGameId(doc?.gameId) !== gid ||
    !key.startsWith('uncensored/') ||
    !isSafeRemoteKey(key) ||
    !fileName ||
    fileName.includes('/') ||
    fileName.includes('\\') ||
    !/uncensored.*\.(?:afa|ald)$/i.test(fileName) ||
    !isValidSha256(sha256) ||
    size <= 0
  ) {
    throw new Error('Invalid uncensored patch manifest');
  }
  return {
    gameId: gid,
    version: String(doc?.version || '1.0'),
    key,
    fileName,
    size,
    sha256,
    summary: String(doc?.summary || ''),
    url: buildPayloadUrl(cdnBaseUrl, gid, key),
  };
}

/* ==========================================================================
   Phase 2: Online `.zip` CN Patches & Mods (4 titles)
   ========================================================================== */

export async function fetchModReleases(
  catalogGameId,
  { isCnPatch = false, cdnBaseUrl = DEFAULT_CDN_BASE_URL, fetchFn = globalThis.fetch?.bind(globalThis) } = {},
) {
  const gid = normalizeCatalogGameId(catalogGameId);
  if (!gid) throw new Error('Invalid game ID');
  const relDir = isCnPatch ? 'cn-patch' : 'mods';
  const url = buildPayloadUrl(cdnBaseUrl, gid, `${relDir}/index.json`);
  const res = await fetchFn(url, { mode: 'cors' });
  if (!res || !res.ok) {
    throw new Error(`Mod catalog HTTP ${res?.status || 'ERR'}`);
  }
  const doc = await res.json();
  const rows = Array.isArray(doc?.releases) ? doc.releases : [];
  const parsed = [];
  for (const row of rows) {
    const key = String(row?.key || '').trim();
    const fileName = String(row?.fileName || '').trim();
    const version = String(row?.version || '').trim();
    const sha256 = String(row?.sha256 || '').trim().toLowerCase();
    const size = Number(row?.size || 0);
    if (!isSafeRemoteKey(key) || !fileName || fileName.includes('/') || fileName.includes('\\') || !version) {
      continue;
    }
    if (sha256 && !isValidSha256(sha256)) continue;
    const isZip = /\.zip$/i.test(fileName);
    const isRar = /\.(?:rar|7z)$/i.test(fileName);
    parsed.push({
      id: Number(row?.fileId || 0),
      version,
      group: String(row?.group || ''),
      isPatch: Boolean(row?.isPatch) || /补丁/.test(version) || /补丁/.test(fileName),
      fileName,
      key,
      size: size > 0 ? size : 0,
      sha256,
      notes: String(row?.changelog || row?.summary || ''),
      url: buildPayloadUrl(cdnBaseUrl, gid, key),
      webSupported: isZip,
      unsupportedReason: isRar ? 'rar' : isZip ? '' : 'archive',
    });
  }
  return parsed;
}

async function getOpfsOverlayDir(gameRecordId, subName, create = false) {
  const root = await navigator.storage.getDirectory();
  const ovRoot = await root.getDirectoryHandle(OPFS_OVERLAYS_ROOT, { create });
  const safeId = String(gameRecordId || 'default').replace(/[^a-zA-Z0-9._-]/g, '_');
  const gDir = await ovRoot.getDirectoryHandle(safeId, { create });
  return gDir.getDirectoryHandle(subName, { create });
}

async function removeOpfsOverlaySubDir(gameRecordId, subName) {
  if (!isOpfsSupported() || !subName) return;
  try {
    const root = await navigator.storage.getDirectory();
    const ovRoot = await root.getDirectoryHandle(OPFS_OVERLAYS_ROOT);
    const safeId = String(gameRecordId || 'default').replace(/[^a-zA-Z0-9._-]/g, '_');
    const gDir = await ovRoot.getDirectoryHandle(safeId);
    await gDir.removeEntry(subName, { recursive: true });
  } catch {
    // ignore if absent
  }
}

export async function removeOnlineModOverlayFiles(gameRecordId, { keepSubDir = null } = {}) {
  if (!isOpfsSupported()) return;
  try {
    const root = await navigator.storage.getDirectory();
    const ovRoot = await root.getDirectoryHandle(OPFS_OVERLAYS_ROOT);
    const safeId = String(gameRecordId || 'default').replace(/[^a-zA-Z0-9._-]/g, '_');
    const gDir = await ovRoot.getDirectoryHandle(safeId);
    const toRemove = [];
    for await (const [name] of gDir.entries()) {
      if ((name === 'mod' || name.startsWith('mod_')) && name !== keepSubDir) {
        toRemove.push(name);
      }
    }
    for (const name of toRemove) {
      await gDir.removeEntry(name, { recursive: true }).catch(() => {});
    }
  } catch {
    // ignore if absent
  }
}

/**
 * Install or mount a `.zip` online Mod / CN patch for a game.
 * - If all entries are Method 0 STORE (e.g. Rance 10 `bfyy-0.62-full.zip` 3.51 GiB),
 *   inspects Central Directory + LFHs via HTTP Range and returns a zero-extract
 *   `remote-store` overlay descriptor (0 MB disk, <2s install!).
 * - If entries use Deflate, streams each entry through `DecompressionStream` directly
 *   into OPFS `alicehub-overlays/<gameId>/mod/...` with O(1) RAM and 1x disk space.
 */
export async function installOnlineZipModOverlay({
  gameRecordId,
  release,
  chunkStore = null,
  fetchFn = globalThis.fetch?.bind(globalThis),
  onProgress = null,
  signal = null,
} = {}) {
  if (!release?.webSupported || !release?.url) {
    throw new Error('Only .zip releases are supported in Web Player');
  }
  const store = chunkStore || getSharedRemoteChunkStore();
  const remoteZip = createRemoteRangeFile({
    url: release.url,
    size: release.size,
    name: release.fileName,
    sha256: release.sha256,
    chunkSize: DEFAULT_REMOTE_CHUNK_SIZE,
    chunkStore: store,
    fetchFn,
  });

  onProgress?.({ phase: 'inspect', done: 0, total: release.size || 1 });
  const layout = await inspectRemoteZipLayout(remoteZip);
  if (signal?.aborted) throw new DOMException('Aborted', 'AbortError');
  if (!layout.entries.length) {
    throw new Error('Mod ZIP archive contains no valid files');
  }

  // Zero-extract streaming fast path for 100% Method 0 STORE archives!
  if (layout.allStored) {
    return {
      mode: 'remote-store',
      version: release.version,
      group: release.group,
      fileName: release.fileName,
      url: release.url,
      size: release.size,
      sha256: release.sha256,
      entryCount: layout.entries.length,
      entries: layout.entries.map((e) => ({
        path: e.path,
        dataOffset: e.dataOffset,
        size: e.size,
      })),
    };
  }

  // Deflate `.zip`: stage extraction into a unique OPFS subdir so any failure
  // preserves the previously active overlay intact until the caller commits.
  if (!isOpfsSupported()) {
    throw new Error('OPFS storage is required to extract compressed Mod/Patch ZIP archives');
  }
  const totalUncompressed = layout.entries.reduce((acc, e) => acc + (e.size || 0), 0);
  const headroom = await checkStorageHeadroom(totalUncompressed);
  if (!headroom.ok) {
    const err = new Error(`Insufficient browser storage space for ${release.fileName}`);
    err.code = 'STORAGE_QUOTA_LOW';
    err.requiredBytes = totalUncompressed;
    err.freeBytes = headroom.freeBytes;
    throw err;
  }

  await requestPersistentStorage();
  const opfsSubDir = `mod_${Date.now().toString(36)}_${Math.random().toString(36).slice(2, 6)}`;
  const modDir = await getOpfsOverlayDir(gameRecordId, opfsSubDir, true);

  let doneBytes = 0;
  let count = 0;
  try {
    for (const item of layout.entries) {
      if (signal?.aborted) {
        throw new DOMException('Aborted', 'AbortError');
      }
      const stream = await item.rawEntry.openStream();
      await writeFileToOpfs(modDir, item.path, stream);
      doneBytes += item.size || 0;
      count += 1;
      onProgress?.({
        phase: 'extract',
        done: doneBytes,
        total: Math.max(1, totalUncompressed),
        count,
        totalFiles: layout.entries.length,
        currentFile: item.path,
      });
    }
  } catch (err) {
    await removeOpfsOverlaySubDir(gameRecordId, opfsSubDir);
    throw err;
  }

  return {
    mode: 'opfs',
    opfsSubDir,
    version: release.version,
    group: release.group,
    fileName: release.fileName,
    url: release.url,
    size: release.size,
    sha256: release.sha256,
    entryCount: count,
    extractedBytes: doneBytes,
  };
}

/**
 * Case-insensitively merge active virtual overlays (Mod/CN-Patch + Uncensored CG)
 * on top of a game's base `fileMap` before mounting into `LAZYFS`.
 */
export async function applyVirtualOverlays(
  game,
  baseFileMap,
  { chunkStore = null, fetchFn = globalThis.fetch?.bind(globalThis), onNetworkActivity = null } = {},
) {
  const overlays = game?.onlineOverlays;
  if (!overlays || (!overlays.mod && !overlays.uncensored?.enabled)) {
    return baseFileMap;
  }

  const merged = new Map(baseFileMap);
  const lowerKeyIndex = new Map();
  for (const k of merged.keys()) {
    lowerKeyIndex.set(k.toLowerCase(), k);
  }
  const putOverlayEntry = (relPath, fileObj) => {
    const norm = sanitizeZipPath(relPath);
    if (!norm) return;
    const existing = lowerKeyIndex.get(norm.toLowerCase());
    if (existing && existing !== norm) {
      merged.delete(existing);
    }
    merged.set(norm, fileObj);
    lowerKeyIndex.set(norm.toLowerCase(), norm);
  };

  const store = chunkStore || getSharedRemoteChunkStore();

  // 1. Mod / CN Patch overlay
  if (overlays.mod) {
    const mod = overlays.mod;
    if (mod.mode === 'remote-store' && Array.isArray(mod.entries) && mod.url) {
      const parentRange = createRemoteRangeFile({
        url: mod.url,
        size: mod.size,
        name: mod.fileName,
        sha256: mod.sha256,
        chunkSize: DEFAULT_REMOTE_CHUNK_SIZE,
        chunkStore: store,
        fetchFn,
        onNetworkActivity,
      });
      for (const entry of mod.entries) {
        const sub = createRemoteSubRangeFile(parentRange, entry.dataOffset, entry.size, entry.path);
        putOverlayEntry(entry.path, sub);
      }
    } else if (mod.mode === 'opfs' && isOpfsSupported()) {
      try {
        const modDir = await getOpfsOverlayDir(game.id, mod.opfsSubDir || 'mod', false);
        const files = await collectOpfsDirFiles(modDir);
        for (const [rel, file] of files.entries()) {
          putOverlayEntry(rel, file);
        }
      } catch {
        // ignore missing OPFS overlay
      }
    }
  }

  // 2. Uncensored CG overlay (highest priority)
  if (overlays.uncensored?.enabled && overlays.uncensored.url && overlays.uncensored.fileName) {
    const unc = overlays.uncensored;
    const rangeFile = createRemoteRangeFile({
      url: unc.url,
      size: unc.size,
      name: unc.fileName,
      sha256: unc.sha256,
      chunkSize: DEFAULT_REMOTE_CHUNK_SIZE,
      chunkStore: store,
      fetchFn,
      onNetworkActivity,
    });
    putOverlayEntry(unc.fileName, rangeFile);
  }

  return merged;
}

async function collectOpfsDirFiles(dirHandle, prefix = '', out = new Map()) {
  for await (const [name, handle] of dirHandle.entries()) {
    const rel = prefix ? `${prefix}/${name}` : name;
    if (handle.kind === 'directory') {
      await collectOpfsDirFiles(handle, rel, out);
    } else if (handle.kind === 'file') {
      out.set(rel, await handle.getFile());
    }
  }
  return out;
}

/* ==========================================================================
   Phase 2: Online Game Manifest, Instant Streaming Play & Resumable Offline Download
   ========================================================================== */

export async function fetchGameManifest(
  slug,
  cdnBaseUrl = DEFAULT_CDN_BASE_URL,
  fetchFn = globalThis.fetch?.bind(globalThis),
) {
  const base = normalizeCdnBaseUrl(cdnBaseUrl);
  const url = `${base}/${encodeURIComponent(slug)}/manifest.json`;
  const res = await fetchFn(url, { mode: 'cors' });
  if (!res || !res.ok) {
    throw new Error(`Game manifest HTTP ${res?.status || 'ERR'} (${slug})`);
  }
  const doc = await res.json();
  const rawFiles = Array.isArray(doc?.files) ? doc.files : [];
  const files = [];
  let totalBytes = 0;
  for (const f of rawFiles) {
    const path = sanitizeZipPath(f?.path || '');
    const key = String(f?.key || '').trim();
    const size = Number(f?.size || 0);
    const sha256 = String(f?.sha256 || '').trim().toLowerCase();
    if (!path || !isSafeRemoteKey(key) || size < 0) continue;
    totalBytes += size;
    files.push({
      path,
      key,
      size,
      sha256: isValidSha256(sha256) ? sha256 : '',
      extract: Boolean(f?.extract),
      url: buildPayloadUrl(base, slug, key),
    });
  }
  if (files.length === 0) {
    throw new Error(`Empty manifest for ${slug}`);
  }
  return {
    slug,
    gameName: String(doc?.gameName || slug),
    baseName: String(doc?.baseName || slug),
    totalBytes,
    files,
  };
}

function shouldPreloadCoreFile(entry) {
  if (entry.extract) return false;
  if (LOOSE_AUDIO_RE.test(entry.path)) return true; // Never lazy-stream loose audio inside audio_callback
  if (entry.size <= CORE_PRELOAD_MAX_BYTES && CORE_CONFIG_RE.test(entry.path)) return true;
  if (entry.size <= 512 * 1024) return true; // Tiny metadata/script files
  return false;
}

export function createStreamingLibraryRecord(catalogEntry, uiLang = 'zh') {
  const title = catalogEntry.titles?.[uiLang] || catalogEntry.titles?.zh || catalogEntry.titles?.en || catalogEntry.id;
  const saveKey = deriveSaveKey(catalogEntry.engine, catalogEntry.defaultDir || catalogEntry.id);
  return {
    id: `online:${catalogEntry.id}`,
    gameId: catalogEntry.id,
    catalogGameId: catalogEntry.id,
    catalogSlug: catalogEntry.slug || catalogEntry.id,
    title,
    engine: catalogEntry.engine,
    codeFile: catalogEntry.ain || '',
    iniFile: '',
    saveKey,
    sourceType: 'online-stream',
    sourceName: catalogEntry.defaultDir || catalogEntry.id,
    totalBytes: catalogEntry.sizeBytes || 0,
    fileCount: 0,
    addedAt: Date.now(),
    lastPlayedAt: 0,
    encoding: 'auto',
    onlineOverlays: {},
  };
}

/**
 * Resolve a streaming online game into a ready-to-mount `fileMap` (small core files &
 * loose audio preloaded into OPFS/RAM; multi-GB `.afa`/`.ald`/`.apeg` backed by
 * `RemoteRangeFile` + persistent OPFS chunk cache).
 */
export async function resolveOnlineStreamingFiles(
  game,
  {
    cdnBaseUrl = DEFAULT_CDN_BASE_URL,
    chunkStore = null,
    fetchFn = globalThis.fetch?.bind(globalThis),
    onProgress = null,
    onNetworkActivity = null,
    signal = null,
  } = {},
) {
  const slug = game.catalogSlug || game.catalogGameId;
  if (!slug) throw new Error('Missing catalog slug for online streaming game');

  onProgress?.({ phase: 'manifest', done: 0, total: 1 });
  const manifest = await fetchGameManifest(slug, cdnBaseUrl, fetchFn);
  if (signal?.aborted) throw new DOMException('Aborted', 'AbortError');

  const store = chunkStore || getSharedRemoteChunkStore();
  let coreDir = null;
  if (isOpfsSupported()) {
    try {
      const root = await navigator.storage.getDirectory();
      const coreRoot = await root.getDirectoryHandle(OPFS_CORE_CACHE_ROOT, { create: true });
      coreDir = await coreRoot.getDirectoryHandle(slug.replace(/[^a-zA-Z0-9._-]/g, '_'), { create: true });
    } catch {
      coreDir = null;
    }
  }

  const fileMap = new Map();
  const coreQueue = [];
  const auxZips = [];
  let coreTotalBytes = 0;

  for (const entry of manifest.files) {
    if (entry.extract) {
      if (MANUAL_ZIP_RE.test(entry.path.split('/').pop() || '')) continue; // Skip HTML Manual.zip
      auxZips.push(entry);
      continue;
    }
    if (shouldPreloadCoreFile(entry)) {
      coreQueue.push(entry);
      coreTotalBytes += entry.size;
    } else {
      const isMovie = MOVIE_RE.test(entry.path);
      fileMap.set(
        entry.path,
        createRemoteRangeFile({
          url: entry.url,
          size: entry.size,
          name: entry.path,
          sha256: entry.sha256,
          chunkSize: isMovie ? MOVIE_REMOTE_CHUNK_SIZE : DEFAULT_REMOTE_CHUNK_SIZE,
          chunkStore: store,
          fetchFn,
          onNetworkActivity,
        }),
      );
    }
  }

  // Preload core files in parallel (concurrency = 6), reusing already cached OPFS files
  let coreDoneBytes = 0;
  let nextIdx = 0;
  const worker = async () => {
    while (nextIdx < coreQueue.length) {
      if (signal?.aborted) throw new DOMException('Aborted', 'AbortError');
      const item = coreQueue[nextIdx++];
      let fileObj = null;

      if (coreDir) {
        try {
          const existing = await getOpfsFileAtPath(coreDir, item.path);
          if (existing && existing.size === item.size) {
            fileObj = existing;
          }
        } catch {
          // cache miss
        }
      }

      if (!fileObj) {
        const res = await fetchFn(item.url, { mode: 'cors', signal });
        if (!res || !res.ok) {
          throw new Error(`Failed loading core file ${item.path} (HTTP ${res?.status || 'ERR'})`);
        }
        const bytes = new Uint8Array(await res.arrayBuffer());
        if (item.sha256) {
          const actual = await sha256Hex(bytes);
          if (actual && actual !== item.sha256) {
            throw new Error(`SHA-256 mismatch for ${item.path}`);
          }
        }
        if (coreDir) {
          try {
            await writeFileToOpfs(coreDir, item.path, bytes);
            fileObj = await getOpfsFileAtPath(coreDir, item.path);
          } catch {
            fileObj = new Blob([bytes]);
          }
        } else {
          fileObj = new Blob([bytes]);
        }
      }

      fileMap.set(item.path, fileObj);
      coreDoneBytes += item.size;
      onProgress?.({
        phase: 'core',
        done: coreDoneBytes,
        total: Math.max(1, coreTotalBytes),
        currentFile: item.path,
      });
    }
  };

  await Promise.all(Array.from({ length: Math.min(6, coreQueue.length) }, () => worker()));

  // Extract small auxiliary ZIP entries (e.g. Data_MPD.zip, portraits.zip, Dungeon.zip, Data_NSPic.zip)
  for (const zipEntry of auxZips) {
    if (signal?.aborted) throw new DOMException('Aborted', 'AbortError');
    if (zipEntry.size > AUX_ZIP_MAX_EXTRACT_BYTES && !coreDir) {
      throw new Error(`${zipEntry.path} (${Math.round(zipEntry.size / 1048576)} MiB) requires OPFS offline download`);
    }
    const markerName = `_extracted_${zipEntry.sha256.slice(0, 12) || zipEntry.size}.json`;
    let cachedList = null;
    if (coreDir) {
      try {
        const mf = await getOpfsFileAtPath(coreDir, markerName);
        if (mf) cachedList = JSON.parse(await mf.text());
      } catch {
        cachedList = null;
      }
    }
    if (Array.isArray(cachedList) && coreDir) {
      for (const rel of cachedList) {
        const f = await getOpfsFileAtPath(coreDir, rel);
        if (f) fileMap.set(rel, f);
      }
      continue;
    }

    const remoteZip = createRemoteRangeFile({
      url: zipEntry.url,
      size: zipEntry.size,
      name: zipEntry.path,
      sha256: zipEntry.sha256,
      chunkSize: DEFAULT_REMOTE_CHUNK_SIZE,
      chunkStore: store,
      fetchFn,
      onNetworkActivity,
    });
    const { entries } = await openZip(remoteZip);
    const extractedPaths = [];
    for (const ze of entries) {
      if (signal?.aborted) throw new DOMException('Aborted', 'AbortError');
      const safeRel = sanitizeZipPath(ze.path);
      if (!safeRel || safeRel.startsWith('__MACOSX/')) continue;
      if (coreDir) {
        await writeFileToOpfs(coreDir, safeRel, await ze.openStream());
        const f = await getOpfsFileAtPath(coreDir, safeRel);
        if (f) fileMap.set(safeRel, f);
        extractedPaths.push(safeRel);
      } else {
        const bytes = await ze.extract();
        fileMap.set(safeRel, new Blob([bytes]));
      }
    }
    if (coreDir) {
      try {
        await writeFileToOpfs(coreDir, markerName, new TextEncoder().encode(JSON.stringify(extractedPaths)));
      } catch {
        // ignore marker write failure
      }
    }
  }

  // Run engine detection against resolved fileMap (reading small core INI files)
  const detectEntries = [];
  for (const [relPath, fileObj] of fileMap.entries()) {
    const entry = { path: relPath, size: fileObj.size || 0 };
    if (!fileObj.isRemoteRangeFile && (entry.size <= 512 * 1024 || /\.ini$/i.test(relPath) || /^adisk\.dat$/i.test(relPath))) {
      try {
        entry.bytes = new Uint8Array(await fileObj.arrayBuffer());
      } catch {
        // ignore
      }
    }
    detectEntries.push(entry);
  }
  const detected = await detectGameFromFiles(detectEntries).catch(() => null);
  requestPersistentStorage().catch(() => {});

  return { fileMap, manifest, detected };
}

async function getOpfsFileAtPath(dirHandle, relPath) {
  const segs = sanitizeZipPath(relPath).split('/').filter(Boolean);
  if (segs.length === 0) return null;
  const fileName = segs.pop();
  let cur = dirHandle;
  for (const s of segs) {
    cur = await cur.getDirectoryHandle(s);
  }
  const fh = await cur.getFileHandle(fileName);
  return fh.getFile();
}

/**
 * Full resumable offline download of an online game directly into OPFS (`sourceType: 'opfs'`).
 */
export async function downloadOnlineGameOffline(
  catalogEntry,
  {
    cdnBaseUrl = DEFAULT_CDN_BASE_URL,
    uiLang = 'zh',
    fetchFn = globalThis.fetch?.bind(globalThis),
    onProgress = null,
    signal = null,
  } = {},
) {
  if (!isOpfsSupported()) {
    throw new Error('OPFS storage is not supported in this browser; use Instant Streaming instead');
  }

  const slug = catalogEntry.slug || catalogEntry.id;
  const manifest = await fetchGameManifest(slug, cdnBaseUrl, fetchFn);
  if (signal?.aborted) throw new DOMException('Aborted', 'AbortError');

  const downloadFiles = manifest.files.filter(
    (f) => !(f.extract && MANUAL_ZIP_RE.test(f.path.split('/').pop() || '')),
  );
  const totalBytes = downloadFiles.reduce((acc, f) => acc + f.size, 0);

  const headroom = await checkStorageHeadroom(totalBytes);
  if (!headroom.ok) {
    const err = new Error('Insufficient browser storage space for full offline download');
    err.code = 'STORAGE_QUOTA_LOW';
    err.requiredBytes = totalBytes;
    err.freeBytes = headroom.freeBytes;
    throw err;
  }

  await requestPersistentStorage();
  let wakeLock = null;
  try {
    if (typeof navigator !== 'undefined' && typeof navigator.wakeLock?.request === 'function') {
      wakeLock = await navigator.wakeLock.request('screen');
    }
  } catch {
    wakeLock = null;
  }

  const opfsDirName = `online_${slug.replace(/[^a-zA-Z0-9._-]/g, '_')}`;
  const gameDir = await getOpfsGameDir(opfsDirName, true);

  let doneBytes = 0;
  let completedFiles = 0;

  try {
    const looseFiles = downloadFiles.filter((f) => !f.extract);
    const zipFiles = downloadFiles.filter((f) => f.extract);

    let nextIdx = 0;
    const worker = async () => {
      while (nextIdx < looseFiles.length) {
        if (signal?.aborted) throw new DOMException('Aborted', 'AbortError');
        const item = looseFiles[nextIdx++];

        // Resumability: skip already-downloaded files with matching byte size
        let alreadyHave = false;
        try {
          const existing = await getOpfsFileAtPath(gameDir, item.path);
          if (existing && existing.size === item.size) {
            alreadyHave = true;
          }
        } catch {
          alreadyHave = false;
        }

        if (alreadyHave) {
          doneBytes += item.size;
          completedFiles += 1;
          onProgress?.({
            done: doneBytes,
            total: Math.max(1, totalBytes),
            filesDone: completedFiles,
            filesTotal: downloadFiles.length,
            currentFile: item.path,
          });
          continue;
        }

        const res = await fetchFn(item.url, { mode: 'cors', signal });
        if (!res || !res.ok) {
          throw new Error(`Download failed for ${item.path} (HTTP ${res?.status || 'ERR'})`);
        }

        if (item.size <= 32 * 1024 * 1024 || !res.body) {
          const bytes = new Uint8Array(await res.arrayBuffer());
          if (item.sha256) {
            const actual = await sha256Hex(bytes);
            if (actual && actual !== item.sha256) {
              throw new Error(`SHA-256 verification failed for ${item.path}`);
            }
          }
          await writeFileToOpfs(gameDir, item.path, bytes);
          doneBytes += bytes.byteLength;
        } else {
          // Stream large (>32 MiB) files directly to OPFS with live progress
          const reader = res.body.getReader();
          const progressStream = new ReadableStream({
            async pull(controller) {
              if (signal?.aborted) {
                reader.cancel().catch(() => {});
                controller.error(new DOMException('Aborted', 'AbortError'));
                return;
              }
              const { value, done } = await reader.read();
              if (done) {
                controller.close();
                return;
              }
              if (value && value.byteLength > 0) {
                doneBytes += value.byteLength;
                onProgress?.({
                  done: doneBytes,
                  total: Math.max(1, totalBytes),
                  filesDone: completedFiles,
                  filesTotal: downloadFiles.length,
                  currentFile: item.path,
                });
                controller.enqueue(value);
              }
            },
            cancel() {
              reader.cancel().catch(() => {});
            },
          });
          await writeFileToOpfs(gameDir, item.path, progressStream);
        }

        completedFiles += 1;
        onProgress?.({
          done: doneBytes,
          total: Math.max(1, totalBytes),
          filesDone: completedFiles,
          filesTotal: downloadFiles.length,
          currentFile: item.path,
        });
      }
    };

    await Promise.all(Array.from({ length: Math.min(4, looseFiles.length) }, () => worker()));

    // Extract auxiliary `.zip` entries via Range-backed openZip straight into OPFS
    for (const zf of zipFiles) {
      if (signal?.aborted) throw new DOMException('Aborted', 'AbortError');
      const remoteZip = createRemoteRangeFile({
        url: zf.url,
        size: zf.size,
        name: zf.path,
        sha256: zf.sha256,
        chunkSize: DEFAULT_REMOTE_CHUNK_SIZE,
        fetchFn,
      });
      const { entries } = await openZip(remoteZip);
      for (const ze of entries) {
        if (signal?.aborted) throw new DOMException('Aborted', 'AbortError');
        const safeRel = sanitizeZipPath(ze.path);
        if (!safeRel || safeRel.startsWith('__MACOSX/')) continue;
        await writeFileToOpfs(gameDir, safeRel, await ze.openStream());
      }
      doneBytes += zf.size;
      completedFiles += 1;
      onProgress?.({
        done: doneBytes,
        total: Math.max(1, totalBytes),
        filesDone: completedFiles,
        filesTotal: downloadFiles.length,
        currentFile: zf.path,
      });
    }

    // Detect engine/codeFile/saveKey from downloaded OPFS files
    const opfsFiles = await listOpfsGameFiles(opfsDirName);
    const detectEntries = [];
    for (const [relPath, fileObj] of opfsFiles.entries()) {
      const entry = { path: relPath, size: fileObj.size || 0 };
      if (entry.size <= 512 * 1024 || /\.ini$/i.test(relPath) || /^adisk\.dat$/i.test(relPath)) {
        try {
          entry.bytes = new Uint8Array(await fileObj.arrayBuffer());
        } catch {
          // ignore
        }
      }
      detectEntries.push(entry);
    }
    const detected = await detectGameFromFiles(detectEntries).catch(() => null);
    const title =
      catalogEntry.titles?.[uiLang] ||
      catalogEntry.titles?.zh ||
      detected?.title ||
      catalogEntry.id;

    return {
      id: `online:${catalogEntry.id}`,
      gameId: catalogEntry.id,
      catalogGameId: catalogEntry.id,
      catalogSlug: slug,
      title,
      engine: detected?.engine || catalogEntry.engine,
      codeFile: detected?.codeFile || catalogEntry.ain || '',
      iniFile: detected?.iniFile || '',
      saveKey: detected?.saveKey || deriveSaveKey(catalogEntry.engine, catalogEntry.defaultDir || catalogEntry.id),
      sourceType: 'opfs',
      opfsDirName,
      sourceName: catalogEntry.defaultDir || catalogEntry.id,
      totalBytes,
      fileCount: opfsFiles.size,
      addedAt: Date.now(),
      lastPlayedAt: 0,
      encoding: 'auto',
      onlineOverlays: {},
    };
  } finally {
    if (wakeLock && typeof wakeLock.release === 'function') {
      wakeLock.release().catch(() => {});
    }
  }
}
