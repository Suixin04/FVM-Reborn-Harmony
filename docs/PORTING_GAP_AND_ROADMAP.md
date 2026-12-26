# 《美食大战老鼠：重生》Stage 10 与上游 v3.2.0 全量深度保真审计路线图（PORTING_GAP_AND_ROADMAP）

> **审计基线**：2026-12-26，**Stage 10 同根同源 Git Fork 发布就绪 + 上游 `v3.2.0` 七轮全量深度保真与实机收口终验**（上游 `FVM-Reborn` `18269af89` / `v3.2.0` 完整历史晋升仓库根；新增 `SpriteAnimSystem.{h,cpp}` 1,507 精灵状态机与物理动效引擎及全 172 敌鼠多阶段起跳/抛投/破损态反瞬移精修；全局 `saves/config.json` 与 5 角色存档槽 `saves/save0.json..save4.json` 解耦、Lv.1 原版初始存档与清档复位；`GuiStack.gml` 三档 UI 动效 `cfg_ui_anim = 0/1/2` 与 `DrawSprClippedH` 横向硬裁剪；战场主角 `1.6x` 帧锁手持主武器渲染；合成屋重构对齐上游 100% 确定性升星；4 档难度 `美味级/火山级/浮空级/星际级` 单次结算、两段进度条子波同步、终局 BOSS 死亡 `timer_pause` 与未解锁精英段 `elite_wave` 截止获胜；`global.shovel_order` `Main -> Overlay -> Base -> Floating`、原版 `Tab` 铲子与 21 卡槽改键）；宿主机 Headless 单测 **27 套件 / 12,522 断言 / 0 失败 / 零编译警告**，资产校验 **57 项 / 0 错误 / 3 警告**，均退出码 0；`./scripts/build_and_deploy.sh build` 构建脚本仅执行编译打包、不连接任何设备。  
> **配套文档**：[README.md](../README.md)、[PROJECT_CONTEXT_OVERVIEW.md](PROJECT_CONTEXT_OVERVIEW.md)、[UPSTREAM_TO_CPP_PORTING_REFERENCE.md](UPSTREAM_TO_CPP_PORTING_REFERENCE.md)、[UPSTREAM_README.md](UPSTREAM_README.md)、[ARCHITECTURE_BLUEPRINT.md](ARCHITECTURE_BLUEPRINT.md)（125 行 Phase 0–2 历史架构宪法，保留不改）。  
> **边界说明**：`entry/src/main/cpp/game/core/*.h`、`entry/src/main/cpp/engine/{AssetPack.h,RenderBackend.h}`、`docs/ARCHITECTURE_BLUEPRINT.md` 保持冻结（0 diff）；上游原版业务目录相对 `18269af89` 的 `git diff` 完全为空；`TownPanelsUI.h` 的 `ConfigChangedFn` 原签名保持字节/ABI 兼容；`scripts/build_and_deploy.sh` 的模拟器白名单逻辑未改动，构建前后自动交换并恢复脱敏版 `build-profile.json5`。

---

## 1. 当前真实基线（Stage 10 + v3.2.0 七轮保真与实机收口实测）

