import { fileIo as fs, fileUri } from '@kit.CoreFileKit';
import { util } from '@kit.ArkTS';
import { cryptoFramework } from '@kit.CryptoArchitectureKit';
import { CancelToken } from '../model/Types';

export function joinPath(base: string, child: string): string {
  const cleanBase: string = base.endsWith('/') ? base.substring(0, base.length - 1) : base;
  const cleanChild: string = child.startsWith('/') ? child.substring(1) : child;
  if (cleanBase.length === 0) {
    return '/' + cleanChild;
  }
  if (cleanChild.length === 0) {
    return cleanBase;
  }
  return cleanBase + '/' + cleanChild;
}

export function pathExists(path: string): boolean {
  try {
    return fs.accessSync(path);
  } catch (_err) {
    return false;
  }
}

export function isDirectoryPath(path: string): boolean {
  try {
    if (!fs.accessSync(path)) {
      return false;
    }
    return fs.statSync(path).isDirectory();
  } catch (_err) {
    return false;
  }
}

export function isFilePath(path: string): boolean {
  try {
    if (!fs.accessSync(path)) {
      return false;
    }
    return fs.statSync(path).isFile();
  } catch (_err) {
    return false;
  }
}

export function ensureDirSync(dirPath: string): void {
  if (dirPath.length === 0 || pathExists(dirPath)) {
    return;
  }
  const normalized: string = dirPath.endsWith('/') ? dirPath.substring(0, dirPath.length - 1) : dirPath;
  const parts: string[] = normalized.split('/');
  let current: string = normalized.startsWith('/') ? '' : '.';
  for (let i = 0; i < parts.length; i++) {
    const seg: string = parts[i];
    if (seg.length === 0) {
      continue;
    }
    current = current + '/' + seg;
    if (!pathExists(current)) {
      try {
        fs.mkdirSync(current);
      } catch (_err) {
        if (!isDirectoryPath(current)) {
          throw new Error('无法创建目录: ' + current);
        }
      }
    }
  }
}

export function parentDir(filePath: string): string {
  const clean: string = filePath.endsWith('/') ? filePath.substring(0, filePath.length - 1) : filePath;
  const idx: number = clean.lastIndexOf('/');
  if (idx <= 0) {
    return '/';
  }
  return clean.substring(0, idx);
}

export function baseName(filePath: string): string {
  const clean: string = filePath.endsWith('/') ? filePath.substring(0, filePath.length - 1) : filePath;
  const idx: number = clean.lastIndexOf('/');
  return idx >= 0 ? clean.substring(idx + 1) : clean;
}

export function removeRecursiveSync(targetPath: string): void {
  if (!pathExists(targetPath)) {
    return;
  }
  try {
    const st: fs.Stat = fs.statSync(targetPath);
    if (st.isDirectory()) {
      const entries: string[] = fs.listFileSync(targetPath);
      for (let i = 0; i < entries.length; i++) {
        removeRecursiveSync(joinPath(targetPath, entries[i]));
      }
      fs.rmdirSync(targetPath);
    } else {
      fs.unlinkSync(targetPath);
    }
  } catch (_err) {
    // Best-effort cleanup
  }
}

export async function removeRecursiveAsync(targetPath: string): Promise<void> {
  let exists: boolean = false;
  try {
    exists = await fs.access(targetPath);
  } catch (_err) {
    return;
  }
  if (!exists) {
    return;
  }
  try {
    const st: fs.Stat = await fs.stat(targetPath);
    if (st.isDirectory()) {
      const entries: string[] = await fs.listFile(targetPath);
      for (let i = 0; i < entries.length; i++) {
        await removeRecursiveAsync(joinPath(targetPath, entries[i]));
      }
      await fs.rmdir(targetPath);
    } else {
      await fs.unlink(targetPath);
    }
  } catch (_err) {
    // Best-effort cleanup
  }
}

export function decodeUtf8(bytes: Uint8Array): string {
  const decoder: util.TextDecoder = util.TextDecoder.create('utf-8', { ignoreBOM: true });
  return decoder.decodeToString(bytes);
}

export function encodeUtf8(text: string): Uint8Array {
  const encoder: util.TextEncoder = new util.TextEncoder();
  return encoder.encodeInto(text);
}

