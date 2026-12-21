import { describe, it } from 'node:test';
import assert from 'node:assert/strict';
import zlib from 'node:zlib';

import { crc32, createZip, openZip, sanitizeZipPath } from '../js/zip.js';

/**
 * Helper to construct a custom raw ZIP (supports Deflate method 8, raw non-UTF-8 filenames, and unsafe paths for testing).
 */
function buildRawZip(items) {
  const localParts = [];
  const cdParts = [];
  let offset = 0;

  for (const item of items) {
    const nameBytes = item.rawNameBytes instanceof Uint8Array
      ? item.rawNameBytes
      : new TextEncoder().encode(item.name);
    const rawData = item.data instanceof Uint8Array ? item.data : new TextEncoder().encode(item.data);
    const method = item.method ?? 0;
    const flags = item.utf8 === false ? 0 : 0x0800;
    const compData = method === 8 ? new Uint8Array(zlib.deflateRawSync(rawData)) : rawData;
    const c = crc32(rawData);

    const lfh = new Uint8Array(30 + nameBytes.length + compData.length);
    const lv = new DataView(lfh.buffer);
    lv.setUint32(0, 0x04034b50, true);
    lv.setUint16(4, 20, true);
    lv.setUint16(6, flags, true);
    lv.setUint16(8, method, true);
    lv.setUint32(14, c, true);
    lv.setUint32(18, compData.length, true);
    lv.setUint32(22, rawData.length, true);
    lv.setUint16(26, nameBytes.length, true);
    lfh.set(nameBytes, 30);
    lfh.set(compData, 30 + nameBytes.length);
    localParts.push(lfh);

    const cdh = new Uint8Array(46 + nameBytes.length);
    const cv = new DataView(cdh.buffer);
    cv.setUint32(0, 0x02014b50, true);
    cv.setUint16(4, 20, true);
    cv.setUint16(6, 20, true);
    cv.setUint16(8, flags, true);
    cv.setUint16(10, method, true);
    cv.setUint32(16, c, true);
    cv.setUint32(20, compData.length, true);
    cv.setUint32(24, rawData.length, true);
    cv.setUint16(28, nameBytes.length, true);
    cv.setUint32(42, offset, true);
    cdh.set(nameBytes, 46);
    cdParts.push(cdh);

    offset += lfh.length;
  }

  const cdSize = cdParts.reduce((s, p) => s + p.length, 0);
  const eocd = new Uint8Array(22);
  const ev = new DataView(eocd.buffer);
  ev.setUint32(0, 0x06054b50, true);
  ev.setUint16(8, items.length, true);
  ev.setUint16(10, items.length, true);
  ev.setUint32(12, cdSize, true);
  ev.setUint32(16, offset, true);

  const total = offset + cdSize + 22;
  const out = new Uint8Array(total);
  let pos = 0;
  for (const p of [...localParts, ...cdParts, eocd]) {
    out.set(p, pos);
    pos += p.length;
  }
  return out;
}

describe('zip.js — sanitizeZipPath & CRC-32', () => {
  it('computes IEEE 802.3 CRC-32 accurately', () => {
    assert.equal(crc32(new TextEncoder().encode('123456789')), 0xcbf43926);
    assert.equal(crc32(new Uint8Array(0)), 0x00000000);
  });

  it('blocks Zip Slip traversal, drive letters, and NUL bytes', () => {
    assert.equal(sanitizeZipPath('../etc/passwd'), null);
    assert.equal(sanitizeZipPath('foo/../../bar.txt'), null);
    assert.equal(sanitizeZipPath('C:\\Windows\\system.ini'), null);
    assert.equal(sanitizeZipPath('good/sub/file.asd'), 'good/sub/file.asd');
    assert.equal(sanitizeZipPath('/leading/slash.txt'), 'leading/slash.txt');
    assert.equal(sanitizeZipPath('bad\0name.txt'), null);
  });
});