| 维度 | Phase 2 旧蓝图（历史） | 当前真实基线（v3.2.0 深度保真收官） | 证据/锚点 |
| :--- | :--- | :--- | :--- |
| 演进阶段 | 记录 Phase 0–2 验收，Phase 4 待移交 | **Stage 10 + v3.2.0 七轮保真收官**：Stage 1–10 完成全部内容合流、120Hz 插帧、全局排版、同根 Fork 与脱敏构建；本轮新增 `SpriteAnimSystem` 1,507 精灵帧段引擎、全 172 敌鼠多阶段动作反瞬移、弹口/Y轴/瞬态弹体可见性、终局 BOSS 死亡 `timer_pause`、攻击前摇→子帧出弹同步、防具抛物线旋转掉落、弹幕飞行旋转、`GuiStack` 三档 UI 动效与 `DrawSprClippedH` 横向硬裁剪、全局 `saves/config.json` + `save0..4.json` 解耦、100% 确定性合成屋、主角 `1.6x` 帧锁主武器、4 档难度与 `!eliteUnlocked` `elite_wave` 截止、`Main->Overlay->Base->Floating` 铲除、实验室备战室配卡与 21 槽改键 | `SpriteAnimSystem.h:12-150`；`test_battle_core.cpp:4710/4912/5813/6643/7301/7655/7898/8227`（`main` `:8620-8657`）；`FvmGameApp.cpp:303/892/1733/1803/3341/3489/3767/5825`；`TownPanelsUI.cpp:856/2973/4843/5416` |
| 卡牌/形态/技能 | 84 卡 / 213 形态数据 | **86 卡（219 形态）+ 86×9 技能**（含 `sea_salt`、`ice_cream_pult`；`UpstreamCardMeta.h` 静态真源 86/219/86，10 加费/7 夜行；全量攻击前摇子帧出弹、枪口高度校准与 `Sleep -> Awake -> Idle` 唤醒过渡） | `UpstreamCardMeta.h:46/135/357`；`SnowCards.cpp:130/580`；`DataCatalog.cpp:149`；`SpriteAnimSystem.h:98/102` |
| 卡牌/子弹/敌/BOSS | 84 / — / 161 / 40 | **86 卡 / 56 注册子弹 / 172 敌人（43 BOSS）+ 40 子实体 + 13 地图物件** 无白名单豁免；含 6 类滑板/滑雪平滑起跳与破损态、5 类抛物线小鬼、热气球破损段与瞬态投弹、BOSS 瞬态弹体可见性、`thor_body`、`ufo_mouse` 全场 90% 减伤、25 类防具鼠旋转抛落、`snail_mouse_mucus` 与岩浆格 `2x` 地面加速 | `SnowCards.cpp:580`；`SnowEnemies.cpp:2643`；`Phase4EnemiesA.cpp:6385`；`Phase4BossesA2.cpp:5125`；`Phase4EnemiesB.cpp:6577/6581`；`MapHazardSystem.cpp:839/948` |
| 地图/关卡/图鉴 | 8 地图 / 157 节点 / 300 关 | **9 地图 / 163 节点（含 `thunder_snowy` 6 节点）/ 310 关（含 `snow/*.json` 10 关，哈希零变动）/ 图鉴 86 卡·69 关·125 敌 + 实验室自动扫描上游 9 关并进备战室配卡** | `maps.json` 163 节点；`Manifest` 15 组 / 2040 精灵 / 80 音频；`TownPanelsUI.cpp:4488`；`FvmGameApp.cpp:1733`；`verify_assets.py` 57 项 |
| 纹理图集与资产 | 293 页 / 108 裁剪；约 305.0 MB | **15 个 `tg_*.fvmpak`：308 页 / 108 非方页 / 339,435,859 字节**；`audio.fvmpak` 81 条目 / 49,784,011 字节；**16 包合计 389,219,870 字节**；`tg_pack_snow_mountain.fvmpak` 74 精灵 / 14 页 / 19,417,629 字节 | `verify_assets.py` 实测；`FvmGameApp.cpp:1304` 之后雪地预热 `pack_snow_mountain` |
| 源码规模 | 约 4.6 万行 | C++ `.h/.cpp/.c` **74 文件 81,782 行**（`wc -l`）；ETS 5 文件 544 行；工具 4 文件 2,102 行；测试 2 文件 **8,721 行**（`test_battle_core.cpp` 8,657 行 [`wc -l` 8,656] + CMake 65）；鸿蒙脚本 3 文件 278 行；双 CMake 均已接入 `SnowCards.cpp`、`SnowEnemies.cpp`、`SpriteAnimSystem.cpp` | `entry/src/main/cpp/CMakeLists.txt:29/33/40`；`tests/headless/CMakeLists.txt:28/32/39` |
| 宿主机单测 | “9 大类 / 318 断言 0 失败” | **27 套件 / 12,522 checks / 0 failures**，退出码 0，零编译警告 | `tests/build/fvm_headless_tests` 实测 |
| 全量资产校验 | “56 项检查 0 错误” | **57 项检查 / 0 错误 / 3 警告**，退出码 0；全仓 C++ `spr_*` / `snd_*` / `mus_*` 资源引用 100% 命中 `manifest.json`（0 缺失） | `verify_assets.py` 实测；全仓字面量扫描 |
| 签名 HAP 与设备 | 仅历史记录 | `./scripts/build_and_deploy.sh build` 成功；产出 `libfvm_native.so`（54 MB / `56,804,280` 字节）与 `entry-default-signed.hap`（**424,973,276 字节**，约 405 MB；`entry-default-unsigned.hap` 424,877,612 字节），`build-profile.json5` 保持脱敏 0 diff；构建脚本未操作设备 | 本次实测；`scripts/build_and_deploy.sh:4-7` |
| 设备白名单 | 脚本白名单 5559/5561 | `scripts/build_and_deploy.sh` 的 `ALLOWED_EMULATORS` / `FORBIDDEN_EMULATORS` / `is_allowed_or_usb()` 白名单逻辑保持不变；仅执行 `build` 子命令 | `scripts/build_and_deploy.sh:4-7` |

### 本次校验实测原文摘要

**Headless 构建与单测（2026-12-26）**：

```text
[  8%] Built target fvm_stb_vorbis_host
[100%] Built target fvm_headless_tests
[RUN ] Phase4FullContentParity
...
[ OK ] Stage7Snowy4399And120HzParity
[ OK ] SpriteAnimSystemAndFreshSaveParity
[ OK ] UpstreamV320FullAuditParity
[ OK ] UpstreamV320Round2AnimMotionSaveDifficultyParity
[ OK ] UpstreamV320Round3DeepAuditParity
[ OK ] UpstreamV320Round4EnemyActionAnimationsParity
[ OK ] UpstreamV320Round5EmulatorHotfixParity
[ OK ] UpstreamV320Round6BulletHeightSkateHurtAndWaveSyncParity
[ OK ] UpstreamV320Round7DeepAuditParity
==========================================
12522 checks, 0 failures
```

- **27 套件全部 `[ OK ]`**：原 Stage 10 的 19 套件 + 本轮新增 8 套上游深度保真与实机热修套件：
  - `SpriteAnimSystemAndFreshSaveParity`（`test_battle_core.cpp:4710`，注册 `:8645`）
  - `UpstreamV320FullAuditParity`（`test_battle_core.cpp:4912`，注册 `:8646`）
  - `UpstreamV320Round2AnimMotionSaveDifficultyParity`（`test_battle_core.cpp:5813`，注册 `:8647`）
  - `UpstreamV320Round3DeepAuditParity`（`test_battle_core.cpp:6643`，注册 `:8648`）
  - `UpstreamV320Round4EnemyActionAnimationsParity`（`test_battle_core.cpp:7301`，注册 `:8649`）
  - `UpstreamV320Round5EmulatorHotfixParity`（`test_battle_core.cpp:7655`，注册 `:8650`）
  - `UpstreamV320Round6BulletHeightSkateHurtAndWaveSyncParity`（`test_battle_core.cpp:7898`，注册 `:8651`）
  - `UpstreamV320Round7DeepAuditParity`（`test_battle_core.cpp:8227`，注册 `:8652`）
