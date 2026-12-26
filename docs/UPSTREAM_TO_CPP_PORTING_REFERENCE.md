# 上游 FVM-Reborn → 鸿蒙 C++17 移植参考字典（UPSTREAM_TO_CPP_PORTING_REFERENCE）

> **用途**：把同根同源上游 `FVM-Reborn`（GameMaker，`v3.2.0` / `18269af89857547806b8da63a8edece44a2e1eb0`，现位于仓库根目录；离线管线亦兼容旧 `third_party/FVM-Reborn` 布局）的数据、机制、实体与脚本，1:1 对映到当前 HarmonyOS C++17 实现，并给出标准扩展范式。  
> **配套文档**：[PROJECT_CONTEXT_OVERVIEW.md](PROJECT_CONTEXT_OVERVIEW.md)（工程全景与实测基线）、[PORTING_GAP_AND_ROADMAP.md](PORTING_GAP_AND_ROADMAP.md)（保真审计闭环与路线图）、[ARCHITECTURE_BLUEPRINT.md](ARCHITECTURE_BLUEPRINT.md)（Phase 0–2 历史架构宪法，125 行保留不改）。  
> **事实准绳**：本文所有数量、ID、行号均来自 2026-12-26 同根同源仓库终验实测（Headless **27 套件 / 12,522 断言全绿**）；上游原版业务目录保持与 `18269af89` 逐字节一致（`git diff` 为空），未做任何修改。

---

## 1. 上游 `FVM-Reborn` 工程解剖（同根同源 Fork 布局）

### 1.1 仓库基线

| 项目 | 值 |
| :--- | :--- |
| 路径 | 仓库根 `/Users/suixin/DevEcoStudioProjects/FVM`（同根同源 Git Fork；上游 `FVM-reborn.yyp`、`objects/`、`sprites/`、`sounds/`、`datafiles/`、`scripts/`、`tools/` 等直接位于根目录，`third_party/` 已移除） |
| 远端 | `upstream` = `Spring-SG/FVM-Reborn`（`https://github.com/Spring-SG/FVM-Reborn.git`）；`origin` = `git@github.com:Suixin04/FVM-Reborn-Harmony.git` |
| 当前提交 | 上游基线 `18269af89857547806b8da63a8edece44a2e1eb0`（tag **`v3.2.0`**，`docs: 更新日志补入本轮修复并同步版本号至 3.2.0.0`）；本 Fork 在 `main` 上以此提交为父提交追加鸿蒙原生工程 |
| 引擎 | GameMaker（README 记录开发 runtime `2024.14.4.x`，仅 Windows 平台） |
| 许可 | 代码 GPL-3.0；自制贴图/文案 CC BY-NC-SA；原版素材版权属欢乐互娱，仅非商用学习交流 |
| 入口工程 | `FVM-reborn.yyp`（GameMaker 伪 JSON，含尾随逗号，需宽松解析） |

### 1.2 `.yyp` 资源明细（3,007 项，v3.2.0）

`FVM-reborn.yyp` 的 `resources[]` 共 **3,007** 项：

| 类别 | 数量 | 说明 |
| :--- | ---: | :--- |
| 精灵（sprites） | 2,040 | 映射到 **15 个 TextureGroup**：`Default`、`enemy_delicious`、`enemy_volcanic`、`cards`、`effects`、`UI`、`player`、`maps`、`bullet`、`enemy_tower`、`enemy_floating`、`pack_undersea_vortex`、`pack_explore_camp`、`pack_desert_trip`、**`pack_snow_mountain`（v3.2.0 新增）**；动画帧段与 `flash_speed` 由 `SpriteAnimSystem.cpp`（1,507 精灵状态机表）1:1 驱动 |
| 对象（objects） | 636 | 含 `obj_card_parent`、`obj_enemy_parent`、`obj_bullet_parent`、`obj_battle`、`obj_cat`、`obj_player_character`、雪地 2 卡 + 8 鼠 + 3 BOSS 及子实体 |
| 脚本（scripts） | 223 | Scribble 库 + `GuiStack` 三档 UI 动效 + 业务脚本；v3.2.0 含 `card_unlock_table`、`info_island_level_reward`、`gem_stat_info`、`task_tip`、`task_cat_notice`、`island_notice`、`camp_port_tip`、`snowstorm` 等 |
| 音频（sounds） | 80 | 3 个 AudioGroup；新增 `mus_snow_mountain_daytime/night/boss`，打包入 `audio.fvmpak`（81 条目 = 80 OGG + 1 manifest） |
| 着色器（shaders） | 12 | 9 个 Scribble 内部着色器 + 3 个自定义：`hit_effect`、`hit_effect_2`、`ClipRRectShader` |
| 字体（fonts） | 7 | 鸿蒙侧由 `OH_Drawing` + `HarmonyOS Sans SC/Digit` 2× 超采样光栅化 |
| 房间（rooms） | 7 | `room_init`、`room_menu`、`room_map`、`room_tower_cake`、`room_ready`、`room_battle`、`room_laboratory` |
| 扩展（extensions） | 2 | `TextureEncode`、`WindowsNative` |

### 1.3 `datafiles/` 明细（324 项，v3.2.0）

| 子目录/文件 | 数量 | 说明 |
| :--- | ---: | :--- |
| `datafiles/level_data/` | 311 | **310 个关卡 JSON**（`root 32`、`camp 12`、`desert 18`、`floating 30`、`snow 10`、`tower 142`、`undersea 18`、`volcanic 48`）+ 1 个 0 字节提示标记文件 |
| `datafiles/laboratory/` | 10 | **9 个实验室自定义关卡 JSON**（`baiguiyexing.json`、`shendianjihui.json`、`tower-7-2_hard.json`、`tower-9-2_hard.json`、`tower-30-2_hard_a.json`、`tower-32-2_hard.json`、`tower-34-2_hard_a.json`、`tower-35-2_hard.json`、`tower-35-2_hard_a.json`）+ 1 个提示标记 |
| `datafiles/native/` | 2 | `FvmNativeSupport.dll`、`7z.dll`（Windows 原生动态库） |
| `datafiles/scribble_license.txt` | 1 | Scribble 字体渲染库许可声明 |

> 说明：离线管线不将 `native/` 复制到 `rawfile/`；C++ 猫博士实验室 `TownPanelsUI::RebuildLabStages`（`TownPanelsUI.cpp:4488`）支持自动扫描加载同仓 `datafiles/laboratory/*.json`（及 `rawfile/data/laboratory/*.json`）全部 9 张上游关卡 + 3 个内置模板 + 沙箱 `filesDir/custom_levels/*.json`（见差距 #9）。

### 1.4 `FvmNativeSupport/` 与 `tools/`

- **`FvmNativeSupport/`**：Windows 原生扩展动态库源码工程（Visual Studio `.slnx/.vcxproj`），核心文件 `archive_extractor.{h,cpp}`（基于 7-Zip 解压实验室工坊压缩包），构建产物即 `datafiles/native/FvmNativeSupport.dll` 与 `7z.dll`。
- **`tools/`（上游 8 个辅助脚本，合计 1,350 行；另含 `tools/port_pipeline/` 鸿蒙离线管线 4 个脚本 2,102 行）**：`build.bat`（410 行）、`check_included_files.py`（116 行）、`enable_bc7.py`（68 行）、`enemy_mask_to_rect.py`（228 行）、`fill_cucur_pyramid_hard.py`（102 行）、`gen_card_unlock_table.py`（170 行）、`gen_level_hashes.py`（149 行）、`gen_sprite_trim.py`（107 行）。

### 1.5 上游核心数据规模（v3.2.0，与 `rawfile/data/` 一一对应）

