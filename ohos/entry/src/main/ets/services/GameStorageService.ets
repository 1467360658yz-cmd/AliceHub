import { common } from '@kit.AbilityKit';
import { fileIo as fs, picker } from '@kit.CoreFileKit';
import { hilog } from '@kit.PerformanceAnalysisKit';
import alicehub, { ExtractResult, LaunchConfig } from 'libalicehub_ohos.so';
import {
  CancelToken,
  CatalogGame,
  EngineLaunchBundle,
  FontAdjustmentEntry,
  GameEngine,
  GlobalSettings,
  InstalledGameInfo,
  InstalledModInfo,
  PerGameSettings,
  StorageLocationStatus,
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
  pathExists,
  readTextFileSync,
  removeRecursiveAsync,
  removeRecursiveSync,
  sanitizeDirName,
  shouldSkipImportedEntry,
  uriToLocalPath
} from './FileUtil';
import { moveManagedStorage, StorageMoveProgress, StorageMoveResult } from './ManualStorageMigration';
import { CatalogService } from './CatalogService';
import { SettingsService } from './SettingsService';

const LOG_DOMAIN: number = 0xA11C;
const LOG_TAG: string = 'GameStorageService';
const GAMES_SUBDIR: string = 'games';
const SAVES_SUBDIR: string = 'saves';
const SCREENSHOTS_SUBDIR: string = 'screenshots';
const DEFAULT_BUNDLE_NAME: string = 'io.github.alicehub';

interface RawModMeta {
  version?: string;
}

interface FileTreeStats {
  fileCount: number;
  totalBytes: number;
}

export class GameStorageService {
  private static instance: GameStorageService | null = null;
  private dirSizeCache: Map<string, number> = new Map<string, number>();
  private activePublicRootPath: string = '';
  private publicRootVerified: boolean = false;
  private warmProbeAttempted: boolean = false;
  private lastPublicStorageError: string = '';
  private publicStorageInitPromise: Promise<boolean> | null = null;
  private savesMigrationPromise: Promise<boolean> | null = null;
  private manualMigration: Promise<StorageMoveResult> | null = null;
  private activeGameSessions: number = 0;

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

  public getAppBundleName(): string {
    try {
      const ctx: common.UIAbilityContext = this.getContext();
      const name: string = ctx.applicationInfo !== undefined && ctx.applicationInfo.name !== undefined
        ? ctx.applicationInfo.name.trim()
        : '';
      if (name.length > 0) {
        return name;
      }
    } catch (_err) {
      // Fallback below
    }
    return DEFAULT_BUNDLE_NAME;
  }

  public getExpectedPublicDisplayPath(): string {
    const publicRoot: string = this.getActivePublicRootDir();
    if (publicRoot.length > 0) {
      return this.formatFriendlyPublicPath(publicRoot);
    }
    const savedPath: string = SettingsService.getInstance().getGlobalSettings().publicStorageDirPath;
    if (savedPath.length > 0) {
      return this.formatFriendlyPublicPath(savedPath);
    }
    return '我的手机/Download/' + this.getAppBundleName();
  }

  private formatFriendlyPublicPath(rawPath: string): string {
    const clean: string = this.normalizeDirPath(rawPath);
    const marker: string = '/Download/';
    const idx: number = clean.indexOf(marker);
    if (idx >= 0) {
      return '我的手机' + clean.substring(idx);
    }
    const tail: string = baseName(clean);
    if (tail.length > 0) {
      return '我的手机/Download/' + tail;
    }
    return '我的手机/Download/' + this.getAppBundleName();
  }

  public getPrivateGamesRootDir(): string {
    return joinPath(this.getFilesDir(), GAMES_SUBDIR);
  }

  public getPrivateSavesRootDir(): string {
    return joinPath(this.getFilesDir(), SAVES_SUBDIR);
  }