- 运行期日志：`DataCatalog loaded: 86 cards, 172 enemies, 43 bosses, 9 maps, 310 hashes`；`SpriteAtlasManager initialized: 2040 sprites indexed`；`ProgressionSystem loaded: 18 weapons, 18 gems, 26 attires, 30 cookbooks, 77 shop goods, 93 tasks, info(86/69/125)`；`AudioAssetManager ready: 80 tracks indexed`；退出码 `0`。

**全量资产校验**：

```text
== 资产引用完整性（spr_* / mus_* / snd_*） ==
  [OK] 表内引用 454 个 spr_* 与 38 个 mus_*/snd_* 全部存在于 .yyp
...
校验完成：57 项检查，0 错误，3 警告
  [WARN] 上游星级数组超过 17 项（忠实保留，运行时取前 17 项）：['double_water_pipe/shape2/cost(len=18)', 'ventilation_fan/shape2/cost(len=18)']
  [WARN] 上游关卡文件引用了 .yyp 中不存在的资产（忠实保留）：['spr_new_level', 'spr_pepper_floating_isle_daytime_hard']
  [WARN] 任务引用了地图中不存在的关卡（上游未开放内容，忠实保留）：['main_level_44:sugar_space_station', 'flame_save_9:hamburger_king_star', 'perfect_challenge_9:hamburger_king_star', 'hardcore_challenge_9:hamburger_king_star']
全部通过 ✔
```

**HarmonyOS 原生 NDK 与签名 HAP 构建核验（仅构建，不操作设备）**：

```text
hvigor BUILD SUCCESSFUL
arm64-v8a/libfvm_native.so: 54M (56,804,280 bytes)
entry-default-signed.hap: 424,973,276 bytes (405M)
entry-default-unsigned.hap: 424,877,612 bytes
```

---

## 2. 10 项差距闭环矩阵（v3.2.0 深度保真收官基线）

| # | 差距 | 状态 | 代码位置与单测套件 |
| ---: | :--- | :--- | :--- |
| 1 | 底线守卫猫/蟹、判负边界与战损统计 | **✅ 已闭环验证** | `BattleWorld.h:47-66,100-112`；`BattleWorld.cpp:815/875/905/924/942/1789/1863/1904`；`FvmGameApp.cpp:3767/4346/5825`；`Stage1CoreParity` / `UpstreamV320Round3DeepAuditParity` |
| 2 | 战场主角 `1.6x` 帧锁主武器、18 武器、18 宝石与真实 `usedWeaponsOrGems` | **✅ 已闭环验证** | `BattlePlayerSystem.h:23/49`；`BattlePlayerSystem.cpp:274/1036/1177/1192/1246/1357/1755/2017/2102`；`FvmGameApp.cpp:1803/3767/5825`；`ProgressionSystem.cpp:2533/2574`；`BattlePlayerSystem` / `UpstreamV320Round7DeepAuditParity` |
| 3 | 叠种升级（`upgrade/target_card`）、动态 `+50` 加价与幻幻鸡 `prev_place_id` | **✅ 已闭环验证** | `UpstreamCardMeta.h:135/487`；`BattleWorld.cpp:406/556/669/769/2077`；`Phase4CardsB.cpp:2151`；`Stage1CoreParity` / `UpstreamV320Round3DeepAuditParity` |
| 4 | 夜行卡白昼休眠、`*_sleep` 唤醒帧过渡、咖啡粉唤醒不清冰冻 | **✅ 已闭环验证** | `GameDataTypes.h:37-45`；`BattleWorld.cpp:556`；`EntityBase.cpp:731`；`SpriteAnimSystem.h:102`；`Phase4CardsA.cpp:2244`；`Stage1CoreParity` / `UpstreamV320FullAuditParity` |
| 5 | 全量 86 卡攻击前摇→子帧与弹口出弹同步 + 86×9 技能等级 + 食谱联动 | **✅ 已闭环验证** | `DeliciousCards.cpp:2399`；`Phase4CardsA.cpp:2940/3846`；`Phase4CardsB.cpp:3504/4091/4301`；`SnowCards.cpp:580`；`UpstreamCardMeta.h:357/487`；`UpstreamV320FullAuditParity` / `UpstreamV320Round6BulletHeightSkateHurtAndWaveSyncParity` |
| 6 | 限时判负（含 BOSS 死亡 `timer_pause`）、25s 波长、4 档难度、`!eliteUnlocked` 精英波截止 | **✅ 已闭环验证** | `DataCatalog.cpp:379/388/433/445/509`；`BattleWorld.cpp:1014/1407/1904/1955/1968`；`FvmGameApp.cpp:1803/5825`；`Stage1CoreParity` / `UpstreamV320Round7DeepAuditParity` |
| 7 | 全量 43 位 BOSS 贴图、瞬态飞行弹体可见性、召唤物、减伤/激光与阶段校准 | **✅ 神殿 3 + 火山/魔塔/列车 18 + 雪地 3 精修闭环；B 组 19 BOSS 完成贴图/死亡/核心技能与跨格平滑插值校准（深层细化 ⏳ 远期）** | `DeliciousEnemies.cpp:2146`；`Phase4EnemiesA.cpp:6385`；`Phase4BossesA2.cpp:5125`；`Phase4EnemiesB.cpp:4792/6577/6581`；`SnowEnemies.cpp:1363/1576/2160/2643`；`Stage4All18BossesAndCardsParity` / `UpstreamV320Round7DeepAuditParity` |
| 8 | 全局 `saves/config.json` + 5 槽 `save0..4.json` 解耦 + PC v1.4→v1.9 双向无损互导 | **✅ 已闭环验证** | `SaveManager.cpp:776/850/1721/1739/1762/2379`；`ProgressionSystem.cpp:4055/4168`；`FvmGameApp.cpp:892/939/987/1058/1083/1118`；`NapiEntry.cpp:194-239`；`Index.ets:31-42`；`UpstreamSaveMigration` / `UpstreamV320Round2AnimMotionSaveDifficultyParity` |
| 9 | 实验室本地/上游 9 关扫描与备战室自由配卡已打通；在线工坊下载与 7z 解压 | **⏳ 保留远期（在线/7z）** | `TownPanelsUI.cpp:4488/4620`；`FvmGameApp.cpp:1733`（自动加载 3 内置模板 + 上游 `datafiles/laboratory/*.json` 9 关 + 沙箱 `custom_levels/`，进 `RoomId::Ready` 配卡）；在线下载/7z 保留远期 |
| 10 | `SpriteAnimSystem` + `GuiStack` 三档动效 + 8 槽合批/FFRT/120Hz 插帧；ASTC/PBO | **✅ 动画/动效/8 槽合批/FFRT/120Hz 已闭环；ASTC/PBO ⏳ 远期** | `SpriteAnimSystem.cpp:2266-2538`；`GlesRenderer.cpp:13-227/410-432/555/586`；`SpriteAtlasManager.cpp:20-168/342-496`；`TextAtlasCache.cpp:40-117`；`FvmGameApp.cpp:400/550/4830/5825`；`OhosAppHost.cpp:600` |

