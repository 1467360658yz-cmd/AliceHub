import assert from 'node:assert/strict';
import { test } from 'node:test';
import {
  computeFontContentHash,
  DEFAULT_HUD_MENU_ORDER,
  getFontAdjustmentForGame,
  getModifierSpec,
  loadHudMenuOrder,
  saveFontAdjustmentForGame,
  saveHudMenuOrder,
  SYS35_MODIFIER_SPECS,
  SYS3_FULL_CATALOG,
  SYS4_FULL_CATALOG,
} from '../js/modifiers.js';
import { isDiscImageName, openDiscImage } from '../js/disc_image.js';
import {
  createAiTranslator,
  loadAiSettings,
  resolveCompletionsEndpoint,
  saveAiSettings,
  stripThinkTags,
} from '../js/ai_translate.js';
import {
  parsePropfindXml,
  syncSaveFilesWithWebDav,
  testWebDavConnection,
} from '../js/webdav.js';
import {
  addVpadControl,
  computeStickAxes,
  loadVpadLayout,
  removeVpadControl,
  saveVpadLayout,
  updateVpadControl,
  VPAD_PRESET_CONTROLS,
} from '../js/touch.js';
import { buildInitialEnv } from '../js/runtime.js';

function createMemoryStorage() {
  const map = new Map();
  return {
    getItem: (k) => (map.has(k) ? map.get(k) : null),
    setItem: (k, v) => { map.set(k, String(v)); },
    removeItem: (k) => { map.delete(k); },
  };
}

function buildSyntheticIso({ sectorSize = 2048, dataOffset = 0, fileName = 'TEST.AIN', fileBytes = new Uint8Array([1, 2, 3, 4]) } = {}) {
  const totalSectors = 22;
  const img = new Uint8Array(totalSectors * sectorSize);
  const putSector = (lba, data) => {
    img.set(data, lba * sectorSize + dataOffset);
  };

  // PVD at LBA 16
  const pvd = new Uint8Array(2048);
  pvd[0] = 1; // Primary Volume Descriptor
  pvd.set([0x43, 0x44, 0x30, 0x30, 0x31], 1); // CD001
  pvd[6] = 1;
  // Root directory record at offset 156: length 34, LBA=18, size=2048, flags=0x02
  pvd[156] = 34;
  pvd[156 + 2] = 18;
  pvd[156 + 10] = 0;
  pvd[156 + 11] = 8; // 2048 LE
  pvd[156 + 25] = 0x02;
  pvd[156 + 32] = 1;
  pvd[156 + 33] = 0x00;
  putSector(16, pvd);

  // Terminator at LBA 17
  const term = new Uint8Array(2048);
  term[0] = 255;
  term.set([0x43, 0x44, 0x30, 0x30, 0x31], 1);
  putSector(17, term);

  // Root directory at LBA 18 containing fileName at LBA 19
  const dir = new Uint8Array(2048);
  const nameBytes = new TextEncoder().encode(`${fileName};1`);
  const recLen = 33 + nameBytes.length + ((33 + nameBytes.length) % 2);
  dir[0] = recLen;
  dir[2] = 19; // extent LBA
  dir[10] = fileBytes.length & 0xff;
  dir[11] = (fileBytes.length >> 8) & 0xff;
  dir[25] = 0x00; // regular file
  dir[32] = nameBytes.length;
  dir.set(nameBytes, 33);
  putSector(18, dir);

  // File data at LBA 19
  const fileSec = new Uint8Array(2048);
  fileSec.set(fileBytes, 0);
  putSector(19, fileSec);

  return img;
}

test('58-game modifier catalog covers all 41 System 4, 14 System 3.5, and 3 System 3 games', () => {
  const s35Ids = Object.keys(SYS35_MODIFIER_SPECS);
  const s3Ids = Object.keys(SYS3_FULL_CATALOG);
  const s4Unique = new Set(Object.keys(SYS4_FULL_CATALOG).map((k) => (k === 'escalayerreboot' ? 'escalayer_reboot' : k)));
  assert.equal(s35Ids.length, 14);
  assert.equal(s3Ids.length, 3);
  assert.equal(s4Unique.size, 41);
  assert.equal(s4Unique.size + s35Ids.length + s3Ids.length, 58);

  const r10 = getModifierSpec('xsystem4', 'rance10');
  assert.equal(r10.cheatCodes, true);
  assert.ok(r10.locks.length >= 12);

  const r02 = getModifierSpec('xsystem4', 'rance02');
  assert.equal(r02.encounterControl, true);

  const sr = getModifierSpec('xsystem4', 'sengokurance');
  assert.ok(sr.charGroups.some((g) => g.editKey === 'srCharEdit' && g.indexKey === 'charIdx'));

  const dd = getModifierSpec('xsystem4', 'dohnadohna');
  const ddPlayers = dd.charGroups.find((g) => g.editKey === 'ddPlayerEdit' && g.indexKey === 'target');
  const ddWorkers = dd.charGroups.find((g) => g.editKey === 'ddWorkerEdit' && g.indexKey === 'index');
  assert.ok(ddPlayers);
  assert.ok(ddWorkers);
  assert.ok(ddPlayers.fields.some((f) => f.key === 'level'));
  assert.ok(ddPlayers.fields.some((f) => f.key === 'alterPow'));
  assert.ok(!ddPlayers.fields.some((f) => f.key === 'lv' || f.key === 'atk' || f.key === 'def'));
  assert.ok(ddWorkers.fields.some((f) => f.key === 'technic' && ddWorkers.scopeKey === 'scope'));
  assert.ok(ddWorkers.fields.some((f) => f.key === 'pill'));

  const s35Esc = getModifierSpec('xsystem35', 'escalayer');
  assert.ok(s35Esc && s35Esc.locksLocalized.length === 4);

  const s35Dai = getModifierSpec('xsystem35', 'daiakuji');
  assert.ok(s35Dai && s35Dai.actions.length >= 5);
});

