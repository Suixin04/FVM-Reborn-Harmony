# HarmonyOS 26 (API 26) 能力摸底 & 《美食大战老鼠：重生》完整移植架构开发大纲

> **目标项目**：`/Users/suixin/DevEcoStudioProjects/FVM`（`com.suixin.fvm`，HarmonyOS `26.0.0`）  
> **参考上游**：[`Spring-SG/FVM-Reborn`](https://github.com/Spring-SG/FVM-Reborn)（GameMaker 引擎，GPL-3.0 / CC BY-NC-SA，完整克隆至 `third_party/FVM-Reborn`）  
> **目标范围**：**全量高性能完整移植**（全 8 张世界地图、301 关卡、84 卡牌含转职升星、161 敌人、40 BOSS、7 房间、养成/图鉴/食神谱/任务/商店/实验室、真机高性能 + 三折叠 + 2in1 PC 多端适配），本架构大纲已针对后期交由 **`/swarm`** 多 Agent 并行实施进行零冲突分片设计。

---

## 一、已拍板的核心策略

1. **性能优先架构（面向真机满血发挥，兼容双模拟器平滑降级）**：
   - 采用 **ArkTS 极薄外壳 + C++17 NDK 原生 2D 引擎**。
   - **渲染后端（`IRenderBackend`）**：首选 **OpenGL ES 3.2（真机满血：Instanced Multi-Texture Batching + 16 纹理槽合批 + PBO 异步上传 + 运行时探测 `GL_KHR_texture_compression_astc_ldr` 硬压缩纹理）**，在模拟器上自动平滑回退至 **OpenGL ES 3.0 + WebP 解码 RGBA8**，同时预留可插拔 `VulkanRenderer` 扩展边界。
   - **并发与性能协同**：接入 `libffrt.z.so`（FFRT 异步纹理与音频解码）+ `OH_DisplaySoloist` 独立渲染线程（60~120Hz 高刷驱动 + 固定 `1/60s` 逻辑步长累加器）+ HMS `GameServiceKit` (`libgame_performance.z.so`，运行时动态探测接入温控/负载上报) + API 26 `appMemoryOptimizer.evictFilePages` 主动释放大资源页缓存。
2. **上游仓库策略**：完整深克隆 `Spring-SG/FVM-Reborn` 至 `.gitignore` 忽略目录 `third_party/FVM-Reborn`，作为只读参考源码与离线资产编译管线输入。
3. **签名与设备隔离**：
   - [build-profile.json5](../build-profile.json5) 已配置自动调试签名。
   - 本地模拟器部署脚本**严格白名单锁定**仅允许操作名称尾部带 `_1` 的 2 台模拟器，**严禁触碰**另外 2 台：
     - 允许：`Huawei_TripleFold_1` → `127.0.0.1:5559`（三折叠 `phone`，arm64，3.8GB RAM）
     - 允许：`MateBook Pro_1` → `127.0.0.1:5561`（PC `2in1`，arm64，3120×2080，3.8GB RAM）
     - 禁止触碰：`Huawei_TripleFold`（`127.0.0.1:5555`）、`MateBook Pro`（`127.0.0.1:5557`）

---

## 二、HarmonyOS 26.0.0 (API 26) 核心 SDK/NDK 能力选型表

| 子系统 | 选定 API / 原生库（已核实于本地 `26.0.0.105` SDK） | 设计要点 |
| :--- | :--- | :--- |
| **渲染载体** | ArkTS `XComponent(SURFACE)` + `libace_ndk.z.so` (`OH_NativeXComponent` / `OH_ArkUI_SurfaceHolder`) | 独立 C++ 渲染线程绑定 `OHNativeWindow*`；折叠态切换与自由窗缩放仅更新 Viewport，不销毁 GL 上下文与常驻纹理。 |
| **图形渲染** | `libEGL.so` + `libGLESv3.so`（真机 ES 3.2 + ASTC，模拟器自动降级 ES 3.0 + RGBA8） | 2D Instanced 精灵合批渲染（单帧 Draw Call `< 25`），完整内置原版 3 个自定义片段着色器：`hit_effect`、`hit_effect_2`、`ClipRRectShader`。 |
| **帧调度** | `libnative_display_soloist.so` (`OH_DisplaySoloist_Create(true)`) + `OH_NativeXComponent_SetExpectedFrameRateRange` | 独立渲染线程按 60~120Hz 同步刷新；逻辑层使用固定 `1/60s` 步长（支持 1x/2x/3x 倍速）严格对齐原版 `option_game_speed=60`。 |
| **低延迟音频** | `libohaudio.so` (`AUDIOSTREAM_LATENCY_MODE_FAST` + `WriteDataCallback`) + `OH_AudioSessionManager` | C++ 软件混音器喂给 OHAudio 低延迟流，承载 77 路原版 BGM（无缝循环/淡出）与 SFX（高频并发限流，复刻 v3.0.0 机制）。 |
| **多模态输入** | `OH_NativeXComponent_RegisterUIInputEventCallback` (`ui_input_event.h`) + `native_key_event.h` + `SetNeedSoftKeyboard` + `@ohos.multimodalInput.pointer` | 统一接管 2in1 鼠标左/右/中键、悬停、滚轮、全键盘快捷键与自定义光标，以及手机/三折叠多指触控与长按悬停模拟；用 `SetNeedSoftKeyboard` 原生替代原版 Win32 IME 屏蔽钩子。 |
| **富文本排版** | `libnative_drawing.so` (`OH_Drawing_Typography` + `OH_Drawing_RegisterFont` + `OH_Drawing_Bitmap`) | 注册原版 7 套 TTF 字体，支持彩色富文本、自动中文换行、描边与阴影并缓存为 GL Text Atlas，**直接替代原版 126 个 Scribble 脚本**。 |
| **大资源与内存** | `librawfile.z.so` (`OpenRawFile64` / `GetRawFileDescriptor64`) + `libimage_source_ndk.z.so` + `libz.so` + `libffrt.z.so` + **API 26 `appMemoryOptimizer.evictFilePages`** | 14 个 TextureGroup 按章打包为 `.fvmpak`，按需异步解码装卸；切章/进后台/低内存回调主动触发 API 26 页缓存回收，将常驻显存压在 `< 220 MB`。 |
| **多形态窗口** | `@ohos.display` (`FoldStatus` 11~23 三折叠全态、`foldDisplayModeChange`) + `@ohos.window` (`setAspectRatio`, `setWindowLimits`, `maximize(ENTER_IMMERSIVE)`, `setTitleAndDockHoverShown`) | 2in1 默认 16:9 自由窗、最大化沉浸；三折叠单/双/三屏无缝保持 `1920×1080` 逻辑视口与坐标逆映射。 |
| **存档与工坊** | `AbilityKit` 沙箱 `filesDir/saves/` + `@kit.CoreFileKit` (`DocumentViewPicker`) + `librcp_c.so` + `libz.so` | 100% 兼容原版 JSON v1.8 存档与写后回读校验，支持导入导出 PC 存档；支持实验室在线工坊下载与安全解压。 |
| **性能观测** | API 26 `OH_WindowManager_FrameMetrics_*` + HMS `GameServiceKit` (`game_performance.h` 动态加载) | 真机开启系统帧指标监控与温控协同，模拟器优雅跳过。 |

---

## 三、`FVM-Reborn` 全量资产盘点与移植边界

- **总计 2,885 项 `.yyp` 资源**：1,962 精灵（14 个 TextureGroup）、608 对象（继承自 `obj_card_parent` / `obj_enemy_parent` / `obj_bullet_parent` 与 `obj_battle` 核心管理器）、210 脚本（126 个 Scribble 排版库 + 84 个业务脚本）、77 音频、12 着色器（仅 3 个游戏自定义 Shader）、7 字体、7 房间、314 数据文件（含 301 个关卡 JSON）。
- **核心实体规模**：84 张卡牌（3 转职形态 × 17 星级）、161 种普通/精英鼠、40 种 BOSS、8 张大地图（美味岛、魔塔蛋糕、火山岛、浮空岛、深海漩涡、火山遗迹、探险营地、沙漠之旅）、18 种武器、28 套时装、食神谱、任务、商店/营地商店、情报岛图鉴、实验室工坊。
- **合规要求**：保留上游 `LICENSE`（GPL-3.0）与 `CC_BY-NC-SA.txt` 声明，明确标注非商用学习交流属性与原版素材版权归属。

---

## 四、零冲突工程目录结构（专为 `/swarm` 并发分片设计）

```text
FVM/
├── docs/ARCHITECTURE_BLUEPRINT.md       # 本文档（Swarm 共享架构宪法）
├── scripts/build_and_deploy.sh          # 安全构建与双模拟器白名单部署脚本（仅限 5559/5561）
├── third_party/FVM-Reborn/              # [.gitignore] 上游只读全量镜像
├── tools/port_pipeline/                 # Phase 1 离线数据与资产编译管线
│   ├── extract_tables.py                # 84卡/161敌/40BOSS/8地图/武器/时装/食谱/任务/图鉴 → JSON
│   ├── pack_atlases.py                  # 1962精灵按14纹理组裁边打包 → .fvmpak (WebP Atlas + Trim表)
│   ├── convert_audio.py                 # 77音频 → 44.1kHz OGG + manifest
│   └── verify_assets.py                 # 全量引用与 level_hashes 完整性校验
├── entry/src/main/
│   ├── resources/rawfile/               # 静态配置、301关卡 JSON、14纹理包、字体、memory_optimizer.json
│   ├── ets/                             # ArkTS 极薄外壳 (EntryAbility / GamePage / Bridges)
│   └── cpp/
│       ├── CMakeLists.txt               # 双目标：OHOS arm64-v8a 动态库 + macOS Headless 仿真库
│       ├── platform/                    # 鸿蒙平台适配层 (XComponent/EGL+GLES3/OHAudio/OH_Drawing/RawFile64/FFRT)
│       ├── engine/                      # 跨平台 2D 引擎核 (IRenderBackend/BatchRenderer/Atlas/AudioMixer/Input/Scene/Save)
│       └── game/
│           ├── core/                    # [Phase 2 冻结ABI] BattleWorld, Grid, WaveSpawner, CardBase, EnemyBase, BulletBase, MapObjectBase, Registry
│           ├── cards/                   # [Swarm 兵团 A 分片] basic/, delicious/, night_water/, volcanic/, floating/, undersea/, camp/, desert/
│           ├── bullets/                 # [Swarm 兵团 A 分片] straight/, lobber/, laser_area/, special/
│           ├── enemies/                 # [Swarm 兵团 B 分片] delicious/, tower/, volcanic/, floating/, undersea/, camp/, desert/
│           ├── bosses/                  # [Swarm 兵团 B 分片] delicious/, tower/, volcanic/, floating/, undersea/, camp/, desert/
│           ├── map_objects/             # [Swarm 兵团 C 分片] 8大地图全部场地机关与天气控制
│           ├── systems/                 # [Swarm 兵团 D 分片] deck, weapon, attire, cookbook, gem, shop, camp_shop, task, info_island, laboratory
│           └── rooms/                   # [Swarm 兵团 D 分片] 7大房间 Scene 与 HUD/UI
└── tests/headless/                      # macOS 宿主机秒级 C++ 战斗仿真与数值 Parity 单测
```

---

## 五、分阶段开发里程碑

- **Phase 0（当前立即执行）：鸿蒙 26 高性能 NDK 基建与双模拟器冒烟闭环**
  - 完成 `entry/build-profile.json5` CMake NDK 接入、`module.json5` 多端窗口与权限配置、ArkTS 薄壳、C++ 平台层（`OH_DisplaySoloist` + GLES 3.2/3.0 自适应 + 3 套自定义 Shader + `OHAudio` FAST 混音器 + `OH_Drawing` 中文光栅化 + 鼠键/触控输入 + `appMemoryOptimizer` + `GameServiceKit` 探测）。
  - 编译签名 HAP，在 `127.0.0.1:5559`（三折叠）和 `127.0.0.1:5561`（MateBook Pro 2in1）实机安装运行，验证 60fps 渲染、自定义 Shader、发声、中文渲染与双端输入全通。
- **Phase 1（与 Phase 0 同步推进）：离线资产与数据编译管线**
  - 等待 `third_party/FVM-Reborn` 克隆完成后，运行全量 Python 管线生成全部 JSON 数据表、301 关卡数据、14 组 `.fvmpak` 压缩纹理图集、77 路 OGG 音频与校验清单，并通过 `verify_assets.py` 0 Error 验收。
- **Phase 2（核心冻结）：2D 引擎核、三大战斗基类与 Headless 仿真底座**
  - 完成跨平台 `engine/` 核心模块、冻结 `game/core/` 全部基类与宏注册表 ABI、打通 macOS 宿主机 Headless 战斗仿真测试套件，使后续移植单元可秒级脱离模拟器自测。
- **Phase 3：美味岛纵向切片闭环（实机可玩验证）**
  - 打通 `init → menu → map → ready → battle` 主链路与美味岛首批关卡/卡牌/老鼠/神殿 3 BOSS，确立标准范式。
- **Phase 4（移交 `/swarm` 并行爆发）：全量内容分片移植**
  - 兵团 A（4 Workers）：84 卡牌全转职技能 + 全弹幕。
  - 兵团 B（5 Workers）：161 敌人 + 40 BOSS 完整行为树与技能。
  - 兵团 C（3 Workers）：8 大地图特殊机关、天气与 301 关全量校验。
  - 兵团 D（3 Workers）：魔塔蛋糕 142 关、养成（升星/转职/宝石/武器/时装）、食神谱、情报岛、商店/营地商店、任务、实验室工坊。
- **Phase 5：真机/双模拟器高性能精调与稳定性压测**
  - 跨 8 章 20 轮切图防 OOM 压测、高密度波次 120Hz 稳帧调优、三折叠无缝形态切换、2in1 完整桌面键鼠交互与 PC 存档互导实测。


---

## 六、Phase 0 + Phase 1 + Phase 2 实测验收基线（Swarm 移交契约）

### 6.1 已验证实机运行基线
- **全量签名 HAP 体积**：`379 MB`（含全部 14 组 293 页裁边 WebP 图集 `305.0 MB` + 77 路 48kHz 立体声 OGG `43.4 MB` + 12 张数据表与 300 关卡 JSON `30 MB`）。
- **双模拟器实机验证（严禁触碰 `5555` / `5557`）**：
  - `Huawei_TripleFold_1`（`127.0.0.1:5559`）：`3184×2232`，**60.2 FPS**，`DrawCalls: 7`，`Mali-G77`（`ES 3.0`, **`ASTC:ON`**, `MaxTex:16384`），`OHAudio FAST`，`HMS GamePerformance Kit` 已激活，`RawFile64` 零拷贝挂载 `FVMPAK01` 探针 `3/3 OK`（78 音频条目、14 卡牌图集页）。
  - `MateBook Pro_1`（`127.0.0.1:5561`）：`2053×1174` 16:9 自由多窗，**60.5 FPS**，`RawFile64` 零拷贝挂载 `3/3 OK`。
- **宿主机 Headless 仿真单测**：`tests/build/fvm_headless_tests` **9 大类 / 318 项断言 0 失败**（`-std=c++17 -fno-exceptions -Wall -Wextra`）。
- **全量资产一致性校验**：`python3 tools/port_pipeline/verify_assets.py` **56 项检查 0 错误**（300 关卡双 32 位哈希与上游 `level_hashes.gml` 零差异）。

### 6.2 Swarm 并行开发必读注意事项（上游边界实测）
1. **实际资产计数修正**：内置关卡 JSON 实为 **300 个**（原目录第 301 个为 0 字节提示文本），时装实为 **26 套**（12 卡 + 14 玩家），武器 **18 件** + 宝石 **18 颗**，食神谱 **30 个**，任务 **93 个**，商店商品 **77 项**。
2. **图集页尺寸非固定 2048 方形**：293 页中有 108 页已紧致裁剪到实际占用尺寸（节省约 636 MB 显存），运行时解码/UV 换算必须读取 `meta.pages[p].w/h`！
3. **上游 JSON 与星级数组兼容**：
   - `level_data/tower/tower-19-2.json` 含尾随逗号，C++ 关卡 JSON 解析器须容忍尾随逗号。
   - `double_water_pipe` 与 `ventilation_fan` 二转 `cost` 数组长度为 18，运行时只取前 17 项 `[0..16]`。
4. **C++ 规范红线**：全项目启用 `-fno-exceptions`，所有 `game/` 源码禁止 `throw/try/catch`；禁止修改已冻结 ABI 头文件（`entry/src/main/cpp/game/core/*.h`、`engine/AssetPack.h`、`engine/RenderBackend.h`）；所有新卡牌/敌人/BOSS/子弹/地图物件通过 `BehaviorRegistry.h` 宏在各自章节目录独立注册。
5. **标准自检命令**：
   - 宿主机秒级单测：`/Applications/DevEco-Studio.app/Contents/sdk/default/openharmony/native/build-tools/cmake/bin/cmake --build tests/build -j 4 && tests/build/fvm_headless_tests`
   - 资产一致性校验：`python3 tools/port_pipeline/verify_assets.py`
   - 构建与白名单双模拟器部署：`./scripts/build_and_deploy.sh run --all-emulators`