### 2.1 Stage 7E–10 基础闭环摘要

| 项目 | 结论 | 代码与回归锚点 |
| :--- | :--- | :--- |
| 上游 v3.2.0 与离线资产重编 | **✅** | `18269af89`（v3.2.0）；`.yyp` 3007 资源；86 卡/219 形态/86 技能、172 敌/43 BOSS、9 地图/163 节点、310 关、15 TextureGroup/80 音频；`packs` 16 包（389,219,870 字节）；`verify_assets.py` 57/0/3 |
| 第 9 章雪地全量内容与港口路由 | **✅** | `SnowCards.cpp:130/580`（`sea_salt`、`ice_cream_pult`）；`SnowEnemies.cpp:1363/1576/2160/2643`（8 常规雪鼠 + Olaf 50K / IceGiant 80K / Elsa 100K Air + 9 子实体）；`MapHazardSystem.cpp:1319/1330/3021` `snowstorm` 5×5；`FvmGameApp.cpp:639/1304/2289` 港口 2 帧防穿透与 5 波先锋兜底 |
| 美味镇 6 建筑直点热区与 120Hz 插帧 | **✅** | 主城热区 `FvmGameApp.cpp:263/2504/4916`（悬停暖金呼吸高亮 + 名称铭牌）；`SetRenderAlpha/LerpSnapAxis/SnapshotBattleInterpolation`（`FvmGameApp.cpp:400/404/550`）覆盖敌/弹/守卫/火苗/浮空平台卡片与主角（`>160px` snap）；`OhosGamePerformance` 动态 `dlsym` 场景上报 |
| Stage 8–10 元数据、排版与同根 Fork | **✅** | `AppScope/app.json5` `3.2.0.0`、三语 `string.json`、暖金分层图标；`TextAtlasCache.h:42-46/96-108` `CleanInk` & `DrawTextAligned`；双路径离线管线、`rebuild_assets.sh`/`sync_upstream.sh`、脱敏 `build-profile.json5` + `build-profile.local.json5` `trap` 自动恢复 |

> 注：Stage 7E 曾试验性引入的合成屋“四叶草倍率 / 成功率% / ≥6★ 掉星与保级保险”UI 并非上游 `FVM-Reborn v3.2.0` 原版设计，已在下方 v3.2.0 保真审计中彻底清理并重构回上游 **100% 确定性升星强化台**（`ProgressionSystem::CanUpgradeCardStar/UpgradeCardStar/GetMaxCardStarAllowed`，`TownPanelsUI.cpp:2973/3169`）。

### 2.2 上游 v3.2.0 七轮深度保真审计与实机热修新增闭环明细

