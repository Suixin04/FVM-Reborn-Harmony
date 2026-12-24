# 《美食大战老鼠：重生》Stage 10 保真审计与演进路线图（PORTING_GAP_AND_ROADMAP）

> **审计基线**：2026-12-25，**Stage 10 同根同源 Git Fork 与开源发布就绪**（上游 `FVM-Reborn` `18269af89` / `v3.2.0` 完整历史晋升仓库根；Stage 8 版本 `3.2.0.0`/多语言/暖金分层图标；Stage 9 全局文字排版/对齐/无描边/防溢出 12 项精修；Stage 10 管线双路径 + `rebuild_assets.sh`/`sync_upstream.sh` + 脱敏 `build-profile.json5` + 本地签名 `build-profile.local.json5` 自动交换/恢复 + 根 `README.md` 与 `docs/UPSTREAM_README.md`）；宿主机 Headless 单测 **19 套件 / 3810 断言 / 0 失败 / 零编译警告**，资产校验 **57 项 / 0 错误 / 3 警告**，均退出码 0；**Stage 10 仅执行无头测试与 `build`，未连接/操作任何模拟器或设备**。  
> **配套文档**：[README.md](../README.md)、[PROJECT_CONTEXT_OVERVIEW.md](PROJECT_CONTEXT_OVERVIEW.md)、[UPSTREAM_TO_CPP_PORTING_REFERENCE.md](UPSTREAM_TO_CPP_PORTING_REFERENCE.md)、[UPSTREAM_README.md](UPSTREAM_README.md)、[ARCHITECTURE_BLUEPRINT.md](ARCHITECTURE_BLUEPRINT.md)（125 行 Phase 0–2 历史架构宪法，保留不改）。  
> **边界说明**：`entry/src/main/cpp/game/core/*.h`、`entry/src/main/cpp/engine/{AssetPack.h,RenderBackend.h}`、`docs/ARCHITECTURE_BLUEPRINT.md` 保持冻结；上游原版业务目录相对 `18269af89` 的 `git diff` 完全为空；`TownPanelsUI.h` 的 `ConfigChangedFn` 原签名保持字节/ABI 兼容；`scripts/build_and_deploy.sh` 的模拟器白名单逻辑未改动，仅增强签名临时交换与自动恢复。

---

## 1. 当前真实基线（Stage 10 实测）

