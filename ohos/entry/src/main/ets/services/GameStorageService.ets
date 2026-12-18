import { common } from '@kit.AbilityKit';
import { fileIo as fs, picker } from '@kit.CoreFileKit';
import { hilog } from '@kit.PerformanceAnalysisKit';
import alicehub, { ExtractResult, LaunchConfig } from 'libalicehub_ohos.so';
import {
  CancelToken,
  CatalogGame,
  EngineLaunchBundle,
  GameEngine,
  InstalledGameInfo,
  InstalledModInfo,
  PerGameSettings,
  TransferProgressCallback
} from '../model/Types';
import {
  baseName,
  calculateDirSizeAsync,
  calculateDirSizeSync,
  copyDirectoryRecursiveAsync,
  copyFileStreamAsync,
  ensureDirSync,
  isDirectoryPath,
  isFilePath,
  joinPath,
  readTextFileSync,
  removeRecursiveAsync,
  removeRecursiveSync,
  sanitizeDirName,
  shouldSkipImportedEntry,
  uriToLocalPath
} from './FileUtil';
import { CatalogService } from './CatalogService';
import { SettingsService } from './SettingsService';

const LOG_DOMAIN: number = 0xA11C;
const LOG_TAG: string = 'GameStorageService';

interface RawModMeta {
  version?: string;
}

export class GameStorageService {
  private static instance: GameStorageService | null = null;
  private dirSizeCache: Map<string, number> = new Map<string, number>();

  public static getInstance(): GameStorageService {
    if (GameStorageService.instance === null) {
      GameStorageService.instance = new GameStorageService();
    }
    return GameStorageService.instance;
  }

  private getContext(): common.UIAbilityContext {
    const ctx: common.UIAbilityContext | undefined =
      AppStorage.get<common.UIAbilityContext>('alicehub_context');
    if (ctx === undefined) {
      throw new Error('应用上下文尚未初始化');
    }
    return ctx;
  }

  public getFilesDir(): string {
    return this.getContext().filesDir;
  }

  public getCacheDir(): string {
    return this.getContext().cacheDir;
  }

  public getGamesRootDir(): string {
    const dir: string = joinPath(this.getFilesDir(), 'games');
    ensureDirSync(dir);
    return dir;
  }

  public getSavesRootDir(): string {
    const dir: string = joinPath(this.getFilesDir(), 'saves');
    ensureDirSync(dir);
    return dir;
  }

  public getSaveDirForGame(gameId: string): string {
    const safeId: string = sanitizeDirName(gameId);
    const dir: string = joinPath(this.getSavesRootDir(), safeId);
    ensureDirSync(dir);
    return dir;
  }

  public detectEngineInDir(gameDir: string): GameEngine | null {
    if (!isDirectoryPath(gameDir)) {
      return null;
    }
    let entries: string[] = [];
    try {
      entries = fs.listFileSync(gameDir);
    } catch (_err) {
      return null;
    }

    let hasSystem4Ain: boolean = false;
    let hasSystem4Ini: boolean = false;
    let hasSystem39: boolean = false;
    let hasSystem35Ald: boolean = false;
    let hasAdiskDat: boolean = false;
    let hasAcgDat: boolean = false;
    let hasAnyDat: boolean = false;

    for (let i = 0; i < entries.length; i++) {
      const name: string = entries[i];
      const full: string = joinPath(gameDir, name);
      if (!isFilePath(full)) {
        continue;
      }
      const lower: string = name.toLowerCase();
      if (lower === 'system39.ain' || lower === 'system39.ini') {
        hasSystem39 = true;
      } else if (lower.endsWith('.ain')) {
        hasSystem4Ain = true;
      } else if (
        lower === 'system40.ini' ||
        lower === 'alicestart.ini' ||
        lower === 'alicestart2.ini' ||
        lower === 'alicestart.chs'
      ) {
        hasSystem4Ini = true;
      } else if (lower.endsWith('sa.ald') || lower === 'adisk.ald' || lower.endsWith('.ald')) {
        hasSystem35Ald = true;
      } else if (lower === 'adisk.dat') {
        hasAdiskDat = true;
        hasAnyDat = true;
      } else if (lower === 'acg.dat') {
        hasAcgDat = true;
        hasAnyDat = true;
      } else if (lower.endsWith('.dat')) {
        hasAnyDat = true;
      }
    }

    if (hasSystem4Ain || hasSystem4Ini) {
      return 'xsystem4';
    }
    if (hasSystem39 || hasSystem35Ald) {
      return 'xsystem35';
    }
    if (hasAdiskDat || (hasAcgDat && hasAnyDat)) {
      return 'system3';
    }
    return null;
  }

