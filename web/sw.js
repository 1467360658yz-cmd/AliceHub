/**
 * AliceHub Web Player — Offline App Shell & Static Asset Service Worker
 *
 * Strategy:
 *  - Network-first for HTML / navigation requests, app shell scripts/styles/JSON,
 *    and `.wasm` engine binaries (fresh app updates without JS/WASM ABI skew
 *    across releases, with instant offline fallback when disconnected).
 *  - Cache-first for static images and fonts (avoids re-downloading multi-MB
 *    fonts after short CDN HTTP max-age).
 *  - Versioned cache cleanup on activate (preserves `alicehub-static-assets-*`
 *    managed by asset_cache.js).
 */

const CACHE_PREFIX = 'alicehub-web-shell-';
const CACHE_NAME = `${CACHE_PREFIX}v9`;

const APP_SHELL_URLS = [
  './',
  './index.html',
  './styles.css',
  './manifest.webmanifest',
  './assets/alice-icon.png',
  './assets/catalog.json',
  './js/app.js',
  './js/runtime.js',
  './js/storage.js',
  './js/audio_bridge.js',
  './js/lazyfs.js',
  './js/remote_fs.js',
  './js/preload_pool.js',
  './js/preload_worker.js',
  './js/online.js',
  './js/rance10_uid.js',
  './js/detect.js',
  './js/zip.js',
  './js/disc_image.js',
  './js/i18n.js',
  './js/touch.js',
  './js/modifiers.js',
  './js/modifier_catalog.js',
  './js/ai_translate.js',
  './js/webdav.js',
  './js/asset_cache.js',
];

const STATIC_ASSET_RE = /\.(?:svg|png|webp|ico|woff2?|ttf|otf|ttc)$/i;
const NETWORK_FIRST_SHELL_RE = /\.(?:css|js|mjs|json|webmanifest|wasm)$/i;

self.addEventListener('install', (event) => {
  event.waitUntil(
    caches
      .open(CACHE_NAME)
      .then((cache) =>
        Promise.allSettled(
          APP_SHELL_URLS.map((url) => {
            const resolved = self.location?.href ? new URL(url, self.location.href).href : url;
            return cache.add(new Request(resolved, { cache: 'reload' })).catch(() => {});
          }),
        ),
      )
      .then(() => self.skipWaiting()),
  );
});

self.addEventListener('activate', (event) => {
  event.waitUntil(
    caches
      .keys()
      .then((keys) =>
        Promise.all(
          keys
            .filter((key) => key.startsWith(CACHE_PREFIX) && key !== CACHE_NAME)
            .map((key) => caches.delete(key)),
        ),
      )
      .then(() => self.clients.claim()),
  );
});

function isNavigationOrHtml(request, url) {
  if (request.mode === 'navigate') return true;
  if (url.pathname.endsWith('/') || url.pathname.endsWith('.html')) return true;
  const accept = request.headers?.get?.('accept') || '';
  return accept.includes('text/html');
}

async function handleNetworkFirstHtml(request) {
  const cache = await caches.open(CACHE_NAME);
  try {
    const response = await fetch(request);
    if (response && response.ok && response.status === 200) {
      cache.put(request, response.clone()).catch(() => {});
    }
    return response;
  } catch (err) {
    const indexFallbackUrl = self.location?.href ? new URL('./index.html', self.location.href).href : './index.html';
    const cached = (await cache.match(request)) || (await cache.match(indexFallbackUrl));
    if (cached) return cached;
    throw err;
  }
}

async function handleNetworkFirstShell(request) {
  const cache = await caches.open(CACHE_NAME);
  try {
    const response = await fetch(request);
    if (response && response.ok && response.status === 200) {
      cache.put(request, response.clone()).catch(() => {});
    }
    return response;
  } catch (err) {
    const cached = await cache.match(request);
    if (cached) return cached;
    throw err;
  }
}

async function handleCacheFirstStatic(request) {
  // Check both the SW shell cache and asset_cache.js's Cache Storage bucket
  const cached = await caches.match(request);
  if (cached && cached.ok) {
    return cached;
  }
  const response = await fetch(request);
  if (response && response.ok && response.status === 200) {
    const cache = await caches.open(CACHE_NAME);
    cache.put(request, response.clone()).catch(() => {});
  }
  return response;
}

self.addEventListener('fetch', (event) => {
  const { request } = event;
  if (!request || request.method !== 'GET') return;
  if (request.headers?.has?.('range')) return;

  let url;
  try {
    url = new URL(request.url);
  } catch {
    return;
  }
  if (url.origin !== self.location.origin) return;

  if (isNavigationOrHtml(request, url)) {
    event.respondWith(handleNetworkFirstHtml(request));
    return;
  }

  if (NETWORK_FIRST_SHELL_RE.test(url.pathname)) {
    event.respondWith(handleNetworkFirstShell(request));
    return;
  }

  if (STATIC_ASSET_RE.test(url.pathname)) {
    event.respondWith(handleCacheFirstStatic(request));
  }
});
