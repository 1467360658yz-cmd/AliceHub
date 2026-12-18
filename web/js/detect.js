/**
 * AliceHub Web Player — Exact 3-Engine Game Detection & Save Key Derivation
 * Mirrors GameCatalog.kt, local_import.c, GameLibrary.cs, and cmake/switch/hub/model.c.
 */

export const ENGINES = Object.freeze({
  XSYSTEM4: 'xsystem4',
  XSYSTEM35: 'xsystem35',
  SYSTEM3: 'system3',
});

const SYSTEM4_STANDARD_INIS = [
  'System40.ini',
  'AliceStart.ini',
  'AliceStart2.ini',
  'AliceStart.CHS',
];

const SKIP_DIRS_LOWER = new Set([
  '__macosx',
  'android-port',
  'savedata',
  'directx',
]);

const EXCLUDED_ROOT_DIRS_LOWER = new Set([
  '__macosx',
  'android-port',
  'savedata',
  'savedatadsr',
  'directx',
  'backup',
  'backdata',
  'patchcn',
  'patchwm',
  'dll',
  'old',
  '补丁',
  '汉化补丁',
  '备份',
  '备份文件',
  '広告',
  '广告',
  '原版有码备份',
  '无码补丁备份',
  '汉化补丁备份',
  '特典相关',
  '全cg存档',
  '解答集',
]);

const SKIP_FILES_LOWER = new Set([
  'opensavefolder.exe',
  'resetconfig.exe',
  'uninstaller.exe',
]);

const SKIP_EXTENSIONS_LOWER = [
  '.dll',
  '.lnk',
  '.bat',
  '.cmd',
  '.ps1',
  '.mds',
];

const SYSTEM3_DISK_NAMES_LOWER = new Set([
  'adisk.dat',
  'gdisk.dat',
  'agame.dat',
]);

const SYSTEM3_COMPANION_NAMES_LOWER = new Set([
  'acg.dat',
  'acg0.dat',
  'acg3.dat',
  'system3.ini',
]);

export function shouldSkipEntry(name, isDirectory = false) {
  if (!name) return true;
  const lower = name.toLowerCase();
  if (lower.startsWith('.')) {
    if (isDirectory) return true;
    return lower !== '.xsys35rc' && lower !== '.xsys4rc';
  }
  if (SKIP_DIRS_LOWER.has(lower)) return true;
  if (isDirectory) return false;
  if (SKIP_FILES_LOWER.has(lower)) return true;
  for (const ext of SKIP_EXTENSIONS_LOWER) {
    if (lower.endsWith(ext)) return true;
  }
  return false;
}

export function isExcludedRootDir(name) {
  if (!name) return true;
  const lower = name.toLowerCase();
  if (lower.startsWith('.')) return true;
  return EXCLUDED_ROOT_DIRS_LOWER.has(lower);
}

export function isSystem4StandardIni(name) {
  const lower = name.toLowerCase();
  return (
    lower === 'system40.ini' ||
    lower === 'alicestart.ini' ||
    lower === 'alicestart2.ini' ||
    lower === 'alicestart.chs'
  );
}

export function isSystem4Ain(name) {
  const lower = name.toLowerCase();
  return lower.endsWith('.ain') && lower !== 'system39.ain';
}

export function isSystem4ChsCode(name) {
  const lower = name.toLowerCase();
  return lower.endsWith('.chs') && lower !== 'alicestart.chs';
}

export function isSystem4CustomIni(name) {
  const lower = name.toLowerCase();
  if (!lower.endsWith('.ini')) return false;
  if (isSystem4StandardIni(name)) return false;
  return lower !== 'system3.ini' && lower !== 'system39.ini';
}

export function isSystem35ScenarioMarker(name) {
  const lower = name.toLowerCase();
  if (lower === 'adisk.ald' || lower === 'xsystem35.gr') return true;
  if (!lower.endsWith('.ald')) return false;
  const suffixLen = lower.length >= 10 && lower.endsWith('_chs.ald') ? 8 : 4;
  if (lower.length < suffixLen + 2) return false;
  const s = lower.charCodeAt(lower.length - suffixLen - 2);
  const c = lower.charCodeAt(lower.length - suffixLen - 1);
  return s === 115 /* 's' */ && c >= 97 /* 'a' */ && c <= 122 /* 'z' */;
}

