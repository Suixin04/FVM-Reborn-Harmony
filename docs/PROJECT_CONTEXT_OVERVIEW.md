# 《美食大战老鼠：重生》HarmonyOS 26 移植工程全景（PROJECT_CONTEXT_OVERVIEW）

> **基线日期**：2026-12-25  
> **当前真实阶段**：**Stage 10 同根同源 Git Fork 重组与开源发布就绪**（上游 `v3.2.0` / `18269af89857547806b8da63a8edece44a2e1eb0` 完整历史晋升仓库根；Stage 8 应用元数据 `3.2.0.0` / 多语言 / 分层暖金图标，Stage 9 全界面排版/对齐/无描边与防溢出精修，Stage 10 管线双路径 + `rebuild_assets.sh`/`sync_upstream.sh` + 签名配置脱敏与 `build-profile.local.json5` 防泄漏；**86 卡 / 219 形态 / 172 敌 / 43 BOSS / 9 地图 / 163 节点 / 310 关卡 / 15 纹理组 / 80 音频**全部接入；**19 套件 / 3810 断言全绿，0 警告**，`verify_assets.py` 57 项 / 0 错误 / 3 警告；构建全程未连接或操作任何模拟器/设备）  
> **配套文档**：
> - [ARCHITECTURE_BLUEPRINT.md](ARCHITECTURE_BLUEPRINT.md)：**Phase 0–2 历史架构宪法**（保留不改）。其中“293 页 / 108 页裁剪”“常驻显存 < 220 MB”“9 大类 / 318 项断言”“Phase 4 待移交”等均为历史快照，**不是当前基线**；现行事实以本文件、[UPSTREAM_TO_CPP_PORTING_REFERENCE.md](UPSTREAM_TO_CPP_PORTING_REFERENCE.md) 与 [PORTING_GAP_AND_ROADMAP.md](PORTING_GAP_AND_ROADMAP.md) 为准。
> - [UPSTREAM_TO_CPP_PORTING_REFERENCE.md](UPSTREAM_TO_CPP_PORTING_REFERENCE.md)：上游 `FVM-Reborn`（GameMaker）→ C++17 映射字典、全量 ID 索引与标准移植范式。
> - [PORTING_GAP_AND_ROADMAP.md](PORTING_GAP_AND_ROADMAP.md)：Stage 10 保真审计、10 项上游 1:1 保真差距闭环矩阵与远期演进路线图。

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
- ArkTS 只负责生命周期、窗口/折叠形态、`XComponent(SURFACE)`、内存回收桥接；
- C++ `engine/` 与 `game/` 在 HarmonyOS arm64 与 macOS Headless 宿主机上**共用同一套源码**（`tests/headless/CMakeLists.txt` 与 `entry/src/main/cpp/CMakeLists.txt` 编译同一批 `fvm_engine_core` 源文件）；
- 离线 Python 管线把同仓上游（`FVM-reborn.yyp`/`scripts/`/`sprites/`/`sounds/`/`datafiles/`，同时兼容旧 `third_party/FVM-Reborn/` 布局）编译成 `rawfile/data/` 与 `rawfile/packs/`。

### 1.2 代码与资产规模（本次仓库实测）

| 范围 | 文件数 | 行数（`wc -l` 实测） | 说明 |
| :--- | ---: | ---: | :--- |
| `entry/src/main/cpp/`（`.h/.cpp/.c`） | 72 | 66,358 | 含 `third_party/stb_vorbis.c` 5,720 行；另含 `CMakeLists.txt` 81 行、`SnowCards.*` / `SnowEnemies.*` 与 `types/libfvm_native/{index.d.ts,oh-package.json5}` 61 行 |
| `entry/src/main/ets/` | 5 | 544 | `EntryAbility.ets` 184、`EntryBackupAbility.ets` 15、`pages/Index.ets` 192（TSFN 事件监听 + `toggle_fullscreen` + `onBackPress` 拦截）、`bridge/NativeBridge.ets` 122、`bridge/MemoryBridge.ets` 31 |
| `tools/port_pipeline/` | 4 | 2,102 | `extract_tables.py` 706、`pack_atlases.py` 575、`convert_audio.py` 284、`verify_assets.py` 537 |
| `tests/headless/` | 2 | 4,763 | `test_battle_core.cpp` 4,699（**19 套件 / 3810 断言**）+ `CMakeLists.txt` 64（双路径 `FVM_UPSTREAM_DATAFILES_DIR`） |
| `scripts/` 鸿蒙脚本 | 3 | 278 | `build_and_deploy.sh` 163（签名临时交换 + 自动恢复 + 白名单部署）、`rebuild_assets.sh` 72（全量/--verify-only/--data-only）、`sync_upstream.sh` 43（fetch/merge/重建/回归） |
| `docs/ARCHITECTURE_BLUEPRINT.md` | 1 | 125 | Phase 0–2 历史架构宪法（保留不改） |
| 三份同步基线文档 | 3 | 同步更新 | `PROJECT_CONTEXT_OVERVIEW.md`、`UPSTREAM_TO_CPP_PORTING_REFERENCE.md`、`PORTING_GAP_AND_ROADMAP.md`（另 `ARCHITECTURE_BLUEPRINT.md` 125 保留不改） |

> 统计口径说明：Stage 10 实测当前 C++/ETS/工具/测试四块合计 **73,767 行**（66,358 + 544 + 2,102 + 4,763），叠加 3 个鸿蒙脚本 278 行后共 **74,045 行**（不含文档与构建产物）。关键模块规模：`SnowCards.*`（474 行）、`SnowEnemies.*`（2,638 行）、`FvmGameApp.h/.cpp`（385 + 5,164 行）、`TownPanelsUI.h/.cpp`（289 + 3,819 行）、`ProgressionSystem.h/.cpp`（541 + 3,564 行）、`BattlePlayerSystem.h/.cpp`（196 + 1,913 行）、`OhosGamePerformance.*`、`OhosAppHost.*`（164 + 700 行）。
>
> 资产侧：`rawfile/data/` 共 12 张顶层 JSON + **310 个关卡 JSON**；`rawfile/packs/` 共 **16 个 `.fvmpak`**，合计 **389,219,870 字节（约 371.2 MiB）**，其中 `audio.fvmpak` 49,784,011 字节（81 条目）、15 个 `tg_*.fvmpak` 合计 **339,435,859 字节 / 308 页 / 108 非方页**（**323.7 MiB**）。

### 1.3 同根同源 Fork 仓库结构（Stage 10 起）

- **根目录 `/Users/suixin/DevEcoStudioProjects/FVM` 即 Git 仓库根**：已继承上游完整历史（父提交 `18269af89857547806b8da63a8edece44a2e1eb0` / `v3.2.0`），分支 `main`；`upstream` 指向 `https://github.com/Spring-SG/FVM-Reborn.git`，`origin` 指向 `git@github.com:Suixin04/FVM-Reborn-Harmony.git`。`third_party/` 已排空删除。
- 上游 GameMaker 工程（`FVM-reborn.yyp`、`objects/`、`sprites/`、`sounds/`、`datafiles/`、`scripts/`、`tools/`、`options/`、`rooms/`、`shaders/`、`extensions/`、`fonts/`、`FvmNativeSupport/`、`LICENSE`、`CC_BY-NC-SA.txt` 等）与鸿蒙工程（`entry/`、`AppScope/`、`tools/port_pipeline/`、`tests/headless/`）同根共存；上游原版说明归档至 `docs/UPSTREAM_README.md`。
- 离线生成产物写入 `entry/src/main/resources/rawfile/{data,packs}/`（`.gitignore` 锚定 `/entry/src/main/resources/rawfile/{packs,data,fonts}/` 忽略）；`/third_party/` 仅锚定仓库根，确保 `entry/src/main/cpp/third_party/stb_vorbis.c` 与 `rawfile/memory_optimizer.json` 正常入库。
- 同步上游使用 `./scripts/sync_upstream.sh [branch]`（默认 `develop`）：工作区干净检查 → `git fetch upstream` → `git merge` → `./scripts/rebuild_assets.sh` → CMake Headless 构建与 19 套件回归；离线管线脚本同时保留旧 `third_party/FVM-Reborn` 双路径探测。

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
    B --> D["game/rooms 应用状态机: FvmGameApp / TownPanelsUI"]
    D --> E["game/systems 元游戏与养成: ProgressionSystem / BattlePlayerSystem（主角+18武器+18宝石）"]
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
| `entry/src/main/ets/pages/Index.ets` | 唯一页面；`XComponent({ type: SURFACE, libraryname: 'fvm_native' })` 全屏承载纯净 `Color.Black` 容器，`expandSafeArea` 适配刘海/安全区，`aboutToAppear` 幂等初始化平台并注册 `NativeBridge.registerNativeEventListener`（TSFN 零轮询接收 `import`/`export`/`toggle_fullscreen` 事件，已移除 250ms `setInterval` 轮询）；`onBackPress()` 委托 `NativeBridge.onBackPress()` 拦截系统返回（`Index.ets:31-42`）；`handleToggleFullscreen()`（`Index.ets:44`）在 `try/catch` 保护下读取 `win.getWindowStatus()`，`FULL_SCREEN/MAXIMIZE` 调 `recover()`，否则 `maximize(ENTER_IMMERSIVE)` 失败回退 `setWindowLayoutFullScreen(true)`；`DocumentViewPicker` + `fileIo` + `util.TextDecoder` 完成 PC 存档 JSON 导入/导出。 |
| `entry/src/main/ets/bridge/NativeBridge.ets` | 封装 `libfvm_native.so` 的 `initPlatform/onLifecycle/onDisplayMetrics/setPaused/playTestSfx/getRuntimeStats`、`importSaveJson/exportPcV19SaveJson/pollPendingSavePickerAction`，以及 `registerNativeEventListener/onBackPress`（`:106-121`）；`initialized` 幂等保护。 |
| `entry/src/main/ets/bridge/MemoryBridge.ets` | API 26 `appMemoryOptimizer.evictModuleFilePages(['entry'])`；在 `onBackground` 与 `MEMORY_LEVEL_LOW/CRITICAL` 时触发页缓存回收（配合 `rawfile/memory_optimizer.json`：`evictFilePages: ["libfvm_native.so", "entry.hap"]`）。 |

### 2.3 C++ 平台适配层（`entry/src/main/cpp/platform/`，14 文件）