| 维度 | Phase 2 旧蓝图（历史） | Stage 10 当前真实基线 | 证据/锚点 |
| :--- | :--- | :--- | :--- |
| 演进阶段 | 记录 Phase 0–2 验收，Phase 4 待移交 | **Stage 10 收官**：Stage 1–7E 战斗/内容/4399/120Hz 全量合流；Stage 8 元数据 `3.2.0.0`、三语字符串、暖金分层图标与 `startIcon.png`；Stage 9 12 项全局排版/对齐/防溢出精修与 `CleanInk`/`DrawTextAligned`；Stage 10 同根同源 Fork 仓库晋升、管线双路径、`rebuild_assets.sh`/`sync_upstream.sh`、脱敏 `build-profile.json5` + `build-profile.local.json5` 构建护栏、根 README 与文档同步 | `test_battle_core.cpp:4031`（第 19 套件，注册 `:4695`）；`TextAtlasCache.h:42-46/96-108`；`FvmGameApp.cpp:202/327/1326/1479/3598/4409`；`OhosAppHost.cpp:138/464/600/607`；`tests/headless/CMakeLists.txt:49-54`；`scripts/build_and_deploy.sh:4-7` |
| 卡牌/形态/技能 | 84 卡 / 213 形态数据 | **86 卡（219 形态）+ 86×9 技能**（新增 `sea_salt`、`ice_cream_pult`；`UpstreamCardMeta.h` 静态真源 86/219/86，10 加费/7 夜行） | `UpstreamCardMeta.h:46/135/357`；`SnowCards.cpp:37/449`；`DataCatalog.cpp:149`；`Stage1CoreParity` |
| 卡牌/子弹/敌/BOSS | 84 / — / 161 / 40 | **86 卡 / 56 注册子弹 / 172 敌人（43 BOSS）** 无白名单豁免；第 9 章 8 新鼠 + 3 BOSS（`olaf_mouse`/`ice_giant_mouse`/`elsa_mouse`）+ 子实体全部可实例化 | `SnowCards.cpp:449`；`SnowEnemies.cpp:2591`；`test_battle_core.cpp:4031`；`Phase4EnemiesA.cpp:5514`；`Phase4BossesA2.cpp:4903` |
| 地图/关卡/图鉴 | 8 地图 / 157 节点 / 300 关 | **9 地图 / 163 节点（新增 `thunder_snowy` 6 节点）/ 310 关（新增 `snow/*.json` 10 关，哈希零变动）/ 图鉴 86 卡·69 关·125 敌** | `maps.json` 163 节点；`Manifest` 15 组 / 2040 精灵 / 80 音频；`verify_assets.py` 57 项 |
| 纹理图集与资产 | 293 页 / 108 裁剪；约 305.0 MB | **15 个 `tg_*.fvmpak`：308 页 / 108 非方页 / 339,435,859 字节**；`audio.fvmpak` 81 条目 / 49,784,011 字节；**16 包合计 389,219,870 字节**；`tg_pack_snow_mountain.fvmpak` 新增 74 精灵 / 14 页 / 19,417,629 字节 | `verify_assets.py` 实测；`FvmGameApp.cpp:896` 之后雪地预热 `pack_snow_mountain` |
| 源码规模 | 约 4.6 万行 | C++ `.h/.cpp/.c` 72 文件 **66,358 行**；ETS 5 文件 544 行；工具 4 文件 2,102 行；测试 2 文件 4,763 行（`test_battle_core.cpp` 4,699 + CMake 64）；鸿蒙脚本 3 文件 278 行；双 CMake 已接入 `SnowCards.cpp`/`SnowEnemies.cpp` | `entry/src/main/cpp/CMakeLists.txt:29/33`；`tests/headless/CMakeLists.txt:28/32` |
| 宿主机单测 | “9 大类 / 318 断言 0 失败” | **19 套件 / 3810 checks / 0 failures**，退出码 0，零编译警告 | `tests/build/fvm_headless_tests` 实测 |
| 全量资产校验 | “56 项检查 0 错误” | **57 项检查 / 0 错误 / 3 警告**，退出码 0；全仓 C++ `spr_*` 完整字面量 1248 个全部命中 manifest（16 个动态前缀/JSON key 已排除） | `verify_assets.py` 实测；全仓字面量扫描 |
| 签名 HAP 与设备 | 仅历史记录 | `./scripts/build_and_deploy.sh build` 成功（Stage 10 构建前自动临时交换本地签名配置、结束/异常自动恢复脱敏模板）；产出 `entry-default-signed.hap`（约 405M）；**Stage 10 仅构建，未连接/部署/操作任何模拟器或设备** | 本次实测；`scripts/build_and_deploy.sh:4-7` |
| 设备白名单 | 脚本白名单 5559/5561 | `scripts/build_and_deploy.sh` 的 `ALLOWED_EMULATORS` / `FORBIDDEN_EMULATORS` / `is_allowed_or_usb()` 白名单逻辑保持不变；仅执行 `build` 子命令 | `scripts/build_and_deploy.sh:4-7` |

### 本次校验实测原文摘要

**Headless 构建与单测（2026-12-24）**：

```text
[  8%] Built target fvm_stb_vorbis_host
[100%] Built target fvm_headless_tests
[RUN ] Phase4FullContentParity
...
[RUN ] Stage6UpstreamUiAndMenusParity
[ OK ] Stage6UpstreamUiAndMenusParity
[RUN ] Stage7Snowy4399And120HzParity
[ OK ] Stage7Snowy4399And120HzParity
==========================================
3810 checks, 0 failures
```