| 表 | 数量 | 上游来源脚本/目录 |
| :--- | ---: | :--- |
| 卡牌 | 86（219 形态：17 单形态 / 5 双形态 / 64 三形态） | `cards_init/cards_init.gml`（含 `sea_salt`、`ice_cream_pult`） |
| 卡槽精灵/对象映射 | 86 | `slots_init/slots_init.gml` |
| 技能表 | 86 卡 × 9 级 | `skill_init/skill_init.gml` |
| 敌人 | 172 | `enemy_init/enemy_init.gml`（含 8 常规雪山鼠 + 子实体） |
| BOSS | 43 | `boss_init/boss_init.gml`（含 `olaf_mouse`、`ice_giant_mouse`、`elsa_mouse`） |
| 地图与节点 | 9 地图 / 163 节点 | `maps_init/maps_init.gml`（含 `thunder_snowy` 雷雪探险 6 节点） |
| 关卡文件 / 哈希 | 310 / 310 | `datafiles/level_data/**`、`scripts/level_hashes/level_hashes.gml` |
| 武器 / 宝石 | 18 / 18 | `weapons_init/weapons_init.gml` |
| 时装 | 26（12 卡 + 14 玩家） | `attire_init/attire_init.gml` |
| 食神谱 | 30（3 档 × 10） | `cookbook_init/cookbook_init.gml` |
| 商店商品 | 77 | `shop_init/shop_init.gml` |
| 任务 | 93 | `task_init/task_init.gml` |
| 情报岛 | 卡 86 / 关 69 / 敌 125 描述 | `info_island_init/`、`levels_init/`、`enemy_info_island_init/` |
| 合成规则 | 100% 确定性卡牌升星 + 宝石升级 + 3 合 1 | `craft_rule_init/craft_rule_init.gml` |
| 卡片解锁途径 / 进阶叠种表 | 63 条（回退 `"商店购买"`）/ 10 项 | `card_unlock_table/card_unlock_table.gml`、`plus_card_init/plus_card_init.gml` |

---

## 2. GML → C++17 核心机制与数值/坐标 1:1 映射表

### 2.1 网格常量与坐标转换

| 常量/函数 | 上游 GML | C++17 | 说明 |
| :--- | :--- | :--- | :--- |
| 逻辑视口 | `room_width=1920` / `room_height=1080` | `kLogicalWidth=1920.0f`、`kLogicalHeight=1080.0f`（`engine/RenderBackend.h:9-10`） | 任意物理表面按 16:9 letterbox 缩放并反算输入 |
| 逻辑频率 | `option_game_speed=60` | `kLogicHz=60`、`kLogicDt=1/60s`（`RenderBackend.h:11-12`） | 固定步长累加器，每逻辑 Tick 内 1x/2x 重复执行 `Step()` |
| 网格原点 | `global.grid_offset_x = 695`、`global.grid_offset_y = 228` | `kGridOffsetX=695.0f`、`kGridOffsetY=228.0f`（`RenderBackend.h:15-16`） | 完全一致 |
| 单元格尺寸 | `global.grid_cell_size_x = 107`、`global.grid_cell_size_y = 116` | `kGridCellSizeX=107.0f`、`kGridCellSizeY=116.0f`（`RenderBackend.h:17-18`） | 完全一致 |
| 默认盘面 | 9 列 × 7 行（关卡 `map_cols`/`map_rows` 可覆盖） | `LevelConfig.mapCols=9`、`mapRows=7`；加载时 `clamp(cols,1,15)` / `clamp(rows,1,10)`（`DataCatalog.cpp:372`） | 上限 15×10 与解析防护 |
| 世界→网格 | `get_grid_position_from_world` | `col = floor((wx - 695) / 107)`，`row = floor((wy - 228) / 116)`，`valid = IsInsideGrid(col,row)`（`BattleWorld.cpp:369-377`） | 均使用 `floor` 向下取整 |
| 网格→世界 | `get_world_position_from_grid` | `x = 695 + col*107 + 53.5`，`y = 228 + row*116 + 58.0`（`BattleWorld.cpp:379-384`） | 返回单元格中心点 |

### 2.2 深度排序（GameMaker `depth` 语义）

- **语义**：GameMaker 中 `depth` **数值越大越靠后（先画）**，数值越小越靠前（后画覆盖）。`SpriteDrawCmd::depth` 注释见 `engine/RenderBackend.h:101`。
- **C++ 实现**：`GlesRenderer::EndFrame` 对整帧命令执行 `std::stable_sort`，比较器 `a.depth > b.depth`（降序）。
- **实体默认深度公式**：
  - 卡牌：`depth = -(row * 45.0f) - layer * 2.0f`（`BattleWorld.cpp:655`；主角手持主武器为 `pDepth - 1.0f`，`BattlePlayerSystem.cpp:2102` 起）；
  - 敌人：`depth = -10.0f - row * 45.0f`（`BattleWorld.cpp:1045`）；
  - 子弹：`BulletBase::depth = -10.0f`（`EntityBase.h:151`）；
  - 地图对象：`MapObjectBase::depth = 20.0f`（`EntityBase.h:195`）；
  - 战斗场景地图、行守卫、特效与前景 HUD 按层在 `FvmGameApp::RenderBattle`（`FvmGameApp.cpp:5825`）提交。

### 2.3 卡牌层级、铲除/啃食优先级、爬梯与动态模仿映射

上游 `obj_battle/Create_0.gml` 层级映射：

| 上游 `global.plant_layers` 键 | 上游值 | 含义 | C++ `CardLayer` | 映射说明 |
| :--- | ---: | :--- | :--- | :--- |
| `normal` | 0 | 普通植物 | `Main = 1` | 主层 |
| `shield_inner` / `shield_outer` | 1 / 3 | 护罩内外侧 | `Overlay = 2` | 瓜皮护罩/国王包未吃满叠层 |
| `lilypad` | 2 | 莲叶/木盘类 | `Base = 0` | 水面载体/地基；仅水面放置且每格一个 |
| `coffee` | 4 | 咖啡粉/棉花糖/冰激凌/苏打气泡/海盐/幻幻鸡变身烟雾 | `Floating = 3` | 独立 Floating 层；跳过啃食与 BOSS 秒杀 |

- **铲除顺序（`global.shovel_order`）**：严格对齐上游 `objects/obj_battle/Create_0.gml:113-114` & `obj_shovel_slot/Step_0.gml:90-104` 的 `["normal","shield","shield_outer","lilypad","coffee"]`！C++ `BattleWorld::ShovelCell`（`BattleWorld.cpp:815`）与 `FvmGameApp::TryExecutePlantOrShovel`（`FvmGameApp.cpp:3341`）均按 **`Main(1) -> Overlay(2) -> Base(0) -> Floating(3)`** 查找首个 `canShovelRemove == true && cardId != "player"` 的存活卡片（南瓜罩/瓜皮内有主卡时**先铲内部 `Main` 主卡，再铲外层 `Overlay` 护罩**；同格有主角和木盘底座时允许铲底座但绝不铲主角），按 `std::lround(baseCost * ratio)` 返还火苗；`cfg_replace_place` 替换放置调用 `SpriteAnimSystem::ReplaceCardAtLayer`（`BattleWorld.cpp:2067`）仅替换同 `CardLayer` 旧卡；且任何已受伤的非无敌卡（`hp < maxHp && !invincible`）在被铲除、同层替换或升级销毁时均按 `obj_card_parent/Destroy_0.gml:2-4` 计入 `++cardLossCount_`（满血铲除不计损）。
- **啃食/索敌顺序（`global.eat_order`）与梯子翻越**：严格对齐 `["shield","shield_outer","normal","lilypad"]`；`EnemyBase::OnStep` 的 `findTarget`（`EntityBase.cpp:1051`）跳过 `Floating` 与普通鼠跳过 `dwarf`，按 `Overlay(2) -> Main(1) -> Base(0)` 优先啃护罩且在 `EnemyState::Attack` 每帧动态重评（中途套瓜皮立即改啃护罩）。普通陆行鼠（`canUseLadder && !isBoss && moveSpeed > 0 && feature == Land`）遇到 `cell->hasLadder` 时沿本行 40px 高正弦弧线以 `2px/frame` 爬梯越过植物（`EntityBase.cpp:976-987`，植物零受伤）。
- **放置规则、叠种与幻幻鸡 `prev_place_id`**：`BattleWorld::CanPlaceCard`（`BattleWorld.cpp:406`）、`SpawnCardDirect`（`:556`）、`PlaceCardFromSlot`（`:669`）、`GetEffectiveSlotCost`（`:769`）除处理 10 项 `plus_card_map` 动态 `+50`、upgrade 同层替换、单次 `ComputeSkillRatio` 缩放与 7 项白昼休眠外，还按 `obj_card_slot` 追踪每局最近从卡槽放置的非 `["ice_cream","magic_chicken"]` 卡片 `prev_place_id`（`SpriteAnimSystem::GetBattlePrevPlacedCardId` `:2077`）：`magic_chicken` 卡槽耗火动态取 `prev_place_id` 耗火（含 `+50` 递增）、冷却取 `max(810, prevCooldown)`、放置层与地形委托 `prev_place_id` 校验（`prev_place_id == ""` 时卡槽置灰禁放），种下后驻留 `Floating` 层完整播满 29 帧（145 tick，第 74 tick 变出目标卡）烟雾消散动画（`Phase4CardsB.cpp:2151`）。`CoffeeGroundsCard`（`Phase4CardsA.cpp:2244`）只置 `awakeBuffTimer`，由 `CardBase::OnStep`（`EntityBase.cpp:731`）完整驱动 `Sleep -> Awake -> Idle` 唤醒帧过渡且不清冰冻。

