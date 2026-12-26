# 《美食大战老鼠：重生》HarmonyOS 26 移植工程全景（PROJECT_CONTEXT_OVERVIEW）

> **基线日期**：2026-12-26  
> **当前真实阶段**：**Stage 10 同根同源 Git Fork 开源发布就绪 + 上游 `v3.2.0` 七轮全量深度保真与实机收口终验**（上游 `v3.2.0` / `18269af89857547806b8da63a8edece44a2e1eb0` 完整历史晋升仓库根；新增 `SpriteAnimSystem.{h,cpp}` 1,507 精灵状态机与物理动效引擎及全 172 敌鼠多阶段起跳/抛投/破损态反瞬移精修；全局配置 `saves/config.json` 与 5 槽角色存档 `saves/save0.json..save4.json` 解耦、Lv.1 原版初始存档与清档机制；`GuiStack.gml` 三档 UI 动效 `cfg_ui_anim = 0/1/2` 与 `DrawSprClippedH` 横向硬裁剪；战场主角 `1.6x` 帧锁手持主武器渲染；100% 确定性合成屋；4 档难度 `美味级/火山级/浮空级/星际级` 单次结算、两段进度条子波同步、终局 BOSS 死亡 `timer_pause` 与未解锁精英段 `elite_wave` 截止；原版 `global.shovel_order` `Main -> Overlay -> Base -> Floating`、`Tab` 铲子与 21 卡槽改键；**86 卡 / 219 形态 / 172 敌 / 43 BOSS / 40 子实体 / 13 地图物件 / 9 地图 / 163 节点 / 310 关卡 / 15 纹理组 / 80 音频**全部接入；**27 套件 / 12,522 断言全绿，0 警告**，`verify_assets.py` 57 项 / 0 错误 / 3 警告）  
> **配套文档**：
> - [ARCHITECTURE_BLUEPRINT.md](ARCHITECTURE_BLUEPRINT.md)：**Phase 0–2 历史架构宪法**（125 行保留不改）。其中“293 页 / 108 页裁剪”“常驻显存 < 220 MB”“9 大类 / 318 项断言”“Phase 4 待移交”等均为历史快照，**不是当前基线**；现行事实以本文件、[UPSTREAM_TO_CPP_PORTING_REFERENCE.md](UPSTREAM_TO_CPP_PORTING_REFERENCE.md) 与 [PORTING_GAP_AND_ROADMAP.md](PORTING_GAP_AND_ROADMAP.md) 为准。
> - [UPSTREAM_TO_CPP_PORTING_REFERENCE.md](UPSTREAM_TO_CPP_PORTING_REFERENCE.md)：上游 `FVM-Reborn`（GameMaker）→ C++17 映射字典、全量 ID 索引与标准移植范式。
> - [PORTING_GAP_AND_ROADMAP.md](PORTING_GAP_AND_ROADMAP.md)：Stage 10 与 v3.2.0 深度保真审计、10 项差距闭环矩阵与远期演进路线图。

---

## 1. 项目定位、双目录工作区结构与开源合规红线

### 1.1 应用规格（以真实配置为准）

| 项目 | 实测值 | 权威来源 |
| :--- | :--- | :--- |
| 应用包名 | `com.suixin.fvm` | `AppScope/app.json5` |
| 版本 | `versionName: "3.2.0.0"`，`versionCode: 3020000`，`buildVersion: "3.2.0"`，`vendor: "FVM-Reborn"` | `AppScope/app.json5` |
| 目标 / 兼容 SDK | HarmonyOS `26.0.0`（API 26），`runtimeOS: "HarmonyOS"` | `build-profile.json5` |
| 模块与入口 | `entry`（`type: "entry"`），`mainElement: "EntryAbility"` | `entry/src/main/module.json5` |
| 设备形态 | `deviceTypes: ["phone", "tablet", "2in1"]` | `entry/src/main/module.json5` |
| 窗口模式 | `supportWindowMode: ["fullscreen", "floating"]` | `entry/src/main/module.json5` |
| 最小窗口 | `minWindowWidth: 800`，`minWindowHeight: 450` | `entry/src/main/module.json5` |
| 申请权限 | `ohos.permission.INTERNET` | `entry/src/main/module.json5` |
| 备份扩展 | `EntryBackupAbility`（`type: "backup"`，`exported: false`） | `entry/src/main/module.json5`、`entry/src/main/ets/entrybackupability/EntryBackupAbility.ets` |
| 签名与 NDK 编译 | 入库 `build-profile.json5` 为公开脱敏模板（`app.signingConfigs: []`、产品无 `signingConfig`）；本地签名配置放 `build-profile.local.json5`（`.gitignore` 忽略，构建脚本临时交换并 `trap` 自动恢复）；`externalNativeOptions` 使用 `-std=c++17 -O2 -fno-exceptions`（release 为 `-O3 -fno-exceptions`），`abiFilters: ["arm64-v8a"]` | `build-profile.json5`、`entry/build-profile.json5` |

> 安全说明：签名口令、证书/密钥库路径等敏感字段**绝不进入 Git、文档或构建日志**；DevEco Studio 自动签名或本地 `build-profile.local.json5` 由开发者各自持有，构建脚本通过 `mktemp` 备份 + 幂等 `restore_build_profile` + `trap EXIT INT TERM` 确保脱敏模板 100% 恢复。

架构形态为 **ArkTS 极薄外壳 + C++17 NDK 原生 2D 引擎 + 静态数据/二进制资产离线管线**：
- ArkTS 只负责生命周期、窗口/折叠形态、`XComponent(SURFACE)`、内存回收桥接与 `DocumentViewPicker` 存档选择；
- C++ `engine/` 与 `game/` 在 HarmonyOS arm64 与 macOS Headless 宿主机上**共用同一套源码**（`tests/headless/CMakeLists.txt` 与 `entry/src/main/cpp/CMakeLists.txt` 编译同一批 `fvm_engine_core` 源文件）；
- 离线 Python 管线把同仓上游（`FVM-reborn.yyp`/`scripts/`/`sprites/`/`sounds/`/`datafiles/`，同时兼容旧 `third_party/FVM-Reborn/` 布局）编译成 `rawfile/data/` 与 `rawfile/packs/`。

### 1.2 代码与资产规模（本次仓库实测）

| 范围 | 文件数 | 行数（`wc -l` 实测） | 说明 |
| :--- | ---: | ---: | :--- |
| `entry/src/main/cpp/`（`.h/.cpp/.c`） | 74 | 81,782 | 含 `third_party/stb_vorbis.c` 5,720 行与新增 `SpriteAnimSystem.{h,cpp}`（154 + 2,538 = 2,692 行）；另含 `CMakeLists.txt` 82 行与 `types/libfvm_native/{index.d.ts,oh-package.json5}` 61 行 |
| `entry/src/main/ets/` | 5 | 544 | `EntryAbility.ets` 184、`EntryBackupAbility.ets` 15、`pages/Index.ets` 192（TSFN 事件监听 + `toggle_fullscreen` + `onBackPress` 拦截）、`bridge/NativeBridge.ets` 122、`bridge/MemoryBridge.ets` 31 |
| `tools/port_pipeline/` | 4 | 2,102 | `extract_tables.py` 706、`pack_atlases.py` 575、`convert_audio.py` 284、`verify_assets.py` 537 |
| `tests/headless/` | 2 | 8,721 | `test_battle_core.cpp` 8,656（编辑器 1-based 共 **8,657** 行；**27 套件 / 12,522 断言**）+ `CMakeLists.txt` 65（双路径 `FVM_UPSTREAM_DATAFILES_DIR`） |
| `scripts/` 鸿蒙脚本 | 3 | 278 | `build_and_deploy.sh` 163（签名临时交换 + 自动恢复 + 白名单部署）、`rebuild_assets.sh` 72（全量/`--verify-only`/`--data-only`）、`sync_upstream.sh` 43（fetch/merge/重建/回归） |
| `docs/ARCHITECTURE_BLUEPRINT.md` | 1 | 125 | Phase 0–2 历史架构宪法（125 行保留不改，0 diff） |
| 同步维护基线文档 | 4 | 同步更新 | 根 `README.md`、`PROJECT_CONTEXT_OVERVIEW.md`、`UPSTREAM_TO_CPP_PORTING_REFERENCE.md`、`PORTING_GAP_AND_ROADMAP.md` |

> 统计口径说明：当前 C++/ETS/工具/测试四块合计 **93,149 行**（81,782 + 544 + 2,102 + 8,721），叠加 3 个鸿蒙脚本 278 行后共 **93,427 行**（不含文档与构建产物）。关键模块规模：`SpriteAnimSystem.h/.cpp`（154 + 2,538 行）、`FvmGameApp.h/.cpp`（466 + 7,029 行）、`TownPanelsUI.h/.cpp`（375 + 5,849 行）、`ProgressionSystem.h/.cpp`（557 + 4,280 行）、`BattlePlayerSystem.h/.cpp`（208 + 2,365 行）、`MapHazardSystem.h/.cpp`（361 + 3,606 行）、`SnowCards.h/.cpp`（16 + 590 行）、`SnowEnemies.h/.cpp`（10 + 2,680 行）、`OhosAppHost.h/.cpp`（164 + 700 行）。
>
> 资产侧：`rawfile/data/` 共 12 张顶层 JSON + **310 个关卡 JSON**；`rawfile/packs/` 共 **16 个 `.fvmpak`**，合计 **389,219,870 字节（约 371.2 MiB）**，其中 `audio.fvmpak` 49,784,011 字节（81 条目）、15 个 `tg_*.fvmpak` 合计 **339,435,859 字节 / 308 页 / 108 非方页**（**323.7 MiB**）。

### 1.3 同根同源 Fork 仓库结构（Stage 10 起）