- **19 套件全部 `[ OK ]`**：原 18 套件 + 第 19 套件 `Stage7Snowy4399And120HzParity`（`test_battle_core.cpp:4031`，注册 `:4695`）。
- `Phase4FullContentParity` 已彻底移除 `kPendingStage7BC` 过渡白名单，86 卡 / 172 敌 / 43 BOSS 全部强制 `HasCard/HasEnemy` 与实例化。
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

**Stage 7E 构建产物核验（仅构建，不操作设备）**：

```text
BUILD SUCCESSFUL in 25 s 811 ms
entry-default-signed.hap: 424,202,132 bytes (405M)
entry-default-unsigned.hap: 424,109,354 bytes
CompileArkTS: passed
```

> 说明：Stage 7E 在 `OhosAppHost` 按 `gameApp_->IsHighFpsInterpEnabled()` 在 `{60,120,120}` 与 `{60,60,60}` 间切换预期帧率（`OhosAppHost.cpp:66-77/164/280`），渲染前设置 `SetRenderAlpha`（`:600`），并在初始化/开关/房间切换调用 `UpdateConfigInfo/UpdateSceneInfo`（`:464/478/607`）。因任务书严格禁止模拟器/设备操作，本轮仅执行 `./scripts/build_and_deploy.sh build`，未部署、启动或抓取日志。

---

## 2. 10 项差距闭环矩阵（Stage 10 基线）

| # | 差距 | 状态 | 代码位置与单测套件 |
| ---: | :--- | :--- | :--- |
| 1 | 底线守卫猫/蟹、判负边界与战损统计 | **✅ 已闭环验证** | `BattleWorld.h:47-66,100-112`；`BattleWorld.cpp:493/523/542/560/984/1054/1095`；`FvmGameApp.cpp:2695/3298/4409`；`Stage1CoreParity` |
| 2 | 战场主角、18 武器、18 宝石与真实 `usedWeaponsOrGems` | **✅ 已闭环验证** | `BattlePlayerSystem.h:23`；`BattlePlayerSystem.cpp:764/914/961/1068/1441/1644/1723`；`FvmGameApp.cpp:1326/2695/4409`；`ProgressionSystem.cpp:2173/2189`；`BattlePlayerSystem` |
| 3 | 叠种升级（`upgrade/target_card`）、动态 `+50` 加价 | **✅ 已闭环验证** | `UpstreamCardMeta.h:135/487`；`BattleWorld.cpp:251-285/327-370/437-458`；`FvmGameApp.cpp:2695/4409`；`Stage1CoreParity` |
| 4 | 夜行卡白昼休眠、咖啡粉 0/1/2 转唤醒且不解除冰冻 | **✅ 已闭环验证** | `GameDataTypes.h:37-45`；`BattleWorld.cpp:402-405`；`Phase4CardsA.cpp:1628-1681`；`UpstreamCardMeta.h:46`；`Stage1CoreParity` |
| 5 | 美味岛 21 卡 0/1/2 转精修 + 86×9 技能等级 | **✅ 已闭环验证** | `DeliciousCards.cpp:1650`；`UpstreamCardMeta.h:357/487`；`DataCatalog.cpp:149`；`BattleWorld.cpp:374-390`；`Stage1CoreParity` / `Stage2DeliciousParity` / `BattlePlayerSystem` |
| 6 | 限时判负、`hp_ratio` 提前刷波、双 BOSS 独立倍率 | **✅ 已闭环验证** | `DataCatalog.cpp:375/421-426/449-477`；`BattleWorld.cpp:887-982/1095-1135`；`FvmGameApp.cpp:1326/4409`；`Stage1CoreParity` |
| 7 | 其余章节部分 BOSS 专属细化（神殿 3 BOSS 已精修） | **✅ Stage 4 18 BOSS + Stage 7C 雪地 3 BOSS 闭环；B 组 19 BOSS ⏳ 远期** | `DeliciousEnemies.cpp:1878`；`Phase4EnemiesA.cpp:5514`；`Phase4BossesA2.cpp:4903`；`SnowEnemies.cpp:1327/1540/2108/2591`；`Stage4All18BossesAndCardsParity` / `Stage7Snowy4399And120HzParity` |
| 8 | PC 存档 v1.4→v1.9 双向无损互导 + ArkTS `DocumentViewPicker` | **✅ 已闭环验证** | `SaveManager.cpp:776/850/1703/1721/1744/2325`；`FvmGameApp.cpp:1400` 附近；`OhosAppHost.cpp:209-226`；`NapiEntry.cpp:194-239`；`NativeBridge.ets:106-121`；`Index.ets:31-42`；`UpstreamSaveMigration` |
| 9 | 实验室在线工坊/下载与 7z 解压 | **⏳ 保留远期** | `TownPanelsUI.cpp` Laboratory 本地 3 模板 + 沙箱 JSON；无在线下载/7z |
| 10 | ASTC/PBO/多纹理合批/FFRT 极限渲染优化 | **✅ 8 槽合批/FFRT/文字钉住/120Hz 插帧已闭环；ASTC/PBO ⏳ 远期** | `GlesRenderer.cpp:13-227/410-432/555/586`；`SpriteAtlasManager.cpp:20-168/342-418/420-484`；`TextAtlasCache.cpp:40-117`；`FvmGameApp.cpp:327-386/4409`；`OhosAppHost.cpp:600` |