| 文件 | 关键类/机制与锚点 |
| :--- | :--- |
| `platform/OhosAppHost.h/.cpp` | `OhosAppHost` 单例；Stage 7E `DesiredTargetFps()/ApplyConfiguredFrameRate()` 按 `gameApp_->IsHighFpsInterpEnabled()` 在 120/60Hz 间同步设置 XComponent 与 `OH_DisplaySoloist` 期望帧率（`OhosAppHost.cpp:66-77/164/280`），并在 `StepAndRenderFrame` 每帧设置 `SetRenderAlpha(clamp(accumulatorSec_/kLogicDt,0,1))`（`:600`）、监听 `lastReportedRoom_` 变化上报 `UpdateConfigInfo/UpdateSceneInfo`（`:607`）；`window_inactive` 降为 `{30,60,30}`（`:175`）；`background` 显式 `OH_DisplaySoloist_Stop` + `soloistRunning_=false`，`foreground` 在 `surfaceAlive_ && !soloistRunning_` 时重置 `lastFrameTsNs_=0` 并 `OH_DisplaySoloist_Start` 恢复（`:136-165`）；`SetNativeEventCallback`/`NotifyFirstFrameRendered`/`PushNativeEvent` 实现 `first_frame`/`import`/`export`/`toggle_fullscreen` 事件（`:65-104`），`OnBackPress` 读取 `canConsumeBack_` 并入队 `backPressPending_` 由渲染线程下一帧开头消费（`:106-114`，`:441-565`）；Stage 6B `InitGameAppOnRenderThread` 按设备类型设置 VRAM 预算：`2in1/tablet=560MB`、其余 `480MB`（`:417-420`）；`ExportPcV19SaveJson` 文件兜底优先读取 `saves/active_slot.txt` 对应 `save1..5.json`，缺失回退 `save1.json`（`:209-226`）；`StepAndRenderFrame` 以 `kLogicDt=1/60s` 累加器驱动逻辑（`subSteps<4`），统计快照补填 `quads/vramBytes/asyncDecodedPages`（`OhosAppHost.h:29-36`）；`OnLifecycle` 另处理 `window_active/window_inactive/memory_*/destroy`；跨线程存档桥继续以 `saveBridgeMutex_` 保护导入/导出缓存与旧 `pendingSavePickerAction_` 兼容字段。 |
| `platform/GlesRenderer.h/.cpp` | `GlesRenderer final : IRenderBackend`；EGL/GLES 优先创建 ES 3.2，失败自动回退 ES 3.0（`GlesRenderer.cpp:300-315`）；`kSpriteVS` 以 `flat out int vTexSlot` 读取 `InstanceVertex::extra1[1]`，4 个 FS（`hit_effect` / `hit_effect_2` / `ClipRRectShader` + Normal）声明 `uTex0..uTex7` 与 `sampleBatchTex` 分支采样函数（`:13-227`）；`InitPipelines` 链接后 `glUseProgram` 查询 8 个 sampler uniform 并 `glUniform1i`（`:410-432`）；`FlushBatch` 绑定全部 8 个采样槽（非法槽回退 `whiteTexture_`）并恢复 `GL_TEXTURE0`，VBO 改为精确 `byteLen` 的 `glBufferData(..., GL_STREAM_DRAW)`（`:555-585`）；`EndFrame` 按 `ShaderMode` 累积最多 8 槽纹理、满槽/满 4096 自动 flush，零旋转走 `(1,0)` 快路径（`:586-...`）；`BeginFrame` 非 16:9 外框使用暖曜石清屏色 `(0.045,0.038,0.034,1)`（`:518-...`）；运行时探测 `GL_KHR_texture_compression_astc_ldr`。 |
| `platform/OhosAudioOutput.h/.cpp` | `OhosAudioOutput` 包装 `OHAudio` 渲染器：回调 `MixIntoS16` 喂 `AudioMixer`；优先 `AUDIOSTREAM_LATENCY_MODE_FAST`，失败回退 `NORMAL`（`:42-50`）；48 kHz 立体声 S16LE、`AUDIOSTREAM_USAGE_GAME`（`:37-41, 65`）。 |
| `platform/OhosTextRasterizer.h/.cpp` | `OH_Drawing_Typography` 富文本排版/描边/阴影光栅化，`OH_Drawing_RegisterFontBuffer` 可注册内存字体；默认回退 `HarmonyOS Sans SC` / `HarmonyOS Sans Digit`（`OhosTextRasterizer.cpp:70-77, 105-112`）；`kSupersample = 2.0` 整数倍像素网格超采样（`:19`）；输出 RGBA8888 位图供 `TextAtlasCache` 缓存。 |
| `platform/OhosPlatformServices.h/.cpp` | `OhosFileSystem final : IFileSystem`：`ReadRawFile` 使用 `OH_ResourceManager_OpenRawFile64/ReadRawFile64`，`OpenAssetPack` 通过 `GetRawFileDescriptor64` 零拷贝挂载 + 失败时整包读入内存回退；`OhosDecodeImageRGBA8` 使用 `OH_ImageSourceNative_CreateFromData/CreatePixelmap` 解码 WebP/PNG 为紧致 RGBA8888。 |
| `platform/OhosGamePerformance.h/.cpp` | HMS `GameServiceKit` 动态探测：`dlopen("libgame_performance.z.so")` + `dlsym` 5 个符号，模拟器/缺失库时安全降级（`OhosGamePerformance.cpp:23-55`）。 |
| `platform/NapiEntry.cpp` + `types/libfvm_native/index.d.ts` | N-API 导出原 9 个函数（`initPlatform/onLifecycle/onDisplayMetrics/setPaused/playTestSfx/getRuntimeStats/importSaveJson/exportPcV19SaveJson/pollPendingSavePickerAction`，签名不变）并新增 `registerNativeEventListener`（`napi_create_threadsafe_function` + `napi_call_threadsafe_function(..., napi_tsfn_nonblocking)`，`std::string*` 在 JS 回调/非 `napi_ok` 分支安全释放、重注册释放旧 TSFN；`NapiEntry.cpp:15-35, 194-231` / 声明 `index.d.ts:53`）与 `onBackPress`（`:233-239` / `index.d.ts:55`）；`RuntimeStats` 增补 `quads/vramBytes/asyncDecodedPages`（`NapiEntry.cpp:151-153`、`index.d.ts:7-9`）。 |
| `platform/OhosLog.h` | `FVM_LOGI/W/E` 日志宏（经 `hilog_ndk`）。 |

### 2.4 C++ 引擎核（`entry/src/main/cpp/engine/`，16 文件）

| 文件 | 关键类型/职责与锚点 |
| :--- | :--- |
| `engine/RenderBackend.h` | 冻结渲染 ABI。逻辑分辨率 `kLogicalWidth=1920` / `kLogicalHeight=1080`、`kLogicHz=60`、`kLogicDt=1/60`；网格常量 `kGridOffsetX=695`、`kGridOffsetY=228`、`kGridCellSizeX=107`、`kGridCellSizeY=116`；`ShaderMode{Normal,HitEffect,HitEffect2,ClipRRect}`；`ColorRGBA`、`ViewportTransform`（16:9 letterbox + 逻辑↔表面/片元坐标）、`SpriteDrawCmd`（GameMaker `depth` 语义：越大越先画/越靠后）、`GpuCapabilities`（`astcLdrSupported`、`pboSupported`，第 121–122 行）、纯虚接口 `IRenderBackend`（`BeginFrame/Submit/EndFrame/CreateTextureRGBA8/UpdateTextureRGBA8/DestroyTexture/GetViewport/GetCapabilities/GetLastFrameDrawCalls/GetLastFrameQuadCount`）。 |
| `engine/AssetPack.h/.cpp` | 冻结容器 ABI。`FVMPAK01` 32 字节头（magic/version=1/entryCount/indexOffset/reserved）；索引项 `u16 nameLen, u16 flags, u64 offset, u32 size, u16 width, u16 height, name`；`AssetEntryFlags{Raw=0,WebpAtlas=1,Json=2,OggAudio=3,Astc4x4=4}`；`OpenFile/OpenFileDescriptor/OpenMemory`，所有读取使用 `pread` 保持线程安全（`AssetPack.cpp:76-89`）。 |
| `engine/SpriteAtlasManager.h/.cpp` | 15 个纹理组的懒加载与 LRU 显存管理，默认预算 **360 MB**（`OhosAppHost.cpp:417` 按设备提升至 560/480 MB）；Stage 5A 公开 `PrefetchGroupAsync/PrefetchSpriteAsync/GetAsyncDecodedPageCount/WaitAllAsyncJobs`（`SpriteAtlasManager.h:37-40`）与不透明 `AsyncState`；渲染线程读 WebP 字节并标记 `inFlightPages` 后投递后台（`SpriteAtlasManager.cpp:128-163, 295-339`），OHOS 经 `<ffrt/task.h>` 以 `fvm_atlas_dec` QoS `ffrt_qos_user_initiated` 提交 `ffrt_submit_f`（`:114-163`），宿主机以 2 条 `std::thread` 消费 `pendingJobs` 并在析构 join（`:20-86`）；后台仅碰共享状态，不触 `GroupBundle/groups_/loadedPages_/renderer_`；`BeginFrame` 调 `PumpAsyncUploads(3)`（`:342-418`），`GetOrLoadPage` 优先消费 ready 结果/等待在途页再同步兜底（`:420-484`）；**Stage 6B 防抖动修复**：`EvictToBudget`（`:487`）同时钉住当前帧与紧邻上一帧热页 `lastFrameId + 1 >= currentFrameId_`（`:496`），单帧 28 页热工作集不再在帧首自我驱逐并同步重解码；`ClearGpuCache` 与析构先 `WaitAllAsyncJobs` 并清空 ready 队列（`:512-520`）；`DrawSprite` 按 `trimOffset` + `origin` 精确对位。 |
| `engine/AudioMixer.h/.cpp` | 软件混音器：48 kHz 双声道、`kMaxVoices=32`、`PlaySfx` 按 ID 限流（默认 35 ms）、`PlayBgm` 单 BGM、`PlayProceduralChime` 测试音、`MixIntoS16` 软限幅；Stage 6A 新增 `SetBgmVolume/GetBgmVolume/SetSfxVolume/GetSfxVolume/SetMuted/IsMuted`（`AudioMixer.cpp:97/105/114`）分别对 BGM/SFX 轨增益，保留 `sfxVolumeApplied_` 兼容既有默认混音断言。 |
| `engine/AudioAssetManager.h/.cpp` | 挂载 `packs/audio.fvmpak`，解析 `audio_manifest.json` 的 80 条音轨；首次播放时用 `stb_vorbis_decode_memory` 懒解码 OGG 为 PCM 注入 `AudioMixer`；透传 BGM/SFX 音量与静音接口（Stage 6A）。 |
| `third_party/stb_vorbis.c`（`entry/src/main/cpp/third_party/stb_vorbis.c`，位于 `engine/` 之外） | 单文件公有领域 OGG Vorbis 解码器（5,720 行），以 C 目标静态库编译。 |
| `engine/TextAtlasCache.h/.cpp` | 高 DPI 文本位图 LRU 缓存（`TextStyleSpec` 预设：Default/Title/Button/CardCost/HudDigit/InkOnLight/Body），支持描边、投影、宽度测量与缓存驱逐；`kMaxEntries=640`、公开 `BeginFrame()/GetCachedCount()`、`CachedEntry::lastFrameId` + `currentFrameId_` 同帧钉住保护（`TextAtlasCache.h:109-130`、`TextAtlasCache.cpp:40-117`），`EvictIfNeeded` 仅驱逐非当帧条目且全部被钉住时立即 `break`。 |
| `engine/UnifiedInput.h` | `PointerButton`、`InputEventKind`、`RawInputEvent`、`InputState`（边沿触发移动/点击/滚轮/按键，`BeginFrame` 清边沿）、`UnifiedInputQueue`（互斥队列上限 256，渲染线程 `Drain`）。 |
| `engine/JsonLite.h/.cpp` | 手写无异常 JSON 解析器；跳过 UTF-8 BOM、剥离末尾 NUL（`JsonLite.cpp:15-25`），容忍数组/对象尾随逗号（`:240, 274`），最大嵌套深度 96。 |
| `engine/LevelIntegrity.h` | `LevelIntegrity::ComputeHash`：尾部 `\x00` 剥离、跳过 `0x20/0x09/0x0A/0x0D`、双 32 位混合状态 + 非空白字节计数，输出 16 位小写十六进制；与上游 `scripts/level_integrity/level_integrity.gml`、`tools/gen_level_hashes.py` 逐位一致。 |
| `engine/IFileSystem.h` | `IFileSystem` 抽象（`ReadRawFile`、`OpenAssetPack` → `MountedPack`、`GetWritableDir`）与 `ImageDecodeFn`。 |