- **根目录 `/Users/suixin/DevEcoStudioProjects/FVM` 即 Git 仓库根**：已继承上游完整历史（父提交 `18269af89857547806b8da63a8edece44a2e1eb0` / `v3.2.0`），分支 `main`；`upstream` 指向 `https://github.com/Spring-SG/FVM-Reborn.git`，`origin` 指向 `git@github.com:Suixin04/FVM-Reborn-Harmony.git`。`third_party/` 已排空删除。
- 上游 GameMaker 工程（`FVM-reborn.yyp`、`objects/`、`sprites/`、`sounds/`、`datafiles/`、`scripts/`、`tools/`、`options/`、`rooms/`、`shaders/`、`extensions/`、`fonts/`、`FvmNativeSupport/`、`LICENSE`、`CC_BY-NC-SA.txt` 等）与鸿蒙工程（`entry/`、`AppScope/`、`tools/port_pipeline/`、`tests/headless/`）同根共存；上游原版说明归档至 `docs/UPSTREAM_README.md`。
- 离线生成产物写入 `entry/src/main/resources/rawfile/{data,packs}/`（`.gitignore` 锚定 `/entry/src/main/resources/rawfile/{packs,data,fonts}/` 忽略）；`/third_party/` 仅锚定仓库根，确保 `entry/src/main/cpp/third_party/stb_vorbis.c` 与 `rawfile/memory_optimizer.json` 正常入库。
- 同步上游使用 `./scripts/sync_upstream.sh [branch]`（默认 `develop`）：工作区干净检查 → `git fetch upstream` → `git merge` → `./scripts/rebuild_assets.sh` → CMake Headless 构建与 27 套件回归；离线管线脚本同时保留旧 `third_party/FVM-Reborn` 双路径探测。

### 1.4 开源合规红线

| 资产/代码 | 许可与归属 | 工程约束 |
| :--- | :--- | :--- |
| 上游 GameMaker 源码与脚本 | **GPL-3.0**（根 `LICENSE`） | 分发衍生作品时须提供源码、保留版权声明、标注修改并以 GPL-3.0 发布 |
| 上游自制贴图与文案（关卡气泡、设置/编辑菜单、图标与主标题、情报岛介绍等） | **CC BY-NC-SA 4.0**（根 `CC_BY-NC-SA.txt`） | 须署名、**非商用**、相同方式共享 |
| 其余原版贴图与文案 | 版权归属 **上海欢乐互娱** | 仅用于非商用学习与交流；严禁商业使用 |
| 本移植工程 | 根 `LICENSE` 与 `CC_BY-NC-SA.txt` + 开源根 `README.md` | 不得删除或混淆许可文件；不得打包/转售原版素材 |

---

## 2. 分层架构与全量源码模块索引

### 2.1 分层依赖图

```mermaid
flowchart TD
    A["ArkTS 薄壳: EntryAbility / Index(XComponent + DocumentViewPicker) / NativeBridge / MemoryBridge"] --> B["platform 鸿蒙适配层: OhosAppHost / GlesRenderer / OhosAudioOutput / OhosTextRasterizer / OhosPlatformServices / OhosGamePerformance / NapiEntry"]
    B --> C["engine 跨平台 2D 内核: RenderBackend / AssetPack / SpriteAtlasManager / AudioMixer / AudioAssetManager / TextAtlasCache / UnifiedInput / JsonLite / LevelIntegrity / IFileSystem"]
    B --> D["game/rooms 应用状态机: FvmGameApp / TownPanelsUI (GuiStack 三档 UI 动效)"]
    D --> E["game/systems 动画与元游戏: SpriteAnimSystem / ProgressionSystem / BattlePlayerSystem（主角+18武器+18宝石）"]
    D --> F["game/core 冻结战斗核心: GameEnums / GameDataTypes / EntityBase / BattleWorld / BehaviorRegistry / DataCatalog / SaveManager / BattleEventBus / UpstreamCardMeta"]
    E --> F
    F --> G["game 业务扩展: cards / enemies / map_objects 通过 BehaviorRegistry 静态注册"]
    H["rawfile: data 12 表 + 310 关卡 JSON + packs 16 FVMPAK01 (15 tg + audio)"] --> C
    H --> F
    H --> E
```

### 2.2 ArkTS 薄壳（`entry/src/main/ets/`，5 文件 / 544 行）

| 文件 | 关键职责与锚点 |
| :--- | :--- |
| `entry/src/main/ets/entryability/EntryAbility.ets` | `UIAbility` 生命周期；`onCreate` 调 `NativeBridge.initPlatform(resourceManager, filesDir, cacheDir, deviceType)`；`configureWindowForDevice`：`2in1` 走 16:9 自由窗 + `setTitleAndDockHoverShown(true, true)`，手机/平板/三折叠走沉浸横屏、隐藏系统栏、`AUTO_ROTATION_LANDSCAPE`；`registerDisplayAndWindowListeners` 监听 `windowSizeChange` / `windowEvent` / `display.foldStatusChange` / `foldDisplayModeChange`（三折叠全态）；`onBackground` 调 `MemoryBridge.evictModulePages('onBackground')`；`onMemoryLevel` 转交 `MemoryBridge.handleMemoryLevel`。 |
| `entry/src/main/ets/entrybackupability/EntryBackupAbility.ets` | `BackupExtensionAbility` 的 `onBackup/onRestore` 占位实现。 |
| `entry/src/main/ets/pages/Index.ets` | 唯一页面；`XComponent({ type: SURFACE, libraryname: 'fvm_native' })` 全屏承载纯净 `Color.Black` 容器，`expandSafeArea` 适配刘海/安全区，`aboutToAppear` 幂等初始化平台并注册 `NativeBridge.registerNativeEventListener`（TSFN 零轮询接收 `import`/`export`/`toggle_fullscreen` 事件）；`onBackPress()` 委托 `NativeBridge.onBackPress()` 拦截系统返回（`Index.ets:31-42`）；`handleToggleFullscreen()`（`Index.ets:44`）在 `try/catch` 保护下读取 `win.getWindowStatus()`，`FULL_SCREEN/MAXIMIZE` 调 `recover()`，否则 `maximize(ENTER_IMMERSIVE)` 失败回退 `setWindowLayoutFullScreen(true)`；`DocumentViewPicker` + `fileIo` + `util.TextDecoder` 完成 PC 存档 JSON 导入/导出。 |
| `entry/src/main/ets/bridge/NativeBridge.ets` | 封装 `libfvm_native.so` 的 `initPlatform/onLifecycle/onDisplayMetrics/setPaused/playTestSfx/getRuntimeStats`、`importSaveJson/exportPcV19SaveJson/pollPendingSavePickerAction`，以及 `registerNativeEventListener/onBackPress`（`:106-121`）；`initialized` 幂等保护。 |
| `entry/src/main/ets/bridge/MemoryBridge.ets` | API 26 `appMemoryOptimizer.evictModuleFilePages(['entry'])`；在 `onBackground` 与 `MEMORY_LEVEL_LOW/CRITICAL` 时触发页缓存回收（配合 `rawfile/memory_optimizer.json`：`evictFilePages: ["libfvm_native.so", "entry.hap"]`）。 |

### 2.3 C++ 平台适配层（`entry/src/main/cpp/platform/`，14 文件）

| 文件 | 关键类/机制与锚点 |
| :--- | :--- |
| `platform/OhosAppHost.h/.cpp` | `OhosAppHost` 单例；`DesiredTargetFps()/ApplyConfiguredFrameRate()` 按 `gameApp_->IsHighFpsInterpEnabled()` 在 120/60Hz 间同步设置 XComponent 与 `OH_DisplaySoloist` 期望帧率（`OhosAppHost.cpp:66-77/164/280`），并在 `StepAndRenderFrame` 每帧设置 `SetRenderAlpha(clamp(accumulatorSec_/kLogicDt,0,1))`（`:600`）、监听 `lastReportedRoom_` 变化上报 `UpdateConfigInfo/UpdateSceneInfo`（`:607`）；`window_inactive` 降为 `{30,60,30}`（`:175`）；`background` 显式 `OH_DisplaySoloist_Stop` + `soloistRunning_=false`，`foreground` 在 `surfaceAlive_ && !soloistRunning_` 时重置 `lastFrameTsNs_=0` 并 `OH_DisplaySoloist_Start` 恢复（`:136-165`）；`SetNativeEventCallback`/`NotifyFirstFrameRendered`/`PushNativeEvent` 实现 `first_frame`/`import`/`export`/`toggle_fullscreen` 事件（`:65-104`），`OnBackPress` 读取 `canConsumeBack_` 并入队 `backPressPending_` 由渲染线程下一帧开头消费（`:106-114`，`:441-565`）；`InitGameAppOnRenderThread` 按设备类型设置 VRAM 预算：`2in1/tablet=560MB`、其余 `480MB`（`:417-420`）；`ExportPcV19SaveJson` 在 `gameApp_` 就绪时直接调用 `ExportSaveUpstreamV19Json`，未就绪时文件兜底（`:209-226`）；`StepAndRenderFrame` 以 `kLogicDt=1/60s` 累加器驱动逻辑（`subSteps<4`），统计快照补填 `quads/vramBytes/asyncDecodedPages`（`OhosAppHost.h:29-36`）。 |
| `platform/GlesRenderer.h/.cpp` | `GlesRenderer final : IRenderBackend`；EGL/GLES 优先创建 ES 3.2，失败自动回退 ES 3.0（`GlesRenderer.cpp:300-315`）；`kSpriteVS` 以 `flat out int vTexSlot` 读取 `InstanceVertex::extra1[1]`，4 个 FS（`hit_effect` / `hit_effect_2` / `ClipRRectShader` + Normal）声明 `uTex0..uTex7` 与 `sampleBatchTex` 分支采样函数（`:13-227`）；`InitPipelines` 链接后 `glUseProgram` 查询 8 个 sampler uniform 并 `glUniform1i`（`:410-432`）；`FlushBatch` 绑定全部 8 个采样槽并恢复 `GL_TEXTURE0`，VBO 改为精确 `byteLen` 的 `glBufferData(..., GL_STREAM_DRAW)`（`:555-585`）；`EndFrame` 按 `ShaderMode` 累积最多 8 槽纹理、满槽/满 4096 自动 flush，零旋转走 `(1,0)` 快路径（`:586`）；`BeginFrame` 非 16:9 外框使用暖曜石清屏色 `(0.045,0.038,0.034,1)`（`:518`）。 |
| `platform/OhosAudioOutput.h/.cpp` | `OhosAudioOutput` 包装 `OHAudio` 渲染器：回调 `MixIntoS16` 喂 `AudioMixer`；优先 `AUDIOSTREAM_LATENCY_MODE_FAST`，失败回退 `NORMAL`（`:42-50`）；48 kHz 立体声 S16LE、`AUDIOSTREAM_USAGE_GAME`（`:37-41, 65`）。 |
| `platform/OhosTextRasterizer.h/.cpp` | `OH_Drawing_Typography` 富文本排版/描边/阴影光栅化，`OH_Drawing_RegisterFontBuffer` 可注册内存字体；默认回退 `HarmonyOS Sans SC` / `HarmonyOS Sans Digit`（`OhosTextRasterizer.cpp:70-77, 105-112`）；`kSupersample = 2.0` 整数倍像素网格超采样（`:19`）；输出 RGBA8888 位图供 `TextAtlasCache` 缓存。 |
| `platform/OhosPlatformServices.h/.cpp` | `OhosFileSystem final : IFileSystem`：`ReadRawFile` 使用 `OH_ResourceManager_OpenRawFile64/ReadRawFile64`，`OpenAssetPack` 通过 `GetRawFileDescriptor64` 零拷贝挂载 + 失败时整包读入内存回退；`OhosDecodeImageRGBA8` 使用 `OH_ImageSourceNative_CreateFromData/CreatePixelmap` 解码 WebP/PNG 为紧致 RGBA8888。 |
| `platform/OhosGamePerformance.h/.cpp` | HMS `GameServiceKit` 动态探测：`dlopen("libgame_performance.z.so")` + `dlsym` 可选解析，模拟器/缺失库时安全降级（`OhosGamePerformance.cpp:23-55`）。 |
| `platform/NapiEntry.cpp` + `types/libfvm_native/index.d.ts` | N-API 导出原 9 个函数并新增 `registerNativeEventListener`（`napi_create_threadsafe_function` + `napi_call_threadsafe_function(..., napi_tsfn_nonblocking)`，`NapiEntry.cpp:15-35, 194-231` / `index.d.ts:53`）与 `onBackPress`（`:233-239` / `index.d.ts:55`）；`RuntimeStats` 增补 `quads/vramBytes/asyncDecodedPages`（`NapiEntry.cpp:151-153`、`index.d.ts:7-9`）。 |
| `platform/OhosLog.h` | `FVM_LOGI/W/E` 日志宏（经 `hilog_ndk`）。 |

