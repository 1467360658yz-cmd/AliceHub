/**
 * AliceHub Web Player — Pure-JS Streaming ZIP Reader & Stored ZIP Writer
 * Zero dependencies. Supports Store (0), Deflate (8 via DecompressionStream),
 * ZIP64 archives (> 4 GiB), UTF-8 + CP932/GBK filenames, and Zip Slip protection.
 */

import { decodeIniBytes } from './detect.js';

const SIG_LFH = 0x04034b50;
const SIG_CDH = 0x02014b50;
const SIG_EOCD = 0x06054b50;
const SIG_ZIP64_EOCD = 0x06064b50;
const SIG_ZIP64_LOCATOR = 0x07064b50;

const STREAM_CHUNK_SIZE = 1024 * 1024; // 1 MiB

// Precompute IEEE 802.3 CRC-32 lookup table
const CRC32_TABLE = (() => {
  const table = new Uint32Array(256);
  for (let i = 0; i < 256; i++) {
    let c = i;
    for (let k = 0; k < 8; k++) {
      c = (c & 1) !== 0 ? (0xedb88320 ^ (c >>> 1)) : (c >>> 1);
    }
    table[i] = c >>> 0;
  }
  return table;
})();

export function crc32(bytes) {
  const data = bytes instanceof Uint8Array ? bytes : new Uint8Array(bytes);
  let c = 0xffffffff;
  for (let i = 0; i < data.length; i++) {
    c = CRC32_TABLE[(c ^ data[i]) & 0xff] ^ (c >>> 8);
  }
  return (c ^ 0xffffffff) >>> 0;
}

/**
 * Sanitize a ZIP entry path to prevent Zip Slip (`../`, absolute paths, drive letters).
 * Returns normalized forward-slash relative path, or null if unsafe/empty.
 */
export function sanitizeZipPath(rawPath) {
  if (typeof rawPath !== 'string') return null;
  if (rawPath.includes('\0')) return null;
  const slashNorm = rawPath.replace(/\\/g, '/');
  if (/^[a-zA-Z]:/.test(slashNorm)) return null;
  const parts = slashNorm.split('/');
  const safe = [];
  for (const seg of parts) {
    if (!seg || seg === '.') continue;
    if (seg === '..') return null;
    safe.push(seg);
  }
  if (safe.length === 0) return null;
  return safe.join('/');
}

function decodeZipFilename(bytes, utf8Flag, extraBytes = null) {
  if (utf8Flag) {
    return new TextDecoder('utf-8', { fatal: false }).decode(bytes);
  }
  // Check Info-ZIP Unicode Path Extra Field (0x7075) when UTF-8 bit is clear
  if (extraBytes && extraBytes.byteLength >= 9) {
    const dv = new DataView(extraBytes.buffer, extraBytes.byteOffset, extraBytes.byteLength);
    let pos = 0;
    while (pos + 4 <= extraBytes.byteLength) {
      const headerId = dv.getUint16(pos, true);
      const dataSize = dv.getUint16(pos + 2, true);
      pos += 4;
      if (headerId === 0x7075 && dataSize >= 5 && pos + dataSize <= extraBytes.byteLength) {
        const version = extraBytes[pos];
        const expectedCrc = dv.getUint32(pos + 1, true);
        if (version === 1 && crc32(bytes) === expectedCrc) {
          const nameSlice = extraBytes.subarray(pos + 5, pos + dataSize);
          return new TextDecoder('utf-8', { fatal: false }).decode(nameSlice);
        }
      }
      pos += dataSize;
    }
  }
  return decodeIniBytes(bytes, { legacyFile: true });
}