### 2.5 冻结战斗核心（`entry/src/main/cpp/game/core/`，13 文件；Stage 1/2 冻结 ABI）

| 文件 | 关键类型/职责与锚点 |
| :--- | :--- |
| `game/core/GameEnums.h` | `CardState{Idle,Attack,Grow,Ready,Sleep,Awake,Relax}`、`AttackType{Producer,Shooter,Defense,Bomb,Support}`、`EnemyState`、`BossState`、`TerrainType`、`CardLayer{Base=0,Main=1,Overlay=2,Floating=3}`、`DamageType{Normal,Lobbed,Pierce,Fire,Ice,Ash,TrueDamage}`、`TargetFeature`、`LevelTimeFeature{Daytime,Night,Fog,Sandstorm}`、`RoomId`、`BattleOutcome`。 |
| `game/core/GameDataTypes.h` | `kMaxCardStars=17`；`CardShapeStats`（17 星数组 + `plantType/featureType/targetCard`，`:25-27`）；`CardDef`（`plusShapeThreshold`、`nocturnalWakeShape`、`skillField`、9 档 `skillValues` 与 `ComputeSkillRatio`，`:37-45`）；`SubWaveConfig`（`minWaveFrames/maxWaveFrames`）、`WaveConfig`（`bossId/boss2Id/boss1HpModify/boss2HpModify`）、`LevelConfig`（`timeLimitSec/minWaveFrames/maxWaveFrames/hpRatio`）、`CardSlotSelection::skill`、`OwnedCardSave::skill`、`SaveData`（`version=1.8` 内部格式 + `maxSkillLevel/eliteUnlocked/pcMeta`）。 |
| `game/core/EntityBase.h/.cpp` | `CardBase`（`EntityBase.h:19-99`，含 `shape/star/skill`、`flameProduce/shapeFeature/drawAlpha`、状态计时器、`OnCreate/OnStep/OnAttack/OnDamaged/OnDestroy/OnDraw`）、`EnemyBase`（护盾/头盔/减速/冰冻/眩晕、`canUseLadder/specialAsh/drawAlpha/drawScaleX`、`OnTakeDamage`）、`BulletBase`、`MapObjectBase`。`EnemyBase::OnStep` 的 `findTarget`（`EntityBase.cpp:209-227`）跳过 `Floating` 层且普通鼠跳过 `dwarf`（仅 `giantType` 啃食）；`OnTakeDamage` 位于 `EntityBase.cpp:269-357`。 |
| `game/core/BattleWorld.h/.cpp` | 确定性 60Hz 战斗仿真：`InitializeLevel`（`BattleWorld.cpp:95-124` 统一归一化冷却并只乘一次 cooldown 技能比）、`Step`（天空火苗→波次→实体→`StepRowGuards`→清理→胜负→槽位冷却）、`Draw`；`RowGuardState/RowGuard`（`BattleWorld.h:47-66`）、`EnableRowGuards`（`.cpp:493`）/`SpawnExtraRowGuard`（`:523`）/`StepRowGuards`（`:984`）/`GetCatLossCount`（`:542`）；`CanPlaceCard`（`BattleWorld.h:93`）、`SpawnCardDirect`（`:95`，含 upgrade 叠种替换、技能缩放、白昼休眠）、`PlaceCardFromSlot`（`.cpp:409`）、`GetEffectiveSlotCost`（`:437`，`plus_card_map` +50 动态加价）、`DestroyCardsInCellByEnemy`（`:560`）；`StepWaveSpawner`（`:887`，`hp_ratio` 提前刷波）；`CheckWinLose`（`:1095`，`kDefeatBoundary = 545`、`mouse_train_1` 例外、猫守卫保护与 `hercules/thor/war_god` 无视、限时判负）；`BattleEventBus` 事件队列上限 64/类。 |
| `game/core/UpstreamCardMeta.h` | 纯头文件只读上游静态表：`kCards[86]`（`:46`）、`kShapes[219]`（`:135`）、`kSkills[86]`（`:357`）；10 项 `plus_card_map` 阈值、7 项白昼休眠形态阈值、86×9 技能数值、按 `plant_type` 映射 `CardLayer`（lilypad→Base / shield_outer→Overlay / coffee→Floating）；`ApplyUpstreamCardMeta`（`:487/:517`）仅被 `DataCatalog.cpp:149` 调用，保留既有 `cardSlotSprite/attackType`。 |
| `game/core/BehaviorRegistry.h` | 零冲突静态工厂注册表：`RegisterCard/RegisterEnemy/RegisterBullet/RegisterMapObject` + 宏 `FVM_REGISTER_CARD/ENEMY/BULLET/MAP_OBJECT`（以 `__LINE__` 生成静态 bool）。未注册 ID 时回退返回基类实例。 |
| `game/core/DataCatalog.h/.cpp` | `LoadAll` 依次加载 `cards/enemies/bosses/maps/level_hashes/info_island`（日志：86 cards / 172 enemies / 43 bosses / 9 maps / 310 hashes）；`ClassifyCardMetadata`（`:48-90`）保留 attackType/legacy featureType；`LoadCards` 末尾调用 `ApplyUpstreamCardMeta(def)`（`:149`）；`PopulateBattleWorld` 注册全部定义；`LoadLevel`（`:321-517`）做哈希校验、网格/波次解析：`min/max_wave_time` 直接按 60Hz 帧数读取（`:375`，不乘 60）、`local_min/local_max_wave_time` 允许 1.0 并以 `>0` 判断、`boss2`/`boss_1_hp_modify`/`boss_2_hp_modify` 独立解析（`:421-426`）且双 BOSS 在同子波生成。 |
| `game/core/SaveManager.h/.cpp` | 手写无异常存档：内部驼峰 `Serialize`/`Deserialize`；上游 PC 蛇形 JSON 识别 `IsUpstreamPcSaveJson`（`:1721`）、v1.4→v1.9 迁移链 `ApplyUpstreamMigrations`（`:776`，`cocoa_island_night→double_water_gun`、`abyss→chocolate_pult(skill=5)`、`cheese_castle→holy_gem`）、导入 `ImportUpstreamPcSave`（`:850`）、通用 `Deserialize`（`:1703`）、v1.9 无损导出 `SerializeUpstreamV19`（`:1744`）、原子写盘 `SaveToFile`/`SaveUpstreamV19ToFile`（写 `.tmp` → `fsync` → 回读比对 → `rename` → 最终回读）。 |
| `game/core/BattleEventBus.h` | 解耦 SFX/VFX 事件：`EmitSfx(name, volume=1)`、`EmitVfx(sprite, x, y, scale=1.6, durationFrames=24)`、`Drain(outSfx, outVfx)`、`Clear()`；无外部依赖，Headless 安全。 |

### 2.6 业务层（`entry/src/main/cpp/game/{cards,enemies,map_objects,systems,rooms}/`）

> 结构说明：蓝图中的 `game/bullets/` 与 `game/bosses/` 目录**实际不存在**；注册子弹与对应卡牌同文件定义，43 个 BOSS 与普通敌人同文件定义。

