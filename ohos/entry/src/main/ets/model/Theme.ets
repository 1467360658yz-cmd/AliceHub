import { ConfigurationConstant } from '@kit.AbilityKit';
import {
  ColorPaletteKey,
  DEFAULT_CUSTOM_PALETTE_COLOR,
  GameEngine
} from './Types';

export interface RgbColor {
  r: number;
  g: number;
  b: number;
}

export interface HsvColor {
  h: number;
  s: number;
  v: number;
}

export interface CustomPaletteTokens {
  bg: string;
  surface: string;
  surfaceVariant: string;
  surfaceDialog: string;
  primary: string;
  onPrimary: string;
  btnTonal: string;
  tonePrimaryBg: string;
  tonePrimaryFg: string;
}

export interface PalettePresetInfo {
  key: ColorPaletteKey;
  label: string;
  shortLabel: string;
  primaryLight: string;
  tonalLight: string;
  bgLight: string;
  primaryDark: string;
  tonalDark: string;
  bgDark: string;
}

export interface PaletteSwatchColors {
  primary: string;
  onPrimary: string;
  tonalBg: string;
  canvasBg: string;
}

export type ChipTone =
  'neutral' | 'info' | 'success' | 'warning' | 'danger' | 'primary' |
  'engineS4' | 'engineS35' | 'engineS13';

export interface ToneColors {
  bg: string;
  fg: string;
}

export interface ThemePalette {
  isDark: boolean;
  paletteKey: ColorPaletteKey;
  background: string;
  surface: string;
  surfaceVariant: string;
  surfaceDialog: string;
  cardBorder: string;
  textPrimary: string;
  textSecondary: string;
  textMuted: string;
  textDisabled: string;
  accent: string;
  onAccent: string;
  btnTonal: string;
  btnDisabled: string;
  chipBg: string;
  chipText: string;
  neutralBg: string;
  neutralFg: string;
  infoBg: string;
  infoFg: string;
  danger: string;
  dangerBg: string;
  success: string;
  successBg: string;
  warning: string;
  warningBg: string;
  engineS4Bg: string;
  engineS4Fg: string;
  engineS35Bg: string;
  engineS35Fg: string;
  engineS13Bg: string;
  engineS13Fg: string;
  favoriteStar: string;
  divider: string;
}

export const PALETTE_PRESETS: PalettePresetInfo[] = [
  {
    key: 'indigo',
    label: '经典靛蓝',
    shortLabel: '靛蓝',
    primaryLight: '#3F51B5',
    tonalLight: '#E6E9FB',
    bgLight: '#F3F4F8',
    primaryDark: '#A9B6FF',
    tonalDark: '#283263',
    bgDark: '#0E1014'
  },
  {
    key: 'sakura',
    label: '樱花粉',
    shortLabel: '樱粉',
    primaryLight: '#C43E78',
    tonalLight: '#FBDCE9',
    bgLight: '#FAF2F5',
    primaryDark: '#FFAFD0',
    tonalDark: '#56203B',
    bgDark: '#140F12'
  },
  {
    key: 'ocean',
    label: '晴海蓝',
    shortLabel: '晴海',
    primaryLight: '#0277BD',
    tonalLight: '#D7ECFB',
    bgLight: '#F0F6FA',
    primaryDark: '#8AD0FF',
    tonalDark: '#123B58',
    bgDark: '#0D1318'
  },
  {
    key: 'forest',
    label: '森屿绿',
    shortLabel: '森绿',
    primaryLight: '#287A56',
    tonalLight: '#D5EFE2',
    bgLight: '#F1F7F4',
    primaryDark: '#8EDDB5',
    tonalDark: '#14422E',
    bgDark: '#0E1411'
  },
  {
    key: 'amber',
    label: '琥珀金',
    shortLabel: '琥珀',
    primaryLight: '#A66000',
    tonalLight: '#FCE5C5',
    bgLight: '#FAF5EE',
    primaryDark: '#FFB95C',
    tonalDark: '#53360B',
    bgDark: '#15120D'
  },
  {
    key: 'violet',
    label: '丁香紫',
    shortLabel: '丁香',
    primaryLight: '#6E46B8',
    tonalLight: '#E6DCFB',
    bgLight: '#F5F2FA',
    primaryDark: '#D2BCFF',
    tonalDark: '#462B78',
    bgDark: '#120F17'
  }
];

export const ALL_PALETTE_KEYS: ColorPaletteKey[] = [
  'indigo',
  'sakura',
  'ocean',
  'forest',
  'amber',
  'violet',
  'custom'
];

const DARK_INK_RGB: RgbColor = { r: 16, g: 20, b: 28 };
const WHITE_RGB: RgbColor = { r: 255, g: 255, b: 255 };
const BLACK_RGB: RgbColor = { r: 0, g: 0, b: 0 };
const DEFAULT_DARK_SURFACE_HEX: string = '#181B21';
const LIGHT_SURFACE_PASS_CONTRAST: number = 4.75;
const LIGHT_SURFACE_TARGET_CONTRAST: number = 5.15;
const DARK_SURFACE_PASS_CONTRAST: number = 6.5;
const DARK_SURFACE_TARGET_CONTRAST: number = 6.8;
const MAX_PALETTE_CACHE_SIZE: number = 64;
const MAX_COLOR_CACHE_SIZE: number = 512;

const paletteMemoCache: Map<string, ThemePalette> = new Map<string, ThemePalette>();
const readableAccentCache: Map<string, string> = new Map<string, string>();
const contrastOnColorCache: Map<string, string> = new Map<string, string>();
const accentOnSurfaceCache: Map<string, string> = new Map<string, string>();
const accentOnDarkSurfaceCache: Map<string, string> = new Map<string, string>();
const accentChipColorsCache: Map<string, ToneColors> = new Map<string, ToneColors>();

