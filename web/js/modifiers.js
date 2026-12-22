/**
 * AliceHub Web Player — Live Modifier Catalog, Display/Audio Preferences & Title Cleaner
 * Mirrors cmake/switch/hub/runtime_menu_system4.c & runtime_menu_system3.cpp.
 */

import {
  SYS35_MODIFIER_SPECS,
  SYS4_FULL_CATALOG,
  SYS3_FULL_CATALOG,
} from './modifier_catalog.js';

export { SYS35_MODIFIER_SPECS, SYS4_FULL_CATALOG, SYS3_FULL_CATALOG };

export const PREFS_STORAGE_KEY = 'alicehub.web.prefs.v1';
export const FONT_ADJ_STORAGE_KEY = 'alicehub.web.font_adjustments.v1';
export const HUD_ORDER_STORAGE_KEY = 'alicehub.web.hud_order.v1';

export const DEFAULT_HUD_MENU_ORDER = Object.freeze([
  'quicksave',
  'restart',
  'mixer',
  'panel',
  'screenshot',
  'save_sync',
  'save_export',
  'fullscreen',
]);

export const DEFAULT_FONT_ADJUSTMENT = Object.freeze({
  fontPct: 100,
  letterSpacingPct: 100,
  lineSpacingPct: 100,
  overflowGuard: true,
});

export const DEFAULT_AUDIO_MIXER = Object.freeze({
  master: 100,
  bgm: 100,
  se: 100,
  voice: 100,
  muteMask: 0,
});

export const MIXER_MUTE_MASTER = 1 << 0;
export const MIXER_MUTE_BGM = 1 << 1;
export const MIXER_MUTE_SE = 1 << 2;
export const MIXER_MUTE_VOICE = 1 << 3;

export const DEFAULT_DISPLAY_PREFS = Object.freeze({
  scaleMode: 'fit', // 'fit' | 'integer' | 'native'
  pixelArt: false,
  autoLandscape: true,
  upscalerMode: 'default', // 'default' | 'anime4k' | 'fsr' | 'cas' | 'lanczos' | 'catmull_rom' | 'xbrz' | 'sharp_bilinear' | 'nearest'
  upscalerStrength: 80,
  upscalerVibrance: 0,
  upscalerGamma: 100,
});

export const DEFAULT_UI_SCALE = Object.freeze({
  fontPct: 100,
  scrollbarPct: 100,
});

export const UPSCALER_MODES = Object.freeze([
  { id: 'default', en: 'Default (Off)', zh: '默认（关闭）', ja: 'デフォルト（オフ）' },
  { id: 'anime4k', en: 'Anime4K DoG', zh: 'Anime4K 动漫超分', ja: 'Anime4K DoG' },
  { id: 'fsr', en: 'AMD FSR 1.0', zh: 'AMD FSR 1.0', ja: 'AMD FSR 1.0' },
  { id: 'cas', en: 'CAS Sharpen', zh: 'CAS 自适应锐化', ja: 'CAS シャープ' },
  { id: 'lanczos', en: 'Lanczos-2', zh: 'Lanczos-2', ja: 'Lanczos-2' },
  { id: 'catmull_rom', en: 'Catmull-Rom', zh: 'Catmull-Rom', ja: 'Catmull-Rom' },
  { id: 'xbrz', en: 'xBRZ Pixel Art', zh: 'xBRZ 像素矢量', ja: 'xBRZ ピクセル' },
  { id: 'sharp_bilinear', en: 'Sharp Bilinear', zh: '锐利双线性', ja: 'シャープバイリニア' },
  { id: 'nearest', en: 'Nearest', zh: '最近邻像素', ja: 'ニアレスト' },
]);

function clampInt(val, min, max, fallback) {
  const n = Number(val);
  if (!Number.isFinite(n)) return fallback;
  return Math.max(min, Math.min(max, Math.round(n)));
}