function wrapSource(input) {
  if (input && typeof input.slice === 'function' && typeof input.size === 'number') {
    return {
      size: input.size,
      async readRange(start, end) {
        const clampedStart = Math.max(0, start);
        const clampedEnd = Math.min(input.size, end);
        if (clampedEnd <= clampedStart) return new Uint8Array(0);
        const buf = await input.slice(clampedStart, clampedEnd).arrayBuffer();
        return new Uint8Array(buf);
      },
      streamRange(start, end) {
        const clampedStart = Math.max(0, start);
        const clampedEnd = Math.min(input.size, end);
        let pos = clampedStart;
        return new ReadableStream({
          async pull(controller) {
            if (pos >= clampedEnd) {
              controller.close();
              return;
            }
            const next = Math.min(pos + STREAM_CHUNK_SIZE, clampedEnd);
            try {
              const buf = await input.slice(pos, next).arrayBuffer();
              pos = next;
              controller.enqueue(new Uint8Array(buf));
            } catch (err) {
              controller.error(err);
            }
          },
        });
      },
    };
  }

  const u8 =
    input instanceof Uint8Array
      ? input
      : input instanceof ArrayBuffer
        ? new Uint8Array(input)
        : ArrayBuffer.isView(input)
          ? new Uint8Array(input.buffer, input.byteOffset, input.byteLength)
          : null;
  if (!u8) {
    throw new TypeError('openZip expects a Blob, File, Uint8Array, or ArrayBuffer');
  }
  return {
    size: u8.byteLength,
    async readRange(start, end) {
      const s = Math.max(0, start);
      const e = Math.min(u8.byteLength, end);
      return e <= s ? new Uint8Array(0) : u8.subarray(s, e);
    },
    streamRange(start, end) {
      const s = Math.max(0, start);
      const e = Math.min(u8.byteLength, end);
      let pos = s;
      return new ReadableStream({
        pull(controller) {
          if (pos >= e) {
            controller.close();
            return;
          }
          const next = Math.min(pos + STREAM_CHUNK_SIZE, e);
          controller.enqueue(u8.subarray(pos, next));
          pos = next;
        },
      });
    },
  };
}

function readUint64LE(dv, offset) {
  const lo = dv.getUint32(offset, true);
  const hi = dv.getUint32(offset + 4, true);
  return hi * 4294967296 + lo;
}

/**
 * Open a ZIP archive without decompressing its contents.
 * Returns { entries, totalUncompressedBytes }.
 * Each entry exposes: { path, rawName, method, compressedSize, size, crc32, readBytes(maxBytes?), openStream(), extract() }.
 */