### 2.4 C++ 引擎核（`entry/src/main/cpp/engine/`，16 文件）

| 文件 | 关键类型/职责与锚点 |
| :--- | :--- |
| `engine/RenderBackend.h` | 冻结渲染 ABI。逻辑分辨率 `kLogicalWidth=1920` / `kLogicalHeight=1080`、`kLogicHz=60`、`kLogicDt=1/60`；网格常量 `kGridOffsetX=695`、`kGridOffsetY=228`、`kGridCellSizeX=107`、`kGridCellSizeY=116`；`ShaderMode{Normal,HitEffect,HitEffect2,ClipRRect}`；`ColorRGBA`、`ViewportTransform`、`SpriteDrawCmd`（GameMaker `depth` 语义：越大越先画/越靠后）、`GpuCapabilities`（`:121-122`）、纯虚接口 `IRenderBackend`。 |
| `engine/AssetPack.h/.cpp` | 冻结容器 ABI。`FVMPAK01` 32 字节头；索引项 `u16 nameLen, u16 flags, u64 offset, u32 size, u16 width, u16 height, name`；`OpenFile/OpenFileDescriptor/OpenMemory`，所有读取使用 `pread` 保持线程安全（`AssetPack.cpp:76-89`）。 |
| `engine/SpriteAtlasManager.h/.cpp` | 15 个纹理组的懒加载与 LRU 显存管理，默认预算 **360 MB**（`OhosAppHost.cpp:417` 按设备提升至 560/480 MB）；公开 `PrefetchGroupAsync/PrefetchSpriteAsync/GetAsyncDecodedPageCount/WaitAllAsyncJobs`（`SpriteAtlasManager.h:37-40`）；OHOS 经 `<ffrt/task.h>` 以 `fvm_atlas_dec` QoS `ffrt_qos_user_initiated` 提交 `ffrt_submit_f`（`SpriteAtlasManager.cpp:114-163`），宿主机以 2 条 `std::thread` 消费 `pendingJobs`（`:20-86`）；`BeginFrame` 调 `PumpAsyncUploads(3)`（`:342-418`），`GetOrLoadPage` 优先消费 ready 结果/等待在途页（`:420-484`）；`EvictToBudget`（`:487`）同时钉住当前帧与紧邻上一帧热页 `lastFrameId + 1 >= currentFrameId_`（`:496`）；`DrawSprite` 按 `trimOffset` + `origin` 精确对位。 |
| `engine/AudioMixer.h/.cpp` | 软件混音器：48 kHz 双声道、`kMaxVoices=32`、`PlaySfx` 按 ID 限流、`PlayBgm` 单 BGM、`MixIntoS16` 软限幅；`SetBgmVolume/GetBgmVolume/SetSfxVolume/GetSfxVolume/SetMuted/IsMuted`（`AudioMixer.cpp:97/105/114`）分别对 BGM/SFX 轨增益。 |
| `engine/AudioAssetManager.h/.cpp` | 挂载 `packs/audio.fvmpak`，解析 `audio_manifest.json` 的 80 条音轨；首次播放时用 `stb_vorbis_decode_memory` 懒解码 OGG 为 PCM 注入 `AudioMixer`。 |
| `third_party/stb_vorbis.c` | 单文件公有领域 OGG Vorbis 解码器（5,720 行），以 C 目标静态库编译。 |
| `engine/TextAtlasCache.h/.cpp` | 高 DPI 文本位图 LRU 缓存（`TextStyleSpec` 预设含 `CleanInk` 无描边深墨 `:42-46`、`DrawTextAligned` `:96-108`），`kMaxEntries=640`、`BeginFrame()/GetCachedCount()`、`lastFrameId` 同帧钉住保护（`TextAtlasCache.h:109-130`、`TextAtlasCache.cpp:40-117`）。 |
| `engine/UnifiedInput.h` | `PointerButton`、`InputEventKind`、`RawInputEvent`、`InputState`（边沿触发移动/点击/滚轮/按键，`BeginFrame` 清边沿）、`UnifiedInputQueue`（互斥队列上限 256）。 |
| `engine/JsonLite.h/.cpp` | 手写无异常 JSON 解析器；跳过 UTF-8 BOM、剥离末尾 NUL（`JsonLite.cpp:15-25`），容忍数组/对象尾随逗号（`:240, 274`），最大嵌套深度 96。 |
| `engine/LevelIntegrity.h` | `LevelIntegrity::ComputeHash`（`:12-53`）：尾部 `\x00` 剥离、跳过 `0x20/0x09/0x0A/0x0D`、双 32 位混合状态 + 非空白字节计数，输出 16 位小写十六进制；与上游 GML 与 Python 脚本逐位一致。 |
| `engine/IFileSystem.h` | `IFileSystem` 抽象（`ReadRawFile`、`OpenAssetPack` → `MountedPack`、`GetWritableDir`）与 `ImageDecodeFn`。 |

### 2.5 冻结战斗核心（`entry/src/main/cpp/game/core/`，13 文件；冻结头文件 ABI 0 diff）