export function normalizePlayerPrefs(raw = {}) {
  const a = raw?.audioMixer || {};
  const d = raw?.display || {};
  const u = raw?.uiScale || {};
  const validScaleModes = new Set(['fit', 'integer', 'native']);
  const validUpscalers = new Set(UPSCALER_MODES.map((m) => m.id));

  return {
    audioMixer: {
      master: clampInt(a.master, 0, 150, DEFAULT_AUDIO_MIXER.master),
      bgm: clampInt(a.bgm, 0, 200, DEFAULT_AUDIO_MIXER.bgm),
      se: clampInt(a.se, 0, 200, DEFAULT_AUDIO_MIXER.se),
      voice: clampInt(a.voice, 0, 200, DEFAULT_AUDIO_MIXER.voice),
      muteMask: (Number(a.muteMask) | 0) & 0x0f,
    },
    display: {
      scaleMode: validScaleModes.has(d.scaleMode) ? d.scaleMode : DEFAULT_DISPLAY_PREFS.scaleMode,
      pixelArt: Boolean(d.pixelArt),
      autoLandscape: d.autoLandscape !== undefined ? Boolean(d.autoLandscape) : DEFAULT_DISPLAY_PREFS.autoLandscape,
      upscalerMode: validUpscalers.has(d.upscalerMode) ? d.upscalerMode : DEFAULT_DISPLAY_PREFS.upscalerMode,
      upscalerStrength: clampInt(d.upscalerStrength, 0, 200, DEFAULT_DISPLAY_PREFS.upscalerStrength),
      upscalerVibrance: clampInt(d.upscalerVibrance, -50, 50, DEFAULT_DISPLAY_PREFS.upscalerVibrance),
      upscalerGamma: clampInt(d.upscalerGamma, 70, 130, DEFAULT_DISPLAY_PREFS.upscalerGamma),
    },
    uiScale: {
      fontPct: clampInt(u.fontPct, 80, 160, DEFAULT_UI_SCALE.fontPct),
      scrollbarPct: clampInt(u.scrollbarPct, 80, 180, DEFAULT_UI_SCALE.scrollbarPct),
    },
  };
}

export function loadPlayerPrefs(storage = globalThis.localStorage) {
  try {
    const text = storage?.getItem?.(PREFS_STORAGE_KEY);
    if (!text) return normalizePlayerPrefs();
    return normalizePlayerPrefs(JSON.parse(text));
  } catch {
    return normalizePlayerPrefs();
  }
}

export function savePlayerPrefs(prefs, storage = globalThis.localStorage) {
  const normalized = normalizePlayerPrefs(prefs);
  try {
    storage?.setItem?.(PREFS_STORAGE_KEY, JSON.stringify(normalized));
  } catch {
    // ignore storage quota errors
  }
  return normalized;
}

export function normalizeHudMenuOrder(raw) {
  const valid = new Set(DEFAULT_HUD_MENU_ORDER);
  const out = [];
  if (Array.isArray(raw)) {
    for (const item of raw) {
      const id = String(item || '').trim();
      if (valid.has(id) && !out.includes(id)) out.push(id);
    }
  }
  for (const id of DEFAULT_HUD_MENU_ORDER) {
    if (!out.includes(id)) out.push(id);
  }
  return out;
}

export function loadHudMenuOrder(storage = globalThis.localStorage) {
  try {
    const text = storage?.getItem?.(HUD_ORDER_STORAGE_KEY);
    if (!text) return [...DEFAULT_HUD_MENU_ORDER];
    return normalizeHudMenuOrder(JSON.parse(text));
  } catch {
    return [...DEFAULT_HUD_MENU_ORDER];
  }
}

export function saveHudMenuOrder(order, storage = globalThis.localStorage) {
  const normalized = normalizeHudMenuOrder(order);
  try {
    storage?.setItem?.(HUD_ORDER_STORAGE_KEY, JSON.stringify(normalized));
  } catch {
    // ignore storage quota errors
  }
  return normalized;
}

export function computeFontContentHash(bytes) {
  if (!(bytes instanceof Uint8Array) || bytes.byteLength === 0) return 'default';
  let h1 = 0x811c9dc5;
  let h2 = 0x9e3779b1;
  const len = bytes.byteLength;
  const step = len > 131072 ? Math.max(1, Math.floor(len / 65536)) : 1;
  for (let i = 0; i < len; i += step) {
    const b = bytes[i];
    h1 = Math.imul(h1 ^ b, 0x01000193) >>> 0;
    h2 = Math.imul(h2 ^ (b + (i & 0xff)), 0x85ebca6b) >>> 0;
  }
  h1 = Math.imul(h1 ^ len, 0x01000193) >>> 0;
  return `${h1.toString(16).padStart(8, '0')}${h2.toString(16).padStart(8, '0')}`;
}