export function isSystem39Marker(name) {
  const lower = name.toLowerCase();
  return lower === 'system39.ini' || lower === 'system39.ain';
}

export function isSystem3DiskName(name) {
  return SYSTEM3_DISK_NAMES_LOWER.has(name.toLowerCase());
}

export function isSystem3CompanionName(name) {
  return SYSTEM3_COMPANION_NAMES_LOWER.has(name.toLowerCase());
}

export function isValidSystem3DiskHeader(bytes, fileSize) {
  if (!bytes || bytes.length < 4) return false;
  const totalSize = typeof fileSize === 'number' ? fileSize : bytes.length;
  if (totalSize < 4) return false;
  const link = bytes[0] | (bytes[1] << 8);
  const data = bytes[2] | (bytes[3] << 8);
  return link > 0 && data > link && (data - 1) * 256 < totalSize;
}

function isAsciiOnly(bytes) {
  for (let i = 0; i < bytes.length; i++) {
    if (bytes[i] >= 0x80) return false;
  }
  return true;
}

/**
 * Matches xsystem4/src/savedata.c:save_text_looks_like_utf8_cjk().
 * Requires meaningful CJK / Kana / fullwidth / high punctuation codepoints (>= 0x2000)
 * so 2-byte GBK sequences that also happen to be valid UTF-8 (e.g. "漏" C2 A9 == "©",
 * "一" D2 BB == "һ") are never mistaken for UTF-8 CJK.
 */
function looksLikeUtf8Cjk(text) {
  let totalNonAscii = 0;
  let expectedNonAscii = 0;
  let cjkOrPunct = 0;
  for (const ch of text) {
    const cp = ch.codePointAt(0);
    if (cp < 0x80) continue;
    totalNonAscii++;
    const isCjkOrPunct =
      (cp >= 0x2000 && cp <= 0x27ff) ||
      (cp >= 0x3000 && cp <= 0x33ff) ||
      (cp >= 0x4e00 && cp <= 0x9fff) ||
      (cp >= 0xf900 && cp <= 0xfaff) ||
      (cp >= 0xfe30 && cp <= 0xffef);
    if (isCjkOrPunct) {
      expectedNonAscii++;
      cjkOrPunct++;
    } else if (cp >= 0x00a0 && cp <= 0x04ff) {
      expectedNonAscii++;
    }
  }
  return cjkOrPunct > 0 && expectedNonAscii === totalNonAscii;
}

/**
 * Decode INI bytes using UTF-8 -> CP932 (Shift-JIS) / GBK heuristic.
 */
export function decodeIniBytes(rawBytes, { preferGbk = false, legacyFile = false } = {}) {
  if (!rawBytes || rawBytes.length === 0) return '';
  const bytes = rawBytes instanceof Uint8Array ? rawBytes : new Uint8Array(rawBytes);

  // Explicit UTF-8 BOM
  if (bytes.length >= 3 && bytes[0] === 0xef && bytes[1] === 0xbb && bytes[2] === 0xbf) {
    return new TextDecoder('utf-8', { fatal: false }).decode(bytes.subarray(3));
  }

  // Fast path: pure ASCII is identical across UTF-8, Shift-JIS, and GBK
  if (isAsciiOnly(bytes)) {
    return new TextDecoder('utf-8', { fatal: false }).decode(bytes);
  }

  // Strict UTF-8 check: guard against 2-byte GBK collisions (e.g. "漏" C2 A9 == "©")
  // when whole-file legacy encoding evidence exists or GBK is preferred.
  try {
    const utf8 = new TextDecoder('utf-8', { fatal: true }).decode(bytes);
    if (looksLikeUtf8Cjk(utf8) || (!legacyFile && !preferGbk)) {
      return utf8;
    }
  } catch {
    // Fall through to legacy CJK codepages
  }

  const sjis = safeDecode('shift_jis', bytes);
  const gbk = safeDecode('gbk', bytes);
  if (sjis === null && gbk === null) {
    return new TextDecoder('utf-8', { fatal: false }).decode(bytes);
  }
  if (sjis === null) return gbk;
  if (gbk === null) return sjis;

  const scoreSjis = scoreDecodedCjk(sjis, false);
  const scoreGbk = scoreDecodedCjk(gbk, true) + (preferGbk && !gbk.includes('\uFFFD') ? 6 : 0);
  return scoreGbk > scoreSjis ? gbk : sjis;
}