export async function openZip(blobOrBytes, { strictPaths = false } = {}) {
  const source = wrapSource(blobOrBytes);
  if (source.size < 22) {
    throw new Error('Invalid ZIP archive: file too small');
  }

  const tailSize = Math.min(source.size, 65536 + 22 + 20);
  const tailOffset = source.size - tailSize;
  const tail = await source.readRange(tailOffset, source.size);
  const tailView = new DataView(tail.buffer, tail.byteOffset, tail.byteLength);

  // Scan backward for End-of-Central-Directory signature
  let eocdPos = -1;
  for (let i = tail.byteLength - 22; i >= 0; i--) {
    if (tailView.getUint32(i, true) === SIG_EOCD) {
      const commentLen = tailView.getUint16(i + 20, true);
      if (i + 22 + commentLen === tail.byteLength) {
        eocdPos = i;
        break;
      }
    }
  }
  if (eocdPos < 0) {
    throw new Error('Invalid ZIP archive: End-of-Central-Directory not found');
  }

  let entryCount = tailView.getUint16(eocdPos + 10, true);
  let cdSize = tailView.getUint32(eocdPos + 12, true);
  let cdOffset = tailView.getUint32(eocdPos + 16, true);

  // Check for ZIP64 EOCD Locator immediately before EOCD
  if (
    (entryCount === 0xffff || cdSize === 0xffffffff || cdOffset === 0xffffffff) &&
    eocdPos >= 20 &&
    tailView.getUint32(eocdPos - 20, true) === SIG_ZIP64_LOCATOR
  ) {
    const zip64EocdOffset = readUint64LE(tailView, eocdPos - 12);
    const z64 = await source.readRange(zip64EocdOffset, zip64EocdOffset + 56);
    if (z64.byteLength >= 56) {
      const z64View = new DataView(z64.buffer, z64.byteOffset, z64.byteLength);
      if (z64View.getUint32(0, true) === SIG_ZIP64_EOCD) {
        entryCount = readUint64LE(z64View, 32);
        cdSize = readUint64LE(z64View, 40);
        cdOffset = readUint64LE(z64View, 48);
      }
    }
  }

  if (entryCount === 0xffff || cdSize === 0xffffffff || cdOffset === 0xffffffff) {
    throw new Error('Invalid ZIP archive: unresolved ZIP64 Central Directory sentinel');
  }
  if (cdOffset + cdSize > source.size) {
    throw new Error('Invalid ZIP archive: Central Directory out of bounds');
  }

  const cdBytes = await source.readRange(cdOffset, cdOffset + cdSize);
  const cdView = new DataView(cdBytes.buffer, cdBytes.byteOffset, cdBytes.byteLength);

  const entries = [];
  let totalUncompressedBytes = 0;
  let ptr = 0;

  for (let i = 0; i < entryCount; i++) {
    if (ptr + 46 > cdBytes.byteLength) throw new Error('Truncated ZIP Central Directory');
    if (cdView.getUint32(ptr, true) !== SIG_CDH) {
      throw new Error(`Invalid ZIP Central Directory header at offset ${ptr}`);
    }
    const flags = cdView.getUint16(ptr + 8, true);
    const method = cdView.getUint16(ptr + 10, true);
    const entryCrc = cdView.getUint32(ptr + 16, true);
    let compSize = cdView.getUint32(ptr + 20, true);
    let uncompSize = cdView.getUint32(ptr + 24, true);
    const nameLen = cdView.getUint16(ptr + 28, true);
    const extraLen = cdView.getUint16(ptr + 30, true);
    const commentLen = cdView.getUint16(ptr + 32, true);
    const externalAttr = cdView.getUint32(ptr + 38, true);
    let localHeaderOffset = cdView.getUint32(ptr + 42, true);

    const nameStart = ptr + 46;
    const extraStart = nameStart + nameLen;
    const nextPtr = extraStart + extraLen + commentLen;
    if (nextPtr > cdBytes.byteLength) {
      throw new Error('Truncated ZIP Central Directory entry');
    }

    // Parse ZIP64 Extra Field (header ID 0x0001) if any 32-bit field is sentinel
    if (compSize === 0xffffffff || uncompSize === 0xffffffff || localHeaderOffset === 0xffffffff) {
      let ex = extraStart;
      const exEnd = extraStart + extraLen;
      while (ex + 4 <= exEnd) {
        const headerId = cdView.getUint16(ex, true);
        const dataSize = cdView.getUint16(ex + 2, true);
        ex += 4;
        if (headerId === 0x0001 && ex + dataSize <= exEnd) {
          let p = ex;
          if (uncompSize === 0xffffffff && p + 8 <= ex + dataSize) {
            uncompSize = readUint64LE(cdView, p);
            p += 8;
          }
          if (compSize === 0xffffffff && p + 8 <= ex + dataSize) {
            compSize = readUint64LE(cdView, p);
            p += 8;
          }
          if (localHeaderOffset === 0xffffffff && p + 8 <= ex + dataSize) {
            localHeaderOffset = readUint64LE(cdView, p);
          }
          break;
        }
        ex += dataSize;
      }
    }

    const rawNameBytes = cdBytes.subarray(nameStart, nameStart + nameLen);
    const extraBytes = extraLen > 0 ? cdBytes.subarray(extraStart, extraStart + extraLen) : null;
    const rawName = decodeZipFilename(rawNameBytes, (flags & 0x0800) !== 0, extraBytes);
    const isDir = rawName.endsWith('/') || rawName.endsWith('\\') || ((externalAttr & 0x10) !== 0 && uncompSize === 0);

    ptr = nextPtr;

    if (isDir) continue;
    if ((flags & 0x0001) !== 0) {
      const err = new Error(`Encrypted ZIP entry is not supported: ${rawName}`);
      err.code = 'ZIP_ENCRYPTED';
      err.entryName = rawName;
      throw err;
    }
    const safePath = sanitizeZipPath(rawName);
    if (!safePath && strictPaths) throw new Error('Invalid ZIP entry path');
    if (!safePath) continue; // Guard against Zip Slip

    totalUncompressedBytes += uncompSize;
    entries.push(
      createZipEntry(source, {
        path: safePath,
        rawName,
        flags,
        method,
        crc32: entryCrc,
        compressedSize: compSize,
        size: uncompSize,
        localHeaderOffset,
      }),
    );
  }

  return { entries, totalUncompressedBytes };
}

