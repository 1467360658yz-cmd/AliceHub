export interface LaunchConfig {
  engine: string; // 'xsystem4' | 'xsystem35' | 'system3'
  args: string[];
  env?: Record<string, string>;
  workDir: string;
}

export interface ExtractResult {
  ok: boolean;
  filesExtracted: number;
  error?: string;
}

export interface AudioMixerState {
  master: number;
  bgm: number;
  se: number;
  voice: number;
  muteMask: number;
}

export const initBridge: (filesDir: string, cacheDir: string) => boolean;
export const probeNativeDirAccess: (dirPath: string) => boolean;
export const launchGame: (
  config: LaunchConfig,
  onExit: (exitCode: number, errorMessage: string) => void
) => boolean;
export const launchGameAsync: (
  config: LaunchConfig,
  onExit?: (exitCode: number, errorMessage: string) => void
) => Promise<boolean>;
export const stopGame: () => void;
export const restartGame: () => boolean;
export const isGameRunning: () => boolean;
export const notifyBackground: (inBackground: boolean) => void;

// Archive extraction (ZIP / 7z / RAR / TAR / ISO via libarchive)
export const extractArchive: (
  archivePath: string,
  destDir: string,
  onProgress?: (filesDone: number, bytesDone: number, currentEntry: string) => void
) => Promise<ExtractResult>;
export const extractArchiveFd: (
  fd: number,
  destDir: string,
  onProgress?: (filesDone: number, bytesDone: number, currentEntry: string) => void
) => Promise<ExtractResult>;
export const cancelArchiveExtraction: () => void;
export const cancelArchiveExtract: () => void;

// Runtime speed & Ctrl fast-forward
export const setGameSpeed: (percent: number) => void;
export const getGameSpeed: () => number;
export const setCtrlSkip: (enabled: boolean) => void;
export const getCtrlSkip: () => boolean;

// Independent audio mixer (persisted by ArkTS)
export const setAudioMixer: (master: number, bgm: number, se: number, voice: number, muteMask: number) => void;
export const getAudioMixerJson: () => string;

// Pure screenshot to PNG file
export const saveScreenshot: (outputPath: string) => boolean;
export const saveScreenshotAsync: (outputPath: string) => Promise<boolean>;

// Font scale, scrollbar scale, typography adjustments & upscaler hot-switch
export const setFontScale: (percent: number, scrollbarPercent?: number) => void;
export const getFontScale: () => number;
export const setFontAdjustments: (letterSpacingPercent: number, lineSpacingPercent: number, overflowGuard: boolean) => void;
export const getFontAdjustmentsJson: () => string;
export const setUpscaler: (mode: string, strength: number, vibrance: number, gamma: number) => boolean;

// Quick-save 10 slots (System 4)
export const quickSaveSlot: (slot: number, thumbPath: string) => boolean;
export const quickSaveSlotAsync: (slot: number, thumbPath: string) => Promise<boolean>;
export const quickLoadSlot: (slot: number) => boolean;
export const quickLoadSlotAsync: (slot: number) => Promise<boolean>;
export const quickDeleteSlot: (slot: number) => boolean;
export const quickListSlotsJson: () => string;

// Live game modifier (System 4 / System 3.5 / System 3)
export const getModifierStateJson: () => string;
export const getModifierLocksJson: () => string;
export const setModifierLocksJson: (locksJson: string) => boolean;
export const applyModifierAction: (actionJson: string) => string;

// Virtual gamepad & synthetic input
export const setGamepadConfigJson: (configJson: string) => void;
export const setVirtualStick: (stickId: number, x: number, y: number) => void;
export const setVirtualDpad: (up: boolean, down: boolean, left: boolean, right: boolean) => void;
export const setVirtualButton: (buttonId: number, pressed: boolean) => void;
export const clearVirtualInputs: () => void;
export const sendKeyEvent: (sdlScancode: number, pressed: boolean) => void;
export const sendMouseButton: (button: number, pressed: boolean) => void;

// AI Translation hook (System 4 / System 3.5 / System 3)
export const setAiTranslateCallback: (
  callback: ((sourceText: string) => void) | null
) => void;
export const submitAiTranslation: (sourceText: string, translatedText: string) => void;
export const setAiTranslateEnabled: (enabled: boolean, prefetch: boolean) => void;

// System 4 HTTPDownloader async bridge (raw byte transport)
export const setHttpBackend: (
  onRequest: ((reqId: number, isPost: boolean, url: string, body: ArrayBuffer | null) => void) | null,
  onCancel: ((reqId: number) => void) | null
) => void;
export const submitHttpResponse: (
  reqId: number,
  ok: boolean,
  data: ArrayBuffer | null
) => void;

// Offline Rance 10 save editor & PC save export (via libxsystem4.so)
export const readLocalSaveSummary: (path: string) => string;
export const writeLocalSaveMod: (path: string, modJson: string) => boolean;
export const readGlobalSaveSummary: (globalPath: string, collectionPath: string) => string;
export const writeGlobalSaveMod: (globalPath: string, collectionPath: string, modJson: string) => boolean;
export const exportPcSaveFile: (srcPath: string, dstPath: string) => boolean;

// Multi-protocol save sync transport (SMB2/3, SFTP, FTP/FTPS, NFSv3/v4)
export interface NativeSyncResult {
  ok: boolean;
  code: number;
  error: string;
}

export interface NativeSyncOpenResult {
  ok: boolean;
  code: number;
  error: string;
  sessionId: number;
}

export interface NativeSyncListResult {
  ok: boolean;
  code: number;
  error: string;
  notFound: boolean;
  entriesJson: string;
}

export interface NativeSyncDownloadResult {
  ok: boolean;
  code: number;
  error: string;
  data: ArrayBuffer | null;
}

export interface NativeSyncUploadResult {
  ok: boolean;
  code: number;
  error: string;
  metaTag: string;
  mtimeSec: number;
}

export const syncTestConnection: (
  protocol: string,
  serverUrl: string,
  username: string,
  password: string,
  remotePath: string,
  smbDomain: string,
  sshPrivateKey: string,
  tlsInsecure: boolean
) => Promise<NativeSyncResult>;
export const syncOpenSession: (
  protocol: string,
  serverUrl: string,
  username: string,
  password: string,
  remotePath: string,
  smbDomain: string,
  sshPrivateKey: string,
  tlsInsecure: boolean
) => Promise<NativeSyncOpenResult>;
export const syncCloseSession: (sessionId: number) => void;
export const syncCancelSession: (sessionId: number) => void;
export const syncEnsureDir: (sessionId: number, relDir: string) => Promise<NativeSyncResult>;
export const syncListDir: (
  sessionId: number,
  relDir: string,
  parentRel: string
) => Promise<NativeSyncListResult>;
export const syncDownload: (sessionId: number, relPath: string) => Promise<NativeSyncDownloadResult>;
export const syncUpload: (
  sessionId: number,
  relPath: string,
  data: ArrayBuffer,
  expectedMetaTag: string,
  createOnly: boolean
) => Promise<NativeSyncUploadResult>;