function safeDecode(label, bytes) {
  try {
    return new TextDecoder(label, { fatal: false }).decode(bytes);
  } catch {
    return null;
  }
}

function scoreDecodedCjk(text, isGbk) {
  let score = 0;
  for (let i = 0; i < text.length; i++) {
    const code = text.charCodeAt(i);
    if (code === 0xfffd) {
      score -= 20;
    } else if (code < 0x20 && code !== 9 && code !== 10 && code !== 13) {
      score -= 10;
    } else if ((code >= 0x3040 && code <= 0x309f) || (code >= 0x30a0 && code <= 0x30ff)) {
      // Full-width Hiragana / Katakana strongly indicates Japanese Shift-JIS
      score += isGbk ? 2 : 6;
    } else if (code >= 0xff61 && code <= 0xff9f) {
      // Half-width Katakana is classic GBK-misdecoded-as-SJIS mojibake
      score -= 5;
    } else if (code >= 0x4e00 && code <= 0x9fff) {
      score += 3;
    } else if (code >= 0x3000 && code <= 0x303f) {
      score += 2;
    } else if (code >= 0xff01 && code <= 0xff60) {
      score += 2;
    } else if (code >= 0x0080 && code < 0x0400) {
      score -= 2;
    }
  }
  return score;
}

/**
 * Parse raw INI bytes line-by-line and decode each key's value independently.
 * Avoids Shift-JIS Japanese comment lines polluting GBK GameName values in fan-translated CN INIs.
 */