export function normalizeFontAdjustment(raw = {}) {
  return {
    fontPct: clampInt(raw?.fontPct, 75, 160, DEFAULT_FONT_ADJUSTMENT.fontPct),
    letterSpacingPct: clampInt(raw?.letterSpacingPct, 50, 200, DEFAULT_FONT_ADJUSTMENT.letterSpacingPct),
    lineSpacingPct: clampInt(raw?.lineSpacingPct, 50, 200, DEFAULT_FONT_ADJUSTMENT.lineSpacingPct),
    overflowGuard: raw?.overflowGuard !== undefined ? Boolean(raw.overflowGuard) : DEFAULT_FONT_ADJUSTMENT.overflowGuard,
  };
}

function loadFontAdjMap(storage = globalThis.localStorage) {
  try {
    const raw = storage?.getItem?.(FONT_ADJ_STORAGE_KEY);
    if (!raw) return {};
    const parsed = JSON.parse(raw);
    return parsed && typeof parsed === 'object' ? parsed : {};
  } catch {
    return {};
  }
}

export function getFontAdjustmentForGame(gameKey, fontId = 'default', storage = globalThis.localStorage) {
  const gk = String(gameKey || 'default').trim().toLowerCase() || 'default';
  const fid = String(fontId || 'default').trim() || 'default';
  const map = loadFontAdjMap(storage);
  const entry = map[`${gk}\u001f${fid}`];
  return normalizeFontAdjustment(entry || {});
}

export function saveFontAdjustmentForGame(gameKey, fontId = 'default', adj = {}, storage = globalThis.localStorage) {
  const gk = String(gameKey || 'default').trim().toLowerCase() || 'default';
  const fid = String(fontId || 'default').trim() || 'default';
  const norm = normalizeFontAdjustment(adj);
  const map = loadFontAdjMap(storage);
  map[`${gk}\u001f${fid}`] = norm;
  try {
    storage?.setItem?.(FONT_ADJ_STORAGE_KEY, JSON.stringify(map));
  } catch {
    // ignore storage quota errors
  }
  return norm;
}

/**
 * Strip noisy engine version banners from runtime window titles so HUD titles stay readable.
 */
export function formatPlayerTitle(rawTitle, fallbackTitle = '') {
  let clean = String(rawTitle || '').trim();
  if (!clean) return String(fallbackTitle || '').trim();
  clean = clean
    .replace(/^XSystem35\s+Version\s+[\d.]+:\s*/i, '')
    .replace(/^System3(?:-sdl2)?\s+[\d.]+:\s*/i, '')
    .replace(/\s*-\s*XSystem4$/i, '')
    .trim();
  return clean || String(fallbackTitle || '').trim();
}

/**
 * Compute pixel-accurate fitted CSS dimensions for the game canvas inside its stage container.
 * Always keeps exact intrinsic aspect ratio so SDL2's `getBoundingClientRect()` coordinate
 * mapping stays 100% aligned with rendered pixels (no hidden letterboxing offset).
 */
export function computeCanvasDisplaySize(stageW, stageH, canvasW, canvasH, scaleMode = 'fit') {
  const sw = Math.max(0, Number(stageW) || 0);
  const sh = Math.max(0, Number(stageH) || 0);
  const cw = Math.max(1, Number(canvasW) || 0);
  const ch = Math.max(1, Number(canvasH) || 0);
  if (sw <= 0 || sh <= 0) {
    return { width: cw, height: ch };
  }

  if (scaleMode === 'native' && cw <= sw && ch <= sh) {
    return { width: cw, height: ch };
  }

  if (scaleMode === 'integer') {
    const mult = Math.floor(Math.min(sw / cw, sh / ch));
    if (mult >= 1) {
      return { width: cw * mult, height: ch * mult };
    }
  }

  const ratio = Math.min(sw / cw, sh / ch);
  return {
    width: Math.max(1, Math.floor(cw * ratio)),
    height: Math.max(1, Math.floor(ch * ratio)),
  };
}

/**
 * Compute crisp physical WebGL2 drawing-buffer dimensions matching CSS layout size * devicePixelRatio,
 * preserving exact logical aspect ratio and clamping within [logicalSize .. maxDim].
 * Caps DPR <= 2 and default maxDim to 2560 (1920 on mobile/coarse-pointer GPUs) to avoid wasteful
 * 3x/4K fragment fillrate while keeping razor-sharp HiDPI text.
 * Keeps 1:1 logical dimensions when CSS Nearest pixel-art mode is active without a WebGL2 upscaler.
 */
