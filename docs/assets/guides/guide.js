import { PLATFORMS, UI, GUIDES } from './guide-data.js?v=20261218d';

const ASSET_SUFFIXES = {
  android: '.apk',
  ios: '.ipa',
  harmonyos: '-ohos-unsigned.hap',
  macos: '-macos-arm64.zip',
  macos_intel: '-macos-x86_64.zip',
  windows: '-windows-x86_64-setup.exe',
  switch: '-switch.zip',
  psvita: '-psvita.vpk',
  linux: ['-linux-x86_64.flatpak'],
  steamdeck: ['-steamdeck-x86_64.appimage', '.appimage'],
  web: '-web-wasm.zip',
};

const PLATFORM = document.documentElement.dataset.platform || 'android';
const RELEASE = { tag: 'Latest', assets: {} };
let currentLang = 'zh';
let toastTimer = null;

function esc(str) {
  return String(str ?? '')
    .replace(/&/g, '&amp;')
    .replace(/</g, '&lt;')
    .replace(/>/g, '&gt;')
    .replace(/"/g, '&quot;');
}

function showToast(msg) {
  const el = document.getElementById('toast');
  if (!el) return;
  el.textContent = msg;
  el.classList.add('is-shown');
  if (toastTimer) clearTimeout(toastTimer);
  toastTimer = setTimeout(() => el.classList.remove('is-shown'), 2200);
}

function copyText(text, label) {
  if (navigator.clipboard && navigator.clipboard.writeText) {
    navigator.clipboard.writeText(text).catch(() => {});
  } else {
    const ta = document.createElement('textarea');
    ta.value = text;
    ta.style.position = 'fixed';
    ta.style.opacity = '0';
    document.body.appendChild(ta);
    ta.select();
    try { document.execCommand('copy'); } catch {}
    ta.remove();
  }
  const ui = UI[currentLang] || UI.zh;
  showToast(label ? `${ui.copiedPrefix}${label}` : ui.copied);
}

function resolveInitialLang() {
  try {
    const q = new URLSearchParams(window.location.search).get('lang');
    if (q && UI[q]) return q;
    const saved = localStorage.getItem('alicehub_lang');
    if (saved && UI[saved]) return saved;
  } catch {}
  return 'zh';
}

function langHref(path, lang) {
  return lang === 'zh' ? path : `${path}?lang=${lang}`;
}

function renderCodeBox(block, ui) {
  const label = block.label || 'SHELL';
  const text = block.code || '';
  return `
    <div class="code-box">
      <div class="code-bar">
        <span class="code-lang">${esc(label)}</span>
        <button type="button" class="copy-btn" data-copy-text="${esc(text)}" data-copy-label="${esc(block.toast || label)}">${esc(ui.copy)}</button>
      </div>
      <pre><code>${esc(text)}</code></pre>
    </div>
  `;
}

function renderTable(table) {
  const head = table.headers.map((h) => `<th>${esc(h)}</th>`).join('');
  const rows = table.rows
    .map((r) => `<tr>${r.map((c) => `<td>${c}</td>`).join('')}</tr>`)
    .join('');
  return `<table class="kv-table"><thead><tr>${head}</tr></thead><tbody>${rows}</tbody></table>`;
}

function renderCallout(c) {
  const tone = c.tone === 'warn' ? 'callout-warn' : c.tone === 'tip' ? 'callout-tip' : 'callout-info';
  return `
    <div class="callout ${tone}">
      <div class="callout-title">${esc(c.title)}</div>
      <div>${c.html}</div>
    </div>
  `;
}

function renderGuide() {
  const ui = UI[currentLang] || UI.zh;
  const g = GUIDES[PLATFORM] || GUIDES.android;
  const content = g[currentLang] || g.zh;
  const asset = RELEASE.assets[PLATFORM];

  document.documentElement.lang = currentLang === 'zh' ? 'zh-CN' : currentLang === 'ja' ? 'ja' : 'en';
  document.title = `${content.title} — AliceHub`;

  const descMeta = document.querySelector('meta[name="description"]');
  if (descMeta) descMeta.setAttribute('content', content.lead);

  // Sync top nav & back link
  document.querySelectorAll('.lang-btn').forEach((b) => {
    const active = b.dataset.lang === currentLang;
    b.classList.toggle('is-active', active);
    b.setAttribute?.('aria-pressed', active ? 'true' : 'false');
  });
  const backEl = document.getElementById('nav-back');
  if (backEl) {
    backEl.href = langHref('../../index.html', currentLang);
    backEl.textContent = ui.backHome;
  }
  const brandEl = document.getElementById('nav-brand');
  if (brandEl) brandEl.href = langHref('../../index.html', currentLang);

  // Render platform switcher strip
  const strip = document.getElementById('platform-strip');
  if (strip) {
    strip.innerHTML = PLATFORMS.map((p) => {
      const active = p.id === PLATFORM ? ' is-active' : '';
      return `<a class="plat-pill${active}" href="${langHref(`${p.id}.html`, currentLang)}">${esc(p.label)}</a>`;
    }).join('');
    const activePill = strip.querySelector('.is-active');
    if (activePill) activePill.scrollIntoView({ block: 'nearest', inline: 'center' });
  }

  // Primary & secondary CTA buttons
  const dlUrl = g.primaryHref || (asset ? asset.url : 'https://github.com/TomorrowX6/AliceHub/releases/latest');
  const dlBadge = g.primaryHref ? (content.primaryBadge || 'Web') : (asset ? `${RELEASE.tag} · ${asset.size}` : RELEASE.tag);
  const dlTarget = g.primaryHref ? '' : ' target="_blank" rel="noopener"';

  const secondaryHtml = (content.secondaryActions || []).map((act) => {
    if (act.assetDownload) {
      const targetAsset = typeof act.assetDownload === 'string' ? RELEASE.assets[act.assetDownload] : asset;
      const aUrl = targetAsset ? targetAsset.url : 'https://github.com/TomorrowX6/AliceHub/releases/latest';
      const suffix = targetAsset ? ` (${targetAsset.size})` : '';
      return `<a class="btn-secondary" href="${esc(aUrl)}" target="_blank" rel="noopener">${esc(act.label)}${esc(suffix)} ↗</a>`;
    }
    if (act.copy) {
      return `<button type="button" class="btn-secondary" data-copy-text="${esc(act.copy)}" data-copy-label="${esc(act.toast || act.label)}">${esc(act.label)}</button>`;
    }
    if (act.href) {
      const target = act.external === false ? '' : ' target="_blank" rel="noopener"';
      const extraCopy = act.alsoCopy ? ` data-copy-text="${esc(act.alsoCopy)}" data-copy-label="${esc(act.toast || act.label)}"` : '';
      return `<a class="btn-secondary" href="${esc(act.href)}"${target}${extraCopy}>${esc(act.label)}</a>`;
    }
    return '';
  }).join('');

  // Render hero + callout + steps + FAQ + footer
  const root = document.getElementById('guide-root');
  if (!root) return;

  const metaHtml = (content.meta || []).map((m) => `
    <div class="meta-item">
      <span class="meta-label">${esc(m.label)}</span>
      <span class="meta-value">${m.html}</span>
    </div>
  `).join('');

  const topNotice = content.notice ? renderCallout(content.notice) : '';

  const stepsHtml = (content.steps || []).map((s, idx) => {
    const num = String(idx + 1).padStart(2, '0');
    const blocks = [
      s.html || '',
      ...(s.codes || []).map((c) => renderCodeBox(c, ui)),
      s.table ? renderTable(s.table) : '',
      s.callout ? renderCallout(s.callout) : '',
    ].join('');
    return `
      <section class="step-card">
        <div class="step-head">
          <span class="step-num">${num}</span>
          <h2 class="step-title">${esc(s.title)}</h2>
        </div>
        <div class="step-body">${blocks}</div>
      </section>
    `;
  }).join('');

  const extraCallout = renderCallout({
    tone: 'tip',
    title: ui.onlineNoteTitle,
    html: ui.onlineNoteHtml,
  });

  const readmeUrl = currentLang === 'en'
    ? 'https://github.com/TomorrowX6/AliceHub/blob/main/README.en.md'
    : currentLang === 'ja'
      ? 'https://github.com/TomorrowX6/AliceHub/blob/main/README.ja.md'
      : 'https://github.com/TomorrowX6/AliceHub/blob/main/README.md';

  const docLink = g.docUrl
    ? `<a class="footer-chip" href="${esc(g.docUrl)}" target="_blank" rel="noopener">${esc(content.docLabel || ui.platformDoc)} ↗</a>`
    : '';

  root.innerHTML = `
    <article>
      <header class="hero-card">
        <div class="hero-eyebrow">
          <span class="chip chip-accent">${esc(g.badge)}</span>
          <span class="chip chip-rose">${esc(content.engineChip || 'System 1–4')}</span>
          <span class="chip" id="guide-ver-chip">${esc(RELEASE.tag)}${asset ? ` · ${esc(asset.size)}` : ''}</span>
        </div>
        <h1 class="hero-title">${esc(content.title)}</h1>
        <p class="hero-lead">${esc(content.lead)}</p>
        <div class="hero-actions">
          <a class="btn-primary" id="guide-primary-dl" href="${esc(dlUrl)}"${dlTarget}>
            <span>${esc(content.primaryLabel)}</span>
            <code>${esc(dlBadge)}</code>
            <span aria-hidden="true">↗</span>
          </a>
          ${secondaryHtml}
        </div>
        <div class="hero-meta-grid">${metaHtml}</div>
      </header>

      ${topNotice}

      <div class="steps-list">
        ${stepsHtml}
      </div>

      ${extraCallout}

      <footer class="guide-footer">
        <span>${esc(ui.footerNote)}</span>
        <div class="footer-links">
          <a class="footer-chip" href="${esc(readmeUrl)}" target="_blank" rel="noopener">README ↗</a>
          ${docLink}
          <a class="footer-chip" href="https://store.000.moe/" target="_blank" rel="noopener">store.000.moe ↗</a>
          <button type="button" class="footer-chip" data-copy-text="383917628" data-copy-label="QQ 383917628">QQ 383917628</button>
          <a class="footer-chip" href="https://t.me/alicehub_xyz" target="_blank" rel="noopener">Telegram ↗</a>
          <a class="footer-chip" href="https://discord.gg/YfSPQUaAZB" target="_blank" rel="noopener">Discord ↗</a>
        </div>
      </footer>
    </article>
  `;

  root.querySelectorAll('[data-copy-text]').forEach((el) => {
    el.addEventListener('click', () => {
      copyText(el.dataset.copyText, el.dataset.copyLabel || '');
    });
  });
}

function setLanguage(lang, updateUrl = true) {
  if (!UI[lang]) return;
  currentLang = lang;
  try { localStorage.setItem('alicehub_lang', lang); } catch {}
  if (updateUrl && history.replaceState) {
    const url = new URL(window.location.href);
    if (lang === 'zh') url.searchParams.delete('lang');
    else url.searchParams.set('lang', lang);
    history.replaceState(null, '', url.toString());
  }
  renderGuide();
}

function applyReleaseData(data) {
  if (!data || !data.tag_name || !Array.isArray(data.assets)) return false;
  RELEASE.tag = data.tag_name;
  const fmt = (b) => `${(b / (1024 * 1024)).toFixed(1)} MiB`;
  for (const [platform, suffixes] of Object.entries(ASSET_SUFFIXES)) {
    let hit = null;
    for (const sfx of [].concat(suffixes)) {
      hit = data.assets.find((a) => (a.name || '').toLowerCase().endsWith(sfx));
      if (hit) break;
    }
    if (hit?.browser_download_url) {
      RELEASE.assets[platform] = { size: fmt(hit.size), url: hit.browser_download_url };
    }
  }
  renderGuide();
  return true;
}

function fetchLatestRelease() {
  const fetchLiveApi = () =>
    fetch('https://api.github.com/repos/TomorrowX6/AliceHub/releases/latest', {
      headers: { Accept: 'application/vnd.github+json' },
    })
      .then((r) => (r.ok ? r.json() : null))
      .then((live) => {
        applyReleaseData(live);
      })
      .catch(() => {});

  fetch('../../latest-release.json', { headers: { Accept: 'application/json' } })
    .then((r) => (r.ok ? r.json() : null))
    .then((data) => {
      if (!applyReleaseData(data)) return fetchLiveApi();
    })
    .catch(() => fetchLiveApi());
}

// Boot
document.querySelectorAll('.lang-btn').forEach((btn) => {
  btn.addEventListener('click', () => setLanguage(btn.dataset.lang, true));
});

setLanguage(resolveInitialLang(), false);
fetchLatestRelease();
