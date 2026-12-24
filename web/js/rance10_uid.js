/**
 * Rance 10 日不落 MOD UID Manager (Web WASM / Emscripten IDBFS)
 *
 * Manages `/save/<saveKey>/AsraTest.ini` (`DKuid:<digits>`) and
 * `/save/<saveKey>/AsraBound.ini` (`bound:<digits>`), which runtime.js mirrors
 * to/from `/game/` at startup and on save sync.
 */

import { deleteSaveSlotFile, readSaveSlotFiles, writeSaveSlotFile } from './storage.js';

export const RANCE10_UID_FILE = 'AsraTest.ini';
export const RANCE10_BOUND_FILE = 'AsraBound.ini';

const UID_PREFIX = 'DKuid:';
const BOUND_PREFIX = 'bound:';
const MAX_UID_LEN = 32;
const MAX_READ_BYTES = 64 * 1024;
const LAUNCH_CONFIG_RE = /^\s*CodeName\s*=/im;
const textEncoder = new TextEncoder();
const textDecoder = new TextDecoder('utf-8');

function stripBom(text) {
  return text.startsWith('\uFEFF') ? text.slice(1) : text;
}

function firstTrimmedLine(text) {
  const trimmedStart = text.trimStart();
  const idx = trimmedStart.search(/[\r\n]/);
  const line = idx >= 0 ? trimmedStart.slice(0, idx) : trimmedStart;
  return line.trim();
}

function isValidDigits(value) {
  if (!value || value.length > MAX_UID_LEN) return false;
  for (let i = 0; i < value.length; i += 1) {
    const code = value.charCodeAt(i);
    if (code < 48 || code > 57) return false;
  }
  return true;
}

export function normalizeRance10UidInput(raw) {
  if (typeof raw !== 'string') return null;
  let trimmed = raw.trim();
  if (trimmed.toLowerCase().startsWith('dkuid:')) {
    trimmed = trimmed.slice(UID_PREFIX.length).trim();
  }
  return isValidDigits(trimmed) ? trimmed : null;
}

export function isLaunchConfigContent(content) {
  if (typeof content !== 'string') return false;
  const cleaned = stripBom(content);
  if (cleaned.trimStart().startsWith(UID_PREFIX)) return false;
  return LAUNCH_CONFIG_RE.test(cleaned);
}

function randomDigit() {
  if (globalThis.crypto?.getRandomValues) {
    const buf = new Uint8Array(1);
    globalThis.crypto.getRandomValues(buf);
    return buf[0] % 10;
  }
  return Math.floor(Math.random() * 10);
}

function clampDigit(val) {
  const n = Number(val);
  if (!Number.isFinite(n)) return randomDigit();
  return Math.max(0, Math.min(9, Math.trunc(n)));
}

export function generateRandomRance10Uid(now = new Date(), randomDigits = null) {
  const d0 = randomDigits && randomDigits.length > 0 ? clampDigit(randomDigits[0]) : randomDigit();
  const d2 = randomDigits && randomDigits.length > 1 ? clampDigit(randomDigits[1]) : randomDigit();
  const d11 = randomDigits && randomDigits.length > 2 ? clampDigit(randomDigits[2]) : randomDigit();
  const month = String(now.getMonth() + 1 + 10).padStart(2, '0');
  const day = String(now.getDate() + 10).padStart(2, '0');
  const hour = String(now.getHours() + 10).padStart(2, '0');
  return `${d0}0${d2}49${month}${day}${hour}${d11}`;
}

export function parseRance10UidFiles(uidText, boundText) {
  const hasUidFile = typeof uidText === 'string';
  const hasBoundFile = typeof boundText === 'string';
  let uid = null;
  let isLaunchConfigConflict = false;
  let isMalformed = false;

  if (hasUidFile) {
    const cleaned = stripBom(uidText);
    const firstLine = firstTrimmedLine(cleaned);
    if (firstLine.startsWith(UID_PREFIX)) {
      const candidate = firstLine.slice(UID_PREFIX.length).trim();
      if (isValidDigits(candidate)) {
        uid = candidate;
      } else {
        isMalformed = true;
      }
    } else if (LAUNCH_CONFIG_RE.test(cleaned)) {
      isLaunchConfigConflict = true;
    } else {
      isMalformed = true;
    }
  }

  let boundUid = null;
  if (hasBoundFile) {
    const firstLine = firstTrimmedLine(stripBom(boundText));
    if (firstLine.startsWith(BOUND_PREFIX)) {
      const candidate = firstLine.slice(BOUND_PREFIX.length).trim();
      if (isValidDigits(candidate)) {
        boundUid = candidate;
      }
    }
  }

  return {
    uid,
    boundUid,
    hasUid: uid !== null,
    hasBound: boundUid !== null,
    hasUidFile,
    hasBoundFile,
    isBoundLocally: uid !== null && boundUid !== null && uid === boundUid,
    isLaunchConfigConflict,
    isMalformed,
  };
}