  private verifyPublicRootWritableSync(rawRootPath: string): boolean {
    const cleanRoot: string = this.normalizeDirPath(rawRootPath);
    if (cleanRoot.length === 0) {
      return false;
    }
    const privateFiles: string = this.normalizeDirPath(this.getFilesDir());
    if (cleanRoot === privateFiles) {
      return false;
    }
    try {
      if (!isDirectoryPath(cleanRoot)) {
        return false;
      }
      const gamesDir: string = joinPath(cleanRoot, GAMES_SUBDIR);
      const savesDir: string = joinPath(cleanRoot, SAVES_SUBDIR);
      ensureDirSync(gamesDir);
      ensureDirSync(savesDir);
      if (!isDirectoryPath(gamesDir) || !isDirectoryPath(savesDir)) {
        return false;
      }
      const gamesNativeOk: boolean = alicehub.probeNativeDirAccess(gamesDir);
      const savesNativeOk: boolean = alicehub.probeNativeDirAccess(savesDir);
      return gamesNativeOk && savesNativeOk;
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      hilog.warn(LOG_DOMAIN, LOG_TAG, 'verifyPublicRootWritableSync failed for %{public}s: %{public}s', cleanRoot, msg);
      return false;
    }
  }

  private tryWarmVerifyCachedPublicRootSync(): void {
    if (this.warmProbeAttempted) {
      return;
    }
    this.warmProbeAttempted = true;
    const gs: GlobalSettings = SettingsService.getInstance().getGlobalSettings();
    if (!gs.prefersPublicStorage || gs.publicStorageDirPath.length === 0) {
      return;
    }
    const candidate: string = this.normalizeDirPath(gs.publicStorageDirPath);
    if (this.verifyPublicRootWritableSync(candidate)) {
      this.activePublicRootPath = candidate;
      this.publicRootVerified = true;
      this.lastPublicStorageError = '';
    }
  }

  public getActivePublicRootDir(): string {
    const gs: GlobalSettings = SettingsService.getInstance().getGlobalSettings();
    if (!gs.prefersPublicStorage) {
      return '';
    }
    if (!this.publicRootVerified) {
      this.tryWarmVerifyCachedPublicRootSync();
    }
    if (this.publicRootVerified && this.activePublicRootPath.length > 0 && isDirectoryPath(this.activePublicRootPath)) {
      return this.activePublicRootPath;
    }
    return '';
  }

  public getPublicGamesRootDir(): string {
    const root: string = this.getActivePublicRootDir();
    if (root.length === 0) {
      return '';
    }
    const gamesDir: string = joinPath(root, GAMES_SUBDIR);
    return isDirectoryPath(gamesDir) ? gamesDir : '';
  }

  public getPublicSavesRootDir(): string {
    const root: string = this.getActivePublicRootDir();
    if (root.length === 0) {
      return '';
    }
    const savesDir: string = joinPath(root, SAVES_SUBDIR);
    if (!isDirectoryPath(savesDir)) {
      try {
        ensureDirSync(savesDir);
      } catch (_err) {
        return '';
      }
    }
    return isDirectoryPath(savesDir) ? savesDir : '';
  }

  public getStorageModeStatus(): StorageLocationStatus {
    const gs: GlobalSettings = SettingsService.getInstance().getGlobalSettings();
    if (!gs.prefersPublicStorage) {
      return 'private';
    }
    return this.getActivePublicRootDir().length > 0 ? 'public' : 'pending';
  }

  public getActiveDisplayPath(): string {
    const status: StorageLocationStatus = this.getStorageModeStatus();
    if (status === 'public') {
      return this.getExpectedPublicDisplayPath();
    }
    if (status === 'pending') {
      return '待授权 · ' + this.getExpectedPublicDisplayPath();
    }
    return '应用专属目录';
  }

  public getLastPublicStorageError(): string {
    return this.lastPublicStorageError;
  }

  public beginGameSession(): void {
    this.activeGameSessions += 1;
  }

  public endGameSession(): void {
    if (this.activeGameSessions > 0) {
      this.activeGameSessions -= 1;
    }
  }

  public isGameSessionActive(): boolean {
    if (this.activeGameSessions > 0) {
      return true;
    }
    try {
      return alicehub.isGameRunning();
    } catch (_err) {
      return false;
    }
  }

  public isStoragePreparationInFlight(): boolean {
    return this.manualMigration !== null || this.publicStorageInitPromise !== null || this.savesMigrationPromise !== null;
  }

  public async waitForPendingStorageReady(): Promise<void> {
    while (this.isStoragePreparationInFlight()) {
      const move: Promise<StorageMoveResult> | null = this.manualMigration;
      if (move !== null) {
        try {
          await move;
        } catch (_err) {
          // The settings page reports the failure. The previous location remains usable.
        }
      }
      const initTask: Promise<boolean> | null = this.publicStorageInitPromise;
      if (initTask !== null) {
        try {
          await initTask;
        } catch (_err) {
          // Ignore; caller falls back to currently active root
        }
      }
      const migTask: Promise<boolean> | null = this.savesMigrationPromise;
      if (migTask !== null) {
        try {
          await migTask;
        } catch (_err) {
          // Ignore; retained legacy saves remain readable
        }
      }
    }
  }

