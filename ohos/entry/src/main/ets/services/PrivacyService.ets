import { window } from '@kit.ArkUI';
import { cryptoFramework } from '@kit.CryptoArchitectureKit';
import { hilog } from '@kit.PerformanceAnalysisKit';
import { cloneGlobalSettings, GlobalSettings } from '../model/Types';
import { SettingsService } from './SettingsService';

const LOG_DOMAIN: number = 0xA11C;
const LOG_TAG: string = 'PrivacyService';

export const PRIVACY_LOCKED_STORAGE_KEY: string = 'alicehub_privacy_locked';
export const MIN_PATTERN_DOTS: number = 4;
export const MAX_PATTERN_FAILURES: number = 5;
export const PATTERN_COOLDOWN_MS: number = 30000;

const SHA256_K: number[] = [
  0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
  0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
  0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
  0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
  0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
  0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
  0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
  0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
];

function rotr32(x: number, n: number): number {
  return ((x >>> n) | (x << (32 - n))) >>> 0;
}

function sha256AsciiHex(text: string): string {
  const bytes: number[] = [];
  for (let i = 0; i < text.length; i++) {
    bytes.push(text.charCodeAt(i) & 0xFF);
  }
  const bitLenHi: number = Math.floor((bytes.length * 8) / 4294967296);
  const bitLenLo: number = (bytes.length * 8) >>> 0;
  bytes.push(0x80);
  while ((bytes.length % 64) !== 56) {
    bytes.push(0);
  }
  bytes.push((bitLenHi >>> 24) & 0xFF);
  bytes.push((bitLenHi >>> 16) & 0xFF);
  bytes.push((bitLenHi >>> 8) & 0xFF);
  bytes.push(bitLenHi & 0xFF);
  bytes.push((bitLenLo >>> 24) & 0xFF);
  bytes.push((bitLenLo >>> 16) & 0xFF);
  bytes.push((bitLenLo >>> 8) & 0xFF);
  bytes.push(bitLenLo & 0xFF);

  let h0: number = 0x6a09e667;
  let h1: number = 0xbb67ae85;
  let h2: number = 0x3c6ef372;
  let h3: number = 0xa54ff53a;
  let h4: number = 0x510e527f;
  let h5: number = 0x9b05688c;
  let h6: number = 0x1f83d9ab;
  let h7: number = 0x5be0cd19;

  const w: number[] = new Array<number>(64).fill(0);
  for (let offset = 0; offset < bytes.length; offset += 64) {
    for (let i = 0; i < 16; i++) {
      const idx: number = offset + i * 4;
      w[i] = (((bytes[idx] << 24) | (bytes[idx + 1] << 16) | (bytes[idx + 2] << 8) | bytes[idx + 3]) >>> 0);
    }
    for (let i = 16; i < 64; i++) {
      const s0: number = (rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >>> 3)) >>> 0;
      const s1: number = (rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >>> 10)) >>> 0;
      w[i] = (w[i - 16] + s0 + w[i - 7] + s1) >>> 0;
    }

    let a: number = h0;
    let b: number = h1;
    let c: number = h2;
    let d: number = h3;
    let e: number = h4;
    let f: number = h5;
    let g: number = h6;
    let h: number = h7;

    for (let i = 0; i < 64; i++) {
      const S1: number = (rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25)) >>> 0;
      const ch: number = ((e & f) ^ ((~e) & g)) >>> 0;
      const temp1: number = (h + S1 + ch + SHA256_K[i] + w[i]) >>> 0;
      const S0: number = (rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22)) >>> 0;
      const maj: number = ((a & b) ^ (a & c) ^ (b & c)) >>> 0;
      const temp2: number = (S0 + maj) >>> 0;

      h = g;
      g = f;
      f = e;
      e = (d + temp1) >>> 0;
      d = c;
      c = b;
      b = a;
      a = (temp1 + temp2) >>> 0;
    }

    h0 = (h0 + a) >>> 0;
    h1 = (h1 + b) >>> 0;
    h2 = (h2 + c) >>> 0;
    h3 = (h3 + d) >>> 0;
    h4 = (h4 + e) >>> 0;
    h5 = (h5 + f) >>> 0;
    h6 = (h6 + g) >>> 0;
    h7 = (h7 + h) >>> 0;
  }

  const state: number[] = [h0, h1, h2, h3, h4, h5, h6, h7];
  const hexChars: string = '0123456789abcdef';
  let out: string = '';
  for (let i = 0; i < state.length; i++) {
    const word: number = state[i];
    for (let shift = 28; shift >= 0; shift -= 4) {
      out += hexChars.charAt((word >>> shift) & 0x0F);
    }
  }
  return out;
}

