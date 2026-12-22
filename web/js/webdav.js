/**
 * AliceHub Web Player — WebDAV Cloud Save Sync Client
 * Uses Android-compatible remote layout: <remotePath>/<gameSaveName>/<relPath>.
 */

import { sanitizeZipPath } from './zip.js';

export const WEBDAV_STORAGE_KEY = 'alicehub.web.webdav.v1';

export const DEFAULT_WEBDAV_SETTINGS = Object.freeze({
  enabled: false,
  url: '',
  username: '',
  password: '',
  remotePath: '/AliceHub/Saves',
});

export function normalizeWebDavUrl(rawUrl) {
  return String(rawUrl || '').trim().replace(/\/+$/, '');
}

export function normalizeWebDavRemotePath(rawPath) {
  const clean = String(rawPath || '')
    .trim()
    .replace(/\\/g, '/')
    .replace(/\/+/g, '/')
    .replace(/^\/+|\/+$/g, '');
  return clean || 'AliceHub/Saves';
}

export function normalizeWebDavSettings(raw = {}) {
  return {
    enabled: Boolean(raw?.enabled),
    url: normalizeWebDavUrl(raw?.url || ''),
    username: String(raw?.username || '').trim(),
    password: String(raw?.password || ''),
    remotePath: '/' + normalizeWebDavRemotePath(raw?.remotePath || DEFAULT_WEBDAV_SETTINGS.remotePath),
  };
}

export function loadWebDavSettings(storage = globalThis.localStorage) {
  try {
    const raw = storage?.getItem?.(WEBDAV_STORAGE_KEY);
    if (!raw) return normalizeWebDavSettings();
    return normalizeWebDavSettings(JSON.parse(raw));
  } catch {
    return normalizeWebDavSettings();
  }
}

export function saveWebDavSettings(settings, storage = globalThis.localStorage) {
  const norm = normalizeWebDavSettings(settings);
  try {
    storage?.setItem?.(WEBDAV_STORAGE_KEY, JSON.stringify(norm));
  } catch {
    // ignore quota errors
  }
  return norm;
}

function encodeBase64Utf8(str) {
  const bytes = new TextEncoder().encode(str);
  let bin = '';
  for (let i = 0; i < bytes.length; i++) bin += String.fromCharCode(bytes[i]);
  if (typeof btoa === 'function') return btoa(bin);
  return Buffer.from(bytes).toString('base64');
}

function buildAuthHeaders(settings, extra = {}) {
  const headers = { ...extra };
  if (settings.username || settings.password) {
    headers.Authorization = `Basic ${encodeBase64Utf8(`${settings.username}:${settings.password}`)}`;
  }
  return headers;
}

function encodeRelSegments(relPath) {
  return String(relPath || '')
    .split('/')
    .filter(Boolean)
    .map((s) => encodeURIComponent(s))
    .join('/');
}

function buildUrl(baseUrl, relPath) {
  const cleanBase = normalizeWebDavUrl(baseUrl);
  const enc = encodeRelSegments(relPath);
  return enc ? `${cleanBase}/${enc}` : cleanBase;
}

