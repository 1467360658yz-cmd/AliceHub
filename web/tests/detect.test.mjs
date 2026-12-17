import { describe, it } from 'node:test';
import assert from 'node:assert/strict';

import {
  ENGINES,
  decodeIniBytes,
  deriveSaveKey,
  detectGameFromFiles,
  fnv1a64Hex,
  isValidSystem3DiskHeader,
  parseIniText,
  shouldSkipEntry,
} from '../js/detect.js';
import { buildEngineArgs } from '../js/runtime.js';
import { parseSaveRecordPath } from '../js/storage.js';

const enc = new TextEncoder();

function makeFileEntry(path, content) {
  const bytes =
    content instanceof Uint8Array
      ? content
      : typeof content === 'string'
        ? enc.encode(content)
        : new Uint8Array([1, 2, 3, 4]);
  return {
    path,
    size: bytes.byteLength,
    readBytes: async (max) => bytes.subarray(0, max ?? bytes.byteLength),
  };
}

function makeValidSys3Disk(totalSize = 4096) {
  // link = 2, data = 4 -> (4 - 1) * 256 = 768 < 4096
  const buf = new Uint8Array(totalSize);
  buf[0] = 2;
  buf[1] = 0;
  buf[2] = 4;
  buf[3] = 0;
  return buf;
}

describe('detect.js — skip rules & binary headers', () => {
  it('skips dotfiles except .xsys35rc and .xsys4rc, plus utility files and dirs', () => {
    assert.equal(shouldSkipEntry('.DS_Store', false), true);
    assert.equal(shouldSkipEntry('.git', true), true);
    assert.equal(shouldSkipEntry('.xsys35rc', false), false);
    assert.equal(shouldSkipEntry('.xsys4rc', false), false);
    assert.equal(shouldSkipEntry('.xsys4rc', true), true);
    assert.equal(shouldSkipEntry('__MACOSX', true), true);
    assert.equal(shouldSkipEntry('SaveData', true), true);
    assert.equal(shouldSkipEntry('DirectX', true), true);
    assert.equal(shouldSkipEntry('OpenSaveFolder.exe', false), true);
    assert.equal(shouldSkipEntry('helper.dll', false), true);
    assert.equal(shouldSkipEntry('launch.bat', false), true);
    assert.equal(shouldSkipEntry('AliceStart.ini', false), false);
  });

  it('validates System 3 binary disk header accurately', () => {
    assert.equal(isValidSystem3DiskHeader(new Uint8Array([2, 0, 4, 0]), 4096), true);
    assert.equal(isValidSystem3DiskHeader(new Uint8Array([0, 0, 4, 0]), 4096), false); // link == 0
    assert.equal(isValidSystem3DiskHeader(new Uint8Array([4, 0, 4, 0]), 4096), false); // data <= link
    assert.equal(isValidSystem3DiskHeader(new Uint8Array([2, 0, 20, 0]), 1024), false); // (20-1)*256 >= 1024
  });
});

describe('detect.js — INI decoding & parsing', () => {
  it('decodes UTF-8, UTF-8 with BOM, Shift-JIS, and GBK cleanly', () => {
    const utf8Bom = new Uint8Array([0xef, 0xbb, 0xbf, ...enc.encode('GameName = "兰斯 10"\n')]);
    assert.equal(decodeIniBytes(utf8Bom).trim(), 'GameName = "兰斯 10"');

    // Shift-JIS bytes for "戦国ランス"
    const sjisBytes = new Uint8Array([
      ...enc.encode('GameName = "'),
      0x90, 0xed, 0x8d, 0x91, 0x83, 0x89, 0x83, 0x93, 0x83, 0x58,
      ...enc.encode('"\n'),
    ]);
    assert.equal(decodeIniBytes(sjisBytes).trim(), 'GameName = "戦国ランス"');

    // GBK bytes for "战国兰斯"
    const gbkBytes = new Uint8Array([
      ...enc.encode('GameName = "'),
      0xd5, 0xbd, 0xb9, 0xfa, 0xc0, 0xbc, 0xcb, 0xb9,
      ...enc.encode('"\n'),
    ]);
    assert.equal(decodeIniBytes(gbkBytes, { preferGbk: true }).trim(), 'GameName = "战国兰斯"');
    // Even without preferGbk hint, GBK scoring avoids half-width katakana mojibake
    assert.equal(decodeIniBytes(gbkBytes).trim(), 'GameName = "战国兰斯"');
  });

  it('parses quoted and unquoted INI keys and strips comments', () => {
    const map = parseIniText(`
      ; comment
      # comment
      // comment
      GameName = "Rance X"
      SaveFolder = "SaveDataDSR" # inline note
      CodeName = Rance10.ain ; trailing comment
      Regist = Fallback Title
    `);
    assert.equal(map.get('gamename'), 'Rance X');
    assert.equal(map.get('savefolder'), 'SaveDataDSR');
    assert.equal(map.get('codename'), 'Rance10.ain');
    assert.equal(map.get('regist'), 'Fallback Title');
  });
});

