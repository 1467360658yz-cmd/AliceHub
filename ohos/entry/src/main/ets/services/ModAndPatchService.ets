import { common } from '@kit.AbilityKit';
import { fileIo as fs, picker } from '@kit.CoreFileKit';
import alicehub, { ExtractResult } from 'libalicehub_ohos.so';
import {
  ALICEHUB_CDN_ORIGIN,
  CancelToken,
  CatalogGame,
  InstalledGameInfo,
  InstalledModInfo,
  InstalledUncensoredInfo,
  ModReleaseEntry,
  TransferProgress,
  TransferProgressCallback,
  UncensoredPatchManifest
} from '../model/Types';
import {
  baseName,
  copyFileStreamAsync,
  copyFileStreamSync,
  encodePathSegments,
  ensureDirSync,
  isDirectoryPath,
  isFilePath,
  isSafeRelativePath,
  isValidSha256Hex,
  joinPath,
  parentDir,
  readTextFileSync,
  removeRecursiveAsync,
  removeRecursiveSync,
  shouldSkipImportedEntry,
  uriToLocalPath,
  writeTextFileSync
} from './FileUtil';
import { canonicalCdnUrl, downloadFileToPath, httpGetText, HttpTextResponse } from './HttpUtil';
import { GameStorageService } from './GameStorageService';

const MOD_META_FILE: string = '.mod_version.json';
const MOD_ADDED_FILE: string = '.mod_added_files.json';
const VANILLA_BACKUP_DIR: string = '.vanilla_backup';
const UNCENSORED_META_FILE: string = '.uncensored_patch.json';
const R10_UID_FILE: string = 'AsraTest.ini';
const R10_BOUND_FILE: string = 'AsraBound.ini';
const R10_UID_PREFIX: string = 'DKuid:';
const R10_BOUND_PREFIX: string = 'bound:';
const R10_UID_MAX_LEN: number = 32;
const R10_UID_MAX_READ_BYTES: number = 65536;

export interface Rance10UidState {
  uid: string;
  boundUid: string;
  hasUid: boolean;
  hasBound: boolean;
  hasUidFile: boolean;
  hasBoundFile: boolean;
  isBoundLocally: boolean;
  isLaunchConfigConflict: boolean;
  isMalformed: boolean;
}

export interface Rance10UidOpResult {
  ok: boolean;
  code: string;
  state: Rance10UidState;
}

export function createEmptyRance10UidState(): Rance10UidState {
  return {
    uid: '',
    boundUid: '',
    hasUid: false,
    hasBound: false,
    hasUidFile: false,
    hasBoundFile: false,
    isBoundLocally: false,
    isLaunchConfigConflict: false,
    isMalformed: false
  };
}

function isR10UidDigits(value: string): boolean {
  if (value.length === 0 || value.length > R10_UID_MAX_LEN) {
    return false;
  }
  for (let i = 0; i < value.length; i++) {
    const code: number = value.charCodeAt(i);
    if (code < 48 || code > 57) {
      return false;
    }
  }
  return true;
}

export function normalizeRance10UidInput(raw: string): string {
  let trimmed: string = raw.trim();
  if (trimmed.toLowerCase().startsWith('dkuid:')) {
    trimmed = trimmed.substring(R10_UID_PREFIX.length).trim();
  }
  return isR10UidDigits(trimmed) ? trimmed : '';
}

function stripUtf8Bom(text: string): string {
  return text.length > 0 && text.charCodeAt(0) === 0xFEFF ? text.substring(1) : text;
}

function firstTrimmedLine(text: string): string {
  const cleaned: string = text.trimStart();
  let end: number = cleaned.length;
  for (let i = 0; i < cleaned.length; i++) {
    const ch: string = cleaned.charAt(i);
    if (ch === '\r' || ch === '\n') {
      end = i;
      break;
    }
  }
  return cleaned.substring(0, end).trim();
}

function looksLikeSystem4LaunchConfig(text: string): boolean {
  const lines: string[] = text.split('\n');
  for (let i = 0; i < lines.length; i++) {
    const line: string = lines[i].trim();
    if (line.length >= 9 && line.substring(0, 8).toLowerCase() === 'codename') {
      const rest: string = line.substring(8).trimStart();
      if (rest.startsWith('=')) {
        return true;
      }
    }
  }
  return false;
}

function padTwoDigits(n: number): string {
  return n < 10 ? '0' + n.toString() : n.toString();
}

export function generateRandomRance10Uid(now?: Date): string {
  const d: Date = now !== undefined ? now : new Date();
  const d0: number = Math.floor(Math.random() * 10);
  const d2: number = Math.floor(Math.random() * 10);
  const d11: number = Math.floor(Math.random() * 10);
  const month: number = (d.getMonth() + 1) + 10;
  const day: number = d.getDate() + 10;
  const hour: number = d.getHours() + 10;
  return d0.toString() + '0' + d2.toString() + '49' +
    padTwoDigits(month) + padTwoDigits(day) + padTwoDigits(hour) + d11.toString();
}