| 模块 | 文件与规模 | 关键类/职责 |
| :--- | :--- | :--- |
| 卡牌与子弹 | `game/cards/delicious/DeliciousCards.cpp`（21 卡 + 6 子弹，`RegisterDeliciousCardsAndBullets` `:1650`）、`game/cards/volcanic/Phase4CardsA.cpp`（32 卡 + 26 子弹）、`game/cards/undersea/Phase4CardsB.cpp`（31 卡 + 23 子弹）、`game/cards/snow/SnowCards.cpp`（`sea_salt` + `ice_cream_pult` + `obj_icecreampult_bullet`，`RegisterSnowCardsAndBullets` `:450`） | 共 **86 张卡 / 56 个注册子弹**（含雪地 2 卡）。Delicious 21 卡已完成 0/1/2 转贴图与机制（`ice_long_bao` 2 阶火盆点燃、`triple_wine_rack` 3/4/6 弹、`wooden_plate` s2 水格派生、`coke_bomb`/`kettle_bomb` 场地、`fishbone` 车辆特攻等）；`CoffeeGroundsCard`（`Phase4CardsA.cpp:1628-1681`）0/1/2 转按同格/3x3/全屏唤醒且不再清零目标 `frozenTimer`；全部卡由 `UpstreamCardMeta` 驱动形态/技能/叠种/休眠。 |
| 敌人与 BOSS | `game/enemies/delicious/DeliciousEnemies.cpp`（10）、`game/enemies/volcanic/Phase4EnemiesA.cpp`（58 常规 + 9 精修 BOSS #1–#9 + 7 子实体）、`game/enemies/volcanic/Phase4BossesA2.cpp`（9 BOSS #10–#18 + 10 子实体）、`game/enemies/undersea/Phase4EnemiesB.cpp`（75）、`game/enemies/snow/SnowEnemies.cpp`（8 新雪山鼠 + `snow_giant_mouse_grave` + `ice_giant_mouse_ice_spike/barrier/snow_devil` + 3 BOSS `olaf_mouse/ice_giant_mouse/elsa_mouse` + Elsa 技能弹体，`RegisterSnowEnemies` `:2591`） | 共 **172 种敌人（43 BOSS）**，全部无豁免注册。Delicious 7 特征鼠 + 3 神殿 BOSS + 4 子实体（`RegisterDeliciousEnemies`）；**Stage 4 全量合流**：`Phase4EnemiesA`（`RefinedBossBase` `:2968`，注册 `:5442-5513`，`RegisterPhase4EnemiesA` `:5514`）9 精修 BOSS + 7 子实体，末尾改调 `RegisterPhase4BossesA2()`；`Phase4BossesA2`（`BossA2Base` `:311`，`RegisterPhase4BossesA2` `:4903`）9 火山/魔塔/列车 BOSS（60K–200K HP、伤害转发子体、1% maxHp 激光打断、二转双牛/钢鱼刺等）+ 10 子实体；合计 **18 BOSS + 17 子实体**闭环；Phase4EnemiesB 的 19 BOSS 仍保留通用骨架（见差距文档）。 |
| 地图机关与天气 | `game/map_objects/MapHazardSystem.h/.cpp` | 12 类 `MapObjectBase` 注册：`lava, obstacle, wind_tunnel, mouse_hole, abyss, ice_block, seawater, platform, fog, sandstorm, tornado, snowstorm`（`FVM_REGISTER_MAP_OBJECT` `MapHazardSystem.cpp:659`，`RegisterAllMapObjects` `:663`）；`ResetForLevel` 按 9 图 mapId/关卡 id 布置机关与天气，Stage 7B/7C 新增 `EnableSnowstorm/SpawnSnowstorm/StepSnow` 5×5 暴风雪冻结 60s/减速 120s（`MapHazardSystem.cpp:1031/1042/2683`）；`Render` 支持 `renderAlpha`。 |
| 战场主角系统 | `game/systems/BattlePlayerSystem.h/.cpp`（196 + 1,913 行；已接入双 CMake） | `ResetForBattle`（`.cpp:764`）加载主/副/超级武器、每槽至多 3 宝石、玩家时装与被动；`DeployAt`（`:914`）两栖部署（水格自动免费补 `wooden_plate`、`canShovelRemove=false`、`600+副武器护盾+生命宝石 HP`、受击 600 帧后每帧 +1 HP 回血、阵亡 `ForceDefeat`）；`FireMainWeapon`（`:1442`）实现 18 武器（含过火盆 1/2 阶点燃）与 `FireSuperWeapon`（`:1645`）榴弹炮/旋转水枪，`spr_mightygun_bullet` 为上游真实子弹；`ExecuteActiveGem`（`:1068`）实现 6 颗主动宝石；`Render`（`:1724`）绘制 HUD、横幅、特效；Stage 6B 移除自造部署提示文字，开局放置残影/跟手预览/提示精灵统一由 `FvmGameApp::RenderBattle` 绘制。 |
| 元游戏与养成 | `game/systems/ProgressionSystem.h/.cpp`（541 + 3,564 行） | `LoadAll` 加载：**18 武器 / 18 宝石 / 26 时装 / 30 食神谱 / 77 商店商品 / 93 任务 / 图鉴(86 卡 / 69 关 / 125 敌描述)**；Stage 7D 新增 63 条解锁途径 `GetCardUnlockLocation`、情报岛首通奖励 3 处火山遗迹合并映射 `GetInfoIslandLevelRewardLines`、18 宝石数值 `GetGemStatLines`、任务 `ComputeTaskTipMode/ComputeTaskCategoryRedDots`、4399 四叶草/保险费 `Compute4399CraftSuccessRate/Get4399CraftInsuranceFee/Attempt4399CardStarCraft`、120Hz 开关 `IsHighFpsInterpEnabled/SetHighFpsInterpEnabled`；`SetCardSkillLevel`、`EquipWeaponGemAtSlot`/`GetEquippedWeaponGemAtSlot`、`EquipWeapon`；`UnlockAllShowcase` 同步 maxSkillLevel=8/eliteUnlocked/全卡 skill=8；`BuildBattleDeckSlots` 填充 skill 且不再预乘 cooldown；`ApplyLevelVictoryRewards` 保持 `eliteUnlocked`；Stage 6A 新增 `pcMeta` 元数据（昵称/累计时长/铜银金铲 `:2931/:2941`/4 档难度 `:2966`/配置键 `:2980/:3014`）与 6 套自定义卡组 `SaveCustomDeckSlot/LoadCustomDeckSlot/GetCustomDeckSlotName`（`:3021/:3046/:3051`），`kMaxCookbooksPerTier=2`。 |
| 应用状态机与 UI | `game/rooms/FvmGameApp.h/.cpp`（385 + 5,164 行）、`game/rooms/TownPanelsUI.h/.cpp`（289 + 3,819 行） | Stage 7E 新增：雪地全量行为注册 `RegisterSnowCardsAndBullets/RegisterSnowEnemies`（`FvmGameApp.cpp:231` 起）、`InjectSnowyPioneerWaves`（`:896`）5 波先锋 + 雪山 3 BOSS、`StartCampPortRoute` 2 帧防穿透（`:388/1672`）、15 处 `island_notices` 弹窗（`:395/438/472`）、`camp_port_tip_done` 引导提示（`:1953/3768`）、4399 主城 6 建筑热区（`:202` 表 + `TickMenu` `:1839` / `RenderMenu` `:3598` 金色木牌悬停）、`SetRenderAlpha/LerpSnapAxis/SnapshotBattleInterpolation`（`:327/331/353`）亚帧插值、战斗 `mouseY+35`/难度波次副本缩放/美杜莎与冻结叠绘/任务气泡（`:3327`）、`HandleBackNavigation` 改调 `townPanels_.HandleBack()`（`:1479`）；`TownPanelsUI` 7D Stage 6 微瑕、86 卡灰卡解锁提示、情报岛 140 槽/首通奖励、4399 强化台、任务双层红点与 ConfigMenu 120Hz 开关（`TownPanelsUI.h:99/104/105`）；`OhosGamePerformance` 动态 `UpdatePackageInfo/UpdateConfigInfo/UpdateSceneInfo`（`OhosGamePerformance.h:21-23`）。此前 Stage 6B 能力：`Initialize`（`:231`）注册全量行为、加载数据/5 存档槽与扩展菜单回调；Stage 6B 新增 `SwitchSaveSlot`（`:632`）`active_slot.txt` + `save1..5.json`、`StartBattle(bool interactivePlayerPlacement)`（`:1326`）开局自动暂停放置与 `SetPaused` 防提前解暂停红线、`HandleBackNavigation`（`:1479`）逐级返回含确认框、`EnterMenu/Map/TowerCake`（`:1060/:1092/:1120`）回收冷纹理组 `EvictUnusedExcept("maps","player")`；世界地图 9 图按钮 + 关闭/中心镇按钮（`TickWorldMapModal` `:1573`），营地港口精确 1.8 坐标（`TickCampPortModal` `:1672`），1:1 `DrawPlayerInfoHud`（`:3222`）+ 右侧 4 斜排按钮；`TickBattle`（`:2695`）含 60 帧自动拾火 `UpdateFlameAutoCollect`（`:2611`）、四阶铲子回收 `TryExecutePlantOrShovel`（`:2504`）、暂停菜单设置/二次确认；`RenderMenu`（`:3598`）/`RenderReady`（`:3984`）/`RenderBattle`（`:4409`）完成 1:1 原版界面、11 格分页备战室、6 自定义编队、奖励羊皮纸与悬浮 Tooltip、21 槽右侧折行、两阶段胜负结算。`TownPanelsUI`：8 大城镇面板 + Stage 6A 新增 `ConfigMenu`/`EditMenu`/`CreditsMenu`（`SetExtendedMenuCallbacks` `:179`，`TickConfigMenu` `:3170`，`TickEditMenu` `:3492`，`TickCreditsMenu` `:3672`）与 Package/Shop/Craft/Cookbook/Task/InfoIsland/Laboratory 原版贴图修正。 |

### 2.7 静态数据与资源（`entry/src/main/resources/rawfile/`）

#### 12 张顶层 JSON（`rawfile/data/`，v3.2.0 规模）

| 文件 | 条目数 | 内容 |
| :--- | ---: | :--- |
| `cards.json` | 86 卡（219 形态） | 单形态 17 / 双形态 5 / 三形态 64；每形态 6 组 17 星数组（`hp/cost/atk/range/cooldown/cycle`） |
| `enemies.json` | 172 | 普通/精英/BOSS 敌人基础数值、护盾、速度、攻击、`ash_proof`、精灵、`feature`（含雪地 8 鼠 + 子实体 + 3 BOSS） |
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
- 15 个 `tg_*.fvmpak`（新增 `tg_pack_snow_mountain.fvmpak`）：共 **308 页 / 108 页非 `2048×2048`** / 合计 **339,435,859 字节**；16 包总计 **389,219,870 字节**。**UV 与显存计算必须读取 `meta.json` 的 `pages[p].w/h`，不得假设固定 2048 方形**。
- 逐包页数、裁剪页数与字节数明细见 [UPSTREAM_TO_CPP_PORTING_REFERENCE.md](UPSTREAM_TO_CPP_PORTING_REFERENCE.md) 第 4.3 节。

#### 其他

- `rawfile/memory_optimizer.json`：`{"evictFilePages": ["libfvm_native.so", "entry.hap"]}`，与 `MemoryBridge.ets` 的 API 26 页缓存回收集成。

### 2.8 离线管线、测试与脚本