  public isValidGameDir(gameDir: string): boolean {
    return this.detectEngineInDir(gameDir) !== null;
  }

  public findGameRootInsideExtracted(stagingDir: string): string | null {
    if (this.isValidGameDir(stagingDir)) {
      return stagingDir;
    }
    // Descend up to 3 levels when archives wrap the game in nested folders
    const queue: string[] = [stagingDir];
    let depth: number = 0;
    while (queue.length > 0 && depth < 3) {
      const levelCount: number = queue.length;
      for (let i = 0; i < levelCount; i++) {
        const cur: string = queue.shift() as string;
        let children: string[] = [];
        try {
          children = fs.listFileSync(cur);
        } catch (_e) {
          continue;
        }
        for (let j = 0; j < children.length; j++) {
          const childName: string = children[j];
          if (shouldSkipImportedEntry(childName) || childName.startsWith('.')) {
            continue;
          }
          const childPath: string = joinPath(cur, childName);
          if (isDirectoryPath(childPath)) {
            if (this.isValidGameDir(childPath)) {
              return childPath;
            }
            queue.push(childPath);
          }
        }
      }
      depth++;
    }
    return null;
  }

  public scanInstalledGames(): InstalledGameInfo[] {
    const gamesRoot: string = this.getGamesRootDir();
    if (!isDirectoryPath(gamesRoot)) {
      return [];
    }
    const catalogSvc: CatalogService = CatalogService.getInstance();
    const result: InstalledGameInfo[] = [];
    let dirNames: string[] = [];
    try {
      dirNames = fs.listFileSync(gamesRoot);
    } catch (_err) {
      return [];
    }

    for (let i = 0; i < dirNames.length; i++) {
      const dirName: string = dirNames[i];
      if (dirName.startsWith('.')) {
        continue;
      }
      const dirPath: string = joinPath(gamesRoot, dirName);
      if (!isDirectoryPath(dirPath)) {
        continue;
      }
      const engine: GameEngine | null = this.detectEngineInDir(dirPath);
      if (engine === null) {
        continue;
      }
      const matchedCatalog: CatalogGame | null = this.matchCatalogGame(dirName, dirPath, catalogSvc);
      const catalogId: string = matchedCatalog !== null ? matchedCatalog.id : '';
      const stableId: string = catalogId.length > 0 && dirName.toLowerCase() === matchedCatalog!.defaultDirName.toLowerCase()
        ? catalogId
        : 'dir:' + dirName;
      const saveDir: string = this.getSaveDirForGame(catalogId.length > 0 && stableId === catalogId ? catalogId : dirName);
      const modMeta: InstalledModInfo | null = this.readModMetadata(dirPath);
      const hasUncensored: boolean = this.hasUncensoredOverlay(dirPath);

      const cachedSize: number | undefined = this.dirSizeCache.get(dirPath);

      result.push({
        id: stableId,
        catalogId: catalogId,
        dirName: dirName,
        dirPath: dirPath,
        saveDir: saveDir,
        engine: engine,
        displayName: matchedCatalog !== null ? catalogSvc.getLocalizedTitle(matchedCatalog) : dirName,
        sizeBytes: cachedSize !== undefined ? cachedSize : 0,
        hasMod: modMeta !== null,
        modVersion: modMeta !== null ? modMeta.version : '',
        hasUncensored: hasUncensored
      });
    }
    return result;
  }

  private matchCatalogGame(dirName: string, dirPath: string, catalogSvc: CatalogService): CatalogGame | null {
    const byDir: CatalogGame | null = catalogSvc.findByDirName(dirName);
    if (byDir !== null) {
      return byDir;
    }
    // Fallback: match by expectedAinName inside directory
    let files: string[] = [];
    try {
      files = fs.listFileSync(dirPath);
    } catch (_e) {
      return null;
    }
    const lowerSet: Set<string> = new Set<string>();
    for (let i = 0; i < files.length; i++) {
      lowerSet.add(files[i].toLowerCase());
    }
    const all: CatalogGame[] = catalogSvc.getAllGames();
    for (let i = 0; i < all.length; i++) {
      const g: CatalogGame = all[i];
      if (g.expectedAinName.length > 0 && lowerSet.has(g.expectedAinName.toLowerCase())) {
        return g;
      }
    }
    return null;
  }