export function parseIniBytes(rawBytes, { preferGbk = false } = {}) {
  const result = new Map();
  if (!rawBytes || rawBytes.length === 0) return result;
  const bytes = rawBytes instanceof Uint8Array ? rawBytes : new Uint8Array(rawBytes);

  // Inspect whole-file encoding evidence BEFORE skipping comment lines:
  // - UTF-8 BOM or valid whole-file UTF-8 containing CJK/fullwidth chars -> forceUtf8
  // - Any invalid UTF-8 bytes anywhere in the file (e.g. legacy comments or values) -> legacyFile
  //   so per-value decoding never treats 2-byte GBK collisions (like "漏" C2 A9 == "©") as UTF-8.
  let pos = 0;
  let forceUtf8 = false;
  let legacyFile = false;
  if (bytes.length >= 3 && bytes[0] === 0xef && bytes[1] === 0xbb && bytes[2] === 0xbf) {
    pos = 3;
    forceUtf8 = true;
  } else if (!isAsciiOnly(bytes)) {
    try {
      const wholeUtf8 = new TextDecoder('utf-8', { fatal: true }).decode(bytes);
      if (looksLikeUtf8Cjk(wholeUtf8)) {
        forceUtf8 = true;
      }
    } catch {
      legacyFile = true;
    }
  }

  const asciiDec = new TextDecoder('latin1');
  while (pos < bytes.length) {
    let lineEnd = pos;
    while (lineEnd < bytes.length && bytes[lineEnd] !== 0x0a && bytes[lineEnd] !== 0x0d) {
      lineEnd++;
    }
    let start = pos;
    let end = lineEnd;
    pos = lineEnd + 1;
    if (pos < bytes.length && bytes[lineEnd] === 0x0d && bytes[pos] === 0x0a) {
      pos++;
    }

    // Trim leading ASCII whitespace
    while (start < end && (bytes[start] === 0x20 || bytes[start] === 0x09)) start++;
    while (end > start && (bytes[end - 1] === 0x20 || bytes[end - 1] === 0x09)) end--;
    if (start >= end) continue;

    // Skip comment lines (;, #, //) and [Section] headers before any encoding heuristics
    const b0 = bytes[start];
    if (b0 === 0x3b || b0 === 0x23) continue; // ';' or '#'
    if (b0 === 0x2f && start + 1 < end && bytes[start + 1] === 0x2f) continue; // '//'
    if (b0 === 0x5b && bytes[end - 1] === 0x5d) continue; // '[...]'

    // Locate '=' separator (ASCII keys only appear before '=')
    let eq = -1;
    for (let i = start; i < end; i++) {
      if (bytes[i] === 0x3d) {
        eq = i;
        break;
      }
    }
    if (eq <= start) continue;

    const key = asciiDec.decode(bytes.subarray(start, eq)).trim().toLowerCase();
    if (!key) continue;

    let vStart = eq + 1;
    let vEnd = end;
    while (vStart < vEnd && (bytes[vStart] === 0x20 || bytes[vStart] === 0x09)) vStart++;
    while (vEnd > vStart && (bytes[vEnd - 1] === 0x20 || bytes[vEnd - 1] === 0x09)) vEnd--;
    if (vStart >= vEnd) continue;

    let valBytes;
    if (bytes[vStart] === 0x22) {
      // Quoted value: extract bytes between opening and closing '"'
      let closeQ = -1;
      for (let i = vStart + 1; i < vEnd; i++) {
        if (bytes[i] === 0x22) {
          closeQ = i;
          break;
        }
      }
      valBytes = closeQ > vStart ? bytes.subarray(vStart + 1, closeQ) : bytes.subarray(vStart + 1, vEnd);
    } else {
      // Unquoted value: stop at inline comment markers (;, #, //).
      // Safe for UTF-8, Shift-JIS, and GBK because trail/continuation bytes are all >= 0x40.
      let cut = vEnd;
      for (let i = vStart; i < vEnd; i++) {
        const ch = bytes[i];
        if (ch === 0x3b || ch === 0x23 || (ch === 0x2f && i + 1 < vEnd && bytes[i + 1] === 0x2f)) {
          cut = i;
          break;
        }
      }
      valBytes = bytes.subarray(vStart, cut);
    }

    const decoded = forceUtf8
      ? new TextDecoder('utf-8', { fatal: false }).decode(valBytes).trim()
      : decodeIniBytes(valBytes, { preferGbk, legacyFile }).trim();
    if (decoded) {
      result.set(key, decoded);
    }
  }
  return result;
}

/**
 * Parse INI text into a case-insensitive Map (keys stored lowercased).
 * Preserves last non-empty value for each key, matching GameLibrary.cs & model.c.
 */
export function parseIniText(text) {
  const result = new Map();
  if (!text) return result;
  const lines = text.split(/\r?\n/);
  for (let rawLine of lines) {
    let line = rawLine.replace(/^\uFEFF/, '').trim();
    if (!line || line.startsWith(';') || line.startsWith('#') || line.startsWith('//')) {
      continue;
    }
    if (line.startsWith('[') && line.endsWith(']')) {
      continue;
    }
    const eq = line.indexOf('=');
    if (eq <= 0) continue;
    const key = line.slice(0, eq).trim().toLowerCase();
    const val = parseIniValue(line.slice(eq + 1));
    if (val) {
      result.set(key, val);
    }
  }
  return result;
}

export function parseIniValue(rawValue) {
  const val = String(rawValue || '').trim();
  if (!val) return '';
  if (val.startsWith('"')) {
    const closeQuote = val.indexOf('"', 1);
    return closeQuote > 0 ? val.slice(1, closeQuote).trim() : val.replace(/^"+|"+$/g, '').trim();
  }
  let cut = val.length;
  const semi = val.indexOf(';');
  if (semi >= 0 && semi < cut) cut = semi;
  const slashes = val.indexOf('//');
  if (slashes >= 0 && slashes < cut) cut = slashes;
  const hash = val.indexOf('#');
  if (hash >= 0 && hash < cut) cut = hash;
  return val.slice(0, cut).trim();
}

/**
 * Exact 64-bit FNV-1a hex digest (16 lowercase hex chars) over UTF-8 bytes.
 * Matches GameLibrary.cs and cmake/switch/hub/model.c.
 */