### 2.4 伤害类型、全场减伤与弹体碰撞完整矩阵

权威实现：`entry/src/main/cpp/game/core/EntityBase.cpp:1122-1217`（`EnemyBase::OnTakeDamage`）。总体规则：
- 入口守卫：`!alive || hp <= 0 || amount <= 0` 直接返回 `0`；随后对 `!isBoss` 统一查询飞碟鼠技能 3 全场减伤 `QueryActiveUfoDamageReduction(world)`（`EntityBase.cpp:1127`、`Phase4EnemiesB.cpp:6577`，`amount *= (1.0f - red)`，对齐 `obj_enemy_parent/Other_10.gml:3-5`），并置 `flashValue = kHitFlash = 150`。
- `Normal / Lobbed / Pierce` 返回含护盾/头盔吸收量；`TrueDamage/Fire/Ice/Ash` 返回实际对本体 HP 扣减量。

| `DamageType` | 前盾 `shieldHp` | 头盔 `helmetHp` | 本体 `hp` | 附加状态 | 备注 |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `Normal` | 先吸收，溢出继续 | 再吸收，溢出继续 | 最后扣减 | — | 顺序：前盾 → 头盔 → 本体 |
| `Lobbed` | **绕过**（不扣） | 吸收，溢出到本体 | 扣剩余 | — | 投掷类 |
| `Pierce` | **绕过** | 吸收，溢出到本体 | 扣剩余 | — | 穿透/激光/喷雾 |
| `TrueDamage` | **无视** | **无视** | 直接扣 `amount` | — | 真实伤害（含全系炸弹对 BOSS 零灰烬真伤、樱桃布丁食谱反伤） |
| `Fire` | **绕过** | **绕过** | 直接扣 `amount` | 清除 `iceTimer/isSlowdown/frozenTimer/isFrozen`（若原为冰冻则触发 `snd_mouse_unfreeze` 与破冰特效） | 解冻/驱散减速 |
| `Ice` | 若 `shieldHp > 0` **完全格挡**：返回 `0` | — | 无护盾时扣 `amount` | `iceTimer = 600`（10 秒 @60Hz），`isSlowdown = true` | 房东鼠/泳圈蝴蝶鼠前盾免疫冰弹 |
| `Ash` | 若 `ashProof=true` 返回 `0` | — | 否则直接扣 `amount`（无视盾/盔） | 配合 `NotifyEnemyAshKilled` 播灰烬不播倒地尸体 | 秒杀/灰烬类 |

补充：
- **子弹碰撞与增益管线（`BulletBase::OnStep`，`EntityBase.cpp:1246-1389`）**：完整支持同格火盆 `collidesBrazier` 点燃（单火盆防重计、第 0 行边界对齐，冰弹两阶解冻→点燃 + `snd_bullet_burnt`）、樱桃布丁 `collidesBounce` 反弹、果挞 `usesAtkBonus`（仅对 `usesAtkBonus == true` 投手弹按 0/1/2 转范围取最高单卡 `atk` 加成，绝不累乘或强改 `false` 弹体）、障碍物 `collidesObstacle`（阻挡陆地平射弹，豁免棺材/钻石/冰刺等可射击占格子体），以及 `can_hit` 目标特征过滤（对空、未照亮隐身幽灵鼠、潜行潜水鼠、地下鼹鼠、未受控街舞鼠闪避与受控命中）。

### 2.5 关卡哈希校验算法（GML ↔ Python ↔ C++）

三方实现**逐位一致**：
- C++：`entry/src/main/cpp/engine/LevelIntegrity.h:12-53`
- GML：`scripts/level_integrity/level_integrity.gml:25-70`
- Python：`tools/gen_level_hashes.py:55-88` 与 `tools/port_pipeline/extract_tables.py:416-445`

步骤：连续剥离尾部 `\x00` → 初始化 `h1=0x811C9DC5, h2=0x9E3779B9, count=0` → 跳过空白 `0x20/0x09/0x0A/0x0D` 后逐字节混合并累加 `count` → `h1 += count; h2 ^= count;` → 输出 16 位小写十六进制。测试向量：`cookie_island.json` 哈希为 **`f4510af903ca79fc`**（`tests/headless/test_battle_core.cpp:349`）。`DataCatalog::LoadLevel` 在 `verifyHash=true` 时校验哈希（`DataCatalog.cpp:325-343`），310 关 0 差异。

### 2.6 核心子系统与历次保真演进映射

#### 2.6.1 `UpstreamCardMeta.h`（86 卡 / 219 形态 / 10 加费 / 7 夜行 / 86×9 技能）
- 纯头文件只读静态表，由 `DataCatalog.cpp:149` 调用 `ApplyUpstreamCardMeta(def)`（`UpstreamCardMeta.h:487/:517`）：`kCards[86]`（`:46`）、`kShapes[219]`（`:135`）、`kSkills[86]`（`:357`）。

#### 2.6.2 `RowGuard` 行守卫状态机（`obj_cat`）
- 定义于 `BattleWorld.h:47-66, 100-112`，实现于 `BattleWorld.cpp`：`EnableRowGuards`（`:875`）、`SpawnExtraRowGuard`（`:905`，`canLoss=false`）、`GetCatLossCount`（`:924`）、`StepRowGuards`（`:1789`）。
- 完整对齐 `obj_cat/Create_0.gml` v3.2.0 **全部 61 项 `ignore_list` 与 10 项 `target_ignore`**，命中敌人时按 `obj_knock_back_effect` 锁定受击瞬间单帧 `animIndex` 以 `(vx ∈ [22,25], vy ∈ [-25,-22], -10°/f)` 旋转击飞（消除整张 37 帧鼠图假轮播）；帧号由 `SpriteAnimSystem::ComputeRowGuardFrame`（`SpriteAnimSystem.cpp:2512`）驱动。

