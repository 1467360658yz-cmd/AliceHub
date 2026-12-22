/**
 * AliceHub Web Player — Pure-JS ISO-9660 & Raw .mdf Disc Image Reader
 * Supports 2048/0 (ISO), 2352/16 (MODE1/2352), 2352/24 (MODE2/2352),
 * 2448/16 & 2448/24 (MDF/RAW+subchannel) layouts with Joliet (UCS-2BE) + Shift-JIS/UTF-8 names.
 */

import { sanitizeZipPath } from './zip.js';

export function isDiscImageName(fileName) {
  return /\.(iso|mdf)$/i.test(String(fileName || '').trim());
}

const SECTOR_LAYOUTS = Object.freeze([
  { sectorSize: 2048, dataOffset: 0 },
  { sectorSize: 2352, dataOffset: 16 },
  { sectorSize: 2352, dataOffset: 24 },
  { sectorSize: 2448, dataOffset: 16 },
  { sectorSize: 2448, dataOffset: 24 },
]);

const LOGICAL_SECTOR_SIZE = 2048;

function readU32LE(buf, off) {
  return (buf[off] | (buf[off + 1] << 8) | (buf[off + 2] << 16) | (buf[off + 3] << 24)) >>> 0;
}

function decodeUcs2Be(bytes) {
  let out = '';
  for (let i = 0; i + 1 < bytes.length; i += 2) {
    const code = (bytes[i] << 8) | bytes[i + 1];
    if (code === 0) break;
    out += String.fromCharCode(code);
  }
  return out;
}

function decodeIsoName(bytes, isJoliet) {
  let raw;
  if (isJoliet) {
    raw = decodeUcs2Be(bytes);
  } else {
    try {
      raw = new TextDecoder('utf-8', { fatal: true }).decode(bytes);
    } catch {
      try {
        raw = new TextDecoder('shift-jis').decode(bytes);
      } catch {
        raw = new TextDecoder('latin1').decode(bytes);
      }
    }
  }
  const semi = raw.indexOf(';');
  if (semi >= 0) raw = raw.slice(0, semi);
  if (raw.endsWith('.')) raw = raw.slice(0, -1);
  return raw.trim();
}

function isCd001(sec) {
  return (
    sec.byteLength >= 6 &&
    sec[1] === 0x43 &&
    sec[2] === 0x44 &&
    sec[3] === 0x30 &&
    sec[4] === 0x30 &&
    sec[5] === 0x31
  );
}

async function readBlobSlice(source, start, end) {
  if (source instanceof Uint8Array) {
    return source.subarray(start, Math.min(end, source.byteLength));
  }
  if (source instanceof ArrayBuffer) {
    return new Uint8Array(source, start, Math.max(0, Math.min(end, source.byteLength) - start));
  }
  const buf = await source.slice(start, end).arrayBuffer();
  return new Uint8Array(buf);
}

function sourceSize(source) {
  if (source instanceof Uint8Array || source instanceof ArrayBuffer) return source.byteLength;
  return Number(source?.size) || 0;
}

async function readLogicalSector(source, layout, lba) {
  const start = lba * layout.sectorSize + layout.dataOffset;
  const end = start + LOGICAL_SECTOR_SIZE;
  if (start < 0 || end > sourceSize(source)) return null;
  const sec = await readBlobSlice(source, start, end);
  return sec.byteLength === LOGICAL_SECTOR_SIZE ? sec : null;
}

async function readExtentBytes(source, layout, startLba, byteLen) {
  const total = Math.max(0, Number(byteLen) || 0);
  if (total === 0) return new Uint8Array(0);
  if (layout.sectorSize === LOGICAL_SECTOR_SIZE && layout.dataOffset === 0) {
    const start = startLba * LOGICAL_SECTOR_SIZE;
    return readBlobSlice(source, start, start + total);
  }
  const out = new Uint8Array(total);
  let written = 0;
  let lba = startLba;
  while (written < total) {
    const sec = await readLogicalSector(source, layout, lba++);
    if (!sec) break;
    const take = Math.min(LOGICAL_SECTOR_SIZE, total - written);
    out.set(sec.subarray(0, take), written);
    written += take;
  }
  return written === total ? out : out.subarray(0, written);
}