describe('detect.js — 3-engine detection & priority', () => {
  it('detects System 4 standard INI + .ain and extracts GameName + SaveFolder', async () => {
    const res = await detectGameFromFiles([
      makeFileEntry('AliceStart.ini', 'GameName = "Rance 10"\nCodeName = "Rance10.ain"\nSaveFolder = "SaveData"\n'),
      makeFileEntry('Rance10.ain', 'AIN0'),
    ], { sourceName: 'Rance10' });

    assert.equal(res.engine, ENGINES.XSYSTEM4);
    assert.equal(res.title, 'Rance 10');
    assert.equal(res.activeIni, 'AliceStart.ini');
    assert.equal(res.saveKey, 'xsystem4/Rance10');
  });

  it('honors exact System 4 active INI priority (AliceStart.CHS + CHS.TBL, AliceStart2.ini + haru_c.ain, System40.ini)', async () => {
    const chsRes = await detectGameFromFiles([
      makeFileEntry('System40.ini', 'GameName = "JP Title"\nCodeName = "Orig.ain"\n'),
      makeFileEntry('AliceStart.CHS', 'GameName = "汉化版"\nCodeName = "Game.chs"\n'),
      makeFileEntry('CHS.TBL', 'TBL'),
      makeFileEntry('Game.chs', 'CODE'),
    ], { sourceName: 'Oyakorankan' });
    assert.equal(chsRes.engine, ENGINES.XSYSTEM4);
    assert.equal(chsRes.activeIni, 'AliceStart.CHS');
    assert.equal(chsRes.title, '汉化版');

    const haruRes = await detectGameFromFiles([
      makeFileEntry('System40.ini', 'GameName = "Haruka JP"\nCodeName = "haru.ain"\n'),
      makeFileEntry('AliceStart2.ini', 'GameName = "Haruka CN"\nCodeName = "haru_c.ain"\n'),
      makeFileEntry('haru.ain', 'AIN'),
      makeFileEntry('haru_c.ain', 'AIN'),
    ], { sourceName: 'Haruka' });
    assert.equal(haruRes.engine, ENGINES.XSYSTEM4);
    assert.equal(haruRes.activeIni, 'AliceStart2.ini');
    assert.equal(haruRes.title, 'Haruka CN');
  });

  it('detects System 4 custom INI with valid CodeName= and SaveDataDSR save key', async () => {
    const res = await detectGameFromFiles([
      makeFileEntry('DaiSengoku.ini', 'GameName = "大战国兰斯"\nCodeName = "DaiSengoku.ain"\nSaveFolder = "SaveDataDSR"\n'),
      makeFileEntry('DaiSengoku.ain', 'AIN'),
    ], { sourceName: 'SengokuRance' });

    assert.equal(res.engine, ENGINES.XSYSTEM4);
    assert.equal(res.activeIni, 'DaiSengoku.ini');
    assert.equal(res.title, '大战国兰斯');
    assert.equal(res.saveKey, 'xsystem4/SengokuRance__SaveDataDSR');
  });

  it('falls back to Regist when GameName is missing in System 4 INI', async () => {
    const res = await detectGameFromFiles([
      makeFileEntry('System40.ini', 'Regist = "Evenicle"\nCodeName = "Evenicle.ain"\n'),
      makeFileEntry('Evenicle.ain', 'AIN'),
    ], { sourceName: 'ev' });
    assert.equal(res.title, 'Evenicle');
  });

  it('does NOT misclassify System39.ain / System39.ini as System 4; detects xsystem35', async () => {
    const res = await detectGameFromFiles([
      makeFileEntry('System39.ini', 'GameName = "鬼畜王ランス"\n'),
      makeFileEntry('System39.ain', 'S39'),
      makeFileEntry('KICHISA.ALD', 'ALD'),
      makeFileEntry('xsystem35.gr', 'SaveA dummy.asd\n'),
    ], { sourceName: 'Kichikuou' });

    assert.equal(res.engine, ENGINES.XSYSTEM35);
    assert.equal(res.title, '鬼畜王ランス');
    assert.equal(res.xsystem35Gr, 'xsystem35.gr');
    assert.equal(res.saveKey, 'xsystem35/Kichikuou');
  });

  it('detects xsystem35 with *_CHS.ALD and ADISK.ALD', async () => {
    const res1 = await detectGameFromFiles([
      makeFileEntry('Rance4SA_CHS.ALD', 'ALD'),
    ], { sourceName: 'Rance4CN' });
    assert.equal(res1.engine, ENGINES.XSYSTEM35);
    assert.equal(res1.title, 'Rance4CN');

    const res2 = await detectGameFromFiles([
      makeFileEntry('ADISK.ALD', 'ALD'),
    ], { sourceName: 'Toshin2' });
    assert.equal(res2.engine, ENGINES.XSYSTEM35);
  });

  it('detects System 3 with valid ADISK.DAT header + ACG.DAT + system3.ini title', async () => {
    const res = await detectGameFromFiles([
      makeFileEntry('ADISK.DAT', makeValidSys3Disk(4096)),
      makeFileEntry('ACG.DAT', 'CG'),
      makeFileEntry('system3.ini', 'title = Rance 1 Classic\n'),
    ], { sourceName: 'Rance1' });

    assert.equal(res.engine, ENGINES.SYSTEM3);
    assert.equal(res.title, 'Rance 1 Classic');
    assert.equal(res.saveKey, 'system3/Rance1');
  });

  it('rejects System 3 when ADISK.DAT header is invalid', async () => {
    const res = await detectGameFromFiles([
      makeFileEntry('ADISK.DAT', new Uint8Array([0, 0, 0, 0, 0, 0, 0, 0])),
      makeFileEntry('ACG.DAT', 'CG'),
    ], { sourceName: 'Broken' });
    assert.equal(res, null);
  });

  it('finds wrapped game folders up to depth 3 while ignoring backup/patch/SaveData subdirs', async () => {
    const res = await detectGameFromFiles([
      makeFileEntry('__MACOSX/Outer/AliceStart.ini', 'GameName = "Bogus"\n'),
      makeFileEntry('backup/AliceStart.ini', 'GameName = "Backup"\n'),
      makeFileEntry('backup/Old.ain', 'AIN'),
      makeFileEntry('汉化补丁/AliceStart.ini', 'GameName = "Patch"\n'),
      makeFileEntry('汉化补丁/Patch.ain', 'AIN'),
      makeFileEntry('Level1/Level2/GameRoot/AliceStart.ini', 'GameName = "Deep Game"\nCodeName = "Deep.ain"\n'),
      makeFileEntry('Level1/Level2/GameRoot/Deep.ain', 'AIN'),
    ], { sourceName: 'Archive.zip' });

    assert.ok(res);
    assert.equal(res.engine, ENGINES.XSYSTEM4);
    assert.equal(res.rootPrefix, 'Level1/Level2/GameRoot');
    assert.equal(res.depth, 3);
    assert.equal(res.title, 'Deep Game');

    // Depth 4 should NOT be discovered with default maxDepth=3
    const tooDeep = await detectGameFromFiles([
      makeFileEntry('a/b/c/d/AliceStart.ini', 'GameName = "Too Deep"\n'),
      makeFileEntry('a/b/c/d/X.ain', 'AIN'),
    ]);
    assert.equal(tooDeep, null);
  });
});