  private readModMetadata(gameDir: string): InstalledModInfo | null {
    const raw: string | null = readTextFileSync(joinPath(gameDir, '.mod_version.json'));
    if (raw === null || raw.length === 0) {
      return null;
    }
    try {
      const parsed: RawModMeta = JSON.parse(raw) as RawModMeta;
      const version: string = parsed.version !== undefined ? parsed.version.trim() : '';
      if (version.length === 0) {
        return null;
      }
      return {
        version: version,
        baseVersion: '',
        fileId: -1,
        baseFileId: -1,
        fileName: '',
        uploadedAt: '',
        source: 'local',
        installedAtMs: 0,
        kind: 'mod',
        group: ''
      };
    } catch (_err) {
      return null;
    }
  }

  private hasUncensoredOverlay(gameDir: string): boolean {
    return isFilePath(joinPath(gameDir, 'AliceHubUncensoredCG.afa')) ||
      isFilePath(joinPath(gameDir, 'AliceHubUncensoredCG.ald')) ||
      isFilePath(joinPath(gameDir, '.uncensored_patch.json'));
  }

  public findInstalledByIdOrDir(gameId: string, dirName?: string): InstalledGameInfo | null {
    const list: InstalledGameInfo[] = this.scanInstalledGames();
    if (dirName !== undefined && dirName.length > 0) {
      for (let i = 0; i < list.length; i++) {
        if (list[i].dirName === dirName) {
          return list[i];
        }
      }
    }
    for (let i = 0; i < list.length; i++) {
      if (list[i].id === gameId || list[i].catalogId === gameId) {
        return list[i];
      }
    }
    return null;
  }

  public allocateUniqueGameDirName(preferredBase: string): string {
    const gamesRoot: string = this.getGamesRootDir();
    const clean: string = sanitizeDirName(preferredBase);
    if (!isDirectoryPath(joinPath(gamesRoot, clean))) {
      return clean;
    }
    for (let i = 2; i <= 99; i++) {
      const candidate: string = clean + '_' + i.toString();
      if (!isDirectoryPath(joinPath(gamesRoot, candidate))) {
        return candidate;
      }
    }
    return clean + '_' + Date.now().toString();
  }

  private isCancelExtractError(errMsg: string | undefined): boolean {
    if (errMsg === undefined || errMsg.length === 0) {
      return false;
    }
    const lower: string = errMsg.toLowerCase();
    return lower.includes('cancel') || errMsg.includes('取消');
  }

  private isNonFallbackExtractError(errMsg: string | undefined): boolean {
    if (errMsg === undefined || errMsg.length === 0) {
      return false;
    }
    const lower: string = errMsg.toLowerCase();
    return lower.includes('encrypted') || lower.includes('insufficient storage');
  }

