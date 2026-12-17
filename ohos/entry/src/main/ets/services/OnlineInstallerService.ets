import { fileIo as fs } from '@kit.CoreFileKit';
import alicehub, { ExtractResult } from 'libalicehub_ohos.so';
import {
  ALICEHUB_CDN_ORIGIN,
  CancelToken,
  CatalogGame,
  InstalledGameInfo,
  OnlineGameManifest,
  OnlineManifestEntry,
  TransferProgressCallback
} from '../model/Types';
import {
  computeFileSha256Sync,
  copyDirectoryRecursiveSync,
  copyFileStreamSync,
  encodePathSegments,
  ensureDirSync,
  isFilePath,
  isSafeRelativePath,
  isValidSha256Hex,
  joinPath,
  parentDir,
  removeRecursiveSync
} from './FileUtil';
import { canonicalCdnUrl, downloadFileToPath, httpGetText, HttpTextResponse } from './HttpUtil';
import { GameStorageService } from './GameStorageService';
import { SettingsService } from './SettingsService';

interface RawOnlineManifestEntry {
  path?: string;
  key?: string;
  size?: number;
  sha256?: string;
  extract?: boolean;
}

interface RawOnlineGameManifest {
  gameName?: string;
  baseName?: string;
  files?: RawOnlineManifestEntry[];
}

export class OnlineInstallerService {
  private static instance: OnlineInstallerService | null = null;

  public static getInstance(): OnlineInstallerService {
    if (OnlineInstallerService.instance === null) {
      OnlineInstallerService.instance = new OnlineInstallerService();
    }
    return OnlineInstallerService.instance;
  }

  public resolveBaseCdnUrl(game: CatalogGame): string {
    const raw: string = game.onlineBaseCdnUrl.trim().length > 0
      ? game.onlineBaseCdnUrl.trim()
      : ALICEHUB_CDN_ORIGIN + '/' + game.id;
    const canon: string = canonicalCdnUrl(raw);
    return canon.endsWith('/') ? canon.substring(0, canon.length - 1) : canon;
  }

  public async fetchManifest(game: CatalogGame, cancelToken?: CancelToken): Promise<OnlineGameManifest> {
    const baseUrl: string = this.resolveBaseCdnUrl(game);
    const manifestUrl: string = baseUrl + '/manifest.json';
    const resp: HttpTextResponse = await httpGetText(manifestUrl, 25000, 3, 'application/json', cancelToken);
    if (resp.statusCode !== 200) {
      throw new Error('无法获取在线安装清单 (HTTP ' + resp.statusCode.toString() + ')');
    }
    return this.parseManifest(resp.body, game.defaultDirName);
  }

  public parseManifest(rawText: string, fallbackBaseName: string): OnlineGameManifest {
    if (rawText.length > 4 * 1024 * 1024) {
      throw new Error('在线安装清单过大');
    }
    let raw: RawOnlineGameManifest;
    try {
      raw = JSON.parse(rawText) as RawOnlineGameManifest;
    } catch (_err) {
      throw new Error('在线安装清单 JSON 解析失败');
    }

    const baseNameStr: string = (raw.baseName !== undefined ? raw.baseName : fallbackBaseName).trim();
    if (!isSafeRelativePath(baseNameStr) || baseNameStr.includes('/') || baseNameStr.startsWith('.')) {
      throw new Error('游戏清单目录名无效');
    }
    const rawFiles: RawOnlineManifestEntry[] = raw.files !== undefined ? raw.files : [];
    if (rawFiles.length === 0 || rawFiles.length > 10000) {
      throw new Error('游戏清单文件列表为空或超出限制');
    }

    const entries: OnlineManifestEntry[] = [];
    const seenPaths: Set<string> = new Set<string>();
    let totalBytes: number = 0;

    for (let i = 0; i < rawFiles.length; i++) {
      const f: RawOnlineManifestEntry = rawFiles[i];
      const p: string = f.path !== undefined ? f.path.trim() : '';
      const k: string = f.key !== undefined ? f.key.trim() : '';
      const size: number = f.size !== undefined ? f.size : -1;
      const sha: string = f.sha256 !== undefined ? f.sha256.trim().toLowerCase() : '';
      if (!isSafeRelativePath(p) || !isSafeRelativePath(k) || size < 0 || !isValidSha256Hex(sha)) {
        throw new Error('游戏清单包含不安全或损坏的条目');
      }
      const lowerPath: string = p.toLowerCase();
      if (seenPaths.has(lowerPath)) {
        throw new Error('游戏清单存在重复文件路径: ' + p);
      }
      seenPaths.add(lowerPath);
      totalBytes += size;
      entries.push({
        path: p,
        key: k,
        size: size,
        sha256: sha,
        extract: f.extract === true
      });
    }

    if (totalBytes <= 0) {
      throw new Error('游戏清单总大小无效');
    }

    return {
      gameName: raw.gameName !== undefined && raw.gameName.trim().length > 0 ? raw.gameName.trim() : baseNameStr,
      baseName: baseNameStr,
      files: entries,
      totalBytes: totalBytes
    };
  }

