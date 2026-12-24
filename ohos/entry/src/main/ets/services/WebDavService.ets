import { http } from '@kit.NetworkKit';
import { fileIo as fs } from '@kit.CoreFileKit';
import { util } from '@kit.ArkTS';
import { hilog } from '@kit.PerformanceAnalysisKit';
import alicehub, {
  NativeSyncDownloadResult,
  NativeSyncListResult,
  NativeSyncOpenResult,
  NativeSyncResult,
  NativeSyncUploadResult
} from 'libalicehub_ohos.so';
import { CancelToken, GlobalSettings, SyncProtocol, TransferProgressCallback } from '../model/Types';
import {
  computeFileSha256Sync,
  encodePathSegments,
  encodeUtf8,
  ensureDirSync,
  isDirectoryPath,
  isFilePath,
  isSafeRelativePath,
  joinPath,
  parentDir
} from './FileUtil';
import { SettingsService } from './SettingsService';

const LOG_DOMAIN: number = 0xA11C;
const LOG_TAG: string = 'WebDavService';

export interface WebDavRemoteEntry {
  href: string;
  relativePath: string;
  isDirectory: boolean;
  contentLength: number;
  etag: string;
  lastModifiedMs: number;
}

export interface WebDavSyncSummary {
  pushed: number;
  pulled: number;
  conflicts: number;
  skipped: number;
}

interface RawWebDavResponse {
  statusCode: number;
  bodyText: string;
  bodyBytes: ArrayBuffer | null;
}

interface RawNativeSyncEntry {
  name?: string;
  relPath?: string;
  isDir?: boolean;
  size?: number;
  mtimeSec?: number;
  metaTag?: string;
}

export function syncProtocolLabel(protocol: SyncProtocol): string {
  switch (protocol) {
    case 'smb':
      return 'SMB';
    case 'sftp':
      return 'SFTP';
    case 'ftp':
      return 'FTP';
    case 'nfs':
      return 'NFS';
    default:
      return 'WebDAV';
  }
}

function encodeBasicAuth(user: string, pass: string): string {
  const raw: Uint8Array = encodeUtf8(user + ':' + pass);
  const helper: util.Base64Helper = new util.Base64Helper();
  return 'Basic ' + helper.encodeToStringSync(raw);
}

export function normalizeWebDavUrl(rawUrl: string): string {
  let clean: string = rawUrl.trim();
  while (clean.endsWith('/')) {
    clean = clean.substring(0, clean.length - 1);
  }
  return clean;
}