  public async importLocalArchive(
    preferredDirName?: string,
    onProgress?: TransferProgressCallback,
    cancelToken?: CancelToken
  ): Promise<InstalledGameInfo | null> {
    if (cancelToken !== undefined) {
      cancelToken.throwIfCancelled();
    }
    const ctx: common.UIAbilityContext = this.getContext();
    const docPicker: picker.DocumentViewPicker = new picker.DocumentViewPicker(ctx);
    const opt: picker.DocumentSelectOptions = new picker.DocumentSelectOptions();
    opt.maxSelectNumber = 1;
    opt.selectMode = picker.DocumentSelectMode.FILE;
    opt.fileSuffixFilters = ['.zip', '.7z', '.rar', '.tar', '.gz', '.tgz', '.xz', '.iso'];
    const uris: string[] = await docPicker.select(opt);
    if (uris.length === 0) {
      return null;
    }
    if (cancelToken !== undefined) {
      cancelToken.throwIfCancelled();
    }

    const pickedUri: string = uris[0];
    const pickedFileName: string = baseName(decodeURIComponent(uriToLocalPath(pickedUri)));
    const tempBase: string = joinPath(this.getCacheDir(), 'import_archive_' + Date.now().toString());
    const tempArchive: string = joinPath(tempBase, pickedFileName.length > 0 ? pickedFileName : 'game_archive.zip');
    const stagingDir: string = joinPath(tempBase, 'extracted');
    ensureDirSync(stagingDir);

    const cancelNativeExtract = (): void => {
      try {
        alicehub.cancelArchiveExtract();
      } catch (_e) {
        // Ignore
      }
    };
    if (cancelToken !== undefined) {
      cancelToken.onCancel(cancelNativeExtract);
    }

    try {
      let totalArchiveBytes: number = 0;
      let res: ExtractResult | null = null;
      let pickedFile: fs.File | null = null;

      // Primary path: open the picked URI read-only and extract directly from its FD
      // (avoids copying multi-GB archives into cache, saving ~3x temp space and ~50% time).
      try {
        if (onProgress !== undefined) {
          onProgress({ message: '正在打开压缩包: ' + pickedFileName, completedBytes: 0, totalBytes: 0, percent: 8 });
        }
        pickedFile = await fs.open(pickedUri, fs.OpenMode.READ_ONLY);
        try {
          const st: fs.Stat = await fs.stat(pickedFile.fd);
          if (st.size > 0) {
            totalArchiveBytes = st.size;
          }
        } catch (_statErr) {
          // Optional size hint for progress display
        }

        if (cancelToken !== undefined) {
          cancelToken.throwIfCancelled();
        }
        if (onProgress !== undefined) {
          onProgress({
            message: '正在直接解压游戏文件…',
            completedBytes: 0,
            totalBytes: totalArchiveBytes,
            percent: 12
          });
        }
        res = await alicehub.extractArchiveFd(
          pickedFile.fd,
          stagingDir,
          (filesDone: number, bytesDone: number, currentEntry: string) => {
            if (onProgress !== undefined) {
              const label: string = currentEntry.length > 0 ? currentEntry : pickedFileName;
              let pct: number = 55;
              if (totalArchiveBytes > 0) {
                const ratio: number = Math.min(1, bytesDone / Math.max(1, totalArchiveBytes));
                pct = Math.min(88, Math.max(12, Math.round(12 + ratio * 76)));
              }
              onProgress({
                message: '已解压 ' + filesDone.toString() + ' 个文件: ' + label,
                completedBytes: bytesDone,
                totalBytes: totalArchiveBytes,
                percent: pct
              });
            }
          }
        );
      } catch (fdErr) {
        if (cancelToken !== undefined && cancelToken.isCancelled()) {
          throw new Error('操作已取消');
        }
        const msg: string = fdErr instanceof Error ? fdErr.message : String(fdErr);
        hilog.warn(LOG_DOMAIN, LOG_TAG, 'Direct FD open/extract failed, falling back to temp copy: %{public}s', msg);
        res = null;
      } finally {
        if (pickedFile !== null) {
          try {
            await fs.close(pickedFile.fd);
          } catch (_closeErr) {
            // Ignore
          }
          pickedFile = null;
        }
      }

      if (cancelToken !== undefined && cancelToken.isCancelled()) {
        throw new Error('操作已取消');
      }
      if (res !== null && !res.ok) {
        if (this.isCancelExtractError(res.error)) {
          throw new Error('操作已取消');
        }
        if (this.isNonFallbackExtractError(res.error)) {
          throw new Error(res.error !== undefined && res.error.length > 0 ? res.error : '压缩包解压失败');
        }
      }

      // Fallback path: only copy to temporary cache and extract by path if direct FD extraction failed.
      if (res === null || !res.ok) {
        const fdErrMsg: string = res !== null && res.error !== undefined ? res.error : 'FD extraction unavailable';
        hilog.warn(LOG_DOMAIN, LOG_TAG, 'Falling back to copy-then-extract after FD failure: %{public}s', fdErrMsg);
        await removeRecursiveAsync(stagingDir);
        ensureDirSync(stagingDir);

        if (onProgress !== undefined) {
          onProgress({ message: '正在读取压缩包: ' + pickedFileName, completedBytes: 0, totalBytes: totalArchiveBytes, percent: 10 });
        }
        await copyFileStreamAsync(
          pickedUri,
          tempArchive,
          (copiedBytes: number) => {
            if (onProgress !== undefined) {
              let copyPct: number = 20;
              if (totalArchiveBytes > 0) {
                const ratio: number = Math.min(1, copiedBytes / Math.max(1, totalArchiveBytes));
                copyPct = Math.min(35, Math.max(10, Math.round(10 + ratio * 25)));
              }
              onProgress({
                message: '正在读取压缩包: ' + pickedFileName,
                completedBytes: copiedBytes,
                totalBytes: totalArchiveBytes,
                percent: copyPct
              });
            }
          },
          cancelToken
        );

        if (cancelToken !== undefined) {
          cancelToken.throwIfCancelled();
        }
        if (onProgress !== undefined) {
          onProgress({ message: '正在解压游戏文件…', completedBytes: 0, totalBytes: totalArchiveBytes, percent: 38 });
        }
        res = await alicehub.extractArchive(
          tempArchive,
          stagingDir,
          (filesDone: number, bytesDone: number, currentEntry: string) => {
            if (onProgress !== undefined) {
              const label: string = currentEntry.length > 0 ? currentEntry : pickedFileName;
              onProgress({
                message: '已解压 ' + filesDone.toString() + ' 个文件: ' + label,
                completedBytes: bytesDone,
                totalBytes: totalArchiveBytes,
                percent: 65
              });
            }
          }
        );
      }

      if (cancelToken !== undefined && cancelToken.isCancelled()) {
        throw new Error('操作已取消');
      }
      if (res === null || !res.ok) {
        if (res !== null && this.isCancelExtractError(res.error)) {
          throw new Error('操作已取消');
        }
        throw new Error(res !== null && res.error !== undefined && res.error.length > 0 ? res.error : '压缩包解压失败');
      }

      const detectedRoot: string | null = this.findGameRootInsideExtracted(stagingDir);
      if (detectedRoot === null) {
        throw new Error('压缩包中未检测到有效的 System 3 / System 3.5 / System 4 游戏文件');
      }

      if (cancelToken !== undefined) {
        cancelToken.throwIfCancelled();
      }

      const archiveStem: string = pickedFileName.replace(/\.(tar\.gz|tar\.xz|zip|7z|rar|tar|tgz|iso)$/i, '');
      const desiredBase: string = preferredDirName !== undefined && preferredDirName.length > 0
        ? preferredDirName
        : (detectedRoot !== stagingDir ? baseName(detectedRoot) : archiveStem);
      const finalDirName: string = this.allocateUniqueGameDirName(desiredBase);
      const finalDirPath: string = joinPath(this.getGamesRootDir(), finalDirName);

      if (onProgress !== undefined) {
        onProgress({ message: '正在完成安装: ' + finalDirName, completedBytes: 0, totalBytes: 0, percent: 92 });
      }
      try {
        fs.renameSync(detectedRoot, finalDirPath);
      } catch (_renameErr) {
        await copyDirectoryRecursiveAsync(detectedRoot, finalDirPath, undefined, cancelToken);
      }
      this.invalidateDirSizeCache(finalDirPath);

      if (onProgress !== undefined) {
        onProgress({ message: '导入完成', completedBytes: 1, totalBytes: 1, percent: 100 });
      }
      const info: InstalledGameInfo | null = this.findInstalledByIdOrDir('', finalDirName);
      if (info === null) {
        throw new Error('游戏导入完成但未能识别目录');
      }
      return info;
    } finally {
      if (cancelToken !== undefined) {
        cancelToken.removeOnCancel(cancelNativeExtract);
      }
      await removeRecursiveAsync(tempBase);
    }
  }