#### 2.6.3 `BattlePlayerSystem`（两栖主角 `1.6x` + 12 主武帧锁渲染 + 18 武器 + 18 宝石）
- `BattlePlayerSystem`（`BattlePlayerSystem.h:23`，208 行；`.cpp` 2,365 行）由 `FvmGameApp::StartBattle`（`FvmGameApp.cpp:1803`）调用 `ResetForBattle`（`BattlePlayerSystem.cpp:1036`）初始化；真实 UI 入战传 `StartBattle(true)` 进入开局暂停放置门禁。
- **两栖部署与免费木盘**：`CanDeployAt/DeployAt`（`BattlePlayerSystem.cpp:1177/1192`）对齐 `objects/obj_player_character/Mouse_53.gml:27-30`，点在空水格时自动于同格 `Base` 层免费生成 `wooden_plate`，生成 `PlayerCard`（`BattlePlayerSystem.cpp:274`，`canShovelRemove=false`，受击 600 帧后每帧 +1 HP，阵亡 `ForceDefeat`）。
- **原版 `1.6x` 缩放与主武器帧 100% 锁相**：`Render`（`BattlePlayerSystem.cpp:2102`，签名 `BattlePlayerSystem.h:49` 支持传入 `camShakeX/Y` 与移动平台 `interpPlayerX/Y`）严格对齐 `obj_player_character` 与 12 把主武器 `Create_0.gml`——主角与 11 把手持主武器统一 **`1.6f` 缩放**、绘制于 **`(playerDrawX - 10.0f, playerDrawY - 100.0f)`**、`depth = pDepth - 1.0f`（`ice_gun` 1:1 对应 `1.8f` 与 `playerDrawY - 110.0f`），主武器帧直接取 `clamp((int)player->animIndex, 0, 13)`（`0..7` 待机、`8..13` 开火，冰冻暂停与减速双倍帧长自动 100% 同步）；副武器护盾与超武对齐上游 `image_alpha = 0` 纯逻辑控制器（零悬浮图标、零人工后坐）。
- **精确枪口与宝石 HUD**：`FireMainWeapon`（`BattlePlayerSystem.cpp:1755`）与 `FireSuperWeapon`（`:2017`）逐把对齐各武器 `Other_11.gml` 枪口偏移（含波塞冬/榴弹炮 Y 轴与第 0 行火盆点火校准）与音效，抛射/斜射武器弹体接入 `SetBulletVisualTransform`；`ExecuteActiveGem`（`BattlePlayerSystem.cpp:1357`）实现 6 颗主动宝石（含 `laser/freeze/bomb_gem` 二段蓄力横扫+震屏），左侧宝石栏 `(390, 213 + idx*80)` 同步渲染主动宝石与 `flame_recover_gem` 自动释放冷却遮罩。

#### 2.6.4 `SaveManager` + 全局 `saves/config.json` 与 5 槽 `saves/save0..save4.json` 解耦
- **全局配置解耦**：`ProgressionSystem::LoadGlobalConfig`（`ProgressionSystem.cpp:4055`）与 `SaveGlobalConfig`（`:4168`）独立读写 `filesDir/saves/config.json`（兼容 JSON 与 `config.ini` `[settings]`），持久化音量、静音、4 档难度 `pc_difficulty`、动效分级 `cfg_ui_anim`（`0..2`）、独立 `cfg_card_hp_bar` & `cfg_enemy_hp_bar`、震屏、闪烁、暂停遮罩、快速/替换放置、失焦暂停与 22 项快捷键；5 个角色存档槽使用 `saves/save0.json .. save4.json`（自动平滑迁移旧 `save1..5.json`），切槽（`SwitchSaveSlot` `FvmGameApp.cpp:987`）或清空当前槽（`ResetActiveSaveSlot` `:939`）自动回 `RoomId::Menu` + `delicious_island` 且全局设置 100% 保留。
- **PC v1.4→v1.9 双向无损互导**：`IsUpstreamPcSaveJson`（`SaveManager.cpp:1739`）、`Deserialize`（`:1721`）、`ApplyUpstreamMigrations`（`:776`）、`ImportUpstreamPcSave`（`:850`）、`SerializeUpstreamV19`（`:1762`）、`SaveUpstreamV19ToFile`（`:2379`）；完整保留稀疏 3 宝石槽 `[gem0, "", gem2]`、卡片/宝石历史最高星级与转职（`max_level`/`max_shape`/`gem_max_lv`）以及 `tasks` 四态与 `completed_tasks`。

#### 2.6.5 避坑铁律
- **关卡 `"version"` 类型与 25 秒默认波长**：旧版关卡 JSON `"version": "1.1.0"`（字符串）必须采用原版默认 `maxWaveFrames = 1500`（25s）、`minWaveFrames = 240`（4s）、`hp_modify = 1.0`；现代关卡 `"version": 1.5`（数值型）读取关卡帧值（`<=0` 回退 `1500/240`），子波 `local_max/min_wave_time` 仅在 `version >= 1.3 && > 0` 时覆盖（`DataCatalog.cpp:388, 445`）。波次时间原生即为 60Hz 帧数，严禁再乘 60！
- **`enemy_list[i].row` 为 1-based，无 BOSS 关 `bossWave = 0`**：上游 JSON 中固定行号为 `1..map_rows`（`-1` 为随机行），解析必须减 1 转为 `0..mapRows-1`；无真实 `isBoss` 波的关卡 `bossWave` 必须保持 `0`（`DataCatalog.cpp:379, 509-512`）。
- **4 档难度血量倍率只结算一次**：`0=美味级(0.8x, hpRatio=0.2)`、`1=火山级【默认普通】(1.0x, hpRatio=0.2, 非困难模式!)`、`2=浮空级(1.0x, hpRatio=0.5)`、`3=星际级(1.2x, hpRatio=0.5, 非魔塔最大波长减半)`，统一在 `BattleWorld::SpawnEnemy`（`BattleWorld.cpp:1014`）单次结算，`StartBattle` 严禁预乘波次表。
- **`brazier` `shape 1/2` HP 250 已含在表内、`cooldown` 技能只乘一次、`coffee_grounds` 不清冰冻、铲子顺序 `Main->Overlay->Base->Floating`**：切勿回退为旧 `Overlay->Main` 反序。

#### 2.6.6 `SpriteAnimSystem`、`GuiStack` 三档动效与 v3.2.0 七轮深度保真对照表