function generateSaltHex(): string {
  const hexChars: string = '0123456789abcdef';
  try {
    const rand: cryptoFramework.Random = cryptoFramework.createRandom();
    const blob: cryptoFramework.DataBlob = rand.generateRandomSync(16);
    let out: string = '';
    for (let i = 0; i < blob.data.length; i++) {
      const v: number = blob.data[i] & 0xFF;
      out += hexChars.charAt((v >>> 4) & 0x0F) + hexChars.charAt(v & 0x0F);
    }
    if (out.length === 32) {
      return out;
    }
  } catch (_err) {
    // Fallback below
  }
  let fallback: string = '';
  const seed: string = String(Date.now()) + ':' + String(Math.random());
  fallback = sha256AsciiHex(seed).substring(0, 32);
  return fallback;
}

export function intermediatePatternDot(fromDot: number, toDot: number): number {
  if (fromDot < 0 || fromDot > 8 || toDot < 0 || toDot > 8 || fromDot === toDot) {
    return -1;
  }
  const r1: number = Math.floor(fromDot / 3);
  const c1: number = fromDot % 3;
  const r2: number = Math.floor(toDot / 3);
  const c2: number = toDot % 3;
  if (((r2 - r1) % 2) === 0 && ((c2 - c1) % 2) === 0) {
    const mid: number = Math.floor((r1 + r2) / 2) * 3 + Math.floor((c1 + c2) / 2);
    if (mid !== fromDot && mid !== toDot) {
      return mid;
    }
  }
  return -1;
}

export function normalizePattern(dots: number[]): number[] {
  const out: number[] = [];
  for (let i = 0; i < dots.length; i++) {
    const d: number = Math.floor(dots[i]);
    if (d < 0 || d > 8 || out.indexOf(d) >= 0) {
      continue;
    }
    if (out.length > 0) {
      const mid: number = intermediatePatternDot(out[out.length - 1], d);
      if (mid >= 0 && out.indexOf(mid) < 0) {
        out.push(mid);
      }
    }
    out.push(d);
  }
  return out;
}

export function patternsEqual(a: number[], b: number[]): boolean {
  if (a.length !== b.length) {
    return false;
  }
  for (let i = 0; i < a.length; i++) {
    if (a[i] !== b[i]) {
      return false;
    }
  }
  return true;
}

export function hashPattern(dots: number[], saltHex: string): string {
  const payload: string = saltHex + ':' + dots.join('-');
  return sha256AsciiHex(payload);
}

function constantTimeEquals(a: string, b: string): boolean {
  if (a.length !== b.length) {
    return false;
  }
  let diff: number = 0;
  for (let i = 0; i < a.length; i++) {
    diff = diff | (a.charCodeAt(i) ^ b.charCodeAt(i));
  }
  return diff === 0;
}

export class PrivacyService {
  private static instance: PrivacyService | null = null;
  private failedAttempts: number = 0;
  private cooldownUntilMs: number = 0;

  public static getInstance(): PrivacyService {
    if (PrivacyService.instance === null) {
      PrivacyService.instance = new PrivacyService();
    }
    return PrivacyService.instance;
  }

  public isSecureScreenEnabled(): boolean {
    const s: GlobalSettings = SettingsService.getInstance().getGlobalSettings();
    return s.privacySecureScreen === true;
  }

  public isAppLockEnabled(): boolean {
    const s: GlobalSettings = SettingsService.getInstance().getGlobalSettings();
    return s.privacyAppLockEnabled === true &&
      s.privacyPatternSalt.length > 0 &&
      s.privacyPatternHash.length > 0;
  }

  public setSecureScreenEnabled(enabled: boolean): void {
    const next: GlobalSettings = cloneGlobalSettings(SettingsService.getInstance().getGlobalSettings());
    next.privacySecureScreen = enabled;
    SettingsService.getInstance().saveGlobalSettings(next);
    this.applySecureScreen();
  }