describe('zip.js — Stored ZIP writer & streaming reader round-trip', () => {
  it('round-trips UTF-8 CJK filenames, binary payloads, and empty files', async () => {
    const payload = new Uint8Array(4096);
    for (let i = 0; i < payload.length; i++) payload[i] = (i * 31) & 0xff;

    const zipBytes = createZip([
      { name: 'Rance10/AliceStart.ini', data: 'GameName = "兰斯10"\n' },
      { name: 'Rance10/存档/Save001.asd', data: payload },
      { name: 'Rance10/empty.dat', data: new Uint8Array(0) },
      { name: '../escaped.txt', data: 'must not be written' },
    ]);

    const parsed = await openZip(zipBytes);
    assert.equal(parsed.entries.length, 3);
    assert.deepEqual(
      parsed.entries.map((e) => e.path),
      ['Rance10/AliceStart.ini', 'Rance10/存档/Save001.asd', 'Rance10/empty.dat'],
    );

    const ini = new TextDecoder().decode(await parsed.entries[0].extract());
    assert.equal(ini, 'GameName = "兰斯10"\n');

    const save = await parsed.entries[1].extract();
    assert.deepEqual(save, payload);

    // Partial readBytes on Stored entry
    const head4 = await parsed.entries[1].readBytes(4);
    assert.deepEqual(head4, payload.subarray(0, 4));

    const empty = await parsed.entries[2].extract();
    assert.equal(empty.byteLength, 0);
  });

  it('validates full deflate length and CRC even when partial reads succeed', async () => {
    for (const [offset, value] of [[24, 2], [24, 9], [16, 0]]) {
      const zip = buildRawZip([{ name: 'slot.sav', data: 'save', method: 8 }]);
      const view = new DataView(zip.buffer);
      const central = view.getUint32(zip.length - 6, true);
      view.setUint32(central + offset, value, true);
      const entry = (await openZip(zip)).entries[0];
      assert.equal((await entry.readBytes(1)).length, 1);
      await assert.rejects(entry.extract(), /size|CRC32/);
    }
  });

  it('decompresses Deflate (method 8) entries via DecompressionStream and supports partial header reads', async () => {
    const bigText = 'AliceSoft System 4 Save Payload\n'.repeat(500);
    const bigBytes = new TextEncoder().encode(bigText);

    const rawZip = buildRawZip([
      { name: 'Game/AliceStart.ini', data: 'GameName = "Deflated"\n', method: 8 },
      { name: 'Game/BIG.DAT', data: bigBytes, method: 8 },
      { name: '../../evil.txt', data: 'evil', method: 8 },
    ]);

    const parsed = await openZip(rawZip);
    assert.equal(parsed.entries.length, 2);
    assert.equal(parsed.entries[0].method, 8);

    const iniBytes = await parsed.entries[0].extract();
    assert.equal(new TextDecoder().decode(iniBytes), 'GameName = "Deflated"\n');

    // Partial readBytes of only first 16 bytes from compressed entry
    const head16 = await parsed.entries[1].readBytes(16);
    assert.equal(head16.byteLength, 16);
    assert.equal(new TextDecoder().decode(head16), 'AliceSoft System');

    // Full streaming read via openStream()
    const stream = await parsed.entries[1].openStream();
    const reader = stream.getReader();
    const chunks = [];
    while (true) {
      const { value, done } = await reader.read();
      if (done) break;
      chunks.push(value);
    }
    const merged = new Uint8Array(chunks.reduce((s, c) => s + c.byteLength, 0));
    let off = 0;
    for (const c of chunks) {
      merged.set(c, off);
      off += c.byteLength;
    }
    assert.deepEqual(merged, bigBytes);
  });

  it('decodes legacy non-UTF-8 Shift-JIS ZIP entry filenames', async () => {
    // Shift-JIS "戦国ランス.ain"
    const sjisName = new Uint8Array([
      0x90, 0xed, 0x8d, 0x91, 0x83, 0x89, 0x83, 0x93, 0x83, 0x58,
      0x2e, 0x61, 0x69, 0x6e,
    ]);
    const rawZip = buildRawZip([
      { rawNameBytes: sjisName, data: 'AIN', method: 0, utf8: false },
    ]);

    const parsed = await openZip(rawZip);
    assert.equal(parsed.entries.length, 1);
    assert.equal(parsed.entries[0].path, '戦国ランス.ain');
  });

  it('rejects malformed non-ZIP input cleanly', async () => {
    await assert.rejects(() => openZip(new Uint8Array([1, 2, 3, 4])), /too small/i);
    await assert.rejects(() => openZip(new Uint8Array(64)), /End-of-Central-Directory/i);
  });
});