describe('detect.js — FNV-1a 64-bit & Save Key Derivation', () => {
  it('computes exact standard 64-bit FNV-1a hex digest matching C/C# hubs', () => {
    // Official FNV-1a 64-bit test vectors
    assert.equal(fnv1a64Hex(''), 'cbf29ce484222325');
    assert.equal(fnv1a64Hex('a'), 'af63dc4c8601ec8c');
    assert.equal(fnv1a64Hex('foobar'), '85944171f73967e8');
  });

  it('derives save keys identically across all 3 engines and custom SaveFolder', () => {
    assert.equal(deriveSaveKey('system3', 'Rance1'), 'system3/Rance1');
    assert.equal(deriveSaveKey('xsystem35', 'Kichikuou'), 'xsystem35/Kichikuou');
    assert.equal(deriveSaveKey('xsystem4', 'Rance10', null), 'xsystem4/Rance10');
    assert.equal(deriveSaveKey('xsystem4', 'Rance10', 'SaveData'), 'xsystem4/Rance10');
    assert.equal(deriveSaveKey('xsystem4', 'Sengoku', 'SaveDataDSR'), 'xsystem4/Sengoku__SaveDataDSR');
    assert.equal(
      deriveSaveKey('xsystem4', 'Sengoku', 'SaveDataCN'),
      `xsystem4/.launch-entries/Sengoku/${fnv1a64Hex('SaveDataCN')}`,
    );
  });

  it('parses IDBFS save paths back into saveKey groups accurately', () => {
    assert.deepEqual(parseSaveRecordPath('/save/xsystem4/Rance10/Save001.asd'), {
      saveKey: 'xsystem4/Rance10',
      engine: 'xsystem4',
      gameId: 'Rance10',
      relPath: 'Save001.asd',
    });
    const hash = fnv1a64Hex('SaveDataCN');
    assert.deepEqual(parseSaveRecordPath(`/save/xsystem4/.launch-entries/Sengoku/${hash}/sub/a.asd`), {
      saveKey: `xsystem4/.launch-entries/Sengoku/${hash}`,
      engine: 'xsystem4',
      gameId: 'Sengoku',
      relPath: 'sub/a.asd',
    });
    assert.deepEqual(parseSaveRecordPath('/save/system3/Rance1/ASLEEP_A.DAT'), {
      saveKey: 'system3/Rance1',
      engine: 'system3',
      gameId: 'Rance1',
      relPath: 'ASLEEP_A.DAT',
    });
  });
});

