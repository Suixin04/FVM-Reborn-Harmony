import { AbilityConstant, ConfigurationConstant, UIAbility, Want } from '@kit.AbilityKit';
import { hilog } from '@kit.PerformanceAnalysisKit';
import { display, window } from '@kit.ArkUI';
import { deviceInfo } from '@kit.BasicServicesKit';
import { NativeBridge } from '../bridge/NativeBridge';
import { MemoryBridge } from '../bridge/MemoryBridge';

const DOMAIN = 0x4656;
const TAG = 'FVM_Ability';

export default class EntryAbility extends UIAbility {
  private mainWindow: window.Window | null = null;
  private currentFoldStatus: number = 0;
  private currentFoldMode: number = 0;
  private foldStatusCb?: (status: display.FoldStatus) => void;
  private foldModeCb?: (mode: display.FoldDisplayMode) => void;

  onCreate(want: Want, launchParam: AbilityConstant.LaunchParam): void {
    hilog.info(DOMAIN, TAG, 'Ability onCreate deviceType=%{public}s api=%{public}d',
      deviceInfo.deviceType, deviceInfo.sdkApiVersion);

    NativeBridge.initPlatform(
      this.context.resourceManager,
      this.context.filesDir,
      this.context.cacheDir,
      deviceInfo.deviceType
    );
  }

  onDestroy(): void {
    hilog.info(DOMAIN, TAG, 'Ability onDestroy');
    this.unregisterDisplayListeners();
    NativeBridge.onLifecycle('destroy');
  }

  onMemoryLevel(level: AbilityConstant.MemoryLevel): void {
    MemoryBridge.handleMemoryLevel(level);
    NativeBridge.onLifecycle(`memory_${level}`);
  }

  onWindowStageCreate(windowStage: window.WindowStage): void {
    hilog.info(DOMAIN, TAG, 'Ability onWindowStageCreate');

    windowStage.getMainWindow((err, win) => {
      if (err.code || !win) {
        hilog.error(DOMAIN, TAG, 'getMainWindow failed: %{public}s', JSON.stringify(err));
        return;
      }
      this.mainWindow = win;
      this.configureWindowForDevice(win);
      this.registerDisplayAndWindowListeners(win);
    });

    windowStage.loadContent('pages/Index', (err) => {
      if (err.code) {
        hilog.error(DOMAIN, TAG, 'Failed to load pages/Index: %{public}s', JSON.stringify(err));
        return;
      }
      hilog.info(DOMAIN, TAG, 'Succeeded in loading pages/Index');
    });

    try {
      this.context.getApplicationContext().setColorMode(ConfigurationConstant.ColorMode.COLOR_MODE_DARK);
    } catch (err) {
      hilog.warn(DOMAIN, TAG, 'setColorMode skipped: %{public}s', JSON.stringify(err));
    }
  }

  private configureWindowForDevice(win: window.Window): void {
    const devType = deviceInfo.deviceType;
    if (devType === '2in1') {
      // 2in1 PC: 16:9 freeform window with minimum size & immersive maximize
      win.setAspectRatio(16.0 / 9.0).catch((e: Error) => {
        hilog.warn(DOMAIN, TAG, 'setAspectRatio skipped: %{public}s', JSON.stringify(e));
      });
      win.setTitleAndDockHoverShown(true, true).catch((e: Error) => {
        hilog.warn(DOMAIN, TAG, 'setTitleAndDockHoverShown skipped: %{public}s', JSON.stringify(e));
      });
    } else {
      // Phone / Tablet / TripleFold: immersive landscape full-screen
      win.setWindowLayoutFullScreen(true).catch((e: Error) => {
        hilog.warn(DOMAIN, TAG, 'setWindowLayoutFullScreen failed: %{public}s', JSON.stringify(e));
      });
      win.setWindowSystemBarEnable([]).catch((e: Error) => {
        hilog.warn(DOMAIN, TAG, 'setWindowSystemBarEnable failed: %{public}s', JSON.stringify(e));
      });
      win.setPreferredOrientation(window.Orientation.AUTO_ROTATION_LANDSCAPE).catch((e: Error) => {
        hilog.warn(DOMAIN, TAG, 'setPreferredOrientation failed: %{public}s', JSON.stringify(e));
      });
    }

    win.setWindowKeepScreenOn(true).catch((e: Error) => {
      hilog.warn(DOMAIN, TAG, 'setWindowKeepScreenOn failed: %{public}s', JSON.stringify(e));
    });
  }

