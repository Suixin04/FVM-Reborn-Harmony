# 美食大战老鼠：重生 · HarmonyOS NEXT 原生移植（FVM-Reborn-Harmony）

> **Food vs Mice: Reborn** — 将经典塔防《美食大战老鼠：重生》从 GameMaker Studio 2 / GML 完整重写为 **HarmonyOS NEXT 纯原生 C++17 + OpenGL ES 3.0+** 工程。  
> 游戏内容、数值、关卡与界面 1:1 对齐上游 **`v3.2.0`（`18269af89`）**；应用版本 **`3.2.0.0`**（`versionCode 3020000`），包名 `com.suixin.fvm`。  
> 原版 GameMaker 上游项目说明已归档至 [docs/UPSTREAM_README.md](docs/UPSTREAM_README.md)。更多移植细节见 [项目总览](docs/PROJECT_CONTEXT_OVERVIEW.md)、[上游对照参考](docs/UPSTREAM_TO_CPP_PORTING_REFERENCE.md)、[差距与路线图](docs/PORTING_GAP_AND_ROADMAP.md)。

---

## ✨ 项目简介与上游致谢

本项目是开源项目 [**Spring-SG/FVM-Reborn**](https://github.com/Spring-SG/FVM-Reborn)（《美食大战老鼠：重生》）的 HarmonyOS NEXT 原生移植 Fork。

- **诚挚致谢**：上游项目作者 **Spring曙光** 及全体社区贡献者长期维护的 GML 源码、关卡数据、移植文档与美术资源，是本项目得以忠实还原经典体验的基础。
- **原作致敬**：感谢 4399《美食大战老鼠》原作开发与运营方 **上海欢乐互娱** 创造的经典塔防玩法与一代玩家的共同回忆。
- **同根同源**：本仓库直接继承上游 `v3.2.0` 的完整 Git 历史（根提交链与 `18269af89` 一致），上游的 `FVM-reborn.yyp`、`objects/`、`sprites/`、`sounds/`、`datafiles/`、`scripts/`、`tools/` 等均保留在仓库根目录；鸿蒙原生工程位于 `entry/`、`AppScope/`、`tools/port_pipeline/`、`tests/headless/` 与 `scripts/`。

### 开源协议与素材声明

| 内容 | 协议 / 权利归属 | 说明 |
| :--- | :--- | :--- |
| HarmonyOS 原生移植代码、离线管线与文档 | **GPL-3.0**（见 [LICENSE](LICENSE)） | 衍生分发须提供源码、保留版权声明、标注修改，并以 GPL-3.0 发布 |
| 上游自制贴图、UI 素材与文案 | **CC BY-NC-SA 4.0**（见 [CC_BY-NC-SA.txt](CC_BY-NC-SA.txt)） | 须署名、**禁止商用**、相同方式共享 |
| 4399《美食大战老鼠》原版美术、音频、商标与玩法素材 | 归原权利人所有 | 仅用于非商业性的学习、研究与经典体验保存；本项目不提供任何商业授权 |

> 本项目为社区非商业用爱发电项目，与 4399 / 上海欢乐互娱无隶属或授权关系。若权利人认为内容不当，请联系移除。

---

## 🏗️ 相对上游的核心架构改变（What Changed）

### 1. 引擎彻底原生重写
- **从 GameMaker Studio 2 / GML 到纯原生 C++17**：全部战斗逻辑、UI 布局、动画状态机与存档系统均以确定性 60Hz C++17 重写，编译选项 `-std=c++17 -fno-exceptions -Wall -Wextra`。
- **零 WebView、零商业引擎黑盒**：渲染走 **OpenGL ES 3.0+**（8 槽多纹理实例化合批），音频走 **OHAudio** 48kHz 低时延混音，文字走 **OH_Drawing / HarmonyOS Sans** 光栅化，生命周期与窗口管理完全基于 HarmonyOS NDK。
- **双端同源**：`entry/src/main/cpp/` 同一套核心源码同时编译为 HarmonyOS `libfvm_native.so` 与 macOS 宿主机 Headless 测试可执行文件，27 个套件 / 12,522 项断言保护经典行为不回归。

### 2. `FVMPAK01` 离线资产编译管线
- 从同仓上游 `.yyp` / `.gml` / `sprites/` / `sounds/` / `datafiles/` 自动抽取：
  - **12 张顶层 JSON 数据表**与 **310 个关卡 JSON**（逐字节复制，保留末尾 NUL 与双 32 位完整性哈希）；
  - **15 组 WebP 纹理图集**（2,040 精灵 / 308 页 / 108 非方页，MaxRects 紧致装箱）；
  - **48kHz 立体声 OGG Vorbis 音频包**（80 条音轨 + `audio_manifest.json`）。
- 统一封装为带索引的 `FVMPAK01` 容器（`entry/src/main/resources/rawfile/{data,packs}/`），支持 `mmap`/`pread` 线程安全读取与按需异步解码。
- 管线脚本保留双路径探测：既支持同根同源仓库布局（上游就在仓库根），也兼容旧的 `third_party/FVM-Reborn/` 子仓布局。

### 3. 内容与经典体验 1:1 对齐至 `v3.2.0`
- **9 大章节 / 163 节点 / 310 关卡**：包含第 9 章「雷雪探险」、`snowstorm` 5×5 暴风雪冻结/减速、5 波雪地先锋与 Olaf / 冰霜巨人 / Elsa 三位雪地首领。
- **86 张卡牌 / 219 转职形态 / 86×9 技能**：含 `sea_salt` 解冻解石化海盐护盾、`ice_cream_pult` 大雪糕溅射冰冻。
- **172 种敌人 / 43 位多阶段 BOSS / 40 类子实体**：无白名单豁免全量注册，完整还原滑板/滑雪/青蛙王子起跳翻越、巨人/魔术抛投小鬼抛物线、罐头鼠落地缓冲等全量多阶段动作帧（零一帧瞬移），含防具抛物线旋转掉落（`ArmorDropVisual`）、倒地渐隐（`DyingEnemyVisual`）、飞碟鼠全场 90% 减伤、雷神 `thor_body` 与蜗牛粘液/岩浆 `2x` 地面移速区。
- **`SpriteAnimSystem` 1,507 精灵状态机与物理动效**：逐帧对齐全部 86 卡/时装/休眠唤醒（`Sleep -> Awake -> Idle`）、172 敌/43 BOSS/子实体与 167 弹体帧段及 `flash_speed`；卡片攻击前摇→精确子帧出弹同步、抛投/追踪弹飞行自转与俯仰、火苗抛物线落地后 60 帧自动拾取。
- **英雄主角 + 18 武器 + 18 宝石**：原版 `1.6x` 缩放与 `(drawX - 10, drawY - 100)` 主武器 `0..7 / 8..13` 帧锁手持渲染（含浮空移动平台 120Hz 插值与震屏零误差同步）、空水格自动免费补木盘、3 武器槽×3 宝石槽、`flame_recover_gem` 左侧自动冷却 HUD 与二段式主动宝石特效。
- **完整元游戏与 100% 确定性合成屋**：魔塔蛋糕 142 关、情报岛（86 卡 / 69 关 / 172 敌展示，支持技能倍率与火苗产量实时预览）、30 道食神谱（碎片解锁槽位）、93 项任务（单局挑战防跨局拼凑）、77 种商城/营地商品、26 套时装、背包卡片/宝石 `0..maxStar / maxShape` 自由回调编辑、猫博士实验室（自动扫描加载上游 `datafiles/laboratory/*.json` 9 关 + 内置模板 + 沙箱工坊，点击进入备战室自由配卡开战），以及严格对齐上游的 **100% 确定性合成屋**（香料 + 四叶草 + 金币 + 星级上限门禁，零随机掉星）。
- **美味镇直点热区、`GuiStack` 三档 UI 动效与 4 档难度**：美味镇 6 大建筑直点热区（悬停暖金高亮 + 名称铭牌）；`GuiStack.gml` 三档 UI 动效（`cfg_ui_anim = 0/1/2`：黑场换房过渡、弹窗缓出滑入/滑出、标签页方向滑动、时装与难度 `DrawSprClippedH` 横向硬裁剪滑动）；4 档难度（`美味级 / 火山级 / 浮空级 / 星际级`）单次结算与未解锁精英段（`!eliteUnlocked`）`elite_wave` 截止获胜；原版 `Tab` 铲子（`Main -> Overlay -> Base -> Floating`）与 21 卡槽全键位改键。
- **全局配置解耦与 PC 存档双向无损互通**：全局 `saves/config.json`（音量、静音、难度、`cfg_ui_anim`、独立卡片/敌人血条开关、22 项快捷键）与 5 角色存档槽 `saves/save0.json..save4.json` 解耦（切槽或清空存档绝不丢失全局设置，Lv.1 原版初始存档含 4 张 0 星卡与 5 卡槽）；支持上游 PC 版 `v1.4 ~ v1.9` 自动迁移导入与标准 `v1.9` 导出备份，经 HarmonyOS `DocumentViewPicker` 选择文件，6 套自定义编队持久化。

---

## 📱 HarmonyOS NEXT 原生特性与性能打磨

- **120Hz 亚帧插值**：`OH_DisplaySoloist` 独立渲染线程 + 60Hz 确定性逻辑累加器解耦；敌人/子弹/守卫/火苗/选卡滚动条做 2D 子帧线性插值，`>160px` 瞬移直接 snap 防拉丝；游戏设置内可一键开关（120Hz / 60Hz 回报帧率自动切换）。
- **8 槽多纹理实例化合批**：8-Slot Multi-Texture Instanced Batching，实战稳态约 **`9 ~ 14 DrawCalls`**。
- **FFRT 异步图集预热与双帧防抖**：`SpriteAtlasManager` 在 OHOS 上经 FFRT 后台解码 WebP 页；`EvictToBudget` 同时钉住当前帧与紧邻上一帧热页，激战帧首不再重复解码抖动。
- **2× Retina 文字与清晰排版**：整数 2× 超采样光栅化（`HarmonyOS Sans SC / Digit`）与 `TextAtlasCache` LRU 缓存；`CleanInk` 无描边深墨样式 + `DrawTextAligned` 任意锚点右对齐/垂直居中，彻底解决浅底糊字、金币撞 `G`、魔塔/背包/实验室/战斗 HUD 溢出问题。
- **OHAudio 混音与 HMS 场景感知**：48kHz BGM/SFX 独立原子增益；`GameServiceKit`（`HMS_GamePerformance`）动态符号可选解析，初始化/开关/房间切换时上报包-配置-场景信息，缺失时优雅降级。
- **多形态设备适配**：Phone / Tablet / 折叠屏动态视口 / 2in1 PC；支持键鼠快捷键 `Tab`（铲子）、`1~0 / Q~Y / A~G`（21 卡槽，支持 22 项自定义改键）、`Z/X/C`、`Shift`、`Space`、`F3`、滚轮、右键取消、系统返回键逐级拦截；暖金放射光芒分层应用图标（`layered_image` = `foreground.png` + `background.png`）与 `startIcon.png`、中/英/简多语言、`#14100C` 启动背景。

---

## 📂 仓库目录结构

```text
FVM/
├── AppScope/                    # 应用级元数据（bundleName=com.suixin.fvm，versionName=3.2.0.0）
│   └── resources/               # 分层图标 foreground/background、中英文字符串
├── entry/                       # HarmonyOS entry 模块（ArkTS 薄壳 + C++ 原生引擎）
│   ├── src/main/cpp/            # C++17 原生实现（engine / game / platform / third_party/stb_vorbis.c）
│   ├── src/main/ets/            # EntryAbility / Index / NativeBridge / MemoryBridge
│   ├── src/main/resources/      # 多语言、颜色、base profile、rawfile（data/packs 由管线生成并忽略入库）
│   └── build/                   # 构建产物（忽略）
├── tests/headless/              # macOS 宿主机 Headless 单测（27 套件 / 12,522 断言）
├── tools/port_pipeline/         # 离线资产管线（extract_tables / pack_atlases / convert_audio / verify_assets）
├── scripts/                     # build_and_deploy.sh / rebuild_assets.sh / sync_upstream.sh + 上游 GML 脚本
├── docs/                        # 移植与架构文档（ARCHITECTURE_BLUEPRINT.md 为 125 行历史宪法）
├── FVM-reborn.yyp / objects/ / sprites/ / sounds/ / datafiles/ / scripts/ / tools/ ...  # 上游 GameMaker 源码与资源（同根同源保留）
├── LICENSE / CC_BY-NC-SA.txt    # GPL-3.0 与 CC BY-NC-SA 4.0
├── build-profile.json5          # 入库的公开脱敏构建模板（signingConfigs: []）
└── build-profile.local.json5    # 可选本地签名配置（已忽略，不入库）
```

---

## 🚀 快速开始

### 环境要求
- DevEco Studio（HarmonyOS SDK API 26 / `26.0.0`，含 NDK arm64-v8a 与 hvigor）
- Python 3 + `pillow`（或用 `uv run --with pillow`）
- `ffmpeg` / `ffprobe`（仅全量重编音频时需要）
- CMake 3.16+（DevEco SDK 自带或系统安装）
- macOS 用于宿主机 Headless 单测

### 1. 还原/重建离线资产
仓库不提交体积较大的 `rawfile/{data,packs}/`，首次检出后运行：

```bash
./scripts/rebuild_assets.sh            # 全量：抽取数据表 → 打包图集 → 转码音频 → 校验
./scripts/rebuild_assets.sh --verify-only   # 仅校验已有产物
./scripts/rebuild_assets.sh --data-only     # 仅重建数据表
```

脚本会自动探测 `uv`（含 `$HOME/.local/bin/uv`）：有 `uv` 时以 `uv run --with pillow` 打包图集；无 `uv` 时回退系统 Python + Pillow 并给出清晰提示。

### 2. 配置签名（二选一）
- **DevEco Studio**：打开项目 → `File > Project Structure > Signing Configs` 登录华为账号并勾选 **Automatically generate signature**。
- **本地配置文件（推荐贡献者）**：将你的签名配置写入 `build-profile.local.json5`（已加入 `.gitignore`，不会入库），格式与 `build-profile.json5` 相同但包含 `app.signingConfigs` 与 `products[0].signingConfig`。`scripts/build_and_deploy.sh build` 会在构建前临时替换并注册 `trap`，无论成功、失败或中断都自动恢复公开脱敏版 `build-profile.json5`。

### 3. 构建签名 HAP
```bash
./scripts/build_and_deploy.sh build
```
- 签名产物：`entry/build/default/outputs/default/entry-default-signed.hap`
- 若未配置 `build-profile.local.json5` 且未开启自动签名，脚本会回退检测 `entry-default-unsigned.hap` 并提示配置方式。
- 设备安装/运行仅允许脚本内置白名单 `127.0.0.1:5559` / `127.0.0.1:5561` 或非 localhost USB 真机；`5555` / `5557` 被严格禁止。

### 4. 宿主机无头测试
首次运行前请先执行第 1 步生成离线资产（若系统 `PATH` 已安装 `cmake`，可直接用 `cmake` 替代下方 DevEco Studio 内置路径）：

```bash
/Applications/DevEco-Studio.app/Contents/sdk/default/openharmony/native/build-tools/cmake/bin/cmake -S tests/headless -B tests/build
/Applications/DevEco-Studio.app/Contents/sdk/default/openharmony/native/build-tools/cmake/bin/cmake --build tests/build -j 4
./tests/build/fvm_headless_tests
```
当前基线：**27 套件 / 12,522 项断言全部通过**，`-std=c++17 -fno-exceptions -Wall -Wextra` 零警告。

---

## 🔄 随上游同步指南

本仓库与上游同根同源，`upstream` 远端指向 `https://github.com/Spring-SG/FVM-Reborn.git`，`origin` 指向本移植仓库（[`Suixin04/FVM-Reborn-Harmony`](https://github.com/Suixin04/FVM-Reborn-Harmony)）。

### 方式 A：一键同步脚本
```bash
./scripts/sync_upstream.sh            # 默认同步 upstream/develop
./scripts/sync_upstream.sh main       # 或指定分支
```
脚本依次执行：检查工作区干净 → `git fetch upstream <branch>` → `git merge upstream/<branch>` → `./scripts/rebuild_assets.sh` 重建/校验资产 → CMake 构建并运行 Headless 回归测试。

### 方式 B：GitHub Sync Fork
在 GitHub 仓库页面点击 **Sync fork → Update branch**，然后在本地：

```bash
git pull --ff-only
./scripts/rebuild_assets.sh
```

---

## 📚 文档导航

- [docs/UPSTREAM_README.md](docs/UPSTREAM_README.md) — 上游 GameMaker 项目原版说明
- [docs/PROJECT_CONTEXT_OVERVIEW.md](docs/PROJECT_CONTEXT_OVERVIEW.md) — 项目定位、模块规模、运行链路与 Stage 1–10 演进总览
- [docs/UPSTREAM_TO_CPP_PORTING_REFERENCE.md](docs/UPSTREAM_TO_CPP_PORTING_REFERENCE.md) — 上游 GML/数据/实体到 C++17 的逐项 1:1 对照与扩展范式
- [docs/PORTING_GAP_AND_ROADMAP.md](docs/PORTING_GAP_AND_ROADMAP.md) — 保真审计、10 项差距闭环矩阵与远期路线图
- [docs/ARCHITECTURE_BLUEPRINT.md](docs/ARCHITECTURE_BLUEPRINT.md) — Phase 0–2 历史架构蓝图（125 行，保持不改）

---

## 🤝 贡献与致谢

欢迎提交 Issue / PR 改进 HarmonyOS 适配、渲染性能、排版细节与上游同步。提交前请确保：
1. `./scripts/rebuild_assets.sh --verify-only` 通过；
2. Headless 27 套件全绿且零编译警告；
3. 不提交 `build-profile.local.json5`、`local.properties`、签名证书或生成的 `rawfile/{data,packs}/`；
4. 保留上游版权与协议声明，新增原生代码以 GPL-3.0 发布。

再次感谢 **Spring曙光**、**FVM-Reborn** 社区全体贡献者以及所有热爱《美食大战老鼠》的玩家。