function putBoundedCache<V>(cache: Map<string, V>, key: string, value: V, maxSize: number): void {
  if (cache.size >= maxSize && !cache.has(key)) {
    let firstKey: string | null = null;
    cache.forEach((_v: V, k: string) => {
      if (firstKey === null) {
        firstKey = k;
      }
    });
    if (firstKey !== null) {
      cache.delete(firstKey);
    }
  }
  cache.set(key, value);
}

function clampFloat(val: number, min: number, max: number): number {
  if (val < min) {
    return min;
  }
  if (val > max) {
    return max;
  }
  return val;
}

function toHexByte(v: number): string {
  const clamped: number = Math.max(0, Math.min(255, Math.round(v)));
  const s: string = clamped.toString(16).toUpperCase();
  return s.length === 1 ? '0' + s : s;
}

export function parseHexColor(rawHex: string, fallbackHex: string = '#3F51B5'): RgbColor {
  let clean: string = rawHex.trim();
  if (clean.startsWith('#')) {
    clean = clean.substring(1);
  }
  if (clean.length === 8) {
    clean = clean.substring(2);
  }
  if (clean.length === 3) {
    clean = clean.charAt(0) + clean.charAt(0) +
      clean.charAt(1) + clean.charAt(1) +
      clean.charAt(2) + clean.charAt(2);
  }
  if (clean.length !== 6) {
    if (rawHex !== fallbackHex) {
      return parseHexColor(fallbackHex, '#3F51B5');
    }
    return { r: 63, g: 81, b: 181 };
  }
  const num: number = Number.parseInt(clean, 16);
  if (Number.isNaN(num)) {
    return { r: 63, g: 81, b: 181 };
  }
  return {
    r: (num >> 16) & 0xFF,
    g: (num >> 8) & 0xFF,
    b: num & 0xFF
  };
}

export function formatRgbHex(rgb: RgbColor): string {
  return '#' + toHexByte(rgb.r) + toHexByte(rgb.g) + toHexByte(rgb.b);
}

export function sanitizeHexColor(rawHex: string, fallbackHex: string = DEFAULT_CUSTOM_PALETTE_COLOR): string {
  return formatRgbHex(parseHexColor(rawHex, fallbackHex));
}

export function parseStrictHexColor(raw: string): string | null {
  let cleaned: string = raw.trim();
  if (cleaned.startsWith('#')) {
    cleaned = cleaned.substring(1);
  }
  if (cleaned.length === 3) {
    cleaned = cleaned.charAt(0) + cleaned.charAt(0) +
      cleaned.charAt(1) + cleaned.charAt(1) +
      cleaned.charAt(2) + cleaned.charAt(2);
  }
  if (cleaned.length !== 6) {
    return null;
  }
  for (let i = 0; i < 6; i++) {
    const ch: string = cleaned.charAt(i).toUpperCase();
    const isDigit: boolean = ch >= '0' && ch <= '9';
    const isHexAlpha: boolean = ch >= 'A' && ch <= 'F';
    if (!isDigit && !isHexAlpha) {
      return null;
    }
  }
  return '#' + cleaned.toUpperCase();
}

export function withAlphaHex(rawHex: string, alphaByte: number): string {
  const rgb: RgbColor = parseHexColor(rawHex, '#3F51B5');
  return '#' + toHexByte(alphaByte) + toHexByte(rgb.r) + toHexByte(rgb.g) + toHexByte(rgb.b);
}

export function rgbToHsv(rgb: RgbColor): HsvColor {
  const r: number = clampFloat(rgb.r, 0, 255) / 255.0;
  const g: number = clampFloat(rgb.g, 0, 255) / 255.0;
  const b: number = clampFloat(rgb.b, 0, 255) / 255.0;
  const maxC: number = Math.max(r, Math.max(g, b));
  const minC: number = Math.min(r, Math.min(g, b));
  const delta: number = maxC - minC;

  let h: number = 0.0;
  if (delta > 0.000001) {
    if (maxC === r) {
      h = 60.0 * (((g - b) / delta) % 6.0);
    } else if (maxC === g) {
      h = 60.0 * ((b - r) / delta + 2.0);
    } else {
      h = 60.0 * ((r - g) / delta + 4.0);
    }
    if (h < 0.0) {
      h += 360.0;
    }
  }
  const s: number = maxC <= 0.000001 ? 0.0 : delta / maxC;
  return { h: h, s: s, v: maxC };
}

export function hsvToRgb(h: number, s: number, v: number): RgbColor {
  const hNorm: number = ((h % 360.0) + 360.0) % 360.0;
  const sClamped: number = clampFloat(s, 0.0, 1.0);
  const vClamped: number = clampFloat(v, 0.0, 1.0);
  const c: number = vClamped * sClamped;
  const x: number = c * (1.0 - Math.abs(((hNorm / 60.0) % 2.0) - 1.0));
  const m: number = vClamped - c;

  let r1: number = 0.0;
  let g1: number = 0.0;
  let b1: number = 0.0;
  if (hNorm < 60.0) {
    r1 = c;
    g1 = x;
    b1 = 0.0;
  } else if (hNorm < 120.0) {
    r1 = x;
    g1 = c;
    b1 = 0.0;
  } else if (hNorm < 180.0) {
    r1 = 0.0;
    g1 = c;
    b1 = x;
  } else if (hNorm < 240.0) {
    r1 = 0.0;
    g1 = x;
    b1 = c;
  } else if (hNorm < 300.0) {
    r1 = x;
    g1 = 0.0;
    b1 = c;
  } else {
    r1 = c;
    g1 = 0.0;
    b1 = x;
  }
  return {
    r: Math.round((r1 + m) * 255.0),
    g: Math.round((g1 + m) * 255.0),
    b: Math.round((b1 + m) * 255.0)
  };
}

function linearizeChannel(channel255: number): number {
  const s: number = channel255 / 255.0;
  return s <= 0.04045 ? s / 12.92 : Math.pow((s + 0.055) / 1.055, 2.4);
}