function resolveCaseInsensitiveRootFile(gameDir: string, canonicalName: string): string {
  const exact: string = joinPath(gameDir, canonicalName);
  if (isFilePath(exact)) {
    return exact;
  }
  try {
    const entries: string[] = fs.listFileSync(gameDir);
    const targetLower: string = canonicalName.toLowerCase();
    for (let i = 0; i < entries.length; i++) {
      if (entries[i].toLowerCase() === targetLower) {
        const candidate: string = joinPath(gameDir, entries[i]);
        if (isFilePath(candidate)) {
          return candidate;
        }
      }
    }
  } catch (_err) {
    // Fall back to canonical path
  }
  return exact;
}

function readSmallUidText(filePath: string): string | null {
  try {
    const st: fs.Stat = fs.statSync(filePath);
    if (!st.isFile() || st.size < 0 || st.size > R10_UID_MAX_READ_BYTES) {
      return null;
    }
    return readTextFileSync(filePath);
  } catch (_err) {
    return null;
  }
}

interface RawModRelease {
  fileId?: number;
  version?: string;
  fileName?: string;
  key?: string;
  summary?: string;
  changelog?: string;
  uploadedAt?: string;
  isPatch?: boolean;
  size?: number;
  sha256?: string;
  group?: string;
}

interface RawModIndex {
  releases?: RawModRelease[];
}

interface RawInstalledMod {
  version?: string;
  baseVersion?: string;
  fileId?: number;
  baseFileId?: number;
  fileName?: string;
  uploadedAt?: string;
  source?: string;
  installedAtMs?: number;
  kind?: string;
  group?: string;
}

interface RawUncensoredManifest {
  version?: string;
  gameId?: string;
  title?: string;
  summary?: string;
  fileName?: string;
  key?: string;
  size?: number;
  sha256?: string;
  cgCount?: number;
  updatedAt?: string;
}

interface RawInstalledUncensored {
  version?: string;
  fileName?: string;
  cgCount?: number;
  installedAtMs?: number;
}

function isSupportedArchiveName(fileName: string): boolean {
  const lower: string = fileName.toLowerCase();
  return lower.endsWith('.zip') || lower.endsWith('.7z') || lower.endsWith('.rar') ||
    lower.endsWith('.tar.gz') || lower.endsWith('.tgz') || lower.endsWith('.tar.xz') ||
    lower.endsWith('.tar');
}

function isSafeUncensoredOverlayName(fileName: string): boolean {
  if (fileName.length === 0 || fileName.startsWith('.') || fileName.includes('/') ||
    fileName.includes('\\') || fileName.includes('..') || fileName.includes(':')) {
    return false;
  }
  const lower: string = fileName.toLowerCase();
  return (lower.endsWith('.afa') || lower.endsWith('.ald')) && lower.includes('uncensored');
}

export class ModAndPatchService {
  private static instance: ModAndPatchService | null = null;

  public static getInstance(): ModAndPatchService {
    if (ModAndPatchService.instance === null) {
      ModAndPatchService.instance = new ModAndPatchService();
    }
    return ModAndPatchService.instance;
  }

  public readInstalledMod(gameDir: string): InstalledModInfo | null {
    const raw: string | null = readTextFileSync(joinPath(gameDir, MOD_META_FILE));
    if (raw === null || raw.length === 0) {
      return null;
    }
    try {
      const obj: RawInstalledMod = JSON.parse(raw) as RawInstalledMod;
      const version: string = obj.version !== undefined ? obj.version.trim() : '';
      if (version.length === 0) {
        return null;
      }
      return {
        version: version,
        baseVersion: obj.baseVersion !== undefined ? obj.baseVersion : '',
        fileId: obj.fileId !== undefined ? obj.fileId : -1,
        baseFileId: obj.baseFileId !== undefined ? obj.baseFileId : -1,
        fileName: obj.fileName !== undefined ? obj.fileName : '',
        uploadedAt: obj.uploadedAt !== undefined ? obj.uploadedAt : '',
        source: obj.source !== undefined && obj.source.length > 0 ? obj.source : 'online',
        installedAtMs: obj.installedAtMs !== undefined ? obj.installedAtMs : 0,
        kind: obj.kind !== undefined && obj.kind.length > 0 ? obj.kind : 'mod',
        group: obj.group !== undefined ? obj.group : ''
      };
    } catch (_err) {
      return null;
    }
  }

  public canRestoreVanilla(gameDir: string): boolean {
    return isDirectoryPath(joinPath(gameDir, VANILLA_BACKUP_DIR)) ||
      isFilePath(joinPath(gameDir, MOD_ADDED_FILE));
  }

  public resolveOverlayBaseUrl(game: CatalogGame): string {
    const raw: string = game.overlayCdnBaseUrl.trim().length > 0
      ? game.overlayCdnBaseUrl.trim()
      : ALICEHUB_CDN_ORIGIN + '/' + game.id;
    const canon: string = canonicalCdnUrl(raw);
    return canon.endsWith('/') ? canon.substring(0, canon.length - 1) : canon;
  }

  public resolveOverlayCatalogRelPath(game: CatalogGame): string {
    if (game.overlayCatalogRelPath.trim().length > 0) {
      const rel: string = game.overlayCatalogRelPath.trim();
      return rel.startsWith('/') ? rel.substring(1) : rel;
    }
    return game.isCnPatch ? 'files/cn-patch/index.json' : 'files/mods/index.json';
  }

