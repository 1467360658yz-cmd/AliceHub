import { http } from '@kit.NetworkKit';
import { fileIo as fs } from '@kit.CoreFileKit';
import { cryptoFramework } from '@kit.CryptoArchitectureKit';
import { CancelToken, ALICEHUB_CDN_ORIGIN } from '../model/Types';
import { bytesToHexLower, parentDir, removeRecursiveAsync } from './FileUtil';

const MAX_WRITE_COALESCE_BYTES: number = 256 * 1024;
const HTTP_RAW_MAX_BYTES: number = 16 * 1024 * 1024;

export interface HttpTextResponse {
  statusCode: number;
  body: string;
}

export interface StreamDownloadResult {
  bytesWritten: number;
  sha256: string;
}

export function canonicalCdnUrl(rawUrl: string): string {
  const prefix: string = ALICEHUB_CDN_ORIGIN + '/';
  if (!rawUrl.startsWith(prefix)) {
    return rawUrl;
  }
  const rest: string = rawUrl.substring(prefix.length);
  if (rest.startsWith('cn/')) {
    return prefix + rest.substring(3);
  }
  return rawUrl;
}

function isRetryableStatus(code: number): boolean {
  return code === 408 || code === 429 || (code >= 500 && code <= 599);
}

function delayMs(ms: number): Promise<void> {
  return new Promise<void>((resolve: () => void) => {
    setTimeout(() => {
      resolve();
    }, ms);
  });
}

export async function httpGetText(
  url: string,
  timeoutMs: number = 20000,
  maxAttempts: number = 3,
  acceptHeader: string = 'application/json',
  cancelToken?: CancelToken
): Promise<HttpTextResponse> {
  const attempts: number = Math.max(1, maxAttempts);
  let lastError: Error = new Error('网络请求失败');

  for (let attempt = 0; attempt < attempts; attempt++) {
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
      const headers: Record<string, string> = {
        'User-Agent': 'AliceHub',
        'Accept': acceptHeader,
        'Accept-Encoding': 'identity'
      };
      const options: http.HttpRequestOptions = {
        method: http.RequestMethod.GET,
        header: headers,
        connectTimeout: timeoutMs,
        readTimeout: timeoutMs,
        expectDataType: http.HttpDataType.STRING
      };
      const resp: http.HttpResponse = await req.request(url, options);
      const statusCode: number = resp.responseCode;
      const bodyStr: string = typeof resp.result === 'string' ? resp.result : String(resp.result);

      if (!isRetryableStatus(statusCode) || attempt + 1 >= attempts) {
        return {
          statusCode: statusCode,
          body: bodyStr
        };
      }
      lastError = new Error('HTTP ' + statusCode.toString());
    } catch (err) {
      if (cancelToken !== undefined && cancelToken.isCancelled()) {
        throw new Error('操作已取消');
      }
      lastError = err instanceof Error ? err : new Error(String(err));
      if (attempt + 1 >= attempts) {
        throw lastError;
      }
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

    await delayMs((attempt + 1) * 600);
  }
  throw lastError;
}