export function relativeLuminance(rgb: RgbColor): number {
  return 0.2126 * linearizeChannel(rgb.r) +
    0.7152 * linearizeChannel(rgb.g) +
    0.0722 * linearizeChannel(rgb.b);
}

export function contrastRatio(a: RgbColor, b: RgbColor): number {
  const l1: number = relativeLuminance(a);
  const l2: number = relativeLuminance(b);
  const hi: number = l1 > l2 ? l1 : l2;
  const lo: number = l1 > l2 ? l2 : l1;
  return (hi + 0.05) / (lo + 0.05);
}

export function blendRgb(a: RgbColor, b: RgbColor, ratio: number): RgbColor {
  const t: number = clampFloat(ratio, 0.0, 1.0);
  const inv: number = 1.0 - t;
  return {
    r: Math.round(a.r * inv + b.r * t),
    g: Math.round(a.g * inv + b.g * t),
    b: Math.round(a.b * inv + b.b * t)
  };
}

/**
 * Exact port of Android UiKit.contrastOn():
 * Returns #FFFFFF or #10141C for high contrast on a colored fill.
 */
export function contrastOnColor(bgHex: string): string {
  const cached: string | undefined = contrastOnColorCache.get(bgHex);
  if (cached !== undefined) {
    return cached;
  }
  const bg: RgbColor = parseHexColor(bgHex, '#3F51B5');
  const whiteContrast: number = contrastRatio(WHITE_RGB, bg);
  const darkContrast: number = contrastRatio(DARK_INK_RGB, bg);
  const resolved: string = (whiteContrast >= 3.5 || whiteContrast >= darkContrast) ? '#FFFFFF' : '#10141C';
  putBoundedCache<string>(contrastOnColorCache, bgHex, resolved, MAX_COLOR_CACHE_SIZE);
  return resolved;
}

/**
 * Exact port of Android UiKit.tuneAccentForBackground():
 * Binary-search HSV contrast tuner with Bezold-Brücke warm hue shift on yellows.
 */
export function tuneAccentForBackground(
  rawAccentHex: string,
  bgHex: string,
  darkBackground: boolean,
  targetContrast: number,
  passThroughContrast: number = targetContrast
): string {
  const opaque: RgbColor = parseHexColor(rawAccentHex, darkBackground ? '#A9B6FF' : '#3F51B5');
  const opaqueBg: RgbColor = parseHexColor(bgHex, darkBackground ? DEFAULT_DARK_SURFACE_HEX : '#FFFFFF');
  if (contrastRatio(opaque, opaqueBg) >= passThroughContrast) {
    return formatRgbHex(opaque);
  }

  const hsv: HsvColor = rgbToHsv(opaque);
  const hDeg: number = hsv.h;
  const sat: number = hsv.s;
  const value: number = hsv.v;

  if (!darkBackground) {
    let lo: number = 0.0;
    let hi: number = value;
    for (let i = 0; i < 18; i++) {
      const mid: number = (lo + hi) * 0.5;
      const cand: RgbColor = evalLightAccentCandidate(hDeg, sat, value, mid);
      if (contrastRatio(cand, opaqueBg) >= targetContrast) {
        lo = mid;
      } else {
        hi = mid;
      }
    }
    return formatRgbHex(evalLightAccentCandidate(hDeg, sat, value, lo));
  }

  const targetV: number = Math.max(value, 0.96);
  let lo: number = 0.0;
  let hi: number = 1.0;
  for (let i = 0; i < 18; i++) {
    const mid: number = (lo + hi) * 0.5;
    const cand: RgbColor = evalDarkAccentCandidate(hDeg, sat, value, targetV, mid);
    if (contrastRatio(cand, opaqueBg) >= targetContrast) {
      hi = mid;
    } else {
      lo = mid;
    }
  }
  return formatRgbHex(evalDarkAccentCandidate(hDeg, sat, value, targetV, hi));
}

function evalLightAccentCandidate(hDeg: number, sat: number, origVal: number, v: number): RgbColor {
  const drop: number = Math.max(0.0, origVal - v);
  let hAdj: number = hDeg;
  let sAdj: number = sat;
  if (sat >= 0.25 && hDeg >= 38.0 && hDeg <= 72.0) {
    const weight: number = hDeg <= 55.0 ? (hDeg - 38.0) / 17.0 : (72.0 - hDeg) / 17.0;
    const shift: number = Math.min(14.0, drop * 32.0) * weight;
    hAdj = Math.max(34.0, hDeg - shift);
    sAdj = Math.min(1.0, sat + drop * 0.45 * weight);
  } else if (sat >= 0.25) {
    sAdj = Math.min(0.95, sat + drop * 0.25);
  }
  return hsvToRgb(hAdj, sAdj, v);
}

function evalDarkAccentCandidate(
  hDeg: number,
  sat: number,
  origVal: number,
  targetV: number,
  t: number
): RgbColor {
  const vAdj: number = clampFloat(origVal + (targetV - origVal) * Math.min(1.0, t * 2.0), 0.0, 1.0);
  const desat: number = clampFloat((t - 0.35) / 0.65, 0.0, 1.0) * 0.85;
  return hsvToRgb(hDeg, sat * (1.0 - desat), vAdj);
}

/**
 * Exact port of Android UiKit.accentOnSurface().
 */
export function accentOnSurface(rawAccentHex: string, palette: ThemePalette): string {
  const cacheKey: string = rawAccentHex + '|' + (palette.isDark ? '1' : '0') + '|' + palette.surface;
  const cached: string | undefined = accentOnSurfaceCache.get(cacheKey);
  if (cached !== undefined) {
    return cached;
  }
  const resolved: string = palette.isDark
    ? tuneAccentForBackground(
      rawAccentHex,
      palette.surface,
      true,
      DARK_SURFACE_TARGET_CONTRAST,
      DARK_SURFACE_PASS_CONTRAST
    )
    : tuneAccentForBackground(
      rawAccentHex,
      palette.surface,
      false,
      LIGHT_SURFACE_TARGET_CONTRAST,
      LIGHT_SURFACE_PASS_CONTRAST
    );
  putBoundedCache<string>(accentOnSurfaceCache, cacheKey, resolved, MAX_COLOR_CACHE_SIZE);
  return resolved;
}