### 2.1 Stage 7E 新增闭环（v3.2.0 第 9 章 + 4399 场景 + 120Hz）

| 项目 | 结论 | 代码与回归锚点 |
| :--- | :--- | :--- |
| 上游 v3.2.0 与离线资产重编 | **✅** | `18269af89`（v3.2.0）；`.yyp` 3007 资源；86 卡/219 形态/86 技能、172 敌/43 BOSS、9 地图/163 节点、310 关、15 TextureGroup/80 音频；`packs` 16 包（15 `tg_*` 308 页/108 裁剪/339,435,859 字节 + `audio` 81 条目/49,784,011 字节 = 389,219,870 字节）；`verify_assets.py` 57/0/3 |
| 雪地 2 卡 + 8 敌 + 3 BOSS + 暴风雪 | **✅** | `SnowCards.cpp` `sea_salt`（解冻解石化 + 海盐护盾持续免疫）与 `ice_cream_pult`（首发大雪糕 2× 直击+溅射+冻结）；`SnowEnemies.cpp` 8 新鼠、`olaf_mouse` 50K、`ice_giant_mouse` 80K、`elsa_mouse` 100K 全程 `TargetFeature::Air` + 子实体；`MapHazardSystem.cpp:1031/1042/2683` `snowstorm` 5×5 冻结 60s/减速 120s；`BattleWorld.cpp:258` 占格阻挡普通卡放行 Floating `sea_salt`；炸弹对 BOSS 零灰烬 |
| 雪山地图/港口/先锋波次 | **✅** | `FvmGameApp::TickCampPortModal`（`:1672`）解锁 `thunder_snowy` Lv.20/沙盒并 `campPortCloseCountdown_=2` 两帧防穿透（`StartCampPortRoute` `:388`）；`InjectSnowyPioneerWaves`（`:896`）不改 rawfile 注入 5 波（8 新鼠 + 5 波 BOSS 路由 `olaf_mouse/ice_giant_mouse/elsa_mouse`）；`StartBattle` 雪地 `EnableSnowstorm(5.0/12.0)` 与难度副本 HP ×0.8/1.2；`PrefetchActiveLevelAssets` 预热 `pack_snow_mountain` |
| v3.2.0 场景交互 | **✅** | 港口 `spr_camp_port_snowymountain_btn @(720,250)@1.8`、`camp_port_tip_done` 引导（`:1953/3768`）；五类 `island_notices` 弹窗（`:395/438/472`，`pcMeta["island_notices"]`）；`spr_task_tip@1.6` 任务气泡（`:3327`）；`EditMenu`/实验室微瑕清零；`HandleBackNavigation` 调用 `townPanels_.HandleBack()`（`:1479`）；`tower_cake_35_3` 强制 `"35-3"`（`RenderTowerCake` `:3829` 起）；`RenderBattle` 美杜莎/冻结叠绘（`:4556/4573`） |
| 4399 主城 6 建筑热区 + 强化台 | **✅** | 主城热区表 `FvmGameApp.cpp:202`（魔塔/合成屋/商城/灯塔/背包/任务），`TickMenu` `:1839` 接入，`RenderMenu` `:3598` 仅悬停绘制暖金呼吸高光 + 金色木牌 `"★ 名称 · 点击进入"`；4399 强化台 `ProgressionSystem.h:349-352`（四叶草 `1.0/1.2/1.4/1.8/2.0`、6 星掉星风险、保级保险）与 `TownPanelsUI::TickCraft/RenderCraft`；4 参 `UpgradeCardStar` 保持必成 |
| 120Hz 亚帧插值与 HMS 场景上报 | **✅** | `FvmGameApp.h:60-64` `SetRenderAlpha/GetRenderAlpha/LerpSnapAxis/IsHighFpsInterpEnabled/SetHighFpsInterpChangedCallback`；`.cpp:327-386` 快照与 `SnapshotBattleInterpolation`、`RenderBattle`/`RenderReady` 中点插值及 `>160px` snap、飞火苗/飞卡/飘字连续 `age+(alpha-1)`；`ConfigMenu` `(1160,550)` `"120Hz 平滑插帧"`（`cfg_high_fps_interp` 缺省 true）；`OhosAppHost.cpp:66-77/164/280/464/600/607` 帧率/插帧/房间上报联动；`OhosGamePerformance.h:21-23` 与 `.cpp` 动态 `dlsym` 包/配置/场景（战斗 `7/SIL_LEVEL5`、城镇 `4/SIL_LEVEL3`） |
| 第 19 套件与文档/HAP | **✅** | `Stage7Snowy4399And120HzParity`（`test_battle_core.cpp:4031`，注册 `:4695`）覆盖 5 大类断言；三份文档同步 v3.2.0/19 套件基线且 `file:line` 锚点 0 越界；签名 HAP 424,202,132 字节，仅构建未操作设备 |

