import fvmNative, { RuntimeStats } from 'libfvm_native.so';
import { resourceManager } from '@kit.LocalizationKit';
import { hilog } from '@kit.PerformanceAnalysisKit';

const DOMAIN = 0x4656;
const TAG = 'FVM_Bridge';

export class NativeBridge {
  private static initialized: boolean = false;

  public static initPlatform(
    resMgr: resourceManager.ResourceManager,
    filesDir: string,
    cacheDir: string,
    deviceType: string
  ): boolean {
    if (NativeBridge.initialized) {
      return true;
    }
    try {
      const ok = fvmNative.initPlatform(resMgr, filesDir, cacheDir, deviceType);
      NativeBridge.initialized = ok;
      hilog.info(DOMAIN, TAG, 'initPlatform ok=%{public}s device=%{public}s filesDir=%{public}s',
        String(ok), deviceType, filesDir);
      return ok;
    } catch (err) {
      hilog.error(DOMAIN, TAG, 'initPlatform failed: %{public}s', JSON.stringify(err));
      return false;
    }
  }

  public static onLifecycle(state: string): void {
    try {
      fvmNative.onLifecycle(state);
    } catch (err) {
      hilog.error(DOMAIN, TAG, 'onLifecycle(%{public}s) failed: %{public}s', state, JSON.stringify(err));
    }
  }

  public static onDisplayMetrics(
    widthPx: number,
    heightPx: number,
    density: number,
    foldStatus: number,
    foldDisplayMode: number
  ): void {
    try {
      fvmNative.onDisplayMetrics(widthPx, heightPx, density, foldStatus, foldDisplayMode);
    } catch (err) {
      hilog.error(DOMAIN, TAG, 'onDisplayMetrics failed: %{public}s', JSON.stringify(err));
    }
  }

  public static setPaused(paused: boolean): void {
    try {
      fvmNative.setPaused(paused);
    } catch (err) {
      hilog.error(DOMAIN, TAG, 'setPaused failed: %{public}s', JSON.stringify(err));
    }
  }

  public static playTestSfx(freqHz?: number): void {
    try {
      fvmNative.playTestSfx(freqHz);
    } catch (err) {
      hilog.error(DOMAIN, TAG, 'playTestSfx failed: %{public}s', JSON.stringify(err));
    }
  }

  public static getRuntimeStats(): RuntimeStats | null {
    try {
      return fvmNative.getRuntimeStats();
    } catch (err) {
      hilog.error(DOMAIN, TAG, 'getRuntimeStats failed: %{public}s', JSON.stringify(err));
      return null;
    }
  }

  public static importSaveJson(json: string): boolean {
    try {
      return fvmNative.importSaveJson(json);
    } catch (err) {
      hilog.error(DOMAIN, TAG, 'importSaveJson failed: %{public}s', JSON.stringify(err));
      return false;
    }
  }

  public static exportPcV19SaveJson(): string {
    try {
      return fvmNative.exportPcV19SaveJson();
    } catch (err) {
      hilog.error(DOMAIN, TAG, 'exportPcV19SaveJson failed: %{public}s', JSON.stringify(err));
      return '';
    }
  }

  public static pollPendingSavePickerAction(): string {
    try {
      return fvmNative.pollPendingSavePickerAction();
    } catch (err) {
      hilog.error(DOMAIN, TAG, 'pollPendingSavePickerAction failed: %{public}s', JSON.stringify(err));
      return '';
    }
  }

  public static registerNativeEventListener(cb: (event: string) => void): void {
    try {
      fvmNative.registerNativeEventListener(cb);
    } catch (err) {
      hilog.error(DOMAIN, TAG, 'registerNativeEventListener failed: %{public}s', JSON.stringify(err));
    }
  }

  public static onBackPress(): boolean {
    try {
      return fvmNative.onBackPress();
    } catch (err) {
      hilog.error(DOMAIN, TAG, 'onBackPress failed: %{public}s', JSON.stringify(err));
      return false;
    }
  }
}
