import { deviceInfo } from '@kit.BasicServicesKit';
import { hilog } from '@kit.PerformanceAnalysisKit';
import { common } from '@kit.AbilityKit';
import { picker, fileIo } from '@kit.CoreFileKit';
import { util } from '@kit.ArkTS';
import { window } from '@kit.ArkUI';
import { NativeBridge } from '../bridge/NativeBridge';

const DOMAIN = 0x4656;
const TAG = 'FVM_Page';

@Entry
@Component
struct Index {
  private xComponentController: XComponentController = new XComponentController();
  private abilityContext: common.UIAbilityContext | undefined = undefined;
  private pickerBusy: boolean = false;
  private isFullscreen: boolean = false;

  aboutToAppear(): void {
    const ctx = this.getUIContext().getHostContext() as common.UIAbilityContext | undefined;
    this.abilityContext = ctx;
    if (ctx) {
      NativeBridge.initPlatform(
        ctx.resourceManager,
        ctx.filesDir,
        ctx.cacheDir,
        deviceInfo.deviceType
      );
    }
    hilog.info(DOMAIN, TAG, 'Index aboutToAppear');

    NativeBridge.registerNativeEventListener((ev: string) => {
      if (ev === 'import') {
        this.handleImportSavePicker();
      } else if (ev === 'export') {
        this.handleExportSavePicker();
      } else if (ev === 'toggle_fullscreen') {
        this.handleToggleFullscreen();
      }
    });
  }

  private async handleToggleFullscreen(): Promise<void> {
    const ctx = this.abilityContext;
    if (!ctx) {
      return;
    }
    try {
      const win = await window.getLastWindow(ctx);
      let isFull = this.isFullscreen;
      try {
        const status = win.getWindowStatus();
        isFull = (status === window.WindowStatusType.FULL_SCREEN ||
          status === window.WindowStatusType.MAXIMIZE);
      } catch (statusErr) {
        hilog.warn(DOMAIN, TAG, 'getWindowStatus failed: %{public}s', JSON.stringify(statusErr));
      }
      if (isFull) {
        await win.recover();
        this.isFullscreen = false;
        hilog.info(DOMAIN, TAG, 'window recovered from fullscreen/maximize');
      } else {
        try {
          await win.maximize(window.MaximizePresentation.ENTER_IMMERSIVE);
          this.isFullscreen = true;
          hilog.info(DOMAIN, TAG, 'window maximized immersive');
        } catch (maxErr) {
          hilog.warn(DOMAIN, TAG, 'maximize failed, fallback fullscreen layout: %{public}s',
            JSON.stringify(maxErr));
          await win.setWindowLayoutFullScreen(true);
          this.isFullscreen = true;
        }
      }
    } catch (err) {
      hilog.warn(DOMAIN, TAG, 'toggle fullscreen failed: %{public}s', JSON.stringify(err));
    }
  }

  onBackPress(): boolean {
    return NativeBridge.onBackPress();
  }

  private async handleImportSavePicker(): Promise<void> {
    if (this.pickerBusy) {
      return;
    }
    const ctx = this.abilityContext;
    if (!ctx) {
      return;
    }
    this.pickerBusy = true;
    let file: fileIo.File | null = null;
    try {
      const uris = await new picker.DocumentViewPicker(ctx).select({
        maxSelectNumber: 1,
        fileSuffixFilters: ['.json']
      });
      if (!uris || uris.length === 0) {
        return;
      }
      const opened = fileIo.openSync(uris[0], fileIo.OpenMode.READ_ONLY);
      file = opened;
      const stat = fileIo.statSync(opened.fd);
      const buf = new ArrayBuffer(stat.size);
      fileIo.readSync(opened.fd, buf);
      const text = util.TextDecoder.create('utf-8').decodeToString(new Uint8Array(buf));
      const ok = NativeBridge.importSaveJson(text);
      hilog.info(DOMAIN, TAG, 'importSaveJson ok=%{public}s size=%{public}d', String(ok), stat.size);
    } catch (err) {
      hilog.warn(DOMAIN, TAG, 'import save picker cancelled/failed: %{public}s', JSON.stringify(err));
    } finally {
      if (file !== null) {
        try {
          fileIo.closeSync(file);
        } catch (closeErr) {
          hilog.warn(DOMAIN, TAG, 'close import file failed: %{public}s', JSON.stringify(closeErr));
        }
      }
      this.pickerBusy = false;
    }
  }

  private async handleExportSavePicker(): Promise<void> {
    if (this.pickerBusy) {
      return;
    }
    const ctx = this.abilityContext;
    if (!ctx) {
      return;
    }
    const json = NativeBridge.exportPcV19SaveJson();
    if (!json || json.length === 0) {
      hilog.warn(DOMAIN, TAG, 'exportPcV19SaveJson returned empty payload');
      return;
    }
    this.pickerBusy = true;
    let file: fileIo.File | null = null;
    try {
      const uris = await new picker.DocumentViewPicker(ctx).save({
        newFileNames: ['save1.json'],
        fileSuffixChoices: ['.json']
      });
      if (!uris || uris.length === 0) {
        return;
      }
      const opened = fileIo.openSync(
        uris[0],
        fileIo.OpenMode.READ_WRITE | fileIo.OpenMode.CREATE | fileIo.OpenMode.TRUNC
      );
      file = opened;
      fileIo.writeSync(opened.fd, json);
      hilog.info(DOMAIN, TAG, 'exportPcV19SaveJson written size=%{public}d', json.length);
    } catch (err) {
      hilog.warn(DOMAIN, TAG, 'export save picker cancelled/failed: %{public}s', JSON.stringify(err));
    } finally {
      if (file !== null) {
        try {
          fileIo.closeSync(file);
        } catch (closeErr) {
          hilog.warn(DOMAIN, TAG, 'close export file failed: %{public}s', JSON.stringify(closeErr));
        }
      }
      this.pickerBusy = false;
    }
  }

  build() {
    Stack({ alignContent: Alignment.Center }) {
      XComponent({
        id: 'fvm_main_surface',
        type: XComponentType.SURFACE,
        libraryname: 'fvm_native',
        controller: this.xComponentController
      })
        .width('100%')
        .height('100%')
        .focusable(true)
        .defaultFocus(true)
        .onLoad(() => {
          hilog.info(DOMAIN, TAG, 'XComponent onLoad');
        })
        .onDestroy(() => {
          hilog.info(DOMAIN, TAG, 'XComponent onDestroy');
        })
    }
    .width('100%')
    .height('100%')
    .backgroundColor(Color.Black)
    .expandSafeArea([SafeAreaType.SYSTEM, SafeAreaType.CUTOUT], [SafeAreaEdge.TOP, SafeAreaEdge.BOTTOM, SafeAreaEdge.START, SafeAreaEdge.END])
  }
}