| 审计维度 | 结论 | 核心修复与代码/单测锚点 |
| :--- | :--- | :--- |
| `SpriteAnimSystem` 1,507 精灵状态机与物理动效 | **✅** | 新增 `game/systems/SpriteAnimSystem.{h,cpp}`（154 + 2,538 行）：对齐 370 卡/时装/休眠/吞噬贴图、970 敌/43 BOSS/子实体贴图（含 `Mode 0/1` `Acting && at>1`、`TwoStateBand`、`QuadBand4x` 及滑板/热气球/阈值型头盔鼠破损帧）与 167 弹体贴图（`Loop`/`OneShot`/`AppearThenLoop`）；实现卡片攻击前摇 `GetCardAttackWindupTicks`（`SpriteAnimSystem.h:98`）→ 精确子帧出弹 → 当帧回 `Idle`（空行禁蓄力、首产禁双播）、`HasBuiltInWakeAnim`（`SpriteAnimSystem.h:102`）防睡眠气泡重画、`DyingEnemyVisual` 倒地渐隐（含 `MaybeCaptureDyingEnemy` 动作中途致死回退兜底）、25 类防具鼠 `SpawnArmorDropVisual`（头盔 `-5°/f`、盾牌 `+5°/f` 抛物线落地渐隐）、弹幕 `SetBulletVisualTransform` 自转/俯仰、火苗抛物线落地 `IsFlameLanded` 后 60 帧自动收集、推车单帧旋转击飞与全量 `.yy` 真实帧长 `EmitVfx` |
| 第四轮全 172 敌鼠 + 8 新增子实体多阶段动作与反瞬移 | **✅** | `DeliciousEnemies.cpp:2146`、`Phase4EnemiesA.cpp:6385`、`Phase4EnemiesB.cpp:6581`、`SnowEnemies.cpp:2643`、`test_battle_core.cpp:7301`：彻底消灭 1 帧瞬移，6 类 `obj_skip_mouse_parent` 滑板/滑雪鼠完整播放 `60..84` tick `EnemyState::Acting` 翻板起跳帧段并平滑位移、青蛙/橙子王子 60 tick 入水+蛙跳变身、飞天/喷气鼠 `PeriodicLeaperMouse` 96 tick 蓄力跳跃、海马/SUV/木桶/旗鱼多段过渡、巨人/熊猫/装甲/魔术抛出 5 类抛物线小鬼（`little_panda/wrestler/armour/undersea_panda/magician_mouse`）、罐头鼠空中+落地双段缓冲、轮胎鼠滚轮 `tire_mouse_tire` 与冰糖刺梨扎胎 `Dig`、维修/弹簧搭梯转正弦爬梯、6 位 BOSS 跨格飞跃平滑插值 |
| 战场主角 `1.6x` 帧锁手持主武器与主动宝石 | **✅** | `BattlePlayerSystem.cpp:274/1177/1192/1357/1755/2102` & `FvmGameApp.cpp:5825`：主角身体与 11 把主武器统一原版 `1.6x` 缩放、`(drawX - 10, drawY - 100)`、`depth = pDepth - 1`（`ice_gun` 对齐 `1.8x` / `drawY - 110`），主武器帧号 `0..7`（待机）/`8..13`（开火）与 `player->animIndex` 100% 锁相；移除副武器/超武脑补悬浮图标（对齐上游 `image_alpha = 0`）；空水格部署自动免费生成 `wooden_plate`；12 把主武器逐一对齐 `Other_11.gml` 枪口坐标（含第 0 行火盆点火与波塞冬/榴弹炮 Y 轴校准）；左侧宝石栏同步渲染 `flame_recover_gem` 自动冷却 HUD 与 `laser/freeze/bomb_gem` 二段蓄力横扫+震屏 |
| 全局 `saves/config.json` 解耦、5 槽 `save0..4.json` 与 Lv.1 新手闭环 | **✅** | `ProgressionSystem.cpp:4055/4168` `LoadGlobalConfig/SaveGlobalConfig` 独立持久化音量、静音、4 档难度、`cfg_ui_anim`、独立 `cfg_card_hp_bar`/`cfg_enemy_hp_bar`、快速/替换放置、失焦暂停与 22 项改键，切槽或清档绝不丢失全局设置；角色存档对齐 `saves/save0.json..save4.json`（兼容旧 `save1..5.json` 平滑迁移），切槽/清档自动复位 `delicious_island` 并回 `RoomId::Menu`；新档严格对齐 `reset_file`（Lv.1 / 0 金 / 0 EXP / 5 卡槽 / 4 张 0 星初始卡 / `long_bao_gun` / 5 条初始任务头），移除虚构战斗 EXP 消除跳级，补齐 7 关首通 +1 卡槽、三阶铲子掉落与 Lv.6→7 神殿晋升；支持卡片/宝石 `0..maxStar/maxShape/maxGemLevel` 无损回调编辑 |
| `GuiStack.gml` 三档 UI 动效、`DrawSprClippedH` 与 100% 确定性合成屋 | **✅** | `FvmGameApp.cpp` + `TownPanelsUI.cpp:856/2973/3169/4843/5416`：画面设置新增三档胶囊滑块 `cfg_ui_anim = 0/1/2`（`1/2` 启用 `0.22s/0.30s` 黑场换房、11 面板+世界地图/港口 `+260px` 缓出滑入与 `0.18s` 滑出关闭、13 帧 `60px` 切页签位移，`2` 启用选卡飞行、音量条入场、`DrawSprClippedH` 驱动的难度/角色时装/卡片皮肤 18 帧精确横向硬裁剪滑动，`0` 瞬切零遮罩）；合成屋彻底移除非原版概率掉星/保险，按 `craft_rule_init.gml` + `GetMaxCardStarAllowed/GetMaxGemLevelAllowed` 100% 确定性升星；`EditMenu` 改名/换装暂存保存/取消、清空确认框收紧入框、当前激活槽金色高亮；空预设卡组不注入默认卡 |
| 第五至七轮实机 UI 热修、弹口/瞬态弹体可见性与 BOSS 死亡 `timer_pause` | **✅** | `TownPanelsUI.cpp:856/4843/5416`、`FvmGameApp.cpp:892/1733/3489/5825`、`BattleWorld.cpp:1407`、`test_battle_core.cpp:7655/7898/8227`：修复 `EditMenu` 清空存档确认窗越界与右侧重复大头特写，`DrawSprClippedH` 横向裁剪滑动，激活槽 `"● Lv.X·Y金"` 单行紧凑高亮；`LaunchCustomLevel` 进入 `RoomId::Ready` 备战室自由配卡；`DescribeCardPlacementFailure` 精准区分种卡失败原因；二阶段胜利结算深色圆角底衬卡；卡片弹口高度、滑板鼠破损态、热气球破损段与瞬态投弹可见性、冰车/墓碑 Y 对齐、BOSS 瞬态飞行弹体可见性、大波横幅与两段进度条子波同步、终局 BOSS 死亡动画期间 `timer_pause` 冻结限时倒计时全部闭环 |
| 4 档难度、25s 波长、`!eliteUnlocked` 截止与核心战斗规则 | **✅** | 修复 `hardMode_` 误判为 `difficulty >= 2`（`0=美味级 0.8x, 1=火山级[默认普通] 1.0x/hpRatio=0.2, 2=浮空级 1.0x/hpRatio=0.5, 3=星际级 1.2x/非魔塔最大波长减半`），`BattleWorld::SpawnEnemy` 单次结算不叠乘；`DataCatalog.cpp:388/445/509` 修复实数 `version: 1.5` 解析、默认 `1500` 帧（25s）波长、1-based 行号与无 BOSS 关 `bossWave = 0`；`!eliteUnlocked` 在 `elite_wave` 截止获胜不刷 BOSS；`eat_order` `Overlay->Main->Base` 动态重评、陆行鼠正弦爬梯 `hasLadder`、`fruit_tart` 最高单卡加成、`ufo_mouse` 全 9 章非 BOSS 90% 减伤 |
| 第三轮深度盲区精修（`[A1..A4, C1..C3, E1..E2, P1..P4, U1..U7]`） | **✅** | `ShovelCell` 与 UI 高亮对齐 `global.shovel_order` `Main -> Overlay -> Base -> Floating` + `std::lround` 退火 + `ReplaceCardAtLayer` 同层替换 + 残血卡铲除/替换计 `cardLossCount_`；`magic_chicken` 追踪 `prev_place_id` 动态耗火/跨层/`max(810, prevCd)` 并在 `Floating` 播满 29 帧 145 tick 烟雾；`cherry_pudding` 绑定 `pineapple_pudding` 食谱门禁与真伤反伤；`snail_mouse_mucus`（1800 帧）与岩浆格幂等 `2x` 地面加速；`singleGame` 单局任务防回城拼凑；`GetUnlockedCookbookSlots` 食谱碎片锁；商城/营地商城前置与余额预检；沙漠两关关键卡确认框与 60f 后 10s 引导；3 段战斗 BGM 与暂停静音；先锋/精英两段进度条（BOSS 隐藏）、`<=30s` 百分秒、`parsnip_salad` 5×5 常驻风盾、`<25` 小火苗、非实验室战败回 `RoomId::Ready`、默认 `Tab` 铲子与 21 槽快捷键 + 设置页 22 项捕获改键 |