export async function httpPostJson(
  url: string,
  payloadJson: string,
  extraHeaders: Record<string, string>,
  timeoutMs: number = 30000,
  cancelToken?: CancelToken
): Promise<HttpTextResponse> {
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
    const headers: Record<string, string> = {
      'Content-Type': 'application/json',
      'User-Agent': 'AliceHub'
    };
    const keys: string[] = Object.keys(extraHeaders);
    for (let i = 0; i < keys.length; i++) {
      const k: string = keys[i];
      headers[k] = extraHeaders[k];
    }
    const options: http.HttpRequestOptions = {
      method: http.RequestMethod.POST,
      header: headers,
      extraData: payloadJson,
      connectTimeout: timeoutMs,
      readTimeout: timeoutMs,
      expectDataType: http.HttpDataType.STRING
    };
    const resp: http.HttpResponse = await req.request(url, options);
    const bodyStr: string = typeof resp.result === 'string' ? resp.result : String(resp.result);
    return {
      statusCode: resp.responseCode,
      body: bodyStr
    };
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

export async function httpRequestRawBytes(
  url: string,
  isPost: boolean,
  body: ArrayBuffer | null,
  activeRequests: Map<number, http.HttpRequest>,
  reqId: number
): Promise<ArrayBuffer | null> {
  if (!url.startsWith('http://') && !url.startsWith('https://')) {
    return null;
  }
  let req: http.HttpRequest | null = null;
  try {
    req = http.createHttp();
    activeRequests.set(reqId, req);
    const headers: Record<string, string> = {
      'User-Agent': 'AliceHub',
      'Accept-Encoding': 'identity'
    };
    if (isPost) {
      headers['Content-Type'] = 'application/x-www-form-urlencoded';
    }
    const options: http.HttpRequestOptions = {
      method: isPost ? http.RequestMethod.POST : http.RequestMethod.GET,
      header: headers,
      connectTimeout: 5000,
      readTimeout: 12000,
      expectDataType: http.HttpDataType.ARRAY_BUFFER
    };
    if (isPost && body !== null) {
      options.extraData = body;
    }
    const resp: http.HttpResponse = await req.request(url, options);
    const code: number = resp.responseCode;
    if (code < 200 || code >= 300) {
      return null;
    }
    if (resp.result instanceof ArrayBuffer) {
      if (resp.result.byteLength > HTTP_RAW_MAX_BYTES) {
        return null;
      }
      return resp.result;
    }
    return new ArrayBuffer(0);
  } catch (_err) {
    return null;
  } finally {
    if (activeRequests.get(reqId) === req) {
      activeRequests.delete(reqId);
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

async function ensureDirAsync(dirPath: string): Promise<void> {
  if (dirPath.length === 0) {
    return;
  }
  try {
    if (await fs.access(dirPath)) {
      return;
    }
  } catch (_err) {
    // Directory does not exist yet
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
    let exists: boolean = false;
    try {
      exists = await fs.access(current);
    } catch (_e) {
      exists = false;
    }
    if (!exists) {
      try {
        await fs.mkdir(current);
      } catch (_mkErr) {
        let isDir: boolean = false;
        try {
          const st: fs.Stat = await fs.stat(current);
          isDir = st.isDirectory();
        } catch (_stErr) {
          isDir = false;
        }
        if (!isDir) {
          throw new Error('无法创建目录: ' + current);
        }
      }
    }
  }
}

async function writeBufferFullyAsync(fd: number, data: ArrayBuffer): Promise<void> {
  const total: number = data.byteLength;
  let offset: number = 0;
  while (offset < total) {
    const slice: ArrayBuffer = offset === 0 ? data : data.slice(offset);
    const writtenNow: number = await fs.write(fd, slice);
    if (writtenNow <= 0) {
      throw new Error('磁盘写入失败');
    }
    offset += writtenNow;
  }
}

export async function downloadFileToPath(
  url: string,
  destPath: string,
  expectedSize: number,
  expectedSha256: string,
  onProgress?: (receivedBytes: number, totalBytes: number) => void,
  cancelToken?: CancelToken
): Promise<StreamDownloadResult> {
  const effectiveUrl: string = canonicalCdnUrl(url);
  await ensureDirAsync(parentDir(destPath));
  const partPath: string = destPath + '.part';
  const maxAttempts: number = 3;
  let lastError: Error = new Error('下载失败');

  for (let attempt = 0; attempt < maxAttempts; attempt++) {
    if (cancelToken !== undefined) {
      cancelToken.throwIfCancelled();
    }
    await removeRecursiveAsync(partPath);
    let req: http.HttpRequest | null = null;
    let outFile: fs.File | null = null;
    let fileClosed: boolean = false;
    let written: number = 0;
    let writeErrorMsg: string = '';
    let lastEmitMs: number = 0;

    const pendingChunks: ArrayBuffer[] = [];
    let queueHead: number = 0;
    let pumpActive: boolean = false;
    let streamStopped: boolean = false;
    let pumpPromise: Promise<void> = Promise.resolve();

    const closeOutAsync = async (): Promise<void> => {
      if (!fileClosed && outFile !== null) {
        fileClosed = true;
        const fdToClose: number = outFile.fd;
        outFile = null;
        try {
          await fs.close(fdToClose);
        } catch (_e) {
          // Ignore
        }
      }
    };

    const abortFn = (): void => {
      if (req !== null) {
        try {
          req.destroy();
        } catch (_e) {
          // Ignore
        }
      }
    };

    const takeNextBatch = (): ArrayBuffer | null => {
      if (queueHead >= pendingChunks.length) {
        pendingChunks.length = 0;
        queueHead = 0;
        return null;
      }
      const first: ArrayBuffer = pendingChunks[queueHead];
      queueHead += 1;
      if (first.byteLength >= MAX_WRITE_COALESCE_BYTES || queueHead >= pendingChunks.length) {
        if (queueHead >= pendingChunks.length) {
          pendingChunks.length = 0;
          queueHead = 0;
        }
        return first;
      }
      const batchList: ArrayBuffer[] = [first];
      let totalLen: number = first.byteLength;
      while (
        queueHead < pendingChunks.length &&
        totalLen + pendingChunks[queueHead].byteLength <= MAX_WRITE_COALESCE_BYTES
      ) {
        const nextBuf: ArrayBuffer = pendingChunks[queueHead];
        queueHead += 1;
        batchList.push(nextBuf);
        totalLen += nextBuf.byteLength;
      }
      if (queueHead >= pendingChunks.length) {
        pendingChunks.length = 0;
        queueHead = 0;
      }
      if (batchList.length === 1) {
        return first;
      }
      const merged: Uint8Array = new Uint8Array(totalLen);
      let pos: number = 0;
      for (let i = 0; i < batchList.length; i++) {
        const part: Uint8Array = new Uint8Array(batchList[i]);
        merged.set(part, pos);
        pos += part.byteLength;
      }
      return merged.buffer;
    };

    try {
      req = http.createHttp();
      const md: cryptoFramework.Md = cryptoFramework.createMd('SHA256');
      outFile = await fs.open(
        partPath,
        fs.OpenMode.READ_WRITE | fs.OpenMode.CREATE | fs.OpenMode.TRUNC
      );
      if (cancelToken !== undefined) {
        cancelToken.onCancel(abortFn);
      }

      // Serialized async pump: offloads disk writes (fs.write) and SHA-256
      // updates (md.update) onto native worker threads while preserving strict
      // FIFO chunk order for both the output file and the digest.
      const drainPendingChunks = async (): Promise<void> => {
        try {
          while (true) {
            const batch: ArrayBuffer | null = takeNextBatch();
            if (batch === null) {
              break;
            }
            if (streamStopped || writeErrorMsg.length > 0 || fileClosed || outFile === null) {
              pendingChunks.length = 0;
              queueHead = 0;
              break;
            }
            if (cancelToken !== undefined && cancelToken.isCancelled()) {
              writeErrorMsg = '操作已取消';
              pendingChunks.length = 0;
              queueHead = 0;
              abortFn();
              break;
            }
            try {
              await writeBufferFullyAsync(outFile.fd, batch);
              const blob: cryptoFramework.DataBlob = { data: new Uint8Array(batch) };
              await md.update(blob);
              written += batch.byteLength;
              if (onProgress !== undefined) {
                const now: number = Date.now();
                if (now - lastEmitMs >= 80) {
                  lastEmitMs = now;
                  onProgress(written, expectedSize > 0 ? expectedSize : written);
                }
              }
            } catch (ioErr) {
              writeErrorMsg = ioErr instanceof Error ? ioErr.message : String(ioErr);
              pendingChunks.length = 0;
              queueHead = 0;
              abortFn();
              break;
            }
          }
        } finally {
          pumpActive = false;
          if (!streamStopped && queueHead < pendingChunks.length && writeErrorMsg.length === 0 && !fileClosed && outFile !== null) {
            pumpActive = true;
            pumpPromise = drainPendingChunks();
          }
        }
      };

      const drainAllWrites = async (): Promise<void> => {
        while (true) {
          if (pumpActive) {
            await pumpPromise;
            continue;
          }
          if (
            !streamStopped &&
            queueHead < pendingChunks.length &&
            writeErrorMsg.length === 0 &&
            !fileClosed &&
            outFile !== null
          ) {
            pumpActive = true;
            pumpPromise = drainPendingChunks();
            await pumpPromise;
            continue;
          }
          break;
        }
      };

      req.on('dataReceive', (chunk: ArrayBuffer) => {
        if (streamStopped || writeErrorMsg.length > 0 || fileClosed || outFile === null) {
          return;
        }
        if (cancelToken !== undefined && cancelToken.isCancelled()) {
          writeErrorMsg = '操作已取消';
          abortFn();
          return;
        }
        if (chunk.byteLength > 0) {
          pendingChunks.push(chunk);
          if (!pumpActive) {
            pumpActive = true;
            pumpPromise = drainPendingChunks();
          }
        }
      });

      const headers: Record<string, string> = {
        'User-Agent': 'AliceHub',
        'Accept-Encoding': 'identity'
      };
      const options: http.HttpRequestOptions = {
        method: http.RequestMethod.GET,
        header: headers,
        connectTimeout: 25000,
        readTimeout: 60000
      };
      const statusCode: number = await req.requestInStream(effectiveUrl, options);
      await drainAllWrites();
      await closeOutAsync();

      if (cancelToken !== undefined && cancelToken.isCancelled()) {
        await removeRecursiveAsync(partPath);
        throw new Error('操作已取消');
      }
      if (writeErrorMsg.length > 0) {
        throw new Error(writeErrorMsg);
      }
      if (statusCode !== 200) {
        if (isRetryableStatus(statusCode) && attempt + 1 < maxAttempts) {
          lastError = new Error('下载失败 (HTTP ' + statusCode.toString() + ')');
          await removeRecursiveAsync(partPath);
          await delayMs((attempt + 1) * 700);
          continue;
        }
        await removeRecursiveAsync(partPath);
        throw new Error('下载失败 (HTTP ' + statusCode.toString() + ')');
      }
      if (expectedSize > 0 && written !== expectedSize) {
        await removeRecursiveAsync(partPath);
        throw new Error('文件大小校验失败: 预期 ' + expectedSize.toString() + ' 字节，实际 ' + written.toString() + ' 字节');
      }

      const digest: cryptoFramework.DataBlob = await md.digest();
      const actualSha: string = bytesToHexLower(digest.data);
      const wantSha: string = expectedSha256.trim().toLowerCase();
      if (wantSha.length === 64 && actualSha !== wantSha) {
        await removeRecursiveAsync(partPath);
        throw new Error('文件 SHA-256 完整性校验失败');
      }

      await removeRecursiveAsync(destPath);
      await fs.rename(partPath, destPath);
      if (onProgress !== undefined) {
        onProgress(written, expectedSize > 0 ? expectedSize : written);
      }
      return {
        bytesWritten: written,
        sha256: actualSha
      };
    } catch (err) {
      streamStopped = true;
      pendingChunks.length = 0;
      queueHead = 0;
      while (pumpActive) {
        try {
          await pumpPromise;
        } catch (_pumpErr) {
          // Ignore
        }
      }
      await closeOutAsync();
      await removeRecursiveAsync(partPath);
      if (cancelToken !== undefined && cancelToken.isCancelled()) {
        throw new Error('操作已取消');
      }
      if (writeErrorMsg.length > 0) {
        lastError = new Error(writeErrorMsg);
      } else {
        lastError = err instanceof Error ? err : new Error(String(err));
      }
      if (attempt + 1 >= maxAttempts) {
        throw lastError;
      }
      await delayMs((attempt + 1) * 700);
    } finally {
      streamStopped = true;
      pendingChunks.length = 0;
      queueHead = 0;
      while (pumpActive) {
        try {
          await pumpPromise;
        } catch (_pumpErr) {
          // Ignore
        }
      }
      await closeOutAsync();
      if (cancelToken !== undefined) {
        cancelToken.removeOnCancel(abortFn);
      }
      if (req !== null) {
        try {
          req.off('dataReceive');
          req.destroy();
        } catch (_e) {
          // Ignore
        }
      }
    }
  }
  throw lastError;
}