function decodeXmlEntities(raw) {
  return String(raw || '')
    .replace(/&amp;/g, '&')
    .replace(/&lt;/g, '<')
    .replace(/&gt;/g, '>')
    .replace(/&quot;/g, '"')
    .replace(/&#39;/g, "'");
}

function extractUrlPath(rawHref) {
  let h = decodeXmlEntities(String(rawHref || '').trim());
  const schemeIdx = h.indexOf('://');
  if (schemeIdx >= 0) {
    const slash = h.indexOf('/', schemeIdx + 3);
    h = slash >= 0 ? h.slice(slash) : '/';
  }
  const qIdx = h.indexOf('?');
  if (qIdx >= 0) h = h.slice(0, qIdx);
  try {
    h = decodeURIComponent(h);
  } catch {
    // keep raw
  }
  return h;
}

export function parsePropfindXml(xml, baseDirPath) {
  const out = [];
  let normBase = String(baseDirPath || '/');
  if (!normBase.startsWith('/')) normBase = '/' + normBase;
  normBase = normBase.replace(/\/+$/, '') || '/';

  const respRe = /<(?:[a-zA-Z0-9_-]+:)?response\b[^>]*>([\s\S]*?)<\/(?:[a-zA-Z0-9_-]+:)?response>/gi;
  let m;
  while ((m = respRe.exec(xml)) !== null) {
    const block = m[1];
    const hrefM = /<(?:[a-zA-Z0-9_-]+:)?href\b[^>]*>([\s\S]*?)<\/(?:[a-zA-Z0-9_-]+:)?href>/i.exec(block);
    if (!hrefM) continue;
    const fullPath = extractUrlPath(hrefM[1]);
    const cleanPath = fullPath.replace(/\/+$/, '') || '/';
    if (cleanPath === normBase || !cleanPath.startsWith(normBase === '/' ? '/' : `${normBase}/`)) continue;
    const rel = cleanPath.slice(normBase === '/' ? 1 : normBase.length + 1);
    const safeRel = sanitizeZipPath(rel);
    if (!safeRel) continue;
    const isDirectory = /<(?:[a-zA-Z0-9_-]+:)?collection\b[^>]*\/?>/i.test(block) || fullPath.endsWith('/');
    const lenM = /<(?:[a-zA-Z0-9_-]+:)?getcontentlength\b[^>]*>(\d+)<\/(?:[a-zA-Z0-9_-]+:)?getcontentlength>/i.exec(block);
    const modM = /<(?:[a-zA-Z0-9_-]+:)?getlastmodified\b[^>]*>([\s\S]*?)<\/(?:[a-zA-Z0-9_-]+:)?getlastmodified>/i.exec(block);
    const lastModifiedMs = modM ? Date.parse(decodeXmlEntities(modM[1].trim())) || 0 : 0;
    out.push({
      relativePath: safeRel,
      isDirectory,
      contentLength: lenM ? Number(lenM[1]) || 0 : 0,
      lastModifiedMs,
    });
  }
  return out;
}

async function ensureRemoteDir(settings, relDir, fetchFn) {
  const segs = normalizeWebDavRemotePath(relDir).split('/').filter(Boolean);
  let cur = '';
  for (const seg of segs) {
    cur = cur ? `${cur}/${seg}` : seg;
    const resp = await fetchFn(`${buildUrl(settings.url, cur)}/`, {
      method: 'MKCOL',
      headers: buildAuthHeaders(settings),
    });
    if (![200, 201, 204, 301, 405, 409].includes(resp.status)) {
      throw new Error(`WebDAV MKCOL failed (${resp.status}): ${cur}`);
    }
  }
}

export async function testWebDavConnection(rawSettings, { fetchFn = globalThis.fetch } = {}) {
  const settings = normalizeWebDavSettings(rawSettings);
  if (!settings.url || (!settings.url.startsWith('http://') && !settings.url.startsWith('https://'))) {
    throw new Error('Invalid WebDAV server URL');
  }
  const remoteRoot = normalizeWebDavRemotePath(settings.remotePath);
  const resp = await fetchFn(`${buildUrl(settings.url, remoteRoot)}/`, {
    method: 'PROPFIND',
    headers: buildAuthHeaders(settings, { Depth: '0', 'Content-Type': 'application/xml; charset=utf-8' }),
    body: '<?xml version="1.0" encoding="utf-8"?><d:propfind xmlns:d="DAV:"><d:prop><d:resourcetype/></d:prop></d:propfind>',
  });
  if (resp.status === 404) {
    await ensureRemoteDir(settings, remoteRoot, fetchFn);
    return { ok: true, created: true };
  }
  if (resp.status === 207 || (resp.status >= 200 && resp.status < 300)) {
    return { ok: true, created: false };
  }
  throw new Error(`WebDAV HTTP ${resp.status}`);
}

async function listRemoteFilesRecursive(settings, remoteGameRel, fetchFn) {
  const files = [];
  const queue = [remoteGameRel];
  const visited = new Set();
  while (queue.length > 0) {
    const dirRel = queue.shift();
    if (visited.has(dirRel)) continue;
    visited.add(dirRel);
    const dirUrl = `${buildUrl(settings.url, dirRel)}/`;
    const basePath = extractUrlPath(dirUrl);
    const resp = await fetchFn(dirUrl, {
      method: 'PROPFIND',
      headers: buildAuthHeaders(settings, { Depth: '1', 'Content-Type': 'application/xml; charset=utf-8' }),
      body:
        '<?xml version="1.0" encoding="utf-8"?>' +
        '<d:propfind xmlns:d="DAV:"><d:prop><d:resourcetype/><d:getcontentlength/><d:getlastmodified/></d:prop></d:propfind>',
    });
    if (resp.status === 404) continue;
    if (resp.status !== 207 && !(resp.status >= 200 && resp.status < 300)) {
      throw new Error(`WebDAV PROPFIND failed (${resp.status})`);
    }
    const xml = await resp.text();
    const entries = parsePropfindXml(xml, basePath);
    for (const e of entries) {
      const subRel = dirRel === remoteGameRel
        ? e.relativePath
        : `${dirRel.slice(remoteGameRel.length + 1)}/${e.relativePath}`;
      if (e.isDirectory) {
        queue.push(`${dirRel}/${e.relativePath}`);
      } else {
        files.push({ ...e, relativePath: subRel });
      }
    }
  }
  return files;
}

export async function syncSaveFilesWithWebDav({
  settings: rawSettings,
  gameName,
  localFiles, // Array<{ relPath, bytes: Uint8Array, timestampMs: number }>
  onWriteLocal, // async (relPath, bytes, timestampMs) => void
  fetchFn = globalThis.fetch,
}) {
  const settings = normalizeWebDavSettings(rawSettings);
  if (!settings.url) throw new Error('WebDAV server URL is not configured');
  const safeGame = String(gameName || 'game').trim().replace(/[\\/:*?"<>|]/g, '_') || 'game';
  const remoteRoot = normalizeWebDavRemotePath(settings.remotePath);
  const remoteGameRel = `${remoteRoot}/${safeGame}`;

  await ensureRemoteDir(settings, remoteGameRel, fetchFn);
  const remoteList = await listRemoteFilesRecursive(settings, remoteGameRel, fetchFn);

  const remoteMap = new Map(remoteList.map((r) => [r.relativePath, r]));
  const localMap = new Map(localFiles.map((l) => [l.relPath, l]));
  const allPaths = Array.from(new Set([...remoteMap.keys(), ...localMap.keys()])).sort();

  const summary = { pushed: 0, pulled: 0, skipped: 0 };
  for (const rel of allPaths) {
    const local = localMap.get(rel);
    const remote = remoteMap.get(rel);
    if (local && !remote) {
      const parent = rel.includes('/') ? rel.slice(0, rel.lastIndexOf('/')) : '';
      if (parent) await ensureRemoteDir(settings, `${remoteGameRel}/${parent}`, fetchFn);
      const putResp = await fetchFn(buildUrl(settings.url, `${remoteGameRel}/${rel}`), {
        method: 'PUT',
        headers: buildAuthHeaders(settings, { 'Content-Type': 'application/octet-stream' }),
        body: local.bytes,
      });
      if (!putResp.ok) throw new Error(`WebDAV PUT failed (${putResp.status}): ${rel}`);
      summary.pushed += 1;
    } else if (!local && remote) {
      const getResp = await fetchFn(buildUrl(settings.url, `${remoteGameRel}/${rel}`), {
        method: 'GET',
        headers: buildAuthHeaders(settings),
      });
      if (!getResp.ok) throw new Error(`WebDAV GET failed (${getResp.status}): ${rel}`);
      const bytes = new Uint8Array(await getResp.arrayBuffer());
      await onWriteLocal(rel, bytes, remote.lastModifiedMs || Date.now());
      summary.pulled += 1;
    } else if (local && remote) {
      if (local.bytes.byteLength === remote.contentLength && Math.abs((local.timestampMs || 0) - (remote.lastModifiedMs || 0)) < 3000) {
        summary.skipped += 1;
      } else if ((remote.lastModifiedMs || 0) > (local.timestampMs || 0) + 2000) {
        const getResp = await fetchFn(buildUrl(settings.url, `${remoteGameRel}/${rel}`), {
          method: 'GET',
          headers: buildAuthHeaders(settings),
        });
        if (!getResp.ok) throw new Error(`WebDAV GET failed (${getResp.status}): ${rel}`);
        const bytes = new Uint8Array(await getResp.arrayBuffer());
        await onWriteLocal(rel, bytes, remote.lastModifiedMs || Date.now());
        summary.pulled += 1;
      } else {
        const putResp = await fetchFn(buildUrl(settings.url, `${remoteGameRel}/${rel}`), {
          method: 'PUT',
          headers: buildAuthHeaders(settings, { 'Content-Type': 'application/octet-stream' }),
          body: local.bytes,
        });
        if (!putResp.ok) throw new Error(`WebDAV PUT failed (${putResp.status}): ${rel}`);
        summary.pushed += 1;
      }
    }
  }
  return summary;
}
