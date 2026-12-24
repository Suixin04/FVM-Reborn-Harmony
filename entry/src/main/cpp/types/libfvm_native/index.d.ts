import type { resourceManager } from '@kit.LocalizationKit';

export interface RuntimeStats {
  fps: number;
  logicTicks: number;
  drawCalls: number;
  quads: number;
  vramBytes: number;
  asyncDecodedPages: number;
  glVersion: string;
  glRenderer: string;
  glVendor: string;
  esMajor: number;
  esMinor: number;
  astcSupported: boolean;
  maxTextureSize: number;
  maxTextureUnits: number;
  audioActive: boolean;
  gamePerfActive: boolean;
  surfaceWidth: number;
  surfaceHeight: number;
}

export const initPlatform: (
  resMgr: resourceManager.ResourceManager,
  filesDir: string,
  cacheDir: string,
  deviceType: string
) => boolean;

export const onLifecycle: (state: string) => void;

export const onDisplayMetrics: (
  widthPx: number,
  heightPx: number,
  density: number,
  foldStatus: number,
  foldDisplayMode: number
) => void;

export const setPaused: (paused: boolean) => void;

export const playTestSfx: (freqHz?: number) => void;

export const getRuntimeStats: () => RuntimeStats;

export const importSaveJson: (json: string) => boolean;

export const exportPcV19SaveJson: () => string;

export const pollPendingSavePickerAction: () => string;

export const registerNativeEventListener: (cb: (event: string) => void) => void;

export const onBackPress: () => boolean;