function createZipEntry(source, meta) {
  let cachedDataOffset = null;

  async function resolveDataOffset() {
    if (cachedDataOffset !== null) return cachedDataOffset;
    const lfh = await source.readRange(meta.localHeaderOffset, meta.localHeaderOffset + 30);
    if (lfh.byteLength < 30) {
      throw new Error(`Truncated Local File Header for ${meta.path}`);
    }
    const dv = new DataView(lfh.buffer, lfh.byteOffset, lfh.byteLength);
    if (dv.getUint32(0, true) !== SIG_LFH) {
      throw new Error(`Invalid Local File Header signature for ${meta.path}`);
    }
    const lfhFlags = dv.getUint16(6, true);
    if ((lfhFlags & 0x0001) !== 0) {
      const err = new Error(`Encrypted ZIP entry is not supported: ${meta.path}`);
      err.code = 'ZIP_ENCRYPTED';
      err.entryName = meta.path;
      throw err;
    }
    const lfhNameLen = dv.getUint16(26, true);
    const lfhExtraLen = dv.getUint16(28, true);
    cachedDataOffset = meta.localHeaderOffset + 30 + lfhNameLen + lfhExtraLen;
    return cachedDataOffset;
  }

  async function openStream() {
    const dataOffset = await resolveDataOffset();
    const rawStream = source.streamRange(dataOffset, dataOffset + meta.compressedSize);
    if (meta.method === 0) {
      return rawStream;
    }
    if (meta.method === 8) {
      if (typeof DecompressionStream === 'undefined') {
        throw new Error('DecompressionStream is not supported in this browser');
      }
      return rawStream.pipeThrough(new DecompressionStream('deflate-raw'));
    }
    throw new Error(`Unsupported ZIP compression method ${meta.method} for ${meta.path}`);
  }

  async function readBytes(maxBytes = undefined, full = false) {
    const limit = typeof maxBytes === 'number' && maxBytes >= 0 ? Math.min(maxBytes, meta.size) : meta.size;
    if (!full && limit === 0) return new Uint8Array(0);
    const dataOffset = await resolveDataOffset();

    if (meta.method === 0) {
      return source.readRange(dataOffset, dataOffset + limit);
    }

    const stream = await openStream();
    const reader = stream.getReader();
    const chunks = [];
    let collected = 0;
    let finished = false;
    try {
      while (full || collected < limit) {
        const { value, done } = await reader.read();
        if (done) {
          finished = true;
          break;
        }
        if (!value || value.byteLength === 0) continue;
        const needed = limit - collected;
        if (value.byteLength > needed) {
          if (full) throw new Error(`ZIP size mismatch for ${meta.path}`);
          chunks.push(value.subarray(0, needed));
          collected += needed;
          break;
        }
        chunks.push(value);
        collected += value.byteLength;
      }
    } finally {
      if (!finished) {
        await reader.cancel().catch(() => {});
      }
      reader.releaseLock();
    }

    const out = new Uint8Array(collected);
    let offset = 0;
    for (const chunk of chunks) {
      out.set(chunk, offset);
      offset += chunk.byteLength;
    }
    return out;
  }

  return {
    path: meta.path,
    rawName: meta.rawName,
    method: meta.method,
    compressedSize: meta.compressedSize,
    size: meta.size,
    crc32: meta.crc32,
    localHeaderOffset: meta.localHeaderOffset,
    openStream,
    readBytes,
    async extract() {
      if (meta.method === 0 && meta.compressedSize !== meta.size) {
        throw new Error(`ZIP size mismatch for ${meta.path}`);
      }
      const bytes = await readBytes(undefined, true);
      if (bytes.byteLength !== meta.size || crc32(bytes) !== meta.crc32) {
        throw new Error(`ZIP size or CRC32 mismatch for ${meta.path}`);
      }
      return bytes;
    },
  };
}

function toDosDateTime(inputDate) {
  const d = inputDate instanceof Date ? inputDate : new Date(inputDate || Date.now());
  const year = Math.max(1980, Math.min(2107, d.getFullYear()));
  const dosTime =
    ((d.getHours() & 0x1f) << 11) |
    ((d.getMinutes() & 0x3f) << 5) |
    ((d.getSeconds() >> 1) & 0x1f);
  const dosDate =
    (((year - 1980) & 0x7f) << 9) |
    (((d.getMonth() + 1) & 0x0f) << 5) |
    (d.getDate() & 0x1f);
  return { dosTime, dosDate };
}

/**
 * Pure-JS Stored (method 0) ZIP Writer with UTF-8 flag (bit 11) and CRC-32.
 * entries: Array<{ name: string, data: Uint8Array | ArrayBuffer | string, mtime?: Date | number }>
 * Returns Uint8Array.
 */