### 2.2 Stage 8–10 新增闭环

| 项目 | 结论 | 代码与锚点 |
| :--- | :--- | :--- |
| Stage 8 应用元数据与多语言 | **✅** | `AppScope/app.json5`（`com.suixin.fvm` / `3.2.0.0` / `3020000` / `FVM-Reborn`）；3 份 `oh-package.json5` 均 `3.2.0`；`AppScope` 与 `entry` 三语 `string.json` 键集合一致；`entry/src/main/resources/{base,dark}/element/color.json` 统一 `#14100C`；`OhosAppHost.cpp:138` 版本上报 `3.2.0.0` |
| Stage 8 1:1 分层图标 | **✅** | `background.png` 1024×1024 全不透明暖金放射底（alpha `(255,255)`）；`foreground.png` 上游主标题 760×272 居中（bbox `132,376,892,648`，最小安全边距 `132px`）；`AppScope`/`entry` 双路 `cmp` 字节一致；`startIcon.png` 256×256 圆角合成、角点 alpha 0 |
| Stage 9 全局文字精修 | **✅** | `TextAtlasCache` 新增 `CleanInk` 与 `DrawTextAligned`（`TextAtlasCache.h:42-46/96-108`）；`FvmGameApp.cpp`/`TownPanelsUI.cpp` 12 项精修（任务气泡、4399 热区+铭牌、ConfigMenu、金币右对齐、卡砖去转职、魔塔限宽、背包 `y<=928`、合成屋成功率/四叶草、商城确认、实验室 `(1040,182,1.32)`、EditMenu 胶囊、备战室衬底/雷雪铭牌、战斗 HUD `F3`/波次/BOSS） |
| Stage 10 同根同源 Fork | **✅** | 上游 `18269af89` 完整历史晋升根仓库 `main`；`.git/info/attributes` 保留 `scripts/skill_init/skill_init.gml -text`；上游业务目录 `git diff 18269af89` 为空；`.gitignore` 锚定 `/third_party/` 且 `stb_vorbis.c`/`memory_optimizer.json` 不被忽略 |
| Stage 10 双路径管线与脚本 | **✅** | `tools/port_pipeline/*.py` 与 `tests/headless/CMakeLists.txt:49-54` 自动探测同根/旧 `third_party/FVM-Reborn`；`scripts/rebuild_assets.sh`、`scripts/sync_upstream.sh` 可执行；`convert_audio.py` 支持 `FFMPEG`/`FFPROBE` 探测与逐任务传入 |
| Stage 10 签名脱敏与构建护栏 | **✅** | `build-profile.json5` 入库模板 `signingConfigs: []` 无密钥；`build-profile.local.json5` 被 `.gitignore` 忽略；`scripts/build_and_deploy.sh` 仅增强 `do_build()` 临时交换 + `restore_build_profile()` + `trap EXIT INT TERM`，构建结束后脱敏版自动还原；白名单逻辑未改 |