export function computeCanvasBackingSize(
  cssW,
  cssH,
  logicalW,
  logicalH,
  dpr = 1,
  { pixelArt = false, upscalerMode = 'default', mobile = false, maxDim = undefined } = {},
) {
  const lw = Math.max(1, Math.round(Number(logicalW) || 1));
  const lh = Math.max(1, Math.round(Number(logicalH) || 1));
  if (pixelArt && (!upscalerMode || upscalerMode === 'default')) {
    return { width: lw, height: lh };
  }
  const cw = Math.max(0, Number(cssW) || 0);
  const ch = Math.max(0, Number(cssH) || 0);
  if (cw <= 0 || ch <= 0) {
    return { width: lw, height: lh };
  }
  const rawDpr = Number(dpr);
  const safeDpr = Number.isFinite(rawDpr) ? Math.max(1, Math.min(2, rawDpr)) : 1;
  const physW = cw * safeDpr;
  const physH = ch * safeDpr;
  const defaultMaxDim = mobile ? 1920 : 2560;
  const cap = Math.max(lw, lh, Math.round(Number(maxDim) || defaultMaxDim));

  let scale = Math.min(physW / lw, physH / lh);
  if (scale < 1) scale = 1;
  const maxScale = Math.min(cap / lw, cap / lh);
  if (scale > maxScale) scale = maxScale;

  return {
    width: Math.max(lw, Math.round(lw * scale)),
    height: Math.max(lh, Math.round(lh * scale)),
  };
}

/* ==========================================================================
   Live Modifier Specifications (System 4 + System 3)
   ========================================================================== */