export function normalizeWebDavRemotePath(rawPath: string): string {
  let p: string = rawPath.trim().replace(/\\/g, '/');
  while (p.includes('//')) {
    p = p.replace(/\/\//g, '/');
  }
  while (p.startsWith('/')) {
    p = p.substring(1);
  }
  while (p.endsWith('/')) {
    p = p.substring(0, p.length - 1);
  }
  return p.length > 0 ? p : 'AliceHub/Saves';
}

function decodeXmlEntities(raw: string): string {
  return raw
    .replace(/&amp;/g, '&')
    .replace(/&lt;/g, '<')
    .replace(/&gt;/g, '>')
    .replace(/&quot;/g, '"')
    .replace(/&#39;/g, "'");
}

function extractUrlPath(rawHref: string): string {
  let h: string = decodeXmlEntities(rawHref.trim());
  const schemeIdx: number = h.indexOf('://');
  if (schemeIdx >= 0) {
    const pathStart: number = h.indexOf('/', schemeIdx + 3);
    h = pathStart >= 0 ? h.substring(pathStart) : '/';
  }
  const qIdx: number = h.indexOf('?');
  if (qIdx >= 0) {
    h = h.substring(0, qIdx);
  }
  try {
    h = decodeURIComponent(h);
  } catch (_e) {
    // Keep raw path
  }
  return h;
}

function parsePropfindXml(xml: string, baseDirPath: string): WebDavRemoteEntry[] {
  const out: WebDavRemoteEntry[] = [];
  let normBase: string = baseDirPath;
  if (!normBase.startsWith('/')) {
    normBase = '/' + normBase;
  }
  while (normBase.length > 1 && normBase.endsWith('/')) {
    normBase = normBase.substring(0, normBase.length - 1);
  }

  const respRe: RegExp = /<(?:[a-zA-Z0-9_-]+:)?response\b[^>]*>([\s\S]*?)<\/(?:[a-zA-Z0-9_-]+:)?response>/gi;
  let match: RegExpExecArray | null = respRe.exec(xml);
  while (match !== null) {
    const block: string = match[1];
    const hrefMatch: RegExpExecArray | null = /<(?:[a-zA-Z0-9_-]+:)?href\b[^>]*>([\s\S]*?)<\/(?:[a-zA-Z0-9_-]+:)?href>/i.exec(block);
    if (hrefMatch !== null) {
      const fullPath: string = extractUrlPath(hrefMatch[1]);
      let cleanPath: string = fullPath;
      while (cleanPath.length > 1 && cleanPath.endsWith('/')) {
        cleanPath = cleanPath.substring(0, cleanPath.length - 1);
      }
      if (cleanPath !== normBase && cleanPath.startsWith(normBase + '/')) {
        const rel: string = cleanPath.substring(normBase.length + 1);
        const isDir: boolean = /<(?:[a-zA-Z0-9_-]+:)?collection\b[^>]*\/?>/i.test(block) || fullPath.endsWith('/');
        const lenMatch: RegExpExecArray | null = /<(?:[a-zA-Z0-9_-]+:)?getcontentlength\b[^>]*>(\d+)<\/(?:[a-zA-Z0-9_-]+:)?getcontentlength>/i.exec(block);
        const etagMatch: RegExpExecArray | null = /<(?:[a-zA-Z0-9_-]+:)?getetag\b[^>]*>([\s\S]*?)<\/(?:[a-zA-Z0-9_-]+:)?getetag>/i.exec(block);
        const modMatch: RegExpExecArray | null = /<(?:[a-zA-Z0-9_-]+:)?getlastmodified\b[^>]*>([\s\S]*?)<\/(?:[a-zA-Z0-9_-]+:)?getlastmodified>/i.exec(block);
        let modMs: number = 0;
        if (modMatch !== null) {
          const parsedDate: number = Date.parse(decodeXmlEntities(modMatch[1].trim()));
          if (!Number.isNaN(parsedDate)) {
            modMs = parsedDate;
          }
        }
        if (isSafeRelativePath(rel)) {
          out.push({
            href: fullPath,
            relativePath: rel,
            isDirectory: isDir,
            contentLength: lenMatch !== null ? parseInt(lenMatch[1], 10) : 0,
            etag: etagMatch !== null ? decodeXmlEntities(etagMatch[1].trim()) : '',
            lastModifiedMs: modMs
          });
        }
      }
    }
    match = respRe.exec(xml);
  }
  return out;
}

export class WebDavService {
  private static instance: WebDavService | null = null;

  public static getInstance(): WebDavService {
    if (WebDavService.instance === null) {
      WebDavService.instance = new WebDavService();
    }
    return WebDavService.instance;
  }

  public isConfigured(settings?: GlobalSettings): boolean {
    const s: GlobalSettings = settings !== undefined ? settings : SettingsService.getInstance().getGlobalSettings();
    return s.webDavUrl.trim().length > 0;
  }

  private buildUrl(baseUrl: string, relPath: string): string {
    const cleanBase: string = normalizeWebDavUrl(baseUrl);
    if (relPath.length === 0) {
      return cleanBase;
    }
    return cleanBase + '/' + encodePathSegments(relPath);
  }

  private buildAuthHeaders(settings: GlobalSettings, extra?: Record<string, string>): Record<string, string> {
    const headers: Record<string, string> = {
      'User-Agent': 'AliceHub'
    };
    if (settings.webDavUsername.trim().length > 0 || settings.webDavPassword.length > 0) {
      headers['Authorization'] = encodeBasicAuth(settings.webDavUsername.trim(), settings.webDavPassword);
    }
    if (extra !== undefined) {
      const keys: string[] = Object.keys(extra);
      for (let i = 0; i < keys.length; i++) {
        headers[keys[i]] = extra[keys[i]];
      }
    }
    return headers;
  }

  private async requestRaw(
    methodStr: string,
    url: string,
    headers: Record<string, string>,
    body: string | ArrayBuffer | undefined,
    expectBinary: boolean,
    cancelToken?: CancelToken
  ): Promise<RawWebDavResponse> {
    if (cancelToken !== undefined) {
      cancelToken.throwIfCancelled();
    }
    let req: http.HttpRequest | null = null;
    const abortFn = (): void => {
      if (req !== null) {
        try {
          req.destroy();
        } catch (_e) {
          // Ignore
        }
      }
    };
    try {
      req = http.createHttp();
      if (cancelToken !== undefined) {
        cancelToken.onCancel(abortFn);
      }
      const methodValue: http.RequestMethod = methodStr as http.RequestMethod;
      const options: http.HttpRequestOptions = {
        method: methodValue,
        header: headers,
        connectTimeout: 20000,
        readTimeout: 45000,
        expectDataType: expectBinary ? http.HttpDataType.ARRAY_BUFFER : http.HttpDataType.STRING
      };
      if (body !== undefined) {
        options.extraData = body;
      }
      const resp: http.HttpResponse = await req.request(url, options);
      if (expectBinary) {
        const buf: ArrayBuffer | null = resp.result instanceof ArrayBuffer ? resp.result : null;
        return { statusCode: resp.responseCode, bodyText: '', bodyBytes: buf };
      }
      const text: string = typeof resp.result === 'string' ? resp.result : String(resp.result);
      return { statusCode: resp.responseCode, bodyText: text, bodyBytes: null };
    } finally {
      if (cancelToken !== undefined) {
        cancelToken.removeOnCancel(abortFn);
      }
      if (req !== null) {
        try {
          req.destroy();
        } catch (_e) {
          // Ignore
        }
      }
    }
  }

  private async ensureRemoteDir(
    settings: GlobalSettings,
    relDir: string,
    cancelToken?: CancelToken
  ): Promise<void> {
    const clean: string = normalizeWebDavRemotePath(relDir);
    const segs: string[] = clean.split('/');
    let cur: string = '';
    for (let i = 0; i < segs.length; i++) {
      const seg: string = segs[i];
      if (seg.length === 0) {
        continue;
      }
      cur = cur.length > 0 ? cur + '/' + seg : seg;
      const url: string = this.buildUrl(settings.webDavUrl, cur) + '/';
      const resp: RawWebDavResponse = await this.requestRaw(
        'MKCOL',
        url,
        this.buildAuthHeaders(settings),
        undefined,
        false,
        cancelToken
      );
      if (
        resp.statusCode !== 200 &&
        resp.statusCode !== 201 &&
        resp.statusCode !== 204 &&
        resp.statusCode !== 301 &&
        resp.statusCode !== 405 &&
        resp.statusCode !== 409
      ) {
        throw new Error('创建远程目录失败 (HTTP ' + resp.statusCode.toString() + '): ' + cur);
      }
    }
  }

  private async listRemoteRecursive(
    settings: GlobalSettings,
    remoteGameRel: string,
    cancelToken?: CancelToken
  ): Promise<WebDavRemoteEntry[]> {
    const files: WebDavRemoteEntry[] = [];
    const queue: string[] = [remoteGameRel];
    const visited: Set<string> = new Set<string>();
    const rootUrlPath: string = extractUrlPath(this.buildUrl(settings.webDavUrl, remoteGameRel));
    let cleanRootPath: string = rootUrlPath;
    while (cleanRootPath.length > 1 && cleanRootPath.endsWith('/')) {
      cleanRootPath = cleanRootPath.substring(0, cleanRootPath.length - 1);
    }

    while (queue.length > 0) {
      const dirRel: string = queue.shift() as string;
      if (visited.has(dirRel)) {
        continue;
      }
      visited.add(dirRel);
      const dirUrl: string = this.buildUrl(settings.webDavUrl, dirRel) + '/';
      const basePath: string = extractUrlPath(dirUrl);
      const body: string =
        '<?xml version="1.0" encoding="utf-8"?>' +
        '<d:propfind xmlns:d="DAV:"><d:prop><d:resourcetype/><d:getcontentlength/><d:getetag/><d:getlastmodified/></d:prop></d:propfind>';
      const resp: RawWebDavResponse = await this.requestRaw(
        'PROPFIND',
        dirUrl,
        this.buildAuthHeaders(settings, {
          'Depth': '1',
          'Content-Type': 'application/xml; charset=utf-8'
        }),
        body,
        false,
        cancelToken
      );
      if (resp.statusCode === 404) {
        continue;
      }
      if (resp.statusCode !== 207 && (resp.statusCode < 200 || resp.statusCode >= 300)) {
        throw new Error('读取 WebDAV 目录失败 (HTTP ' + resp.statusCode.toString() + ')');
      }
      const entries: WebDavRemoteEntry[] = parsePropfindXml(resp.bodyText, basePath);
      for (let i = 0; i < entries.length; i++) {
        const e: WebDavRemoteEntry = entries[i];
        const childRelFromGame: string = dirRel === remoteGameRel
          ? e.relativePath
          : dirRel.substring(remoteGameRel.length + 1) + '/' + e.relativePath;
        if (e.isDirectory) {
          queue.push(dirRel + '/' + e.relativePath);
        } else {
          files.push({
            href: e.href,
            relativePath: childRelFromGame,
            isDirectory: false,
            contentLength: e.contentLength,
            etag: e.etag,
            lastModifiedMs: e.lastModifiedMs
          });
        }
      }
    }
    return files;
  }

  public async testConnection(settingsOverride?: GlobalSettings): Promise<string> {
    const settings: GlobalSettings = settingsOverride !== undefined
      ? settingsOverride
      : SettingsService.getInstance().getGlobalSettings();
    const baseUrl: string = normalizeWebDavUrl(settings.webDavUrl);
    const proto: SyncProtocol = settings.syncProtocol !== undefined ? settings.syncProtocol : 'webdav';
    if (proto !== 'webdav') {
      if (baseUrl.length === 0) {
        throw new Error('请填写有效的 ' + syncProtocolLabel(proto) + ' 服务器地址');
      }
      const remoteRoot: string = '/' + normalizeWebDavRemotePath(settings.webDavRemotePath);
      const res: NativeSyncResult = await alicehub.syncTestConnection(
        proto,
        baseUrl,
        settings.webDavUsername.trim(),
        settings.webDavPassword,
        remoteRoot,
        settings.syncSmbDomain.trim(),
        settings.syncSshPrivateKey,
        settings.syncTlsInsecure === true
      );
      if (!res.ok) {
        throw new Error(res.error.length > 0 ? res.error : syncProtocolLabel(proto) + ' 连接失败');
      }
      return syncProtocolLabel(proto) + ' 连接成功';
    }
    if (baseUrl.length === 0 || (!baseUrl.startsWith('http://') && !baseUrl.startsWith('https://'))) {
      throw new Error('请填写有效的 WebDAV 服务器地址 (http:// 或 https://)');
    }
    const remoteRoot: string = normalizeWebDavRemotePath(settings.webDavRemotePath);
    const rootUrl: string = this.buildUrl(baseUrl, remoteRoot) + '/';
    const resp: RawWebDavResponse = await this.requestRaw(
      'PROPFIND',
      rootUrl,
      this.buildAuthHeaders(settings, { 'Depth': '0' }),
      '<?xml version="1.0" encoding="utf-8"?><d:propfind xmlns:d="DAV:"><d:prop><d:resourcetype/></d:prop></d:propfind>',
      false
    );
    if (resp.statusCode === 404) {
      await this.ensureRemoteDir(settings, remoteRoot);
      return '连接成功，已自动创建远程目录 /' + remoteRoot;
    }
    if (resp.statusCode === 207 || (resp.statusCode >= 200 && resp.statusCode < 300)) {
      return 'WebDAV 连接成功 (HTTP ' + resp.statusCode.toString() + ')';
    }
    throw new Error('WebDAV 验证失败 (HTTP ' + resp.statusCode.toString() + ')');
  }

  private async listNativeRemoteRecursive(
    sessionId: number,
    remoteGameRel: string,
    cancelToken?: CancelToken
  ): Promise<WebDavRemoteEntry[]> {
    const files: WebDavRemoteEntry[] = [];
    const queue: string[] = [remoteGameRel];
    const visited: Set<string> = new Set<string>();
    while (queue.length > 0) {
      if (cancelToken !== undefined) {
        cancelToken.throwIfCancelled();
      }
      const dirRel: string = queue.shift() as string;
      if (visited.has(dirRel)) {
        continue;
      }
      visited.add(dirRel);
      const relPrefix: string = dirRel === remoteGameRel ? '' : dirRel.substring(remoteGameRel.length + 1);
      const res: NativeSyncListResult = await alicehub.syncListDir(sessionId, dirRel, relPrefix);
      if (res.notFound) {
        continue;
      }
      if (!res.ok) {
        throw new Error(res.error.length > 0 ? res.error : '读取远程目录失败');
      }
      let parsed: RawNativeSyncEntry[] = [];
      try {
        parsed = JSON.parse(res.entriesJson) as RawNativeSyncEntry[];
      } catch (_e) {
        parsed = [];
      }
      for (let i = 0; i < parsed.length; i++) {
        const item: RawNativeSyncEntry = parsed[i];
        const name: string = item.name !== undefined ? item.name : '';
        const relPath: string = item.relPath !== undefined ? item.relPath : '';
        if (name.length === 0 || name.startsWith('.') || !isSafeRelativePath(relPath)) {
          continue;
        }
        if (item.isDir === true) {
          queue.push(dirRel + '/' + name);
        } else {
          files.push({
            href: dirRel + '/' + name,
            relativePath: relPath,
            isDirectory: false,
            contentLength: item.size !== undefined ? item.size : 0,
            etag: item.metaTag !== undefined ? item.metaTag : '',
            lastModifiedMs: item.mtimeSec !== undefined ? item.mtimeSec * 1000 : 0
          });
        }
      }
    }
    return files;
  }

  private async syncGameSavesNative(
    settings: GlobalSettings,
    safeKey: string,
    saveDir: string,
    onProgress?: TransferProgressCallback,
    cancelToken?: CancelToken
  ): Promise<WebDavSyncSummary> {
    const proto: SyncProtocol = settings.syncProtocol;
    const protoName: string = syncProtocolLabel(proto);
    const remoteRoot: string = normalizeWebDavRemotePath(settings.webDavRemotePath);
    const remoteGameRel: string = remoteRoot + '/' + safeKey;
    if (onProgress !== undefined) {
      onProgress({ message: '正在连接 ' + protoName + ' 并检查远程目录…', completedBytes: 0, totalBytes: 0, percent: 10 });
    }
    const opened: NativeSyncOpenResult = await alicehub.syncOpenSession(
      proto,
      normalizeWebDavUrl(settings.webDavUrl),
      settings.webDavUsername.trim(),
      settings.webDavPassword,
      '/' + remoteRoot,
      settings.syncSmbDomain.trim(),
      settings.syncSshPrivateKey,
      settings.syncTlsInsecure === true
    );
    if (!opened.ok || opened.sessionId <= 0) {
      throw new Error(opened.error.length > 0 ? opened.error : '连接 ' + protoName + ' 失败');
    }
    const sid: number = opened.sessionId;
    const abortFn = (): void => {
      alicehub.syncCancelSession(sid);
    };
    if (cancelToken !== undefined) {
      cancelToken.onCancel(abortFn);
    }
    try {
      const dirRes: NativeSyncResult = await alicehub.syncEnsureDir(sid, remoteGameRel);
      if (!dirRes.ok) {
        throw new Error(dirRes.error.length > 0 ? dirRes.error : '创建远程目录失败');
      }
      const remoteList: WebDavRemoteEntry[] = await this.listNativeRemoteRecursive(sid, remoteGameRel, cancelToken);
      const remoteMap: Map<string, WebDavRemoteEntry> = new Map<string, WebDavRemoteEntry>();
      for (let i = 0; i < remoteList.length; i++) {
        remoteMap.set(remoteList[i].relativePath, remoteList[i]);
      }
      const localMap: Map<string, fs.Stat> = this.collectLocalSaves(saveDir);
      const allPaths: Set<string> = new Set<string>();
      remoteMap.forEach((_v: WebDavRemoteEntry, k: string) => allPaths.add(k));
      localMap.forEach((_v: fs.Stat, k: string) => allPaths.add(k));
      const ordered: string[] = Array.from(allPaths);
      ordered.sort();

      const summary: WebDavSyncSummary = { pushed: 0, pulled: 0, conflicts: 0, skipped: 0 };
      const totalCount: number = Math.max(1, ordered.length);

      for (let i = 0; i < ordered.length; i++) {
        if (cancelToken !== undefined) {
          cancelToken.throwIfCancelled();
        }
        const rel: string = ordered[i];
        const localPath: string = joinPath(saveDir, rel);
        const localStat: fs.Stat | undefined = localMap.get(rel);
        const remoteEntry: WebDavRemoteEntry | undefined = remoteMap.get(rel);
        const pct: number = Math.min(95, Math.max(15, Math.round(15 + (i / totalCount) * 80)));

        if (onProgress !== undefined) {
          onProgress({ message: '正在同步: ' + rel, completedBytes: i, totalBytes: ordered.length, percent: pct });
        }

        const remoteFileRel: string = remoteGameRel + '/' + rel;
        if (localStat !== undefined && remoteEntry === undefined) {
          const relParent: string = rel.includes('/') ? rel.substring(0, rel.lastIndexOf('/')) : '';
          if (relParent.length > 0) {
            const pRes: NativeSyncResult = await alicehub.syncEnsureDir(sid, remoteGameRel + '/' + relParent);
            if (!pRes.ok) {
              throw new Error(pRes.error.length > 0 ? pRes.error : '创建远程目录失败');
            }
          }
          const bytes: ArrayBuffer = this.readLocalFileBytes(localPath);
          const upRes: NativeSyncUploadResult = await alicehub.syncUpload(sid, remoteFileRel, bytes, '', false);
          if (!upRes.ok) {
            throw new Error('上传存档失败 (' + rel + '): ' + upRes.error);
          }
          summary.pushed += 1;
        } else if (localStat === undefined && remoteEntry !== undefined) {
          const dlRes: NativeSyncDownloadResult = await alicehub.syncDownload(sid, remoteFileRel);
          if (!dlRes.ok || dlRes.data === null) {
            throw new Error('下载存档失败 (' + rel + '): ' + dlRes.error);
          }
          this.writeLocalFileBytes(localPath, dlRes.data);
          summary.pulled += 1;
        } else if (localStat !== undefined && remoteEntry !== undefined) {
          const localMs: number = localStat.mtime * 1000;
          const remoteMs: number = remoteEntry.lastModifiedMs;
          if (localStat.size === remoteEntry.contentLength && remoteMs > 0 && Math.abs(localMs - remoteMs) < 3000) {
            summary.skipped += 1;
            continue;
          }
          if (remoteMs > localMs + 2000) {
            const dlRes: NativeSyncDownloadResult = await alicehub.syncDownload(sid, remoteFileRel);
            if (dlRes.ok && dlRes.data !== null) {
              const localSha: string = isFilePath(localPath) ? computeFileSha256Sync(localPath) : '';
              const tmpPath: string = localPath + '.sync_tmp';
              this.writeLocalFileBytes(tmpPath, dlRes.data);
              const remoteSha: string = computeFileSha256Sync(tmpPath);
              if (localSha === remoteSha) {
                try {
                  fs.unlinkSync(tmpPath);
                } catch (_e) {
                  // Ignore
                }
                summary.skipped += 1;
              } else {
                try {
                  fs.renameSync(localPath, localPath + '.conflict.' + Date.now().toString());
                } catch (_e) {
                  // Ignore
                }
                fs.renameSync(tmpPath, localPath);
                summary.pulled += 1;
              }
            }
          } else {
            const bytes: ArrayBuffer = this.readLocalFileBytes(localPath);
            const upRes: NativeSyncUploadResult = await alicehub.syncUpload(
              sid,
              remoteFileRel,
              bytes,
              remoteEntry.etag,
              false
            );
            if (!upRes.ok) {
              hilog.warn(LOG_DOMAIN, LOG_TAG, 'Native upload %{public}s failed: %{public}s', rel, upRes.error);
              summary.conflicts += 1;
            } else {
              summary.pushed += 1;
            }
          }
        }
      }

      if (onProgress !== undefined) {
        onProgress({
          message: '同步完成',
          completedBytes: ordered.length,
          totalBytes: ordered.length,
          percent: 100
        });
      }
      return summary;
    } finally {
      if (cancelToken !== undefined) {
        cancelToken.removeOnCancel(abortFn);
      }
      alicehub.syncCloseSession(sid);
    }
  }

  private readLocalFileBytes(filePath: string): ArrayBuffer {
    let file: fs.File | null = null;
    try {
      const st: fs.Stat = fs.statSync(filePath);
      const size: number = st.size;
      const buf: ArrayBuffer = new ArrayBuffer(size);
      if (size > 0) {
        file = fs.openSync(filePath, fs.OpenMode.READ_ONLY);
        fs.readSync(file.fd, buf);
      }
      return buf;
    } finally {
      if (file !== null) {
        try {
          fs.closeSync(file.fd);
        } catch (_e) {
          // Ignore
        }
      }
    }
  }

  private writeLocalFileBytes(filePath: string, data: ArrayBuffer): void {
    ensureDirSync(parentDir(filePath));
    let file: fs.File | null = null;
    try {
      file = fs.openSync(filePath, fs.OpenMode.READ_WRITE | fs.OpenMode.CREATE | fs.OpenMode.TRUNC);
      if (data.byteLength > 0) {
        fs.writeSync(file.fd, data);
      }
    } finally {
      if (file !== null) {
        try {
          fs.closeSync(file.fd);
        } catch (_e) {
          // Ignore
        }
      }
    }
  }

  private collectLocalSaves(saveDir: string): Map<string, fs.Stat> {
    const out: Map<string, fs.Stat> = new Map<string, fs.Stat>();
    if (!isDirectoryPath(saveDir)) {
      return out;
    }
    const walk = (dir: string, prefix: string): void => {
      let names: string[] = [];
      try {
        names = fs.listFileSync(dir);
      } catch (_e) {
        return;
      }
      for (let i = 0; i < names.length; i++) {
        const name: string = names[i];
        if (name.startsWith('.') || name.includes('.conflict.')) {
          continue;
        }
        const full: string = joinPath(dir, name);
        const rel: string = prefix.length > 0 ? prefix + '/' + name : name;
        try {
          const st: fs.Stat = fs.statSync(full);
          if (st.isDirectory()) {
            walk(full, rel);
          } else if (st.isFile()) {
            out.set(rel, st);
          }
        } catch (_e) {
          // Skip unreadable entry
        }
      }
    };
    walk(saveDir, '');
    return out;
  }

  public async syncGameSaves(
    gameSaveKey: string,
    saveDir: string,
    onProgress?: TransferProgressCallback,
    cancelToken?: CancelToken
  ): Promise<WebDavSyncSummary> {
    const settings: GlobalSettings = SettingsService.getInstance().getGlobalSettings();
    if (!this.isConfigured(settings)) {
      throw new Error('请先在设置中配置存档同步服务器地址');
    }
    const safeKey: string = gameSaveKey.trim().replace(/[\\/:*?"<>|]/g, '_');
    if (safeKey.length === 0) {
      throw new Error('无效的游戏存档标识');
    }
    ensureDirSync(saveDir);

    if (settings.syncProtocol !== undefined && settings.syncProtocol !== 'webdav') {
      return this.syncGameSavesNative(settings, safeKey, saveDir, onProgress, cancelToken);
    }

    const remoteRoot: string = normalizeWebDavRemotePath(settings.webDavRemotePath);
    const remoteGameRel: string = remoteRoot + '/' + safeKey;
    if (onProgress !== undefined) {
      onProgress({ message: '正在连接 WebDAV 并检查远程目录…', completedBytes: 0, totalBytes: 0, percent: 10 });
    }
    await this.ensureRemoteDir(settings, remoteGameRel, cancelToken);

    const remoteList: WebDavRemoteEntry[] = await this.listRemoteRecursive(settings, remoteGameRel, cancelToken);
    const remoteMap: Map<string, WebDavRemoteEntry> = new Map<string, WebDavRemoteEntry>();
    for (let i = 0; i < remoteList.length; i++) {
      remoteMap.set(remoteList[i].relativePath, remoteList[i]);
    }
    const localMap: Map<string, fs.Stat> = this.collectLocalSaves(saveDir);

    const allPaths: Set<string> = new Set<string>();
    remoteMap.forEach((_v: WebDavRemoteEntry, k: string) => allPaths.add(k));
    localMap.forEach((_v: fs.Stat, k: string) => allPaths.add(k));
    const ordered: string[] = Array.from(allPaths);
    ordered.sort();

    const summary: WebDavSyncSummary = { pushed: 0, pulled: 0, conflicts: 0, skipped: 0 };
    const totalCount: number = Math.max(1, ordered.length);

    for (let i = 0; i < ordered.length; i++) {
      if (cancelToken !== undefined) {
        cancelToken.throwIfCancelled();
      }
      const rel: string = ordered[i];
      const localPath: string = joinPath(saveDir, rel);
      const localStat: fs.Stat | undefined = localMap.get(rel);
      const remoteEntry: WebDavRemoteEntry | undefined = remoteMap.get(rel);
      const pct: number = Math.min(95, Math.max(15, Math.round(15 + (i / totalCount) * 80)));

      if (onProgress !== undefined) {
        onProgress({ message: '正在同步: ' + rel, completedBytes: i, totalBytes: ordered.length, percent: pct });
      }

      if (localStat !== undefined && remoteEntry === undefined) {
        const relParent: string = rel.includes('/') ? rel.substring(0, rel.lastIndexOf('/')) : '';
        if (relParent.length > 0) {
          await this.ensureRemoteDir(settings, remoteGameRel + '/' + relParent, cancelToken);
        }
        const bytes: ArrayBuffer = this.readLocalFileBytes(localPath);
        const putResp: RawWebDavResponse = await this.requestRaw(
          'PUT',
          this.buildUrl(settings.webDavUrl, remoteGameRel + '/' + rel),
          this.buildAuthHeaders(settings, { 'Content-Type': 'application/octet-stream' }),
          bytes,
          false,
          cancelToken
        );
        if (putResp.statusCode < 200 || putResp.statusCode >= 300) {
          throw new Error('上传存档失败 (' + rel + ', HTTP ' + putResp.statusCode.toString() + ')');
        }
        summary.pushed += 1;
      } else if (localStat === undefined && remoteEntry !== undefined) {
        const getResp: RawWebDavResponse = await this.requestRaw(
          'GET',
          this.buildUrl(settings.webDavUrl, remoteGameRel + '/' + rel),
          this.buildAuthHeaders(settings),
          undefined,
          true,
          cancelToken
        );
        if (getResp.statusCode < 200 || getResp.statusCode >= 300 || getResp.bodyBytes === null) {
          throw new Error('下载存档失败 (' + rel + ', HTTP ' + getResp.statusCode.toString() + ')');
        }
        this.writeLocalFileBytes(localPath, getResp.bodyBytes);
        summary.pulled += 1;
      } else if (localStat !== undefined && remoteEntry !== undefined) {
        const localMs: number = localStat.mtime * 1000;
        const remoteMs: number = remoteEntry.lastModifiedMs;
        if (localStat.size === remoteEntry.contentLength && Math.abs(localMs - remoteMs) < 3000) {
          summary.skipped += 1;
          continue;
        }
        if (remoteMs > localMs + 2000) {
          const getResp: RawWebDavResponse = await this.requestRaw(
            'GET',
            this.buildUrl(settings.webDavUrl, remoteGameRel + '/' + rel),
            this.buildAuthHeaders(settings),
            undefined,
            true,
            cancelToken
          );
          if (getResp.statusCode >= 200 && getResp.statusCode < 300 && getResp.bodyBytes !== null) {
            const localSha: string = isFilePath(localPath) ? computeFileSha256Sync(localPath) : '';
            const tmpPath: string = localPath + '.webdav_tmp';
            this.writeLocalFileBytes(tmpPath, getResp.bodyBytes);
            const remoteSha: string = computeFileSha256Sync(tmpPath);
            if (localSha === remoteSha) {
              try {
                fs.unlinkSync(tmpPath);
              } catch (_e) {
                // Ignore
              }
              summary.skipped += 1;
            } else {
              // Preserve local copy if significantly different
              try {
                fs.renameSync(localPath, localPath + '.conflict.' + Date.now().toString());
              } catch (_e) {
                // Ignore backup error
              }
              fs.renameSync(tmpPath, localPath);
              summary.pulled += 1;
            }
          }
        } else {
          const bytes: ArrayBuffer = this.readLocalFileBytes(localPath);
          const putResp: RawWebDavResponse = await this.requestRaw(
            'PUT',
            this.buildUrl(settings.webDavUrl, remoteGameRel + '/' + rel),
            this.buildAuthHeaders(settings, { 'Content-Type': 'application/octet-stream' }),
            bytes,
            false,
            cancelToken
          );
          if (putResp.statusCode < 200 || putResp.statusCode >= 300) {
            hilog.warn(LOG_DOMAIN, LOG_TAG, 'PUT %{public}s failed HTTP %{public}d', rel, putResp.statusCode);
            summary.conflicts += 1;
          } else {
            summary.pushed += 1;
          }
        }
      }
    }

    if (onProgress !== undefined) {
      onProgress({
        message: '同步完成',
        completedBytes: ordered.length,
        totalBytes: ordered.length,
        percent: 100
      });
    }
    return summary;
  }
}