---

## 3. 已闭环项验收明细

### 3.1 差距 1：守卫猫/蟹与战损统计 ✅
- `RowGuardState{Idle,Awake,Attack}`、`RowGuard`、`EnableRowGuards`、`SpawnExtraRowGuard`、`GetRowGuards`、`GetCatLossCount`、`GetCardLossCount`、`DestroyCardsInCellByEnemy` 等见 `BattleWorld.h:47-66,100-112`。
- 57 项 `ignore_list` + 9 项 `target_ignore`、120px 唤醒/秒杀、`Idle→Awake→Attack` 计时、冲锋越界离场，额外守卫 `canLoss=false` 不计猫损，均位于 `BattleWorld.cpp:493/523/542/984`。
- 判负边界 `545.0f`（`kGridOffsetX-150`）、`mouse_train_1` 不判负、同行 120px 存活守卫保护、`hercules/thor/war_god` 无视猫保护，见 `BattleWorld.cpp:1095-1135`；`CleanupDeadEntities` 仅对 `hp<=0 && !invincible` 计 `cardLoss`（`BattleWorld.cpp:1054-1062`）。
- 回归：`Stage1CoreParity` / `Stage2DeliciousParity` / `Stage7Snowy4399And120HzParity`。

### 3.2 差距 2：战场主角 + 18 武器 + 18 宝石 ✅
- `BattlePlayerSystem`（`BattlePlayerSystem.h:23`；`.cpp` 1,867+ 行）：`ResetForBattle`（`:764`）、两栖 `DeployAt`（`:914`，水格免费补 `wooden_plate`、`canShovelRemove=false`、HP 公式/回血/阵亡 `ForceDefeat`）、`FireMainWeapon`（`:1441`）、`FireSuperWeapon`（`:1644`）、`ExecuteActiveGem`（`:1068`）、`Render`（`:1723`）；`FvmGameApp::StartBattle`（`:1326`）依次调用；`TickBattle`（`:2695`）支持暂停中部署与 `BattlePlayerSystem::Step` 同步。
- 3 宝石槽 API `EquipWeaponGemAtSlot/GetEquippedWeaponGemAtSlot`（`ProgressionSystem.cpp:1776/1817`）与 Stage 7D `GetGemStatLines`（`ProgressionSystem.h:327`）；回归：`BattlePlayerSystem` / `Stage1CoreParity` / `UpstreamSaveMigration` / `Stage7Snowy4399And120HzParity`。

### 3.3 差距 3：叠种升级 + 动态 `+50` 加费 ✅
- `UpstreamCardMeta.h` 86 卡/219 形态（`kCards`/`kShapes`/`kSkills`）、10 项 `plus_card_shape` 阈值与 7 项夜行阈值；`BattleWorld::CanPlaceCard/SpawnCardDirect`（`BattleWorld.cpp:251-370`）支持 upgrade 替换且不计 `cardLoss`；`GetEffectiveSlotCost`（`:437-458`）动态 +50。