| 上游 v3.2.0 规格 | C++17 落点与锚点 | 说明 |
| :--- | :--- | :--- |
| 1,507 精灵帧段、`flash_speed` 与前摇同步 | `SpriteAnimSystem.{h,cpp}`（`SpriteAnimSystem.h:98/102/109`，`SpriteAnimSystem.cpp:2266-2538`）；`EntityBase.cpp:731` | 370 卡 / 970 敌与 BOSS / 167 弹体 / 主角与 14 时装；有敌先切 `Attack` 播前摇、精确子帧与弹口高度出弹回 `Idle`，空行零蓄力 |
| 全 172 敌鼠 + 9 新增子实体（共 40 子实体）多阶段动作与反瞬移 | `SpriteAnimSystem.cpp:2331`；`DeliciousEnemies.cpp:2146`；`Phase4EnemiesA.cpp:6385`；`Phase4EnemiesB.cpp:6581`；`SnowEnemies.cpp:2643` | 6 类滑板/滑雪翻越鼠 `Acting` 平滑起跳翻板与破损态、青蛙/橙子王子入水+蛙跳、飞天/喷气鼠、5 类抛物线小鬼、罐头鼠双段缓冲、热气球破损段与瞬态投弹、BOSS 瞬态弹体可见性、冰车/墓碑 Y 对齐、轮胎滚轮与扎胎、`MaybeCaptureDyingEnemy` 倒地回退 |
| 倒地尸体、旋转掉防具、弹体旋转与火苗落地 | `SpriteAnimSystem.h:12/42/48/119/124/143-144`；`BattleWorld.cpp:2052/2057` | `DyingEnemyVisual`、`ArmorDropVisual`（25 类防具鼠 `-5°/+5°`）、`BulletVisualTransform`、火苗抛物线落地后计 60f 自动收集 |
| 4 档难度、`!eliteUnlocked` 精英波截止与 `timer_pause` | `SpriteAnimSystem.h:138-142`；`BattleWorld.cpp:1014/1407/1955/1968` | 未解锁精英段在 `elite_wave` 截止判胜不刷 BOSS；大波横幅与两段进度条子波同步；终局 BOSS 死亡动画期间 `timer_pause` 冻结倒计时 |
| `GuiStack.gml` 三档 UI 动效（`cfg_ui_anim = 0/1/2`）与 `DrawSprClippedH` | `FvmGameApp.h:68`；`TownPanelsUI.h:152`；`TownPanelsUI.cpp:856/4843` | `0` 瞬切；`1` 含 `0.22s/0.30s` 黑场换房、`+260px` 面板滑入/`0.18s` 滑出、13f 切页签位移；`2` 含选卡飞行、音量缓动、`DrawSprClippedH` 驱动的难度/主角时装/卡片皮肤 18f 精确横向硬裁剪滑动 |
| 原版 100% 确定性合成屋（取代旧试验性 4399 概率 UI） | `ProgressionSystem.h:340-341/385`；`TownPanelsUI.cpp:2973/3169` | 按 `craft_rule_init.gml` 香料+四叶草+金币与星级上限 100% 必成升星 + 10 槽 3 合 1，零随机掉星/保级保险 |
| 铲除顺序 `Main->Overlay->Base->Floating`、同层替换与精准种卡提示 | `BattleWorld.cpp:815/2067`；`FvmGameApp.cpp:3341/3489` | 先铲罩内主卡再铲外罩，`std::lround` 退火，`ReplaceCardAtLayer` 不跨层误铲，`DescribeCardPlacementFailure` 精确区分水路/陆地/升级卡/障碍格失败原因 |
| 幻幻鸡 `prev_place_id` 动态卡槽与 29 帧烟雾 | `BattleWorld.cpp:669/769/2077`；`Phase4CardsB.cpp:2151` | 动态耗火/图层/`max(810, prevCd)`，驻留 `Floating` 第 74 tick 变卡、播满 145 tick 自毁 |
| 食谱碎片锁、「菠萝布丁」反伤与单局挑战防白嫖 | `ProgressionSystem.cpp:2629/2773/3144`；`Phase4CardsA.cpp:2940` | 铜/银/金碎片解锁食谱槽；`cherry_pudding` 带食谱全转职回血+真伤反伤；`singleGame` 未完成时回城显示 0 进度 |
| 蜗牛粘液 `1800f` 与岩浆格幂等 `2x` 地面加速 | `Phase4EnemiesB.cpp:2650`；`MapHazardSystem.cpp:437/839` | 地面敌鼠踩粘液或岩浆格 `2x` 加速（同站不叠 `4x`），离开即恢复，与萨满/觉醒美杜莎比例加速兼容 |
| 原版 `Tab` 铲子、21 槽改键、实验室备战选卡与战斗/结算可读性 | `FvmGameApp.cpp:1733/2019/3767/4306/5825`；`TownPanelsUI.cpp:4843/5416` | `Tab` 铲子 + `1..0/Q..Y/A..G` 21 槽 + 22 项改键；实验室 `LaunchCustomLevel` 进 `RoomId::Ready` 自由配卡；沙漠关键卡确认框与 60f 后 10s 引导；3 段 BGM 与暂停静音；两段进度条（BOSS 隐藏）、`<=30s` 百分秒、`parsnip_salad` 5×5 常驻风盾、`<25` `spr_flame_small`、二阶段胜利结算深色底衬卡、战败回 `Ready` |
| 8 套新增深度保真与实机热修套件（共 27 套件 / 12,522 断言） | `tests/headless/test_battle_core.cpp:4710/4912/5813/6643/7301/7655/7898/8227`（`main` `:8620-8657`） | 覆盖动画状态机、敌鼠多阶段反瞬移、弹口/Y轴/瞬态弹体、`timer_pause`、Lv.1 新手闭环与七轮全部 GML 差异点 |

---

## 3. 全量实体与系统文件级对照索引

### 3.1 如何定位上游定义

| 实体类别 | 上游注册/数据入口 | 上游对象/资源定位 | C++ 运行时入口 |
| :--- | :--- | :--- | :--- |
| 卡牌 | `scripts/cards_init/cards_init.gml`；`scripts/slots_init/slots_init.gml` | `objects/obj_<card_id>/`（86 张卡全部存在同名对象目录）；精灵 `sprites/spr_<card_id>*` | `DataCatalog::LoadCards` → `BehaviorRegistry::CreateCard(id)`；精灵解析 `FvmGameApp::CardSpriteName`（`FvmGameApp.cpp:1223`）+ `kCardShapeSpriteOverrides`（`:165`）+ `SpriteAnimSystem` |
| 子弹 | 各卡对象 `Step_0.gml`/`Other_11.gml` 中生成的 `obj_<x>_bullet` | `objects/obj_<bullet_name>/` | `BehaviorRegistry::CreateBullet(<bulletId>)`；飞行旋转/缩放见 `SpriteAnimSystem::SetBulletVisualTransform` |
| 敌人/BOSS | `scripts/enemy_init/enemy_init.gml`（172 条）；`scripts/boss_init/boss_init.gml`（43 条） | `objects/obj_<enemy_id>/` 及多部件子对象 | `DataCatalog::LoadEnemies/LoadBosses` → `BehaviorRegistry::CreateEnemy(id)`；`SpawnEnemy` 在 `BattleWorld.cpp:1014` |
| 地图机关 | `scripts/map_object_init/map_object_init.gml` + `objects/obj_event_manager/Step_0.gml` + `obj_snail_mouse_mucus` | `obj_lava`、`obj_obstacle`、`obj_wind_tunnel`、`obj_mouse_hole`、`obj_platform`、`obj_fog`、`obj_seawater`、`obj_desert_sandstorm`、`obj_desert_tornado`、`obj_snail_mouse_mucus` 等 | `RegisterAllMapObjects()`（`MapHazardSystem.cpp:948`）+ `MapHazardSystem::ResetForLevel/Step/Render` |
| 养成/图鉴/商店/任务/食神谱 | `weapons_init`、`attire_init`、`cookbook_init`、`craft_rule_init`、`shop_init`、`task_init`、`info_island_init`、`levels_init` | `objects/obj_package_bg`、`obj_shop_bg`、`obj_craft_bg`、`obj_cookbook_bg`、`obj_task_bg`、`obj_info_island_bg`、`obj_laboratory_*`、`obj_config_menu`、`obj_edit_menu` | `ProgressionSystem::LoadAll` + `TownPanelsUI`（8 面板 + 3 全局菜单）+ `FvmGameApp` |

### 3.2 卡牌与注册子弹完整清单

#### 3.2.1 卡牌（86 张）

**`game/cards/delicious/DeliciousCards.cpp`（2,517 行；21 张，`RegisterDeliciousCardsAndBullets` `:2399`，`reg.RegisterCard` `:2463-2514`）**：

`small_fire`, `goblet_lamp`, `xiao_long_bao`, `double_long_bao`, `ice_long_bao`, `triple_wine_rack`, `coffee_cup`, `water_tea_cup`, `coffee_pot`, `salad_pult`, `stinky_tofu_pult`, `toast_bread`, `chocolate_bread`, `wooden_plate`, `brazier`, `mouse_clip`, `flour_sack`, `coke_bomb`, `ice_bucket_bomb`, `kettle_bomb`, `fishbone`

**`game/cards/volcanic/Phase4CardsA.cpp`（3,908 行；32 张，`FVM_REGISTER_CARD` `:3813-3844` + `RegisterPhase4CardsA()` `:3846`）**：

`cat_box`, `large_fire`, `iron_fishbone`, `gatlin_long_bao`, `rotating_coffee_pot`, `takoyaki`, `wine_bottle_bomb`, `egg_boiler_pult`, `double_water_pipe`, `melon_shield`, `ice_egg_boiler_pult`, `coffee_grounds`, `hamburger`, `steel_wool`, `wooden_cork`, `sausage`, `oil_lamp`, `ventilation_fan`, `chocolate_pult`, `chocolate_cannon`, `firework_dragon`, `cherry_pudding`, `double_ice_long_bao`, `cat_chest`, `skewer_bomb`, `gatlin_ice_long_bao`, `aquarius_elve`, `tar_sprayer`, `hotdog_cannon`, `triple_long_bao`, `triple_ice_long_bao`, `whisky_bomb`

**`game/cards/undersea/Phase4CardsB.cpp`（4,362 行；31 张，`FVM_REGISTER_CARD` `:4267-4297` + `RegisterPhase4CardsB()` `:4301`）**：