  public async ensurePublicStorageReady(forceReauthorize: boolean = false): Promise<boolean> {
    if (this.manualMigration !== null) {
      await this.waitForPendingStorageReady();
      return this.getActivePublicRootDir().length > 0;
    }
    const gs: GlobalSettings = SettingsService.getInstance().getGlobalSettings();
    if (!gs.prefersPublicStorage) {
      this.publicRootVerified = false;
      this.activePublicRootPath = '';
      this.lastPublicStorageError = '';
      return false;
    }
    if (this.publicStorageInitPromise !== null) {
      const inFlightOk: boolean = await this.publicStorageInitPromise;
      if (inFlightOk || !forceReauthorize) {
        return inFlightOk;
      }
    }
    const task: Promise<boolean> = this.ensurePublicStorageReadyInternal(forceReauthorize);
    this.publicStorageInitPromise = task;
    try {
      return await task;
    } finally {
      if (this.publicStorageInitPromise === task) {
        this.publicStorageInitPromise = null;
      }
    }
  }

  private async ensurePublicStorageReadyInternal(forceReauthorize: boolean, manual: boolean = false): Promise<boolean> {
    const settingsSvc: SettingsService = SettingsService.getInstance();
    const gs: GlobalSettings = settingsSvc.getGlobalSettings();
    if (!manual && !gs.prefersPublicStorage) {
      this.publicRootVerified = false;
      this.activePublicRootPath = '';
      this.lastPublicStorageError = '';
      return false;
    }

    // Fast path: already verified during this session
    if (!manual && !forceReauthorize && this.publicRootVerified && this.activePublicRootPath.length > 0) {
      if (isDirectoryPath(this.activePublicRootPath)) {
        await this.migrateLegacySavesIfNeededAsync(this.activePublicRootPath);
        return true;
      }
      this.publicRootVerified = false;
      this.activePublicRootPath = '';
    }

    // Warm path: previously saved Download/<bundleName> path is still writable without picker call
    if (!forceReauthorize && gs.publicStorageDirPath.length > 0) {
      const cachedRoot: string = this.normalizeDirPath(gs.publicStorageDirPath);
      if (this.verifyPublicRootWritableSync(cachedRoot)) {
        this.activePublicRootPath = cachedRoot;
        this.publicRootVerified = true;
        this.warmProbeAttempted = true;
        this.lastPublicStorageError = '';
        if (!manual) {
          await this.migrateLegacySavesIfNeededAsync(cachedRoot);
        }
        return true;
      }
    }

    // Acquire/reactivate Download/<bundleName> via DocumentPickerMode.DOWNLOAD (no ACL needed)
    try {
      const ctx: common.UIAbilityContext = this.getContext();
      const docPicker: picker.DocumentViewPicker = new picker.DocumentViewPicker(ctx);
      const opt: picker.DocumentSaveOptions = new picker.DocumentSaveOptions();
      opt.pickerMode = picker.DocumentPickerMode.DOWNLOAD;
      const uris: string[] = await docPicker.save(opt);
      if (uris.length === 0 || uris[0].trim().length === 0) {
        this.publicRootVerified = false;
        this.activePublicRootPath = '';
        this.lastPublicStorageError = '未获取到公共下载目录授权，已暂用应用专属目录';
        return false;
      }

      const dirUri: string = uris[0].trim();
      const resolvedPath: string = this.normalizeDirPath(uriToLocalPath(dirUri));
      if (!this.verifyPublicRootWritableSync(resolvedPath)) {
        this.publicRootVerified = false;
        this.activePublicRootPath = '';
        this.lastPublicStorageError = '当前系统版本不支持原生引擎直接读写公共下载目录，已回退到应用专属目录';
        hilog.warn(LOG_DOMAIN, LOG_TAG, 'Public Download dir failed native POSIX probe: %{public}s', resolvedPath);
        return false;
      }

      this.activePublicRootPath = resolvedPath;
      this.publicRootVerified = true;
      this.warmProbeAttempted = true;
      this.lastPublicStorageError = '';
      settingsSvc.setPublicStorageLocation(dirUri, resolvedPath);
      hilog.info(LOG_DOMAIN, LOG_TAG, 'Public Download storage ready: %{public}s', resolvedPath);

      // Mirror Android AppStorage.preparePublicStorage: migrate ONLY saves, NEVER game files.
      if (!manual) {
        await this.migrateLegacySavesIfNeededAsync(resolvedPath);
      }
      this.invalidateDirSizeCache();
      return true;
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      this.publicRootVerified = false;
      this.activePublicRootPath = '';
      this.lastPublicStorageError = '获取公共下载目录失败：' + msg;
      hilog.warn(LOG_DOMAIN, LOG_TAG, 'DocumentPickerMode.DOWNLOAD failed: %{public}s', msg);
      return false;
    }
  }