| 文件 | 关键类型/职责与锚点 |
| :--- | :--- |
| `game/core/GameEnums.h` | `CardState{Idle,Attack,Grow,Ready,Sleep,Awake,Relax}`、`AttackType{Producer,Shooter,Defense,Bomb,Support}`、`EnemyState`、`BossState`、`TerrainType`、`CardLayer{Base=0,Main=1,Overlay=2,Floating=3}`、`DamageType{Normal,Lobbed,Pierce,Fire,Ice,Ash,TrueDamage}`、`TargetFeature`、`LevelTimeFeature`、`RoomId`、`BattleOutcome`。 |
| `game/core/GameDataTypes.h` | `kMaxCardStars=17`；`CardShapeStats`（`:25-27`）；`CardDef`（`plusShapeThreshold`、`nocturnalWakeShape`、`skillField`、9 档 `skillValues` 与 `ComputeSkillRatio`，`:37-45`）；`SubWaveConfig`、`WaveConfig`、`LevelConfig`、`CardSlotSelection`、`OwnedCardSave`、`SaveData`。 |
| `game/core/EntityBase.h/.cpp` | `CardBase`（`EntityBase.h:19-99`，`CardBase::OnStep` `EntityBase.cpp:731` 实现攻击前摇 `GetCardAttackWindupTicks` 同步、空行禁蓄力与 `Sleep -> Awake -> Idle` 唤醒过渡）、`EnemyBase`（`OnStep` `:900`，陆行鼠正弦爬梯 `hasLadder` `:976-987`，`findTarget` `:1051` 严格按 `eat_order` `Overlay -> Main -> Base` 动态重评并跳过 `Floating` 与普通鼠跳过 `dwarf`，解冻触发 `snd_mouse_unfreeze` 与破冰特效；`OnTakeDamage` `:1122` 开头统一接入 `!isBoss` `QueryActiveUfoDamageReduction` `:1127` 飞碟鼠 90% 减伤）、`BulletBase`（`OnStep` `:1246` 完整实现同格火盆 1/2 阶点燃［含第 0 行边界对齐］、樱桃布丁反弹、果挞 0/1/2 转最高单卡加成、障碍物过滤与 `can_hit` 隐身/潜行/受控街舞鼠判定）、`MapObjectBase`。 |
| `game/core/BattleWorld.h/.cpp` | 确定性 60Hz 战斗仿真（2,151 行）：`InitializeLevel`（`BattleWorld.cpp:263` 归一化冷却并默认初始化会话规则）、`Step`（天空/植物抛物线火苗→波次→实体→`SpriteAnimSystem::StepBattleAnimations`→`StepRowGuards`→清理→胜负→槽位冷却，终局 BOSS 死亡动画期间 `timer_pause` 冻结倒计时）、`Draw`；`CanPlaceCard`（`:406`，含四类占格阻挡放行 `Floating` 及 `magic_chicken` 动态委托 `prev_place_id`）、`SpawnCardDirect`（`:556`，含 upgrade 替换、残血计损、单次技能缩放、白昼休眠）、`PlaceCardFromSlot`（`:669`，追踪 `prev_place_id` 并为 `magic_chicken` 赋 `max(810, prevCd)` 冷却）、`GetEffectiveSlotCost`（`:769`，`plus_card_map` +50 与 `magic_chicken` 动态耗火）、`ShovelCell`（`:815`，严格对齐 `global.shovel_order` **`Main(1) -> Overlay(2) -> Base(0) -> Floating(3)`** 且残血卡铲除计入 `cardLossCount_`）；`EnableRowGuards`（`:875`）/`SpawnExtraRowGuard`（`:905`）/`GetCatLossCount`（`:924`）/`DestroyCardsInCellByEnemy`（`:942`）/`StepRowGuards`（`:1789`，v3.2.0 全量 61 项 `ignore_list` + 10 项 `target_ignore` + 单帧旋转击飞）；`SpawnEnemy`（`:1014`，统一单次结算 4 档难度血量倍率 `0.8x/1.0x/1.0x/1.2x`）；`StepWaveSpawner`（`:1407`，`!eliteUnlocked` 在 `elite_wave` 截止、`UsesSplitHelmetHpPool` 精确统计阈值型头盔鼠子波总血、大波横幅与子波进度同步、水陆行严格匹配与同排 `107px` 错开列队）；`CleanupDeadEntities`（`:1863`）；`CheckWinLose`（`:1904`）；`SpriteAnimSystem` 会话与替换钩子（`:1955-2082`）。 |
| `game/core/UpstreamCardMeta.h` | 纯头文件只读上游静态表：`kCards[86]`（`:46`）、`kShapes[219]`（`:135`）、`kSkills[86]`（`:357`）；10 项 `plus_card_map` 阈值、7 项白昼休眠形态阈值、86×9 技能数值；`ApplyUpstreamCardMeta`（`:487/:517`）由 `DataCatalog.cpp:149` 调用。 |
| `game/core/BehaviorRegistry.h` | 零冲突静态工厂注册表：`RegisterCard/RegisterEnemy/RegisterBullet/RegisterMapObject` + 宏 `FVM_REGISTER_CARD/ENEMY/BULLET/MAP_OBJECT`（`:86-100`）。 |
| `game/core/DataCatalog.h/.cpp` | `LoadAll` 加载 `cards/enemies/bosses/maps/level_hashes/info_island`（86 cards / 172 enemies / 43 bosses / 9 maps / 310 hashes）；`ClassifyCardMetadata`（`:48`）；`LoadCards` 末尾调用 `ApplyUpstreamCardMeta(def)`（`:149`）；`LoadLevel`（`:321-545`）：双哈希校验（`:325-343`）、区分旧版字符串 `"1.1.0"`（默认 `maxWaveFrames=1500` [25s] / `minWaveFrames=240` [4s]）与数值型 `1.2..1.5` 帧值（`:388, 445`）、`enemy_list` 1-based 行号转 `0..mapRows-1`、`boss2`/`boss_1_hp_modify`/`boss_2_hp_modify` 独立解析（`:433`）、无 BOSS 关保持 `bossWave = 0`（`:379, 509-512`）。 |
| `game/core/SaveManager.h/.cpp` | 手写无异常存档（2,384 行）：内部驼峰 `Serialize`/`Deserialize`（`SaveManager.cpp:1721`）；新存档严格对齐 `load_file.gml::reset_file`（Lv.1 / 0 金 / 0 EXP / 5 槽 / 4 张 0 星卡 / `long_bao_gun` / 5 条初始任务头）；上游 PC 蛇形识别 `IsUpstreamPcSaveJson`（`SaveManager.cpp:1739`）、v1.4→v1.9 迁移链 `ApplyUpstreamMigrations`（`:776`）、导入 `ImportUpstreamPcSave`（`:850`）、v1.9 无损导出 `SerializeUpstreamV19`（`:1762`，含稀疏 3 宝石槽、`maxStar/maxShape/maxGemLevel` 与 `tasks` 状态）、原子写盘 `SaveUpstreamV19ToFile`（`:2379`）。 |
| `game/core/BattleEventBus.h` | 解耦 SFX/VFX 事件：`EmitSfx`、`EmitVfx`、`Drain`、`Clear`；队列每类上限 64。 |

### 2.6 业务层（`entry/src/main/cpp/game/{cards,enemies,map_objects,systems,rooms}/`）

> 结构说明：蓝图中的 `game/bullets/` 与 `game/bosses/` 目录**实际不存在**；注册子弹与对应卡牌同文件定义，43 个 BOSS 与普通敌人同文件定义。

