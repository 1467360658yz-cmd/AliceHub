import { fileIo as fs } from '@kit.CoreFileKit';
import alicehub, { ExtractResult } from 'libalicehub_ohos.so';
import {
  ALICEHUB_CDN_ORIGIN,
  AllCgSaveManifest,
  AllCgSavePack,
  CancelToken,
  TransferProgressCallback
} from '../model/Types';
import {
  copyDirectoryRecursiveAsync,
  copyFileStreamAsync,
  ensureDirSync,
  isDirectoryPath,
  isFilePath,
  isSafeRelativePath,
  isValidSha256Hex,
  joinPath,
  removeRecursiveAsync,
  shouldSkipImportedEntry
} from './FileUtil';
import { downloadFileToPath, httpGetText, HttpTextResponse } from './HttpUtil';
import { GameStorageService } from './GameStorageService';

const CACHE_TTL_MS: number = 5 * 60 * 1000;
const MAX_PACK_BYTES: number = 64 * 1024 * 1024;

interface RawAllCgPack {
  gameId?: string;
  engine?: string;
  key?: string;
  size?: number;
  sha256?: string;
  fileCount?: number;
  files?: string[];
  source?: string;
}

interface RawAllCgManifest {
  version?: number;
  updatedAt?: string;
  count?: number;
  totalBytes?: number;
  packs?: RawAllCgPack[];
}

function normalizeCgGameId(raw: string): string {
  const clean: string = raw.trim().toLowerCase();
  if (clean === 'escalayer_reboot') {
    return 'escalayerreboot';
  }
  return clean;
}

function isSafeSingleKey(key: string): boolean {
  return key.length > 0 && !key.startsWith('.') && !key.includes('/') &&
    !key.includes('\\') && !key.includes('..') && !key.includes(':');
}

export class AllCgSaveService {
  private static instance: AllCgSaveService | null = null;
  private cachedManifest: AllCgSaveManifest | null = null;
  private cachedAtMs: number = 0;

  public static getInstance(): AllCgSaveService {
    if (AllCgSaveService.instance === null) {
      AllCgSaveService.instance = new AllCgSaveService();
    }
    return AllCgSaveService.instance;
  }

  public async fetchManifest(forceRefresh: boolean = false, cancelToken?: CancelToken): Promise<AllCgSaveManifest> {
    const now: number = Date.now();
    if (!forceRefresh && this.cachedManifest !== null && now - this.cachedAtMs < CACHE_TTL_MS) {
      return this.cachedManifest;
    }
    const url: string = ALICEHUB_CDN_ORIGIN + '/allcgsaves/manifest.json';
    const resp: HttpTextResponse = await httpGetText(url, 20000, 3, 'application/json', cancelToken);
    if (resp.statusCode !== 200) {
      throw new Error('无法获取全 CG 存档清单 (HTTP ' + resp.statusCode.toString() + ')');
    }

    let raw: RawAllCgManifest;
    try {
      raw = JSON.parse(resp.body) as RawAllCgManifest;
    } catch (_err) {
      throw new Error('全 CG 存档清单 JSON 解析失败');
    }

    const version: number = raw.version !== undefined ? raw.version : 0;
    if (version < 1 || raw.packs === undefined) {
      throw new Error('全 CG 存档清单无效');
    }

    const packs: AllCgSavePack[] = [];
    let totalBytes: number = 0;
    for (let i = 0; i < raw.packs.length; i++) {
      const p: RawAllCgPack = raw.packs[i];
      const gid: string = normalizeCgGameId(p.gameId !== undefined ? p.gameId : '');
      const key: string = p.key !== undefined ? p.key.trim() : '';
      const size: number = p.size !== undefined ? p.size : -1;
      const sha: string = p.sha256 !== undefined ? p.sha256.trim().toLowerCase() : '';
      if (gid.length === 0 || !isSafeSingleKey(key) || size <= 0 || size > MAX_PACK_BYTES || !isValidSha256Hex(sha)) {
        continue;
      }
      const files: string[] = p.files !== undefined ? p.files : [];
      const fileCount: number = p.fileCount !== undefined ? p.fileCount : files.length;
      totalBytes += size;
      packs.push({
        gameId: gid,
        engine: p.engine !== undefined ? p.engine.trim() : '',
        key: key,
        size: size,
        sha256: sha,
        fileCount: fileCount > 0 ? fileCount : 1,
        files: files,
        source: p.source !== undefined ? p.source.trim() : ''
      });
    }

    const manifest: AllCgSaveManifest = {
      version: version,
      updatedAt: raw.updatedAt !== undefined ? raw.updatedAt.trim() : '',
      count: raw.count !== undefined ? raw.count : packs.length,
      totalBytes: raw.totalBytes !== undefined ? raw.totalBytes : totalBytes,
      packs: packs
    };
    this.cachedManifest = manifest;
    this.cachedAtMs = now;
    return manifest;
  }