function openExtentStream(source, layout, startLba, byteLen) {
  const total = Math.max(0, Number(byteLen) || 0);
  if (typeof ReadableStream !== 'function') {
    return readExtentBytes(source, layout, startLba, total);
  }
  let written = 0;
  let lba = startLba;
  return new ReadableStream({
    async pull(controller) {
      if (written >= total) {
        controller.close();
        return;
      }
      if (layout.sectorSize === LOGICAL_SECTOR_SIZE && layout.dataOffset === 0) {
        const chunkLen = Math.min(256 * 1024, total - written);
        const start = startLba * LOGICAL_SECTOR_SIZE + written;
        const chunk = await readBlobSlice(source, start, start + chunkLen);
        if (chunk.byteLength === 0) {
          controller.close();
          return;
        }
        written += chunk.byteLength;
        controller.enqueue(chunk);
        return;
      }
      const sectorsPerPull = 64;
      const parts = [];
      let batchBytes = 0;
      for (let i = 0; i < sectorsPerPull && written < total; i++) {
        const sec = await readLogicalSector(source, layout, lba++);
        if (!sec) break;
        const take = Math.min(LOGICAL_SECTOR_SIZE, total - written);
        parts.push(take === LOGICAL_SECTOR_SIZE ? sec : sec.subarray(0, take));
        written += take;
        batchBytes += take;
      }
      if (batchBytes === 0) {
        controller.close();
        return;
      }
      const merged = new Uint8Array(batchBytes);
      let off = 0;
      for (const p of parts) {
        merged.set(p, off);
        off += p.byteLength;
      }
      controller.enqueue(merged);
    },
  });
}

export function isDiscImageFilename(name) {
  return /\.(?:iso|mdf)$/i.test(String(name || ''));
}

export async function openDiscImage(source) {
  const totalBytes = sourceSize(source);
  if (totalBytes < 17 * LOGICAL_SECTOR_SIZE) {
    throw new Error('Not a valid ISO-9660 / MDF disc image');
  }

  let layout = null;
  let rootLba = 0;
  let rootSize = 0;
  let isJoliet = false;

  for (const cand of SECTOR_LAYOUTS) {
    let pvdRootLba = 0;
    let pvdRootSize = 0;
    let jolietRootLba = 0;
    let jolietRootSize = 0;
    let foundPvd = false;
    for (let lba = 16; lba < 48; lba++) {
      const sec = await readLogicalSector(source, cand, lba);
      if (!sec || !isCd001(sec)) break;
      const vdType = sec[0];
      if (vdType === 255) break;
      if (vdType === 1 && !foundPvd) {
        foundPvd = true;
        pvdRootLba = readU32LE(sec, 156 + 2);
        pvdRootSize = readU32LE(sec, 156 + 10);
      } else if (vdType === 2 && sec[88] === 0x25 && sec[89] === 0x2f &&
                 (sec[90] === 0x40 || sec[90] === 0x43 || sec[90] === 0x45)) {
        jolietRootLba = readU32LE(sec, 156 + 2);
        jolietRootSize = readU32LE(sec, 156 + 10);
      }
    }
    if (jolietRootLba > 0 && jolietRootSize > 0) {
      layout = cand;
      rootLba = jolietRootLba;
      rootSize = jolietRootSize;
      isJoliet = true;
      break;
    }
    if (foundPvd && pvdRootLba > 0 && pvdRootSize > 0) {
      layout = cand;
      rootLba = pvdRootLba;
      rootSize = pvdRootSize;
      isJoliet = false;
      break;
    }
  }

  if (!layout) {
    throw new Error('Unrecognized ISO-9660 / MDF volume descriptor');
  }

  const entries = [];
  const visitedDirs = new Set();

  async function walkDir(dirLba, dirSize, prefix, depth) {
    if (depth > 24 || dirLba <= 0 || dirSize <= 0 || visitedDirs.has(dirLba)) return;
    visitedDirs.add(dirLba);
    const data = await readExtentBytes(source, layout, dirLba, Math.min(dirSize, 8 * 1024 * 1024));
    let pos = 0;
    while (pos < data.byteLength) {
      const recLen = data[pos];
      if (recLen === 0) {
        pos = ((pos >> 11) + 1) << 11;
        continue;
      }
      if (pos + recLen > data.byteLength || recLen < 34) break;
      const extentLba = readU32LE(data, pos + 2);
      const dataLen = readU32LE(data, pos + 10);
      const flags = data[pos + 25];
      const idLen = data[pos + 32];
      if (33 + idLen <= recLen) {
        const idBytes = data.subarray(pos + 33, pos + 33 + idLen);
        const isDot = idLen === 1 && (idBytes[0] === 0x00 || idBytes[0] === 0x01);
        if (!isDot) {
          const name = decodeIsoName(idBytes, isJoliet);
          if (name && name !== '.' && name !== '..') {
            const rel = prefix ? `${prefix}/${name}` : name;
            const safeRel = sanitizeZipPath(rel);
            if (safeRel) {
              if (flags & 0x02) {
                await walkDir(extentLba, dataLen, safeRel, depth + 1);
              } else {
                entries.push({
                  path: safeRel,
                  size: dataLen,
                  lba: extentLba,
                  readBytes: async (maxBytes = 256 * 1024) =>
                    readExtentBytes(source, layout, extentLba, Math.min(dataLen, maxBytes)),
                  extract: async () => readExtentBytes(source, layout, extentLba, dataLen),
                  openStream: async () => openExtentStream(source, layout, extentLba, dataLen),
                });
              }
            }
          }
        }
      }
      pos += recLen;
    }
  }

  await walkDir(rootLba, rootSize, '', 0);
  return {
    layout,
    isJoliet,
    entries,
  };
}