  public async migrateManually(toPublic: boolean, progress: StorageMoveProgress): Promise<StorageMoveResult> {
    if (this.isStoragePreparationInFlight() || this.isGameSessionActive()) {
      throw new Error('请先退出游戏并等待储存操作完成');
    }
    const task: Promise<StorageMoveResult> = this.runManualMigration(toPublic, progress);
    this.manualMigration = task;
    try {
      return await task;
    } finally {
      this.manualMigration = null;
      this.invalidateDirSizeCache();
    }
  }

  private async runManualMigration(toPublic: boolean, progress: StorageMoveProgress): Promise<StorageMoveResult> {
    // Authorize the Download folder without changing the preference or triggering
    // the opposite (automatic private-to-public) save migration.
    if (!(await this.ensurePublicStorageReadyInternal(false, true))) {
      throw new Error(this.lastPublicStorageError || '请先授权公共储存目录');
    }
    const shared: string = this.activePublicRootPath;
    const own: string = this.normalizeDirPath(this.getFilesDir());
    const checkIdle = (): void => {
      if (this.isGameSessionActive() || shared !== this.activePublicRootPath) {
        throw new Error('游戏正在运行或储存位置已变化');
      }
    };
    const result: StorageMoveResult = await moveManagedStorage(
      toPublic ? own : shared, toPublic ? shared : own,
      (path: string): boolean => this.isValidGameDir(path), checkIdle,
      async (): Promise<void> => {
        checkIdle();
        await SettingsService.getInstance().commitMigratedStorage(toPublic);
      }, progress
    );
    if (result.count > 0 && !toPublic) {
      this.publicRootVerified = false;
      this.activePublicRootPath = '';
    }
    return result;
  }

  public async setUsePublicStorage(usePublic: boolean, forceReauthorize: boolean = true): Promise<boolean> {
    if (this.manualMigration !== null) {
      throw new Error('正在迁移文件，请稍候');
    }
    const settingsSvc: SettingsService = SettingsService.getInstance();
    if (!usePublic) {
      settingsSvc.setPublicStoragePreference(false);
      this.publicRootVerified = false;
      this.activePublicRootPath = '';
      this.lastPublicStorageError = '';
      this.invalidateDirSizeCache();
      return true;
    }
    settingsSvc.setPublicStoragePreference(true);
    const ready: boolean = await this.ensurePublicStorageReady(forceReauthorize);
    this.invalidateDirSizeCache();
    return ready;
  }

  private hasNonEmptyDirectorySync(dirPath: string): boolean {
    if (!isDirectoryPath(dirPath)) {
      return false;
    }
    try {
      const entries: string[] = fs.listFileSync(dirPath);
      for (let i = 0; i < entries.length; i++) {
        const name: string = entries[i];
        if (name.startsWith('.') || shouldSkipImportedEntry(name)) {
          continue;
        }
        const child: string = joinPath(dirPath, name);
        try {
          const st: fs.Stat = fs.statSync(child);
          if (st.isFile()) {
            return true;
          }
          if (st.isDirectory() && this.hasNonEmptyDirectorySync(child)) {
            return true;
          }
        } catch (_e) {
          return true;
        }
      }
    } catch (_err) {
      return true;
    }
    return false;
  }

  private async collectFileTreeStatsAsync(dirPath: string): Promise<FileTreeStats> {
    let fileCount: number = 0;
    let totalBytes: number = 0;
    const walk = async (cur: string): Promise<void> => {
      const entries: string[] = await fs.listFile(cur);
      for (let i = 0; i < entries.length; i++) {
        const name: string = entries[i];
        if (shouldSkipImportedEntry(name)) {
          continue;
        }
        const child: string = joinPath(cur, name);
        const st: fs.Stat = await fs.stat(child);
        if (st.isDirectory()) {
          await walk(child);
        } else if (st.isFile()) {
          fileCount += 1;
          totalBytes += st.size;
        }
      }
    };
    await walk(dirPath);
    return { fileCount: fileCount, totalBytes: totalBytes };
  }