export function fnv1a64Hex(input) {
  const bytes = new TextEncoder().encode(String(input ?? ''));
  let hash = 14695981039346656037n;
  const prime = 1099511628211n;
  const mask = 0xffffffffffffffffn;
  for (let i = 0; i < bytes.length; i++) {
    hash = ((hash ^ BigInt(bytes[i])) * prime) & mask;
  }
  return hash.toString(16).padStart(16, '0');
}

export function sanitizeGameId(name) {
  const cleaned = String(name || '')
    .replace(/[\x00-\x1f\x7f/\\:*?"<>|]/g, '_')
    .replace(/^\.+/, '')
    .trim();
  return cleaned || 'game';
}

export function deriveSaveKey(engine, gameId, saveFolder = null) {
  const safeId = sanitizeGameId(gameId);
  if (engine === ENGINES.SYSTEM3) {
    return `system3/${safeId}`;
  }
  if (engine === ENGINES.XSYSTEM35) {
    return `xsystem35/${safeId}`;
  }
  const folder = typeof saveFolder === 'string' ? saveFolder.trim() : '';
  if (!folder || folder.toLowerCase() === 'savedata') {
    return `xsystem4/${safeId}`;
  }
  if (folder.toLowerCase() === 'savedatadsr') {
    return `xsystem4/${safeId}__SaveDataDSR`;
  }
  return `xsystem4/.launch-entries/${safeId}/${fnv1a64Hex(folder)}`;
}

function normalizeRelPath(rawPath) {
  const parts = String(rawPath || '')
    .replace(/\\/g, '/')
    .split('/')
    .filter((seg) => seg && seg !== '.');
  if (parts.some((seg) => seg === '..')) return null;
  return parts.join('/');
}

function hasChineseHints(fileNames) {
  for (const name of fileNames) {
    const lower = name.toLowerCase();
    if (
      lower === 'chs.tbl' ||
      lower === 'alicestart.chs' ||
      lower === 'haru_c.ain' ||
      lower === 'alicecn.ain' ||
      lower === 'gbk.ain' ||
      lower.endsWith('_chs.ald') ||
      lower.endsWith('_cn.ain') ||
      lower.endsWith('_cn.afa') ||
      lower.includes('汉化') ||
      lower.includes('中文')
    ) {
      return true;
    }
  }
  return false;
}

/**
 * Inspect a flat file list (each entry: { path, size?, readBytes?: (maxBytes?) => Promise<Uint8Array> | Uint8Array })
 * and locate the game root (up to depth 3), detect engine, active INI, title, and saveKey.
 */
export async function detectGameFromFiles(entries, options = {}) {
  const {
    sourceName = 'game',
    maxDepth = 3,
  } = options;

  // Build directory tree from normalized paths
  const dirs = new Map(); // dirPath ('' for root) -> { files: Map<lowerName, entry>, subdirs: Set<string> }
  const ensureDir = (dirPath) => {
    let node = dirs.get(dirPath);
    if (!node) {
      node = { files: new Map(), subdirs: new Set() };
      dirs.set(dirPath, node);
    }
    return node;
  };
  ensureDir('');

  const allNormalizedFiles = [];
  for (const rawEntry of entries || []) {
    const entry = typeof rawEntry === 'string' ? { path: rawEntry } : rawEntry;
    const norm = normalizeRelPath(entry.path);
    if (!norm) continue;
    const segments = norm.split('/');
    const fileName = segments[segments.length - 1];

    // Check if any ancestor directory is skipped (dotdirs, __MACOSX, SaveData, DirectX)
    let skipped = false;
    for (let i = 0; i < segments.length - 1; i++) {
      if (shouldSkipEntry(segments[i], true)) {
        skipped = true;
        break;
      }
    }
    if (skipped || shouldSkipEntry(fileName, false)) continue;

    // Register parent chain
    let cur = '';
    for (let i = 0; i < segments.length - 1; i++) {
      const next = cur ? `${cur}/${segments[i]}` : segments[i];
      ensureDir(cur).subdirs.add(next);
      ensureDir(next);
      cur = next;
    }
    const dirNode = ensureDir(cur);
    const lowerName = fileName.toLowerCase();
    if (!dirNode.files.has(lowerName)) {
      const item = {
        ...entry,
        path: norm,
        name: fileName,
        dir: cur,
      };
      dirNode.files.set(lowerName, item);
      allNormalizedFiles.push(item);
    }
  }

  // Build lookup helper for resolving relative paths inside a candidate root
  const fileIndexByLowerPath = new Map();
  for (const f of allNormalizedFiles) {
    fileIndexByLowerPath.set(f.path.toLowerCase(), f);
  }

  // BFS by depth (0..maxDepth) so shallowest recognized root wins (matching local_import.c)
  let best = null;
  let queue = [{ dirPath: '', depth: 0 }];
  while (queue.length > 0) {
    const nextQueue = [];
    // Sort lexicographically (case-insensitive) at each depth for determinism
    queue.sort((a, b) => a.dirPath.toLowerCase().localeCompare(b.dirPath.toLowerCase()));

    for (const { dirPath, depth } of queue) {
      const dirNode = dirs.get(dirPath);
      if (!dirNode) continue;

      const candidate = await inspectCandidateDir(dirPath, dirNode, fileIndexByLowerPath);
      if (candidate) {
        best = { ...candidate, rootPrefix: dirPath, depth };
        break;
      }

      if (depth < maxDepth) {
        for (const subPath of dirNode.subdirs) {
          const leaf = subPath.split('/').pop();
          if (isExcludedRootDir(leaf)) continue;
          nextQueue.push({ dirPath: subPath, depth: depth + 1 });
        }
      }
    }
    if (best) break;
    queue = nextQueue;
  }

  if (!best) return null;

  const folderName = best.rootPrefix
    ? best.rootPrefix.split('/').pop()
    : sanitizeFolderDisplay(sourceName);
  const title = best.title || folderName || 'Untitled Game';
  const gameId = sanitizeGameId(folderName || title);
  const saveKey = deriveSaveKey(best.engine, gameId, best.saveFolder);

  return {
    engine: best.engine,
    rootPrefix: best.rootPrefix,
    depth: best.depth,
    title,
    gameId,
    saveKey,
    activeIni: best.activeIni || null,
    saveFolder: best.saveFolder || null,
    xsystem35Gr: best.xsystem35Gr || null,
    codeFile: best.codeFile || null,
    folderName,
  };
}

function sanitizeFolderDisplay(sourceName) {
  return String(sourceName || 'game')
    .replace(/\.zip$/i, '')
    .replace(/[/\\]+$/, '')
    .split(/[/\\]/)
    .pop() || 'game';
}

async function readSmallBytes(entry, maxBytes = 256 * 1024) {
  if (!entry) return null;
  if (entry.bytes instanceof Uint8Array) return entry.bytes;
  if (typeof entry.readBytes === 'function') {
    try {
      const data = await entry.readBytes(maxBytes);
      return data ? (data instanceof Uint8Array ? data : new Uint8Array(data)) : null;
    } catch {
      return null;
    }
  }
  if (entry.file && typeof entry.file.slice === 'function') {
    try {
      const buf = await entry.file.slice(0, maxBytes).arrayBuffer();
      return new Uint8Array(buf);
    } catch {
      return null;
    }
  }
  return null;
}

function resolveConfiguredCodeFile(codeName, dirPath, dirNode, fileIndexByLowerPath) {
  if (!codeName) return null;
  const cleaned = codeName.replace(/\\/g, '/').trim().replace(/^\/+/, '');
  const segments = cleaned.split('/');
  if (!cleaned || cleaned.includes('\0') || segments.includes('..') || cleaned.includes(':')) return null;

  // Check exact relative path inside candidate root first
  const fullLower = (dirPath ? `${dirPath}/${cleaned}` : cleaned).toLowerCase();
  const byRel = fileIndexByLowerPath.get(fullLower);
  if (byRel && (isSystem4Ain(byRel.name) || isSystem4ChsCode(byRel.name))) {
    if (byRel.size === undefined || byRel.size > 0) return byRel;
  }

  // Fallback: match leaf filename in candidate root (handles Windows path prefixes)
  const leaf = cleaned.split('/').pop();
  if (leaf && (isSystem4Ain(leaf) || isSystem4ChsCode(leaf))) {
    const byLeaf = dirNode.files.get(leaf.toLowerCase());
    if (byLeaf && (byLeaf.size === undefined || byLeaf.size > 0)) return byLeaf;
  }
  return null;
}

async function inspectCandidateDir(dirPath, dirNode, fileIndexByLowerPath) {
  const entries = Array.from(dirNode.files.values()).filter(
    (e) => e.size === undefined || e.size > 0,
  );
  if (entries.length === 0) return null;

  const fileNames = entries.map((e) => e.name);
  const preferGbk = hasChineseHints(fileNames);

  const standardInis = new Map(); // lowerName -> entry
  const customInis = [];
  const ainFiles = [];
  const chsCodeFiles = [];

  let hasChsTbl = false;
  let hasChsConfig = false;
  let hasHaruCn = false;
  let hasSys35Scenario = false;
  let hasSys39Marker = false;
  let xsystem35Gr = null;
  let sys39IniEntry = null;
  let sys3IniEntry = null;
  const sys3Disks = [];
  let hasSys3Companion = false;

  for (const entry of entries) {
    const lower = entry.name.toLowerCase();
    if (isSystem4StandardIni(entry.name)) {
      standardInis.set(lower, entry);
      if (lower === 'alicestart.chs') hasChsConfig = true;
    } else if (isSystem4CustomIni(entry.name)) {
      customInis.push(entry);
    } else if (isSystem4Ain(entry.name)) {
      ainFiles.push(entry);
      if (lower === 'haru_c.ain') hasHaruCn = true;
    } else if (isSystem4ChsCode(entry.name)) {
      chsCodeFiles.push(entry);
    } else if (lower === 'chs.tbl') {
      hasChsTbl = true;
      hasChsConfig = true;
    } else if (isSystem35ScenarioMarker(entry.name)) {
      hasSys35Scenario = true;
      if (lower === 'xsystem35.gr') xsystem35Gr = entry.name;
    } else if (isSystem39Marker(entry.name)) {
      hasSys39Marker = true;
      if (lower === 'system39.ini') sys39IniEntry = entry;
    } else if (isSystem3DiskName(entry.name)) {
      sys3Disks.push(entry);
    } else if (isSystem3CompanionName(entry.name)) {
      hasSys3Companion = true;
      if (lower === 'system3.ini') sys3IniEntry = entry;
    }
  }

  // Parse standard INIs lazily (cache parsed Maps)
  const parsedInis = new Map();
  const getParsedIni = async (entry) => {
    if (!entry) return null;
    const key = entry.path.toLowerCase();
    if (parsedInis.has(key)) return parsedInis.get(key);
    const bytes = await readSmallBytes(entry);
    const map = bytes ? parseIniBytes(bytes, { preferGbk }) : new Map();
    parsedInis.set(key, map);
    return map;
  };

  // Validate custom INIs whose CodeName= points to an existing .ain / .chs file
  customInis.sort((a, b) => a.name.toLowerCase().localeCompare(b.name.toLowerCase()));
  const validCustomInis = [];
  for (const ini of customInis) {
    const parsed = await getParsedIni(ini);
    const codeName = parsed?.get('codename');
    const resolvedCode = resolveConfiguredCodeFile(codeName, dirPath, dirNode, fileIndexByLowerPath);
    if (resolvedCode) {
      validCustomInis.push({ ini, parsed, resolvedCode });
    }
  }

  // Determine System 4 active INI using exact priority:
  // AliceStart.CHS (if CHS.TBL) -> AliceStart2.ini (if haru_c.ain)
  // -> System40.ini -> AliceStart.ini -> AliceStart2.ini -> AliceStart.CHS -> custom INI
  let activeIniEntry = null;
  if (hasChsTbl && standardInis.has('alicestart.chs')) {
    activeIniEntry = standardInis.get('alicestart.chs');
  } else if (hasHaruCn && standardInis.has('alicestart2.ini')) {
    activeIniEntry = standardInis.get('alicestart2.ini');
  } else {
    for (const stdName of SYSTEM4_STANDARD_INIS) {
      const hit = standardInis.get(stdName.toLowerCase());
      if (hit) {
        activeIniEntry = hit;
        break;
      }
    }
  }
  if (!activeIniEntry && validCustomInis.length > 0) {
    activeIniEntry = validCustomInis[0].ini;
  }

  // Determine System 4 code file(s)
  ainFiles.sort((a, b) => a.name.toLowerCase().localeCompare(b.name.toLowerCase()));
  chsCodeFiles.sort((a, b) => a.name.toLowerCase().localeCompare(b.name.toLowerCase()));

  let sys4CodeFile = ainFiles[0] || null;
  let activeIniParsed = null;

  if (activeIniEntry) {
    activeIniParsed = await getParsedIni(activeIniEntry);
    const configured = resolveConfiguredCodeFile(
      activeIniParsed?.get('codename'),
      dirPath,
      dirNode,
      fileIndexByLowerPath,
    );
    if (configured) {
      sys4CodeFile = configured;
    }
  }

  if (!sys4CodeFile && validCustomInis.length > 0) {
    sys4CodeFile = validCustomInis[0].resolvedCode;
  }

  if (!sys4CodeFile && chsCodeFiles.length > 0) {
    // Check if any standard INI references a .chs file via CodeName=
    for (const stdEntry of standardInis.values()) {
      const parsed = await getParsedIni(stdEntry);
      const resolved = resolveConfiguredCodeFile(
        parsed?.get('codename'),
        dirPath,
        dirNode,
        fileIndexByLowerPath,
      );
      if (resolved) {
        sys4CodeFile = resolved;
        break;
      }
    }
    if (!sys4CodeFile && hasChsConfig) {
      sys4CodeFile = chsCodeFiles[0];
    }
  }

  const hasSystem4Ini = standardInis.size > 0 || validCustomInis.length > 0;
  const hasSystem4Code = sys4CodeFile !== null;

  // Rule 1: xsystem4
  if ((hasSystem4Ini && hasSystem4Code) || (hasSystem4Code && !hasSys35Scenario && !hasSys39Marker)) {
    let title = extractSystem4Title(activeIniParsed);
    if (!title) {
      for (const stdName of SYSTEM4_STANDARD_INIS) {
        const entry = standardInis.get(stdName.toLowerCase());
        if (!entry || entry === activeIniEntry) continue;
        title = extractSystem4Title(await getParsedIni(entry));
        if (title) break;
      }
    }
    const saveFolder = activeIniParsed?.get('savefolder') || null;
    return {
      engine: ENGINES.XSYSTEM4,
      activeIni: activeIniEntry ? activeIniEntry.name : null,
      codeFile: sys4CodeFile ? sys4CodeFile.name : null,
      saveFolder,
      title,
    };
  }

  // Rule 2: xsystem35
  if (hasSys35Scenario || hasSys39Marker) {
    let title = null;
    if (sys39IniEntry) {
      const parsed = await getParsedIni(sys39IniEntry);
      title = parsed?.get('gamename') || parsed?.get('regist') || null;
    }
    return {
      engine: ENGINES.XSYSTEM35,
      xsystem35Gr,
      title,
    };
  }

  // Rule 3: system3
  if (sys3Disks.length > 0 && hasSys3Companion) {
    let validDisk = false;
    for (const disk of sys3Disks) {
      const hdr = await readSmallBytes(disk, 4);
      if (hdr) {
        if (isValidSystem3DiskHeader(hdr, disk.size ?? hdr.length)) {
          validDisk = true;
          break;
        }
      } else if (disk.size === undefined || disk.size >= 4) {
        // Filename-only detection fallback when byte reader isn't provided
        validDisk = true;
        break;
      }
    }
    if (validDisk) {
      let title = null;
      if (sys3IniEntry) {
        const parsed = await getParsedIni(sys3IniEntry);
        title = parsed?.get('title') || parsed?.get('gamename') || null;
      }
      return {
        engine: ENGINES.SYSTEM3,
        title,
      };
    }
  }

  return null;
}

function extractSystem4Title(parsedIni) {
  if (!parsedIni) return null;
  return parsedIni.get('gamename') || parsedIni.get('regist') || null;
}
