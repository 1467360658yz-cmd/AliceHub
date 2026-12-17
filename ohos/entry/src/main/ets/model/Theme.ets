import { ConfigurationConstant } from '@kit.AbilityKit';
import { GameEngine } from './Types';

export interface RgbColor {
  r: number;
  g: number;
  b: number;
}

export interface ThemePalette {
  isDark: boolean;
  background: string;
  surface: string;
  surfaceVariant: string;
  cardBorder: string;
  textPrimary: string;
  textSecondary: string;
  textMuted: string;
  accent: string;
  onAccent: string;
  chipBg: string;
  chipText: string;
  danger: string;
  dangerBg: string;
  success: string;
  successBg: string;
  warning: string;
  warningBg: string;
  divider: string;
}

export function getThemePalette(colorMode: number): ThemePalette {
  const isDark: boolean = colorMode === ConfigurationConstant.ColorMode.COLOR_MODE_DARK;
  if (isDark) {
    return {
      isDark: true,
      background: '#0E1014',
      surface: '#181B21',
      surfaceVariant: '#242832',
      cardBorder: '#2D3240',
      textPrimary: '#F2F4F8',
      textSecondary: '#B8C0D0',
      textMuted: '#8892A6',
      accent: '#8FA2FF',
      onAccent: '#0E153A',
      chipBg: '#273056',
      chipText: '#CED8FF',
      danger: '#FF7A7A',
      dangerBg: '#3A1D22',
      success: '#6AE0A7',
      successBg: '#163526',
      warning: '#FFCA6C',
      warningBg: '#3B2D14',
      divider: '#282C38'
    };
  }
  return {
    isDark: false,
    background: '#F3F4F8',
    surface: '#FFFFFF',
    surfaceVariant: '#ECEEF5',
    cardBorder: '#E1E5F0',
    textPrimary: '#161922',
    textSecondary: '#4B5263',
    textMuted: '#727B8E',
    accent: '#3F51B5',
    onAccent: '#FFFFFF',
    chipBg: '#E4E7F8',
    chipText: '#2A3998',
    danger: '#C62828',
    dangerBg: '#FDECEC',
    success: '#1B7A4B',
    successBg: '#E4F7ED',
    warning: '#9A5B00',
    warningBg: '#FFF3DF',
    divider: '#E6E9F2'
  };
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

function toHexByte(v: number): string {
  const clamped: number = Math.max(0, Math.min(255, Math.round(v)));
  const s: string = clamped.toString(16).toUpperCase();
  return s.length === 1 ? '0' + s : s;
}

export function formatRgbHex(rgb: RgbColor): string {
  return '#' + toHexByte(rgb.r) + toHexByte(rgb.g) + toHexByte(rgb.b);
}

function linearizeChannel(channel255: number): number {
  const s: number = channel255 / 255.0;
  return s <= 0.03928 ? s / 12.92 : Math.pow((s + 0.055) / 1.055, 2.4);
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
  const t: number = Math.max(0, Math.min(1, ratio));
  return {
    r: a.r + (b.r - a.r) * t,
    g: a.g + (b.g - a.g) * t,
    b: a.b + (b.b - a.b) * t
  };
}

/**
 * Tunes a game accent hex color so it achieves WCAG AA contrast against either
 * light white cards or dark slate cards (prevents unreadable yellow-on-white).
 */
export function computeReadableAccent(rawHex: string, isDark: boolean): string {
  const base: RgbColor = parseHexColor(rawHex, isDark ? '#8FA2FF' : '#3F51B5');
  const surface: RgbColor = isDark ? { r: 24, g: 27, b: 33 } : { r: 255, g: 255, b: 255 };
  const targetRatio: number = isDark ? 5.2 : 4.7;
  if (contrastRatio(base, surface) >= targetRatio) {
    return formatRgbHex(base);
  }
  const anchor: RgbColor = isDark ? { r: 244, g: 246, b: 252 } : { r: 18, g: 20, b: 28 };
  let lo: number = 0.0;
  let hi: number = 1.0;
  let best: RgbColor = base;
  for (let i = 0; i < 14; i++) {
    const mid: number = (lo + hi) * 0.5;
    const candidate: RgbColor = blendRgb(base, anchor, mid);
    if (contrastRatio(candidate, surface) >= targetRatio) {
      best = candidate;
      hi = mid;
    } else {
      lo = mid;
    }
  }
  return formatRgbHex(best);
}

/**
 * Computes a high-contrast foreground color (#FFFFFF or #111318) on top of a colored button/badge.
 */
export function computeOnColor(bgHex: string): string {
  const bg: RgbColor = parseHexColor(bgHex, '#3F51B5');
  const white: RgbColor = { r: 255, g: 255, b: 255 };
  const dark: RgbColor = { r: 17, g: 19, b: 24 };
  return contrastRatio(bg, white) >= contrastRatio(bg, dark) ? '#FFFFFF' : '#111318';
}

export function computeSoftTintBg(rawHex: string, isDark: boolean): string {
  const accent: RgbColor = parseHexColor(rawHex, '#3F51B5');
  const base: RgbColor = isDark ? { r: 24, g: 27, b: 33 } : { r: 255, g: 255, b: 255 };
  return formatRgbHex(blendRgb(base, accent, isDark ? 0.24 : 0.14));
}

export function engineDisplayName(engine: GameEngine): string {
  switch (engine) {
    case 'xsystem4':
      return 'System 4';
    case 'xsystem35':
      return 'System 3.5';
    case 'system3':
      return 'System 3';
  }
}

export function engineBadgeBg(engine: GameEngine, isDark: boolean): string {
  if (engine === 'xsystem4') {
    return isDark ? '#25315E' : '#E3E9FC';
  }
  if (engine === 'xsystem35') {
    return isDark ? '#1B3A35' : '#DEF4EE';
  }
  return isDark ? '#3D2B1A' : '#FCECD8';
}

export function engineBadgeFg(engine: GameEngine, isDark: boolean): string {
  if (engine === 'xsystem4') {
    return isDark ? '#B9C8FF' : '#263B9E';
  }
  if (engine === 'xsystem35') {
    return isDark ? '#8AE6CE' : '#146652';
  }
  return isDark ? '#FFD094' : '#8C4E00';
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