  /**
   * Aligns with Android AppStorage.preparePublicStorage:
   * Migrates ONLY legacy private saves (`filesDir/saves/*`) to `<publicRoot>/saves/*`
   * with staging + integrity verification + conflict retention.
   * NEVER migrates game files (`filesDir/games/*` stays in place and is scanned via dual roots).
   */
  public async migrateLegacySavesIfNeededAsync(publicRoot: string): Promise<boolean> {
    if (this.manualMigration !== null) {
      return false;
    }
    if (this.savesMigrationPromise !== null) {
      return await this.savesMigrationPromise;
    }
    const task: Promise<boolean> = this.runLegacySavesMigrationAsync(publicRoot);
    this.savesMigrationPromise = task;
    try {
      return await task;
    } finally {
      if (this.savesMigrationPromise === task) {
        this.savesMigrationPromise = null;
      }
    }
  }

  private async runLegacySavesMigrationAsync(publicRoot: string): Promise<boolean> {
    if (this.isGameSessionActive()) {
      return false;
    }
    const cleanPublic: string = this.normalizeDirPath(publicRoot);
    if (cleanPublic.length === 0 || !isDirectoryPath(cleanPublic)) {
      return false;
    }
    const privateSavesRoot: string = this.getPrivateSavesRootDir();
    if (!isDirectoryPath(privateSavesRoot)) {
      SettingsService.getInstance().setSavesMigratedToPublicRoot(cleanPublic);
      return true;
    }

    const publicSavesRoot: string = joinPath(cleanPublic, SAVES_SUBDIR);
    try {
      ensureDirSync(publicSavesRoot);
    } catch (_e) {
      return false;
    }

    let entries: string[] = [];
    try {
      entries = await fs.listFile(privateSavesRoot);
    } catch (_e) {
      return false;
    }

    let hadErrors: boolean = false;
    for (let i = 0; i < entries.length; i++) {
      if (this.isGameSessionActive()) {
        hadErrors = true;
        break;
      }
      const name: string = entries[i];
      if (name.startsWith('.') || shouldSkipImportedEntry(name)) {
        continue;
      }
      const srcEntry: string = joinPath(privateSavesRoot, name);
      const dstEntry: string = joinPath(publicSavesRoot, name);

      try {
        const st: fs.Stat = await fs.stat(srcEntry);
        if (st.isDirectory()) {
          if (!this.hasNonEmptyDirectorySync(srcEntry)) {
            if (!this.isGameSessionActive()) {
              await removeRecursiveAsync(srcEntry);
            }
            continue;
          }
          // Preserve non-empty destination conflicts without overwriting (same as Android AppStorage)
          if (pathExists(dstEntry)) {
            if (isDirectoryPath(dstEntry) && !this.hasNonEmptyDirectorySync(dstEntry)) {
              await removeRecursiveAsync(dstEntry);
            } else {
              hilog.info(LOG_DOMAIN, LOG_TAG, 'Retaining legacy save due to existing public save: %{public}s', name);
              continue;
            }
          }
          const stagingDir: string = joinPath(
            publicSavesRoot,
            '.migrating_' + sanitizeDirName(name) + '_' + Date.now().toString()
          );
          try {
            const srcStats: FileTreeStats = await this.collectFileTreeStatsAsync(srcEntry);
            await copyDirectoryRecursiveAsync(srcEntry, stagingDir);
            const dstStats: FileTreeStats = await this.collectFileTreeStatsAsync(stagingDir);
            if (srcStats.fileCount !== dstStats.fileCount || srcStats.totalBytes !== dstStats.totalBytes) {
              throw new Error('save verification mismatch');
            }
            if (this.isGameSessionActive()) {
              await removeRecursiveAsync(stagingDir);
              hadErrors = true;
              break;
            }
            fs.renameSync(stagingDir, dstEntry);
            if (!isDirectoryPath(dstEntry)) {
              throw new Error('migrated save directory missing after rename');
            }
            await removeRecursiveAsync(srcEntry);
          } catch (moveErr) {
            hadErrors = true;
            await removeRecursiveAsync(stagingDir);
            const msg: string = moveErr instanceof Error ? moveErr.message : String(moveErr);
            hilog.warn(LOG_DOMAIN, LOG_TAG, 'Failed to migrate save dir %{public}s: %{public}s', name, msg);
          }
        } else if (st.isFile()) {
          if (pathExists(dstEntry)) {
            continue;
          }
          const stagingFile: string = joinPath(
            publicSavesRoot,
            '.migrating_file_' + Date.now().toString() + '_' + sanitizeDirName(name)
          );
          try {
            const copied: number = await copyFileStreamAsync(srcEntry, stagingFile);
            if (copied !== st.size) {
              throw new Error('save file size mismatch');
            }
            if (this.isGameSessionActive()) {
              await removeRecursiveAsync(stagingFile);
              hadErrors = true;
              break;
            }
            fs.renameSync(stagingFile, dstEntry);
            fs.unlinkSync(srcEntry);
          } catch (fileErr) {
            hadErrors = true;
            await removeRecursiveAsync(stagingFile);
            const msg: string = fileErr instanceof Error ? fileErr.message : String(fileErr);
            hilog.warn(LOG_DOMAIN, LOG_TAG, 'Failed to migrate save file %{public}s: %{public}s', name, msg);
          }
        }
      } catch (statErr) {
        hadErrors = true;
        const msg: string = statErr instanceof Error ? statErr.message : String(statErr);
        hilog.warn(LOG_DOMAIN, LOG_TAG, 'Skipping unreadable legacy save entry %{public}s: %{public}s', name, msg);
      }
    }

    if (!hadErrors) {
      SettingsService.getInstance().setSavesMigratedToPublicRoot(cleanPublic);
    }
    return !hadErrors;
  }