  public findPack(manifest: AllCgSaveManifest, gameId: string): AllCgSavePack | null {
    const norm: string = normalizeCgGameId(gameId);
    for (let i = 0; i < manifest.packs.length; i++) {
      if (manifest.packs[i].gameId === norm) {
        return manifest.packs[i];
      }
    }
    return null;
  }

  public async installAllCgSave(
    pack: AllCgSavePack,
    saveDir: string,
    cancelToken: CancelToken,
    onProgress: TransferProgressCallback
  ): Promise<number> {
    const storage: GameStorageService = GameStorageService.getInstance();
    const tempDir: string = joinPath(storage.getCacheDir(), 'allcg_' + Date.now().toString());
    const zipPath: string = joinPath(tempDir, pack.key);
    const stagingDir: string = joinPath(tempDir, 'staging');
    ensureDirSync(stagingDir);
    ensureDirSync(saveDir);

    try {
      const downloadUrl: string = ALICEHUB_CDN_ORIGIN + '/allcgsaves/files/' + encodeURIComponent(pack.key);
      await downloadFileToPath(
        downloadUrl,
        zipPath,
        pack.size,
        pack.sha256,
        (received: number, total: number) => {
          const pct: number = total > 0 ? Math.min(70, Math.round((received / total) * 70)) : 35;
          onProgress({
            message: '正在下载全 CG 存档…',
            completedBytes: received,
            totalBytes: total,
            percent: pct
          });
        },
        cancelToken
      );

      cancelToken.throwIfCancelled();
      onProgress({ message: '正在解压全 CG 存档…', completedBytes: 0, totalBytes: 0, percent: 78 });
      const abortExtract = (): void => {
        alicehub.cancelArchiveExtraction();
      };
      cancelToken.onCancel(abortExtract);
      let res: ExtractResult;
      try {
        res = await alicehub.extractArchive(zipPath, stagingDir);
      } finally {
        cancelToken.removeOnCancel(abortExtract);
      }
      cancelToken.throwIfCancelled();
      if (!res.ok) {
        throw new Error(res.error !== undefined && res.error.length > 0 ? res.error : '全 CG 存档解压失败');
      }

      // Backup existing saves before writing
      const existing: string[] = await fs.listFile(saveDir);
      let hasExisting: boolean = false;
      for (let i = 0; i < existing.length; i++) {
        if (!existing[i].startsWith('.')) {
          hasExisting = true;
          break;
        }
      }
      if (hasExisting) {
        const backupDir: string = joinPath(saveDir, '.backup_before_allcg_' + Date.now().toString());
        ensureDirSync(backupDir);
        for (let i = 0; i < existing.length; i++) {
          cancelToken.throwIfCancelled();
          const name: string = existing[i];
          if (name.startsWith('.')) {
            continue;
          }
          const src: string = joinPath(saveDir, name);
          const dst: string = joinPath(backupDir, name);
          if (isDirectoryPath(src)) {
            await copyDirectoryRecursiveAsync(src, dst, undefined, cancelToken);
          } else if (isFilePath(src)) {
            await copyFileStreamAsync(src, dst, undefined, cancelToken);
          }
        }
      }

      onProgress({ message: '正在写入存档目录…', completedBytes: 0, totalBytes: 0, percent: 92 });
      let installedFiles: number = 0;
      const copyWalk = async (srcCur: string, relPrefix: string): Promise<void> => {
        cancelToken.throwIfCancelled();
        const entries: string[] = await fs.listFile(srcCur);
        for (let i = 0; i < entries.length; i++) {
          cancelToken.throwIfCancelled();
          const name: string = entries[i];
          if (shouldSkipImportedEntry(name) || name.startsWith('.')) {
            continue;
          }
          const rel: string = relPrefix.length > 0 ? relPrefix + '/' + name : name;
          if (!isSafeRelativePath(rel)) {
            continue;
          }
          const srcPath: string = joinPath(srcCur, name);
          const dstPath: string = joinPath(saveDir, rel);
          const st: fs.Stat = await fs.stat(srcPath);
          if (st.isDirectory()) {
            ensureDirSync(dstPath);
            await copyWalk(srcPath, rel);
          } else if (st.isFile()) {
            await copyFileStreamAsync(srcPath, dstPath, undefined, cancelToken);
            installedFiles++;
          }
        }
      };
      await copyWalk(stagingDir, '');

      if (installedFiles <= 0) {
        throw new Error('全 CG 存档包为空');
      }
      onProgress({ message: '全 CG 存档已安装', completedBytes: 1, totalBytes: 1, percent: 100 });
      return installedFiles;
    } finally {
      await removeRecursiveAsync(tempDir);
    }
  }
}