| 模块 | 文件与规模 | 关键类/职责 |
| :--- | :--- | :--- |
| 卡牌与子弹 | `game/cards/delicious/DeliciousCards.cpp`（2,517 行；21 卡 + 6 子弹，`RegisterDeliciousCardsAndBullets` `:2399`）、`game/cards/volcanic/Phase4CardsA.cpp`（3,908 行；32 卡 + 26 子弹，`RegisterPhase4CardsA` `:3846`）、`game/cards/undersea/Phase4CardsB.cpp`（4,362 行；31 卡 + 23 子弹，`RegisterPhase4CardsB` `:4301`）、`game/cards/snow/SnowCards.cpp`（590 行；`sea_salt` + `ice_cream_pult` + `obj_icecreampult_bullet`，`RegisterSnowCardsAndBullets` `:580`） | 共 **86 张卡 / 56 类注册卡牌子弹**。全量完成攻击前摇→精确子帧出弹/产火→当帧回 `Idle`（空行禁蓄力、产火禁双播）、枪口高度与偏移校准、弹幕 `SetBulletVisualTransform` 飞行自转/俯仰、`.yy` 真实帧长 `EmitVfx`；5 张白昼休眠卡切换真实 `spr_*_sleep` 并完整走完 `Sleep -> Awake -> Idle`（`CoffeeGroundsCard` `Phase4CardsA.cpp:2244` 唤醒不清冰冻）；`CherryPuddingCard`（`Phase4CardsA.cpp:2940`）全转职绑定「菠萝布丁」食谱门禁与真伤反伤；`MagicChickenCard`（`Phase4CardsB.cpp:2151`）驻留 `Floating` 层完整播满 29 帧 145 tick 烟雾揭晓并对接 `prev_place_id`；`FruitTartCard`（`:3504`）最高单卡加成；`ParsnipSaladCard`（`:4091`）5×5 护盾与治疗。 |
| 敌人与 BOSS | `game/enemies/delicious/DeliciousEnemies.cpp`（2,169 行，`RegisterDeliciousEnemies` `:2146`）、`game/enemies/volcanic/Phase4EnemiesA.cpp`（6,479 行，`RefinedBossBase` `:3761`，`RegisterPhase4EnemiesA` `:6385`）、`game/enemies/volcanic/Phase4BossesA2.cpp`（5,155 行，`BossA2Base` `:312`，`RegisterPhase4BossesA2` `:5125`）、`game/enemies/undersea/Phase4EnemiesB.cpp`（6,667 行，`RegisterPhase4EnemiesB` `:6581`）、`game/enemies/snow/SnowEnemies.cpp`（2,680 行，`RegisterSnowEnemies` `:2643`） | 共 **172 种敌人（43 BOSS）+ 40 个注册子实体**，无豁免全量注册。全量清零 1 帧瞬移：6 类滑板/滑雪翻越鼠（`obj_skip_mouse_parent`）完整播放 `EnemyState::Acting` 起跳翻板帧段（含破损态）并平滑位移、青蛙/橙子王子 60 tick 入水+蛙跳变身、飞天/喷气鼠周期蓄力跳跃、巨人/熊猫/装甲/魔术抛出 5 类抛物线小鬼、罐头鼠抛物线空中+落地缓冲、热气球鼠破损段与瞬态投弹可见性、冰车/墓碑 Y 轴对齐、轮胎鼠滚轮 `tire_mouse_tire` 与冰糖刺梨扎胎；25 类带防具敌鼠破甲接入 `SpawnArmorDropVisual` 抛物线旋转物理；43 位 BOSS 补齐瞬态飞行技能弹体可见性、`Phase4EnemiesB` 19 BOSS 专属死亡贴图、Floating/主角免秒杀、`ufo_mouse` `QueryActiveUfoDamageReduction`（`Phase4EnemiesB.cpp:6577`）全 9 章非 BOSS 90% 减伤、`thor` + `thor_body`（`Phase4EnemiesB.cpp:4792`，400K HP）左侧激光、`SnailMouseEnemy`（`Phase4EnemiesB.cpp:2650`）生成 1800 帧 `2x` 地面加速粘液。 |
| 地图机关与天气 | `game/map_objects/MapHazardSystem.h/.cpp`（361 + 3,606 行） | **13 类 `MapObjectBase`** 注册：`lava, obstacle, wind_tunnel, mouse_hole, abyss, ice_block, seawater, platform, fog, sandstorm, tornado, snowstorm, snail_mouse_mucus`（`SnailMucusMapObject` `:839`，`FVM_REGISTER_MAP_OBJECT` `:932-944`，`RegisterAllMapObjects` `:948`）；`snail_mouse_mucus` 与岩浆格幂等合成地面敌鼠 `2x` 移速加速并与萨满/觉醒美杜莎比例回退无冲突；人面曲奇 5000 HP 繁殖不越界第 9 列；浮空移动平台原子迁移全层卡片与主角并接入 `renderAlpha` 亚帧插值；`EnableSnowstorm/SpawnSnowstorm/StepSnow`（`:1319/1330/3021`）5×5 暴风雪冻结/减速。 |
| 精灵状态机与物理动效引擎 | `game/systems/SpriteAnimSystem.h/.cpp`（154 + 2,538 行；`entry/src/main/cpp/CMakeLists.txt:40` / `tests/headless/CMakeLists.txt:39`） | 新增核心子系统：内置 **1,507 条精灵状态机帧段表**（370 卡/时装/休眠/消化贴图、970 敌/43 BOSS/子实体 `Standard2x`/`Shield4x` [`Acting && at>1` 动作段驱动]/`TwoStateBand`/`QuadBand4x` 贴图、167 弹体 `Loop`/`OneShot`/`AppearThenLoop` 贴图、主角及 14 套时装 `0..7` 待机/`8..13` 攻击，含滑板/热气球/阈值型头盔鼠破损帧判定与动作中途致死 `MaybeCaptureDyingEnemy` 倒地回退兜底）；公开 `GetCardAttackWindupTicks`（`SpriteAnimSystem.h:98`）、`HasBuiltInWakeAnim`（`SpriteAnimSystem.h:102`）、`StepBattleAnimations`（`SpriteAnimSystem.h:109`）、`DyingEnemyVisual` 倒地渐隐、`SpawnArmorDropVisual`/`DrainNewArmorDrops`（`SpriteAnimSystem.h:124`）、`SetBulletVisualTransform`/`GetBulletVisualTransform`（`SpriteAnimSystem.h:119`），以及战斗会话规则/波次同步/替换/幻幻鸡查询钩子 `ConfigureBattleSessionRules`、`GetEffectiveBattleTotalWaves`、`DrainWaveBannerEvent`、`IsFlameLanded`、`GetFlameAlpha`、`ReplaceCardAtLayer`、`GetBattlePrevPlacedCardId`（`SpriteAnimSystem.h:138-150`）。 |
| 战场主角系统 | `game/systems/BattlePlayerSystem.h/.cpp`（208 + 2,365 行） | `PlayerCard`（`BattlePlayerSystem.cpp:274`）、`ResetForBattle`（`:1036`）、`CanDeployAt/DeployAt`（`:1177/1192`，空水格自动免费生成 `wooden_plate`，`canShovelRemove=false`）；`Step`（`:1246`）按各主武器真实索敌条件驱动 `player->state` 前摇切 `CardState::Attack`；`FireMainWeapon`（`:1755`）12 把主武器精确对齐各武器 `Other_11.gml` 枪口坐标（含第 0 行火盆点火与波塞冬 Y 轴校准）与弹体飞行旋转角；`FireSuperWeapon`（`BattlePlayerSystem.cpp:2017`）；`ExecuteActiveGem`（`:1357`）含 `laser/freeze/bomb_gem` 二段蓄力横扫+震屏；`Render`（`:2102`）按原版 **`1.6x` 缩放**、`(drawX - 10, drawY - 100)`（`ice_gun` `1.8x / -110`）将主武器帧号 `0..7 / 8..13` 与 `player->animIndex` **100% 锁相**绘制（零脑补副武/超武悬浮图标、零脱手位移，同步移动平台插值与震屏偏移），并在左侧宝石栏渲染 `flame_recover_gem` 自动冷却 HUD。 |
| 元游戏与养成 | `game/systems/ProgressionSystem.h/.cpp`（557 + 4,280 行） | **18 武器 / 18 宝石 / 26 时装 / 30 食神谱 / 77 商品 / 93 任务 / 图鉴(86/69/125)**；新增 `LoadGlobalConfig`/`SaveGlobalConfig`（`ProgressionSystem.h:499-500`，`ProgressionSystem.cpp:4055/4168`）将全局配置独立写入 `saves/config.json`；Lv.1→60 关卡首通驱动成长（7 关 +1 卡槽、三阶铲子掉落、Lv.6→7 神殿晋升、`tower_cake_35_3` 皇冠）；卡片/宝石最高等级无损保留与自由降级回调（`GetCardMaxStar/SetCardStar/SetCardShape/GetGemMaxLevel/SetGemLevel`）；原版 100% 确定性合成上限 `GetMaxCardStarAllowed/GetMaxGemLevelAllowed/CanUpgradeGem`（`ProgressionSystem.h:340-341/385`）；食谱碎片槽位门禁 `GetUnlockedCookbookSlots`（`ProgressionSystem.h:413`，`ProgressionSystem.cpp:2629`）与「菠萝布丁」→`cherry_pudding` 联动；`singleGame` 单局任务防回城拼凑清零；四阶铲子（`ProgressionSystem.cpp:3921/3931`）、4 档难度（`:3949`）与 6 套自定义编队（`:4245/4270/4275`）。 |
| 应用状态机与 UI | `game/rooms/FvmGameApp.h/.cpp`（466 + 7,029 行）、`game/rooms/TownPanelsUI.h/.cpp`（375 + 5,849 行） | 落地 `GuiStack.gml` 三档 UI 动效（`cfg_ui_anim = 0/1/2`：黑场换房过渡、11 面板+世界地图/港口缓出滑入滑出、13 帧切页签滑动，以及 `DrawSprClippedH` `TownPanelsUI.cpp:856` 驱动的难度/角色时装/卡片皮肤 18 帧精确横向硬裁剪滑动）；全局 `saves/config.json` 与 5 槽 `saves/save0..save4.json`（兼容 `save1..5.json` 迁移）解耦，激活槽带金色外发光与单行紧凑 `"● Lv.X·Y金"` 高亮摘要，切槽/清档自动回 `RoomId::Menu` + `delicious_island`；`EditMenu`（`TownPanelsUI.cpp:5416`）改名/换装暂存保存/取消且清空确认框严格收紧入框；`TownPanelsUI` 合成屋（`TownPanelsUI.cpp:2973/3169`）重构为原版 **100% 确定性升星**；实验室（`:4488/4620`）自动扫描上游 `datafiles/laboratory/*.json` 9 关 + 3 内置模板 + 沙箱关卡，且 `LaunchCustomLevel`（`FvmGameApp.cpp:1733`）先进入 `RoomId::Ready` 支持自由选卡与敌人预览、退出返回实验室；`ConfigMenu`（`TownPanelsUI.cpp:4843`）拆分独立卡片/敌人血条开关、新增动效分级胶囊与 22 项快捷键捕获改键；战斗端支持原版 `Tab` 铲子（`Main->Overlay->Base->Floating` + `std::lround` 退火 + `ReplaceCardAtLayer` 同层替换）、`DescribeCardPlacementFailure`（`FvmGameApp.cpp:3489`）精准种卡失败提示、21 卡槽全快捷键、沙漠两关关键卡确认框与 60f 延迟引导横幅、3 段战斗音乐与暂停静音、先锋/精英两段式子波同步进度条（BOSS 隐藏）、`<=30s` 百分秒、`parsnip_salad` 5×5 常驻风盾、`<25` 小火苗、二阶段胜利结算深色圆角底衬卡与非实验室战败回 `RoomId::Ready`。 |

### 2.7 静态数据与资源（`entry/src/main/resources/rawfile/`）

#### 12 张顶层 JSON（`rawfile/data/`，v3.2.0 规模）

| 文件 | 条目数 | 内容 |
| :--- | ---: | :--- |
| `cards.json` | 86 卡（219 形态） | 单形态 17 / 双形态 5 / 三形态 64；每形态 6 组 17 星数组（`hp/cost/atk/range/cooldown/cycle`） |
| `enemies.json` | 172 | 普通/精英/BOSS 敌人基础数值、护盾、速度、攻击、`ash_proof`、精灵、`feature` |
| `bosses.json` | 43 | BOSS id / 名称 / HP / 图标（含 `olaf_mouse/ice_giant_mouse/elsa_mouse`） |
| `maps.json` | 9 地图 / 163 节点 | 节点含 `level_file`、`hard_level_file`、`level_sprite`、`button_spr`、`pre/elite/boss_music` |
| `weapons.json` | 18 武器 + 18 宝石 | 武器数值/倍率/槽位；宝石每级数组 |
| `attires.json` | 26 | 12 卡片时装 + 14 玩家时装（`target_card` = 卡 id 或 `player`） |
| `cookbooks.json` | 30 | 3 档（上等/秘制/极品），每档 10 个配方与修改项 |
| `shop.json` | 77 | 卡/道具/武器/宝石/卡片时装/玩家时装/营地商品 |
| `tasks.json` | 93 | 主线/支线/挑战任务、需求与奖励 |
| `info_island.json` | 卡 86 / 关 69 / 敌 125 | 情报岛文案与关卡条目 |
| `level_hashes.json` | 310 | `level_data/**.json` → 16 位小写哈希 |
| `manifest.json` | 15 纹理组 / 2040 精灵映射 / 80 音频 | `sprite_to_group`、音频清单、计数与 `upstream_anomalies` 4 条 |

#### 310 个关卡 JSON（`rawfile/data/level_data/`）

| 目录 | 文件数 |
| :--- | ---: |
| 根目录（美味岛） | 32 |
| `camp/` | 12 |
| `desert/` | 18 |
| `floating/` | 30 |
| `snow/` | 10 |
| `tower/` | 142 |
| `undersea/` | 18 |
| `volcanic/` | 48 |
| **合计** | **310** |

关卡文件与上游逐字节一致，310 个关卡 JSON 哈希零变动。

#### 16 个 `.fvmpak`（`rawfile/packs/`）

- `audio.fvmpak`：**81 条目 / 49,784,011 字节**（1 个 `audio_manifest.json` + 80 个 48 kHz 立体声 OGG Vorbis）。
- 15 个 `tg_*.fvmpak`：共 **308 页 / 108 页非 `2048×2048`** / 合计 **339,435,859 字节**；16 包总计 **389,219,870 字节**。**UV 与显存计算必须读取 `meta.json` 的 `pages[p].w/h`，不得假设固定 2048 方形**。

#### 其他

- `rawfile/memory_optimizer.json`：`{"evictFilePages": ["libfvm_native.so", "entry.hap"]}`，与 `MemoryBridge.ets` 的 API 26 页缓存回收集成。

### 2.8 离线管线、测试与脚本