---

## 3. 已闭环项验收明细

### 3.1 差距 1：守卫猫/蟹、铲除顺序与战损统计 ✅
- `RowGuardState{Idle,Awake,Attack}`、`RowGuard`、`EnableRowGuards`、`SpawnExtraRowGuard`、`GetRowGuards`、`GetCatLossCount`、`GetCardLossCount`、`DestroyCardsInCellByEnemy` 等见 `BattleWorld.h:47-66,100-112`。
- v3.2.0 全量 **61 项 `ignore_list` + 10 项 `target_ignore`**、120px 唤醒/秒杀、单帧锁定旋转击飞（消除整张鼠图假轮播），额外守卫 `canLoss=false` 不计猫损，均位于 `BattleWorld.cpp:875/905/924/1789`。
- 铲除优先级 `ShovelCell`（`BattleWorld.cpp:815`）严格按 `Main(1) -> Overlay(2) -> Base(0) -> Floating(3)` 执行，且铲除/同层替换/升级已受伤非无敌卡（`hp < maxHp && !invincible`）与被啃死非无敌卡（`:1863`）均计入 `cardLossCount_`；判负边界 `545.0f`、`mouse_train_1` 例外、`hercules/thor/war_god` 无视猫保护见 `BattleWorld.cpp:1904-1949`。
- 回归：`Stage1CoreParity` / `UpstreamV320FullAuditParity` / `UpstreamV320Round3DeepAuditParity`。

### 3.2 差距 2：战场主角 `1.6x` 帧锁主武器 + 18 武器 + 18 宝石 ✅
- `BattlePlayerSystem`（`BattlePlayerSystem.h:23`；`BattlePlayerSystem.cpp` 2,365 行）：`PlayerCard`（`BattlePlayerSystem.cpp:274`）、`ResetForBattle`（`:1036`）、两栖 `CanDeployAt/DeployAt`（`:1177/1192`，水格免费补 `wooden_plate`、`canShovelRemove=false`、HP 公式/回血/阵亡 `ForceDefeat`）、`Step`（`:1246`）、`ExecuteActiveGem`（`:1357`）、`FireMainWeapon`（`:1755`）、`FireSuperWeapon`（`:2017`）、`Render`（`:2102`，`1.6x` 帧锁手持主武器 + 移动平台插值/震屏同步 + `flame_recover_gem` 左侧 HUD）。
- 3 宝石槽稀疏无损存读 `EquipWeaponGemAtSlot/GetEquippedWeaponGemAtSlot`（`ProgressionSystem.cpp:2533/2574`）、`GetGemStatLines`（`ProgressionSystem.h:327`）与 `SetGemLevel` 回调编辑；回归：`BattlePlayerSystem` / `UpstreamV320FullAuditParity` / `UpstreamV320Round2AnimMotionSaveDifficultyParity` / `UpstreamV320Round7DeepAuditParity`。