/**
 * Exact port of Android UiKit.accentOnDarkSurface().
 */
export function accentOnDarkSurface(
  rawAccentHex: string,
  darkSurfaceHex: string = DEFAULT_DARK_SURFACE_HEX
): string {
  const cacheKey: string = rawAccentHex + '|' + darkSurfaceHex;
  const cached: string | undefined = accentOnDarkSurfaceCache.get(cacheKey);
  if (cached !== undefined) {
    return cached;
  }
  const resolved: string = tuneAccentForBackground(
    rawAccentHex,
    darkSurfaceHex,
    true,
    DARK_SURFACE_TARGET_CONTRAST,
    DARK_SURFACE_PASS_CONTRAST
  );
  putBoundedCache<string>(accentOnDarkSurfaceCache, cacheKey, resolved, MAX_COLOR_CACHE_SIZE);
  return resolved;
}

/**
 * Backwards-compatible alias for existing HarmonyOS pages.
 */
export function computeReadableAccent(rawHex: string, isDark: boolean): string {
  const key: string = (isDark ? '1|' : '0|') + rawHex;
  const cached: string | undefined = readableAccentCache.get(key);
  if (cached !== undefined) {
    return cached;
  }
  const resolved: string = tuneAccentForBackground(
    rawHex,
    isDark ? DEFAULT_DARK_SURFACE_HEX : '#FFFFFF',
    isDark,
    isDark ? DARK_SURFACE_TARGET_CONTRAST : LIGHT_SURFACE_TARGET_CONTRAST,
    isDark ? DARK_SURFACE_PASS_CONTRAST : LIGHT_SURFACE_PASS_CONTRAST
  );
  putBoundedCache<string>(readableAccentCache, key, resolved, MAX_COLOR_CACHE_SIZE);
  return resolved;
}

/**
 * Backwards-compatible alias for existing HarmonyOS pages.
 */
export function computeOnColor(bgHex: string): string {
  return contrastOnColor(bgHex);
}

export function computeSoftTintBg(rawHex: string, isDark: boolean): string {
  const accent: RgbColor = parseHexColor(rawHex, '#3F51B5');
  const base: RgbColor = isDark ? { r: 24, g: 27, b: 33 } : WHITE_RGB;
  return formatRgbHex(blendRgb(base, accent, isDark ? 0.24 : 0.14));
}

/**
 * Exact port of Android UiKit.tonalIcon() plate background calculation.
 */
export function tonalIconPlateBg(rawAccentHex: string, palette: ThemePalette): string {
  const surfaceRgb: RgbColor = parseHexColor(
    palette.surface,
    palette.isDark ? DEFAULT_DARK_SURFACE_HEX : '#FFFFFF'
  );
  const fgHex: string = accentOnSurface(rawAccentHex, palette);
  const opaqueRgb: RgbColor = parseHexColor(rawAccentHex, palette.accent);
  const opaqueHex: string = formatRgbHex(opaqueRgb);

  if (palette.isDark) {
    return withAlphaHex(fgHex, 0x30);
  }
  if (opaqueHex !== fgHex && contrastRatio(opaqueRgb, surfaceRgb) >= 1.25) {
    const fgRgb: RgbColor = parseHexColor(fgHex, palette.accent);
    const blendedHex: string = formatRgbHex(blendRgb(opaqueRgb, fgRgb, 0.20));
    return withAlphaHex(blendedHex, 0x26);
  }
  return withAlphaHex(fgHex, 0x1F);
}

function tonalTintBackgroundHex(
  surfaceHex: string,
  rawAccentHex: string,
  fgHex: string,
  isDark: boolean,
  lightRatio: number,
  darkRatio: number
): string {
  const surfaceRgb: RgbColor = parseHexColor(surfaceHex, isDark ? DEFAULT_DARK_SURFACE_HEX : '#FFFFFF');
  const opaqueRgb: RgbColor = parseHexColor(rawAccentHex, '#3F51B5');
  const fgRgb: RgbColor = parseHexColor(fgHex, '#3F51B5');
  if (isDark) {
    const tintBase: RgbColor = contrastRatio(opaqueRgb, surfaceRgb) < 2.0 ? fgRgb : opaqueRgb;
    return formatRgbHex(blendRgb(surfaceRgb, tintBase, darkRatio));
  }
  const baseContrast: number = contrastRatio(opaqueRgb, surfaceRgb);
  if (baseContrast < 1.25) {
    return formatRgbHex(blendRgb(surfaceRgb, fgRgb, lightRatio));
  }
  if (baseContrast < 2.2) {
    return formatRgbHex(
      blendRgb(surfaceRgb, blendRgb(opaqueRgb, fgRgb, 0.25), Math.min(0.18, lightRatio + 0.03))
    );
  }
  return formatRgbHex(blendRgb(surfaceRgb, opaqueRgb, lightRatio));
}

/**
 * Exact port of Android UiKit.styleTonalAccentButton() background color.
 */
export function tonalButtonBg(rawAccentHex: string, palette: ThemePalette): string {
  const fgHex: string = accentOnSurface(rawAccentHex, palette);
  return tonalTintBackgroundHex(palette.surface, rawAccentHex, fgHex, palette.isDark, 0.11, 0.22);
}

/**
 * Exact port of Android UiKit.styleAccentChip() colors.
 */
