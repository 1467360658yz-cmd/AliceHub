import { describe, it } from 'node:test';
import assert from 'node:assert/strict';

import {
  LANG_STORAGE_KEY,
  MESSAGES,
  SUPPORTED_LANGS,
  detectBrowserLang,
  engineDisplayName,
  getLang,
  loadInitialLang,
  setLang,
  t,
} from '../js/i18n.js';

describe('i18n.js — completeness, browser detection & persistence', () => {
  it('has identical, non-empty keys across zh, en, and ja', () => {
    const zhKeys = Object.keys(MESSAGES.zh).sort();
    for (const lang of SUPPORTED_LANGS) {
      const keys = Object.keys(MESSAGES[lang]).sort();
      assert.deepEqual(keys, zhKeys, `Language ${lang} keys must match zh`);
      for (const key of keys) {
        assert.equal(typeof MESSAGES[lang][key], 'string');
        assert.ok(MESSAGES[lang][key].length > 0, `Empty translation for ${lang}.${key}`);
      }
    }
  });

  it('interpolates template variables cleanly', () => {
    assert.equal(t('toast.imported', { title: 'Rance 10', engine: 'System 4' }, 'en'), 'Imported Rance 10 (System 4)');
    assert.equal(t('library.count', { count: 3 }, 'zh'), '3 款游戏');
    assert.equal(t('library.count', { count: 2 }, 'ja'), '2 本');
  });

  it('detects browser language accurately on first visit', () => {
    assert.equal(detectBrowserLang({ languages: ['zh-CN', 'en-US'] }), 'zh');
    assert.equal(detectBrowserLang({ languages: ['ja-JP'] }), 'ja');
    assert.equal(detectBrowserLang({ languages: ['en-GB'] }), 'en');
    assert.equal(detectBrowserLang({ languages: ['de-DE'] }), 'en');
    assert.equal(detectBrowserLang({}), 'zh');
  });

  it('persists language selection in localStorage under alicehub.web.lang', () => {
    const store = new Map();
    const mockStorage = {
      getItem: (k) => (store.has(k) ? store.get(k) : null),
      setItem: (k, v) => store.set(k, String(v)),
    };

    assert.equal(loadInitialLang(mockStorage, { language: 'ja' }), 'ja');
    setLang('en', mockStorage);
    assert.equal(getLang(), 'en');
    assert.equal(store.get(LANG_STORAGE_KEY), 'en');
    assert.equal(loadInitialLang(mockStorage, { language: 'zh-CN' }), 'en');
  });

  it('formats engine display names', () => {
    assert.equal(engineDisplayName('xsystem4'), 'System 4');
    assert.equal(engineDisplayName('xsystem35'), 'System 3.5');
    assert.equal(engineDisplayName('system3'), 'System 3');
  });
});