### 3.3 差距 3：叠种升级、动态 `+50` 加费与幻幻鸡动态模仿 ✅
- `UpstreamCardMeta.h` 86 卡/219 形态（`kCards`/`kShapes`/`kSkills`）、10 项 `plus_card_shape` 阈值与 7 项夜行阈值；`BattleWorld::CanPlaceCard/SpawnCardDirect/PlaceCardFromSlot/GetEffectiveSlotCost`（`BattleWorld.cpp:406/556/669/769`）支持 upgrade 替换、动态 `+50` 加价以及 `magic_chicken` 追踪 `prev_place_id`（`GetBattlePrevPlacedCardId` `:2077`）动态耗火/跨层放置/`max(810, prevCd)` 冷却与 29 帧 145 tick `Floating` 层烟雾揭晓（`Phase4CardsB.cpp:2151`）。

### 3.4 差距 4：白昼休眠、`Sleep -> Awake -> Idle` 过渡与咖啡粉唤醒 ✅
- `UpstreamCardMeta.h` 7 项 `nocturnalWakeShape`；`BattleWorld::SpawnCardDirect`（`BattleWorld.cpp:556`）白昼休眠；5 张夜行卡切换真实 `spr_*_sleep` 并在唤醒时经 `CardBase::OnStep`（`EntityBase.cpp:731`）与 `SpriteAnimSystem` 完整走完 `Sleep -> Awake -> Idle` 过渡（冰桶/水壶唤醒期无敌，`HasBuiltInWakeAnim` 不重画睡眠气泡）；`Phase4CardsA.cpp:2244` `CoffeeGroundsCard` 0/1/2 转同格/3×3/全屏置 `awakeBuffTimer` 且不清目标 `frozenTimer/isFrozen`。

### 3.5 差距 5：全量 86 卡前摇子帧同步 + 86×9 技能 + 食谱联动 ✅
- `DeliciousCards.cpp:2399`、`Phase4CardsA.cpp:3846`、`Phase4CardsB.cpp:4301`、`SnowCards.cpp:580` 全量 86 卡完成攻击前摇→精确子帧与弹口高度出弹/产火→当帧回 `Idle`、炸弹矩形 `bomb_rects` 对 BOSS 真伤零灰烬、护盾 0.67/0.33 三档受损贴图、`fruit_tart` 最高单卡加成、`cherry_pudding` 绑定 `pineapple_pudding` 真伤反伤、`goblet_lamp` 绑定 `grape_wine` 60s 成长；回归 `Stage2DeliciousParity` / `UpstreamV320FullAuditParity` / `UpstreamV320Round6BulletHeightSkateHurtAndWaveSyncParity`。

### 3.6 差距 6：25s 波长、4 档难度、`!eliteUnlocked` 截止、`timer_pause` 与双 BOSS ✅
- `DataCatalog::LoadLevel`（`DataCatalog.cpp:379/388/433/445/509`）精确区分 `"1.1.0"` 默认 `1500/240` 帧与 `1.2..1.5` 帧值、1-based 行号转换、双 BOSS 独立倍率及无 BOSS 关 `bossWave = 0`；`BattleWorld`（`BattleWorld.cpp:1014/1407/1904/1955/1968`）实现 4 档难度单次血量/波长结算、`!eliteUnlocked` 在 `elite_wave` 截止判胜、终局 BOSS 死亡动画期间 `timer_pause` 冻结倒计时、`UsesSplitHelmetHpPool` 子波总血统计、水陆行匹配与同排 `107px` 列队。

### 3.7 差距 8：全局 `config.json` 解耦、5 槽 `save0..4.json` 与 PC 存档双向互导 ✅
- `ProgressionSystem::LoadGlobalConfig/SaveGlobalConfig`（`ProgressionSystem.cpp:4055/4168`）将全局配置独立持久化于 `saves/config.json`，5 角色槽持久化于 `saves/save0..save4.json`（兼容旧 `save1..5.json` 迁移）；`SaveManager.cpp:776/850/1721/1739/1762/2379` 双向无损迁移（含稀疏 3 宝石槽、`maxStar/maxShape/maxGemLevel`、`tasks` 状态）；`NapiEntry.cpp:194-239` TSFN + `Index.ets:31-42` `DocumentViewPicker` 打通。

### 3.8 全量 43 BOSS 与 40 子实体校准 ✅
- 美味岛神殿 3 BOSS + 4 子实体（`DeliciousEnemies.cpp:2146`）；火山/魔塔/列车 18 BOSS + 21 子实体（`Phase4EnemiesA.cpp:6385`、`Phase4BossesA2.cpp:5125`）；雪地 3 BOSS + 9 子实体（`SnowEnemies.cpp:1363/1576/2160/2643`）；海底/营地/沙漠/番外 19 BOSS + 6 子实体（`Phase4EnemiesB.cpp:4792/6577/6581`）已完成真实技能/死亡贴图、瞬态飞行弹体可见性、Floating/主角免秒杀、`ufo_mouse` 全场 90% 减伤、`thor` 左侧激光、`medusa` 4×3 石化与跨格飞跃平滑插值校准。