  public async importLocalFolder(
    preferredDirName?: string,
    onProgress?: TransferProgressCallback,
    cancelToken?: CancelToken
  ): Promise<InstalledGameInfo | null> {
    if (cancelToken !== undefined) {
      cancelToken.throwIfCancelled();
    }
    const ctx: common.UIAbilityContext = this.getContext();
    const docPicker: picker.DocumentViewPicker = new picker.DocumentViewPicker(ctx);
    const opt: picker.DocumentSelectOptions = new picker.DocumentSelectOptions();
    opt.maxSelectNumber = 1;
    opt.selectMode = picker.DocumentSelectMode.FOLDER;
    const uris: string[] = await docPicker.select(opt);
    if (uris.length === 0) {
      return null;
    }
    if (cancelToken !== undefined) {
      cancelToken.throwIfCancelled();
    }

    const srcPath: string = uriToLocalPath(uris[0]);
    if (!isDirectoryPath(srcPath)) {
      throw new Error('无法读取所选文件夹，请改用压缩包导入');
    }
    const detectedSrc: string | null = this.findGameRootInsideExtracted(srcPath);
    if (detectedSrc === null) {
      throw new Error('所选文件夹不是有效的 System 3 / System 3.5 / System 4 游戏目录');
    }

    const desiredBase: string = preferredDirName !== undefined && preferredDirName.length > 0
      ? preferredDirName
      : baseName(detectedSrc);
    const finalDirName: string = this.allocateUniqueGameDirName(desiredBase);
    const finalDirPath: string = joinPath(this.getGamesRootDir(), finalDirName);

    try {
      await copyDirectoryRecursiveAsync(
        detectedSrc,
        finalDirPath,
        (relPath: string, totalBytes: number) => {
          if (onProgress !== undefined) {
            onProgress({
              message: '正在复制: ' + relPath,
              completedBytes: totalBytes,
              totalBytes: 0,
              percent: 50
            });
          }
        },
        cancelToken
      );
      this.invalidateDirSizeCache(finalDirPath);
      if (onProgress !== undefined) {
        onProgress({ message: '文件夹导入完成', completedBytes: 1, totalBytes: 1, percent: 100 });
      }
      const info: InstalledGameInfo | null = this.findInstalledByIdOrDir('', finalDirName);
      if (info === null) {
        throw new Error('导入后未检测到有效游戏文件');
      }
      return info;
    } catch (err) {
      await removeRecursiveAsync(finalDirPath);
      throw err instanceof Error ? err : new Error(String(err));
    }
  }

