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

import { detectGameFromFiles, deriveSaveKey, parseIniBytes } from './detect.js';
import {
  DEFAULT_REMOTE_CHUNK_SIZE,
  MOVIE_REMOTE_CHUNK_SIZE,
  createPersistentChunkStore,
  createRemoteRangeFile,
  createRemoteSubRangeFile,
  inspectRemoteZipLayout,
} from './remote_fs.js';
import {
  deleteOpfsGame,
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
const AIN_PRELOAD_MAX_BYTES = 24 * 1024 * 1024;
const FONT_PRELOAD_MAX_BYTES = 32 * 1024 * 1024;
const LOOSE_AUDIO_PRELOAD_FILE_MAX = 1 * 1024 * 1024;
const LOOSE_AUDIO_PRELOAD_TOTAL_MAX = 16 * 1024 * 1024;
const AUX_ZIP_MAX_EXTRACT_BYTES = 80 * 1024 * 1024;
const OPFS_CORE_CACHE_ROOT = 'alicehub-online-core';
const OPFS_OVERLAYS_ROOT = 'alicehub-overlays';
const OPFS_BACKUPS_ROOT = 'alicehub-save-backups';

const LOOSE_AUDIO_RE = /\.(?:ogg|wav|mp3|opus|flac|mid|midi|m4a)$/i;
const AIN_PRELOAD_RE = /\.(?:ain|chs)$/i;
const FONT_PRELOAD_RE = /\.(?:ttf|otf|ttc)$/i;
const CORE_CONFIG_RE = /\.(?:ini|ex|tbl|inc|slk|txt|bgi|wai|fnl|dat|cfg|xml|json)$/i;
const MOVIE_RE = /\.(?:apeg|mpg|mpeg|ogv|webm|mp4)$/i;
const MANUAL_ZIP_RE = /^manual\.zip$/i;
const SYS3_HEADER_DAT_RE = /(?:^|\/)(?:adisk|gdisk|agame)\.dat$/i;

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
  'afbgmmode.asd',
  'afcgmode.asd',
  'collection.asd',
  'globalsave.asd',
  'commonsystemdata.sav',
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
    .normalize('NFKC')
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

  // 2. Match against static catalog (expected .ain, exact id/slug/dir/titles in pass 1, aliases in pass 2)
  const games = catalog?.games || [];
  if (games.length === 0) return null;

  // 2a. Exact .ain filename match (for xsystem4)
  if (lowerNames.size > 0) {
    for (const entry of games) {
      if (game.engine && entry.engine !== game.engine) continue;
      if (entry.ain && lowerNames.has(entry.ain.toLowerCase())) {
        return normalizeCatalogGameId(entry.id);
      }
    }
  }

  const saveLeaf = typeof game.saveKey === 'string' && game.saveKey.includes('/')
    ? game.saveKey.split('/').slice(1).join('/')
    : game.saveKey;
  const candidates = [game.title, game.gameId, game.sourceName, saveLeaf]
    .map(normalizeMatchText)
    .filter((c) => c.length >= 2);
  if (candidates.length === 0) return null;

  // Pass 1: exact canonical ID, slug, defaultDir, or localized titles (zero cross-title ambiguity)
  for (const entry of games) {
    if (game.engine && entry.engine !== game.engine) continue;
    const primaryKeys = [
      entry.id,
      entry.slug,
      entry.defaultDir,
      entry.titles?.zh,
      entry.titles?.en,
      entry.titles?.ja,
    ]
      .map(normalizeMatchText)
      .filter((k) => k.length >= 2);

    for (const cand of candidates) {
      if (primaryKeys.includes(cand)) {
        return normalizeCatalogGameId(entry.id);
      }
    }
  }

  // Pass 2: aliases (only when Pass 1 found no exact match)
  for (const entry of games) {
    if (game.engine && entry.engine !== game.engine) continue;
    const aliasKeys = (entry.aliases || [])
      .map(normalizeMatchText)
      .filter((k) => k.length >= 2);
    for (const cand of candidates) {
      if (aliasKeys.includes(cand)) {
        return normalizeCatalogGameId(entry.id);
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

function fnv1a64Hex(input) {
  const bytes = new TextEncoder().encode(String(input || ''));
  let hash = 0xcbf29ce484222325n;
  const prime = 0x100000001b3n;
  const mask = 0xffffffffffffffffn;
  for (let i = 0; i < bytes.length; i++) {
    hash ^= BigInt(bytes[i]);
    hash = (hash * prime) & mask;
  }
  return hash.toString(16).padStart(16, '0');
}

function makeSafeOpfsKey(raw) {
  const str = String(raw || 'default');
  const ascii = str.replace(/[^a-zA-Z0-9._-]/g, '_').slice(0, 48);
  return `${ascii}_${fnv1a64Hex(str)}`;
}

// Compact FIPS 180-4 incremental SHA-256 hasher for O(1)-RAM verification of >32 MiB streamed downloads
const SHA256_K = new Uint32Array([
  0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
  0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
  0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
  0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
  0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
  0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
  0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
  0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
]);

export function createSha256Hasher() {
  let h0 = 0x6a09e667, h1 = 0xbb67ae85, h2 = 0x3c6ef372, h3 = 0xa54ff53a;
  let h4 = 0x510e527f, h5 = 0x9b05688c, h6 = 0x1f83d9ab, h7 = 0x5be0cd19;
  const buf = new Uint8Array(64);
  const w = new Uint32Array(64);
  let bufLen = 0;
  let totalBytes = 0;

  function compress(block, off) {
    for (let i = 0; i < 16; i++) {
      const p = off + i * 4;
      w[i] = ((block[p] << 24) | (block[p + 1] << 16) | (block[p + 2] << 8) | block[p + 3]) >>> 0;
    }
    for (let i = 16; i < 64; i++) {
      const a = w[i - 15], b = w[i - 2];
      const s0 = ((a >>> 7) | (a << 25)) ^ ((a >>> 18) | (a << 14)) ^ (a >>> 3);
      const s1 = ((b >>> 17) | (b << 15)) ^ ((b >>> 19) | (b << 13)) ^ (b >>> 10);
      w[i] = (w[i - 16] + s0 + w[i - 7] + s1) >>> 0;
    }
    let a = h0, b = h1, c = h2, d = h3, e = h4, f = h5, g = h6, h = h7;
    for (let i = 0; i < 64; i++) {
      const S1 = ((e >>> 6) | (e << 26)) ^ ((e >>> 11) | (e << 21)) ^ ((e >>> 25) | (e << 7));
      const ch = (e & f) ^ (~e & g);
      const t1 = (h + S1 + ch + SHA256_K[i] + w[i]) >>> 0;
      const S0 = ((a >>> 2) | (a << 30)) ^ ((a >>> 13) | (a << 19)) ^ ((a >>> 22) | (a << 10));
      const maj = (a & b) ^ (a & c) ^ (b & c);
      const t2 = (S0 + maj) >>> 0;
      h = g; g = f; f = e; e = (d + t1) >>> 0;
      d = c; c = b; b = a; a = (t1 + t2) >>> 0;
    }
    h0 = (h0 + a) >>> 0; h1 = (h1 + b) >>> 0; h2 = (h2 + c) >>> 0; h3 = (h3 + d) >>> 0;
    h4 = (h4 + e) >>> 0; h5 = (h5 + f) >>> 0; h6 = (h6 + g) >>> 0; h7 = (h7 + h) >>> 0;
  }

  return {
    update(chunk) {
      const u8 = chunk instanceof Uint8Array ? chunk : new Uint8Array(chunk);
      let off = 0;
      totalBytes += u8.byteLength;
      if (bufLen > 0) {
        const take = Math.min(64 - bufLen, u8.byteLength);
        buf.set(u8.subarray(0, take), bufLen);
        bufLen += take;
        off += take;
        if (bufLen === 64) {
          compress(buf, 0);
          bufLen = 0;
        }
      }
      while (off + 64 <= u8.byteLength) {
        compress(u8, off);
        off += 64;
      }
      if (off < u8.byteLength) {
        buf.set(u8.subarray(off), 0);
        bufLen = u8.byteLength - off;
      }
    },
    digestHex() {
      const bitHi = Math.floor(totalBytes / 0x20000000);
      const bitLo = (totalBytes * 8) >>> 0;
      buf[bufLen++] = 0x80;
      if (bufLen > 56) {
        buf.fill(0, bufLen, 64);
        compress(buf, 0);
        bufLen = 0;
      }
      buf.fill(0, bufLen, 56);
      const dv = new DataView(buf.buffer);
      dv.setUint32(56, bitHi >>> 0, false);
      dv.setUint32(60, bitLo >>> 0, false);
      compress(buf, 0);
      return [h0, h1, h2, h3, h4, h5, h6, h7].map((x) => x.toString(16).padStart(8, '0')).join('');
    },
  };
}

export async function sha256Hex(bytes) {
  const view = bytes instanceof Uint8Array ? bytes : new Uint8Array(bytes);
  const subtle = globalThis.crypto?.subtle;
  if (subtle && typeof subtle.digest === 'function') {
    const digest = await subtle.digest('SHA-256', view);
    const arr = new Uint8Array(digest);
    let hex = '';
    for (let i = 0; i < arr.length; i++) {
      hex += arr[i].toString(16).padStart(2, '0');
    }
    return hex;
  }
  const hasher = createSha256Hasher();
  hasher.update(view);
  return hasher.digestHex();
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
    if (!gid || !isSafeRemoteKey(key) || !isValidSha256(sha256) || size <= 0 || size > MAX_ALLCG_ZIP_BYTES) {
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
  const safeName = `${makeSafeOpfsKey(saveKey)}.zip`;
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
      const safeName = `${makeSafeOpfsKey(saveKey)}.zip`;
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

async function mirrorRance10UnlockFilesInIdbfs(saveKey, idb = globalThis.indexedDB, zipIncludedSaveDataNames = new Set()) {
  const cleanKey = sanitizeZipPath(saveKey);
  if (!cleanKey) return;
  const prefix = `/save/${cleanKey}/`;
  const db = await openIdbfsDb(idb);
  try {
    const tx = db.transaction(IDBFS_STORE_NAME, 'readwrite');
    const txDone = new Promise((resolve, reject) => {
      tx.oncomplete = () => resolve();
      tx.onerror = () => reject(tx.error || new Error('IDBFS mirror transaction failed'));
      tx.onabort = () => reject(tx.error || new Error('IDBFS mirror transaction aborted'));
    });
    const store = tx.objectStore(IDBFS_STORE_NAME);
    const topFiles = [];
    let saveDataDirName = null;

    await new Promise((resolve, reject) => {
      const range =
        typeof globalThis.IDBKeyRange?.bound === 'function'
          ? globalThis.IDBKeyRange.bound(prefix, `${prefix}\uffff`)
          : undefined;
      const req = range ? store.openCursor(range) : store.openCursor();
      req.onsuccess = () => {
        try {
          const cursor = req.result;
          if (!cursor) {
            // Queue mirror puts synchronously inside the final cursor callback before tx auto-commits.
            if (saveDataDirName && topFiles.length > 0) {
              const now = new Date();
              store.put({ timestamp: now, mode: 0o040777 }, `${prefix}${saveDataDirName}`);
              for (const item of topFiles) {
                if (!zipIncludedSaveDataNames.has(item.name.toLowerCase())) {
                  store.put(
                    {
                      timestamp: now,
                      mode: item.entry.mode || 0o100666,
                      contents: item.entry.contents,
                    },
                    `${prefix}${saveDataDirName}/${item.name}`,
                  );
                }
              }
            }
            resolve();
            return;
          }
          const key = String(cursor.key);
          if (key.startsWith(prefix)) {
            const rel = key.slice(prefix.length);
            const firstSeg = rel.split('/')[0];
            if (firstSeg && firstSeg.toLowerCase() === 'savedata') {
              if (!saveDataDirName) saveDataDirName = firstSeg;
            } else if (!rel.includes('/') && RANCE10_MIRROR_FILES.has(rel.toLowerCase()) && cursor.value?.contents) {
              topFiles.push({ name: rel, entry: cursor.value });
            }
          }
          cursor.continue();
        } catch (err) {
          reject(err);
        }
      };
      req.onerror = () => reject(req.error || new Error('Failed scanning IDBFS for Rance 10 mirror'));
    });

    await txDone;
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
  if (bytes.byteLength === 0 || bytes.byteLength > MAX_ALLCG_ZIP_BYTES || (pack.size > 0 && bytes.byteLength !== pack.size)) {
    throw new Error('Downloaded All-CG save has invalid size');
  }
  if (pack.sha256) {
    const actual = await sha256Hex(bytes);
    if (actual && actual !== pack.sha256) {
      throw new Error('All-CG save SHA-256 verification failed');
    }
  }

  // Track whether the imported ZIP itself already supplies SaveData/<file> entries
  const zipSaveDataNames = new Set();
  if (gid === 'rance10') {
    try {
      const { entries } = await openZip(bytes);
      for (const ze of entries) {
        const clean = sanitizeZipPath(ze.path);
        if (clean && /^savedata\/[^/]+$/i.test(clean)) {
          zipSaveDataNames.add(clean.split('/')[1].toLowerCase());
        }
      }
    } catch {
      // let importSaveZipToSlot surface any ZIP errors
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
    await mirrorRance10UnlockFilesInIdbfs(saveKey, idb, zipSaveDataNames).catch(() => {});
  }
  requestPersistentStorage().catch(() => {});
  return { ...imported, backedUp, pack };
}

export async function restoreSaveBackup(saveKey, idb = globalThis.indexedDB) {
  const backup = await readSaveBackupZip(saveKey);
  if (!backup) {
    throw new Error('No saved backup found for this slot');
  }
  return importSaveZipToSlot(saveKey, backup, idb, { stripSaveDataWrapper: false, clearExisting: true });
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
  const safeId = makeSafeOpfsKey(gameRecordId);
  const gDir = await ovRoot.getDirectoryHandle(safeId, { create });
  return gDir.getDirectoryHandle(subName, { create });
}

async function removeOpfsOverlaySubDir(gameRecordId, subName) {
  if (!isOpfsSupported() || !subName) return;
  try {
    const root = await navigator.storage.getDirectory();
    const ovRoot = await root.getDirectoryHandle(OPFS_OVERLAYS_ROOT);
    const safeId = makeSafeOpfsKey(gameRecordId);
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
    const safeId = makeSafeOpfsKey(gameRecordId);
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

export async function clearOnlineCoreCache(slug = null) {
  if (!isOpfsSupported()) return;
  try {
    const root = await navigator.storage.getDirectory();
    if (!slug) {
      await root.removeEntry(OPFS_CORE_CACHE_ROOT, { recursive: true });
      return;
    }
    const coreRoot = await root.getDirectoryHandle(OPFS_CORE_CACHE_ROOT);
    await coreRoot.removeEntry(String(slug).replace(/[^a-zA-Z0-9._-]/g, '_'), { recursive: true });
  } catch {
    // ignore if absent
  }
}

export async function deletePartialOfflineDownload(slug) {
  if (!isOpfsSupported() || !slug) return;
  const opfsDirName = `online_${String(slug).replace(/[^a-zA-Z0-9._-]/g, '_')}`;
  await deleteOpfsGame(opfsDirName).catch(() => {});
}

async function probeRemoteFileSize(url, fetchFn) {
  try {
    const head = await fetchFn(url, { method: 'HEAD', mode: 'cors' });
    if (head && head.ok) {
      const cl = Number(head.headers?.get?.('content-length') || 0);
      if (cl > 0) return cl;
    }
  } catch {
    // fall through to 1-byte Range probe
  }
  try {
    const res = await fetchFn(url, { method: 'GET', mode: 'cors', headers: { Range: 'bytes=0-0' } });
    if (res && (res.status === 206 || res.status === 200)) {
      res.body?.cancel?.().catch(() => {});
      const cr = res.headers?.get?.('content-range') || '';
      const m = /\/(\d+)$/.exec(cr);
      if (m) return Number(m[1]);
      const cl = Number(res.headers?.get?.('content-length') || 0);
      if (cl > 0) return cl;
    }
  } catch {
    // ignore
  }
  return 0;
}

/**
 * Install or mount a `.zip` online Mod / CN patch for a game.
 * - If all entries are Method 0 STORE (e.g. Rance 10 `bfyy-0.62-full.zip` 3.51 GiB),
 *   inspects Central Directory + LFHs via HTTP Range and returns a zero-extract
 *   `remote-store` overlay descriptor (0 MB disk, <2s install!).
 * - If entries use Deflate, streams each entry through `DecompressionStream` directly
 *   into a unique staging OPFS subdir with O(1) RAM so failures never corrupt active overlays.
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
  let effectiveSize = Number(release.size || 0);
  if (effectiveSize <= 0) {
    effectiveSize = await probeRemoteFileSize(release.url, fetchFn);
  }
  if (effectiveSize <= 0) {
    throw new Error(`Unable to determine size for ${release.fileName}`);
  }
  const remoteZip = createRemoteRangeFile({
    url: release.url,
    size: effectiveSize,
    name: release.fileName,
    sha256: release.sha256,
    chunkSize: DEFAULT_REMOTE_CHUNK_SIZE,
    chunkStore: store,
    fetchFn,
  });

  onProgress?.({ phase: 'inspect', done: 0, total: effectiveSize || 1 });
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
      size: effectiveSize,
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
    size: effectiveSize,
    sha256: release.sha256,
    entryCount: count,
    extractedBytes: doneBytes,
  };
}

/**
 * Case-insensitively merge active virtual overlays (Mod/CN-Patch + Uncensored CG)
 * on top of a game's base `fileMap` before mounting into `LAZYFS`, preserving
 * existing directory-segment casing on case-sensitive Emscripten MEMFS.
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
  const dirCaseMap = new Map(); // lower dir path -> original cased dir path

  const indexDirSegments = (relPath) => {
    const segs = relPath.split('/');
    segs.pop();
    let cur = '';
    for (const seg of segs) {
      cur = cur ? `${cur}/${seg}` : seg;
      const low = cur.toLowerCase();
      if (!dirCaseMap.has(low)) dirCaseMap.set(low, cur);
    }
  };

  for (const k of merged.keys()) {
    lowerKeyIndex.set(k.toLowerCase(), k);
    indexDirSegments(k);
  }

  const normalizeDirCasing = (relPath) => {
    const segs = relPath.split('/');
    const fileName = segs.pop();
    if (segs.length === 0) return fileName;
    let built = '';
    for (const seg of segs) {
      const candidate = built ? `${built}/${seg}` : seg;
      const canonical = dirCaseMap.get(candidate.toLowerCase());
      built = canonical || candidate;
      if (!canonical) dirCaseMap.set(candidate.toLowerCase(), built);
    }
    return `${built}/${fileName}`;
  };

  const putOverlayEntry = (relPath, fileObj) => {
    const rawNorm = sanitizeZipPath(relPath);
    if (!rawNorm) return;
    const norm = normalizeDirCasing(rawNorm);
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

/**
 * Re-resolve exact activeIni / codeFile / xsystem35Gr after virtual overlays merge
 * (handles mods/CN-patches adding AsraTest.ini, AliceStart.CHS, AliceStart2.ini,
 * DaiSengoku.ain, or changing filename casing on case-sensitive Emscripten MEMFS).
 */
export async function resolveLaunchTargetAfterOverlays(game, fileMap) {
  if (!game || !fileMap || fileMap.size === 0) return game;
  const topFiles = new Map(); // lower filename -> exact filename
  for (const relPath of fileMap.keys()) {
    if (!relPath.includes('/')) {
      topFiles.set(relPath.toLowerCase(), relPath);
    }
  }

  if (game.engine === 'xsystem4') {
    // 1. Check mod-specific launch targets matching desktop OverlayManager.cs
    const gid = normalizeCatalogGameId(game.catalogGameId);
    let nextIni = game.activeIni || null;
    let nextCode = game.codeFile || '';

    // Check if an overlay changed casing of existing activeIni / codeFile
    if (nextIni && topFiles.has(nextIni.toLowerCase())) {
      nextIni = topFiles.get(nextIni.toLowerCase());
    }
    if (nextCode && topFiles.has(nextCode.toLowerCase())) {
      nextCode = topFiles.get(nextCode.toLowerCase());
    }

    // Priority promotion for CN patches & mods (AsraTest.ini > AliceStart.CHS > AliceStart2.ini)
    if (topFiles.has('asratest.ini')) {
      nextIni = topFiles.get('asratest.ini');
    } else if (topFiles.has('alicestart.chs') && topFiles.has('chs.tbl')) {
      nextIni = topFiles.get('alicestart.chs');
    } else if (topFiles.has('alicestart2.ini')) {
      nextIni = topFiles.get('alicestart2.ini');
    } else if (!nextIni) {
      if (topFiles.has('alicestart.ini')) nextIni = topFiles.get('alicestart.ini');
      else if (topFiles.has('system40.ini')) nextIni = topFiles.get('system40.ini');
    }

    if (gid === 'sengokurance' && topFiles.has('daisengoku.ain') && !topFiles.has('asratest.ini')) {
      nextCode = topFiles.get('daisengoku.ain');
      if (nextIni && nextIni.toLowerCase() === 'alicestart.ini') {
        nextIni = null; // Launch DaiSengoku.ain directly if mod lacks AsraTest.ini
      }
    } else if (nextIni && fileMap.has(nextIni)) {
      // Refresh CodeName from the active INI (mods/CN patches often redirect CodeName to a new .ain/.chs)
      try {
        const iniSource = fileMap.get(nextIni);
        let rawBytes = null;
        if (iniSource instanceof Uint8Array) {
          rawBytes = iniSource;
        } else if (iniSource && typeof iniSource.arrayBuffer === 'function') {
          rawBytes = new Uint8Array(await iniSource.arrayBuffer());
        }
        if (rawBytes && rawBytes.byteLength > 0 && rawBytes.byteLength <= 1024 * 1024) {
          const parsed = parseIniBytes(rawBytes, { preferGbk: nextIni.toLowerCase() === 'alicestart.chs' });
          const codeName = sanitizeZipPath(String(parsed.get('codename') || ''));
          if (codeName) {
            const matchedExact = topFiles.get(codeName.toLowerCase());
            if (matchedExact) {
              nextCode = matchedExact;
            } else {
              for (const rel of fileMap.keys()) {
                if (rel.toLowerCase() === codeName.toLowerCase()) {
                  nextCode = rel;
                  break;
                }
              }
            }
          }
        }
      } catch {
        // Keep existing codeFile if INI cannot be read
      }
    }

    return { ...game, activeIni: nextIni, codeFile: nextCode };
  }

  if (game.engine === 'xsystem35') {
    let nextGr = game.xsystem35Gr || null;
    if (nextGr && topFiles.has(nextGr.toLowerCase())) {
      nextGr = topFiles.get(nextGr.toLowerCase());
    } else if (!nextGr && topFiles.has('xsystem35.gr')) {
      nextGr = topFiles.get('xsystem35.gr');
    }
    return { ...game, xsystem35Gr: nextGr };
  }

  return game;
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

function shouldPreloadCoreFile(entry, looseAudioBudget) {
  if (entry.extract) return false;
  if (AIN_PRELOAD_RE.test(entry.path) && entry.size <= AIN_PRELOAD_MAX_BYTES) return true;
  if (FONT_PRELOAD_RE.test(entry.path) && entry.size <= FONT_PRELOAD_MAX_BYTES) return true;
  if (LOOSE_AUDIO_RE.test(entry.path)) {
    // Preload small SE/jingles (<=1 MiB, up to 16 MiB total); large MP3/OGG BGM tracks
    // stream on demand via audio_bridge.js's LAZYFS direct read instead of stalling boot.
    if (entry.size <= LOOSE_AUDIO_PRELOAD_FILE_MAX && looseAudioBudget.used + entry.size <= LOOSE_AUDIO_PRELOAD_TOTAL_MAX) {
      looseAudioBudget.used += entry.size;
      return true;
    }
    return false;
  }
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
    activeIni: null,
    xsystem35Gr: null,
    rootPrefix: '',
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

function createLinkedAbortController(parentSignal) {
  const ctrl = new AbortController();
  const onParentAbort = () => ctrl.abort();
  if (parentSignal) {
    if (parentSignal.aborted) {
      ctrl.abort();
    } else {
      parentSignal.addEventListener('abort', onParentAbort, { once: true });
    }
  }
  return {
    controller: ctrl,
    signal: ctrl.signal,
    cleanup() {
      parentSignal?.removeEventListener?.('abort', onParentAbort);
    },
  };
}

async function removeOpfsFileAtPath(dirHandle, relPath) {
  try {
    const segs = sanitizeZipPath(relPath).split('/').filter(Boolean);
    if (segs.length === 0) return;
    const fileName = segs.pop();
    let cur = dirHandle;
    for (const s of segs) {
      cur = await cur.getDirectoryHandle(s);
    }
    await cur.removeEntry(fileName);
  } catch {
    // ignore if absent
  }
}

async function buildDetectEntries(fileMap) {
  const detectEntries = [];
  for (const [relPath, fileObj] of fileMap.entries()) {
    const entry = { path: relPath, size: fileObj.size || 0 };
    if (!fileObj.isRemoteRangeFile) {
      if (SYS3_HEADER_DAT_RE.test(relPath) && typeof fileObj.slice === 'function') {
        try {
          entry.bytes = new Uint8Array(await fileObj.slice(0, 4).arrayBuffer());
        } catch {
          // ignore
        }
      } else if (entry.size <= 512 * 1024 || /\.ini$/i.test(relPath)) {
        try {
          entry.bytes = new Uint8Array(await fileObj.arrayBuffer());
        } catch {
          // ignore
        }
      }
    }
    detectEntries.push(entry);
  }
  return detectEntries;
}

/**
 * Resolve a streaming online game into a ready-to-mount `fileMap` (core `.ain`/`.ini`/small
 * assets preloaded into OPFS/RAM; multi-GB `.afa`/`.ald`/`.apeg`/BGM backed by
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

  let fileMap = new Map();
  const coreQueue = [];
  const auxZips = [];
  const looseAudioBudget = { used: 0 };
  let coreTotalBytes = 0;

  for (const entry of manifest.files) {
    if (entry.extract) {
      if (MANUAL_ZIP_RE.test(entry.path.split('/').pop() || '')) continue; // Skip HTML Manual.zip
      auxZips.push(entry);
      continue;
    }
    if (shouldPreloadCoreFile(entry, looseAudioBudget)) {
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

  // Preload core files in parallel (concurrency = 6) with linked abort on first failure
  const linked = createLinkedAbortController(signal);
  let coreDoneBytes = 0;
  let nextIdx = 0;
  let firstError = null;

  const worker = async () => {
    while (nextIdx < coreQueue.length && !firstError) {
      if (linked.signal.aborted) {
        if (!firstError) firstError = new DOMException('Aborted', 'AbortError');
        return;
      }
      const item = coreQueue[nextIdx++];
      try {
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
          const res = await fetchFn(item.url, { mode: 'cors', signal: linked.signal });
          if (!res || !res.ok) {
            throw new Error(`Failed loading core file ${item.path} (HTTP ${res?.status || 'ERR'})`);
          }
          const bytes = new Uint8Array(await res.arrayBuffer());
          if (item.size > 0 && bytes.byteLength !== item.size) {
            throw new Error(`Size mismatch for ${item.path} (${bytes.byteLength} != ${item.size})`);
          }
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
      } catch (err) {
        if (!firstError) {
          firstError = err;
          linked.controller.abort();
        }
        return;
      }
    }
  };

  try {
    await Promise.allSettled(Array.from({ length: Math.min(6, coreQueue.length) }, () => worker()));
    if (firstError) throw firstError;
  } finally {
    linked.cleanup();
  }

  // Extract small auxiliary ZIP entries (e.g. Data_MPD.zip, portraits.zip, Dungeon.zip, Data_NSPic.zip)
  for (const zipEntry of auxZips) {
    if (signal?.aborted) throw new DOMException('Aborted', 'AbortError');
    if (zipEntry.size > AUX_ZIP_MAX_EXTRACT_BYTES && !coreDir) {
      throw new Error(`${zipEntry.path} (${Math.round(zipEntry.size / 1048576)} MiB) requires OPFS offline download`);
    }
    const pathHash = fnv1a64Hex(zipEntry.path).slice(0, 8);
    const markerName = `_extracted_${pathHash}_${zipEntry.sha256.slice(0, 12) || zipEntry.size}.json`;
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
      let cacheValid = true;
      const loaded = [];
      for (const rel of cachedList) {
        try {
          const f = await getOpfsFileAtPath(coreDir, rel);
          if (!f) {
            cacheValid = false;
            break;
          }
          loaded.push([rel, f]);
        } catch {
          cacheValid = false;
          break;
        }
      }
      if (cacheValid) {
        for (const [rel, f] of loaded) fileMap.set(rel, f);
        continue;
      }
      await removeOpfsFileAtPath(coreDir, markerName);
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

  // Run engine detection with explicit sourceName so every game gets its own distinct saveKey!
  const sourceName = game.sourceName || game.catalogGameId || slug;
  const detectEntries = await buildDetectEntries(fileMap);
  const detected = await detectGameFromFiles(detectEntries, { sourceName }).catch(() => null);

  // Strip detected.rootPrefix (if manifest/aux ZIP wrapped files under a subdir) so /game/* is always root
  if (detected?.rootPrefix) {
    const pfx = `${detected.rootPrefix}/`;
    const stripped = new Map();
    for (const [k, v] of fileMap.entries()) {
      if (k.startsWith(pfx)) stripped.set(k.slice(pfx.length), v);
    }
    if (stripped.size > 0) {
      fileMap = stripped;
    }
  }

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

  const opfsDirName = `online_${slug.replace(/[^a-zA-Z0-9._-]/g, '_')}`;
  const gameDir = await getOpfsGameDir(opfsDirName, true);

  // Subtract already-downloaded files before quota pre-check so resumable downloads work cleanly
  const looseFiles = downloadFiles.filter((f) => !f.extract);
  const zipFiles = downloadFiles.filter((f) => f.extract);
  const alreadyHavePaths = new Set();
  let alreadyHaveBytes = 0;
  for (const item of looseFiles) {
    try {
      const existing = await getOpfsFileAtPath(gameDir, item.path);
      if (existing && existing.size === item.size) {
        alreadyHavePaths.add(item.path);
        alreadyHaveBytes += item.size;
      }
    } catch {
      // not downloaded yet
    }
  }

  const remainingBytes = Math.max(0, totalBytes - alreadyHaveBytes);
  const headroom = await checkStorageHeadroom(remainingBytes);
  if (!headroom.ok) {
    const err = new Error('Insufficient browser storage space for full offline download');
    err.code = 'STORAGE_QUOTA_LOW';
    err.requiredBytes = remainingBytes;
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

  let doneBytes = 0;
  let completedFiles = 0;
  const linked = createLinkedAbortController(signal);

  try {
    let nextIdx = 0;
    let firstError = null;
    const worker = async () => {
      while (nextIdx < looseFiles.length && !firstError) {
        if (linked.signal.aborted) {
          if (!firstError) firstError = new DOMException('Aborted', 'AbortError');
          return;
        }
        const item = looseFiles[nextIdx++];
        try {
          if (alreadyHavePaths.has(item.path)) {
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

          const res = await fetchFn(item.url, { mode: 'cors', signal: linked.signal });
          if (!res || !res.ok) {
            throw new Error(`Download failed for ${item.path} (HTTP ${res?.status || 'ERR'})`);
          }

          if (item.size <= 32 * 1024 * 1024 || !res.body) {
            const bytes = new Uint8Array(await res.arrayBuffer());
            if (item.size > 0 && bytes.byteLength !== item.size) {
              throw new Error(`Size mismatch for ${item.path} (${bytes.byteLength} != ${item.size})`);
            }
            if (item.sha256) {
              const actual = await sha256Hex(bytes);
              if (actual && actual !== item.sha256) {
                throw new Error(`SHA-256 verification failed for ${item.path}`);
              }
            }
            await writeFileToOpfs(gameDir, item.path, bytes);
            doneBytes += bytes.byteLength;
          } else {
            // Stream large (>32 MiB) files directly to OPFS with O(1)-RAM incremental SHA-256 + exact byte verification
            const hasher = item.sha256 ? createSha256Hasher() : null;
            let fileReceived = 0;
            const reader = res.body.getReader();
            const progressStream = new ReadableStream({
              async pull(controller) {
                if (linked.signal.aborted) {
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
                  const u8 = value instanceof Uint8Array ? value : new Uint8Array(value);
                  fileReceived += u8.byteLength;
                  doneBytes += u8.byteLength;
                  if (hasher) hasher.update(u8);
                  onProgress?.({
                    done: doneBytes,
                    total: Math.max(1, totalBytes),
                    filesDone: completedFiles,
                    filesTotal: downloadFiles.length,
                    currentFile: item.path,
                  });
                  controller.enqueue(u8);
                }
              },
              cancel() {
                reader.cancel().catch(() => {});
              },
            });
            try {
              await writeFileToOpfs(gameDir, item.path, progressStream);
              if (item.size > 0 && fileReceived !== item.size) {
                throw new Error(`Size mismatch for ${item.path} (${fileReceived} != ${item.size})`);
              }
              if (hasher && hasher.digestHex() !== item.sha256) {
                throw new Error(`SHA-256 verification failed for ${item.path}`);
              }
            } catch (streamErr) {
              await removeOpfsFileAtPath(gameDir, item.path);
              throw streamErr;
            }
          }

          completedFiles += 1;
          onProgress?.({
            done: doneBytes,
            total: Math.max(1, totalBytes),
            filesDone: completedFiles,
            filesTotal: downloadFiles.length,
            currentFile: item.path,
          });
        } catch (err) {
          if (!firstError) {
            firstError = err;
            linked.controller.abort();
          }
          return;
        }
      }
    };

    await Promise.allSettled(Array.from({ length: Math.min(4, looseFiles.length) }, () => worker()));
    if (firstError) throw firstError;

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

    // Detect engine/activeIni/codeFile/xsystem35Gr/saveKey with explicit sourceName
    const sourceName = catalogEntry.defaultDir || catalogEntry.id;
    const opfsFiles = await listOpfsGameFiles(opfsDirName);
    const detectEntries = await buildDetectEntries(opfsFiles);
    const detected = await detectGameFromFiles(detectEntries, { sourceName }).catch(() => null);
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
      activeIni: detected?.activeIni || null,
      xsystem35Gr: detected?.xsystem35Gr || null,
      rootPrefix: detected?.rootPrefix || '',
      saveKey: detected?.saveKey || deriveSaveKey(catalogEntry.engine, sourceName),
      sourceType: 'opfs',
      opfsDirName,
      sourceName,
      totalBytes,
      fileCount: opfsFiles.size,
      addedAt: Date.now(),
      lastPlayedAt: 0,
      encoding: 'auto',
      onlineOverlays: {},
    };
  } finally {
    linked.cleanup();
    if (wakeLock && typeof wakeLock.release === 'function') {
      wakeLock.release().catch(() => {});
    }
  }
}