  public async fetchModReleases(game: CatalogGame, cancelToken?: CancelToken): Promise<ModReleaseEntry[]> {
    if (!game.supportsOnlineMod) {
      return [];
    }
    const baseUrl: string = this.resolveOverlayBaseUrl(game);
    const relPath: string = this.resolveOverlayCatalogRelPath(game);
    const url: string = baseUrl + '/' + relPath;
    const resp: HttpTextResponse = await httpGetText(url, 20000, 3, 'application/json', cancelToken);
    if (resp.statusCode !== 200) {
      throw new Error('获取补丁/MOD 目录失败 (HTTP ' + resp.statusCode.toString() + ')');
    }

    let parsed: RawModIndex;
    try {
      parsed = JSON.parse(resp.body) as RawModIndex;
    } catch (_err) {
      throw new Error('补丁/MOD 目录格式无效');
    }
    const rows: RawModRelease[] = parsed.releases !== undefined ? parsed.releases : [];
    const result: ModReleaseEntry[] = [];

    for (let i = 0; i < rows.length; i++) {
      const r: RawModRelease = rows[i];
      const key: string = r.key !== undefined ? r.key.trim() : '';
      const fileName: string = r.fileName !== undefined ? r.fileName.trim() : '';
      const version: string = r.version !== undefined ? r.version.trim() : '';
      if (key.length === 0 || fileName.length === 0 || version.length === 0 || !isSupportedArchiveName(fileName)) {
        continue;
      }
      if (!isSafeRelativePath(key)) {
        continue;
      }
      const summary: string = r.summary !== undefined ? r.summary.trim() : '';
      const changelog: string = r.changelog !== undefined && r.changelog.trim().length > 0
        ? r.changelog.trim()
        : summary;
      const isPatch: boolean = r.isPatch !== undefined
        ? r.isPatch
        : (version.includes('补丁') || fileName.includes('补丁'));
      result.push({
        fileId: r.fileId !== undefined ? r.fileId : (1000 - i),
        version: version,
        fileName: fileName,
        summary: summary,
        changelog: changelog,
        uploadedAt: r.uploadedAt !== undefined ? r.uploadedAt.trim() : '',
        downloadUrl: baseUrl + '/files/' + encodePathSegments(key),
        isPatch: isPatch,
        baseFileId: -1,
        baseVersion: '',
        expectedSize: r.size !== undefined ? r.size : -1,
        expectedSha256: r.sha256 !== undefined ? r.sha256.trim().toLowerCase() : '',
        group: r.group !== undefined ? r.group.trim() : ''
      });
    }

    // Link incremental patches to their preceding full base release in the same group
    for (let i = 0; i < result.length; i++) {
      if (!result[i].isPatch) {
        continue;
      }
      for (let j = i + 1; j < result.length; j++) {
        if (!result[j].isPatch &&
          (result[i].group.length === 0 || result[j].group.length === 0 || result[i].group === result[j].group)) {
          result[i].baseFileId = result[j].fileId;
          result[i].baseVersion = result[j].version;
          break;
        }
      }
    }

    return result;
  }

  public async installOnlineMod(
    game: CatalogGame,
    installed: InstalledGameInfo,
    release: ModReleaseEntry,
    cancelToken: CancelToken,
    onProgress: TransferProgressCallback,
    allReleases: ModReleaseEntry[] = []
  ): Promise<InstalledModInfo> {
    const installPlan: ModReleaseEntry[] = this.resolveOnlineModInstallPlan(installed, release, allReleases);
    let lastMeta: InstalledModInfo | null = null;
    const totalSteps: number = installPlan.length;

    for (let stepIdx = 0; stepIdx < totalSteps; stepIdx++) {
      const stepRelease: ModReleaseEntry = installPlan[stepIdx];
      cancelToken.throwIfCancelled();
      const stepStartPct: number = Math.round((stepIdx / totalSteps) * 100);
      const stepSpanPct: number = Math.max(1, Math.round(100 / totalSteps));
      const prefix: string = totalSteps > 1
        ? ('[' + (stepIdx + 1).toString() + '/' + totalSteps.toString() + '] ')
        : '';

      lastMeta = await this.installSingleOnlineModRelease(
        game,
        installed,
        stepRelease,
        cancelToken,
        (p: TransferProgress) => {
          const scaledPct: number = Math.min(100, stepStartPct + Math.round((p.percent / 100) * stepSpanPct));
          onProgress({
            message: prefix + p.message,
            completedBytes: p.completedBytes,
            totalBytes: p.totalBytes,
            percent: scaledPct
          });
        }
      );
    }

    if (lastMeta === null) {
      throw new Error('未能解析有效的 MOD 安装步骤');
    }
    onProgress({ message: '安装完成', completedBytes: 1, totalBytes: 1, percent: 100 });
    return lastMeta;
  }

  private resolveOnlineModInstallPlan(
    installed: InstalledGameInfo,
    release: ModReleaseEntry,
    allReleases: ModReleaseEntry[]
  ): ModReleaseEntry[] {
    if (!release.isPatch) {
      return [release];
    }

    const currentMod: InstalledModInfo | null = this.readInstalledMod(installed.dirPath);
    const hasMatchingBase: boolean = currentMod !== null &&
      ((release.baseFileId > 0 && currentMod.baseFileId === release.baseFileId) ||
       (release.baseFileId <= 0 && release.baseVersion.length > 0 && currentMod.baseVersion === release.baseVersion));

    if (hasMatchingBase) {
      return [release];
    }

    let baseRelease: ModReleaseEntry | null = null;
    for (let i = 0; i < allReleases.length; i++) {
      const cand: ModReleaseEntry = allReleases[i];
      if (cand.isPatch) {
        continue;
      }
      if (release.baseFileId > 0 && cand.fileId === release.baseFileId) {
        baseRelease = cand;
        break;
      }
      if (baseRelease === null && release.baseVersion.length > 0 && cand.version === release.baseVersion) {
        baseRelease = cand;
      }
    }

    if (baseRelease === null) {
      const needLabel: string = release.baseVersion.length > 0 ? release.baseVersion : '完整基础版';
      throw new Error('增量补丁 ' + release.version + ' 需要先安装对应的基础版本（' + needLabel + '），但目录中未找到前置完整版');
    }

    return [baseRelease, release];
  }