  public invalidateDirSizeCache(dirPath?: string): void {
    if (dirPath !== undefined && dirPath.length > 0) {
      this.dirSizeCache.delete(dirPath);
    } else {
      this.dirSizeCache.clear();
    }
  }

  public async getGameSizeBytesAsync(dirPath: string, forceRefresh: boolean = false): Promise<number> {
    if (!forceRefresh) {
      const cached: number | undefined = this.dirSizeCache.get(dirPath);
      if (cached !== undefined) {
        return cached;
      }
    }
    const computed: number = await calculateDirSizeAsync(dirPath);
    this.dirSizeCache.set(dirPath, computed);
    return computed;
  }

  public deleteInstalledGame(game: InstalledGameInfo, deleteSaves: boolean): void {
    hilog.info(LOG_DOMAIN, LOG_TAG, 'Deleting game %{public}s (deleteSaves=%{public}s)', game.dirPath, deleteSaves ? 'true' : 'false');
    this.dirSizeCache.delete(game.dirPath);
    removeRecursiveSync(game.dirPath);
    if (deleteSaves) {
      removeRecursiveSync(game.saveDir);
    }
  }

  public async deleteInstalledGameAsync(game: InstalledGameInfo, deleteSaves: boolean): Promise<void> {
    hilog.info(LOG_DOMAIN, LOG_TAG, 'Deleting game async %{public}s (deleteSaves=%{public}s)', game.dirPath, deleteSaves ? 'true' : 'false');
    this.dirSizeCache.delete(game.dirPath);
    await removeRecursiveAsync(game.dirPath);
    if (deleteSaves) {
      await removeRecursiveAsync(game.saveDir);
    }
  }

  public getTotalGamesSizeBytes(): number {
    return calculateDirSizeSync(this.getGamesRootDir());
  }

  public async getTotalGamesSizeBytesAsync(): Promise<number> {
    return await calculateDirSizeAsync(this.getGamesRootDir());
  }

  public getTotalSavesSizeBytes(): number {
    return calculateDirSizeSync(this.getSavesRootDir());
  }

  public async getTotalSavesSizeBytesAsync(): Promise<number> {
    return await calculateDirSizeAsync(this.getSavesRootDir());
  }

  private resolveSystem4Target(gameDir: string): string {
    const iniPriority: string[] = [
      'alicestart.chs',
      'alicestart2.ini',
      'alicestart.ini',
      'system40.ini'
    ];
    try {
      const files: string[] = fs.listFileSync(gameDir);
      const lowerToActual: Map<string, string> = new Map<string, string>();
      let fallbackAin: string = '';
      for (let i = 0; i < files.length; i++) {
        const entry: string = files[i];
        const full: string = joinPath(gameDir, entry);
        if (!isFilePath(full)) {
          continue;
        }
        const lower: string = entry.toLowerCase();
        if (!lowerToActual.has(lower)) {
          lowerToActual.set(lower, entry);
        }
        if (fallbackAin.length === 0 && lower.endsWith('.ain') && lower !== 'system39.ain') {
          fallbackAin = full;
        }
      }
      for (let i = 0; i < iniPriority.length; i++) {
        const matched: string | undefined = lowerToActual.get(iniPriority[i]);
        if (matched !== undefined) {
          return joinPath(gameDir, matched);
        }
      }
      if (fallbackAin.length > 0) {
        return fallbackAin;
      }
    } catch (_e) {
      // Fall back to directory
    }
    return gameDir;
  }