| 路径 | 行数 | 职责 |
| :--- | ---: | :--- |
| `tools/port_pipeline/extract_tables.py` | 706 | v3.2.0 生成 12 张 JSON、86 卡/219 形态/86 技能、172 敌/43 BOSS、9 地图/163 节点、310 关与 `manifest`（15 TextureGroup / 80 音频），双路径探测上游源目录。 |
| `tools/port_pipeline/pack_atlases.py` | 575 | 按 `.yyp` 的 15 个 TextureGroup（含 `pack_snow_mountain`）分组；输出 15 个 `tg_*.fvmpak`（308 页 / 108 裁剪页 / 339,435,859 字节）。 |
| `tools/port_pipeline/convert_audio.py` | 284 | 将 80 个上游音频转为 48 kHz 双声道 OGG，生成 81 条目的 `audio.fvmpak`（49,784,011 字节）。 |
| `tools/port_pipeline/verify_assets.py` | 537 | 只读资产一致性校验（57 项 / 0 错误 / 3 警告）：86/172/43/9/18 与 219 形态、310 关逐字节与双哈希、454 `spr_*`/38 音频引用、15 组 manifest、跨表引用、16 个 FVMPAK01 解析。 |
| `tests/headless/test_battle_core.cpp` + `tests/headless/CMakeLists.txt` | 4,699 + 64 | macOS 宿主机 Headless 测试：`-std=c++17 -fno-exceptions -Wall -Wextra`；**19 个套件 / 3810 断言**，新增第 19 套件 `Stage7Snowy4399And120HzParity`（`:4031`，注册 `:4695`）；双 CMake 已接入 `SnowCards.cpp/SnowEnemies.cpp`。 |
| `scripts/build_and_deploy.sh` | 163 | `build/deploy/run/logs`；`build-profile.local.json5` 临时交换与 `trap` 自动恢复；严格模拟器白名单。 |
| `scripts/rebuild_assets.sh` | 72 | 离线资产全量重建 / `--verify-only` / `--data-only`（自动探测 `uv` + Pillow）。 |
| `scripts/sync_upstream.sh` | 43 | 上游分支拉取合并、离线资产重建与 Headless 回归一键联动。 |

### 2.9 Stage 6A/6B 原版界面合流与图集防抖动

- **图集活跃工作集防抖动**：`SpriteAtlasManager::EvictToBudget()` 同时保护当前帧与紧邻上一帧热页（`lastFrameId + 1 >= currentFrameId_`，`SpriteAtlasManager.cpp:496`），仅驱逐 `lastFrameId + 1 < currentFrameId_` 的冷页；`OhosAppHost.cpp:417-420` 按设备设置 560MB（2in1/平板）/480MB（手机）VRAM 预算；`FvmGameApp::EnterMenu/EnterMap/EnterTowerCake` 切回非战斗场景调用 `EvictUnusedExcept("maps","player")` 回收敌鼠冷组。
- **全局菜单与 5 存档槽**：`TownPanelsUI` 新增 `ConfigMenu`（4 页签、BGM/SFX 独立滑条实时联动 `AudioMixer`、操作/画面开关、4 档难度 `spr_option_menu_difficulty`）、`EditMenu`（5 存档槽切换与摘要、`pc_player_name` 预设称号、已拥有玩家时装预览、保存/导入/导出/全图鉴解锁/关闭）、`CreditsMenu`（黑遮罩、上游鸣谢、5 链接按钮）。`FvmGameApp` 以 `saves/active_slot.txt` + `save1..5.json` 持久化 5 槽，切槽/读档同步 `pc_difficulty`、`cfg_show_perf`、`cfg_pause_dim`、`cfg_bgm_vol`、`cfg_sfx_vol`、`cfg_muted`，每帧递增 `pc_player_total_time` 并在切场/开弹窗/存档落盘。
- **主界面/地图/魔塔 1:1 原版化**：`Menu`/`Map` 绘制 `spr_player_info_ui @0.9` + `spr_player_levels @1.3` + 4 行原版文字 + 右侧 4 枚斜排按钮（致谢/全屏/编辑/设置，左中原点 `SpriteBounds`）；`EventEntranceList` 在 Menu/Map `(600,20)` 无底框绘制 `spr_laboratory_icon @0.9`；移除 Menu 沙盒胶囊、Map 3 胶囊与 TowerCake 难度胶囊；Menu 铭牌显示“美味镇”；世界地图仅保留 7 章按钮 + 中心 `spr_world_map_btn @(975,380) @1.8` + `spr_world_map_close_btn @(1580,130) @1.8`；营地港口按 1.8 精确坐标并仅保留 `desert_trip` 航线；TowerCake 在 `hardMode_` 时先弹原版确认框。
- **备战室 1:1 原版化**：背景仅在 `BeginFrame(0,0,0,1)` 后居中绘制一次 `spr_ready_room_bg @(960,540)`；移除返回按钮/解锁调试字/左侧黑框；退出确认框使用 `spr_battle_escape_menu @1.5`；敌鼠预览按 `obj_level_preview` 全屏地图 + 0.7 黑遮罩 + 30/页滚轮翻页；已选卡槽每页 11 格（第 1 页 0..10，第 2 页 10..20，翻页箭头 `±1.8` 镜像）；6 套自定义编队 `spr_deck_select_btn_1..6 @0.45` 全部启用并接 `ProgressionSystem` 存读；右下羊皮纸展示首通/重复奖励，卡片属性改悬浮 Tooltip，右键卡池卡片循环已解锁形态。
- **战斗 1:1 原版化**：`StartBattle(true)` 进入开局暂停放置（`spr_place_player_tip @1.8 @(960,540)`、0.5 alpha `@1.6` 合法格残影、指针跟手预览），`SetPaused/HandleBackNavigation/继续游戏/空格` 均受 `awaitingInitialPlayerPlacement_` 保护；默认 `StartBattle()` 不改变既有 17 套单测。`autoCollectFlame_` 默认开启，火苗落地满 60 帧自动飞入拾取，指针划过立即拾取；左上 `(12,25)` 轻量“加速:关/开（shift）”切换 1x/2x，右上仅保留 `spr_common_button @0.55` “菜单”；支持 1..21 槽（前 14 水平，第 15..21 右下折行 `y=90+(i-13)*118` + `spr_slot_corner/right`）；四阶铲子按 `GetShovelSpriteName` 绘制并按 `GetShovelFlameRecoveryRatio` 返还 `floor(基础火苗×比例)`；放置预览仅保留合法格 0.5 alpha 地面残影 + 1.8 跟手卡图；暂停菜单 `spr_pause_menu @1.5` + 退出/重开二次确认 + 设置直达 ConfigMenu；胜负结算改为两阶段（21 帧 `spr_win/lose @1.8` 停帧 20，胜利第二阶段左右双栏统计/奖励）。
- **全屏切换与测试**：`Index.ets` 新增 `'toggle_fullscreen'` 分支与 `handleToggleFullscreen()`（`window.getLastWindow` → `getWindowStatus` → `recover/maximize(ENTER_IMMERSIVE)` 回退 `setWindowLayoutFullScreen`）；第 18 套件 `Stage6UpstreamUiAndMenusParity`（`test_battle_core.cpp:3519`）覆盖三菜单/4 档难度/返回关闭、5 存档槽、6 自定义编队、`StartBattle(true)` 放置门禁与暂停红线、60 帧自动拾火、铜/银/金铲回收与图集上一帧钉住回归。

### 2.10 Stage 7A–7E（上游 v3.2.0 第 9 章 + 4399 场景融合 + 120Hz 亚帧插值）

- **7A 上游与资产**：上游 `third_party/FVM-Reborn` 同步至 `18269af89` / `v3.2.0`；`.yyp` 3007 资源（2040 精灵 / 636 对象 / 223 脚本 / 80 音频）；`cards.json` 86 卡/219 形态，`enemies.json` 172 敌，`bosses.json` 43 BOSS，`maps.json` 9 地图/163 节点（新增 `thunder_snowy` 6 节点），`level_data` 310 关（新增 `snow/*.json` 10 关），`info_island.json` 86/69/125；`packs` 16 包（15 `tg_*` + `audio`，308 页/108 裁剪/389,219,870 字节；`audio.fvmpak` 81 条目/49,784,011 字节）。`UpstreamCardMeta.h` 更新为 86/219/86，全部关卡哈希零变动。
- **7B/7C 雪地全量行为**：`game/cards/snow/SnowCards.cpp` 实现 `sea_salt`（5×5 解冻解石化 + 海盐护盾持续免疫，表在 `EntityBase.cpp:32-56`）与 `ice_cream_pult`（首发大雪糕 2× 直击+同排 100% 溅射+冰冻/减速）；`game/enemies/snow/SnowEnemies.cpp` 实现 8 常规雪鼠、3 BOSS（`olaf_mouse` 50K / `ice_giant_mouse` 80K / `elsa_mouse` 100K 全程 `TargetFeature::Air`）与全部子实体；`BattleWorld::CanPlaceCard` 对钻石/棺材/墓碑/冰刺占格阻断普通卡但放行 Floating `sea_salt`；`MapHazardSystem` 新增 `snowstorm` 地图对象、`EnableSnowstorm` 周期事件与 5×5 冻结；双 CMake 已接入 `SnowCards.cpp`/`SnowEnemies.cpp`（`entry/src/main/cpp/CMakeLists.txt:29/33`、`tests/headless/CMakeLists.txt:28/32`）。
- **7D UI 表与 4399 材料**：`ProgressionSystem` 63 条解锁表 + 回退 `"商店购买"`；情报岛首通奖励 7 行格式与 3 处火山遗迹映射（`kernel_waterfall→hazelnut_waterfall`、`grape_jungle→blueberry_jungle`、`milkshake_base→sundae_base`）；18 宝石 `GetGemStatLines` 全字段/单位/武器联动；任务 `task_viewed:*`、提示模式、分类红点；4399 合成屋成功率 `base × {1.0,1.2,1.4,1.8,2.0}`、保险 `max(100, 金币费/10)`、6 星掉星/保级；`TownPanelsUI::HandleBack()` 分层关闭、86 卡全灰卡悬停解锁、4×35=140 情报岛槽、`ConfigMenu` 120Hz 开关与独立回调；`OhosGamePerformance` 全部新增符号 `dlsym` 可选解析。
- **7E 合流与联动**：`FvmGameApp::Initialize` 同时调用 `RegisterSnowCardsAndBullets()`/`RegisterSnowEnemies()`（移除测试白名单）；港口 `spr_camp_port_snowymountain_btn @(720,250) @1.8` 在角色 ≥20 或沙盒时解锁 `thunder_snowy`，点击走 2 帧倒计时再 `SelectMap+EnterMap`；`EnterReadyRoom` 检测空波次时内存注入 5 波雪地先锋（8 种新鼠 + 5 波 BOSS：`olaf_mouse`/`ice_giant_mouse`/`elsa_mouse`）不修改 rawfile；`StartBattle` 对 `thunder_snowy` 启用 `EnableSnowstorm(5.0f/12.0f)` 并将难度缩放作用于关卡副本（0→×0.8，3→×1.2，不污染原始配置）；`PrefetchActiveLevelAssets` 对雪地预热 `pack_snow_mountain`；`RenderBattle` 新增 `isMedusaStatue` 替换绘 `spr_medusa_statue @1.8` 与 `isFrozen` 叠加 `spr_mouse_frozen @(x,y+95) @1.8`、全实体 `lerpSnap >160px` 亚帧插值；`DrawTownBottomDock` 任务气泡 `spr_task_tip @1.6`；`RenderTowerCake` 强制 `tower_cake_35_3` 显示 `"35-3"`；`DrawPlayerInfoHud` 版本号 `v3.2.0`；`OhosAppHost` 按开关在 120/60Hz 间切换预期帧率、设置 `SetRenderAlpha`、在初始化/开关/房间切换时调用 `UpdateConfigInfo/UpdateSceneInfo`。
- **第 19 套件**：`Stage7Snowy4399And120HzParity`（`tests/headless/test_battle_core.cpp:4031`，`main` 注册 `:4695`）覆盖 86/172/43/9/310 无豁免注册、港口 2 帧延迟进雪山与先锋波次、`sea_salt` 解冻解石化/护盾持续免疫、`ice_cream_pult` 首发大雪糕双倍+溅射+冰冻、雪地 3 BOSS（Elsa 全程空中）与 `snowstorm`、炸弹对 BOSS 零灰烬、巧克力面包+瓜皮阻挡滑板/滑雪鼠翻越、四类占格实体阻挡普通卡放行 `sea_salt`、`HandleBack()` 购买确认/卡片子窗分层关闭、4399 倍率与保级保险、6 建筑点击进入魔塔/各面板、120Hz 开关回调、`SetRenderAlpha(0.5f)` 中点插值与 `>160px` snap、难度副本 HP 缩放不累乘。