  private async installSingleOnlineModRelease(
    game: CatalogGame,
    installed: InstalledGameInfo,
    release: ModReleaseEntry,
    cancelToken: CancelToken,
    onProgress: TransferProgressCallback
  ): Promise<InstalledModInfo> {
    const storage: GameStorageService = GameStorageService.getInstance();
    const tempDir: string = joinPath(storage.getCacheDir(), 'mod_dl_' + Date.now().toString());
    const archivePath: string = joinPath(tempDir, release.fileName);
    const stagingDir: string = joinPath(tempDir, 'staging');
    ensureDirSync(stagingDir);

    try {
      await downloadFileToPath(
        release.downloadUrl,
        archivePath,
        release.expectedSize,
        release.expectedSha256,
        (received: number, total: number) => {
          const pct: number = total > 0 ? Math.min(75, Math.round((received / total) * 75)) : 30;
          onProgress({
            message: '正在下载 ' + release.version,
            completedBytes: received,
            totalBytes: total,
            percent: pct
          });
        },
        cancelToken
      );

      cancelToken.throwIfCancelled();
      onProgress({ message: '正在解压 ' + release.fileName, completedBytes: 0, totalBytes: 0, percent: 80 });
      const abortExtract = (): void => {
        alicehub.cancelArchiveExtraction();
      };
      cancelToken.onCancel(abortExtract);
      let res: ExtractResult;
      try {
        res = await alicehub.extractArchive(
          archivePath,
          stagingDir,
          (filesDone: number, _bytesDone: number, entry: string) => {
            onProgress({
              message: '正在解压 (' + filesDone.toString() + '): ' + (entry.length > 0 ? entry : release.fileName),
              completedBytes: 0,
              totalBytes: 0,
              percent: 85
            });
          }
        );
      } finally {
        cancelToken.removeOnCancel(abortExtract);
      }
      cancelToken.throwIfCancelled();
      if (!res.ok) {
        throw new Error(res.error !== undefined && res.error.length > 0 ? res.error : '解压补丁包失败');
      }

      cancelToken.throwIfCancelled();
      onProgress({ message: '正在应用补丁文件…', completedBytes: 0, totalBytes: 0, percent: 92 });
      // Once live game-directory mutation starts, run non-cancellably through metadata
      // persistence so neither vanilla backups nor game assets can be left half-written.
      await this.applyOverlayWithBackup(stagingDir, installed.dirPath);
      storage.invalidateDirSizeCache(installed.dirPath);

      const meta: InstalledModInfo = {
        version: release.version,
        baseVersion: release.isPatch ? release.baseVersion : release.version,
        fileId: release.fileId,
        baseFileId: release.isPatch ? release.baseFileId : release.fileId,
        fileName: release.fileName,
        uploadedAt: release.uploadedAt,
        source: 'online',
        installedAtMs: Date.now(),
        kind: game.isCnPatch ? 'cn_patch' : 'mod',
        group: release.group
      };
      writeTextFileSync(joinPath(installed.dirPath, MOD_META_FILE), JSON.stringify(meta));
      onProgress({ message: '已应用 ' + release.version, completedBytes: 1, totalBytes: 1, percent: 100 });
      return meta;
    } finally {
      await removeRecursiveAsync(tempDir);
    }
  }