| 路径 | 行数 | 职责 |
| :--- | ---: | :--- |
| `tools/port_pipeline/extract_tables.py` | 706 | v3.2.0 生成 12 张 JSON、86 卡/219 形态/86 技能、172 敌/43 BOSS、9 地图/163 节点、310 关与 `manifest`（15 TextureGroup / 80 音频），双路径探测上游源目录。 |
| `tools/port_pipeline/pack_atlases.py` | 575 | 按 `.yyp` 的 15 个 TextureGroup 分组；输出 15 个 `tg_*.fvmpak`（308 页 / 108 裁剪页 / 339,435,859 字节）。 |
| `tools/port_pipeline/convert_audio.py` | 284 | 将 80 个上游音频转为 48 kHz 双声道 OGG，生成 81 条目的 `audio.fvmpak`（49,784,011 字节）。 |
| `tools/port_pipeline/verify_assets.py` | 537 | 只读资产一致性校验（57 项 / 0 错误 / 3 警告）：86/172/43/9/18 与 219 形态、310 关逐字节与双哈希、454 `spr_*`/38 音频引用、15 组 manifest、跨表引用、16 个 FVMPAK01 解析。 |
| `tests/headless/test_battle_core.cpp` + `tests/headless/CMakeLists.txt` | 8,657（`wc -l` 8,656）+ 65 | macOS 宿主机 Headless 测试：`-std=c++17 -fno-exceptions -Wall -Wextra`；**27 个套件 / 12,522 断言**（新增 `SpriteAnimSystemAndFreshSaveParity` `test_battle_core.cpp:4710`、`UpstreamV320FullAuditParity` `:4912`、`UpstreamV320Round2AnimMotionSaveDifficultyParity` `:5813`、`UpstreamV320Round3DeepAuditParity` `:6643`、`UpstreamV320Round4EnemyActionAnimationsParity` `:7301`、`UpstreamV320Round5EmulatorHotfixParity` `:7655`、`UpstreamV320Round6BulletHeightSkateHurtAndWaveSyncParity` `:7898`、`UpstreamV320Round7DeepAuditParity` `:8227`，`main()` `:8620-8657`）；双 CMake 已接入 `SnowCards.cpp`、`SnowEnemies.cpp`、`SpriteAnimSystem.cpp`。 |
| `scripts/build_and_deploy.sh` | 163 | `build/deploy/run/logs`；`build-profile.local.json5` 临时交换与 `trap` 自动恢复；严格模拟器白名单。 |
| `scripts/rebuild_assets.sh` | 72 | 离线资产全量重建 / `--verify-only` / `--data-only`（自动探测 `uv` + Pillow）。 |
| `scripts/sync_upstream.sh` | 43 | 上游分支拉取合并、离线资产重建与 Headless 回归一键联动。 |

### 2.9 Stage 6–10 演进里程碑回顾

- **Stage 6A/6B（原版界面与图集防抖动）**：`SpriteAtlasManager::EvictToBudget`（`SpriteAtlasManager.cpp:487`）同时保护当前帧与紧邻上一帧热页（`:496`）；`OhosAppHost.cpp:417-420` 按设备分配 560MB/480MB 预算；`FvmGameApp` 与 `TownPanelsUI` 落地原版主界面/世界地图/备战室/两阶段结算与 `ConfigMenu`/`EditMenu`/`CreditsMenu` 三大全局菜单。
- **Stage 7A–7E（上游 v3.2.0 第 9 章 + 美味镇热区 + 120Hz 插帧）**：同步上游 `18269af89`（86 卡/172 敌/43 BOSS/9 图/310 关/15 纹理组）；接入第 9 章 `SnowCards`/`SnowEnemies` 与 5×5 `snowstorm`；美味镇 6 大建筑直点热区（`FvmGameApp.cpp:263`）；`SetRenderAlpha/LerpSnapAxis/SnapshotBattleInterpolation`（`:400/404/550`）120Hz 亚帧插值与 `>160px` snap；`OhosGamePerformance` 场景感知动态上报。
- **Stage 8–10（元数据/全局排版/同根同源 Fork）**：`3.2.0.0` 元数据、三语字符串与暖金分层图标；`TextAtlasCache` `CleanInk` 无描边深墨与 `DrawTextAligned` 全局防溢出精修；同根同源 Git Fork 仓库晋升、管线双路径探测、`rebuild_assets.sh`/`sync_upstream.sh` 与脱敏 `build-profile.json5` 构建护栏。

### 2.10 上游 v3.2.0 七轮深度保真审计与实机热修（现行终态）

- **`SpriteAnimSystem` 精灵状态机、全敌鼠多阶段动作反瞬移与物理动效引擎**：新建 `game/systems/SpriteAnimSystem.{h,cpp}`（154 + 2,538 行），逐一核对 `.yy` 帧段与 `flash_speed` 驱动 1,507 精灵（370 卡 / 970 敌与 BOSS / 167 弹体）；消除卡片“先出弹后播动作”与产火双播（`GetCardAttackWindupTicks` 驱动前摇→精确子帧出弹→当帧回 `Idle`，空行零蓄力）；全面根除敌鼠 1 帧瞬移，还原 6 类滑板/滑雪翻越鼠 `EnemyState::Acting` 平滑起跳翻板（含破损态）、青蛙/橙子王子入水与蛙跳变身、飞天/喷气鼠周期跳跃、巨人/熊猫/装甲/魔术抛出 5 类抛物线小鬼、罐头鼠双段变速缓冲、热气球破损段与瞬态投弹可见性、冰车/墓碑 Y 对齐、BOSS 瞬态飞行弹体可见性、轮胎鼠滚轮与冰糖刺梨扎胎、阈值型头盔鼠破损帧与子波总血 `UsesSplitHelmetHpPool` 精确统计，以及动作中途被击杀的 `MaybeCaptureDyingEnemy` 倒地回退兜底；5 张夜行卡切换真实 `spr_*_sleep` 并完整播放 `Sleep -> Awake -> Idle` 唤醒过渡且 `HasBuiltInWakeAnim` 不重画睡眠气泡；25 类带防具敌鼠破甲生成 `ArmorDropVisual` 抛物线旋转掉落（头盔 `-5°/f`、盾牌 `+5°/f`）；抛投/追踪/斜射弹通过 `SetBulletVisualTransform` 实时旋转俯仰；植物产火抛物线弹射且天降/产火均仅在 `IsFlameLanded` 落地后才计 60 帧自动拾取；行守卫推车改为锁定单帧旋转击飞。
- **战场主角 `1.6x` 帧锁手持主武器与主动宝石**：严格对齐 `obj_player_character` 与 12 把主武器 GML——主角与 11 把手持主武器统一 `1.6x` 缩放、`(drawX - 10, drawY - 100)`、`depth = pDepth - 1`（`ice_gun` `1.8x / -110`），主武器帧 `0..7`（待机）/`8..13`（开火）与 `player->animIndex` 100% 锁相，并与浮空移动平台 120Hz 插值及震屏偏移 0 像素同步；移除非原版的副武器/超武悬浮图标（对齐上游 `image_alpha = 0`）；空水格部署自动免费生成 `wooden_plate`；左侧宝石栏同步展示 `flame_recover_gem` 自动冷却 HUD 与 `laser/freeze/bomb_gem` 二段蓄力横扫+震屏。
- **全局 `saves/config.json` 与 5 槽 `saves/save0..save4.json` 解耦 + Lv.1 新手闭环**：`ProgressionSystem::LoadGlobalConfig/SaveGlobalConfig` 独立持久化全局设置（音量、静音、4 档难度、`cfg_ui_anim`、独立卡片/敌人血条开关、快速/替换放置、失焦暂停、22 项快捷键），切槽或清空存档绝不丢失设置；角色槽对齐 `saves/save0..save4.json`（自动平滑迁移旧 `save1..5.json`），切槽/清档自动复位 `delicious_island` 并回美味镇；Lv.1 新档严格对齐 `reset_file`（4 张 0 星卡、5 卡槽、0 金、0 EXP、`long_bao_gun`、5 条初始任务头），消除虚构战斗 EXP 跳级，补齐 7 关首通 +1 卡槽与 Lv.6→7 神殿晋升；支持背包卡片/宝石 `0..maxStar / maxShape / maxGemLevel` 自由回调编辑。
- **`GuiStack.gml` 三档 UI 动效与 100% 确定性合成屋**：`ConfigMenu` 画面页新增三档胶囊滑块 `cfg_ui_anim = 0/1/2`（交互换房 `0.22s/0.30s` 黑场淡出淡入、11 面板+世界地图/港口 `+260px` 缓出滑入与 `0.18s` 滑出、13 帧切页签滑动、时装与难度 18 帧 `DrawSprClippedH` 横向硬裁剪滑动，`0` 档瞬切零遮罩）；合成屋彻底移除 Stage 7E 试验性的 4399 概率掉星/保级保险 UI，100% 还原上游确定性香料+四叶草+金币与星级上限门禁。
- **4 档难度、25s 波长、`!eliteUnlocked` 截止与第三轮盲区清零**：修复 `hardMode_ = (difficulty >= 2)`（`0=美味级 0.8x, 1=火山级[默认普通] 1.0x/hpRatio=0.2, 2=浮空级 1.0x/hpRatio=0.5, 3=星际级 1.2x/非魔塔最大波长减半`），`BattleWorld::SpawnEnemy` 单次结算；修复关卡 JSON 数值型 `"version": 1.5` 下的 `1500` 帧（25s）波长解析与无 BOSS 关 `bossWave = 0`；`!eliteUnlocked` 在 `elite_wave` 截止判胜；`ShovelCell` 与 UI 高亮统一修正为 `Main -> Overlay -> Base -> Floating` + `std::lround` 退火 + `ReplaceCardAtLayer` 同层替换 + 残血铲除计损；`magic_chicken` 动态追踪 `prev_place_id` 并在 `Floating` 播满 29 帧烟雾；`cherry_pudding` 绑定「菠萝布丁」食谱真伤反伤；`snail_mouse_mucus`（1800 帧）与岩浆格幂等 `2x` 地面加速；原版默认 `Tab` 铲子与 21 卡槽改键、沙漠两关关键卡确认框与 60f 延迟引导、3 段战斗音乐与暂停静音、先锋/精英两段式进度条（BOSS 隐藏）、`parsnip_salad` 5×5 常驻风盾、非实验室战败回 `RoomId::Ready`。

---

## 3. 核心运行链路与房间/面板流转

### 3.1 渲染线程、逻辑步长与输入队列