  public savePatternAndEnable(dots: number[]): boolean {
    const normalized: number[] = normalizePattern(dots);
    if (normalized.length < MIN_PATTERN_DOTS) {
      return false;
    }
    const salt: string = generateSaltHex();
    const digest: string = hashPattern(normalized, salt);
    const next: GlobalSettings = cloneGlobalSettings(SettingsService.getInstance().getGlobalSettings());
    next.privacyAppLockEnabled = true;
    next.privacyPatternSalt = salt;
    next.privacyPatternHash = digest;
    SettingsService.getInstance().saveGlobalSettings(next);
    this.markUnlocked();
    return true;
  }

  public verifyPattern(dots: number[]): boolean {
    const s: GlobalSettings = SettingsService.getInstance().getGlobalSettings();
    if (s.privacyPatternSalt.length === 0 || s.privacyPatternHash.length === 0) {
      return false;
    }
    const normalized: number[] = normalizePattern(dots);
    if (normalized.length < MIN_PATTERN_DOTS) {
      return false;
    }
    const actual: string = hashPattern(normalized, s.privacyPatternSalt);
    return constantTimeEquals(s.privacyPatternHash, actual);
  }

  public disableAppLock(): void {
    const next: GlobalSettings = cloneGlobalSettings(SettingsService.getInstance().getGlobalSettings());
    next.privacyAppLockEnabled = false;
    next.privacyPatternSalt = '';
    next.privacyPatternHash = '';
    SettingsService.getInstance().saveGlobalSettings(next);
    this.markUnlocked();
  }

  public formatSummary(): string {
    const secure: boolean = this.isSecureScreenEnabled();
    const lock: boolean = this.isAppLockEnabled();
    if (secure && lock) {
      return '安全屏幕 · 应用锁';
    }
    if (secure) {
      return '安全屏幕';
    }
    if (lock) {
      return '应用锁';
    }
    return '未开启';
  }

  public initializeOnLaunch(): void {
    const shouldLock: boolean = this.isAppLockEnabled();
    AppStorage.setOrCreate<boolean>(PRIVACY_LOCKED_STORAGE_KEY, shouldLock);
    this.applySecureScreen();
  }

  public onAppBackground(): void {
    if (this.isAppLockEnabled()) {
      AppStorage.setOrCreate<boolean>(PRIVACY_LOCKED_STORAGE_KEY, true);
    }
    this.applySecureScreen();
  }

  public onAppForeground(): void {
    this.applySecureScreen();
  }

  public markUnlocked(): void {
    this.failedAttempts = 0;
    this.cooldownUntilMs = 0;
    AppStorage.setOrCreate<boolean>(PRIVACY_LOCKED_STORAGE_KEY, false);
    this.applySecureScreen();
  }

  public remainingCooldownSeconds(): number {
    const diff: number = this.cooldownUntilMs - Date.now();
    if (diff <= 0) {
      return 0;
    }
    return Math.ceil(diff / 1000);
  }

  public recordFailedAttempt(): number {
    this.failedAttempts += 1;
    if (this.failedAttempts >= MAX_PATTERN_FAILURES) {
      this.cooldownUntilMs = Date.now() + PATTERN_COOLDOWN_MS;
      this.failedAttempts = 0;
    }
    return this.remainingCooldownSeconds();
  }

  public applySecureScreen(explicitWin?: window.Window | null): void {
    const win: window.Window | undefined = (explicitWin !== undefined && explicitWin !== null)
      ? explicitWin
      : AppStorage.get<window.Window>('alicehub_window');
    if (win === undefined) {
      return;
    }
    const locked: boolean = AppStorage.get<boolean>(PRIVACY_LOCKED_STORAGE_KEY) === true;
    const enablePrivacy: boolean = this.isSecureScreenEnabled() || locked;
    try {
      win.setWindowPrivacyMode(enablePrivacy).catch((err: Error) => {
        hilog.warn(LOG_DOMAIN, LOG_TAG, 'setWindowPrivacyMode failed: %{public}s', err.message);
      });
    } catch (syncErr) {
      const msg: string = syncErr instanceof Error ? syncErr.message : String(syncErr);
      hilog.warn(LOG_DOMAIN, LOG_TAG, 'setWindowPrivacyMode sync failed: %{public}s', msg);
    }
  }
}