const MODIFIER_TR = Object.freeze({
  '100% drop rate': { zh: '100% 掉落率', ja: 'ドロップ率100%' },
  'Ally invulnerability': { zh: '我方无敌', ja: '味方無敵' },
  'Always boost': { zh: '常驻强化', ja: '常時ブースト' },
  'Best worker condition': { zh: '员工最佳状态', ja: '人材コンディション最高' },
  'Block debuffs': { zh: '免疫异常状态', ja: '状態異常無効' },
  'Boost leader critical rate': { zh: '提升队长暴击率', ja: 'リーダー会心率上昇' },
  'Casual boosts': { zh: '休闲强化', ja: 'カジュアル強化' },
  'Disable restrictions': { zh: '解除限制', ja: '制限解除' },
  'Freeze dungeon timer': { zh: '冻结迷宫计时器', ja: 'ダンジョンタイマー停止' },
  'Freeze turn count': { zh: '冻结回合数', ja: 'ターン数固定' },
  'Freeze work timer': { zh: '冻结工作计时', ja: '業務タイマー停止' },
  'Growth bonus': { zh: '成长加成', ja: '成長ボーナス' },
  'Guaranteed drops': { zh: '必定掉落', ja: 'ドロップ確定' },
  'Guaranteed treasure': { zh: '必定出宝箱', ja: '宝箱確定' },
  'Infinite AP': { zh: '无限 AP', ja: 'AP 無限' },
  'Infinite BP': { zh: '无限 BP', ja: 'BP 無限' },
  'Infinite SP': { zh: '无限 SP', ja: 'SP 無限' },
  'Infinite TP': { zh: '无限 TP', ja: 'TP 無限' },
  'Infinite Zippo': { zh: '无限打火机', ja: 'ジッポ無限' },
  'Infinite actions': { zh: '无限行动次数', ja: '行動回数無限' },
  'Infinite condoms': { zh: '无限避孕套', ja: 'アイテム無限' },
  'Infinite gold': { zh: '无限金币', ja: 'ゴールド無限' },
  'Infinite items': { zh: '无限道具', ja: 'アイテム無限' },
  'Infinite magic plates': { zh: '无限魔导板', ja: '魔法プレート無限' },
  'Infinite money': { zh: '无限金钱', ja: '所持金無限' },
  'Infinite resources': { zh: '无限资源', ja: '資源無限' },
  'Infinite skill uses': { zh: '无限技能使用次数', ja: 'スキル回数無限' },
  'Infinite skills': { zh: '无限技能', ja: 'スキル無限' },
  'Infinite technology': { zh: '无限科技点', ja: '技術力無限' },
  'Lock HP': { zh: '锁定 HP', ja: 'HP 固定' },
  'Lock HP & MP': { zh: '锁定 HP 与 MP', ja: 'HP・MP 固定' },
  'Lock HP & cure palsy': { zh: '锁定 HP 并解除麻痹', ja: 'HP 固定・麻痺回復' },
  'Lock HP & energy': { zh: '锁定 HP 与精力', ja: 'HP・気力固定' },
  'Lock HP & stamina': { zh: '锁定 HP 与体力', ja: 'HP・スタミナ固定' },
  'Lock HP, MOV & Special': { zh: '锁定 HP/移动/特技', ja: 'HP・移動・特技固定' },
  'Lock HP, MP & Ki': { zh: '锁定 HP/MP/气力', ja: 'HP・MP・気固定' },
  'Lock HP, Life & Spirit': { zh: '锁定 HP/生命/气力', ja: 'HP・ライフ・気力固定' },
  'Lock Love Guard': { zh: '锁定爱心护盾', ja: 'ラブガード固定' },
  'Lock Peace at 100': { zh: '和平度锁定 100', ja: '平和度100固定' },
  'Lock admiral HP': { zh: '锁定提督 HP', ja: '提督 HP 固定' },
  'Lock ally HP': { zh: '锁定我方 HP', ja: '味方 HP 固定' },
  'Lock ally HP & energy': { zh: '锁定我方 HP 与气力', ja: '味方 HP・気力固定' },
  'Lock ally HP & vitality': { zh: '锁定我方 HP 与体力', ja: '味方 HP・体力固定' },
  'Lock ally HP and SP': { zh: '锁定我方 HP 与 SP', ja: '味方 HP・SP 固定' },
  'Lock battle round to 1': { zh: '锁定战斗回合为 1', ja: '戦闘ラウンド1固定' },
  'Lock combo': { zh: '锁定连击数', ja: 'コンボ固定' },
  'Lock energy': { zh: '锁定精力', ja: '精力固定' },
  'Lock energy & libido': { zh: '锁定精力与性欲', ja: '気力・リビドー固定' },
  'Lock girl HP': { zh: '锁定女主 HP', ja: 'ヒロイン HP 固定' },
  'Lock mental & refresh': { zh: '锁定精神与恢复', ja: '精神・リフレッシュ固定' },
  'Lock party HP': { zh: '锁定队伍 HP', ja: 'パーティ HP 固定' },
  'Lock party HP & AP': { zh: '锁定队伍 HP 与 AP', ja: 'パーティ HP・AP 固定' },
  'Lock party HP & SP': { zh: '锁定队伍 HP 与 SP', ja: 'パーティ HP・SP 固定' },
  'Lock party HP/MP/CP': { zh: '锁定队伍 HP/MP/CP', ja: 'パーティ HP/MP/CP 固定' },
  'Lock party MP': { zh: '锁定队伍 MP', ja: 'パーティ MP 固定' },
  'Lock party VP': { zh: '锁定队伍 VP', ja: 'パーティ VP 固定' },
  'Lock troops & special': { zh: '锁定兵力与特技', ja: '兵力・特技固定' },
  'Lock unit HP & SP': { zh: '锁定单位 HP 与 SP', ja: 'ユニット HP・SP 固定' },
  'Lock wild & humor': { zh: '锁定野性与幽默', ja: 'ワイルド・ユーモア固定' },
  'Max Magnum': { zh: '马格南最大', ja: 'マグナム最大' },
  'Max action dice (8)': { zh: '行动骰子最大 (8)', ja: '行動ダイス最大 (8)' },
  'Max affection': { zh: '好感度最大', ja: '好感度最大' },
  'Max affection, zero jealousy': { zh: '好感最大且零嫉妒', ja: '好感度最大・嫉妬ゼロ' },
  'Max credit': { zh: '信用度最大', ja: '信用度最大' },
  'Max customize stats': { zh: '自定义属性最大', ja: 'カスタム能力最大' },
  'Max fondness': { zh: '好感度最大', ja: '好感度最大' },
  'Max loyalty': { zh: '忠诚度最大', ja: '忠誠度最大' },
  'Max luck': { zh: '幸运值最大', ja: '運最大' },
  'Max peace & love': { zh: '和平与爱意最大', ja: '平和・愛情最大' },
  'Max resources': { zh: '资源最大', ja: '資源最大' },
  'Max satisfaction': { zh: '满意度最大', ja: '満足度最大' },
  'Max star peace': { zh: '星域和平最大', ja: '星域平和度最大' },
  'Max win stars': { zh: '胜星最大', ja: '勝利スター最大' },
  'No cooldowns': { zh: '技能无冷却', ja: 'クールダウンなし' },
  'No encounters': { zh: '不遇敌', ja: 'エンカウント無効' },
  'No spend & EXP boost': { zh: '不消耗且经验加倍', ja: '消費なし・経験値上昇' },
  'One-hit defeats': { zh: '一击必杀', ja: '一撃撃破' },
  'Streamer mode': { zh: '主播模式', ja: '配信モード' },
  'Unlimited actions': { zh: '无限行动', ja: '行動回数無限' },
  'Unlimited moves': { zh: '无限移动', ja: '移動回数無限' },
  'Weaken rivals': { zh: '削弱对手', ja: 'ライバル弱体化' },
  'Zero Dark Point': { zh: '黑暗点数归零', ja: 'ダークポイント0' },
  'Zero enemy attack': { zh: '敌方攻击归零', ja: '敵攻撃力0' },
  'Zero enemy power': { zh: '敌方战力归零', ja: '敵戦力0' },
  'Zero fertilization': { zh: '受孕度归零', ja: '受精値0' },
  'Zero pollution': { zh: '污染度归零', ja: '汚染度0' },
  'Zero rival semen': { zh: '清除对手精液', ja: 'ライバル値0' },
  'Allies Full HP/MP/VP': { zh: '我方全满 HP/MP/VP', ja: '味方 HP/MP/VP 全回復' },
  'Boost Allies in Battle': { zh: '战斗中强化我方', ja: '戦闘中味方強化' },
  '1-HP Enemies in Battle': { zh: '战斗中敌方 1 HP', ja: '戦闘中敵 HP を 1 に' },
  'Add Money +1,000,000': { zh: '金钱 +1,000,000', ja: '所持金 +1,000,000' },
  'Unlock NG+ & Clear Bonuses': { zh: '解锁多周目与通关奖励', ja: '周回・クリア特典を解放' },
  'Unlock All CG & BGM': { zh: '解锁全 CG 与 BGM', ja: '全 CG・BGM を解放' },
  'All Consumables ×99': { zh: '全部消耗品 ×99', ja: '全消費アイテム ×99' },
  'All Equippable Items': { zh: '全部普通装备', ja: '全通常装備を入手' },
  'Unlock All CG & Clear Flags': { zh: '解锁全 CG 与通关标记', ja: '全 CG・クリアフラグ解放' },
  'Boost party stats': { zh: '强化队伍属性', ja: 'パーティ能力強化' },
  'Boost stats': { zh: '强化属性', ja: '能力強化' },
  'Fill troops & special': { zh: '补满兵力与特技', ja: '兵力・特技全回復' },
  'Full heal party': { zh: '全队全满恢复', ja: 'パーティ全回復' },
  'Max EXP': { zh: '经验值最大', ja: '経験値最大' },
  'Max items': { zh: '道具最大', ja: 'アイテム最大' },
  'Max money': { zh: '金钱最大', ja: '所持金最大' },
  'Money +10000': { zh: '金钱 +10000', ja: '所持金 +10000' },
  'Reserve +5000': { zh: '预备兵 +5000', ja: '予備兵 +5000' },
  'Set enemy HP to 1': { zh: '敌方 HP 设为 1', ja: '敵 HP を 1 に' },
  'Set enemy troops to 1': { zh: '敌方兵力设为 1', ja: '敵兵力を 1 に' },
});