export function accentChipColors(rawAccentHex: string, palette: ThemePalette): ToneColors {
  const cacheKey: string = rawAccentHex + '|' + (palette.isDark ? '1' : '0') + '|' + palette.surface;
  const cached: ToneColors | undefined = accentChipColorsCache.get(cacheKey);
  if (cached !== undefined) {
    return cached;
  }
  const surfaceFg: string = accentOnSurface(rawAccentHex, palette);
  const bg: string = tonalTintBackgroundHex(palette.surface, rawAccentHex, surfaceFg, palette.isDark, 0.15, 0.30);
  const fg: string = tuneAccentForBackground(
    rawAccentHex,
    bg,
    palette.isDark,
    palette.isDark ? 4.8 : 4.75,
    4.5
  );
  const resolved: ToneColors = { bg: bg, fg: fg };
  putBoundedCache<ToneColors>(accentChipColorsCache, cacheKey, resolved, MAX_COLOR_CACHE_SIZE);
  return resolved;
}

/**
 * Exact port of Android UiKit.AccentCard left-to-right wash start color (#1CRRGGBB / #30RRGGBB).
 */
export function accentCardWashStart(rawAccentHex: string, isDark: boolean): string {
  return withAlphaHex(rawAccentHex, isDark ? 0x30 : 0x1C);
}

export function chipStrokeColor(fgHex: string, isDark: boolean): string {
  return withAlphaHex(fgHex, isDark ? 0x42 : 0x2A);
}

export function engineChipTone(engine: GameEngine): ChipTone {
  if (engine === 'xsystem35') {
    return 'engineS35';
  }
  if (engine === 'system3') {
    return 'engineS13';
  }
  return 'engineS4';
}

export function getToneColors(tone: ChipTone, palette: ThemePalette): ToneColors {
  switch (tone) {
    case 'primary':
      return { bg: palette.chipBg, fg: palette.chipText };
    case 'info':
      return { bg: palette.infoBg, fg: palette.infoFg };
    case 'success':
      return { bg: palette.successBg, fg: palette.success };
    case 'warning':
      return { bg: palette.warningBg, fg: palette.warning };
    case 'danger':
      return { bg: palette.dangerBg, fg: palette.danger };
    case 'engineS4':
      return { bg: palette.engineS4Bg, fg: palette.engineS4Fg };
    case 'engineS35':
      return { bg: palette.engineS35Bg, fg: palette.engineS35Fg };
    case 'engineS13':
      return { bg: palette.engineS13Bg, fg: palette.engineS13Fg };
    default:
      return { bg: palette.neutralBg, fg: palette.neutralFg };
  }
}

function tuneCustomLightPrimary(hue: number, rawSat: number, rawVal: number, original: RgbColor): string {
  let baseHex: string = formatRgbHex(original);
  if (rawVal < 0.20) {
    const sat: number = rawSat < 0.08 ? rawSat : clampFloat(rawSat, 0.35, 0.92);
    baseHex = formatRgbHex(hsvToRgb(hue, sat, 0.24));
  }
  return tuneAccentForBackground(baseHex, '#FFFFFF', false, 5.15, 4.75);
}

function tuneCustomDarkPrimary(hue: number, sat: number): string {
  const darkSurface: RgbColor = { r: 24, g: 27, b: 33 };
  let v: number = 0.96;
  let s: number = sat;
  let candidate: RgbColor = hsvToRgb(hue, s, v);
  let steps: number = 0;
  while (contrastRatio(candidate, darkSurface) < 6.5 && steps < 16) {
    s = Math.max(0.18, s - 0.03);
    v = Math.min(1.0, v + 0.02);
    candidate = hsvToRgb(hue, s, v);
    steps++;
  }
  return formatRgbHex(candidate);
}

/**
 * Exact 1:1 port of Android CustomPalette.derive(seedColor, night).
 */
export function deriveCustomPaletteTokens(seedHex: string, isDark: boolean): CustomPaletteTokens {
  const opaqueSeed: RgbColor = parseHexColor(seedHex, DEFAULT_CUSTOM_PALETTE_COLOR);
  const hsv: HsvColor = rgbToHsv(opaqueSeed);
  const hue: number = hsv.h;
  const rawSat: number = hsv.s;
  const rawVal: number = hsv.v;
  const isNeutral: boolean = rawSat < 0.08;
  const tintSat: number = isNeutral ? rawSat : clampFloat(rawSat, 0.30, 0.85);

  if (!isDark) {
    const primaryHex: string = tuneCustomLightPrimary(hue, rawSat, rawVal, opaqueSeed);
    const primaryRgb: RgbColor = parseHexColor(primaryHex, DEFAULT_CUSTOM_PALETTE_COLOR);
    const onPrimaryHex: string = contrastOnColor(primaryHex);
    const hueTint: RgbColor = hsvToRgb(hue, tintSat, 0.90);
    const bgHex: string = formatRgbHex(
      blendRgb({ r: 0xF5, g: 0xF6, b: 0xF9 }, hueTint, isNeutral ? 0.02 : 0.06)
    );
    const surfaceVariantHex: string = formatRgbHex(
      blendRgb({ r: 0xEC, g: 0xEE, b: 0xF3 }, hueTint, isNeutral ? 0.04 : 0.12)
    );
    const surfaceDialogHex: string = formatRgbHex(
      blendRgb(WHITE_RGB, hueTint, isNeutral ? 0.01 : 0.025)
    );
    const btnTonalHex: string = formatRgbHex(blendRgb(WHITE_RGB, primaryRgb, 0.12));
    const tonePrimaryBgHex: string = formatRgbHex(blendRgb(WHITE_RGB, primaryRgb, 0.17));
    const tonePrimaryFgHex: string = formatRgbHex(blendRgb(primaryRgb, BLACK_RGB, 0.24));
    return {
      bg: bgHex,
      surface: '#FFFFFF',
      surfaceVariant: surfaceVariantHex,
      surfaceDialog: surfaceDialogHex,
      primary: primaryHex,
      onPrimary: onPrimaryHex,
      btnTonal: btnTonalHex,
      tonePrimaryBg: tonePrimaryBgHex,
      tonePrimaryFg: tonePrimaryFgHex
    };
  }

  const darkPrimarySat: number = isNeutral ? rawSat : clampFloat(rawSat, 0.28, 0.54);
  const darkPrimaryHex: string = tuneCustomDarkPrimary(hue, darkPrimarySat);
  const darkPrimaryRgb: RgbColor = parseHexColor(darkPrimaryHex, '#FFAFD0');
  const onPrimaryHex: string = formatRgbHex(
    hsvToRgb(hue, isNeutral ? rawSat : clampFloat(rawSat, 0.45, 0.85), 0.28)
  );
  const darkHue: RgbColor = hsvToRgb(hue, isNeutral ? 0.0 : 0.48, 0.26);
  const bgHex: string = formatRgbHex(
    blendRgb({ r: 0x0E, g: 0x10, b: 0x14 }, darkHue, isNeutral ? 0.02 : 0.18)
  );
  const surfaceHex: string = formatRgbHex(
    blendRgb({ r: 0x18, g: 0x1B, b: 0x21 }, darkHue, isNeutral ? 0.03 : 0.20)
  );
  const surfaceVariantRgb: RgbColor = blendRgb(
    { r: 0x24, g: 0x28, b: 0x32 },
    darkHue,
    isNeutral ? 0.04 : 0.24
  );
  const surfaceVariantHex: string = formatRgbHex(surfaceVariantRgb);
  const surfaceDialogHex: string = formatRgbHex(
    blendRgb({ r: 0x1F, g: 0x23, b: 0x2B }, darkHue, isNeutral ? 0.03 : 0.22)
  );
  const btnTonalHex: string = formatRgbHex(blendRgb(surfaceVariantRgb, darkPrimaryRgb, 0.18));
  const tonePrimaryBgHex: string = formatRgbHex(
    blendRgb({ r: 0x1A, g: 0x1E, b: 0x26 }, darkPrimaryRgb, 0.28)
  );
  const tonePrimaryFgHex: string = formatRgbHex(blendRgb(darkPrimaryRgb, WHITE_RGB, 0.42));
  return {
    bg: bgHex,
    surface: surfaceHex,
    surfaceVariant: surfaceVariantHex,
    surfaceDialog: surfaceDialogHex,
    primary: darkPrimaryHex,
    onPrimary: onPrimaryHex,
    btnTonal: btnTonalHex,
    tonePrimaryBg: tonePrimaryBgHex,
    tonePrimaryFg: tonePrimaryFgHex
  };
}