test('disc_image extracts both 2048-byte ISO and 2352-byte MODE1 raw MDF images', async () => {
  assert.equal(isDiscImageName('Rance5D.iso'), true);
  assert.equal(isDiscImageName('Tsumamigui.MDF'), true);
  assert.equal(isDiscImageName('game.zip'), false);

  const payload = new TextEncoder().encode('ALICESOFT_DISC_DATA');
  const iso2048 = buildSyntheticIso({ sectorSize: 2048, dataOffset: 0, fileName: 'SYSTEM40.INI', fileBytes: payload });
  const parsedIso = await openDiscImage(iso2048);
  assert.equal(parsedIso.layout.sectorSize, 2048);
  assert.equal(parsedIso.entries.length, 1);
  assert.equal(parsedIso.entries[0].path, 'SYSTEM40.INI');
  assert.deepEqual(await parsedIso.entries[0].extract(), payload);

  const mdf2352 = buildSyntheticIso({ sectorSize: 2352, dataOffset: 16, fileName: 'SA.ALD', fileBytes: payload });
  const parsedMdf = await openDiscImage(mdf2352);
  assert.equal(parsedMdf.layout.sectorSize, 2352);
  assert.equal(parsedMdf.layout.dataOffset, 16);
  assert.equal(parsedMdf.entries[0].path, 'SA.ALD');
  assert.deepEqual(await parsedMdf.entries[0].extract(), payload);
});

test('per-font 4-item adjustment, HUD order, and buildInitialEnv work cleanly', () => {
  const store = createMemoryStorage();
  const h1 = computeFontContentHash(new Uint8Array([1, 2, 3, 4]));
  const h2 = computeFontContentHash(new Uint8Array([1, 2, 3, 5]));
  assert.notEqual(h1, h2);
  assert.equal(computeFontContentHash(null), 'default');

  saveFontAdjustmentForGame('rance10', h1, { fontPct: 120, letterSpacingPct: 95, lineSpacingPct: 115, overflowGuard: false }, store);
  assert.deepEqual(getFontAdjustmentForGame('rance10', h1, store), {
    fontPct: 120,
    letterSpacingPct: 95,
    lineSpacingPct: 115,
    overflowGuard: false,
  });
  assert.deepEqual(getFontAdjustmentForGame('rance10', h2, store), {
    fontPct: 100,
    letterSpacingPct: 100,
    lineSpacingPct: 100,
    overflowGuard: true,
  });

  const env4 = buildInitialEnv('xsystem4', {
    initialFontAdj: { fontPct: 120, letterSpacingPct: 95, lineSpacingPct: 115, overflowGuard: false },
  });
  assert.equal(env4.XSYS4_FONT_SCALE, '120');
  assert.equal(env4.XSYS4_LETTER_SPACING, '95');
  assert.equal(env4.XSYS4_LINE_SPACING, '115');
  assert.equal(env4.XSYS4_OVERFLOW_GUARD, '0');

  const env35 = buildInitialEnv('xsystem35', {
    initialFontAdj: { fontPct: 110, letterSpacingPct: 90, lineSpacingPct: 125, overflowGuard: false },
  });
  assert.equal(env35.XSYS35_FONT_SCALE, '110');
  assert.equal(env35.XSYS35_LETTER_SPACING, '90');
  assert.equal(env35.XSYS35_LINE_SPACING, '125');
  assert.equal(env35.XSYS35_OVERFLOW_GUARD, '0');

  const customOrder = ['mixer', 'quicksave', 'restart'];
  const savedOrder = saveHudMenuOrder(customOrder, store);
  assert.equal(savedOrder[0], 'mixer');
  assert.equal(savedOrder.length, DEFAULT_HUD_MENU_ORDER.length);
  assert.deepEqual(loadHudMenuOrder(store), savedOrder);
});