### 2.11 Stage 8–10（元数据/多语言/分层图标、全局排版精修、同根同源 Fork 与发布脚本）

- **Stage 8 元数据与资源**：`AppScope/app.json5` 对齐 `v3.2.0`：`vendor="FVM-Reborn"`、`versionCode=3020000`、`versionName="3.2.0.0"`、`buildVersion="3.2.0"`，`bundleName="com.suixin.fvm"` 不变；`oh-package.json5` / `entry/oh-package.json5` / `libfvm_native/oh-package.json5` 版本统一 `3.2.0` 并补齐 GPL-3.0 与作者信息；`OhosAppHost.cpp:138` 的 `gamePerf_.Initialize` 版本参数改为 `"3.2.0.0"`；新增 `AppScope/resources/{zh_CN,en_US}/element/string.json` 与 `entry/src/main/resources/{zh_CN,en_US}/element/string.json`，三语键集合一致；启动背景色统一 `#14100C`；确定性生成暖金放射光芒 `background.png`（1024×1024 全不透明）与上游主标题 `foreground.png`（760×272 居中，安全边距 ≥132px）同步到 `AppScope`/`entry` 双路，`startIcon.png` 256×256 圆角合成。
- **Stage 9 全局文字精修**：`TextAtlasCache` 新增 `TextStyleSpec::CleanInk`、修正 `InkOnLight` 为无描边，并新增 `DrawTextAligned` 任意锚点对齐；`FvmGameApp.cpp` / `TownPanelsUI.cpp` 完成 12 项精修：任务气泡避开备战室并改深蓝 CleanInk、4399 主城 6 建筑热区扩展 + 左侧城堡兜底、ConfigMenu 动画激活态 CleanInk、背包/合成屋/商城金币右对齐居中以消除撞 `"G"`、去除卡砖 `1/2转` 自造胶囊、魔塔层数信息限宽 `150px`、背包左栏紧凑化 + 宝石数值卡底边 `y<=928`、合成屋属性对比移入顶部横梁 + 四叶草按钮图标/文字分离 + 实时成功率 `%.1f%%` 与保级保险提示、商城购买确认去缩略图防叠字 + 商品格对比度提升、实验室 `spr_stage_item`/`spr_stage_detail` 原点上左精确入框、EditMenu 输入胶囊 `x=732..1388 / centerY=357.5` CleanInk 双向对齐、备战室地图衬底与雷雪探险关卡真名铭牌、战斗 `F3` 性能条 MeasureText 单行自适应 + 波次名上移 `py-52` + BOSS 名牌/血条高对比居中。
- **Stage 10 Fork 与发布工程**：同根同源仓库晋升（保留 `18269af89` 完整历史与 `.git/info/attributes` 的 `scripts/skill_init/skill_init.gml -text`）；`.gitignore` 合并上游 Windows/Mac/GameMaker 与鸿蒙规则（锚定 `/third_party/`）；离线管线 `extract_tables.py`/`pack_atlases.py`/`convert_audio.py`/`verify_assets.py` 与 `tests/headless/CMakeLists.txt` 双路径探测；新增 `scripts/rebuild_assets.sh` 与 `scripts/sync_upstream.sh`；`build-profile.json5` 公开脱敏模板 + `build-profile.local.json5` 忽略入库，`scripts/build_and_deploy.sh` 构建前临时交换并幂等 `trap` 恢复；根 `README.md` 开源主文档与 `docs/UPSTREAM_README.md` 归档落地。

---

## 3. 核心运行链路与房间/面板流转

### 3.1 渲染线程、逻辑步长与输入队列

1. **平台初始化**：`EntryAbility.onCreate` 或 `Index.aboutToAppear` → `NativeBridge.initPlatform` → `NapiEntry::NapiInitPlatform` → `OhosAppHost::InitPlatform`：保存 `NativeResourceManager`/`filesDir`/`cacheDir`/`deviceType`，初始化 HMS 性能探测与 `OhosAudioOutput::Start()`；`fvm_engine_core` 在 OHOS 分支定义 `FVM_PLATFORM_OHOS=1` 并链接 `hilog_ndk.z`/`ffrt.z`，核心日志统一走 `hilog`。
2. **渲染线程与 120Hz 生命周期**：`XComponent` surface 创建后 `OH_DisplaySoloist_Create(true)` 并通过 `ApplyExpectedFrameRate(60,120,120)` 同步设置 XComponent/Soloist 期望帧率（`OhosAppHost.cpp:238-273`）；`background` 显式 `Stop`、`foreground` 重置时间戳并重新 `Start`，`window_inactive` 降为 `{30,60,30}`、`window_active` 恢复 `{60,120,120}`（`:136-165`）。每次 `OnSoloistFrameCB` 进入 `StepAndRenderFrame`（`:441-565`）：开头消费 `backPressPending_` → `gameApp_->HandleBackNavigation()` 并同步 `canConsumeBack_`；处理 GL 初始化/缩放、待导入存档与低内存标志；`ProcessInputEvents` 将输入按 `ViewportTransform::SurfaceToLogical` 转为 1920×1080 逻辑坐标。
3. **固定 1/60s 逻辑步长**：`accumulatorSec_ += dtSec`，`subSteps < 4` 限制追赶；仅首个子步传递边沿。渲染每帧调用 `gameApp_->Render()`（`FvmGameApp.cpp:3106`）：`sprites_->BeginFrame()` 递增 `currentFrameId_` 并 `PumpAsyncUploads(3)` 消费 FFRT/线程异步解码页，`text_->BeginFrame()` 递增同帧钉住代次 → 场景收集 `SpriteDrawCmd` → `renderer_->EndFrame()` 按 depth 排序、8 槽纹理合批（`GlesRenderer.cpp:586`）并精确字节上传 VBO；首帧渲染完成后经 `NotifyFirstFrameRendered` 推送 `"first_frame"`，若监听器晚注册则在 `SetNativeEventCallback` 立即补推。
4. **输入与战术暂停**：`InputState` 每帧清边沿；键码 `2050` 在 `RoomId::Battle` 切换暂停，键码 `2092`（F3）任意场景切换性能徽标；`TickBattle`（`FvmGameApp.cpp:2293`）按顺序处理结算点击/空格/R、暂停菜单与二次确认、开局放置门禁、键盘快捷键/右键取消、指针放置/铲除与 HUD；`awaitingInitialPlayerPlacement_` 期间 `SetPaused`/暂停菜单/`HandleBackNavigation`/空格均被锁定为暂停，直至玩家点击合法格部署主角并自动解暂停；`speedMultiplier_` 通过 `Shift`（2047/2048）或左上角轻量速度文字在 1x/2x 间切换；主角部署状态由 `wasPlayerDeployed_` 跟踪并在 false→true 时 Toast `★ 主角已上阵！`。`BattleWorld::PlaceCardFromSlot`（`BattleWorld.cpp:409-435`）不检查暂停，保留上游“暂停中仍可放置/铲除”规则。
5. **事件与返回键**：`OhosAppHost` 以 `SetNativeEventCallback` 接收 `first_frame/import/export/toggle_fullscreen` 推送；`NapiEntry` 用 TSFN 非阻塞投递到 ArkTS；`Index.onBackPress()` → `OhosAppHost::OnBackPress()` 读取 `canConsumeBack_`，为 true 则置 `backPressPending_` 并在渲染线程下一帧执行 `HandleBackNavigation()`（`FvmGameApp.cpp:1150`：城镇弹窗→预览/港口/世界地图/塔确认/Ready 退出确认→战斗暂停/结算→Ready 退 Map→Map/TowerCake 退 Menu→顶层返回 false）。
5. **速度与计时**：战斗速度在 1x/2x 间切换；无独立渲染倍速，仅多次执行确定性逻辑步。`BattleWorld` 内固定 `battleTick_` 驱动天空火苗（白天每 12s 生成 25 火苗）、波次倒计时/`hp_ratio` 提前刷波与限时判负（`timeLimitFrames_`），`UpdateFlameAutoCollect`（`:2209`）在火苗落地满 60 帧后自动触发飞入拾取；`RenderBattle` 顶部渲染 `MM:SS` 倒计时（剩余 ≤30s 切 `spr_timer_number_urgent`）。