  public async installLocalModArchive(
    game: CatalogGame | null,
    installed: InstalledGameInfo,
    onProgress: TransferProgressCallback,
    cancelToken?: CancelToken
  ): Promise<InstalledModInfo | null> {
    if (cancelToken !== undefined) {
      cancelToken.throwIfCancelled();
    }
    const ctx: common.UIAbilityContext | undefined =
      AppStorage.get<common.UIAbilityContext>('alicehub_context');
    if (ctx === undefined) {
      throw new Error('应用上下文未初始化');
    }
    const docPicker: picker.DocumentViewPicker = new picker.DocumentViewPicker(ctx);
    const opt: picker.DocumentSelectOptions = new picker.DocumentSelectOptions();
    opt.maxSelectNumber = 1;
    opt.selectMode = picker.DocumentSelectMode.FILE;
    opt.fileSuffixFilters = ['.zip', '.7z', '.rar', '.tar', '.gz', '.tgz', '.xz'];
    const uris: string[] = await docPicker.select(opt);
    if (uris.length === 0) {
      return null;
    }
    if (cancelToken !== undefined) {
      cancelToken.throwIfCancelled();
    }

    const pickedUri: string = uris[0];
    const pickedName: string = baseName(uriToLocalPath(pickedUri));
    const storage: GameStorageService = GameStorageService.getInstance();
    const tempDir: string = joinPath(storage.getCacheDir(), 'local_mod_' + Date.now().toString());
    const archivePath: string = joinPath(tempDir, pickedName.length > 0 ? pickedName : 'mod.zip');
    const stagingDir: string = joinPath(tempDir, 'staging');
    ensureDirSync(stagingDir);

    const abortExtract = (): void => {
      try {
        alicehub.cancelArchiveExtraction();
      } catch (_e) {
        // Ignore
      }
    };
    if (cancelToken !== undefined) {
      cancelToken.onCancel(abortExtract);
    }

    try {
      onProgress({ message: '正在读取补丁压缩包…', completedBytes: 0, totalBytes: 0, percent: 15 });
      await copyFileStreamAsync(pickedUri, archivePath, undefined, cancelToken);

      if (cancelToken !== undefined) {
        cancelToken.throwIfCancelled();
      }
      onProgress({ message: '正在解压补丁文件…', completedBytes: 0, totalBytes: 0, percent: 40 });
      const res: ExtractResult = await alicehub.extractArchive(
        archivePath,
        stagingDir,
        (filesDone: number, _bytesDone: number, entry: string) => {
          onProgress({
            message: '已解压 ' + filesDone.toString() + ' 个文件: ' + entry,
            completedBytes: 0,
            totalBytes: 0,
            percent: 70
          });
        }
      );
      if (cancelToken !== undefined) {
        cancelToken.throwIfCancelled();
      }
      if (!res.ok) {
        throw new Error(res.error !== undefined && res.error.length > 0 ? res.error : '本地补丁解压失败');
      }

      onProgress({ message: '正在备份原版文件并写入补丁…', completedBytes: 0, totalBytes: 0, percent: 90 });
      // Live overlay publication is non-cancellable through metadata persistence so
      // backups, game files, added-files list, and MOD metadata stay consistent.
      await this.applyOverlayWithBackup(stagingDir, installed.dirPath);
      storage.invalidateDirSizeCache(installed.dirPath);

      const label: string = pickedName.replace(/\.(tar\.gz|tar\.xz|zip|7z|rar|tar|tgz)$/i, '');
      const meta: InstalledModInfo = {
        version: label.length > 0 ? label : '本地补丁',
        baseVersion: label,
        fileId: -1,
        baseFileId: -1,
        fileName: pickedName,
        uploadedAt: '',
        source: 'local',
        installedAtMs: Date.now(),
        kind: game !== null && game.isCnPatch ? 'cn_patch' : 'mod',
        group: ''
      };
      writeTextFileSync(joinPath(installed.dirPath, MOD_META_FILE), JSON.stringify(meta));
      onProgress({ message: '本地补丁安装完成', completedBytes: 1, totalBytes: 1, percent: 100 });
      return meta;
    } finally {
      if (cancelToken !== undefined) {
        cancelToken.removeOnCancel(abortExtract);
      }
      await removeRecursiveAsync(tempDir);
    }
  }

  private isKnownGameSubdirectory(dirName: string, gameDirLowerNames: Set<string>): boolean {
    const lower: string = dirName.trim().toLowerCase();
    if (lower.length === 0) {
      return false;
    }
    if (gameDirLowerNames.has(lower)) {
      return true;
    }
    const reserved: string[] = [
      'data', 'gamedata', 'save', 'savedata', 'bgm', 'se', 'voice', 'cg',
      'flat', 'resource', 'resources', 'dll', 'font', 'fonts', 'video',
      'movie', 'movies', 'sound', 'system', 'plugins', 'script', 'scripts',
      'image', 'images', 'music', 'manual', 'patch', 'mod', 'mods'
    ];
    for (let i = 0; i < reserved.length; i++) {
      if (reserved[i] === lower) {
        return true;
      }
    }
    return false;
  }

  private unwrapOverlayRoot(stagingDir: string, gameDir: string): string {
    const gameDirLowerNames: Set<string> = new Set<string>();
    try {
      const existing: string[] = fs.listFileSync(gameDir);
      for (let i = 0; i < existing.length; i++) {
        const p: string = joinPath(gameDir, existing[i]);
        if (isDirectoryPath(p)) {
          gameDirLowerNames.add(existing[i].toLowerCase());
        }
      }
    } catch (_e) {
      // ignore if gameDir cannot be listed
    }

    let cur: string = stagingDir;
    for (let depth = 0; depth < 3; depth++) {
      let entries: string[] = [];
      try {
        entries = fs.listFileSync(cur);
      } catch (_e) {
        break;
      }
      const meaningful: string[] = [];
      for (let i = 0; i < entries.length; i++) {
        if (!shouldSkipImportedEntry(entries[i]) && !entries[i].startsWith('.')) {
          meaningful.push(entries[i]);
        }
      }
      if (meaningful.length === 1) {
        const onlyName: string = meaningful[0];
        const onlyChild: string = joinPath(cur, onlyName);
        if (isDirectoryPath(onlyChild) && !this.isKnownGameSubdirectory(onlyName, gameDirLowerNames)) {
          cur = onlyChild;
          continue;
        }
      }
      break;
    }
    return cur;
  }

