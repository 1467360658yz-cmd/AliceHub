import { fileIo as fs } from '@kit.CoreFileKit';
import { computeFileSha256Async, copyFileStreamAsync, ensureDirSync, joinPath, parentDir, pathExists } from './FileUtil';

interface Transfer {
  name: string;
  source: string;
  target: string;
  staged: string;
  reuse: boolean;
}

export interface StorageMoveResult {
  count: number;
  retained: number;
}

export type StorageMoveProgress = (item: string, completed: number, total: number) => void;

async function checkedStat(path: string): Promise<fs.Stat> {
  const st: fs.Stat = await fs.lstat(path);
  if (st.isSymbolicLink() || (!st.isFile() && !st.isDirectory())) {
    throw new Error('无法迁移链接或特殊文件：' + path);
  }
  return st;
}

// Use the exact tree, including hidden mod files and save backups. The import
// helper intentionally filters some of these and is unsafe for a move.
async function copyTree(source: string, target: string): Promise<void> {
  const st: fs.Stat = await checkedStat(source);
  if (st.isFile()) {
    if (await copyFileStreamAsync(source, target) !== st.size) {
      throw new Error('复制不完整：' + source);
    }
    return;
  }
  await fs.mkdir(target);
  const names: string[] = await fs.listFile(source);
  for (let i = 0; i < names.length; i++) {
    await copyTree(joinPath(source, names[i]), joinPath(target, names[i]));
  }
}

async function identical(source: string, target: string): Promise<boolean> {
  const a: fs.Stat = await checkedStat(source);
  const b: fs.Stat = await checkedStat(target);
  if (a.isFile()) {
    if (!b.isFile() || a.size !== b.size) {
      return false;
    }
    const digest: string = await computeFileSha256Async(source);
    return digest === await computeFileSha256Async(target);
  }
  if (!b.isDirectory()) {
    return false;
  }
  const names: string[] = await fs.listFile(source);
  const other: Set<string> = new Set<string>(await fs.listFile(target));
  if (names.length !== other.size) {
    return false;
  }
  for (let i = 0; i < names.length; i++) {
    const name: string = names[i];
    if (!other.has(name) || !(await identical(joinPath(source, name), joinPath(target, name)))) {
      return false;
    }
  }
  return true;
}

async function removeOwnedEntry(path: string): Promise<void> {
  const stat: fs.Stat = await fs.lstat(path);
  if (stat.isDirectory() && !stat.isSymbolicLink()) {
    await fs.rmdir(path);
  } else {
    await fs.unlink(path);
  }
}

async function planGroup(source: string, target: string, group: string,
  isGame: (path: string) => boolean, plan: Transfer[]): Promise<void> {
  const from: string = joinPath(source, group);
  const to: string = joinPath(target, group);
  if (!pathExists(from)) {
    return;
  }
  await checkedStat(from);
  ensureDirSync(to);
  await checkedStat(to);
  const entries: string[] = await fs.listFile(from);
  const existing: string[] = await fs.listFile(to);
  const seen: Set<string> = new Set<string>();
  for (let i = 0; i < entries.length; i++) {
    const name: string = entries[i];
    if (name.startsWith('.')) {
      continue;
    }
    const src: string = joinPath(from, name);
    const dst: string = joinPath(to, name);
    const st: fs.Stat = await checkedStat(src);
    if (group === 'games' && (!st.isDirectory() || !isGame(src))) {
      continue;
    }
    if (st.isDirectory() && (await fs.listFile(src)).length === 0) {
      continue;
    }
    const key: string = name.toLowerCase();
    if (seen.has(key) || existing.some((n: string) => n !== name && n.toLowerCase() === key)) {
      throw new Error('同名项目冲突：' + name);
    }
    seen.add(key);
    let reuse: boolean = false;
    if (existing.includes(name)) {
      const dest: fs.Stat = await checkedStat(dst);
      const empty: boolean = st.isDirectory() && dest.isDirectory() && (await fs.listFile(dst)).length === 0;
      if (!empty) {
        if (!(await identical(src, dst))) {
          throw new Error('目标已有不同内容，未覆盖：' + name);
        }
        reuse = true;
      }
    }
    plan.push({ name: name, source: src, target: dst, staged: '', reuse: reuse });
  }
}

export async function moveManagedStorage(source: string, target: string, isGame: (path: string) => boolean,
  checkIdle: () => void, commitLocation: () => Promise<void>, progress: StorageMoveProgress): Promise<StorageMoveResult> {
  checkIdle();
  if (!source.startsWith('/') || !target.startsWith('/') || source.split('/').includes('..') ||
    target.split('/').includes('..') || source === target || source.startsWith(target + '/') ||
    target.startsWith(source + '/')) {
    throw new Error('来源和目标必须是不同的独立目录');
  }
  await checkedStat(source);
  await checkedStat(target);
  const plan: Transfer[] = [];
  const groups: string[] = ['games', 'saves', 'screenshots'];
  for (let i = 0; i < groups.length; i++) {
    await planGroup(source, target, groups[i], isGame, plan);
  }
  if (plan.length === 0) {
    return { count: 0, retained: 0 };
  }
  let retained: number = 0;
  const batch: string = '.alicehub-migration-' + Date.now().toString() + '-';
  try {
    for (let i = 0; i < plan.length; i++) {
      checkIdle();
      const item: Transfer = plan[i];
      progress(item.name, i, plan.length);
      if (item.reuse) {
        continue;
      }
      const staging: string = joinPath(parentDir(item.target), batch + i.toString());
      await fs.mkdir(staging);
      item.staged = staging;
      const data: string = joinPath(staging, 'data');
      await copyTree(item.source, data);
      if (!(await identical(item.source, data))) {
        throw new Error('文件校验失败：' + item.name);
      }
    }
    checkIdle();
    for (let i = 0; i < plan.length; i++) {
      const item: Transfer = plan[i];
      if (item.staged.length > 0) {
        // Only replace an empty placeholder by rename. Never recursively remove a target.
        if (pathExists(item.target)) {
          const dest: fs.Stat = await checkedStat(item.target);
          if (!dest.isDirectory() || (await fs.listFile(item.target)).length > 0) {
            throw new Error('目标文件发生变化：' + item.name);
          }
        }
        fs.renameSync(joinPath(item.staged, 'data'), item.target);
      }
    }
    // Keep originals available even if publishing or persisting the location fails.
    await commitLocation();
    for (let i = 0; i < plan.length; i++) {
      const item: Transfer = plan[i];
      try {
        checkIdle();
        if (!(await identical(item.source, item.target))) {
          retained++;
          continue;
        }
        const retired: string = joinPath(parentDir(item.source), batch + i.toString());
        await fs.mkdir(retired);
        fs.renameSync(item.source, joinPath(retired, 'data'));
        await removeOwnedEntry(retired);
      } catch (_err) {
        retained++;
      }
    }
    progress('', plan.length, plan.length);
    return { count: plan.length, retained: retained };
  } finally {
    for (let i = 0; i < plan.length; i++) {
      const staged: string = plan[i].staged;
      if (staged.length > 0) {
        try {
          await removeOwnedEntry(staged);
        } catch (_err) {
          // Never remove an unrelated path when a volume has disappeared.
        }
      }
    }
  }
}