1. **平台初始化**：`EntryAbility.onCreate` 或 `Index.aboutToAppear` → `NativeBridge.initPlatform` → `NapiEntry::NapiInitPlatform` → `OhosAppHost::InitPlatform`：保存 `NativeResourceManager`/`filesDir`/`cacheDir`/`deviceType`，初始化 HMS 性能探测与 `OhosAudioOutput::Start()`；`fvm_engine_core` 在 OHOS 分支定义 `FVM_PLATFORM_OHOS=1` 并链接 `hilog_ndk.z`/`ffrt.z`。
2. **渲染线程与 120Hz 生命周期**：`XComponent` surface 创建后 `OH_DisplaySoloist_Create(true)` 并通过 `ApplyExpectedFrameRate(60,120,120)` 同步设置期望帧率（`OhosAppHost.cpp:238-273`）；`background` 显式 `Stop`、`foreground` 重置时间戳并重新 `Start`，`window_inactive` 降为 `{30,60,30}`（`:136-175`）。每次 `OnSoloistFrameCB` 进入 `StepAndRenderFrame`（`:441-565`）：开头消费 `backPressPending_` → `gameApp_->HandleBackNavigation()`；将输入按 `ViewportTransform::SurfaceToLogical` 转为 1920×1080 逻辑坐标。
3. **固定 1/60s 逻辑步长与 `GuiStack` 过渡**：`accumulatorSec_ += dtSec`，`subSteps < 4` 限制追赶；每帧调用 `gameApp_->Render()`（`FvmGameApp.cpp:4830`）：`sprites_->BeginFrame()` 递增 `currentFrameId_` 并 `PumpAsyncUploads(3)` 消费异步解码页，`text_->BeginFrame()` 递增同帧钉住代次 → 场景与 `GuiStack` 面板/黑场遮罩收集 `SpriteDrawCmd` → `renderer_->EndFrame()` 按 depth 排序并 8 槽纹理合批（`GlesRenderer.cpp:586`）。
4. **输入、原版快捷键与战术暂停**：默认快捷键对齐上游 `obj_game_init`：**铲子 = `Tab`（`2049`）**，**卡槽 `1..10 = 1..9, 0`**，**卡槽 `11..16 = Q, W, E, R, T, Y`**，**卡槽 `17..21 = A, S, D, F, G`**（可在 `ConfigMenu` 操作设置中捕获改键并全局持久化），`Z/X/C` 触发主动宝石，`Space`（2050）在战斗切换暂停，`Shift`（2047/2048）切换 1x/2x 加速，`F3`（2092）切换性能徽标。`TickBattle`（`FvmGameApp.cpp:3767`）支持开局 `awaitingInitialPlayerPlacement_` 暂停放置门禁、再次点击已选卡槽/铲子取消选中、`SyncBattleBgmPauseState`（`:2019`）暂停静音战斗 BGM，并保留“暂停中仍可种卡/铲卡”的原版战术操作。
5. **事件与返回键**：`OhosAppHost` 经 TSFN 非阻塞投递 `first_frame/import/export/toggle_fullscreen` 到 ArkTS；`Index.onBackPress()` → `OhosAppHost::OnBackPress()` → `FvmGameApp::HandleBackNavigation()`（`FvmGameApp.cpp:2046`：城镇面板/子弹窗 `townPanels_.HandleBack()` → 关键卡引导确认/敌人预览/港口/世界地图/魔塔确认/备战室退出确认 → 战斗暂停/结算 → Ready 弹退出确认退 Map/实验室 → Map/TowerCake 退 Menu → 顶层返回 false）。

### 3.2 房间流转

```mermaid
flowchart LR
    M["Menu 美味镇: 6 建筑直点热区 / 世界地图 / 实验室 / 顶栏 4 斜排按钮"] -->|开始或选图| MAP["Map 9 图世界地图: 163 节点（含雷雪探险）/ 4 档难度 / 营地港口与营地商店"]
    M -->|魔塔入口 Lv.8/神殿| TC["TowerCake 魔塔蛋糕: 71 节点 / 142 关 / 5 页每页 15 节点"]
    MAP -->|选择已解锁节点| R["Ready 备战室: 已拥有卡池 / 5..21 槽 / 6 自定义编队 / 动态敌鼠预览"]
    TC -->|选择节点并预览| R
    R -->|StartBattle 含沙漠关键卡确认| B["Battle 9x7 实时战斗 + SpriteAnimSystem + MapHazardSystem + 结算"]
    B -->|胜利继续| MAP
    B -->|魔塔胜利返回| TC
    B -->|战败继续(非实验室)| R
    B -->|退出到镇或切槽/清档| M
    LAB["TownPanelsUI 8 类城镇面板 + 3 全局菜单 (GuiStack 滑入滑出)"] -.->|覆盖模态| M
    LAB -.-> MAP
    LAB -.-> R
```

- **Menu（美味镇）**：`EnterMenu`（`FvmGameApp.cpp:1468`）切 BGM `mus_town`、`EvictUnusedExcept("maps","player")` 并落盘；支持 6 大建筑热区直点（魔塔/合成屋/商城/情报岛灯塔/背包/任务，`:263/2504/4916`）、左上玩家信息 + 右侧致谢/全屏/编辑/设置 4 斜排按钮（`DrawPlayerInfoHud` `:4514`）、实验室入口与底部 Dock（含 `spr_task_tip` 任务气泡 `:4590`）；交互切换房间在 `cfg_ui_anim >= 1` 时触发 `0.22s/0.30s` 黑场淡出淡入。
- **Map（9 图世界地图，163 节点）**：`EnterMap`（`:1509`）；节点严格同时校验 `playerLevel >= playerLevelRequire` 与前置关卡 `preLevelRequires`（Lv.1 新档仅开放第 1 关 `cookie_island`），9 大章节按上游等级门槛解锁（魔塔 Lv.8/通关神殿，海底/营地/沙漠/雷雪 Lv.20，火山岛 Lv.21，火山遗迹 Lv.36，浮空岛 Lv.41）；满足进度触发五类 `island_notices`（`:646/689/723`）。
- **TowerCake（魔塔蛋糕）**：`EnterTowerCake`（`:1545`）、`RenderTowerCake`（`:5186`）；71 节点 / 142 关；`difficulty >= 3` 且首次挑战 `tower_cake_35_2` 时弹出确认框（`DrawConfirmDialog` `:4566`），`tower_cake_35_3` 强制显示 `"35-3"`。
- **Ready（备战室）**：`EnterReadyRoom`（`:1658`）与实验室 `LaunchCustomLevel`（`:1733`）统一进入 `RoomId::Ready`（实验室优先沿用玩家已解锁 `activeDeck` 自由配卡与敌人预览，退出返回 `Laboratory`），`thunder_snowy` 空波次兜底注入 5 波先锋（`InjectSnowyPioneerWaves` `:1304`）；按 `GetMaxDeckSlots`（Lv.1 为 5 槽，最高 21 槽）开放卡槽，支持悬停卡池按卡槽快捷键直接选卡入槽、6 套自定义编队存读（空预设如实加载 `[]` 不篡改）、动态待机帧敌鼠预览与 4 档难度血量/护甲气泡、左下武器镶嵌宝石星级角标、右键/ESC 退出确认防穿透，以及沙漠 `aloe_dune_night`/`hippophae_oasis` 未带关键卡开战确认框。
- **Battle（战斗与结算）**：`StartBattle`（`:1803`）持久化 `activeDeck`，调用 `SpriteAnimSystem::ConfigureBattleSessionRules` 注入 `saveData_.eliteUnlocked || isCustomLabBattle_`、4 档难度与魔塔标记，置 `SetDifficultyHpRatio(difficulty >= 2 ? 0.5f : 0.2f)`；`RenderBattle`（`:5825`）以 120Hz 插值绘制场上卡片（含星级角标、水波 `spr_in_water_2`、梯子 `spr_ladder`、`parsnip_salad` 5×5 常驻风盾、主角 `1.6x` 帧锁手持主武器）、敌人（冰冻/石化/恐惧/眩晕星叠绘、`DyingEnemyVisual` 倒地、`ArmorDropVisual` 抛落防具）、旋转缩放弹体、抛物线落地火苗（`<25` 画 `spr_flame_small`）、两段式先锋/精英子波同步进度条（BOSS 阶段隐藏）、`<=30s` 百分秒倒计时（终局 BOSS 死亡动画期间 `timer_pause` 冻结）与 `spr_huge_wave` 横幅；`UpdateBattleMusic`（`:4306`）按 `eliteUnlocked` 精确切换普通/精英/BOSS 音乐；结算 `HandleBattleSettlementIfNeeded`（`:4346`）首通卡槽关提示新卡槽，二阶段胜利结算使用 `0x000000DE` 深色遮罩与双栏圆角底衬卡增强可读性，非实验室战败点击继续返回 `RoomId::Ready`。
- **存档与全局配置**：全局设置读写 `filesDir/saves/config.json`（`LoadGlobalConfig/SaveGlobalConfig`），5 角色存档槽读写 `filesDir/saves/save0.json..save4.json` + `active_slot.txt`（`LoadOrInitSave` `FvmGameApp.cpp:892`、`ResetActiveSaveSlot` `:939`、`SwitchSaveSlot` `:987`、`PersistSave` `:1058`，自动平滑迁移旧 `save1..5.json`）；PC 存档桥 `ImportExternalSaveJson`（`FvmGameApp.cpp:1083`）/`ExportSaveUpstreamV19Json`（`:1118`）经 TSFN + `DocumentViewPicker` 双向无损互通。

### 3.3 `TownPanelsUI` 8 大城镇面板 + 3 个原版全局菜单