### 3.4 差距 4：白昼休眠与咖啡粉唤醒 ✅
- `UpstreamCardMeta.h` 7 项 `nocturnalWakeShape`；`BattleWorld::SpawnCardDirect`（`BattleWorld.cpp:402-405`）白昼休眠；`Phase4CardsA.cpp:1628-1681` `CoffeeGroundsCard` 0/1/2 转同格/3×3/全屏唤醒且不清目标 `frozenTimer/isFrozen`。

### 3.5 差距 5：美味岛 21 卡精修 + 86×9 技能 ✅
- `DeliciousCards.cpp:1650` 21 卡精修；`kSkills`（`UpstreamCardMeta.h:357`）86×9；`BattleWorld::SpawnCardDirect` 单次技能缩放；第 9 章 `SnowCards.cpp` 2 卡 + `SnowEnemies.cpp` 8 鼠/3 BOSS/子实体全量注册；回归 `Stage1CoreParity` / `Stage2DeliciousParity` / `Stage7Snowy4399And120HzParity`。

### 3.6 差距 6：限时/波次/双 BOSS ✅
- `DataCatalog::LoadLevel`（`DataCatalog.cpp:375/421-426/449-477`）帧数单位与双 BOSS 独立倍率；`BattleWorld` 限时判负/提前刷波（`:887-1135`）；回归 `Stage1CoreParity`。

### 3.7 差距 8：PC 存档双向互导与 ArkTS 文件选择器 ✅
- `SaveManager.cpp:776/850/1703/1721/1744/2325` 双向无损迁移；`FvmGameApp::ImportExternalSaveJson/ExportSaveUpstreamV19Json`；`OhosAppHost.cpp:209-226` 活跃槽兜底；`NapiEntry.cpp:194-239` TSFN；`Index.ets:31-42` `DocumentViewPicker`/`onBackPress`；回归 `UpstreamSaveMigration`。

### 3.8 Stage 4 全量 18 BOSS + 17 子实体与 Stage 7C 雪地 3 BOSS ✅
- `Phase4EnemiesA.cpp:5514` + `Phase4BossesA2.cpp:4903` 18 BOSS + 17 子实体；`SnowEnemies.cpp:1327/1540/2108` 雪地 3 BOSS（Olaf 50K / IceGiant 80K / Elsa 100K 全程 Air）+ 子实体；回归 `Stage4All18BossesAndCardsParity` / `Stage7Snowy4399And120HzParity`。

### 3.9 Stage 5–7 渲染/平台性能与 120Hz 插帧闭环 ✅
- **8 槽多纹理合批**、`TextAtlasCache` 640 上限同帧钉住、`SpriteAtlasManager` FFRT 异步与紧邻上一帧热页钉住保持（`GlesRenderer.cpp` / `TextAtlasCache.cpp` / `SpriteAtlasManager.cpp`）；Stage 7E 新增 `SetRenderAlpha/LerpSnapAxis` 亚帧插值（`FvmGameApp.cpp:327-386/4409`）、`SnapshotBattleInterpolation` 覆盖敌人/子弹/行守卫/掉落火苗/选卡滚动条、`>160px` snap 防拉丝；`OhosAppHost.cpp:464/600/607` 帧率切换、渲染 alpha、HMS 场景上报联动；`OhosGamePerformance.cpp` 动态符号可选解析、缺失优雅日志；回归 `Stage5AsyncAtlasAndBackNavParity` / `Stage6UpstreamUiAndMenusParity` / `Stage7Snowy4399And120HzParity`。

---

## 4. 保留的远期演进项