### 3.2 房间流转

```mermaid
flowchart LR
    M["Menu 美味镇: 开始 / 世界地图 / 实验室 / 沙盒解锁"] -->|开始或选图| MAP["Map 9 图世界地图: 163 节点（含雷雪探险）/ 普通与困难 / 营地港口与营地商店"]
    M -->|魔塔入口| TC["TowerCake 魔塔蛋糕: 71 节点 / 142 关 / 5 页每页 15 节点"]
    MAP -->|选择关卡| R["Ready 备战室: 已拥有卡池 / 滚动选卡 / 预设卡组 / 强化入口"]
    TC -->|选择节点并预览| R
    R -->|StartBattle| B["Battle 9x7 实时战斗 + MapHazardSystem + 结算"]
    B -->|退出/重开| MAP
    B -->|魔塔来源返回| TC
    B -->|退出到镇| M
    LAB["TownPanelsUI 8 类城镇面板: Package / Shop / CampShop / Craft / Cookbook / Task / InfoIsland / Laboratory"] -.->|覆盖模态| M
    LAB -.-> MAP
    LAB -.-> R
```

- **Menu（美味镇）**：`EnterMenu`（`FvmGameApp.cpp:772`）切 BGM `mus_town`、`EvictUnusedExcept("maps","player")` 并落盘；点击开始进入 `Map`；右上世界地图铭牌显示“美味镇”，打开 7 章世界地图模态（`spr_world_map_btn @(975,380)` + 原版关闭按钮）；`EventEntranceList` 实验室图标 `(600,20) @0.9` 打开 `TownPanelsUI::Laboratory`；左侧 4 行玩家信息 + 右侧致谢/全屏/编辑/设置 4 枚斜排按钮；底部 Dock 打开 7 大城镇功能；不再提供自造沙盒胶囊。
- **Map（9 图世界地图，163 节点，含 `thunder_snowy` 6 节点）**：`delicious_island` 17、`tower_cake` 71（独立房间入口）、`volcanic_island` 19、`floating_island` 16、`undersea_vortex` 10、`volcanic_ruins` 6、`explore_camp` 8、`thunder_snowy` 6（雷雪探险，含 `camp_shop` 与 5 雪地关）、`desert_trip` 10（仅从 `obj_camp_port_menu` 进入）。顶栏移除返回/难度/沙盒胶囊，保留玩家信息 4 按钮、实验室入口、世界地图入口；底部 `spr_quit_btn` 直接返回 Menu；`EnterMap` 同样回收冷纹理组。`hardMode_` 由 `pc_difficulty>=1` 同步。
- **TowerCake（魔塔蛋糕）**：`towerNodes_` 71 个节点、每节点普通+困难共 142 个关卡文件；每页 15 个节点，5 页（`RenderTowerCake` `FvmGameApp.cpp:3829`）；移除自造难度胶囊，4 档难度来自 ConfigMenu；`hardMode_==true` 点击开始挑战先弹 `spr_battle_escape_menu @1.5` 确认窗（`DrawConfirmDialog` `:3274`），确认后进入 Ready。
- **Ready（备战室）**：`EnterReadyRoom`（`FvmGameApp.cpp:1218`）加载目标关卡（`LoadLevel` + 哈希校验），强制用 `maps.json` 节点 `levelSprite` 覆盖关卡图；`thunder_snowy` 空波次自动内存注入 5 波雪地先锋（`InjectSnowyPioneerWaves` `:896`），并在末尾调用 `PrefetchActiveLevelAssets`（含 `pack_snow_mountain`）异步预热；`LaunchCustomLevel`（`:980`）同样预热后直接 `StartBattle(true)`；`BeginFrame(0,0,0,1)` 后单次居中绘制 `spr_ready_room_bg`；顶部已选卡槽每页 11 格（两页在下标 10 重叠、最多 21 槽）与 `±1.8` 镜像翻页；6 套自定义编队真实存读（`SaveCustomDeckSlot/LoadCustomDeckSlot`）与保存/清空按钮；右下羊皮纸展示首通/重复奖励（金币/经验/技能/材料/等级/卡武宝解锁），卡片属性悬浮 Tooltip，右键卡池卡循环已解锁转职形态；点击底部 `spr_quit_btn` 弹 `spr_battle_escape_menu @1.5` 退出确认。
- **Battle（战斗与结算）**：`StartBattle(bool interactivePlayerPlacement=false)`（`FvmGameApp.cpp:1326`）生成 `CardSlotSelection`，按难度将副本波次 `hpMultiplier` 乘 0.8/1.0/1.2（不污染 `activeLevelCfg_`），`thunder_snowy` 调用 `EnableSnowstorm(5.0f/12.0f)`；`RenderBattle`（`:4409`）以 `SetRenderAlpha`/`LerpSnapAxis` 对敌/弹/守卫/火苗做亚帧插值且 `>160px` 瞬移直接 snap；种卡/放主角落格统一 `mouseY+35`；真实 UI 入口（Ready 开场动画结束、`LaunchCustomLevel`、暂停/失败重开）传 `true`：初始化后 `awaitingInitialPlayerPlacement_=true`、`SetDeployArmed(true)`、`battle_.SetPaused(true)`，居中 `spr_place_player_tip @1.8` + 合法格 0.5 alpha 主角残影 + 指针跟手预览；点击合法格 `DeployAt` 后立即清门禁并解暂停。`TickBattle`（`:2293`）、`RenderBattle`（`:3894`）实现 60 帧延迟自动拾火、四阶铲子比例返还、1..21 槽右侧折行、无十字/格底的 0.5 alpha 预览 + 1.8 跟手卡、暂停菜单 `spr_pause_menu @1.5`（退出/重开二次确认、设置直达 ConfigMenu）、两阶段胜负结算（21 帧停帧 20 -> 左右双栏统计/奖励）；结算 `HandleBattleSettlementIfNeeded`（`:2662`）传入真实 `GetFlame/GetCatLossCount/GetCardLossCount/HasUsedWeaponsOrGems`。
- **存档**：`rawfile` 只读；运行时读写 `filesDir/saves/save1..save5.json` + `active_slot.txt`（`FvmGameApp.cpp:391` 起），经 `SaveManager` 原子写 + 回读校验；5 槽切换 `SwitchSaveSlot`（`:421`）同步难度/性能/暂停滤镜/BGM/SFX/静音配置；切后台 `OnBackground` 自动持久化并在战斗中暂停。PC 存档桥：`FvmGameApp::ImportExternalSaveJson`（`:483`）校验后替换 `saveData_`、`EnsureStarterUnlocks`、同步设置、重建卡池/同步卡组、`PersistSave` 并递增 `saveRevision_`；`ExportSaveUpstreamV19Json`（`:502`）输出上游 v1.9 JSON；`NativeBridge` 在 `aboutToAppear` 注册 TSFN 监听 `import/export/toggle_fullscreen` 事件，`OhosAppHost::ExportPcV19SaveJson` 文件兜底优先读取活跃槽。

### 3.3 `TownPanelsUI` 8 大城镇面板 + 3 个原版全局菜单

| 面板 | 枚举 | 功能 |
| :--- | :--- | :--- |
| 背包 | `TownPanelKind::Package` | 原版贴图化 + v3.2.0：展示目录全部 86 卡（未拥有置灰，悬停/点击提示 `"解锁方式：<关卡或商店购买>"`）、卡片点击弹 `spr_pause_menu@1.8` 编辑子菜单、时装走 `spr_card_attire_menu@1.8`；保留 3 武器 3 宝石槽 + 当前星级 18 宝石数值条、玩家档案导入导出、26 时装网格。 |
| 商店 | `TownPanelKind::Shop` | 5 类页签（77 商品）；切换按钮 `spr_shop_change_btn_1/2`、售罄 `spr_sold_out`；购买先弹原版双按钮确认框（含图标/名称/价格）。 |
| 营地商店 | `TownPanelKind::CampShop` | 营地货币购买番外转职；原版 `spr_camp_shop_buy_confirm_menu/btn/close_btn/coin_display` 确认框与 `spr_shop_change_btn_1/2` 切换。 |
| 合成屋 | `TownPanelKind::Craft` | 4399 强化台：移除 3 蓝转职胶囊与技能胶囊，保留三槽图标并留白；新增四叶草 0~4 阶选择条（`spr_craft_material` + 库存/倍率）、实时成功率%、6 星+ `⚠` 掉星风险、`"保级保险"` `spr_option_setting_toggle`、顶部四维 `当前→下一星` 对比与反馈条；按钮走 `Attempt4399CardStarCraft`（`UpgradeCardStar` 4 参保持全成功）；宝石页显示当前 Lv 数值面板。 |
| 食神谱 | `TownPanelKind::Cookbook` | 30 配方、3 档页签，每档 **2 槽**（`kMaxCookbooksPerTier=2`）；`spr_cookbook_equip_btn/cancel_btn@0.9`，移除预览圆角框。 |
| 任务 | `TownPanelKind::Task` | 93 任务，3 分类页签；`spr_task_claim_btn/disabled`、`spr_task_state/spr_task_split`；3 分类按钮右侧原版双层红点（外圈 rgb(104,10,10) r=10 / 内圆 rgb(232,42,34) r=7.5，由 `ComputeTaskCategoryRedDots` 驱动）；点选任务标记 `task_viewed:*`。 |
| 情报岛 | `TownPanelKind::InfoIsland` | 卡牌 86 / 敌人 172（43 BOSS）/ 关卡 69；卡牌与敌人 4×35=140 槽网格；关卡详情展示 `"首通奖励"` 7 行明细（3 处火山遗迹合并映射）；右上 `"编辑"` 弹 `spr_pause_menu@1.8` 调整星/转/技能。 |
| 实验室 | `TownPanelKind::Laboratory` | 3 模板 + 沙箱 JSON 工坊；`spr_stage_item/spr_stage_detail/spr_doctor_shop/spr_my_stages/spr_create_room/spr_search_team` 原版列表/详情/底部图标，移除大黑框。 |
| 设置 | `TownPanelKind::ConfigMenu` | 4 页签（音频/操作/画面/游戏）；BGM/SFX 滑条拖拽实时调 `AudioMixer` 并持久化 `cfg_bgm_vol/cfg_sfx_vol/cfg_muted`；画面页 `(row=2,col=1)@(1160,550)` 新增 `"120Hz 平滑插帧"` 开关（`cfg_high_fps_interp` 缺省 true，独立 `SetHighFpsInterpChangedCallback`，`ConfigChangedFn` 签名不变）；4 档难度 `spr_option_menu_difficulty` + 左右箭头。 |
| 编辑 | `TownPanelKind::EditMenu` | 5 存档槽 `spr_save_slot_btn`（激活高亮 + 摘要 + `SwitchSaveSlotFn`）；点击 `pc_player_name` 预设称号循环；已拥有玩家时装预览切换；底部保存/导入存档/导出备份/全图鉴解锁/关闭。 |
| 致谢 | `TownPanelKind::CreditsMenu` | 无底图黑遮罩 + 标题 + 6 行上游鸣谢 + 5 枚 `spr_common_button` 链接按钮（toast URL）+ 右上/空白/右键/ESC 关闭。 |