  private normalizeDirPath(path: string): string {
    let normalized: string = path.trim().replace(/\\/g, '/').replace(/\/+/g, '/');
    while (normalized.length > 1 && normalized.endsWith('/')) {
      normalized = normalized.substring(0, normalized.length - 1);
    }
    return normalized;
  }

  private resolveInstalledGameForLaunch(gameId: string, gameDir: string): InstalledGameInfo | null {
    const list: InstalledGameInfo[] = this.scanInstalledGames();
    const normTarget: string = this.normalizeDirPath(gameDir);
    if (normTarget.length > 0) {
      for (let i = 0; i < list.length; i++) {
        if (this.normalizeDirPath(list[i].dirPath) === normTarget) {
          return list[i];
        }
      }
      const folderName: string = baseName(normTarget);
      if (folderName.length > 0) {
        for (let i = 0; i < list.length; i++) {
          if (list[i].dirName === folderName) {
            return list[i];
          }
        }
      }
    }
    if (gameId.length > 0) {
      for (let i = 0; i < list.length; i++) {
        if (list[i].id === gameId || list[i].catalogId === gameId) {
          return list[i];
        }
      }
    }
    return null;
  }

  public buildLaunchConfig(gameId: string, gameDir: string): EngineLaunchBundle {
    const engine: GameEngine = this.detectEngineInDir(gameDir) ?? 'xsystem4';
    const inst: InstalledGameInfo | null = this.resolveInstalledGameForLaunch(gameId, gameDir);
    const saveDir: string = inst !== null ? inst.saveDir : this.getSaveDirForGame(gameId);
    ensureDirSync(saveDir);

    const perGame: PerGameSettings = SettingsService.getInstance().getPerGameSettings(gameId);
    const env: Record<string, string> = {};

    // Upscaler environment variables
    env['ALICEHUB_UPSCALER'] = perGame.upscaler.mode;
    env['ALICEHUB_UPSCALER_STRENGTH'] = perGame.upscaler.strength.toString();
    env['ALICEHUB_UPSCALER_VIBRANCE'] = perGame.upscaler.vibrance.toString();
    env['ALICEHUB_UPSCALER_GAMMA'] = perGame.upscaler.gamma.toString();

    // Crash log
    env['XSYSTEM4_CRASH_LOG_PATH'] = joinPath(this.getCacheDir(), 'crash.log');

    if (perGame.aiTranslateEnabled) {
      env['XSYSTEM4_AI_INJECT_FONTS'] = '1';
    }

    const args: string[] = [];
    if (engine === 'system3') {
      args.push('-gamedir', gameDir, '-savedir', saveDir);
    } else if (engine === 'xsystem35') {
      env['XSYS35_FONT_SCALE'] = perGame.fontScale.toString();
      args.push('-gamedir', gameDir, '-savedir', saveDir);
      const isSys39: boolean =
        isFilePath(joinPath(gameDir, 'System39.ini')) || isFilePath(joinPath(gameDir, 'System39.ain'));
      if (isSys39) {
        args.push('-saveformat', 'system39');
      }
      if (perGame.fontPath.length > 0 && isFilePath(perGame.fontPath)) {
        args.push('-ttfont_gothic', perGame.fontPath, '-ttfont_mincho', perGame.fontPath);
      }
      if (perGame.encoding !== 'auto') {
        args.push('-encoding', perGame.encoding);
      }
    } else {
      // xsystem4
      args.push('--save-folder', saveDir, '--save-format=rsm');
      if (perGame.fontPath.length > 0 && isFilePath(perGame.fontPath)) {
        args.push('--font-gothic', perGame.fontPath, '--font-mincho', perGame.fontPath);
      }
      if (perGame.encoding !== 'auto') {
        args.push('--encoding', perGame.encoding);
      }
      args.push(this.resolveSystem4Target(gameDir));
    }

    const launchConfig: LaunchConfig = {
      engine: engine,
      args: args,
      env: env,
      workDir: gameDir
    };

    return {
      launchConfig: launchConfig,
      saveDir: saveDir,
      engine: engine
    };
  }
}