describe('runtime.js — CLI arguments builder', () => {
  it('builds verified CLI arguments for xsystem4, xsystem35, and system3', () => {
    assert.deepEqual(
      buildEngineArgs({
        engine: 'xsystem4',
        saveKey: 'xsystem4/Rance10',
        activeIni: 'AliceStart.ini',
      }, { hasGothicFont: true }),
      ['--save-folder', '/save/xsystem4/Rance10', '--font-gothic', '/fonts/MTLc3m.ttf', '--font-mincho', '/fonts/MTLc3m.ttf', '/game/AliceStart.ini'],
    );

    assert.deepEqual(
      buildEngineArgs({
        engine: 'xsystem4',
        saveKey: 'xsystem4/Rance10_CN',
        activeIni: 'AliceStart.ini',
      }, { hasGothicFont: true, hasCjkFont: true }),
      ['--save-folder', '/save/xsystem4/Rance10_CN', '/game/AliceStart.ini'],
    );

    assert.deepEqual(
      buildEngineArgs({
        engine: 'xsystem4',
        saveKey: 'xsystem4/BareAin',
        activeIni: null,
        codeFile: 'Bare.ain',
      }),
      ['--save-folder', '/save/xsystem4/BareAin', '/game/Bare.ain'],
    );

    assert.deepEqual(
      buildEngineArgs({
        engine: 'xsystem35',
        saveKey: 'xsystem35/Kichikuou',
        xsystem35Gr: 'xsystem35.gr',
      }),
      ['-gamedir', '/game', '-savedir', '/save/xsystem35/Kichikuou', '-gamefile', 'xsystem35.gr'],
    );

    assert.deepEqual(
      buildEngineArgs({
        engine: 'system3',
        saveKey: 'system3/Rance1',
      }),
      ['-gamedir', '/game', '-savedir', '/save/system3/Rance1/'],
    );
  });
});