export function translateModifierLabel(en, lang = 'zh') {
  if (!en || lang === 'en') return en || '';
  return MODIFIER_TR[en]?.[lang] || en;
}

const EVENICLE_LOCKS = [
  'No encounters',
  'Lock party HP',
  'Infinite SP',
  'Infinite BP',
  'One-hit defeats',
  'Infinite money',
];

export const SYS4_MODIFIER_SPECS = Object.freeze({
  rance10: {
    locks: [
      'Lock party HP', 'Infinite AP', 'Lock combo', 'Lock battle round to 1',
      'One-hit defeats', 'Zero enemy attack', 'Boost leader critical rate',
      'Infinite skill uses', 'Infinite Zippo', 'Max resources',
      'Guaranteed treasure', 'Streamer mode',
    ],
    inverted: 1 << 11,
  },
  dohnadohna: {
    locks: [
      'Lock party HP', 'Lock party MP', 'Lock party VP', 'One-hit defeats',
      'Infinite money', 'Infinite TP', 'Best worker condition', 'Freeze work timer',
    ],
    actions: [
      { label: 'Allies Full HP/MP/VP', payload: '{"ddBattleHealAllies":true}' },
      { label: 'Boost Allies in Battle', payload: '{"ddBattleBoostAllies":true}' },
      { label: '1-HP Enemies in Battle', payload: '{"ddBattle1HpEnemies":true}' },
      { label: 'Add Money +1,000,000', payload: '{"ddCheatAddMoney":1000000}' },
    ],
  },
  evenicle: { locks: EVENICLE_LOCKS },
  eveniclerance: { locks: EVENICLE_LOCKS },
  eveniclegaiden: { locks: EVENICLE_LOCKS },
  evenicle2: { locks: EVENICLE_LOCKS },
  evenicle2rance: { locks: EVENICLE_LOCKS },
  sengokurance: {
    locks: ['Infinite gold', 'Infinite AP', 'Max satisfaction', 'Lock ally HP', 'One-hit defeats', 'Unlimited actions'],
    actions: [
      { label: 'Unlock NG+ & Clear Bonuses', payload: '{"srUnlockNgPlus":true}', confirm: true },
      { label: 'Unlock All CG & BGM', payload: '{"srUnlockGallery":true}', confirm: true },
      { label: 'All Consumables ×99', payload: '{"srGiveAllConsumables":true}', confirm: true },
      { label: 'All Equippable Items', payload: '{"srGiveAllEquips":true}', confirm: true },
    ],
  },
  rance01: { locks: ['Lock HP', 'One-hit defeats', 'Infinite gold', 'Guaranteed drops', 'Block debuffs'] },
  rance02: {
    locks: ['Lock ally HP and SP', 'One-hit defeats', 'Infinite gold', 'Infinite items', 'No encounters'],
    actions: [{ label: 'Unlock All CG & Clear Flags', payload: '{"r02UnlockGallery":true}', confirm: true }],
  },
  rance03: { locks: ['Lock HP', 'No cooldowns', 'Infinite items', 'Guaranteed drops', 'One-hit defeats'] },
  rance06: { locks: ['Infinite gold', 'Lock party HP & AP', 'One-hit defeats', 'Infinite items', 'Max luck'] },
  rance08: { locks: ['Lock ally HP', 'One-hit defeats', 'Infinite skills', 'Max Magnum', 'Infinite gold', 'No encounters'] },
  rance09: { locks: ['Ally invulnerability', 'One-hit defeats', 'Infinite actions', 'Guaranteed drops', 'Infinite resources'] },
  daibanchou: { locks: ['Infinite gold', 'Lock ally HP & vitality', 'Max loyalty', 'Freeze turn count'] },
  daiteikoku: { locks: ['Infinite resources', 'Infinite technology', 'Lock admiral HP', 'Unlimited moves', 'Max star peace'] },
  galzoo: { locks: ['Infinite gold', 'One-hit defeats', '100% drop rate', 'No encounters', 'Infinite items'] },
  toushin3: { locks: ['Infinite gold', 'Lock HP', 'One-hit defeats', 'No encounters', 'Infinite items'] },
  bladebriders: { locks: ['Infinite money', 'Lock ally HP', 'One-hit defeats', 'Infinite AP', 'Growth bonus'] },
  yorugakuru: { locks: ['Infinite money', 'Lock party HP', 'Block debuffs', 'Casual boosts'] },
  waidonyo: { locks: ['Lock party HP', 'Infinite gold', 'One-hit defeats'] },
  sanbiki: { locks: ['Infinite gold', 'Lock party HP', 'Max luck', 'Infinite items'] },
  dorapeko: { locks: ['Lock party HP', 'Max affection', 'Unlimited actions'] },
  haruurare: { locks: ['Infinite money', 'Lock girl HP', 'Max credit'] },
  oyakorankan: { locks: ['Lock Love Guard', 'Max win stars', 'Zero fertilization', 'Zero enemy power'] },
  tsumashibori: { locks: ['Infinite money', 'Lock HP & stamina', 'Max affection, zero jealousy', 'Weaken rivals', 'Infinite items'] },
  okusamajun: { locks: ['Infinite money', 'Lock HP & MP'] },
  okusamantr: { locks: ['Infinite money', 'Lock HP & MP'] },
  escalayerreboot: { locks: ['Lock energy & libido', 'Max peace & love', 'Always boost', 'Max customize stats'] },
  ixseal: { locks: ['Lock HP & energy', 'Zero pollution', 'Max affection', 'Infinite magic plates'] },
  pascha3: { locks: ['Infinite money', 'Infinite AP', 'Lock unit HP & SP', 'Max affection', 'Infinite items'] },
  haharanman: { locks: ['Infinite AP', 'Lock mental & refresh', 'No spend & EXP boost', 'Disable restrictions'] },
  tsumamigui3: { locks: ['Infinite money', 'Lock energy', 'Zero rival semen', 'Infinite items'] },
  maman: { locks: ['Infinite condoms', 'Lock wild & humor', 'Max fondness'] },
  haruka: { locks: ['Lock ally HP & energy', 'One-hit defeats', 'Max action dice (8)', 'Lock Peace at 100', 'Zero Dark Point', 'Max affection'] },
  pastelchime2: { locks: ['Lock party HP/MP/CP', 'One-hit defeats', 'Freeze dungeon timer'] },
  paschacpp: { locks: ['Lock party HP/MP/CP', 'One-hit defeats'] },
  dalkgaiden: { locks: ['Lock HP, MOV & Special', 'One-hit defeats'] },
  dungeonsdolls: { locks: ['Lock HP & cure palsy', 'One-hit defeats', 'No encounters'] },
  shamanssanctuary: { locks: ['Lock HP, MP & Ki', 'One-hit defeats'] },
  harukaninja: { locks: ['Lock party HP & SP', 'One-hit defeats'] },
});