  private async applyOverlayWithBackup(
    stagingDir: string,
    gameDir: string
  ): Promise<void> {
    const overlayRoot: string = this.unwrapOverlayRoot(stagingDir, gameDir);
    const backupDir: string = joinPath(gameDir, VANILLA_BACKUP_DIR);
    ensureDirSync(backupDir);

    const addedList: string[] = this.readAddedFilesList(gameDir);
    const addedSet: Set<string> = new Set<string>();
    for (let i = 0; i < addedList.length; i++) {
      addedSet.add(addedList[i]);
    }

    const walk = async (srcCur: string, relPrefix: string): Promise<void> => {
      const entries: string[] = await fs.listFile(srcCur);
      for (let i = 0; i < entries.length; i++) {
        const name: string = entries[i];
        if (shouldSkipImportedEntry(name)) {
          continue;
        }
        const rel: string = relPrefix.length > 0 ? relPrefix + '/' + name : name;
        const srcPath: string = joinPath(srcCur, name);
        const dstPath: string = joinPath(gameDir, rel);
        const st: fs.Stat = await fs.stat(srcPath);
        if (st.isDirectory()) {
          ensureDirSync(dstPath);
          await walk(srcPath, rel);
        } else if (st.isFile()) {
          const backupPath: string = joinPath(backupDir, rel);
          if (isFilePath(dstPath)) {
            if (!isFilePath(backupPath) && !addedSet.has(rel)) {
              await copyFileStreamAsync(dstPath, backupPath);
            }
          } else {
            addedSet.add(rel);
          }
          await copyFileStreamAsync(srcPath, dstPath);
        }
      }
    };
    await walk(overlayRoot, '');

    const outAdded: string[] = [];
    addedSet.forEach((p: string) => {
      outAdded.push(p);
    });
    writeTextFileSync(joinPath(gameDir, MOD_ADDED_FILE), JSON.stringify(outAdded));
  }

  private readAddedFilesList(gameDir: string): string[] {
    const raw: string | null = readTextFileSync(joinPath(gameDir, MOD_ADDED_FILE));
    if (raw === null || raw.length === 0) {
      return [];
    }
    try {
      return JSON.parse(raw) as string[];
    } catch (_e) {
      return [];
    }
  }

  public restoreVanilla(gameDir: string): void {
    const backupDir: string = joinPath(gameDir, VANILLA_BACKUP_DIR);
    const addedFiles: string[] = this.readAddedFilesList(gameDir);
    for (let i = 0; i < addedFiles.length; i++) {
      const rel: string = addedFiles[i];
      if (isSafeRelativePath(rel)) {
        removeRecursiveSync(joinPath(gameDir, rel));
      }
    }
    if (isDirectoryPath(backupDir)) {
      const restoreWalk = (srcCur: string, relPrefix: string): void => {
        const entries: string[] = fs.listFileSync(srcCur);
        for (let i = 0; i < entries.length; i++) {
          const name: string = entries[i];
          const rel: string = relPrefix.length > 0 ? relPrefix + '/' + name : name;
          const srcPath: string = joinPath(srcCur, name);
          const dstPath: string = joinPath(gameDir, rel);
          const st: fs.Stat = fs.statSync(srcPath);
          if (st.isDirectory()) {
            ensureDirSync(dstPath);
            restoreWalk(srcPath, rel);
          } else if (st.isFile()) {
            copyFileStreamSync(srcPath, dstPath);
          }
        }
      };
      restoreWalk(backupDir, '');
      removeRecursiveSync(backupDir);
    }
    removeRecursiveSync(joinPath(gameDir, MOD_ADDED_FILE));
    removeRecursiveSync(joinPath(gameDir, MOD_META_FILE));
    GameStorageService.getInstance().invalidateDirSizeCache(gameDir);
  }

  public async restoreVanillaAsync(gameDir: string): Promise<void> {
    const backupDir: string = joinPath(gameDir, VANILLA_BACKUP_DIR);
    const addedFiles: string[] = this.readAddedFilesList(gameDir);
    for (let i = 0; i < addedFiles.length; i++) {
      const rel: string = addedFiles[i];
      if (isSafeRelativePath(rel)) {
        await removeRecursiveAsync(joinPath(gameDir, rel));
      }
    }
    if (isDirectoryPath(backupDir)) {
      const restoreWalk = async (srcCur: string, relPrefix: string): Promise<void> => {
        const entries: string[] = await fs.listFile(srcCur);
        for (let i = 0; i < entries.length; i++) {
          const name: string = entries[i];
          const rel: string = relPrefix.length > 0 ? relPrefix + '/' + name : name;
          const srcPath: string = joinPath(srcCur, name);
          const dstPath: string = joinPath(gameDir, rel);
          const st: fs.Stat = await fs.stat(srcPath);
          if (st.isDirectory()) {
            ensureDirSync(dstPath);
            await restoreWalk(srcPath, rel);
          } else if (st.isFile()) {
            await copyFileStreamAsync(srcPath, dstPath);
          }
        }
      };
      await restoreWalk(backupDir, '');
      await removeRecursiveAsync(backupDir);
    }
    await removeRecursiveAsync(joinPath(gameDir, MOD_ADDED_FILE));
    await removeRecursiveAsync(joinPath(gameDir, MOD_META_FILE));
    GameStorageService.getInstance().invalidateDirSizeCache(gameDir);
  }