`oden_pot`, `cotton_candy`, `dragon_fruit`, `durian`, `pineapple_explosive_bread`, `ice_cream`, `lightning_baguette`, `bull_firework`, `magic_chicken`, `xinjiang_fried_noodles`, `king_long_bao`, `king_triple_long_bao`, `chili_powder`, `tang_hu_lu`, `beef_hotpot`, `spicy_pot`, `pan_fried_bun`, `coal_starfish`, `curry_lobster_cannon`, `soda_bubble`, `horseshoe_crab_bread`, `sugar_ball_pult`, `pizza_oven`, `fruit_tart`, `rabbit_lantern`, `delicacy_firework`, `sugar_roxburghii`, `nut_frier`, `roast_lizard_pult`, `cactus_sashimi`, `parsnip_salad`

**`game/cards/snow/SnowCards.cpp`（590 行；2 张，`FVM_REGISTER_CARD` `:577-578` + `RegisterSnowCardsAndBullets()` `:580`）**：

`sea_salt`, `ice_cream_pult`

合计：21 + 32 + 31 + 2 = **86 张**。

#### 3.2.2 注册子弹（56 类卡牌弹体）

- **`DeliciousCards.cpp`（6 类，`reg.RegisterBullet` `:2403-2458`）**：`xiaolongbao`, `icelongbao`, `coffeecup`, `saladpult`, `stinky_tofu`, `coffeepot`（另含燃烧/减速驻场辅助弹体键）
- **`Phase4CardsA.cpp`（26 类，`FVM_REGISTER_BULLET` `:3785-3810`）**：`p4a_bullet_xiaolongbao`, `p4a_bullet_icelongbao`, `p4a_bullet_waterpipe_right`, `p4a_bullet_waterpipe_left`, `p4a_bullet_xlb_up`, `p4a_bullet_xlb_down`, `p4a_bullet_ice_up`, `p4a_bullet_ice_down`, `p4a_bullet_takoyaki`, `p4a_bullet_takoyaki_delayed`, `p4a_bullet_egg_s0`, `p4a_bullet_egg_s2`, `p4a_bullet_ice_egg_s0`, `p4a_bullet_ice_egg_s2`, `p4a_bullet_sausage_ground`, `p4a_bullet_sausage_air`, `p4a_bullet_choco_s0`, `p4a_bullet_choco_s1`, `p4a_bullet_choco_large_s0`, `p4a_bullet_choco_large_s1`, `p4a_bullet_chococannon`, `p4a_bullet_tar_s0`, `p4a_bullet_tar_s1`, `p4a_bullet_tar_s2`, `p4a_bullet_hotdog_ground`, `p4a_bullet_hotdog_air`
- **`Phase4CardsB.cpp`（23 类，`FVM_REGISTER_BULLET` `:4243-4265`）**：`p4b_bullet_oden_horiz`, `p4b_bullet_oden_vert`, `p4b_bullet_oden_cross`, `p4b_bullet_dragon_burn`, `p4b_bullet_lantern_burn`, `p4b_bullet_durian_spike`, `p4b_bullet_bull_charge`, `p4b_bullet_king_bun`, `p4b_bullet_king_ice_bun`, `p4b_bullet_king_bun_vert`, `p4b_bullet_king_ice_bun_vert`, `p4b_bullet_tanghulu`, `p4b_bullet_beef_hotpot`, `p4b_bullet_spicy_pot`, `p4b_bullet_pan_bun`, `p4b_bullet_pan_sizzle`, `p4b_bullet_starfish`, `p4b_bullet_curry_shell`, `p4b_bullet_sugar_ball`, `p4b_bullet_pizza`, `p4b_bullet_nut`, `p4b_bullet_lizard`, `p4b_bullet_cactus`
- **`SnowCards.cpp`（1 类双键，`FVM_REGISTER_BULLET` `:575-576`）**：`obj_icecreampult_bullet` / `icecreampult_bullet`（另 `SnowEnemies.cpp:2641` 注册敌方弹体 `ice_cart_mouse_bullet`）

合计：6 + 26 + 23 + 1 = **56 类卡牌注册子弹**。

### 3.3 敌人与 BOSS 完整清单（172 种 = 129 常规/精英 + 43 BOSS，另注册 40 个子实体）

- **`DeliciousEnemies.cpp`（2,169 行，`RegisterDeliciousEnemies()` `:2146`）**：7 常规特征鼠（`skateboard_mouse`, `frog_prince_mouse`, `kangaroo`, `zombie_with_flower_pot`, `machine_mouse`, `ninja_mouse`, `diver_mouse`）+ 3 神殿 BOSS（`mario_mouse`, `arno`, `temple_pharaoh`）+ 4 子实体（`mario_pipeline`, `pharaoh_coffin`, `mummy_mouse`, `pharaoh_bandage`）。
- **`Phase4EnemiesA.cpp`（6,479 行，`RefinedBossBase` `:3761`，`FVM_REGISTER_ENEMY` `:6309-6381`，`RegisterPhase4EnemiesA()` `:6385`）+ `Phase4BossesA2.cpp`（5,155 行，`BossA2Base` `:312`，`FVM_REGISTER_ENEMY` `:5105-5123`，`RegisterPhase4BossesA2()` `:5125`）**：58 常规/精英 + 18 火山/魔塔/列车 BOSS + 21 子实体（11 + 10，含抛物线小鬼 `little_panda_mouse`, `little_wrestler_mouse` 与四槽随从 `warrior_minion_mouse`, `naruto_minion_mouse`），详见 `Stage4All18BossesAndCardsParity`（`tests/headless/test_battle_core.cpp:3073`）。
- **`Phase4EnemiesB.cpp`（6,667 行，`FVM_REGISTER_ENEMY` `:6490-6572`，`RegisterPhase4EnemiesB()` `:6581`）**：56 常规/精英（含 `machine_shark_2` 共享 `MachineSharkBossBase` `:4224`、蜗牛鼠 `SnailMouseEnemy` `:2650`）+ 19 海底/营地/沙漠/番外 BOSS（`spider_man_mouse`, `hulk_mouse`, `mouse_train_3`, `mermaid_mary`, `machine_shark_1`, `lobster_knight`, `electric_jellyfish`, `war_god`, `hercules`, `thor`, `travel_record`, `beverage_machine`, `witch_shaman_mouse`, `hermit_crab_mouse`, `medusa`, `awaken_medusa`, `tribal_chief_mouse`, `ufo_mouse`, `anubis_mouse`）+ 6 子实体（`thor_body` `:4792` [注册 `:6562`]、`beverage_skill_1_bullet`、`little_armour_mouse`、`little_undersea_panda_mouse`、`little_magician_mouse`、`tire_mouse_tire`）。
- **`SnowEnemies.cpp`（2,680 行，`FVM_REGISTER_ENEMY` `:2621-2640`，`RegisterSnowEnemies()` `:2643`）**：8 常规雪鼠（`snow_normal_mouse`, `snow_football_fan_mouse`, `snow_balloon_mouse`, `skiing_mouse`, `ice_cart_mouse`, `snowball_mouse`, `snow_giant_mouse`, `seal_mouse`）+ 3 雪山 BOSS（`olaf_mouse` `:1363` 50K、`ice_giant_mouse` `:1576` 80K、`elsa_mouse` `:2160` 100K Air）+ 9 子实体。

核对：常规/精英 = 7 + 58 + 56 + 8 = **129**；BOSS = 3 + 18 + 19 + 3 = **43**；`enemies.json` 总计 **172**（各章节另注册 4 + 21 + 6 + 9 = **40 个子实体**）。

### 3.4 9 章地图机关与环境事件（13 类 `MapObjectBase`）

**C++ 13 类 `MapObjectBase`（`MapHazardSystem.cpp:437-929`，`FVM_REGISTER_MAP_OBJECT` `:932-944`，`RegisterAllMapObjects` `:948`）**：