  /**
   * Returns the active destination directory for newly downloaded/imported games.
   * Mirrors Android AppStorage.gameRoots().first(): Download/<bundleName>/games when public
   * storage is active, otherwise private sandbox filesDir/games.
   */
  public getGamesRootDir(): string {
    const publicRoot: string = this.getActivePublicRootDir();
    if (publicRoot.length > 0) {
      const publicGames: string = joinPath(publicRoot, GAMES_SUBDIR);
      ensureDirSync(publicGames);
      return publicGames;
    }
    const dir: string = this.getPrivateGamesRootDir();
    ensureDirSync(dir);
    return dir;
  }

  /**
   * Returns all managed game roots in Android AppStorage.gameScanRoots() order:
   * private sandbox first (existing games stay untouched without migration),
   * followed by public Download/<bundleName>/games when enabled.
   */
  public getAllGameRoots(): string[] {
    const roots: string[] = [];
    const seen: Set<string> = new Set<string>();
    const privateGames: string = this.normalizeDirPath(this.getPrivateGamesRootDir());
    if (isDirectoryPath(privateGames)) {
      roots.push(privateGames);
      seen.add(privateGames);
    }
    const publicGames: string = this.getPublicGamesRootDir();
    if (publicGames.length > 0) {
      const normPublic: string = this.normalizeDirPath(publicGames);
      if (!seen.has(normPublic)) {
        roots.push(normPublic);
        seen.add(normPublic);
      }
    }
    return roots;
  }

  public getSavesRootDir(): string {
    const publicSaves: string = this.getPublicSavesRootDir();
    if (publicSaves.length > 0) {
      return publicSaves;
    }
    const dir: string = this.getPrivateSavesRootDir();
    ensureDirSync(dir);
    return dir;
  }

  public getAllSaveRoots(): string[] {
    const roots: string[] = [];
    const seen: Set<string> = new Set<string>();
    const privateSaves: string = this.normalizeDirPath(this.getPrivateSavesRootDir());
    if (isDirectoryPath(privateSaves)) {
      roots.push(privateSaves);
      seen.add(privateSaves);
    }
    const publicSaves: string = this.getPublicSavesRootDir();
    if (publicSaves.length > 0) {
      const normPublic: string = this.normalizeDirPath(publicSaves);
      if (!seen.has(normPublic)) {
        roots.push(normPublic);
        seen.add(normPublic);
      }
    }
    return roots;
  }