### 4.1 其余章节部分 BOSS 专属细化（⏳）
- 已闭环：美味岛神殿 3 BOSS + 4 子实体（`DeliciousEnemies.cpp:1878`）；Stage 4 火山/魔塔/列车 18 BOSS + 17 子实体（`Phase4EnemiesA.cpp:5514`、`Phase4BossesA2.cpp:4903`）；Stage 7C 雪地 3 BOSS + 子实体（`SnowEnemies.cpp:1327/1540/2108`）。
- 剩余：`Phase4EnemiesB.cpp` 19 BOSS（含 `MachineSharkBossBase` 双形态）仍复用通用轮转骨架；后续按章节细化为多阶段/多部件状态机。涉及冻结头 ABI 扩展时需单独审批。

### 4.2 实验室在线工坊与 7z 解压（⏳）
- 当前仅 3 个内置 JSON 模板 + 沙箱 `filesDir/custom_levels/workshop_custom_1.json`（`TownPanelsUI.cpp` Laboratory + `ProgressionSystem::LoadCustomLevelFromJson`）；未接在线下载与 7-Zip 解压。

### 4.3 ASTC/PBO 极限渲染优化（⏳）
- 已落地：8 槽多纹理合批、精确字节 VBO、FFRT 异步解码、文字 2× 超采样同帧钉住、120Hz 亚帧插值；后续：ASTC 离线输出与回退 WebP、`GpuCapabilities::pboSupported` 探测 + PBO 双缓冲（涉及 `RenderBackend.h` 需 ABI 审批）。

---

## 5. 红线、清理与校验记录

- **`-fno-exceptions`**：所有 Stage 7E 修改/D 新增的 C++（含测试）零 `throw`/`try`/`catch`（含注释）；全仓 `entry/src/main/cpp/ --exclude-dir=third_party` 扫描仅命中冻结 Phase 2 文件 `engine/AssetPack.cpp:12` 的说明性注释 `no throw/try/catch`（未改动该文件），无可执行异常语法。
- **临时目录清理**：已执行 `rm -rf /tmp/fvm_build_7b /tmp/fvm_build_7c /tmp/fvm_build_7d /tmp/OhosGamePerformance.o` 并确认路径不存在；未写入共享预期外产物，仅按任务书构建 `tests/build/` 与 `entry/build/`。
- **同根同源 Fork 与上游基线**：根目录即 Git 仓库，`main` 父提交 `18269af89857547806b8da63a8edece44a2e1eb0`；上游业务目录 `git diff 18269af89 -- FVM-reborn.yyp objects sprites sounds datafiles options rooms fonts shaders extensions FvmNativeSupport LICENSE CC_BY-NC-SA.txt CHANGELOG.md scripts/skill_init/skill_init.gml` 为空；`third_party/` 已移除。
- **零密钥入库**：入库的 `build-profile.json5` 为公开脱敏模板（`signingConfigs: []`），`build-profile.local.json5` 被忽略且未暂存；暂存内容无签名证书/密钥库文件与任何非空签名口令字段；文档、源码与日志不含签名口令/证书私钥。
- **Stage 7E 全量校验**：
  - `fvm_headless_tests`：**19 套件 / 3810 checks / 0 failures / 退出码 0 / 零编译警告**（`/Users/suixin/DevEcoStudioProjects/FVM/tests/build/fvm_headless_tests`）。
  - `verify_assets.py`：**57 项检查 / 0 错误 / 3 警告 / 退出码 0**。
  - 全仓 `spr_*` 存在性扫描：**1248 个完整精灵字面量全部命中 manifest，0 真实缺失**（16 个动态前缀/JSON key 已区分）。
  - 签名 HAP：`entry/build/default/outputs/default/entry-default-signed.hap` = **424,202,132 字节**（`entry-default-unsigned.hap` = 424,109,354 字节），仅 `./scripts/build_and_deploy.sh build`，**未操作模拟器/设备**。
  - 三份文档 `file:line` 引用 Python 自检：**0 越界（0 invalid references）**。
- **Sync Fork 就绪**：`upstream` 指向 `Spring-SG/FVM-Reborn`，`origin` 指向 `git@github.com:Suixin04/FVM-Reborn-Harmony.git`，可通过 `./scripts/sync_upstream.sh` 一键拉取合并上游并执行离线资产重建与 Headless 回归。