test('AI translation resolves provider endpoints, strips think tags, caches, and translates', async () => {
  const store = createMemoryStorage();
  saveAiSettings({ enabled: true, preset: 'claude', apiUrl: 'https://api.anthropic.com', model: 'claude-3-5-haiku-latest' }, store);
  assert.equal(loadAiSettings(store).preset, 'claude');

  assert.equal(resolveCompletionsEndpoint('https://api.deepseek.com/v1', 'deepseek').url, 'https://api.deepseek.com/v1/chat/completions');
  assert.equal(resolveCompletionsEndpoint('https://api.anthropic.com', 'claude').protocol, 'anthropic');
  assert.equal(stripThinkTags('<think>internal</think>你好世界'), '你好世界');

  let calls = 0;
  const translator = createAiTranslator({
    fetchFn: async () => {
      calls += 1;
      return {
        ok: true,
        status: 200,
        json: async () => ({ choices: [{ message: { content: '<think>ok</think>早上好。' } }] }),
      };
    },
  });
  const first = await translator.translate('おはようございます。', { apiUrl: 'https://api.deepseek.com/v1', model: 'deepseek-chat' });
  const second = await translator.translate('おはようございます。', { apiUrl: 'https://api.deepseek.com/v1', model: 'deepseek-chat' });
  assert.equal(first, '早上好。');
  assert.equal(second, '早上好。');
  assert.equal(calls, 1);
});

test('WebDAV client parses PROPFIND XML and performs bidirectional save sync', async () => {
  const xml = `<?xml version="1.0" encoding="utf-8"?>
  <d:multistatus xmlns:d="DAV:">
    <d:response>
      <d:href>/dav/AliceHub/Saves/rance10/</d:href>
      <d:propstat><d:prop><d:resourcetype><d:collection/></d:resourcetype></d:prop></d:propstat>
    </d:response>
    <d:response>
      <d:href>/dav/AliceHub/Saves/rance10/remote.asd</d:href>
      <d:propstat><d:prop><d:getcontentlength>4</d:getcontentlength><d:getlastmodified>Tue, 20 Oct 2026 10:00:00 GMT</d:getlastmodified></d:prop></d:propstat>
    </d:response>
  </d:multistatus>`;
  const parsed = parsePropfindXml(xml, '/dav/AliceHub/Saves/rance10');
  assert.equal(parsed.length, 1);
  assert.equal(parsed[0].relativePath, 'remote.asd');
  assert.equal(parsed[0].contentLength, 4);

  const uploaded = [];
  const downloaded = [];
  const mockFetch = async (url, init) => {
    const m = init?.method || 'GET';
    if (m === 'MKCOL') return { ok: true, status: 201 };
    if (m === 'PROPFIND') return { ok: true, status: 207, text: async () => xml };
    if (m === 'PUT') {
      uploaded.push(url);
      return { ok: true, status: 201 };
    }
    if (m === 'GET') {
      return { ok: true, status: 200, arrayBuffer: async () => new Uint8Array([9, 8, 7, 6]).buffer };
    }
    return { ok: false, status: 405 };
  };

  const conn = await testWebDavConnection({ url: 'https://dav.example.com/dav', remotePath: '/AliceHub/Saves' }, { fetchFn: mockFetch });
  assert.equal(conn.ok, true);

  const summary = await syncSaveFilesWithWebDav({
    settings: { url: 'https://dav.example.com/dav', remotePath: '/AliceHub/Saves' },
    gameName: 'rance10',
    localFiles: [{ relPath: 'local.asd', bytes: new Uint8Array([1, 2, 3]), timestampMs: Date.now() }],
    onWriteLocal: async (rel, bytes) => downloaded.push({ rel, len: bytes.byteLength }),
    fetchFn: mockFetch,
  });
  assert.equal(summary.pushed, 1);
  assert.equal(summary.pulled, 1);
  assert.equal(uploaded.length, 1);
  assert.equal(downloaded[0].rel, 'remote.asd');
});

test('Free Virtual Gamepad Layout Editor persists per-game controls and computes analog stick axes', () => {
  const store = createMemoryStorage();
  let layout = loadVpadLayout('rance10', store);
  const stickPreset = VPAD_PRESET_CONTROLS.find((c) => c.id === 'lstick');
  layout = addVpadControl(layout, stickPreset);
  assert.ok(layout.controls.some((c) => c.id === 'lstick'));
  layout = updateVpadControl(layout, 'lstick', { x: 0.25, y: 0.55 });
  saveVpadLayout('rance10', layout, store);
  const reloaded = loadVpadLayout('rance10', store);
  const stick = reloaded.controls.find((c) => c.id === 'lstick');
  assert.equal(stick.x, 0.25);
  assert.equal(stick.y, 0.55);
  const afterRemove = removeVpadControl(reloaded, 'lstick');
  assert.equal(afterRemove.controls.some((c) => c.id === 'lstick'), false);

  const dead = computeStickAxes(2, 2, 50, 0.22);
  assert.equal(dead.x, 0);
  assert.equal(dead.up, false);
  const upRight = computeStickAxes(40, -40, 50, 0.22);
  assert.equal(upRight.up, true);
  assert.equal(upRight.right, true);
  assert.ok(upRight.x > 0 && upRight.y < 0);
});