  public async installGame(
    game: CatalogGame,
    manifest: OnlineGameManifest,
    cancelToken: CancelToken,
    onProgress: TransferProgressCallback
  ): Promise<InstalledGameInfo> {
    if (!SettingsService.getInstance().getGlobalSettings().onlineDisclaimerAgreed) {
      throw new Error('请先阅读并同意在线安装声明');
    }
    cancelToken.throwIfCancelled();

    const storage: GameStorageService = GameStorageService.getInstance();
    const gamesRoot: string = storage.getGamesRootDir();
    const targetDirName: string = storage.allocateUniqueGameDirName(manifest.baseName);
    const destinationDir: string = joinPath(gamesRoot, targetDirName);
    const workDir: string = joinPath(gamesRoot, '.online-game-' + game.id);
    const cacheDir: string = joinPath(workDir, 'cache');
    const stagingDir: string = joinPath(workDir, 'staging');

    ensureDirSync(cacheDir);
    removeRecursiveSync(stagingDir);
    ensureDirSync(stagingDir);

    const baseUrl: string = this.resolveBaseCdnUrl(game);
    const totalBytes: number = manifest.totalBytes;
    const totalFiles: number = manifest.files.length;
    const downloadedPaths: string[] = [];
    let completedBytes: number = 0;

    try {
      // Phase 1: Download & SHA-256 verify each file (reusing cached verified files)
      for (let i = 0; i < totalFiles; i++) {
        cancelToken.throwIfCancelled();
        const entry: OnlineManifestEntry = manifest.files[i];
        const cacheFileName: string = entry.sha256.substring(0, 16) + '_' + i.toString() + '.bin';
        const cacheFilePath: string = joinPath(cacheDir, cacheFileName);

        let cacheValid: boolean = false;
        if (isFilePath(cacheFilePath)) {
          try {
            const st: fs.Stat = fs.statSync(cacheFilePath);
            if (st.size === entry.size) {
              onProgress({
                message: '正在校验缓存 (' + (i + 1).toString() + '/' + totalFiles.toString() + ')\n' + entry.path,
                completedBytes: completedBytes,
                totalBytes: totalBytes,
                percent: totalBytes > 0 ? Math.min(90, Math.round((completedBytes / totalBytes) * 90)) : 0
              });
              const actualSha: string = computeFileSha256Sync(cacheFilePath);
              if (actualSha === entry.sha256) {
                cacheValid = true;
              }
            }
          } catch (_e) {
            cacheValid = false;
          }
        }

        if (!cacheValid) {
          const fileUrl: string = baseUrl + '/files/' + encodePathSegments(entry.key);
          const beforeBytes: number = completedBytes;
          await downloadFileToPath(
            fileUrl,
            cacheFilePath,
            entry.size,
            entry.sha256,
            (received: number, _fileTotal: number) => {
              const curTotal: number = Math.min(totalBytes, beforeBytes + received);
              const pct: number = totalBytes > 0 ? Math.min(90, Math.round((curTotal / totalBytes) * 90)) : 0;
              onProgress({
                message: '正在下载 (' + (i + 1).toString() + '/' + totalFiles.toString() + ')\n' + entry.path,
                completedBytes: curTotal,
                totalBytes: totalBytes,
                percent: pct
              });
            },
            cancelToken
          );
        }

        completedBytes = Math.min(totalBytes, completedBytes + entry.size);
        downloadedPaths.push(cacheFilePath);
      }

      // Phase 2: Stage / extract strictly in manifest order
      for (let i = 0; i < totalFiles; i++) {
        cancelToken.throwIfCancelled();
        const entry: OnlineManifestEntry = manifest.files[i];
        const srcFile: string = downloadedPaths[i];
        if (entry.extract) {
          onProgress({
            message: '正在解压安装 (' + (i + 1).toString() + '/' + totalFiles.toString() + ')\n' + entry.path,
            completedBytes: totalBytes,
            totalBytes: totalBytes,
            percent: 92
          });
          const res: ExtractResult = await alicehub.extractArchive(
            srcFile,
            stagingDir,
            (filesDone: number, _bytesDone: number, currentEntry: string) => {
              const label: string = currentEntry.length > 0 ? currentEntry : entry.path;
              onProgress({
                message: '正在解压 (' + filesDone.toString() + ' 个文件)\n' + label,
                completedBytes: totalBytes,
                totalBytes: totalBytes,
                percent: 94
              });
            }
          );
          if (!res.ok) {
            throw new Error(res.error !== undefined && res.error.length > 0 ? res.error : '解压安装包失败');
          }
        } else {
          const destFile: string = joinPath(stagingDir, entry.path);
          ensureDirSync(parentDir(destFile));
          copyFileStreamSync(srcFile, destFile);
          onProgress({
            message: '正在写入文件 (' + (i + 1).toString() + '/' + totalFiles.toString() + ')\n' + entry.path,
            completedBytes: totalBytes,
            totalBytes: totalBytes,
            percent: 95
          });
        }
      }

      cancelToken.throwIfCancelled();
      const detectedRoot: string | null = storage.findGameRootInsideExtracted(stagingDir);
      if (detectedRoot === null) {
        throw new Error('下载的游戏文件不完整或不是有效的游戏目录');
      }

      try {
        fs.renameSync(detectedRoot, destinationDir);
      } catch (_renameErr) {
        copyDirectoryRecursiveSync(detectedRoot, destinationDir);
      }

      removeRecursiveSync(workDir);
      onProgress({
        message: '安装完成',
        completedBytes: totalBytes,
        totalBytes: totalBytes,
        percent: 100
      });

      const installed: InstalledGameInfo | null = storage.findInstalledByIdOrDir(game.id, targetDirName);
      if (installed === null) {
        throw new Error('安装已完成但刷新游戏列表失败');
      }
      return installed;
    } catch (err) {
      removeRecursiveSync(stagingDir);
      throw err instanceof Error ? err : new Error(String(err));
    }
  }
}
