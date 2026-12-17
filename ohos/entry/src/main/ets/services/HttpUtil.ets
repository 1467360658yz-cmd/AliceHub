import { http } from '@kit.NetworkKit';
import { fileIo as fs } from '@kit.CoreFileKit';
import { cryptoFramework } from '@kit.CryptoArchitectureKit';
import { CancelToken, ALICEHUB_CDN_ORIGIN } from '../model/Types';
import { bytesToHexLower, ensureDirSync, parentDir, removeRecursiveSync } from './FileUtil';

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

export async function downloadFileToPath(
  url: string,
  destPath: string,
  expectedSize: number,
  expectedSha256: string,
  onProgress?: (receivedBytes: number, totalBytes: number) => void,
  cancelToken?: CancelToken
): Promise<StreamDownloadResult> {
  const effectiveUrl: string = canonicalCdnUrl(url);
  ensureDirSync(parentDir(destPath));
  const partPath: string = destPath + '.part';
  const maxAttempts: number = 3;
  let lastError: Error = new Error('下载失败');

  for (let attempt = 0; attempt < maxAttempts; attempt++) {
    if (cancelToken !== undefined) {
      cancelToken.throwIfCancelled();
    }
    removeRecursiveSync(partPath);
    let req: http.HttpRequest | null = null;
    let outFile: fs.File | null = null;
    let fileClosed: boolean = false;
    let written: number = 0;
    let writeErrorMsg: string = '';
    let lastEmitMs: number = 0;

    const closeOut = (): void => {
      if (!fileClosed && outFile !== null) {
        fileClosed = true;
        try {
          fs.closeSync(outFile.fd);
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

    try {
      req = http.createHttp();
      const md: cryptoFramework.Md = cryptoFramework.createMd('SHA256');
      outFile = fs.openSync(
        partPath,
        fs.OpenMode.READ_WRITE | fs.OpenMode.CREATE | fs.OpenMode.TRUNC
      );
      if (cancelToken !== undefined) {
        cancelToken.onCancel(abortFn);
      }

      req.on('dataReceive', (chunk: ArrayBuffer) => {
        if (writeErrorMsg.length > 0 || fileClosed || outFile === null) {
          return;
        }
        if (cancelToken !== undefined && cancelToken.isCancelled()) {
          writeErrorMsg = '操作已取消';
          return;
        }
        if (chunk.byteLength > 0) {
          try {
            fs.writeSync(outFile.fd, chunk);
            const blob: cryptoFramework.DataBlob = { data: new Uint8Array(chunk) };
            md.updateSync(blob);
            written += chunk.byteLength;
            if (onProgress !== undefined) {
              const now: number = Date.now();
              if (now - lastEmitMs >= 80) {
                lastEmitMs = now;
                onProgress(written, expectedSize > 0 ? expectedSize : written);
              }
            }
          } catch (ioErr) {
            writeErrorMsg = ioErr instanceof Error ? ioErr.message : String(ioErr);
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
      closeOut();

      if (cancelToken !== undefined && cancelToken.isCancelled()) {
        removeRecursiveSync(partPath);
        throw new Error('操作已取消');
      }
      if (writeErrorMsg.length > 0) {
        throw new Error(writeErrorMsg);
      }
      if (statusCode !== 200) {
        if (isRetryableStatus(statusCode) && attempt + 1 < maxAttempts) {
          lastError = new Error('下载失败 (HTTP ' + statusCode.toString() + ')');
          removeRecursiveSync(partPath);
          await delayMs((attempt + 1) * 700);
          continue;
        }
        removeRecursiveSync(partPath);
        throw new Error('下载失败 (HTTP ' + statusCode.toString() + ')');
      }
      if (expectedSize > 0 && written !== expectedSize) {
        removeRecursiveSync(partPath);
        throw new Error('文件大小校验失败: 预期 ' + expectedSize.toString() + ' 字节，实际 ' + written.toString() + ' 字节');
      }

      const digest: cryptoFramework.DataBlob = md.digestSync();
      const actualSha: string = bytesToHexLower(digest.data);
      const wantSha: string = expectedSha256.trim().toLowerCase();
      if (wantSha.length === 64 && actualSha !== wantSha) {
        removeRecursiveSync(partPath);
        throw new Error('文件 SHA-256 完整性校验失败');
      }

      removeRecursiveSync(destPath);
      fs.renameSync(partPath, destPath);
      if (onProgress !== undefined) {
        onProgress(written, expectedSize > 0 ? expectedSize : written);
      }
      return {
        bytesWritten: written,
        sha256: actualSha
      };
    } catch (err) {
      closeOut();
      removeRecursiveSync(partPath);
      if (cancelToken !== undefined && cancelToken.isCancelled()) {
        throw new Error('操作已取消');
      }
      lastError = err instanceof Error ? err : new Error(String(err));
      if (attempt + 1 >= maxAttempts) {
        throw lastError;
      }
      await delayMs((attempt + 1) * 700);
    } finally {
      closeOut();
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