function builtInPaletteTokens(key: ColorPaletteKey, isDark: boolean): CustomPaletteTokens {
  if (!isDark) {
    switch (key) {
      case 'sakura':
        return {
          bg: '#FAF2F5',
          surface: '#FFFFFF',
          surfaceVariant: '#F4E6EC',
          surfaceDialog: '#FFFBFD',
          primary: '#C43E78',
          onPrimary: '#FFFFFF',
          btnTonal: '#F8E3EC',
          tonePrimaryBg: '#FBDCE9',
          tonePrimaryFg: '#9A2258'
        };
      case 'ocean':
        return {
          bg: '#F0F6FA',
          surface: '#FFFFFF',
          surfaceVariant: '#E3EEF5',
          surfaceDialog: '#FAFDFF',
          primary: '#0277BD',
          onPrimary: '#FFFFFF',
          btnTonal: '#E1F0FA',
          tonePrimaryBg: '#D7ECFB',
          tonePrimaryFg: '#01579B'
        };
      case 'forest':
        return {
          bg: '#F1F7F4',
          surface: '#FFFFFF',
          surfaceVariant: '#E3EFE9',
          surfaceDialog: '#FAFEFC',
          primary: '#287A56',
          onPrimary: '#FFFFFF',
          btnTonal: '#E0F2E9',
          tonePrimaryBg: '#D5EFE2',
          tonePrimaryFg: '#185B3E'
        };
      case 'amber':
        return {
          bg: '#FAF5EE',
          surface: '#FFFFFF',
          surfaceVariant: '#F3E9DC',
          surfaceDialog: '#FFFDF9',
          primary: '#A66000',
          onPrimary: '#FFFFFF',
          btnTonal: '#F8EBD8',
          tonePrimaryBg: '#FCE5C5',
          tonePrimaryFg: '#7C4500'
        };
      case 'violet':
        return {
          bg: '#F5F2FA',
          surface: '#FFFFFF',
          surfaceVariant: '#ECE5F6',
          surfaceDialog: '#FDFBFF',
          primary: '#6E46B8',
          onPrimary: '#FFFFFF',
          btnTonal: '#ECE4F8',
          tonePrimaryBg: '#E6DCFB',
          tonePrimaryFg: '#512DA8'
        };
      default:
        return {
          bg: '#F3F4F8',
          surface: '#FFFFFF',
          surfaceVariant: '#ECEEF5',
          surfaceDialog: '#FFFFFF',
          primary: '#3F51B5',
          onPrimary: '#FFFFFF',
          btnTonal: '#ECEEF7',
          tonePrimaryBg: '#E6E9FB',
          tonePrimaryFg: '#3041A6'
        };
    }
  }

  switch (key) {
    case 'sakura':
      return {
        bg: '#140F12',
        surface: '#1F181C',
        surfaceVariant: '#2D2228',
        surfaceDialog: '#271E23',
        primary: '#FFAFD0',
        onPrimary: '#5E0D34',
        btnTonal: '#3A2530',
        tonePrimaryBg: '#56203B',
        tonePrimaryFg: '#FFD8E7'
      };
    case 'ocean':
      return {
        bg: '#0D1318',
        surface: '#161F27',
        surfaceVariant: '#212E3A',
        surfaceDialog: '#1C2731',
        primary: '#8AD0FF',
        onPrimary: '#00344F',
        btnTonal: '#1F3242',
        tonePrimaryBg: '#123B58',
        tonePrimaryFg: '#C7E7FF'
      };
    case 'forest':
      return {
        bg: '#0E1411',
        surface: '#17201B',
        surfaceVariant: '#223029',
        surfaceDialog: '#1D2822',
        primary: '#8EDDB5',
        onPrimary: '#003822',
        btnTonal: '#20342A',
        tonePrimaryBg: '#14422E',
        tonePrimaryFg: '#C0F3D8'
      };
    case 'amber':
      return {
        bg: '#15120D',
        surface: '#201B14',
        surfaceVariant: '#30271C',
        surfaceDialog: '#292219',
        primary: '#FFB95C',
        onPrimary: '#482900',
        btnTonal: '#382C1B',
        tonePrimaryBg: '#53360B',
        tonePrimaryFg: '#FFE0B2'
      };
    case 'violet':
      return {
        bg: '#120F17',
        surface: '#1C1824',
        surfaceVariant: '#292336',
        surfaceDialog: '#231E2E',
        primary: '#D2BCFF',
        onPrimary: '#3A1970',
        btnTonal: '#312845',
        tonePrimaryBg: '#462B78',
        tonePrimaryFg: '#EADDFF'
      };
    default:
      return {
        bg: '#0E1014',
        surface: '#181B21',
        surfaceVariant: '#242832',
        surfaceDialog: '#1F232B',
        primary: '#A9B6FF',
        onPrimary: '#0F1A5C',
        btnTonal: '#2A2F3C',
        tonePrimaryBg: '#283263',
        tonePrimaryFg: '#C5CEFF'
      };
  }
}