> 另有 `FvmGameApp` 自带的 `campPortModal` 与 `worldMapModal` 模态。`TownPanelsUI::Tick` 开头支持 `input.rightPressed` 播放点击音效并关闭当前模态；子菜单打开时右键/ESC 优先关闭子菜单并恢复暂存预览值（`TownPanelsUI.cpp:391-395`）。

---

## 4. 工程红线、构建测试命令与设备隔离铁律

### 4.1 代码红线

1. **全项目 `-fno-exceptions`**：`entry/build-profile.json5`、`tests/headless/CMakeLists.txt` 均启用；`game/` 与 `engine/` 源码**禁止 `throw`/`try`/`catch`**。失败通过返回 `bool`/`nullptr`/`kInvalidEntityId`/错误字符串输出。
2. **冻结 ABI 头文件（未经用户批准不得修改）**：
   - `entry/src/main/cpp/game/core/*.h`：`BattleEventBus.h`、`BattleWorld.h`、`BehaviorRegistry.h`、`DataCatalog.h`、`EntityBase.h`、`GameDataTypes.h`、`GameEnums.h`、`SaveManager.h`
   - `entry/src/main/cpp/engine/AssetPack.h`
   - `entry/src/main/cpp/engine/RenderBackend.h`
3. **扩展方式**：新增卡/敌/弹/机关必须通过 `BehaviorRegistry.h` 宏在独立 `.cpp` 注册，并保留显式链接器锚点函数（如 `RegisterPhase4CardsA()`），禁止改共享中央 `switch`。
4. **无第三方运行时依赖（除已列 NDK 库）**：`engine/` 与 `game/` 仅依赖 C++17 标准库与 `stb_vorbis.c`；平台 API 只出现在 `platform/`。
5. **数据驱动**：所有卡/敌/BOSS/地图/关卡/商店/任务数值来自 `rawfile/data/`，不得硬编码覆盖上游表，除有明确上游依据的运行时逻辑。
6. **保护上游原版文件**：同根同源仓库中的上游业务目录（`FVM-reborn.yyp`、`objects/`、`sprites/`、`sounds/`、`datafiles/`、`options/`、`rooms/`、`fonts/`、`shaders/`、`extensions/`、`FvmNativeSupport/`、原有 `scripts/*` 与 `tools/*`、`LICENSE`、`CC_BY-NC-SA.txt` 等）不得随意修改；离线管线只读它们并写 `rawfile/`，上游升级统一走 `scripts/sync_upstream.sh`。

### 4.2 宿主机 Headless 构建与单测（本次实测）

命令：

```bash
/Applications/DevEco-Studio.app/Contents/sdk/default/openharmony/native/build-tools/cmake/bin/cmake --build /Users/suixin/DevEcoStudioProjects/FVM/tests/build -j 4 \
  && /Users/suixin/DevEcoStudioProjects/FVM/tests/build/fvm_headless_tests
```

本次 2026-12-25 Stage 10 实测输出摘要（Stage 7E 时代口径保持一致）：
- 构建：`[100%] Built target fvm_headless_tests`，退出码 `0`，零编译错误、零编译警告。
- 测试套件：**19 个全部 `[ OK ]`**（含新增 `Stage7Snowy4399And120HzParity`）。
- 汇总：**`3810 checks, 0 failures`**，退出码 **`0`**。
- 第 19 套件覆盖：86/172/43/9/310 无豁免注册、港口 2 帧延迟进 `thunder_snowy` 与 5 波先锋注入（3 BOSS 路由）、`sea_salt` 解冻解石化/护盾持续免疫、`ice_cream_pult` 首发大雪糕双倍直击/溅射/冰冻、雪地 3 BOSS（`elsa_mouse` 全程 Air）与 `snowstorm` 5×5、炸弹对 BOSS 零灰烬、巧克力面包+瓜皮阻挡滑板/滑雪鼠翻越、四类占格阻挡普通卡放行 `sea_salt`、`HandleBack()` 分层关闭（购买确认/卡片子窗）、4399 倍率与 6 星保级保险、美味镇 6 建筑热区、120Hz 开关回调、`SetRenderAlpha(0.5f)` 亚帧中点与 `>160px` snap、难度副本 HP 缩放不累乘；原 18 套件覆盖项保持不变。
- 启动日志确认：`DataCatalog loaded: 86 cards, 172 enemies, 43 bosses, 9 maps, 310 hashes`；`SpriteAtlasManager initialized: 2040 sprites indexed`；`ProgressionSystem loaded: 18 weapons, 18 gems, 26 attires, 30 cookbooks, 77 shop goods, 93 tasks, info(86/69/125)`；`AudioAssetManager ready: 80 tracks indexed`；退出码 `0`。

### 4.3 全量资产一致性只读校验（本次实测）

命令：

```bash
./scripts/rebuild_assets.sh --verify-only   # 等价于 python3 -B tools/port_pipeline/verify_assets.py
```

本次实测输出摘要：
- 汇总：**`校验完成：57 项检查，0 错误，3 警告`**，末尾 `全部通过 ✔`，退出码 **`0`**。
- 3 条警告（均为上游原生遗留、忠实保留）：
  1. `上游星级数组超过 17 项（忠实保留，运行时取前 17 项）：['double_water_pipe/shape2/cost(len=18)', 'ventilation_fan/shape2/cost(len=18)']`
  2. `上游关卡文件引用了 .yyp 中不存在的资产（忠实保留）：['spr_new_level', 'spr_pepper_floating_isle_daytime_hard']`
  3. `任务引用了地图中不存在的关卡（上游未开放内容，忠实保留）：['main_level_44:sugar_space_station', 'flame_save_9:hamburger_king_star', 'perfect_challenge_9:hamburger_king_star', 'hardcore_challenge_9:hamburger_king_star']`
- 检查覆盖：12 张表可解析；各表数量与上游 GML 注册一致；**86/172/43/9/18 冻结规模与 219 个卡牌形态**；敌人/BOSS 无重复；**310 关卡逐字节与双哈希 0 差异**；454 个 `spr_*` 与 38 个 `mus_*/snd_*` 引用全在 `.yyp`；manifest 15 组与 `.yyp` 一致；跨表引用完整；**16 个 FVMPAK01** 解析通过。另行全仓 C++ `spr_*` 字面量扫描：1248 个完整精灵字面量全部命中 manifest（16 个前缀/JSON key 动态串已排除，0 真实缺失）。

### 4.4 HAP 构建与设备隔离记录（Stage 10 仅构建，不操作任何模拟器/设备）

- **HAP 构建命令**：`./scripts/build_and_deploy.sh build`（脚本设置 DevEco SDK/JAVA_HOME/PATH，执行 `ohpm install --all` 与 `hvigorw assembleHap --mode module -p product=default -p buildMode=debug --no-daemon`；存在 `build-profile.local.json5` 时以 `mktemp` 备份脱敏 `build-profile.json5` 并注册 `trap EXIT INT TERM` 临时交换，构建结束/失败/中断自动恢复；无本地配置时回退检测 `entry-default-unsigned.hap` 并提示自动签名）。
- **Stage 7E 实测产物**：`BUILD SUCCESSFUL in 25 s 811 ms`，`entry-default-signed.hap` = **424,202,132 字节（`ls -lh` 405M）**，`entry-default-unsigned.hap` = 424,109,354 字节；`CompileArkTS` 通过（仅既有 ArkTS 2in1 API 与 NDK `--gcc-toolchain` 未使用参数告警）；`libfvm_native.so` 包含 FFRT `fvm_atlas_dec`、`SnowCards/SnowEnemies`、4399/120Hz 插帧、`OhosGamePerformance` 包-配置-场景动态上报。
- **Stage 7E 设备边界**：严格按任务书仅执行 `./scripts/build_and_deploy.sh build`，**未连接、未部署、未启动、未操作任何模拟器或设备**（含 `127.0.0.1:5555`、`127.0.0.1:5557` 及白名单设备）；实机部署与截图验证交由独立 QA 线程。
- **历史 Stage 3B 实机记录（仅历史参考）**：曾在明确授权下于 `127.0.0.1:5555`（`MateBook Pro`，API 26）完成旧版 HAP（399,994,852 字节）安装启动与 60Hz 出帧零 Crash 核验；该记录不代表 Stage 5B 产物已部署。
- **OHOS 构建说明**：`entry/src/main/cpp/CMakeLists.txt` 的 OHOS 分支现为 `fvm_engine_core` 增加 `FVM_PLATFORM_OHOS=1` 并链接 `hilog_ndk.z`/`ffrt.z`，核心 `FVM_LOGI` 与 `SpriteAtlasManager` FFRT 路径完整生效；macOS Headless 构建仍零 OHOS 依赖。
- **模拟器白名单铁律**（`scripts/build_and_deploy.sh` 硬编码校验保持不变）：
  - 脚本默认构建部署白名单：`127.0.0.1:5559`（`Huawei_TripleFold_1`）、`127.0.0.1:5561`（`MateBook Pro_1`）；非 localhost 的 USB/Wi‑Fi 真机允许。
  - 脚本默认禁止：`127.0.0.1:5555`、`127.0.0.1:5557`；禁止连接、安装、启动或 `hdc` 操作任何未授权模拟器/真机。
- **版本控制注意**：根目录即 Git 仓库根（同根同源 Fork，`main` 继承上游 `18269af89`）；`build-profile.local.json5`、`local.properties`、`rawfile/{packs,data,fonts}/`、`build/`、`oh_modules/`、`.hvigor/`、`.idea/` 均被忽略不入库；所有上游原版业务目录保持 `git diff 18269af89 -- ...` 为空。