| ID | C++ 类 | 上游对应对象/机制 |
| :--- | :--- | :--- |
| `lava` | `LavaMapObject`（`:437`） | `obj_lava`；灼烧非浮空卡（主角 `<=10 HP` 保底），并赋予地面敌鼠幂等 `2x` 移速加速 |
| `obstacle` | `ObstacleMapObject`（`:491`） | `obj_obstacle`；可破坏障碍物，阻挡普通陆地平射弹 |
| `wind_tunnel` | `WindTunnelMapObject`（`:551`） | `obj_wind_tunnel`；浮空岛风道 |
| `mouse_hole` | `MouseHoleMapObject`（`:583`） | `obj_mouse_hole`；遗迹定时鼠洞与破土渐显 |
| `abyss` | `AbyssMapObject`（`:641`） | 浮空岛/深渊地形（保护 `player` 与 `Floating`） |
| `ice_block` | `IceBlockMapObject`（`:680`） | 冰冻/冰块地形逻辑 |
| `seawater` | `SeawaterMapObject`（`:753`） | `obj_seawater`；深海海水侵蚀（主角 `<=5% maxHp` 保底，豁免 `Floating`） |
| `platform` | `PlatformMapObject`（`:798`） | `obj_platform`；浮空岛移动平台（两阶段原子迁移全层卡与主角 + `renderAlpha` 插值） |
| `fog` | `FogMapObject`（`:808`） | `obj_fog`；浓雾（油灯照亮与换气扇吹散/回飘渐隐） |
| `sandstorm` | `SandstormMapObject`（`:816`） | `obj_desert_sandstorm`；推进至 `col 0` 与换气扇吹散包络 |
| `tornado` | `TornadoMapObject`（`:821`） | `obj_desert_tornado`；淡入淡出、`renderAlpha` 插值与防风草 5×5 抵御 |
| `snowstorm` | `SnowstormMapObject`（`:826`） | `objects/obj_snowstorm/Create_0.gml`、`objects/obj_snowstorm/Step_0.gml`；5×5 暴风雪冻结 60s / 减速 120s（`MapHazardSystem.cpp:1319/1330/3021`） |
| `snail_mouse_mucus` | `SnailMucusMapObject`（`:839`） | `obj_snail_mouse_mucus`；蜗牛鼠每进新列留 `1800` 帧（30s）粘液，地面敌鼠幂等 `2x` 移速加速 |

**章节编排入口**：`MapHazardSystem::ResetForLevel`（`MapHazardSystem.cpp:975`）。

### 3.5 养成、图鉴、商店、任务、食神谱映射

| 领域 | 上游脚本/对象 | C++ 实现与锚点 | 当前落地程度 |
| :--- | :--- | :--- | :--- |
| 武器与宝石 | `weapons_init.gml`（18 武器 + 18 宝石）；`obj_player_character` | `ProgressionSystem::EquipWeaponGemAtSlot/GetGemStatLines/SetGemLevel`；`BattlePlayerSystem`（`BattlePlayerSystem.cpp:1036/1192/1246/1357/1755/2017/2102`） | ✅ 已闭环：`1.6x` 帧锁主武器、12 主武精确枪口、稀疏 3 宝石槽、主动宝石二段特效、`flame_recover_gem` 左侧 HUD、宝石回调调级 |
| 时装 | `attire_init.gml`（26 条：12 卡 + 14 玩家） | `ProgressionSystem::LoadAttires/EquipCardAttire/EquipPlayerAttire`；`TownPanelsUI` Package/EditMenu | ✅ 已闭环：含处女座瓜皮一/二转 6 张贴图补全、18 帧 `DrawSprClippedH` 横向硬裁剪滑动与待机主角动态预览 |
| 食神谱 | `cookbook_init.gml`（30 条，3 档×10） | `ProgressionSystem::GetUnlockedCookbookSlots`（`ProgressionSystem.cpp:2629`）、`ApplyBonusesToBattleWorld`（`:2773`） | ✅ 已闭环：铜/银/金碎片槽位门禁、营地炖肉与多元料理同阶并存、葡萄美酒 60s 酒杯灯、菠萝布丁真伤反伤 |
| 合成规则 | `craft_rule_init.gml`（100% 确定性升星 + 3 合 1） | `ProgressionSystem::InitStaticMaterialsAndCraftRules`（`ProgressionSystem.cpp:552`）、`CanUpgradeCardStar/UpgradeCardStar`（`:1812/1864`）、`CanUpgradeGem/UpgradeGem`（`:2311/2340`）；`TownPanelsUI::TickCraft/RenderCraft`（`TownPanelsUI.cpp:2973/3169`） | ✅ 已闭环：100% 确定性香料+四叶草+金币与星级上限门禁，基于历史最高星级计费不重复扣费 |
| 商店/营地商店 | `shop_init.gml`（77 条）；`obj_shop_buy_btn` / `obj_camp_shop_buy_btn` | `ProgressionSystem::BuyShopItem`；`TownPanelsUI::TickShop`（`TownPanelsUI.cpp:2552`） | ✅ 已闭环：5→21 卡槽与三阶铲子前置拦截、营地调 0 转可买二转不降星、弹确认框前预检前置与余额 |
| 任务 | `task_init.gml`（93 条）；`obj_task_manager` | `ProgressionSystem::GetTaskRequirementProgress/RecordBattleChallengeStats`；`FvmGameApp.cpp:4346` | ✅ 已闭环：Lv.1 仅开放 5 条初始任务头、单局胜利当场锁定 `singleGame` 防回城白嫖、任务板红字警告与双层红点 |
| 图鉴 | `info_island_init`（86）/ `levels_init`（69）/ `enemy_info_island_init`（125） | `TownPanelsUI::RenderInfoIsland`（`:4164`） | ✅ 已闭环：86 卡 / 172 敌 / 69 关（7 行首通奖励）、按技能倍率实时计算属性与火苗产量、切页签滚动归零 |
| 实验室工坊 | `LaboratoryManager`、`datafiles/laboratory/*.json` | `ProgressionSystem::LoadCustomLevelFromJson`（`:3634`）；`TownPanelsUI::RebuildLabStages/TickLaboratory`（`:4488/4620`）；`FvmGameApp::LaunchCustomLevel`（`FvmGameApp.cpp:1733`） | ✅ 本地与上游 `datafiles/laboratory/*.json` 9 关 + 3 模板 + 沙箱关卡进 `RoomId::Ready` 自由配卡已打通；在线下载/7z 保留远期 |

---

## 4. 上游已知数据异构与移植避坑指南

### 4.1 星级数组长度 18（只取前 17 项）

- `double_water_pipe/shape2/cost` 与 `ventilation_fan/shape2/cost` 在上游原生长度为 18；C++ `FillStarArray`（`DataCatalog.cpp:15-29`）取 `min(size, kMaxCardStars=17)`，严禁越界读 `[17]`。

### 4.2 尾随逗号、末尾 `\x00` 与宽松 JSON 解析

- `tower/tower-19-2.json` 含尾随逗号 `,],`，多数关卡以 `\x00` 结尾；`JsonLite`（`JsonLite.cpp:15-25, 240, 274`）统一剥离 BOM/NUL 并容忍尾随逗号，切勿换回严格 JSON 解析器。

### 4.3 `.fvmpak` 图集裁剪页与 UV / 对齐公式

- 15 个 `tg_*.fvmpak` 共 **308 页 / 108 页非 `2048×2048` / 339,435,859 字节**，索引 **2,040** 精灵；`audio.fvmpak` 81 条目 / 49,784,011 字节；16 包合计 **389,219,870 字节**。

| 纹理包 | 精灵数 | 页数 | 非 2048² 页数 | 字节数 |
| :--- | ---: | ---: | ---: | ---: |
| `tg_Default.fvmpak` | 5 | 1 | 1 | 45,253 |
| `tg_UI.fvmpak` | 305 | 13 | 4 | 5,392,669 |
| `tg_bullet.fvmpak` | 84 | 3 | 1 | 2,090,069 |
| `tg_cards.fvmpak` | 362 | 14 | 2 | 27,691,813 |
| `tg_effects.fvmpak` | 103 | 3 | 0 | 2,687,917 |
| `tg_enemy_delicious.fvmpak` | 145 | 14 | 0 | 24,183,933 |
| `tg_enemy_floating.fvmpak` | 170 | 49 | 9 | 66,420,837 |
| `tg_enemy_tower.fvmpak` | 56 | 7 | 1 | 12,013,765 |
| `tg_enemy_volcanic.fvmpak` | 222 | 30 | 3 | 43,410,989 |
| `tg_maps.fvmpak` | 64 | 68 | 68 | 15,193,117 |
| `tg_pack_desert_trip.fvmpak` | 128 | 31 | 4 | 42,990,733 |
| `tg_pack_explore_camp.fvmpak` | 72 | 18 | 5 | 19,684,109 |
| `tg_pack_snow_mountain.fvmpak` | 74 | 14 | 3 | 19,417,629 |
| `tg_pack_undersea_vortex.fvmpak` | 145 | 40 | 6 | 54,270,725 |
| `tg_player.fvmpak` | 105 | 3 | 1 | 3,942,301 |
| **15 包合计** | **2040** | **308** | **108** | **339,435,859（323.7 MiB）** |