function normalizePaletteKeyArg(raw: string | undefined): ColorPaletteKey {
  if (
    raw === 'sakura' ||
    raw === 'ocean' ||
    raw === 'forest' ||
    raw === 'amber' ||
    raw === 'violet' ||
    raw === 'custom'
  ) {
    return raw;
  }
  return 'indigo';
}

export function getPaletteSwatchColors(
  key: ColorPaletteKey,
  isDark: boolean,
  customSeed: string = DEFAULT_CUSTOM_PALETTE_COLOR
): PaletteSwatchColors {
  const tokens: CustomPaletteTokens = key === 'custom'
    ? deriveCustomPaletteTokens(customSeed, isDark)
    : builtInPaletteTokens(key, isDark);
  return {
    primary: tokens.primary,
    onPrimary: tokens.onPrimary,
    tonalBg: tokens.tonePrimaryBg,
    canvasBg: tokens.bg
  };
}

export function colorPaletteLabel(
  key: ColorPaletteKey,
  customSeed: string = DEFAULT_CUSTOM_PALETTE_COLOR
): string {
  if (key === 'custom') {
    return '自定义 ' + sanitizeHexColor(customSeed, DEFAULT_CUSTOM_PALETTE_COLOR);
  }
  for (let i = 0; i < PALETTE_PRESETS.length; i++) {
    if (PALETTE_PRESETS[i].key === key) {
      return PALETTE_PRESETS[i].label;
    }
  }
  return '经典靛蓝';
}

export function colorPaletteShortLabel(key: ColorPaletteKey): string {
  if (key === 'custom') {
    return '自定义';
  }
  for (let i = 0; i < PALETTE_PRESETS.length; i++) {
    if (PALETTE_PRESETS[i].key === key) {
      return PALETTE_PRESETS[i].shortLabel;
    }
  }
  return '靛蓝';
}

export function resolveActivePalette(
  systemColorMode: number,
  themeMode?: string,
  paletteKey?: string,
  customSeed?: string
): ThemePalette {
  // Rows already supply all three @StorageProp values. Only consult AppStorage for omitted options.
  const mode: string | undefined = themeMode !== undefined && themeMode.length > 0
    ? themeMode : AppStorage.get<string>('alicehub_theme_mode');
  const resolvedMode: string = mode !== undefined && mode.length > 0 ? mode : 'auto';
  const resolvedPaletteKey: ColorPaletteKey = normalizePaletteKeyArg(
    paletteKey !== undefined && paletteKey.length > 0 ? paletteKey : AppStorage.get<string>('alicehub_color_palette')
  );
  const seed: string | undefined = customSeed !== undefined && customSeed.length > 0
    ? customSeed : AppStorage.get<string>('alicehub_custom_palette_color');
  const resolvedSeed: string = seed !== undefined && seed.length > 0 ? seed : DEFAULT_CUSTOM_PALETTE_COLOR;

  let isDark: boolean = systemColorMode === ConfigurationConstant.ColorMode.COLOR_MODE_DARK;
  if (resolvedMode === 'dark') {
    isDark = true;
  } else if (resolvedMode === 'light') {
    isDark = false;
  }

  const paletteCacheKey: string = (isDark ? '1' : '0') + '|' + resolvedPaletteKey + '|' +
    (resolvedPaletteKey === 'custom' ? resolvedSeed : '');
  const cachedPalette: ThemePalette | undefined = paletteMemoCache.get(paletteCacheKey);
  if (cachedPalette !== undefined) {
    return cachedPalette;
  }

  const tokens: CustomPaletteTokens = resolvedPaletteKey === 'custom'
    ? deriveCustomPaletteTokens(resolvedSeed, isDark)
    : builtInPaletteTokens(resolvedPaletteKey, isDark);

  let builtPalette: ThemePalette;
  if (isDark) {
    builtPalette = {
      isDark: true,
      paletteKey: resolvedPaletteKey,
      background: tokens.bg,
      surface: tokens.surface,
      surfaceVariant: tokens.surfaceVariant,
      surfaceDialog: tokens.surfaceDialog,
      cardBorder: '#1AFFFFFF',
      textPrimary: '#ECEEF4',
      textSecondary: '#A4AAB8',
      textMuted: '#8B92A3',
      textDisabled: '#555B68',
      accent: tokens.primary,
      onAccent: tokens.onPrimary,
      btnTonal: tokens.btnTonal,
      btnDisabled: '#22262E',
      chipBg: tokens.tonePrimaryBg,
      chipText: tokens.tonePrimaryFg,
      neutralBg: '#242832',
      neutralFg: '#A8AFBF',
      infoBg: '#122B47',
      infoFg: '#85C2FF',
      danger: '#FF9A94',
      dangerBg: '#3E1D1F',
      success: '#6EE0A0',
      successBg: '#112E1F',
      warning: '#FFC870',
      warningBg: '#36250E',
      engineS4Bg: '#0F2E3A',
      engineS4Fg: '#74D9F2',
      engineS35Bg: '#261E46',
      engineS35Fg: '#C8B6FF',
      engineS13Bg: '#3B1B2B',
      engineS13Fg: '#F5A4CA',
      favoriteStar: '#FFC947',
      divider: '#14FFFFFF'
    };
  } else {
    builtPalette = {
      isDark: false,
      paletteKey: resolvedPaletteKey,
      background: tokens.bg,
      surface: tokens.surface,
      surfaceVariant: tokens.surfaceVariant,
      surfaceDialog: tokens.surfaceDialog,
      cardBorder: '#14101828',
      textPrimary: '#171A21',
      textSecondary: '#505666',
      textMuted: '#666D7D',
      textDisabled: '#A9AEBA',
      accent: tokens.primary,
      onAccent: tokens.onPrimary,
      btnTonal: tokens.btnTonal,
      btnDisabled: '#EEF0F4',
      chipBg: tokens.tonePrimaryBg,
      chipText: tokens.tonePrimaryFg,
      neutralBg: '#EFF1F6',
      neutralFg: '#535B6B',
      infoBg: '#E6F2FE',
      infoFg: '#1560BC',
      danger: '#C22A2A',
      dangerBg: '#FDECEC',
      success: '#17743E',
      successBg: '#E7F7ED',
      warning: '#AB5405',
      warningBg: '#FFF1DD',
      engineS4Bg: '#E2F4FA',
      engineS4Fg: '#0A698A',
      engineS35Bg: '#F0ECFD',
      engineS35Fg: '#5D3CC2',
      engineS13Bg: '#FCEBF2',
      engineS13Fg: '#A32F65',
      favoriteStar: '#CC7A00',
      divider: '#12101828'
    };
  }

  putBoundedCache<ThemePalette>(paletteMemoCache, paletteCacheKey, builtPalette, MAX_PALETTE_CACHE_SIZE);
  return builtPalette;
}