export function isRance10GameRecord(game, catalogId = null) {
  if (!game || game.engine !== 'xsystem4') return false;
  const norm = String(catalogId || game.catalogId || '').trim().toLowerCase();
  if (norm === 'rance10' || norm === 'rance_10') return true;
  const gid = String(game.gameId || '').trim().toLowerCase();
  if (gid === 'rance10' || gid.includes('rance10') || gid.includes('rance 10')) return true;
  const title = String(game.title || '').trim().toLowerCase();
  return title.includes('rance 10') || title.includes('rance10') || title.includes('兰斯10') || title.includes('ランス10');
}

function findRootFile(files, canonicalName) {
  const lower = canonicalName.toLowerCase();
  for (const f of files) {
    const rel = String(f.relPath || '');
    if (!rel.includes('/') && rel.toLowerCase() === lower) {
      return f;
    }
  }
  return null;
}

function decodeSmallBytes(bytes) {
  if (!bytes || bytes.byteLength > MAX_READ_BYTES) return null;
  return textDecoder.decode(bytes);
}

export async function readRance10UidState(saveKey, idb = globalThis.indexedDB) {
  const files = await readSaveSlotFiles(saveKey, idb);
  const uidEntry = findRootFile(files, RANCE10_UID_FILE);
  const boundEntry = findRootFile(files, RANCE10_BOUND_FILE);
  const uidText = uidEntry ? decodeSmallBytes(uidEntry.bytes) : null;
  const boundText = boundEntry ? decodeSmallBytes(boundEntry.bytes) : null;
  const parsed = parseRance10UidFiles(
    uidEntry ? (uidText ?? '') : null,
    boundEntry ? (boundText ?? '') : null,
  );
  if (uidEntry && uidText === null) {
    parsed.isMalformed = true;
  }
  return {
    ...parsed,
    uidRelPath: uidEntry?.relPath || RANCE10_UID_FILE,
    boundRelPath: boundEntry?.relPath || RANCE10_BOUND_FILE,
  };
}

export async function writeRance10Uid(saveKey, rawInput, idb = globalThis.indexedDB) {
  const normalized = normalizeRance10UidInput(rawInput);
  if (!normalized) {
    const err = new Error('Invalid UID');
    err.code = 'invalid';
    throw err;
  }
  const current = await readRance10UidState(saveKey, idb);
  if (current.isLaunchConfigConflict) {
    const err = new Error('AsraTest.ini is a System 4 launch config');
    err.code = 'conflict';
    throw err;
  }
  const payload = textEncoder.encode(`${UID_PREFIX}${normalized}`);
  await writeSaveSlotFile(saveKey, current.uidRelPath || RANCE10_UID_FILE, payload, Date.now(), idb);
  if (current.hasBoundFile && current.boundUid !== normalized) {
    await deleteSaveSlotFile(saveKey, current.boundRelPath || RANCE10_BOUND_FILE, idb);
  }
  return readRance10UidState(saveKey, idb);
}

export async function generateAndWriteRance10Uid(
  saveKey,
  now = new Date(),
  randomDigits = null,
  idb = globalThis.indexedDB,
) {
  const uid = generateRandomRance10Uid(now, randomDigits);
  return writeRance10Uid(saveKey, uid, idb);
}

export async function clearRance10UidBoundCache(saveKey, idb = globalThis.indexedDB) {
  const current = await readRance10UidState(saveKey, idb);
  if (current.hasBoundFile) {
    await deleteSaveSlotFile(saveKey, current.boundRelPath || RANCE10_BOUND_FILE, idb);
  }
  return readRance10UidState(saveKey, idb);
}

export async function clearRance10Uid(saveKey, idb = globalThis.indexedDB) {
  const current = await readRance10UidState(saveKey, idb);
  if (current.isLaunchConfigConflict) {
    const err = new Error('AsraTest.ini is a System 4 launch config');
    err.code = 'conflict';
    throw err;
  }
  if (current.hasUidFile) {
    await deleteSaveSlotFile(saveKey, current.uidRelPath || RANCE10_UID_FILE, idb);
  }
  if (current.hasBoundFile) {
    await deleteSaveSlotFile(saveKey, current.boundRelPath || RANCE10_BOUND_FILE, idb);
  }
  return readRance10UidState(saveKey, idb);
}
