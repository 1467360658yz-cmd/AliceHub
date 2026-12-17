import { fileIo as fs, fileUri } from '@kit.CoreFileKit';
import { util } from '@kit.ArkTS';
import { cryptoFramework } from '@kit.CryptoArchitectureKit';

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
  const file: fs.File = fs.openSync(
    filePath,
    fs.OpenMode.READ_WRITE | fs.OpenMode.CREATE | fs.OpenMode.TRUNC
  );
  try {
    const buf: ArrayBuffer = bytes.buffer.slice(bytes.byteOffset, bytes.byteOffset + bytes.byteLength);
    fs.writeSync(file.fd, buf);
  } finally {
    fs.closeSync(file.fd);
  }
}

export function copyFileStreamSync(srcPathOrUri: string, destPath: string): number {
  ensureDirSync(parentDir(destPath));
  const srcFile: fs.File = fs.openSync(srcPathOrUri, fs.OpenMode.READ_ONLY);
  const dstFile: fs.File = fs.openSync(
    destPath,
    fs.OpenMode.READ_WRITE | fs.OpenMode.CREATE | fs.OpenMode.TRUNC
  );
  let totalBytes: number = 0;
  try {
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
    try {
      fs.closeSync(srcFile.fd);
    } catch (_e) {
      // Ignore
    }
    try {
      fs.closeSync(dstFile.fd);
    } catch (_e) {
      // Ignore
    }
  }
  return totalBytes;
}

export function copyFileToUriSync(srcPath: string, destUri: string): number {
  const srcFile: fs.File = fs.openSync(srcPath, fs.OpenMode.READ_ONLY);
  const dstFile: fs.File = fs.openSync(destUri, fs.OpenMode.READ_WRITE | fs.OpenMode.TRUNC);
  let totalBytes: number = 0;
  try {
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
    try {
      fs.closeSync(srcFile.fd);
    } catch (_e) {
      // Ignore
    }
    try {
      fs.closeSync(dstFile.fd);
    } catch (_e) {
      // Ignore
    }
  }
  return totalBytes;
}

export function uriToLocalPath(rawUri: string): string {
  try {
    if (rawUri.startsWith('file://')) {
      const parsed: fileUri.FileUri = new fileUri.FileUri(rawUri);
      return parsed.path;
    }
  } catch (_err) {
    // Fall through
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
  const md: cryptoFramework.Md = cryptoFramework.createMd('SHA256');
  const file: fs.File = fs.openSync(filePath, fs.OpenMode.READ_ONLY);
  try {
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
    fs.closeSync(file.fd);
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