export function getThemePalette(colorMode: number): ThemePalette {
  return resolveActivePalette(colorMode);
}

export function createDefaultLightPalette(): ThemePalette {
  return {
    isDark: false,
    paletteKey: 'indigo',
    background: '#F3F4F8',
    surface: '#FFFFFF',
    surfaceVariant: '#ECEEF5',
    surfaceDialog: '#FFFFFF',
    cardBorder: '#14101828',
    textPrimary: '#171A21',
    textSecondary: '#505666',
    textMuted: '#666D7D',
    textDisabled: '#A9AEBA',
    accent: '#3F51B5',
    onAccent: '#FFFFFF',
    btnTonal: '#ECEEF7',
    btnDisabled: '#EEF0F4',
    chipBg: '#E6E9FB',
    chipText: '#3041A6',
    neutralBg: '#EFF1F6',
    neutralFg: '#535B6B',
    infoBg: '#E6F2FE',
    infoFg: '#1560BC',
    danger: '#C22A2A',
    dangerBg: '#FDECEC',
    success: '#17743E',
    successBg: '#E7F7ED',
    warning: '#AB5405',
    warningBg: '#FFF1DD',
    engineS4Bg: '#E2F4FA',
    engineS4Fg: '#0A698A',
    engineS35Bg: '#F0ECFD',
    engineS35Fg: '#5D3CC2',
    engineS13Bg: '#FCEBF2',
    engineS13Fg: '#A32F65',
    favoriteStar: '#CC7A00',
    divider: '#12101828'
  };
}

export function engineDisplayName(engine: GameEngine): string {
  switch (engine) {
    case 'xsystem4':
      return 'System 4';
    case 'xsystem35':
      return 'System 3.5';
    case 'system3':
      return 'System 1–3';
  }
}

export function engineBadgeBg(engine: GameEngine, isDark: boolean): string {
  if (engine === 'xsystem4') {
    return isDark ? '#0F2E3A' : '#E2F4FA';
  }
  if (engine === 'xsystem35') {
    return isDark ? '#261E46' : '#F0ECFD';
  }
  return isDark ? '#3B1B2B' : '#FCEBF2';
}

export function engineBadgeFg(engine: GameEngine, isDark: boolean): string {
  if (engine === 'xsystem4') {
    return isDark ? '#74D9F2' : '#0A698A';
  }
  if (engine === 'xsystem35') {
    return isDark ? '#C8B6FF' : '#5D3CC2';
  }
  return isDark ? '#F5A4CA' : '#A32F65';
}

export function formatBytes(bytes: number): string {
  if (bytes <= 0) {
    return '0 B';
  }
  const gb: number = 1024 * 1024 * 1024;
  const mb: number = 1024 * 1024;
  const kb: number = 1024;
  if (bytes >= gb) {
    return (bytes / gb).toFixed(2) + ' GB';
  }
  if (bytes >= mb) {
    return (bytes / mb).toFixed(1) + ' MB';
  }
  if (bytes >= kb) {
    return Math.round(bytes / kb).toString() + ' KB';
  }
  return Math.round(bytes).toString() + ' B';
}

export function formatTimestamp(ms: number): string {
  if (ms <= 0) {
    return '';
  }
  const d: Date = new Date(ms);
  const y: string = d.getFullYear().toString();
  const m: string = (d.getMonth() + 1).toString().padStart(2, '0');
  const day: string = d.getDate().toString().padStart(2, '0');
  const h: string = d.getHours().toString().padStart(2, '0');
  const min: string = d.getMinutes().toString().padStart(2, '0');
  return `${y}-${m}-${day} ${h}:${min}`;
}
