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
  computeFileSha256Async,
  copyDirectoryRecursiveAsync,
  copyFileStreamAsync,
  encodePathSegments,
  ensureDirSync,
  isFilePath,
  isSafeRelativePath,
  isValidSha256Hex,
  joinPath,
  parentDir,
  removeRecursiveAsync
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
    await storage.ensurePublicStorageReady(false);
    cancelToken.throwIfCancelled();
    const gamesRoot: string = storage.getGamesRootDir();
    const targetDirName: string = storage.allocateUniqueGameDirName(manifest.baseName);
    const destinationDir: string = joinPath(gamesRoot, targetDirName);
    const workDir: string = joinPath(gamesRoot, '.online-game-' + game.id);
    const cacheDir: string = joinPath(workDir, 'cache');
    const stagingDir: string = joinPath(workDir, 'staging');

    ensureDirSync(cacheDir);
    await removeRecursiveAsync(stagingDir);
    ensureDirSync(stagingDir);

    const baseUrl: string = this.resolveBaseCdnUrl(game);
    const totalBytes: number = manifest.totalBytes;
    const totalFiles: number = manifest.files.length;
    const downloadedPaths: string[] = [];
    const fileProgress: number[] = [];
    for (let i = 0; i < totalFiles; i++) {
      downloadedPaths.push('');
      fileProgress.push(0);
    }

    const configuredConcurrency: number = SettingsService.getInstance().getGlobalSettings().downloadConcurrency;
    const workerCount: number = Math.max(1, Math.min(4, Math.min(totalFiles, configuredConcurrency)));
    let nextIdx: number = 0;
    let completedFiles: number = 0;
    let lastEmitMs: number = 0;
    let firstErrorMsg: string = '';

    const sumDownloadedBytes = (): number => {
      let sum: number = 0;
      for (let k = 0; k < fileProgress.length; k++) {
        sum += fileProgress[k];
      }
      return Math.min(totalBytes, sum);
    };

    const emitPhase1Progress = (message: string, force: boolean): void => {
      const now: number = Date.now();
      if (!force && now - lastEmitMs < 80) {
        return;
      }
      lastEmitMs = now;
      const curTotal: number = sumDownloadedBytes();
      const pct: number = totalBytes > 0 ? Math.min(90, Math.round((curTotal / totalBytes) * 90)) : 0;
      onProgress({
        message: message,
        completedBytes: curTotal,
        totalBytes: totalBytes,
        percent: pct
      });
    };

    try {
      // Phase 1: Bounded concurrent download & async SHA-256 verification (1..4 workers)
      const phaseCancel: CancelToken = new CancelToken();
      const forwardCancel = (): void => {
        phaseCancel.cancel();
      };
      cancelToken.onCancel(forwardCancel);

      const runWorker = async (): Promise<void> => {
        while (true) {
          if (firstErrorMsg.length > 0 || phaseCancel.isCancelled()) {
            break;
          }
          const idx: number = nextIdx;
          if (idx >= totalFiles) {
            break;
          }
          nextIdx++;

          const entry: OnlineManifestEntry = manifest.files[idx];
          const cacheFileName: string = entry.sha256.substring(0, 16) + '_' + idx.toString() + '.bin';
          const cacheFilePath: string = joinPath(cacheDir, cacheFileName);

          try {
            let cacheValid: boolean = false;
            if (isFilePath(cacheFilePath)) {
              try {
                const st: fs.Stat = await fs.stat(cacheFilePath);
                if (st.size === entry.size) {
                  emitPhase1Progress(
                    '正在校验缓存 (' + (completedFiles + 1).toString() + '/' + totalFiles.toString() + ')\n' + entry.path,
                    true
                  );
                  const actualSha: string = await computeFileSha256Async(cacheFilePath, phaseCancel);
                  if (actualSha === entry.sha256) {
                    cacheValid = true;
                  }
                }
              } catch (cacheErr) {
                if (phaseCancel.isCancelled()) {
                  throw cacheErr instanceof Error ? cacheErr : new Error(String(cacheErr));
                }
                cacheValid = false;
              }
            }

            if (!cacheValid) {
              const fileUrl: string = baseUrl + '/files/' + encodePathSegments(entry.key);
              await downloadFileToPath(
                fileUrl,
                cacheFilePath,
                entry.size,
                entry.sha256,
                (received: number, _fileTotal: number) => {
                  fileProgress[idx] = Math.min(entry.size, received);
                  emitPhase1Progress(
                    '正在下载 (' + Math.min(totalFiles, completedFiles + 1).toString() + '/' + totalFiles.toString() + ')\n' + entry.path,
                    false
                  );
                },
                phaseCancel
              );
            }

            fileProgress[idx] = entry.size;
            downloadedPaths[idx] = cacheFilePath;
            completedFiles++;
            emitPhase1Progress(
              '已就绪 (' + completedFiles.toString() + '/' + totalFiles.toString() + ')\n' + entry.path,
              true
            );
          } catch (workerErr) {
            if (firstErrorMsg.length === 0) {
              firstErrorMsg = workerErr instanceof Error ? workerErr.message : String(workerErr);
              if (firstErrorMsg.length === 0) {
                firstErrorMsg = '在线安装下载失败';
              }
              phaseCancel.cancel();
            }
            break;
          }
        }
      };

      try {
        const workers: Promise<void>[] = [];
        for (let w = 0; w < workerCount; w++) {
          workers.push(runWorker());
        }
        await Promise.all(workers);
      } finally {
        cancelToken.removeOnCancel(forwardCancel);
      }

      cancelToken.throwIfCancelled();
      if (firstErrorMsg.length > 0) {
        throw new Error(firstErrorMsg);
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
          const abortExtract = (): void => {
            alicehub.cancelArchiveExtraction();
          };
          cancelToken.onCancel(abortExtract);
          let res: ExtractResult;
          try {
            res = await alicehub.extractArchive(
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
          } finally {
            cancelToken.removeOnCancel(abortExtract);
          }
          cancelToken.throwIfCancelled();
          if (!res.ok) {
            throw new Error(res.error !== undefined && res.error.length > 0 ? res.error : '解压安装包失败');
          }
        } else {
          const destFile: string = joinPath(stagingDir, entry.path);
          ensureDirSync(parentDir(destFile));
          await copyFileStreamAsync(srcFile, destFile, undefined, cancelToken);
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
        await copyDirectoryRecursiveAsync(detectedRoot, destinationDir, undefined, cancelToken);
      }
      storage.invalidateDirSizeCache(destinationDir);

      await removeRecursiveAsync(workDir);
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
      await removeRecursiveAsync(stagingDir);
      throw err instanceof Error ? err : new Error(String(err));
    }
  }
}