- `SpriteAtlasManager` 从 `meta.json` 读取每页真实 `w/h` 计算 UV，并按 `pivotX = (originX - trimOffsetX) / fm.w`、`pivotY = (originY - trimOffsetY) / fm.h` 还原裁剪精灵对齐。

### 4.4 `verify_assets.py` 的 3 类上游原生遗留警告

`verify_assets.py` 保持 `57 checks, 0 errors, 3 warnings`：2 项 18 星数组、2 项关卡残留背景贴图（`spr_new_level`/`spr_pepper_floating_isle_daytime_hard`）、4 项未开放关卡任务引用。

### 4.5 关卡 JSON 编辑器残留背景贴图覆盖

- 魔塔预览 `RefreshTowerSelectionPreview`（`FvmGameApp.cpp:1592`）与正式进关 `EnterReadyRoom`（`FvmGameApp.cpp:1658`）均以 `maps.json` 节点的有效 `levelSprite` 覆盖关卡 JSON 内的编辑器残留 `map_sprite`；自定义实验室关卡默认回退 `spr_cookie_island`（`ProgressionSystem.cpp:3634` 起）。

---

## 5. 标准移植开发范式（Playbook）

### 5.1 扩展实体：`CardBase` / `EnemyBase` / `BulletBase` / `MapObjectBase` + `BehaviorRegistry`

**核心原则**：不修改 `game/core/*.h` 冻结 ABI；在章节 `.cpp` 内定义类并通过 `BehaviorRegistry.h:86-100` 宏注册；保留显式链接器锚点并在 `SpriteAnimSystem.cpp` 登记精灵帧段表。

**卡牌最小模板**（`-fno-exceptions`，接入前摇同步）：

```cpp
#include "game/core/BattleEventBus.h"
#include "game/core/BattleWorld.h"
#include "game/core/BehaviorRegistry.h"

namespace fvm {
namespace {

class MyNewCard final : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = (shape >= 2) ? "spr_my_new_card_2"
                   : (shape == 1) ? "spr_my_new_card_1" : "spr_my_new_card";
        // 白昼休眠由 SpawnCardDirect 按 UpstreamCardMeta 统一挂起；
        // 标准单发攻击前摇由 CardBase::OnStep 结合 SpriteAnimSystem::GetCardAttackWindupTicks 自动同步。
    }

    void OnAttack(BattleWorld& world) override {
        const float dmg = (atk > 0.0f) ? atk : 20.0f;
        EnemyBase* target = world.FindNearestEnemyInRow(gridRow, x, 900.0f, /*includeAir=*/false);
        if (target != nullptr) {
            world.SpawnBullet("p4x_bullet_my_new_card", x + 40.0f, y - 16.0f,
                              gridRow, dmg, DamageType::Normal);
            BattleEventBus::Instance().EmitSfx("snd_shot", 0.65f);
        }
    }
};

FVM_REGISTER_CARD("my_new_card", MyNewCard);

} // namespace

void RegisterMyNewCardAnchor() {
    auto& reg = BehaviorRegistry::Instance();
    if (!reg.HasCard("my_new_card")) {
        reg.RegisterCard("my_new_card", []() { return std::make_unique<MyNewCard>(); });
    }
}

} // namespace fvm
```

**链接器锚点实操参考**：
- `FvmGameApp::Initialize()`（`FvmGameApp.cpp:303-315`）依次调用 `RegisterDeliciousCardsAndBullets()`、`RegisterPhase4CardsA()`、`RegisterPhase4CardsB()`、`RegisterSnowCardsAndBullets()`、`RegisterDeliciousEnemies()`、`RegisterPhase4EnemiesA()`（末尾转调 `RegisterPhase4BossesA2()`，`Phase4BossesA2.cpp:5125`）、`RegisterPhase4EnemiesB()`（`Phase4EnemiesB.cpp:6581`）、`RegisterSnowEnemies()`（`SnowEnemies.cpp:2643`）、`RegisterAllMapObjects()`（`MapHazardSystem.cpp:948`）。

### 5.2 通过 `BattleEventBus` 与 `SpriteAnimSystem` 派发音画动效

```cpp
// 1. 音效与按 .yy 帧数 * flash_speed 精确计时的特效：
BattleEventBus::Instance().EmitSfx("snd_hit1", 0.65f);
BattleEventBus::Instance().EmitVfx("spr_coke_bomb_explode", x, y, 1.8f, 35);

// 2. 抛投/追踪弹飞行旋转角与防具破损旋转抛落：
SpriteAnimSystem::SetBulletVisualTransform(bulletId, angleRad, 1.0f, 1.0f);
SpriteAnimSystem::SpawnArmorDropVisual("spr_football_helmet", 0, x, y - 40.0f,
                                       y + 20.0f, gridRow, /*isShield=*/false,
                                       /*inWater=*/false, 3.8f, -6.5f, 0.8f);
```

- `FvmGameApp::TickBattle`（`FvmGameApp.cpp:3767`）与 `RenderBattle`（`:5825`）每帧自动消费 `BattleEventBus::Drain`、`SpriteAnimSystem::DrainNewDyingEnemies`、`DrainNewArmorDrops` 与 `DrainWaveBannerEvent`；`StartBattle`（`:1803`）自动重置 `BattleEventBus` 与 `SpriteAnimSystem::ResetBattleState()`。

### 5.3 Headless 确定性回归断言最小模板（`-fno-exceptions` 兼容）

在 `tests/headless/test_battle_core.cpp` 已有 `CHECK / CHECK_EQ / CHECK_NEAR` 宏（`:57-86`）基础上补充：

```cpp
static void TestMyNewCardParity() {
    RegisterDeliciousCardsAndBullets();
    RegisterPhase4CardsA();
    RegisterPhase4CardsB();
    RegisterSnowCardsAndBullets();
    RegisterDeliciousEnemies();
    RegisterPhase4EnemiesA();
    RegisterPhase4EnemiesB();
    RegisterSnowEnemies();
    RegisterAllMapObjects();

    HostRawFileSystem fs(
        "/Users/suixin/DevEcoStudioProjects/FVM/entry/src/main/resources/rawfile",
        TempPath("my_card_save_root"));
    ::mkdir(fs.GetWritableDir().c_str(), 0755);

    DataCatalog catalog;
    std::string err;
    CHECK(catalog.LoadAll(fs, &err));

    BattleWorld world;
    catalog.PopulateBattleWorld(world);
    LevelConfig lv = MakeLevel(9, 7, 200);
    lv.timeFeature = LevelTimeFeature::Daytime;
    AddPlaceholderWave(lv);
    world.InitializeLevel(lv, {}, /*rngSeed=*/20261225u);

    const EntityId cid = world.SpawnCardDirect("small_fire", 2, 3, /*shape=*/0, /*star=*/5);
    CHECK(cid != kInvalidEntityId);
    for (int i = 0; i < 180; ++i) {
        world.Step();
    }
    CHECK(world.GetBattleTick() == 180);
}
```

**验收顺序**：
1. 宿主机单测构建并全部通过（当前基线 **27 套件 / 12,522 断言 / 0 失败 / 0 警告**，加入新套件后只增不减）；
2. `./scripts/rebuild_assets.sh --verify-only` 保持 57 检查 / 0 错误 / 3 警告；
3. 冻结头文件（`game/core/*.h`、`AssetPack.h`、`RenderBackend.h`）与 `docs/ARCHITECTURE_BLUEPRINT.md` 保持 `0 diff`。