  public readInstalledUncensored(gameDir: string): InstalledUncensoredInfo | null {
    const raw: string | null = readTextFileSync(joinPath(gameDir, UNCENSORED_META_FILE));
    if (raw !== null && raw.length > 0) {
      try {
        const obj: RawInstalledUncensored = JSON.parse(raw) as RawInstalledUncensored;
        const fileName: string = obj.fileName !== undefined ? obj.fileName : '';
        if (fileName.length > 0 && isFilePath(joinPath(gameDir, fileName))) {
          return {
            version: obj.version !== undefined ? obj.version : '1.0',
            fileName: fileName,
            cgCount: obj.cgCount !== undefined ? obj.cgCount : 0,
            installedAtMs: obj.installedAtMs !== undefined ? obj.installedAtMs : 0
          };
        }
      } catch (_e) {
        // Fall through to file scan
      }
    }
    const candidates: string[] = ['AliceHubUncensoredCG.afa', 'AliceHubUncensoredCG.ald'];
    for (let i = 0; i < candidates.length; i++) {
      if (isFilePath(joinPath(gameDir, candidates[i]))) {
        return {
          version: '1.0',
          fileName: candidates[i],
          cgCount: 0,
          installedAtMs: 0
        };
      }
    }
    return null;
  }

  public async fetchUncensoredManifest(
    game: CatalogGame,
    cancelToken?: CancelToken
  ): Promise<UncensoredPatchManifest> {
    const baseUrl: string = canonicalCdnUrl(ALICEHUB_CDN_ORIGIN + '/' + game.id);
    const url: string = baseUrl + '/files/uncensored/manifest.json';
    const resp: HttpTextResponse = await httpGetText(url, 20000, 3, 'application/json', cancelToken);
    if (resp.statusCode !== 200) {
      throw new Error('无法获取无码补丁清单 (HTTP ' + resp.statusCode.toString() + ')');
    }
    let raw: RawUncensoredManifest;
    try {
      raw = JSON.parse(resp.body) as RawUncensoredManifest;
    } catch (_err) {
      throw new Error('无码补丁清单格式无效');
    }
    const fileName: string = raw.fileName !== undefined ? raw.fileName.trim() : '';
    const key: string = raw.key !== undefined ? raw.key.trim() : '';
    const size: number = raw.size !== undefined ? raw.size : -1;
    const sha256: string = raw.sha256 !== undefined ? raw.sha256.trim().toLowerCase() : '';

    if (!isSafeUncensoredOverlayName(fileName) || !key.startsWith('uncensored/') ||
      !isSafeRelativePath(key) || size <= 0 || !isValidSha256Hex(sha256)) {
      throw new Error('无码补丁清单字段不安全或无效');
    }

    return {
      version: raw.version !== undefined && raw.version.trim().length > 0 ? raw.version.trim() : '1.0',
      gameId: raw.gameId !== undefined ? raw.gameId.trim() : game.id,
      title: raw.title !== undefined ? raw.title.trim() : '',
      summary: raw.summary !== undefined ? raw.summary.trim() : '',
      fileName: fileName,
      key: key,
      size: size,
      sha256: sha256,
      cgCount: raw.cgCount !== undefined ? raw.cgCount : 0,
      updatedAt: raw.updatedAt !== undefined ? raw.updatedAt.trim() : '',
      downloadUrl: baseUrl + '/files/' + encodePathSegments(key)
    };
  }

  public async installUncensoredPatch(
    installed: InstalledGameInfo,
    manifest: UncensoredPatchManifest,
    cancelToken: CancelToken,
    onProgress: TransferProgressCallback
  ): Promise<InstalledUncensoredInfo> {
    const destFile: string = joinPath(installed.dirPath, manifest.fileName);
    await downloadFileToPath(
      manifest.downloadUrl,
      destFile,
      manifest.size,
      manifest.sha256,
      (received: number, total: number) => {
        const pct: number = total > 0 ? Math.min(99, Math.round((received / total) * 100)) : 50;
        onProgress({
          message: '正在下载无码补丁 ' + manifest.fileName,
          completedBytes: received,
          totalBytes: total,
          percent: pct
        });
      },
      cancelToken
    );

    const meta: InstalledUncensoredInfo = {
      version: manifest.version,
      fileName: manifest.fileName,
      cgCount: manifest.cgCount,
      installedAtMs: Date.now()
    };
    ensureDirSync(parentDir(joinPath(installed.dirPath, UNCENSORED_META_FILE)));
    writeTextFileSync(joinPath(installed.dirPath, UNCENSORED_META_FILE), JSON.stringify(meta));
    GameStorageService.getInstance().invalidateDirSizeCache(installed.dirPath);
    onProgress({ message: '无码补丁安装完成', completedBytes: manifest.size, totalBytes: manifest.size, percent: 100 });
    return meta;
  }

  public uninstallUncensoredPatch(installed: InstalledGameInfo): void {
    const info: InstalledUncensoredInfo | null = this.readInstalledUncensored(installed.dirPath);
    if (info !== null && isSafeUncensoredOverlayName(info.fileName)) {
      removeRecursiveSync(joinPath(installed.dirPath, info.fileName));
    }
    removeRecursiveSync(joinPath(installed.dirPath, 'AliceHubUncensoredCG.afa'));
    removeRecursiveSync(joinPath(installed.dirPath, 'AliceHubUncensoredCG.ald'));
    removeRecursiveSync(joinPath(installed.dirPath, UNCENSORED_META_FILE));
    GameStorageService.getInstance().invalidateDirSizeCache(installed.dirPath);
  }

