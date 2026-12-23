// Run with node --test ohos/tests/manual-storage-migration.test.mjs (Node 22.13+).
// Exercise the ArkTS implementation on real temporary trees, substituting only OS bindings.
import assert from 'node:assert/strict';
import { createHash } from 'node:crypto';
import { existsSync, mkdirSync, readFileSync, renameSync } from 'node:fs';
import * as io from 'node:fs/promises';
import { stripTypeScriptTypes } from 'node:module';
import { tmpdir } from 'node:os';
import { dirname, join } from 'node:path';
import test from 'node:test';
import vm from 'node:vm';

const source = readFileSync(new URL('../entry/src/main/ets/services/ManualStorageMigration.ets', import.meta.url), 'utf8');
const script = new vm.Script(stripTypeScriptTypes(source.replace(/^import .*$/gm, '').replace(/^export /gm, '')));

async function sandbox(t, corrupt = false) {
  const root = await io.mkdtemp(join(tmpdir(), 'alicehub-move-'));
  t.after(() => io.rm(root, { recursive: true, force: true }));
  const own = join(root, 'private');
  const shared = join(root, 'public');
  await io.mkdir(own);
  await io.mkdir(shared);
  const ctx = vm.createContext({
    fs: { ...io, renameSync, listFile: io.readdir, rmdir: p => io.rm(p, { recursive: true }) },
    computeFileSha256Async: async p => createHash('sha256').update(await io.readFile(p)).digest('hex'),
    copyFileStreamAsync: async (a, b) => {
      await io.copyFile(a, b);
      const { size } = await io.stat(a);
      if (corrupt) await io.writeFile(b, Buffer.alloc(size));
      return size;
    },
    ensureDirSync: p => mkdirSync(p, { recursive: true }),
    joinPath: join, parentDir: dirname, pathExists: existsSync,
  });
  script.runInContext(ctx);
  const put = async (path, text) => {
    await io.mkdir(dirname(path), { recursive: true });
    await io.writeFile(path, text);
  };
  const move = (a, b, save = async () => {}) => ctx.moveManagedStorage(
    a, b, path => existsSync(join(path, 'game.ain')), () => {}, save, () => {});
  return { own, shared, put, move };
}

test('manual round trip preserves saves, hidden mod payloads, screenshots and unrelated folders', async t => {
  const { own, shared, put, move } = await sandbox(t);
  const files = ['games/Name/game.ain', 'games/Name/.mod/info', 'saves/Name/slot', 'screenshots/a.png'];
  for (const file of files) await put(join(own, file), file);
  await put(join(own, 'games/other/doc'), 'unrelated');
  await put(join(own, 'settings.json'), 'private');
  for (const [a, b] of [[own, shared], [shared, own]]) {
    const result = await move(a, b, async () => {
      for (const file of files) assert.ok(existsSync(join(a, file)) && existsSync(join(b, file)));
    });
    assert.equal(result.count, 3);
    assert.equal(result.retained, 0);
    for (const file of files) {
      assert.equal(await io.readFile(join(b, file), 'utf8'), file);
      assert.equal(existsSync(join(a, file)), false);
    }
  }
  assert.equal(await io.readFile(join(own, 'games/other/doc'), 'utf8'), 'unrelated');
  assert.equal(await io.readFile(join(own, 'settings.json'), 'utf8'), 'private');
  assert.equal((await move(shared, own, async () => assert.fail())).count, 0);
});

test('same-size conflicts do not overwrite either side or publish other copies', async t => {
  const { own, shared, put, move } = await sandbox(t);
  await put(join(own, 'games/Game/game.ain'), 'game');
  await put(join(own, 'saves/Game/1'), 'left');
  await put(join(shared, 'saves/Game/1'), 'diff');
  await assert.rejects(move(own, shared), /未覆盖/);
  assert.equal(await io.readFile(join(own, 'saves/Game/1'), 'utf8'), 'left');
  assert.equal(await io.readFile(join(shared, 'saves/Game/1'), 'utf8'), 'diff');
  assert.equal(existsSync(join(shared, 'games/Game')), false);
});

test('failed storage preference leaves originals and an identical retry succeeds', async t => {
  const { own, shared, put, move } = await sandbox(t);
  await put(join(shared, 'saves/G/1'), 'save');
  await assert.rejects(move(shared, own, async () => { throw Error('flush failed'); }), /flush failed/);
  assert.equal(await io.readFile(join(shared, 'saves/G/1'), 'utf8'), 'save');
  assert.equal((await move(shared, own)).retained, 0);
  assert.equal(existsSync(join(shared, 'saves/G')), false);
});

test('verification catches a corrupt copy and clears the staging directory', async t => {
  const { own, shared, put, move } = await sandbox(t, true);
  await put(join(own, 'saves/G/1'), 'save');
  await assert.rejects(move(own, shared), /校验失败/);
  assert.deepEqual(await io.readdir(join(shared, 'saves')), []);
  assert.equal(await io.readFile(join(own, 'saves/G/1'), 'utf8'), 'save');
});

test('nested symbolic links and overlapping roots abort without deleting files', async t => {
  const { own, shared, put, move } = await sandbox(t);
  await put(join(own, 'outside'), 'private');
  await put(join(own, 'saves/G/1'), 'save');
  await io.symlink(join(own, 'outside'), join(own, 'saves/G/2'));
  await assert.rejects(move(own, shared), /链接/);
  await assert.rejects(move(own, join(own, 'saves')), /独立目录/);
  assert.equal(await io.readFile(join(own, 'outside'), 'utf8'), 'private');
});

test('empty save placeholders can be filled and late edits keep the source', async t => {
  const { own, shared, put, move } = await sandbox(t);
  await put(join(own, 'saves/G/1'), 'old');
  await io.mkdir(join(shared, 'saves/G'), { recursive: true });
  const result = await move(own, shared, async () => put(join(own, 'saves/G/1'), 'new'));
  assert.equal(result.retained, 1);
  assert.equal(await io.readFile(join(own, 'saves/G/1'), 'utf8'), 'new');
  assert.equal(await io.readFile(join(shared, 'saves/G/1'), 'utf8'), 'old');
});