| 面板 | 枚举 | 功能 |
| :--- | :--- | :--- |
| 背包 | `TownPanelKind::Package` | 展示全部 86 卡（未拥有置灰提示解锁途径）；点击已拥有卡弹 `obj_card_edit_menu` 在 `0..maxStar / 0..maxShape / 0..maxSkillLevel` 自由回调，右键直达情报岛对应卡片；3 武器×3 宝石槽（支持卸下主武器做无武器挑战，右键宝石弹 `obj_gem_edit_menu` 在 `0..maxGemLevel` 回调）；左侧角色页实时 `1.6x` 待机主角+手持主武器动态预览，战绩页展示魔塔通关皇冠横幅；卡片时装子窗带 18 帧 `DrawSprClippedH` 横向硬裁剪滑动。 |
| 商店 | `TownPanelKind::Shop` | 5 类页签（77 商品，卡片预览按真实 0 星显示）；点击购买先校验前置条件（如 19/20/21 卡槽前置）与金币余额，满足条件再弹原版双按钮确认框。 |
| 营地商店 | `TownPanelKind::CampShop` | 营地货币购买番外转职；先校验基础卡已解锁、已购一转（`maxShape == targetShape - 1`，调为 0 转仍可买二转且绝不降星）及营地币余额，再弹原版确认框。 |
| 合成屋 | `TownPanelKind::Craft` | **原版 100% 确定性升星强化台**（`TickCraft/RenderCraft` `:2973/3169`）：彻底移除非原版概率掉星/保险 UI；展示下一星级所需香料+四叶草 `拥有/需要`、所需金币、当前星级上限提示（`GetMaxCardStarAllowed` / `GetMaxGemLevelAllowed`）及底部 10 槽 3 合 1 `SynthesizeMaterial`，满足材料与上限 **100% 必成升星**。 |
| 食神谱 | `TownPanelKind::Cookbook` | 30 配方、3 档页签，每档最多 **2 槽**；接入 `GetUnlockedCookbookSlots` 按铜/银/金食谱碎片数量解锁槽位，未解锁槽位显示碎片解锁提示并拦截装配。 |
| 任务 | `TownPanelKind::Task` | 93 任务（过滤未解锁后续环），3 分类页签 + 双层红点；补齐 `singleGame`（`!单局游戏内完成全部任务目标否则重置进度`）与 `oneshot` 红字警告。 |
| 情报岛 | `TownPanelKind::InfoIsland` | 卡牌 86 / 敌人 172（43 BOSS）/ 关卡 69（7 行首通奖励）；右上 `"编辑"` 调整预览星/转/技能，按 `ComputeSkillRatio` 实时乘算真实属性并显示火苗产量；切页签滚动条自动归零。 |
| 实验室 | `TownPanelKind::Laboratory` | `RebuildLabStages`（`:4488`）支持 3 个内置模板 + **自动扫描加载上游 `datafiles/laboratory/*.json` 全部 9 张自定义关卡**（解析作者与简介）+ 沙箱 `custom_levels/*.json`，双列平滑滚动浏览，点击进入 `RoomId::Ready` 备战室自由配卡开战。 |
| 设置 | `TownPanelKind::ConfigMenu` | 4 页签（音频/操作/画面/游戏，`TickConfigMenu` `:4843`）：BGM/SFX 滑条；操作页 **3 页共 22 项快捷键捕获改键**与恢复默认；画面页震屏/闪烁/120Hz 插帧与第 6 行**「动效分级」三档胶囊滑块（`关闭/基础/完全`，`cfg_ui_anim = 0/1/2`）**；游戏页拆分独立**「卡片血条」**与**「敌人血条」**开关、失焦暂停，以及 4 档难度 `spr_option_menu_difficulty`（`美味级/火山级/浮空级/星际级`）18 帧 `DrawSprClippedH` 横向硬裁剪滑动。 |
| 编辑 | `TownPanelKind::EditMenu` | `TickEditMenu`（`:5416`）：5 存档槽 `save0..save4.json` 切换（当前激活槽带暖金描边、底部金条与单行紧凑 `"● Lv.X·Y金"` 高亮摘要）与收紧入框的清空存档确认窗（自动回美味镇且保留全局配置）；角色名与时装**暂存机制**（点「保存」才落盘，点「取消」/ESC 放弃修改）；中心单个 `1.28x` 实时待机主角与手持主武器同步动态预览 + `DrawSprClippedH` 18 帧横向硬裁剪滑动；PC 存档导入/导出与沙盒全图鉴解锁。 |
| 致谢 | `TownPanelKind::CreditsMenu` | `TickCreditsMenu`（`:5758`）：黑遮罩 + 上游鸣谢 + 5 枚链接按钮 + 右上/空白/右键/ESC 关闭。 |

---

## 4. 工程红线、构建测试命令与设备隔离铁律

### 4.1 代码红线

1. **全项目 `-fno-exceptions`**：`entry/build-profile.json5`、`tests/headless/CMakeLists.txt` 均启用；`game/` 与 `engine/` 源码**禁止 `throw`/`try`/`catch`**。失败通过返回 `bool`/`nullptr`/`kInvalidEntityId`/错误字符串输出。
2. **冻结 ABI 头文件（未经用户批准不得修改，保持 0 diff）**：
   - `entry/src/main/cpp/game/core/*.h`：`BattleEventBus.h`、`BattleWorld.h`、`BehaviorRegistry.h`、`DataCatalog.h`、`EntityBase.h`、`GameDataTypes.h`、`GameEnums.h`、`SaveManager.h`、`UpstreamCardMeta.h`
   - `entry/src/main/cpp/engine/AssetPack.h`、`entry/src/main/cpp/engine/RenderBackend.h`
   - `docs/ARCHITECTURE_BLUEPRINT.md`（125 行历史架构蓝图）
3. **扩展方式**：新增卡/敌/弹/机关通过 `BehaviorRegistry.h` 宏在章节 `.cpp` 注册并保留显式链接器锚点函数；跨模块动画/会话辅助接口统一收敛于 `game/systems/SpriteAnimSystem.h`。
4. **无第三方运行时依赖（除已列 NDK 库）**：`engine/` 与 `game/` 仅依赖 C++17 标准库与 `stb_vorbis.c`；平台 API 只出现在 `platform/`。
5. **数据驱动与保护上游真源**：所有卡/敌/BOSS/地图/关卡/商店/任务数值来自 `rawfile/data/`；同根仓库中的上游业务目录保持与 `18269af89` `0 diff`，上游升级统一走 `scripts/sync_upstream.sh`。

### 4.2 宿主机 Headless 构建与单测（本次实测）

命令：

```bash
/Applications/DevEco-Studio.app/Contents/sdk/default/openharmony/native/build-tools/cmake/bin/cmake -S tests/headless -B tests/build \
  && /Applications/DevEco-Studio.app/Contents/sdk/default/openharmony/native/build-tools/cmake/bin/cmake --build tests/build -j 6 \
  && ./tests/build/fvm_headless_tests
```

本次 2026-12-26 终验实测输出摘要：
- 构建：`[100%] Built target fvm_headless_tests`，退出码 `0`，零编译错误、零编译警告。
- 测试套件：**27 个全部 `[ OK ]`**（原 19 个套件 + 新增 `SpriteAnimSystemAndFreshSaveParity`、`UpstreamV320FullAuditParity`、`UpstreamV320Round2AnimMotionSaveDifficultyParity`、`UpstreamV320Round3DeepAuditParity`、`UpstreamV320Round4EnemyActionAnimationsParity`、`UpstreamV320Round5EmulatorHotfixParity`、`UpstreamV320Round6BulletHeightSkateHurtAndWaveSyncParity`、`UpstreamV320Round7DeepAuditParity`）。
- 汇总：**`12522 checks, 0 failures`**，退出码 **`0`**。
- 新增 8 套件覆盖重点：1,507 精灵状态机各帧段边界、全量多阶段敌鼠动作与零瞬移（滑板/滑雪平滑翻板与破损态、青蛙王子蛙跳、巨人/魔术抛物线小鬼、罐头鼠双段缓冲、热气球破损段与瞬态投弹可见性、冰车/墓碑 Y 对齐、轮胎滚轮与扎胎）、卡片弹口高度与攻击前摇→子帧出弹同步、防具抛物线旋转掉落、弹幕自转俯仰、火苗抛物线落地后 60 帧自动拾取、战场主角 `1.6x` 帧锁手持主武器（含第 0 行火盆点火与波塞冬/榴弹炮 Y 轴）与空水格免费木盘、Lv.1 新档 4 卡 5 槽与首通 `cookie_island` 升级掉落闭环、卡片/宝石自由降级回调与 PC v1.9 稀疏 3 宝石槽无损往返、全局 `saves/config.json` 与 5 槽 `save0..4.json` 解耦及切槽/清档回美味镇、100% 确定性合成屋、`GuiStack` `cfg_ui_anim = 0/1/2` 三档 UI 动效与 `DrawSprClippedH` 18 帧横向硬裁剪滑动、4 档难度单次结算与 `!eliteUnlocked` `elite_wave` 截止、大波横幅与两段式进度条子波同步、终局 BOSS 死亡动画 `timer_pause` 冻结倒计时、BOSS 瞬态飞行弹体可见性、`eat_order` 护罩优先与正弦爬梯、`ShovelCell` `Main->Overlay->Base->Floating` 与残血铲除计损、`DescribeCardPlacementFailure` 精准种卡失败提示、`magic_chicken` `prev_place_id` 动态模仿与 29 帧烟雾、`cherry_pudding` 食谱门禁真伤反伤、`snail_mouse_mucus` 与岩浆格幂等 `2x` 加速、`ufo_mouse` 全场 90% 减伤、原版 `Tab` 铲子与 21 槽改键、沙漠关键卡确认框、以及猫博士实验室 `LaunchCustomLevel -> RoomId::Ready` 备战室自由配卡等。

### 4.3 全量资产一致性只读校验（本次实测）

命令：

```bash
./scripts/rebuild_assets.sh --verify-only   # 等价于 python3 -B tools/port_pipeline/verify_assets.py
```

本次实测输出摘要：
- 汇总：**`校验完成：57 项检查，0 错误，3 警告`**，末尾 `全部通过 ✔`，退出码 **`0`**。
- 3 条警告均为上游原生遗留并忠实保留（`double_water_pipe`/`ventilation_fan` shape2 cost 长度 18、`spr_new_level`/`spr_pepper_floating_isle_daytime_hard` 关卡残留引用、4 条未开放关卡任务引用）。

### 4.4 HAP 构建与设备白名单机制

- **HAP 构建命令**：`./scripts/build_and_deploy.sh build`（存在 `build-profile.local.json5` 时以 `mktemp` 备份脱敏 `build-profile.json5` 并注册 `trap EXIT INT TERM` 临时交换，构建结束自动恢复脱敏模板 `0 diff`）。
- **本次终验产物**：`hvigor BUILD SUCCESSFUL`，`arm64-v8a/libfvm_native.so`（54 MB / `56,804,280` 字节），`entry-default-signed.hap` = **424,973,276 字节（约 405 MB）**，`entry-default-unsigned.hap` = 424,877,612 字节。
- **构建与部署隔离说明**：`./scripts/build_and_deploy.sh build` 构建流程仅执行编译打包、不连接任何设备；构建脚本硬编码白名单（默认 `deploy/run` 仅允许 `127.0.0.1:5559` / `127.0.0.1:5561` 或非 localhost 真机，阻止 `5555` / `5557`）与 `build-profile.json5` 脱敏恢复机制保持不变。