  public readRance10Uid(gameDir: string): Rance10UidState {
    if (gameDir.length === 0 || !isDirectoryPath(gameDir)) {
      return createEmptyRance10UidState();
    }
    const uidPath: string = resolveCaseInsensitiveRootFile(gameDir, R10_UID_FILE);
    const boundPath: string = resolveCaseInsensitiveRootFile(gameDir, R10_BOUND_FILE);
    const hasUidFile: boolean = isFilePath(uidPath);
    const hasBoundFile: boolean = isFilePath(boundPath);

    let uid: string = '';
    let isLaunchConfigConflict: boolean = false;
    let isMalformed: boolean = false;

    if (hasUidFile) {
      const content: string | null = readSmallUidText(uidPath);
      if (content === null) {
        isMalformed = true;
      } else {
        const cleaned: string = stripUtf8Bom(content);
        const firstLine: string = firstTrimmedLine(cleaned);
        if (firstLine.startsWith(R10_UID_PREFIX)) {
          const cand: string = firstLine.substring(R10_UID_PREFIX.length).trim();
          if (isR10UidDigits(cand)) {
            uid = cand;
          } else {
            isMalformed = true;
          }
        } else if (looksLikeSystem4LaunchConfig(cleaned)) {
          isLaunchConfigConflict = true;
        } else {
          isMalformed = true;
        }
      }
    }

    let boundUid: string = '';
    if (hasBoundFile) {
      const content: string | null = readSmallUidText(boundPath);
      if (content !== null) {
        const firstLine: string = firstTrimmedLine(stripUtf8Bom(content));
        if (firstLine.startsWith(R10_BOUND_PREFIX)) {
          const cand: string = firstLine.substring(R10_BOUND_PREFIX.length).trim();
          if (isR10UidDigits(cand)) {
            boundUid = cand;
          }
        }
      }
    }

    const hasUid: boolean = uid.length > 0;
    const hasBound: boolean = boundUid.length > 0;
    return {
      uid: uid,
      boundUid: boundUid,
      hasUid: hasUid,
      hasBound: hasBound,
      hasUidFile: hasUidFile,
      hasBoundFile: hasBoundFile,
      isBoundLocally: hasUid && hasBound && uid === boundUid,
      isLaunchConfigConflict: isLaunchConfigConflict,
      isMalformed: isMalformed
    };
  }

  public writeRance10Uid(gameDir: string, rawInput: string): Rance10UidOpResult {
    const normalized: string = normalizeRance10UidInput(rawInput);
    if (normalized.length === 0) {
      return { ok: false, code: 'invalid', state: this.readRance10Uid(gameDir) };
    }
    const current: Rance10UidState = this.readRance10Uid(gameDir);
    if (current.isLaunchConfigConflict) {
      return { ok: false, code: 'conflict', state: current };
    }
    try {
      const uidPath: string = resolveCaseInsensitiveRootFile(gameDir, R10_UID_FILE);
      const tmpPath: string = joinPath(gameDir, '.AsraTest.ini.tmp');
      writeTextFileSync(tmpPath, R10_UID_PREFIX + normalized);
      try {
        fs.renameSync(tmpPath, uidPath);
      } catch (_renameErr) {
        writeTextFileSync(uidPath, R10_UID_PREFIX + normalized);
        removeRecursiveSync(tmpPath);
      }
      const boundPath: string = resolveCaseInsensitiveRootFile(gameDir, R10_BOUND_FILE);
      if (isFilePath(boundPath) && current.boundUid !== normalized) {
        removeRecursiveSync(boundPath);
      }
      return { ok: true, code: 'ok', state: this.readRance10Uid(gameDir) };
    } catch (_err) {
      return { ok: false, code: 'io_error', state: this.readRance10Uid(gameDir) };
    }
  }

  public generateRance10Uid(gameDir: string): Rance10UidOpResult {
    const generated: string = generateRandomRance10Uid();
    return this.writeRance10Uid(gameDir, generated);
  }

  public clearRance10UidBoundCache(gameDir: string): Rance10UidOpResult {
    try {
      const boundPath: string = resolveCaseInsensitiveRootFile(gameDir, R10_BOUND_FILE);
      if (isFilePath(boundPath)) {
        fs.unlinkSync(boundPath);
      }
      return { ok: true, code: 'ok', state: this.readRance10Uid(gameDir) };
    } catch (_err) {
      return { ok: false, code: 'io_error', state: this.readRance10Uid(gameDir) };
    }
  }

  public clearRance10Uid(gameDir: string): Rance10UidOpResult {
    const current: Rance10UidState = this.readRance10Uid(gameDir);
    if (current.isLaunchConfigConflict) {
      return { ok: false, code: 'conflict', state: current };
    }
    try {
      const uidPath: string = resolveCaseInsensitiveRootFile(gameDir, R10_UID_FILE);
      if (isFilePath(uidPath)) {
        fs.unlinkSync(uidPath);
      }
      const boundPath: string = resolveCaseInsensitiveRootFile(gameDir, R10_BOUND_FILE);
      if (isFilePath(boundPath)) {
        fs.unlinkSync(boundPath);
      }
      return { ok: true, code: 'ok', state: this.readRance10Uid(gameDir) };
    } catch (_err) {
      return { ok: false, code: 'io_error', state: this.readRance10Uid(gameDir) };
    }
  }
}