  /**
   * Mirrors Android AppStorage.saveDir / dataHome:
   * Preserves access to any retained/non-empty legacy save in filesDir/saves/<safeId>;
   * otherwise uses Download/<bundleName>/saves/<safeId> when public storage is active.
   */
  public getSaveDirForGame(gameId: string): string {
    const safeId: string = sanitizeDirName(gameId);
    const legacyDir: string = joinPath(this.getPrivateSavesRootDir(), safeId);
    const publicSaves: string = this.getPublicSavesRootDir();
    if (publicSaves.length === 0) {
      ensureDirSync(legacyDir);
      return legacyDir;
    }
    if (this.hasNonEmptyDirectorySync(legacyDir)) {
      return legacyDir;
    }
    const publicDir: string = joinPath(publicSaves, safeId);
    if (pathExists(publicDir) && !isDirectoryPath(publicDir)) {
      ensureDirSync(legacyDir);
      return legacyDir;
    }
    ensureDirSync(publicDir);
    return publicDir;
  }

  public getScreenshotsDir(fallbackFilesDir?: string): string {
    const publicRoot: string = this.getActivePublicRootDir();
    if (publicRoot.length > 0) {
      const publicShots: string = joinPath(publicRoot, SCREENSHOTS_SUBDIR);
      try {
        ensureDirSync(publicShots);
        if (isDirectoryPath(publicShots)) {
          return publicShots;
        }
      } catch (_err) {
        // Fall back to private sandbox below
      }
    }
    let baseDir: string = fallbackFilesDir !== undefined && fallbackFilesDir.length > 0 ? fallbackFilesDir : '';
    if (baseDir.length === 0) {
      try {
        baseDir = this.getFilesDir();
      } catch (_e) {
        baseDir = '/data/storage/el2/base/haps/entry/files';
      }
    }
    const shotDir: string = joinPath(baseDir, SCREENSHOTS_SUBDIR);
    ensureDirSync(shotDir);
    return shotDir;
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
    const scanRoots: string[] = this.getAllGameRoots();
    if (scanRoots.length === 0) {
      return [];
    }
    const publicGamesNorm: string = this.normalizeDirPath(this.getPublicGamesRootDir());
    const catalogSvc: CatalogService = CatalogService.getInstance();
    const result: InstalledGameInfo[] = [];
    const privateLowerNames: Set<string> = new Set<string>();
    const seenPaths: Set<string> = new Set<string>();

    for (let r = 0; r < scanRoots.length; r++) {
      const gamesRoot: string = scanRoots[r];
      if (!isDirectoryPath(gamesRoot)) {
        continue;
      }
      const isPublicRoot: boolean = publicGamesNorm.length > 0 &&
        this.normalizeDirPath(gamesRoot) === publicGamesNorm;
      let dirNames: string[] = [];
      try {
        dirNames = fs.listFileSync(gamesRoot);
      } catch (_err) {
        continue;
      }

      for (let i = 0; i < dirNames.length; i++) {
        const dirName: string = dirNames[i];
        if (dirName.startsWith('.')) {
          continue;
        }
        const dirPath: string = joinPath(gamesRoot, dirName);
        const normPath: string = this.normalizeDirPath(dirPath);
        if (seenPaths.has(normPath) || !isDirectoryPath(dirPath)) {
          continue;
        }
        const engine: GameEngine | null = this.detectEngineInDir(dirPath);
        if (engine === null) {
          continue;
        }
        const lowerKey: string = dirName.toLowerCase();
        // Mirrors Android GameList.scanInstalledDirectories: existing private game keeps
        // precedence over a same-named directory in shared storage so nothing is shadowed.
        if (isPublicRoot && privateLowerNames.has(lowerKey)) {
          continue;
        }
        if (!isPublicRoot) {
          privateLowerNames.add(lowerKey);
        }
        seenPaths.add(normPath);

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
    const allRoots: string[] = this.getAllGameRoots();
    const reserved: Set<string> = new Set<string>();
    const rootsToInspect: string[] = allRoots.slice();
    const normActive: string = this.normalizeDirPath(gamesRoot);
    if (rootsToInspect.indexOf(normActive) < 0) {
      rootsToInspect.push(normActive);
    }
    for (let r = 0; r < rootsToInspect.length; r++) {
      const root: string = rootsToInspect[r];
      if (!isDirectoryPath(root)) {
        continue;
      }
      try {
        const names: string[] = fs.listFileSync(root);
        for (let i = 0; i < names.length; i++) {
          if (!names[i].startsWith('.')) {
            reserved.add(names[i].toLowerCase());
          }
        }
      } catch (_e) {
        // Ignore unreadable root
      }
    }

    const clean: string = sanitizeDirName(preferredBase);
    if (!reserved.has(clean.toLowerCase()) && !isDirectoryPath(joinPath(gamesRoot, clean))) {
      return clean;
    }
    for (let i = 2; i <= 99; i++) {
      const candidate: string = clean + '_' + i.toString();
      if (!reserved.has(candidate.toLowerCase()) && !isDirectoryPath(joinPath(gamesRoot, candidate))) {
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
    opt.fileSuffixFilters = ['.zip', '.7z', '.rar', '.tar', '.gz', '.tgz', '.xz', '.iso', '.mdf'];
    const uris: string[] = await docPicker.select(opt);
    if (uris.length === 0) {
      return null;
    }
    if (cancelToken !== undefined) {
      cancelToken.throwIfCancelled();
    }

    await this.ensurePublicStorageReady(false);
    if (cancelToken !== undefined) {
      cancelToken.throwIfCancelled();
    }
    const pickedUri: string = uris[0];
    const pickedFileName: string = baseName(uriToLocalPath(pickedUri));
    const stamp: string = Date.now().toString();
    const tempBase: string = joinPath(this.getCacheDir(), 'import_archive_' + stamp);
    const tempArchive: string = joinPath(tempBase, pickedFileName.length > 0 ? pickedFileName : 'game_archive.zip');
    // Prefer extracting into a hidden staging folder inside the active gamesRoot so the
    // final move into Download/<bundleName>/games is an instant same-FS rename.
    const activeGamesRoot: string = this.getGamesRootDir();
    let stagingDir: string = joinPath(activeGamesRoot, '.import_staging_' + stamp);
    let stagingOutsideTemp: boolean = true;
    try {
      ensureDirSync(stagingDir);
    } catch (_stageErr) {
      stagingDir = joinPath(tempBase, 'extracted');
      stagingOutsideTemp = false;
      ensureDirSync(stagingDir);
    }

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
      if (stagingOutsideTemp) {
        await removeRecursiveAsync(stagingDir);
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

    await this.ensurePublicStorageReady(false);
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
    const roots: string[] = this.getAllGameRoots();
    let total: number = 0;
    for (let i = 0; i < roots.length; i++) {
      total += calculateDirSizeSync(roots[i]);
    }
    return total;
  }

  public async getTotalGamesSizeBytesAsync(): Promise<number> {
    const roots: string[] = this.getAllGameRoots();
    let total: number = 0;
    for (let i = 0; i < roots.length; i++) {
      total += await calculateDirSizeAsync(roots[i]);
    }
    return total;
  }

  public getTotalSavesSizeBytes(): number {
    const roots: string[] = this.getAllSaveRoots();
    let total: number = 0;
    for (let i = 0; i < roots.length; i++) {
      total += calculateDirSizeSync(roots[i]);
    }
    return total;
  }

  public async getTotalSavesSizeBytesAsync(): Promise<number> {
    const roots: string[] = this.getAllSaveRoots();
    let total: number = 0;
    for (let i = 0; i < roots.length; i++) {
      total += await calculateDirSizeAsync(roots[i]);
    }
    return total;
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
    const fontAdj: FontAdjustmentEntry = SettingsService.getInstance().getEffectiveFontAdjustments(gameId, perGame.fontPath);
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
      env['XSYS35_AI_INJECT_FONTS'] = '1';
      env['SYSTEM3_AI_INJECT_FONTS'] = '1';
    }

    const args: string[] = [];
    if (engine === 'system3') {
      args.push('-gamedir', gameDir, '-savedir', saveDir);
    } else if (engine === 'xsystem35') {
      env['XSYS35_FONT_SCALE'] = fontAdj.fontSizePercent.toString();
      env['XSYS35_LETTER_SPACING'] = fontAdj.letterSpacingPercent.toString();
      env['XSYS35_LINE_SPACING'] = fontAdj.lineSpacingPercent.toString();
      env['XSYS35_OVERFLOW_GUARD'] = fontAdj.overflowGuard ? '1' : '0';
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
      env['XSYS4_FONT_SCALE'] = fontAdj.fontSizePercent.toString();
      env['XSYS4_LETTER_SPACING'] = fontAdj.letterSpacingPercent.toString();
      env['XSYS4_LINE_SPACING'] = fontAdj.lineSpacingPercent.toString();
      env['XSYS4_OVERFLOW_GUARD'] = fontAdj.overflowGuard ? '1' : '0';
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