### 3.9 `SpriteAnimSystem` + `GuiStack` 三档动效 + 8 槽合批/FFRT/120Hz 插帧 ✅
- **8 槽多纹理合批**、`TextAtlasCache` 640 上限同帧钉住、`SpriteAtlasManager` FFRT 异步与双帧热页钉住、120Hz `SetRenderAlpha/LerpSnapAxis`（覆盖敌/弹/守卫/火苗/选卡滚动条/浮空移动平台卡片与主角，`>160px` snap）、`SpriteAnimSystem` 1,507 精灵状态机与物理抛落/旋转动效、`GuiStack.gml` 三档 UI 动效（`cfg_ui_anim = 0/1/2`）与 `DrawSprClippedH` 横向硬裁剪及 HMS `GameServiceKit` 场景感知上报全面闭环。

---

## 4. 保留的远期演进项

### 4.1 `Phase4EnemiesB` 个别中后期 BOSS 子阶段深度微调（⏳）
- 当前 43 位 BOSS 已 100% 注册可战、贴图零缺失，且神殿 3 BOSS、火山/魔塔/列车 18 BOSS、雪地 3 BOSS 及 `Phase4EnemiesB` 核心机制（`ufo_mouse` 全场减伤、`thor` + `thor_body`、`beverage_machine`、`medusa`/`awaken_medusa`、`witch_shaman_mouse` 等）均已对齐上游；后续可继续对 `Phase4EnemiesB.cpp` 其余复用轮转骨架的 BOSS 按逐帧 GML 细化专属演出。涉及冻结头 ABI 扩展时需单独审批。

### 4.2 实验室在线工坊 HTTP 下载与 7z 解压（⏳）
- 当前 `TownPanelsUI::RebuildLabStages`（`TownPanelsUI.cpp:4488`）+ `ProgressionSystem::LoadCustomLevelFromJson`（`ProgressionSystem.cpp:3634`）+ `FvmGameApp::LaunchCustomLevel`（`FvmGameApp.cpp:1733`）已支持 **3 个内置模板 + 自动扫描上游 `datafiles/laboratory/*.json` 全部 9 张自定义关卡 + 沙箱 `filesDir/custom_levels/*.json`**（共 ≥12 关滚动浏览并进 `RoomId::Ready` 备战室自由配卡开战）；仅远端服务器在线下载与 7-Zip 压缩包解压保留远期。

### 4.3 ASTC/PBO 极限渲染优化（⏳）
- 已落地：8 槽多纹理合批、精确字节 VBO、FFRT 异步解码、文字 2× 超采样同帧钉住、120Hz 亚帧插值；后续：ASTC 离线输出与回退 WebP、`GpuCapabilities::pboSupported` 探测 + PBO 双缓冲（涉及 `RenderBackend.h` 需 ABI 审批）。

---

## 5. 红线、清理与终验记录

- **冻结接口与历史蓝图 0 diff**：`git diff -- entry/src/main/cpp/game/core/*.h entry/src/main/cpp/engine/AssetPack.h entry/src/main/cpp/engine/RenderBackend.h docs/ARCHITECTURE_BLUEPRINT.md` 输出为空（`docs/ARCHITECTURE_BLUEPRINT.md` 保持 125 行 0 diff）。
- **`-fno-exceptions`**：全仓业务 C++ 源码（排除 `third_party/stb_vorbis.c`）可执行 `throw`/`try`/`catch` 扫描计数为 **0**（仅冻结文件 `engine/AssetPack.cpp:12` 含说明性注释 `no throw/try/catch`）。
- **同根同源 Fork 与上游真源 0 diff**：根目录即 Git 仓库，`main` 父提交 `18269af89857547806b8da63a8edece44a2e1eb0`；上游业务目录 `git diff 18269af89 -- FVM-reborn.yyp objects sprites sounds datafiles options rooms fonts shaders extensions FvmNativeSupport LICENSE CC_BY-NC-SA.txt CHANGELOG.md scripts/skill_init/skill_init.gml` 完全为空。
- **零密钥入库**：入库的 `build-profile.json5` 保持公开脱敏模板（`signingConfigs: []`，0 diff），`build-profile.local.json5` 被 `.gitignore` 忽略且未入库。
- **全量构建与验收计数（2026-12-26 第七轮终验）**：
  - `fvm_headless_tests`：**27 套件 / 12,522 checks / 0 failures / 退出码 0 / 零编译警告**（`/Users/suixin/DevEcoStudioProjects/FVM/tests/build/fvm_headless_tests`）。
  - `verify_assets.py`：**57 项检查 / 0 错误 / 3 警告 / 退出码 0**。
  - 全仓 `spr_*` / `snd_*` / `mus_*` 资源存在性扫描：**100% 命中 `manifest.json`，0 缺失**。
  - HarmonyOS 原生 NDK 与签名 HAP：`arm64-v8a/libfvm_native.so`（54 MB / `56,804,280` 字节），`entry/build/default/outputs/default/entry-default-signed.hap` = **424,973,276 字节**（`entry-default-unsigned.hap` = 424,877,612 字节），构建脚本 `./scripts/build_and_deploy.sh build` 保持脱敏 `build-profile.json5` `0 diff`。
  - 四份更新文档（`README.md`、`PROJECT_CONTEXT_OVERVIEW.md`、`UPSTREAM_TO_CPP_PORTING_REFERENCE.md`、`PORTING_GAP_AND_ROADMAP.md`）全部 `file:line` 锚点与路径存在性 Python 自检：**0 越界、0 缺失路径（0 invalid references）**。