export function readTextFileSync(filePath: string): string | null {
  if (!isFilePath(filePath)) {
    return null;
  }
  let file: fs.File | null = null;
  try {
    const st: fs.Stat = fs.statSync(filePath);
    const size: number = st.size;
    if (size <= 0) {
      return '';
    }
    file = fs.openSync(filePath, fs.OpenMode.READ_ONLY);
    const buf: ArrayBuffer = new ArrayBuffer(size);
    const bytesRead: number = fs.readSync(file.fd, buf);
    return decodeUtf8(new Uint8Array(buf, 0, bytesRead));
  } catch (_err) {
    return null;
  } finally {
    if (file !== null) {
      try {
        fs.closeSync(file.fd);
      } catch (_closeErr) {
        // Ignore
      }
    }
  }
}

export function writeTextFileSync(filePath: string, content: string): void {
  ensureDirSync(parentDir(filePath));
  const bytes: Uint8Array = encodeUtf8(content);
  let file: fs.File | null = null;
  try {
    file = fs.openSync(
      filePath,
      fs.OpenMode.READ_WRITE | fs.OpenMode.CREATE | fs.OpenMode.TRUNC
    );
    const buf: ArrayBuffer = bytes.buffer.slice(bytes.byteOffset, bytes.byteOffset + bytes.byteLength);
    fs.writeSync(file.fd, buf);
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

export function copyFileStreamSync(srcPathOrUri: string, destPath: string): number {
  ensureDirSync(parentDir(destPath));
  let srcFile: fs.File | null = null;
  let dstFile: fs.File | null = null;
  let totalBytes: number = 0;
  try {
    srcFile = fs.openSync(srcPathOrUri, fs.OpenMode.READ_ONLY);
    dstFile = fs.openSync(
      destPath,
      fs.OpenMode.READ_WRITE | fs.OpenMode.CREATE | fs.OpenMode.TRUNC
    );
    const chunkSize: number = 256 * 1024;
    const buf: ArrayBuffer = new ArrayBuffer(chunkSize);
    while (true) {
      const readLen: number = fs.readSync(srcFile.fd, buf);
      if (readLen <= 0) {
        break;
      }
      if (readLen === chunkSize) {
        fs.writeSync(dstFile.fd, buf);
      } else {
        fs.writeSync(dstFile.fd, buf.slice(0, readLen));
      }
      totalBytes += readLen;
    }
  } finally {
    if (srcFile !== null) {
      try {
        fs.closeSync(srcFile.fd);
      } catch (_e) {
        // Ignore
      }
    }
    if (dstFile !== null) {
      try {
        fs.closeSync(dstFile.fd);
      } catch (_e) {
        // Ignore
      }
    }
  }
  return totalBytes;
}

export async function copyFileStreamAsync(
  srcPathOrUri: string,
  destPath: string,
  onProgress?: (copiedBytes: number) => void,
  cancelToken?: CancelToken
): Promise<number> {
  ensureDirSync(parentDir(destPath));
  let srcFile: fs.File | null = null;
  let dstFile: fs.File | null = null;
  let totalBytes: number = 0;
  try {
    if (cancelToken !== undefined) {
      cancelToken.throwIfCancelled();
    }
    srcFile = await fs.open(srcPathOrUri, fs.OpenMode.READ_ONLY);
    dstFile = await fs.open(
      destPath,
      fs.OpenMode.READ_WRITE | fs.OpenMode.CREATE | fs.OpenMode.TRUNC
    );
    const chunkSize: number = 256 * 1024;
    const buf: ArrayBuffer = new ArrayBuffer(chunkSize);
    let lastEmitMs: number = 0;
    while (true) {
      if (cancelToken !== undefined) {
        cancelToken.throwIfCancelled();
      }
      const readLen: number = await fs.read(srcFile.fd, buf);
      if (readLen <= 0) {
        break;
      }
      if (readLen === chunkSize) {
        await fs.write(dstFile.fd, buf);
      } else {
        await fs.write(dstFile.fd, buf.slice(0, readLen));
      }
      totalBytes += readLen;
      if (onProgress !== undefined) {
        const now: number = Date.now();
        if (now - lastEmitMs >= 80) {
          lastEmitMs = now;
          onProgress(totalBytes);
        }
      }
    }
    if (onProgress !== undefined) {
      onProgress(totalBytes);
    }
  } finally {
    if (srcFile !== null) {
      try {
        await fs.close(srcFile.fd);
      } catch (_e) {
        // Ignore
      }
    }
    if (dstFile !== null) {
      try {
        await fs.close(dstFile.fd);
      } catch (_e) {
        // Ignore
      }
    }
  }
  return totalBytes;
}

export function copyFileToUriSync(srcPath: string, destUri: string): number {
  let srcFile: fs.File | null = null;
  let dstFile: fs.File | null = null;
  let totalBytes: number = 0;
  try {
    srcFile = fs.openSync(srcPath, fs.OpenMode.READ_ONLY);
    dstFile = fs.openSync(destUri, fs.OpenMode.READ_WRITE | fs.OpenMode.TRUNC);
    const chunkSize: number = 256 * 1024;
    const buf: ArrayBuffer = new ArrayBuffer(chunkSize);
    while (true) {
      const readLen: number = fs.readSync(srcFile.fd, buf);
      if (readLen <= 0) {
        break;
      }
      if (readLen === chunkSize) {
        fs.writeSync(dstFile.fd, buf);
      } else {
        fs.writeSync(dstFile.fd, buf.slice(0, readLen));
      }
      totalBytes += readLen;
    }
  } finally {
    if (srcFile !== null) {
      try {
        fs.closeSync(srcFile.fd);
      } catch (_e) {
        // Ignore
      }
    }
    if (dstFile !== null) {
      try {
        fs.closeSync(dstFile.fd);
      } catch (_e) {
        // Ignore
      }
    }
  }
  return totalBytes;
}

export async function copyFileToUriAsync(
  srcPath: string,
  destUri: string,
  cancelToken?: CancelToken
): Promise<number> {
  let srcFile: fs.File | null = null;
  let dstFile: fs.File | null = null;
  let totalBytes: number = 0;
  try {
    if (cancelToken !== undefined) {
      cancelToken.throwIfCancelled();
    }
    srcFile = await fs.open(srcPath, fs.OpenMode.READ_ONLY);
    dstFile = await fs.open(destUri, fs.OpenMode.READ_WRITE | fs.OpenMode.TRUNC);
    const chunkSize: number = 256 * 1024;
    const buf: ArrayBuffer = new ArrayBuffer(chunkSize);
    while (true) {
      if (cancelToken !== undefined) {
        cancelToken.throwIfCancelled();
      }
      const readLen: number = await fs.read(srcFile.fd, buf);
      if (readLen <= 0) {
        break;
      }
      if (readLen === chunkSize) {
        await fs.write(dstFile.fd, buf);
      } else {
        await fs.write(dstFile.fd, buf.slice(0, readLen));
      }
      totalBytes += readLen;
    }
  } finally {
    if (srcFile !== null) {
      try {
        await fs.close(srcFile.fd);
      } catch (_e) {
        // Ignore
      }
    }
    if (dstFile !== null) {
      try {
        await fs.close(dstFile.fd);
      } catch (_e) {
        // Ignore
      }
    }
  }
  return totalBytes;
}

export function uriToLocalPath(rawUri: string): string {
  if (rawUri.startsWith('/')) {
    return rawUri;
  }
  if (rawUri.startsWith('file://')) {
    try {
      const parsed: fileUri.FileUri = new fileUri.FileUri(rawUri);
      if (parsed.path && parsed.path.length > 0) {
        return parsed.path;
      }
    } catch (_err) {
      // Fall through to safe fallback decoding below
    }
    const stripped: string = rawUri.slice('file://'.length);
    const slashIdx: number = stripped.indexOf('/');
    const candidate: string = slashIdx >= 0 ? stripped.slice(slashIdx) : stripped;
    try {
      return decodeURIComponent(candidate);
    } catch (_decodeErr) {
      return candidate;
    }
  }
  if (rawUri.includes('://')) {
    try {
      return decodeURIComponent(rawUri);
    } catch (_decodeErr) {
      return rawUri;
    }
  }
  return rawUri;
}

export function shouldSkipImportedEntry(name: string): boolean {
  const lower: string = name.toLowerCase();
  return lower === '__macosx' || lower === '.ds_store' || lower === 'thumbs.db' || lower === 'desktop.ini';
}

export function copyDirectoryRecursiveSync(
  srcDir: string,
  destDir: string,
  onFileCopied?: (relPath: string, totalBytes: number) => void
): number {
  ensureDirSync(destDir);
  let totalBytes: number = 0;
  const walk = (curSrc: string, curDst: string, relPrefix: string): void => {
    const entries: string[] = fs.listFileSync(curSrc);
    for (let i = 0; i < entries.length; i++) {
      const entry: string = entries[i];
      if (shouldSkipImportedEntry(entry)) {
        continue;
      }
      const childSrc: string = joinPath(curSrc, entry);
      const childDst: string = joinPath(curDst, entry);
      const rel: string = relPrefix.length > 0 ? relPrefix + '/' + entry : entry;
      const st: fs.Stat = fs.statSync(childSrc);
      if (st.isDirectory()) {
        ensureDirSync(childDst);
        walk(childSrc, childDst, rel);
      } else if (st.isFile()) {
        const copied: number = copyFileStreamSync(childSrc, childDst);
        totalBytes += copied;
        if (onFileCopied !== undefined) {
          onFileCopied(rel, totalBytes);
        }
      }
    }
  };
  walk(srcDir, destDir, '');
  return totalBytes;
}

export async function copyDirectoryRecursiveAsync(
  srcDir: string,
  destDir: string,
  onFileCopied?: (relPath: string, totalBytes: number) => void,
  cancelToken?: CancelToken
): Promise<number> {
  ensureDirSync(destDir);
  let totalBytes: number = 0;
  const walk = async (curSrc: string, curDst: string, relPrefix: string): Promise<void> => {
    if (cancelToken !== undefined) {
      cancelToken.throwIfCancelled();
    }
    const entries: string[] = await fs.listFile(curSrc);
    for (let i = 0; i < entries.length; i++) {
      if (cancelToken !== undefined) {
        cancelToken.throwIfCancelled();
      }
      const entry: string = entries[i];
      if (shouldSkipImportedEntry(entry)) {
        continue;
      }
      const childSrc: string = joinPath(curSrc, entry);
      const childDst: string = joinPath(curDst, entry);
      const rel: string = relPrefix.length > 0 ? relPrefix + '/' + entry : entry;
      const st: fs.Stat = await fs.stat(childSrc);
      if (st.isDirectory()) {
        ensureDirSync(childDst);
        await walk(childSrc, childDst, rel);
      } else if (st.isFile()) {
        const copied: number = await copyFileStreamAsync(childSrc, childDst, undefined, cancelToken);
        totalBytes += copied;
        if (onFileCopied !== undefined) {
          onFileCopied(rel, totalBytes);
        }
      }
    }
  };
  await walk(srcDir, destDir, '');
  return totalBytes;
}

export function calculateDirSizeSync(dirPath: string): number {
  if (!isDirectoryPath(dirPath)) {
    return 0;
  }
  let total: number = 0;
  try {
    const entries: string[] = fs.listFileSync(dirPath);
    for (let i = 0; i < entries.length; i++) {
      const child: string = joinPath(dirPath, entries[i]);
      try {
        const st: fs.Stat = fs.statSync(child);
        if (st.isDirectory()) {
          total += calculateDirSizeSync(child);
        } else if (st.isFile()) {
          total += st.size;
        }
      } catch (_e) {
        // Skip unreadable entry
      }
    }
  } catch (_err) {
    // Ignore
  }
  return total;
}

export async function calculateDirSizeAsync(dirPath: string): Promise<number> {
  let exists: boolean = false;
  try {
    exists = await fs.access(dirPath);
  } catch (_err) {
    return 0;
  }
  if (!exists) {
    return 0;
  }
  try {
    const rootSt: fs.Stat = await fs.stat(dirPath);
    if (!rootSt.isDirectory()) {
      return 0;
    }
  } catch (_err) {
    return 0;
  }
  let total: number = 0;
  const stack: string[] = [dirPath];
  while (stack.length > 0) {
    const cur: string = stack.pop() as string;
    let entries: string[] = [];
    try {
      entries = await fs.listFile(cur);
    } catch (_err) {
      continue;
    }
    for (let i = 0; i < entries.length; i++) {
      const child: string = joinPath(cur, entries[i]);
      try {
        const st: fs.Stat = await fs.stat(child);
        if (st.isDirectory()) {
          stack.push(child);
        } else if (st.isFile()) {
          total += st.size;
        }
      } catch (_e) {
        // Skip unreadable entry
      }
    }
  }
  return total;
}

export function isSafeRelativePath(relPath: string): boolean {
  if (relPath.length === 0 || relPath.includes('\\') || relPath.includes(':')) {
    return false;
  }
  const parts: string[] = relPath.split('/');
  for (let i = 0; i < parts.length; i++) {
    const seg: string = parts[i];
    if (seg.length === 0 || seg === '.' || seg === '..') {
      return false;
    }
    for (let j = 0; j < seg.length; j++) {
      if (seg.charCodeAt(j) < 0x20) {
        return false;
      }
    }
  }
  return true;
}

export function sanitizeDirName(rawName: string): string {
  const cleaned: string = rawName
    .trim()
    .replace(/[\\/:*?"<>|]/g, '_')
    .replace(/^\.+/, '');
  if (cleaned.length === 0) {
    return 'Game';
  }
  return cleaned.length > 80 ? cleaned.substring(0, 80) : cleaned;
}

export function bytesToHexLower(bytes: Uint8Array): string {
  let out: string = '';
  for (let i = 0; i < bytes.length; i++) {
    const h: string = bytes[i].toString(16);
    out += h.length === 1 ? '0' + h : h;
  }
  return out;
}

export function computeFileSha256Sync(filePath: string): string {
  let file: fs.File | null = null;
  try {
    const md: cryptoFramework.Md = cryptoFramework.createMd('SHA256');
    file = fs.openSync(filePath, fs.OpenMode.READ_ONLY);
    const chunkSize: number = 256 * 1024;
    const buf: ArrayBuffer = new ArrayBuffer(chunkSize);
    while (true) {
      const readLen: number = fs.readSync(file.fd, buf);
      if (readLen <= 0) {
        break;
      }
      const view: Uint8Array = readLen === chunkSize
        ? new Uint8Array(buf)
        : new Uint8Array(buf.slice(0, readLen));
      const blob: cryptoFramework.DataBlob = { data: view };
      md.updateSync(blob);
    }
    const digest: cryptoFramework.DataBlob = md.digestSync();
    return bytesToHexLower(digest.data);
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

export async function computeFileSha256Async(filePath: string, cancelToken?: CancelToken): Promise<string> {
  let file: fs.File | null = null;
  try {
    if (cancelToken !== undefined) {
      cancelToken.throwIfCancelled();
    }
    const md: cryptoFramework.Md = cryptoFramework.createMd('SHA256');
    file = await fs.open(filePath, fs.OpenMode.READ_ONLY);
    const chunkSize: number = 256 * 1024;
    const buf: ArrayBuffer = new ArrayBuffer(chunkSize);
    while (true) {
      if (cancelToken !== undefined) {
        cancelToken.throwIfCancelled();
      }
      const readLen: number = await fs.read(file.fd, buf);
      if (readLen <= 0) {
        break;
      }
      const view: Uint8Array = readLen === chunkSize
        ? new Uint8Array(buf)
        : new Uint8Array(buf.slice(0, readLen));
      const blob: cryptoFramework.DataBlob = { data: view };
      await md.update(blob);
    }
    const digest: cryptoFramework.DataBlob = await md.digest();
    return bytesToHexLower(digest.data);
  } finally {
    if (file !== null) {
      try {
        await fs.close(file.fd);
      } catch (_e) {
        // Ignore
      }
    }
  }
}

export function isValidSha256Hex(value: string): boolean {
  if (value.length !== 64) {
    return false;
  }
  for (let i = 0; i < 64; i++) {
    const c: number = value.charCodeAt(i);
    const isDigit: boolean = c >= 48 && c <= 57;
    const isUpper: boolean = c >= 65 && c <= 70;
    const isLower: boolean = c >= 97 && c <= 102;
    if (!isDigit && !isUpper && !isLower) {
      return false;
    }
  }
  return true;
}

export function encodePathSegments(relPath: string): string {
  const parts: string[] = relPath.split('/');
  const encoded: string[] = [];
  for (let i = 0; i < parts.length; i++) {
    if (parts[i].length > 0) {
      encoded.push(encodeURIComponent(parts[i]));
    }
  }
  return encoded.join('/');
}