  private registerDisplayAndWindowListeners(win: window.Window): void {
    this.syncDisplayMetrics(win);

    try {
      win.on('windowSizeChange', (size: window.Size) => {
        hilog.info(DOMAIN, TAG, 'windowSizeChange: %{public}dx%{public}d', size.width, size.height);
        this.syncDisplayMetrics(win);
      });
      win.on('windowEvent', (ev: window.WindowEventType) => {
        if (ev === window.WindowEventType.WINDOW_ACTIVE) {
          NativeBridge.onLifecycle('window_active');
        } else if (ev === window.WindowEventType.WINDOW_INACTIVE) {
          NativeBridge.onLifecycle('window_inactive');
        }
      });
    } catch (e) {
      hilog.warn(DOMAIN, TAG, 'register window listeners failed: %{public}s', JSON.stringify(e));
    }

    try {
      if (display.isFoldable()) {
        this.currentFoldStatus = display.getFoldStatus();
        this.currentFoldMode = display.getFoldDisplayMode();
        this.foldStatusCb = (status: display.FoldStatus) => {
          this.currentFoldStatus = status;
          hilog.info(DOMAIN, TAG, 'foldStatusChange: %{public}d', status);
          this.syncDisplayMetrics(win);
        };
        this.foldModeCb = (mode: display.FoldDisplayMode) => {
          this.currentFoldMode = mode;
          hilog.info(DOMAIN, TAG, 'foldDisplayModeChange: %{public}d', mode);
          this.syncDisplayMetrics(win);
        };
        display.on('foldStatusChange', this.foldStatusCb);
        display.on('foldDisplayModeChange', this.foldModeCb);
      }
    } catch (e) {
      hilog.warn(DOMAIN, TAG, 'fold listeners unavailable: %{public}s', JSON.stringify(e));
    }
  }

  private unregisterDisplayListeners(): void {
    try {
      if (this.foldStatusCb) {
        display.off('foldStatusChange', this.foldStatusCb);
        this.foldStatusCb = undefined;
      }
      if (this.foldModeCb) {
        display.off('foldDisplayModeChange', this.foldModeCb);
        this.foldModeCb = undefined;
      }
    } catch (e) {
      hilog.warn(DOMAIN, TAG, 'unregister display listeners failed: %{public}s', JSON.stringify(e));
    }
  }

  private syncDisplayMetrics(win: window.Window): void {
    try {
      const props = win.getWindowProperties();
      const d = display.getDefaultDisplaySync();
      NativeBridge.onDisplayMetrics(
        props.windowRect.width,
        props.windowRect.height,
        d.densityPixels,
        this.currentFoldStatus,
        this.currentFoldMode
      );
    } catch (e) {
      hilog.warn(DOMAIN, TAG, 'syncDisplayMetrics failed: %{public}s', JSON.stringify(e));
    }
  }

  onWindowStageDestroy(): void {
    hilog.info(DOMAIN, TAG, 'Ability onWindowStageDestroy');
    this.mainWindow = null;
  }

  onForeground(): void {
    hilog.info(DOMAIN, TAG, 'Ability onForeground');
    NativeBridge.onLifecycle('foreground');
  }

  onBackground(): void {
    hilog.info(DOMAIN, TAG, 'Ability onBackground');
    NativeBridge.onLifecycle('background');
    MemoryBridge.evictModulePages('onBackground');
  }
}