export const SYS3_MODIFIER_SPECS = Object.freeze({
  rance41: {
    locks: ['Lock HP, Life & Spirit', 'One-hit defeats'],
    actions: [
      { label: 'Full heal party', payload: 'r41_heal' },
      { label: 'Set enemy HP to 1', payload: 'r41_enemy_onehit' },
      { label: 'Max items', payload: 'r41_items_max', confirm: true },
      { label: 'Max EXP', payload: 'r41_exp_max', confirm: true },
      { label: 'Boost party stats', payload: 'r41_stats_boost', confirm: true },
    ],
  },
  rance42: {
    locks: ['Lock HP, Life & Spirit', 'One-hit defeats'],
    actions: [
      { label: 'Full heal party', payload: 'r42_heal' },
      { label: 'Set enemy HP to 1', payload: 'r42_enemy_onehit' },
      { label: 'Max items', payload: 'r42_items_max', confirm: true },
      { label: 'Max EXP', payload: 'r42_exp_max', confirm: true },
      { label: 'Boost party stats', payload: 'r42_stats_boost', confirm: true },
    ],
  },
  gakuenking: {
    locks: ['Lock troops & special', 'One-hit defeats', 'Infinite money'],
    actions: [
      { label: 'Money +10000', payload: 'gk_money_add=10000' },
      { label: 'Max money', payload: 'gk_money_max', confirm: true },
      { label: 'Fill troops & special', payload: 'gk_troops_fill' },
      { label: 'Reserve +5000', payload: 'gk_reserve_add=5000' },
      { label: 'Set enemy troops to 1', payload: 'gk_enemy_onehit' },
      { label: 'Max items', payload: 'gk_items_max', confirm: true },
      { label: 'Boost stats', payload: 'gk_stats_boost', confirm: true },
    ],
  },
});

export function getModifierSpec(engine, gameId) {
  if (!gameId) return null;
  const key = String(gameId).trim().toLowerCase();
  if (engine === 'xsystem4') {
    const full = SYS4_FULL_CATALOG[key] || null;
    const base = SYS4_MODIFIER_SPECS[key] || (key === 'escalayer_reboot' ? SYS4_MODIFIER_SPECS.escalayerreboot : null);
    if (full && base) {
      return {
        ...full,
        locks: base.locks,
        inverted: base.inverted ?? full.inverted ?? 0,
        actions: full.actions && full.actions.length > 0 ? full.actions : (base.actions || []),
      };
    }
    return full || base || null;
  }
  if (engine === 'xsystem35') {
    return SYS35_MODIFIER_SPECS[key] || null;
  }
  if (engine === 'system3') {
    const full = SYS3_FULL_CATALOG[key] || null;
    const base = SYS3_MODIFIER_SPECS[key] || null;
    if (full && base) {
      return {
        ...full,
        locks: base.locks,
        actions: base.actions,
      };
    }
    return base || full || null;
  }
  return null;
}