export function createZip(entries) {
  const encoder = new TextEncoder();
  const prepared = [];
  let localTotalSize = 0;
  let cdTotalSize = 0;

  for (const item of entries || []) {
    const safeName = sanitizeZipPath(item.name);
    if (!safeName) continue;
    const nameBytes = encoder.encode(safeName);
    let dataBytes;
    if (item.data instanceof Uint8Array) {
      dataBytes = item.data;
    } else if (item.data instanceof ArrayBuffer) {
      dataBytes = new Uint8Array(item.data);
    } else if (ArrayBuffer.isView(item.data)) {
      dataBytes = new Uint8Array(item.data.buffer, item.data.byteOffset, item.data.byteLength);
    } else if (typeof item.data === 'string') {
      dataBytes = encoder.encode(item.data);
    } else {
      dataBytes = new Uint8Array(0);
    }

    const { dosTime, dosDate } = toDosDateTime(item.mtime);
    const entryCrc = crc32(dataBytes);
    const localHeaderOffset = localTotalSize;
    localTotalSize += 30 + nameBytes.byteLength + dataBytes.byteLength;
    cdTotalSize += 46 + nameBytes.byteLength;

    prepared.push({
      nameBytes,
      dataBytes,
      dosTime,
      dosDate,
      crc: entryCrc,
      localHeaderOffset,
    });
  }

  const totalSize = localTotalSize + cdTotalSize + 22;
  const out = new Uint8Array(totalSize);
  const view = new DataView(out.buffer);

  // Write Local File Headers + Stored Payloads
  let offset = 0;
  for (const p of prepared) {
    view.setUint32(offset, SIG_LFH, true);
    view.setUint16(offset + 4, 20, true); // version needed (2.0)
    view.setUint16(offset + 6, 0x0800, true); // UTF-8 filename flag
    view.setUint16(offset + 8, 0, true); // method 0 (Store)
    view.setUint16(offset + 10, p.dosTime, true);
    view.setUint16(offset + 12, p.dosDate, true);
    view.setUint32(offset + 14, p.crc, true);
    view.setUint32(offset + 18, p.dataBytes.byteLength, true);
    view.setUint32(offset + 22, p.dataBytes.byteLength, true);
    view.setUint16(offset + 26, p.nameBytes.byteLength, true);
    view.setUint16(offset + 28, 0, true); // extra length
    offset += 30;

    out.set(p.nameBytes, offset);
    offset += p.nameBytes.byteLength;

    out.set(p.dataBytes, offset);
    offset += p.dataBytes.byteLength;
  }

  // Write Central Directory Headers
  const cdOffset = offset;
  for (const p of prepared) {
    view.setUint32(offset, SIG_CDH, true);
    view.setUint16(offset + 4, 20, true); // version made by
    view.setUint16(offset + 6, 20, true); // version needed
    view.setUint16(offset + 8, 0x0800, true); // UTF-8 flag
    view.setUint16(offset + 10, 0, true); // method 0 (Store)
    view.setUint16(offset + 12, p.dosTime, true);
    view.setUint16(offset + 14, p.dosDate, true);
    view.setUint32(offset + 16, p.crc, true);
    view.setUint32(offset + 20, p.dataBytes.byteLength, true);
    view.setUint32(offset + 24, p.dataBytes.byteLength, true);
    view.setUint16(offset + 28, p.nameBytes.byteLength, true);
    view.setUint16(offset + 30, 0, true); // extra length
    view.setUint16(offset + 32, 0, true); // comment length
    view.setUint16(offset + 34, 0, true); // disk number start
    view.setUint16(offset + 36, 0, true); // internal attrs
    view.setUint32(offset + 38, 0, true); // external attrs
    view.setUint32(offset + 42, p.localHeaderOffset, true);
    offset += 46;

    out.set(p.nameBytes, offset);
    offset += p.nameBytes.byteLength;
  }

  // Write End-of-Central-Directory Record
  view.setUint32(offset, SIG_EOCD, true);
  view.setUint16(offset + 4, 0, true); // disk number
  view.setUint16(offset + 6, 0, true); // disk with CD
  view.setUint16(offset + 8, prepared.length, true);
  view.setUint16(offset + 10, prepared.length, true);
  view.setUint32(offset + 12, cdTotalSize, true);
  view.setUint32(offset + 16, cdOffset, true);
  view.setUint16(offset + 20, 0, true); // comment length

  return out;
}

export function createZipBlob(entries) {
  return new Blob([createZip(entries)], { type: 'application/zip' });
}
