# 上游 FVM-Reborn → 鸿蒙 C++17 移植参考字典（UPSTREAM_TO_CPP_PORTING_REFERENCE）

> **用途**：把同根同源上游 `FVM-Reborn`（GameMaker，`v3.2.0` / `18269af89857547806b8da63a8edece44a2e1eb0`，现位于仓库根目录；离线管线亦兼容旧 `third_party/FVM-Reborn` 布局）的数据、机制、实体与脚本，1:1 对映到当前 HarmonyOS C++17 实现，并给出标准扩展范式。  
> **配套文档**：[PROJECT_CONTEXT_OVERVIEW.md](PROJECT_CONTEXT_OVERVIEW.md)（工程全景与实测基线）、[PORTING_GAP_AND_ROADMAP.md](PORTING_GAP_AND_ROADMAP.md)（当前差距与路线图）、[ARCHITECTURE_BLUEPRINT.md](ARCHITECTURE_BLUEPRINT.md)（Phase 0–2 历史架构宪法，保留不改；其中旧页数/显存/Phase 2 断言数已过时）。  
> **事实准绳**：本文所有数量、ID、行号均来自 2026-12-25 同根同源仓库实测；上游原版业务目录保持与 `18269af89` 逐字节一致（`git diff` 为空），未做任何修改。

---

## 1. 上游 `FVM-Reborn` 工程解剖（同根同源 Fork 布局）

### 1.1 仓库基线

| 项目 | 值 |
| :--- | :--- |
| 路径 | 仓库根 `/Users/suixin/DevEcoStudioProjects/FVM`（同根同源 Git Fork；上游 `FVM-reborn.yyp`、`objects/`、`sprites/`、`sounds/`、`datafiles/`、`scripts/`、`tools/` 等直接位于根目录，`third_party/` 已移除） |
| 远端 | `upstream` = `Spring-SG/FVM-Reborn`（`https://github.com/Spring-SG/FVM-Reborn.git`）；`origin` = `git@github.com:Suixin04/FVM-Reborn-Harmony.git` |
| 当前提交 | 上游基线 `18269af89857547806b8da63a8edece44a2e1eb0`（tag **`v3.2.0`**，`docs: 更新日志补入本轮修复并同步版本号至 3.2.0.0`）；本 Fork 在 `main` 上以此提交为父提交追加鸿蒙原生工程（Stage 10） |
| 引擎 | GameMaker（README 记录开发 runtime `2024.14.4.x`，仅 Windows 平台） |
| 许可 | 代码 GPL-3.0；自制贴图/文案 CC BY-NC-SA；原版素材版权属欢乐互娱，仅非商用学习交流 |
| 入口工程 | `FVM-reborn.yyp`（GameMaker 伪 JSON，含尾随逗号，需宽松解析） |

### 1.2 `.yyp` 资源明细（3,007 项，v3.2.0）

`FVM-reborn.yyp` 的 `resources[]` 共 **3,007** 项：

| 类别 | 数量 | 说明 |
| :--- | ---: | :--- |
| 精灵（sprites） | 2,040 | 映射到 **15 个 TextureGroup**：`Default`、`enemy_delicious`、`enemy_volcanic`、`cards`、`effects`、`UI`、`player`、`maps`、`bullet`、`enemy_tower`、`enemy_floating`、`pack_undersea_vortex`、`pack_explore_camp`、`pack_desert_trip`、**`pack_snow_mountain`（v3.2.0 新增）** |
| 对象（objects） | 636 | 含 `obj_card_parent`、`obj_enemy_parent`、`obj_bullet_parent`、`obj_battle`、`obj_cat`、`obj_player_character`、雪地 2 卡 + 8 鼠 + 3 BOSS 及子实体 |
| 脚本（scripts） | 223 | Scribble 库 + 业务脚本；v3.2.0 新增 `card_unlock_table`、`info_island_level_reward`、`gem_stat_info`、`task_tip`、`task_cat_notice`、`island_notice`、`camp_port_tip`、`snowstorm` 等 |
| 音频（sounds） | 80 | 3 个 AudioGroup；新增 `mus_snow_mountain_daytime/night/boss`，打包入 `audio.fvmpak`（81 条目 = 80 OGG + 1 manifest） |
| 着色器（shaders） | 12 | 9 个 Scribble 内部着色器 + 3 个自定义：`hit_effect`、`hit_effect_2`、`ClipRRectShader` |
| 字体（fonts） | 7 | 鸿蒙侧由 `OH_Drawing` + `HarmonyOS Sans SC/Digit` 光栅化 |
| 房间（rooms） | 7 | `room_init`、`room_menu`、`room_map`、`room_tower_cake`、`room_ready`、`room_battle`、`room_laboratory` |
| 扩展（extensions） | 2 | `TextureEncode`、`WindowsNative` |

### 1.3 `datafiles/` 明细（324 项，v3.2.0）

| 子目录/文件 | 数量 | 说明 |
| :--- | ---: | :--- |
| `datafiles/level_data/` | 311 | **310 个关卡 JSON**（`root 32`、`camp 12`、`desert 18`、`floating 30`、`snow 10`、`tower 142`、`undersea 18`、`volcanic 48`）+ 1 个 0 字节提示标记文件 |
| `datafiles/laboratory/` | 10 | 9 个实验室自定义关卡 JSON（`baiguiyexing.json`、`shendianjihui.json`、`tower-7-2_hard.json`、`tower-9-2_hard.json`、`tower-30-2_hard_a.json`、`tower-32-2_hard.json`、`tower-34-2_hard_a.json`、`tower-35-2_hard.json`、`tower-35-2_hard_a.json`）+ 1 个提示标记 `将关卡的 json 文件放在这里` |
| `datafiles/native/` | 2 | `FvmNativeSupport.dll`、`7z.dll`（Windows 原生动态库） |
| `datafiles/scribble_license.txt` | 1 | Scribble 字体渲染库许可声明 |

> 管线未复制上游 `laboratory/` 与 `native/` 到 `rawfile/`：C++ 实验室使用内置 JSON 模板与沙箱 `filesDir/custom_levels/`（见差距 #9）。

### 1.4 `FvmNativeSupport/` 与 `tools/`

- **`FvmNativeSupport/`**：Windows 原生扩展动态库源码工程（Visual Studio `.slnx/.vcxproj`），核心文件 `archive_extractor.{h,cpp}`（基于 7-Zip 子模块解压实验室工坊压缩包）、`file_system.h`、`mouse_limit.h`、`entry.h`、`Typedef.h`、`json.hpp`、`test.cpp`，构建产物即 `datafiles/native/FvmNativeSupport.dll` 与 `7z.dll`。上游通过 GML 扩展 `WindowsNative` / `NativeUtil`（`native_folder_exists`、`native_unzip_map_file` 等）调用。
- **`tools/`（上游 8 个辅助脚本，合计 1,350 行；另含 `tools/port_pipeline/` 鸿蒙离线管线 4 个脚本 2,102 行）**：

| 文件 | 行数 | 作用 |
| :--- | ---: | :--- |
| `tools/build.bat` | 410 | 上游 Windows 一键构建：运行数据表生成脚本、清理产物、调用 Igor + YYC（或 `-vm`） |
| `tools/check_included_files.py` | 116 | 核查 `.yyp` `IncludedFiles` 与 `datafiles/` 磁盘文件的一致性 |
| `tools/enable_bc7.py` | 68 | 批量修改精灵/纹理组 BC7 压缩设置（Windows 纹理编码相关） |
| `tools/enemy_mask_to_rect.py` | 228 | 规范化敌人精灵碰撞掩码矩形 |
| `tools/fill_cucur_pyramid_hard.py` | 102 | 补齐 `cucur_pyramid_hard` 关卡数据 |
| `tools/gen_card_unlock_table.py` | 170 | 生成 `scripts/card_unlock_table/card_unlock_table.gml` 卡片解锁途径表 |
| `tools/gen_level_hashes.py` | 149 | 生成 `scripts/level_hashes/level_hashes.gml`；算法与 `scripts/level_integrity/level_integrity.gml` 及 C++ `LevelIntegrity.h` 逐位一致 |
| `tools/gen_sprite_trim.py` | 107 | 读取 `enemy_init.gml` 与各 `.yy` 的 Keyframes 顺序，量取第 0 帧 alpha 包围盒生成 `scripts/sprite_trim_get/sprite_trim_get.gml` |

### 1.5 上游核心数据规模（v3.2.0，与 `rawfile/data/` 一一对应）

| 表 | 数量 | 上游来源脚本/目录 |
| :--- | ---: | :--- |
| 卡牌 | 86（219 形态：17 单形态 / 5 双形态 / 64 三形态） | `cards_init/cards_init.gml`（新增 `sea_salt`、`ice_cream_pult`） |
| 卡槽精灵/对象映射 | 86 | `slots_init/slots_init.gml` |
| 技能表 | 86 卡 × 9 级 | `skill_init/skill_init.gml` |
| 敌人 | 172 | `enemy_init/enemy_init.gml`（新增 8 常规雪山鼠 + 子实体） |
| BOSS | 43 | `boss_init/boss_init.gml`（新增 `olaf_mouse`、`ice_giant_mouse`、`elsa_mouse`） |
| 地图与节点 | 9 地图 / 163 节点 | `maps_init/maps_init.gml`（新增 `thunder_snowy` 雷雪探险 6 节点） |
| 关卡文件 | 310 | `datafiles/level_data/**`（新增 `snow/*.json` 10 关，其中 `snow/olaf_ice_daytime.json` 配置 `events: snowstorm/5.0s`） |
| 关卡哈希 | 310 | `scripts/level_hashes/level_hashes.gml` |
| 武器 / 宝石 | 18 / 18 | `weapons_init/weapons_init.gml` |
| 时装 | 26（12 卡 + 14 玩家） | `attire_init/attire_init.gml` |
| 食神谱 | 30（3 档 × 10） | `cookbook_init/cookbook_init.gml` |
| 商店商品 | 77 | `shop_init/shop_init.gml` |
| 任务 | 93 | `task_init/task_init.gml` |
| 情报岛 | 卡 86 / 关 69 / 敌 125 描述 | `info_island_init/`、`levels_init/`、`enemy_info_island_init/` |
| 合成规则 | 卡牌升星规则 + 宝石升级规则 | `craft_rule_init/craft_rule_init.gml` |
| 卡片解锁途径 | 63 条 + `"商店购买"` 回退 | `card_unlock_table/card_unlock_table.gml` |
| 进阶叠种表 | 10 项 | `plus_card_init/plus_card_init.gml` |

---

## 2. GML → C++17 核心机制与数值/坐标 1:1 映射表

### 2.1 网格常量与坐标转换

| 常量/函数 | 上游 GML | C++17 | 说明 |
| :--- | :--- | :--- | :--- |
| 逻辑视口 | `room_width=1920` / `room_height=1080`（房间配置） | `kLogicalWidth=1920.0f`、`kLogicalHeight=1080.0f`（`engine/RenderBackend.h:9-10`） | 任意物理表面按 16:9 letterbox 缩放并反算输入 |
| 逻辑频率 | `option_game_speed=60`（2x 加速时 `game_set_speed(120)` 仍为同一逻辑步） | `kLogicHz=60`、`kLogicDt=1/60s`（`RenderBackend.h:11-12`） | 固定步长累加器，每逻辑 Tick 内 1x/2x/3x 重复执行 `Step()` |
| 网格原点 | `global.grid_offset_x = 695`、`global.grid_offset_y = 228`（`objects/obj_battle/Create_0.gml:37-40`） | `kGridOffsetX=695.0f`、`kGridOffsetY=228.0f`（`RenderBackend.h:15-16`） | 完全一致 |
| 单元格尺寸 | `global.grid_cell_size_x = 107`、`global.grid_cell_size_y = 116`（同文件 `:38-39`） | `kGridCellSizeX=107.0f`、`kGridCellSizeY=116.0f`（`RenderBackend.h:17-18`） | 完全一致 |
| 默认盘面 | 9 列 × 7 行（关卡 `map_cols`/`map_rows` 可覆盖） | `LevelConfig.mapCols=9`、`mapRows=7`；加载时 `clamp(cols,1,15)` / `clamp(rows,1,10)`（`DataCatalog.cpp:360-361`） | 上限 15×10 与解析防护 |
| 世界→网格 | `get_grid_position_from_world`（`scripts/get_grid_position_from_world/`） | `col = floor((wx - 695) / 107)`，`row = floor((wy - 228) / 116)`，`valid = IsInsideGrid(col,row)`（`BattleWorld.cpp:107-115`） | 均使用 `floor` 向下取整 |
| 网格→世界 | `get_world_position_from_grid` | `x = 695 + col*107 + 53.5`，`y = 228 + row*116 + 58.0`（`BattleWorld.cpp:117-122`） | 返回单元格中心；上游为格左上基准再偏移，C++ 统一为中心点 |

### 2.2 深度排序（GameMaker `depth` 语义）

- **语义**：GameMaker 中 `depth` **数值越大越靠后（先画）**，数值越小越靠前（后画覆盖）。`SpriteDrawCmd::depth` 注释即“larger draws first (further back), smaller draws on top”（`engine/RenderBackend.h:101`）。
- **C++ 实现**：`GlesRenderer::EndFrame` 在 `:470-474` 对整帧命令执行 `std::stable_sort`，比较器 `a.depth > b.depth`（降序），相等 depth 保持提交顺序（稳定）。
- **实体默认深度公式**：
  - 卡牌：`depth = -(row * 45.0f) - layer * 2.0f`（`BattleWorld.cpp:219`）；
  - 敌人：`depth = -10.0f - row * 45.0f`（`BattleWorld.cpp:314`）；
  - 子弹：`BulletBase::depth = -10.0f`（`EntityBase.h:151`）；
  - 地图对象：`MapObjectBase::depth = 20.0f`（`EntityBase.h:195`）；
  - 战斗背景地图：`500.0f`（`FvmGameApp.cpp:3208-3209`）；棋盘格：`100.0f`（`BattleWorld.cpp:679`）；行守卫：`205.0f - r*20`（`FvmGameApp.cpp:3229`）；弹窗/文字更低（负数）覆盖前景。
- **上游参照**：`scripts/card_depth/card_depth.gml`、`scripts/update_card_depths/update_card_depths.gml` 与 `obj_battle/Create_0.gml` 的 `calculate_plant_depth`；C++ 用统一行/层简化公式近似，用于稳定排序，不改变玩法判定。

### 2.3 卡牌层级映射

上游 `obj_battle/Create_0.gml:84-95`：

| 上游 `global.plant_layers` 键 | 上游值 | 含义 | C++ `CardLayer` | 映射说明 |
| :--- | ---: | :--- | :--- | :--- |
| `normal` | 0 | 普通植物 | `Main = 1` | 主层 |
| `shield_inner` | 1 | 护罩内侧 | `Overlay = 2` | 罩子/瓜皮/防护叠层 |
| `lilypad` | 2 | 莲叶/花盆/木盘类 | `Base = 0` | 水面载体/地基；C++ 限定仅水面放置且每格一个 |
| `shield_outer` | 3 | 护罩外侧 | `Overlay = 2` | 与 `shield_inner` 合并为单一 Overlay 槽位 |
| `coffee` | 4 | 咖啡豆/咖啡粉/棉花糖/冰激凌/苏打气泡 | `Floating = 3` | 独立 Floating 层（`UpstreamCardMeta` 按 `plant_type=="coffee"` 映射）；`EnemyBase::findTarget` 与 `FindFrontmostCardInCell` 跳过 Floating 层，永不被啃食 |

- **铲除顺序**：上游 `global.shovel_order = ["normal","shield","shield_outer","lilypad","coffee"]`（`objects/obj_battle/Create_0.gml:92-93`）；C++ `BattleWorld::ShovelCell` 固定从最高层向最低层 `3 → 0`（Floating→Overlay→Main→Base）尝试，铲除首个 `canShovelRemove=true` 的卡（主角 `canShovelRemove=false`，且 `FvmGameApp::TryExecutePlantOrShovel` 对含主角格直接拒绝并提示）。
- **啃食/索敌顺序**：上游 `global.eat_order = ["shield","shield_outer","normal","lilypad"]`（`objects/obj_battle/Create_0.gml:94-95`）；C++ `EnemyBase::OnStep` 的 `findTarget`（`EntityBase.cpp:209-227`）先跳过 `Floating`；普通鼠（`!giantType`）跳过 `shapeFeature=="dwarf"`（地刺/鼠夹/鱼刺等），仅 `giantType` 啃食；再按“前方最近（`c->x > best->x`）”，同 x 按 `c->layer > best->layer` 取高层；`FindFrontmostCardInCell`（`BattleWorld.cpp`）按 `Overlay(2)→Main(1)→Base(0)` 查找。
- **放置规则**（`BattleWorld::CanPlaceCard(cardId,col,row,shape=0)`，`BattleWorld.h:93`）：`Void` 不可放；`Floating` 无地形限制（即使 `Blocked` 也可，只需 Floating 空）；非 Floating 的 `Blocked` 拒绝；格内 Main 为 `"player"` 时禁止非 Floating 覆盖；`Base` 仅水面且 Base 空；`Main` 需 Main 空（`upgrade` 可替换同层 `target_card`），水面要求 `isWaterOnly || isAmphi || (!isDwarf && 有 Base)`，陆地禁止 `isWaterOnly`；`Overlay` 需 Overlay 空，水面需有 Base；`Floating` 需 Floating 空。
- **叠种/动态加价/技能/休眠**：`UpstreamCardMeta.h` 提供 10 项 `plus_card_map`、7 项白昼休眠阈值、86×9 技能与 219 形态 `featureType/targetCard`；`BattleWorld::GetEffectiveSlotCost`（`BattleWorld.cpp:437`）对 `shape < plusShapeThreshold` 的存活卡累计 +50；`SpawnCardDirect` 对 `featureType=="upgrade"` 调用旧卡 `OnDestroy` 并替换同层卡（不计 `cardLoss`，保留 Base/Overlay）；`skill` 按 `ComputeSkillRatio(skill)` **仅一次**缩放（`InitializeLevel` `:95-124` 归一化 `maxCooldown`，`PlaceCardFromSlot` 不再二次乘）；白昼关卡中 `shape < nocturnalWakeShape` 的卡在 `OnCreate` 后自动 `Sleep`，`CoffeeGroundsCard` 0/1/2 转按同格/3x3/全屏唤醒且不解除 `frozenTimer`。

### 2.4 伤害类型与护甲结算完整矩阵

权威实现：`entry/src/main/cpp/game/core/EntityBase.cpp:261-349`（`EnemyBase::OnTakeDamage`）。总体规则：
- 入口守卫：`!alive || hp <= 0 || amount <= 0` 直接返回 `0`；否则先置 `flashValue = kHitFlash = 150`（即使随后被护盾/防爆拦截，受击闪白仍被设置）。
- `Normal / Lobbed / Pierce` 返回的 `dealt` 含护盾/头盔吸收量；`TrueDamage/Fire/Ice/Ash` 返回实际对 HP 造成量（被拦截返回 0）。
- 结算后 `hp <= 0` 夹紧为 `0`，死亡清理由 `BattleWorld::CleanupDeadEntities` 完成（调用 `OnDie`）。

| `DamageType` | 前盾 `shieldHp` | 头盔 `helmetHp` | 本体 `hp` | 附加状态 | 备注 |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `Normal` | 先吸收，溢出继续 | 再吸收，溢出继续 | 最后扣减 | — | 顺序：前盾 → 头盔 → 本体（`:272-291`） |
| `Lobbed` | **绕过**（不扣） | 吸收，溢出到本体 | 扣剩余 | — | 投掷类（`:293-307`） |
| `Pierce` | **绕过** | 吸收，溢出到本体 | 扣剩余 | — | 穿透/激光/喷雾（与 Lobbed 同分支） |
| `TrueDamage` | **无视** | **无视** | 直接扣 `amount` | — | 真实伤害（`:309-313`） |
| `Fire` | **绕过** | **绕过**（代码直接扣本体） | 直接扣 `amount` | 清除 `iceTimer/isSlowdown/frozenTimer/isFrozen` | 解冻/驱散减速；实现上不走头盔（`:315-323`） |
| `Ice` | 若 `shieldHp > 0` **完全格挡**：返回 `0`，无伤害、无减速 | — | 无护盾时扣 `amount` | `iceTimer = kIceDuration = 600`（10 秒 @60Hz），`isSlowdown = true`（移动半速、周期翻倍） | 对应房东鼠/蝴蝶泳圈鼠盾免疫冰弹（`:325-334`） |
| `Ash` | 若 `ashProof=true` 返回 `0` | — | 否则直接扣 `amount`（无视盾/盔） | — | 秒杀/爆炸类（`:336-342`） |

补充：
- **减速/冰冻生效方式**：`EnemyBase::OnStep` 每帧递减计时器，`isSlowdown` 时移速 `moveSpeed*0.5`、攻击周期 `atkCycle*2`（`EntityBase.cpp:198-204`）；`isFrozen/isScare/isStun` 时跳过行动。
- **子弹碰撞过滤**：`BulletBase::OnStep`（`EntityBase.cpp:377-412`）按行匹配、取 x 方向最近者（`e->x < hit->x`）；若 `targetType != Air` 则跳过 `feature == Air` 的敌人；命中半径 `kBulletHitRadius = 48.0f`；默认 `OnHitEnemy` 造成伤害并销毁子弹（穿透子类覆写）。

### 2.5 关卡哈希校验算法（GML ↔ Python ↔ C++）

三方实现必须**逐位一致**：
- C++：`entry/src/main/cpp/engine/LevelIntegrity.h:12-53`
- GML：`scripts/level_integrity/level_integrity.gml:25-70`（`level_integrity_hash_buffer` / `level_integrity_hex`）
- Python：`tools/gen_level_hashes.py:55-88`（`level_hash`）与 `tools/port_pipeline/extract_tables.py:416-445`

算法步骤：
1. **剥离尾部 NUL**：`while (len > 0 && data[len-1] == 0) --len;`（注意：不是只剥一个，是连续剥完）。
2. **初始化**：`h1 = 0x811C9DC5 (2166136261)`，`h2 = 0x9E3779B9 (2654435769)`，`count = 0`，全部按 `uint32_t` 溢出回绕。
3. **逐字节**遍历 `0..len-1`：
   - 若字节为空白 `0x20`(空格)、`0x09`(TAB)、`0x0A`(LF)、`0x0D`(CR)，**跳过且不计入 count**；
   - `++count`；
   - `h1 ^= b; h1 = rotl32(h1, 13); h1 = h1 + (h1 << 5) + 0x7F4A7C15;`（`h1 << 5` 与加法均为 32 位无符号回绕）
   - `h2 = h2 + b + 0x165667B1; h2 ^= (h2 >> 15); h2 = h2 * 3 + 0x85EBCA6B;`
4. **混入计数**：`h1 += count; h2 ^= count;`
5. **输出**：`printf("%08x%08x", h1, h2)` → **16 位小写十六进制**。

特性：对缩进与 CRLF/LF 免疫；尾部 NUL 免疫；半截读取因 `count` 参与而可分叉。测试向量：`cookie_island.json` 的哈希为 **`f4510af903ca79fc`**（`tests/headless/test_battle_core.cpp:335-365`，并验证注入空白及追加 4 个 NUL 后哈希不变）。

`DataCatalog::LoadLevel` 在 `verifyHash=true` 时先对原始字节计算哈希并与 `level_hashes.json` 的 `"level_data/<rel>"` 比对（`DataCatalog.cpp:329-341`）；不一致直接拒载。当前 310 关三方比对 0 差异。

### 2.6 Stage 1/2/3/4/5 关键机制移植补充（Stage 5B 实装）

#### 2.6.1 `UpstreamCardMeta.h`（86 卡 / 219 形态 / 10 加费 / 7 夜行 / 86×9 技能）
- 纯头文件静态只读表，零异常，仅由 `DataCatalog.cpp:149` 包含调用 `ApplyUpstreamCardMeta(def)`（公开包装 `UpstreamCardMeta.h:517`，内部表 `:487`），保留既有 `cardSlotSprite` 与 `attackType`。
- `kCards[86]`（`:46`）：每卡 `plantType` → `CardLayer`：`lilypad→Base`（`wooden_plate` 3 形态）、`shield_outer→Overlay`（`melon_shield` 3 形态）、`coffee→Floating`（`wooden_cork/coffee_grounds/cotton_candy/ice_cream/soda_bubble/sea_salt`）、其余 `Main`；并携带 `plusShapeThreshold`（10 卡：`large_fire=2`、`takoyaki=2`、其余 8 卡=1）与 `nocturnalWakeShape`（7 卡：`coffee_cup/coffee_pot/oden_pot=1`、`rotating_coffee_pot/ice_bucket_bomb/kettle_bomb=2`、`water_tea_cup=99`）。
- `kShapes[219]`（`:135`）：`(cardId, shape) → {plantType, featureType, targetCard}`，覆盖 `plant_type/feature_type/target_card`（`upgrade=11`、`water=5`、`amphi=10`、`dwarf=9` 等）。
- `kSkills[86]`（`:357`）：按上游 `skill_init.gml` 精确求值 9 档 `std::array<float,9>`（如 `1.3*60=78.0f`），`CardDef::ComputeSkillRatio`（`GameDataTypes.h:42-45`）以 Lv.0 为基准缩放；`flame_produce` 直接取档位值（`small_fire` 25→48）。

#### 2.6.2 `RowGuard` 行守卫状态机（`obj_cat`）
- `RowGuardState{Idle=0,Awake=1,Attack=2}`、`RowGuard` 结构位于 `BattleWorld.h:47-66`；接口 `EnableRowGuards`（`:100`）、`SpawnExtraRowGuard`（`:101`）、`GetRowGuards`（`:102`）、`GetCatLossCount`（`:103`）、`GetCardLossCount`（`:105`）、`AddCardLoss`（`:106`）、`DestroyCardsInCellByEnemy`（`:107`）、`ForceDefeat`（`:108`）、`GetTimeFeature`（`:109`）、`GetRemainingTimeFrames`（`:110`）、`SetDifficultyHpRatio`（`:111`）、`SetCellTerrain`（`:112`）。
- 实现（`BattleWorld.cpp`）：`EnableRowGuards`（`:493`，默认每行 1 只，水行/`forceCrabAllRows` 用 `spr_crab`，初始 `canLoss=true`、`x=631.5`）；`SpawnExtraRowGuard`（`:523`，`canLoss=false`、初始 `Attack`，用于 `cateye_gem`/牛firework，不计入 `GetCatLossCount`）；`StepRowGuards`（`:984`，在 `StepEntities` 后、`CleanupDeadEntities` 前调用）：每帧 `++timer`；`Idle` 检测同行存活 `|x-g.x|<=120` 且 `hp>0`、不在 57 项 `ignore_list` 且不在 9 项 `target_ignore` → `Awake`；`Awake` `++attackTimer`，超过 `6*(crab?6:4)` 转 `Attack`；非 `Idle` 对同行 120px 内不在 `ignore_list` 的敌人直接 `hp=0;alive=false;EmitVfx(...,1.6,18);EmitSfx("snd_hit3",0.7)`；`Attack` 以 `moveSpeed*dirX` 冲锋，`x>2200||x<-200` 离场。
- 判负（`CheckWinLose` `:1095`）：`kDefeatBoundary = kGridOffsetX-150 = 545`；`mouse_train_1` 不判负；同行存活守卫在 120px 内保护普通敌人，但 `hercules/thor/war_god` 无视猫保护直接判负；`timeLimitFrames_>0 && battleTick_>=timeLimitFrames_` 判负；`hpRatio_` 默认 0.2/Hard 0.5，`StepWaveSpawner`（`:887`）在非 BOSS 波且存活非 obstacle 敌人 HP≤`hpRatio_*currentSubwaveTotalHp_` 且 `waveCountdown_<(max-min) && >30` 时置 30 提前刷波。

#### 2.6.3 `BattlePlayerSystem`（两栖主角 + 18 武器 + 18 宝石）
- `BattlePlayerSystem`（`BattlePlayerSystem.h:23`，196 行；`.cpp` 1,867 行）由 `FvmGameApp::StartBattle`（`FvmGameApp.cpp:1022`）在 `BattleWorld::InitializeLevel` 后调用 `ResetForBattle`（`.cpp:764`）初始化；Stage 6B 真实 UI 入战统一 `StartBattle(true)` 置 `awaitingInitialPlayerPlacement_`、`SetDeployArmed(true)` 与 `battle_.SetPaused(true)`，移除旧 HUD【主角出战(P)】/P 键，改由开局 `spr_place_player_tip @1.8` + 合法格 0.5 alpha 残影 + 指针跟手预览引导点击合法格 `DeployAt`（`BattlePlayerSystem.cpp:914`）后自动解暂停；`BattlePlayerSystem::Render`（`.cpp:1724`）不再重复绘制部署提示。
- 部署 `DeployAt`（`.cpp:914`）：两栖（非 Void/Blocked 且 Main 空），水格自动免费 `SpawnCardDirect("wooden_plate")`，生成 `player` 卡（`PlayerCard` `:96`，HP = `600 + 副武器 hpIncrease + health_gem.hpIncrease*(lv+1)`，`canShovelRemove=false`，受击 600 帧后每帧 +1 HP，死亡触发 `ForceDefeat`）。
- 主武器 `FireMainWeapon`（`:1441`）支持 12 把主武器弹道（直射/双发/冰枪/猫枪/水枪/泡泡/榴弹/追踪等），过火盆遵循 2 次点燃逻辑；超级武器 `FireSuperWeapon`（`:1644`）支持 `howitzer/enhanced_howitzer` 空爆与 `rotating_water_gun` 范围伤害。
- 主动宝石 `ExecuteActiveGem`（`:1068`）：`laser_gem`（清行 900 真伤）、`bomb_gem`（5 点 3×3 900 真伤）、`cateye_gem`（按 `range` 生成额外 `RowGuard`，`canLoss=false`）、`freeze_gem`（全屏 `frozenTimer=480`、`iceTimer=1200`）、`starlight_gem`（随机星落 900 真伤+25 火苗）、`holy_gem`（全屏卡片回满并维持神圣时间）。`HasUsedWeaponsOrGems()` 在英雄开火或触发主动宝石后为真，传入战斗结算。

#### 2.6.4 `SaveManager` PC v1.4→v1.9 双向互导映射
- 识别：`IsUpstreamPcSaveJson`（`SaveManager.cpp:1721`）通过存在 `player` 对象或 `unlocked_cards` 数组且无驼峰 `playerLevel` 判定；`Deserialize`（`:1703`）自动分流到 `ImportUpstreamPcSave`（`:850`）。
- 迁移链 `ApplyUpstreamMigrations`（`:776`）：`1.4→1.5`（`cocoa_island_night` 补 `double_water_gun`；`abyss` 补 `chocolate_pult` `skill=5`）、`1.5→1.6`（`attires=[]`）、`1.6→1.7`（`player.crown_version="0.0.0"`）、`1.7→1.8`（`equipped_cookbook=[[],[],[]]`）、`1.8→1.9`（`cheese_castle` 补 `holy_gem`）；`v<1.4`（`1.0..1.3`，含字符串 `"1.3"`）拒绝。
- 字段映射：`player{level,experience,gold,name,total_time}`→`SaveData`+`pcMeta`；`unlocked_cards[{id,level,shape,skill,max_level,max_shape}]`→`cards[]` + `materials["pc_card_skill:<id>"]`；`completed_levels`→`clearedLevels`；`inventory`→`materials`+`campCurrency`；`unlocked_items`→`materials["max_deck_slots"]`、`maxSkillLevel`、`eliteUnlocked`+`pcMeta/settings`；`unlocked_weapons/gems`→`settings["weapon:/gem:<id>"]`+`gem_lv`；`equipped_items`→`equip_slot/equip_gem_n/equip_gem`；`saved_decks[6]`→`activeDeck`(首套)+`pcMeta["pc_saved_decks_json"]`；`attires`→`settings["attire:..."]`+`equip_player_attire`/`cards[].attireId`（`brazier_taurus=4`、`player_attire_1=13`）；`equipped_cookbook`→`equippedCookbook`。
- 导出：`SerializeUpstreamV19`（`:1744`）输出 `version: 1.9` 蛇形 JSON（保留 raw `unlocked_cards/weapons/gems/tasks/attires/saved_decks` 副本并同步最新数值），`SaveUpstreamV19ToFile`（`:2325`）复用原子写盘（`.tmp+fsync+回读+rename+回读`）。`FvmGameApp::ImportExternalSaveJson`（`FvmGameApp.cpp:328`）/`ExportSaveUpstreamV19Json`（`:346`）+ `OhosAppHost`（`OhosAppHost.cpp:119/132/143`）+ N-API/ArkTS `DocumentViewPicker` 已打通。
- 兼容注意：v1.4 迁移 `1.5→1.6` 阶段按上游 `load_file.gml` 行为写入空 `attires` 数组，因此若手工在 v1.4 JSON 中预置 `attires` 会被该步覆盖；玩家/卡片时装导入应使用含 `attires` 的 v1.5+（v1.9）JSON，已由 `UpstreamSaveMigration` 套件覆盖。

#### 2.6.5 避坑铁律
- **波次 `min_wave_time`/`max_wave_time`/`local_min_wave_time`/`local_max_wave_time` 原生即为 60Hz 帧数，不是秒**：`DataCatalog.cpp:375` 直接 `lround`，严禁再乘 60；仅 `time_limit`/`first_wave_delay` 是秒。`swc.delayFrames = swc.maxWaveFrames`；`local_min` 判断用 `>0.0f` 允许 `1.0`。
- **BOSS 血量倍率独立**：`boss_1_hp_modify`/`boss_2_hp_modify` 直接乘对应 BOSS 基础 HP（`wc.boss1HpModify/boss2HpModify`），绝不与顶层 `hp_modify` 相乘；普通敌人仍用顶层 `hp_modify`；`boss2` 独立随机行 `row=-1`。
- **`brazier` `shape 1/2` HP 250 已含在 `cards.json`**：`brazier` 形态 1/2 的 17 星 `hp` 数组上游已为 250，`SpawnCardDirect` 直接取表值，**严禁再二次乘 5**；`shape 1/2` 的 `atk` 表值已为 2.3。
- **`cooldown` 技能只缩放一次**：`BuildBattleDeckSlots`/`StartBattle` 仅填 `skill` 与基础 `maxCooldown=st.cooldown[star]`（已含食神谱/宝石加成）；`BattleWorld::InitializeLevel` 统一乘一次 `ComputeSkillRatio` 并夹逼 `>=30`，`PlaceCardFromSlot` 直接复用 `slot.maxCooldown`。
- **`coffee_grounds` 唤醒不清除冰冻**：`CoffeeGroundsCard` 范围循环只加 `awakeBuffTimer` 并在 `Sleep→Idle` 时唤醒，不修改目标的 `frozenTimer/isFrozen`；自身每帧清理自身冰冻状态不属于唤醒目标范围。
- **Floating 不参与啃食/前卡查询**：`EnemyBase::findTarget`、`FindFrontmostCardInCell`、铲子按层顺序均需跳过 Floating，`CanPlaceCard` 则允许 Floating 在非 Void 地形（含 Blocked）与 Main 叠放。

#### 2.6.6 Stage 4 全量合流与 Stage 5 性能/平台底座


- **Stage 4 18 BOSS 全量合流**：`Phase4EnemiesA.cpp` 删除 #10–#18 旧桩与 `Phase4BossBase`，保留 58 常规/精英 + 9 精修 BOSS（#1–#9，`RefinedBossBase` `:2968`）+ 7 子实体；`RegisterPhase4EnemiesA()`（`:5514`）末尾直接调用 `RegisterPhase4BossesA2()`。`Phase4BossesA2.cpp` 提供 9 个 1:1 火山/魔塔/列车 BOSS（#10–#18，`BossA2Base` `:311`）与 10 子实体（`RegisterPhase4BossesA2` `:4903`），双 CMake 均已加入该源文件。完整测试见 `Stage4All18BossesAndCardsParity`（`tests/headless/test_battle_core.cpp:3036`）：18 BOSS + 17 子实体注册实例化、`irritable_jack` 60,000 HP、`mouse_train_1_body/mouse_train_2_body/iron_man` 100% 伤害转发、`mouse_train_2` SKILL1 1% maxHp 激光打断与左行退场不误判负、压主角 10 HP 不死、`fruit_tart` 直射不加成/臭豆腐毒雾不二次乘算、`bull_firework` 二转双牛、`iron_fishbone` 固定 900 自损、`fog` 动态联动 `MapHazardSystem`。
- **8 槽多纹理合批**：`GlesRenderer.cpp` 复用 `InstanceVertex::extra1[1]` 存槽号 `0..7`；VS `flat out int vTexSlot`（`:13-50`），4 个 FS 声明 `uTex0..uTex7` 与 `sampleBatchTex` 条件分支（`:52-227`），链接后 `glUseProgram` 查询并 `glUniform1i`（`:410-432`）；`FlushBatch` 循环绑定全部 8 槽（不合法槽回退 `whiteTexture_`）并 `glActiveTexture(GL_TEXTURE0)`（`:555`），VBO 改精确 `byteLen` 的 `glBufferData(..., GL_STREAM_DRAW)`；`EndFrame` 按 `ShaderMode` 维护 `activeTextures[8]`，满槽/满 4096 flush，零旋转走 `(1,0)` 快路径（`:586`）。
- **文字 2× 超采样 + 同帧钉住**：`OhosTextRasterizer.cpp:19` `kSupersample=2.0`；`TextAtlasCache` 上限 640、`BeginFrame()/GetCachedCount()`、`lastFrameId` 钉住驱逐（`TextAtlasCache.h:109-130`、`TextAtlasCache.cpp:40-117`）。
- **FFRT 异步图集预解码**：`SpriteAtlasManager` OHOS 路径 `#if defined(FVM_PLATFORM_OHOS)` 引 `<ffrt/task.h>`，以 `fvm_atlas_dec`/`ffrt_qos_user_initiated` 提交 `ffrt_submit_f`（`SpriteAtlasManager.cpp:128-163`），宿主机路径 2 条后台 `std::thread`（`:20-86`）；后台仅碰共享 `AsyncState`，不触 `GroupBundle/groups_/loadedPages_/renderer_`；渲染线程 `BeginFrame` 调 `PumpAsyncUploads(3)`（`:342-418`），`GetOrLoadPage` 优先消费 ready/等待在途页（`:420-484`）；`FvmGameApp` 在 `Initialize/EnterReadyRoom/LaunchCustomLevel` 异步预热 UI/Default/关卡图/卡/子弹/特效/敌人与 BOSS 精灵。`entry/src/main/cpp/CMakeLists.txt` OHOS 分支为 `fvm_engine_core` 定义 `FVM_PLATFORM_OHOS=1` 并链接 `hilog_ndk.z ffrt.z`。
- **实机 UI 缺陷修复与键鼠交互**：`TownPanelsUI.cpp` 商城右翻页 `scaleX=-1.8f` 镜像（`:1137`）、合成屋金币数字居中胶囊底框（`:1498`）、`Tick` 开头右键关闭弹窗（`:391-395`）；`FvmGameApp.cpp` `Render()` 增 `text_->BeginFrame()`（`:2618`）、主角 HUD 颜色按 `0xRRGGBBAA` 修正（`:3789`）、跟踪 `wasPlayerDeployed_` 弹出「★ 主角已上阵！」（`:2220`）、右键取消选卡/铲子/部署（`:2028/2049`）、F3=2092 性能徽标（`:1246`）、暂停菜单性能面板文案与波次/结算文案打磨；`BattlePlayerSystem.cpp` 将 `spr_howitzer_bullet` 修正为上游真实 `spr_mightygun_bullet`（`:557, 1672`）。悬停格保持上游简洁半透明卡牌 ghost preview，不添加非原版全盘高亮/自定义横幅/额外文字角标。
- **120Hz Soloist + TSFN + Back 拦截**：`OhosAppHost` 统一 `ApplyExpectedFrameRate(60,120,120)`（`OhosAppHost.cpp:49/54/151/252`）、`window_inactive` 降 `{30,60,30}`（`:163`）、`background` Stop / `foreground` 重置 `lastFrameTsNs_=0` 后 Start（`:136-165`）；`first_frame/import/export` 经 `napi_create_threadsafe_function` 非阻塞推送，`Index.ets:31-42` 移除 250ms 轮询并保留 `onBackPress()`；`FvmGameApp::CanConsumeBack/HandleBackNavigation`（`FvmGameApp.cpp:945-995`）逐级关闭弹窗→战斗暂停→Ready→Map→Menu→顶层 false；`RuntimeStats` 增补 `quads/vramBytes/asyncDecodedPages`（`NapiEntry.cpp:151-153`、`index.d.ts:7-9`）。回归见 `Stage5AsyncAtlasAndBackNavParity`（`test_battle_core.cpp:3381`）。

#### 2.6.7 Stage 6A/6B 原版界面、图集防抖动与全屏切换映射

- **图集防抖动**：上游战斗单帧约 28 页热工作集（~442 MB）；`SpriteAtlasManager::EvictToBudget`（`SpriteAtlasManager.cpp:487`）把保护条件从仅当前帧扩展为当前帧 + 紧邻上一帧 `it->second.lastFrameId + 1 >= currentFrameId_`（`:496`），冷页仍按 `lastUsedSeq` LRU 驱逐到 80% 预算；`OhosAppHost::InitGameAppOnRenderThread`（`OhosAppHost.cpp:404`）为 2in1/tablet 设 560MB、手机 480MB（`:417-420`）；`FvmGameApp::EnterMenu/EnterMap/EnterTowerCake`（`FvmGameApp.cpp:772/800/823`）调用 `EvictUnusedExcept("maps", "player")` 回收上一场战斗冷敌鼠组。
- **5 存档槽 + 扩展回调**：`FvmGameApp` 持久化 `saves/active_slot.txt` 与 `saves/save1..save5.json`（默认槽 1 兼容既有 `save1.json`）：`LoadOrInitSave`（`:391`）、`SwitchSaveSlot`（`:421`）、`QuerySaveSlotSummary`、`PersistSave`（`:462`）；`OhosAppHost::ExportPcV19SaveJson`（`OhosAppHost.cpp:209-226`）文件兜底优先读取活跃槽并回退 `save1.json`。`Initialize`（`FvmGameApp.cpp:201`）绑定 `TownPanelsUI::SetExtendedMenuCallbacks`（`TownPanelsUI.cpp:178`）的切槽/摘要/当前槽/配置变更/全图鉴解锁 5 个回调；读档/切槽将 `pc_difficulty`（0..3，`hardMode_=difficulty>=1`）、`cfg_show_perf`、`cfg_pause_dim`、`cfg_bgm_vol`、`cfg_sfx_vol`、`cfg_muted` 同步到应用与 `AudioMixer`（`SyncSettingsFromSave`），`Tick` 每帧递增 `pc_player_total_time`。
- **全局菜单与 7 大城镇弹窗**：`TownPanelsUI` 新增 `ConfigMenu`（`TickConfigMenu` `TownPanelsUI.cpp:2943`，4 页签、双音量滑条直连 `AudioMixer::SetBgmVolume/SetSfxVolume`（`AudioMixer.cpp:97/105`）、4 档难度 `spr_option_menu_difficulty`）、`EditMenu`（`TickEditMenu` `:3258`，5 槽按钮/称号/时装/导入导出/全图鉴解锁）、`CreditsMenu`（`TickCreditsMenu` `:3444`，无底图黑遮罩 + 5 链接按钮）；Package/Shop/CampShop/Craft/Cookbook/Task/InfoIsland/Laboratory 按原版贴图与确认框原版化（如 `spr_craft_confirm_btn@1.8`、`spr_cookbook_equip_btn@0.9`、`spr_task_claim_btn`、`spr_stage_item/detail`），`kMaxCookbooksPerTier=2`。
- **主界面/地图/魔塔/备战室 1:1 映射**：`obj_player_info_ui` → `DrawPlayerInfoHud`（`FvmGameApp.cpp:3222`）：`spr_player_info_ui @(100,0) @0.9`、`spr_player_levels @(x+140,y+38) @1.3`（帧 `clamp(level-1,0,79)`）、`v3.2.0` / `GetPlayerName` / `X小时Y分` / 10-20-30-40-50-60 七档称号；4 枚左中原点斜排按钮 `spr_credits_btn @(x+405,y+35) @1.8`、`spr_fullscreen_btn @(x+385,y+73) @0.9`、`spr_edit_btn @(x+362,y+113) @0.9`、`spr_config_btn @(x+339,y+153) @0.9`；`EventEntranceList` 实验室图标在 Menu/Map `(600,20) @0.9` 无底框；世界地图 9 图按钮 + `spr_world_map_btn @(975,380) @1.8` + `spr_world_map_close_btn @(1580,130) @1.8`，`thunder_snowy` 可从 `obj_camp_port_menu` 进入、`desert_trip` 只保留在 `obj_camp_port_menu`（`TickCampPortModal` `:1672`，四航线/锁 `@1.8`）；TowerCake 移除难度胶囊，`hardMode_` 开局先弹 `obj_tower_cake_confirm_menu` 等价 `DrawConfirmDialog`（`:3274`）。
- **备战室 / 战斗 1:1 映射**：`Ready`（`TickReady` `:1669` / `RenderReady` `:3475`）`BeginFrame(0,0,0,1)` 后单次居中 `spr_ready_room_bg`，移除返回按钮/解锁调试字/左侧黑框；`obj_level_preview` 样式全屏地图 + 0.7 遮罩 + 普通敌人/BOSS 分页（滚轮翻页 + 右上关闭/右键关闭）；已选卡槽每页 11 格（页 1 `0..10`，页 2 `10..20` 重叠，最多 21 槽，`spr_ready_room_slot_btn` 镜像 `+1.8/-1.8`）；6 枚 `spr_deck_select_btn_1..6 @0.45` 真实读写 `ProgressionSystem::SaveCustomDeckSlot/LoadCustomDeckSlot`（`ProgressionSystem.cpp:3021/3046`）并保存/清空；右下羊皮纸显示首通/重复奖励，卡片属性悬浮 Tooltip，右键卡池卡循环已解锁形态；`spr_quit_btn` 弹 `spr_battle_escape_menu @1.5` 退出确认。
- **战斗/暂停/结算映射**：`StartBattle(bool interactivePlayerPlacement=false)`（`FvmGameApp.cpp:1022`）默认 false 保证既有 17 套零改动，真实 UI 入口传 true；开局暂停由 `SetPaused`（`:1134`）、`HandleBackNavigation`（`:1150`）、暂停菜单继续、空格共用 `awaitingInitialPlayerPlacement_` 保护；`autoCollectFlame_` 默认 true，`UpdateFlameAutoCollect`（`:2209`）按火苗 ID 计时满 60 帧触发 `HarvestFlamesWithVfx` 飞入动画，指针近距仍立即拾取；左上 `(12,25)` “加速:关/开（shift）” + `Shift(2047/2048)`/点击切换 1x/2x，右上仅 `spr_common_button @0.55` “菜单”；`create_battle_slots` 1..14 水平（startX=535,y=90,step=90）+ 15..21 右侧折行（x=1795, y=90+(i-13)*118 + `spr_slot_corner/right`）；四阶铲子 `spr_shovel/spr_copper_shovel/spr_silver_shovel/spr_gold_shovel`（`ProgressionSystem.cpp:2931`）+ `GetShovelFlameRecoveryRatio`（`:2941`）按基础火苗比例 floor 返还 `AddFlame` 并飘字；`obj_card_preview` 预览移除十字/色块，合法格 0.5 alpha `@1.8` 残影 + 指针 1.8 跟手卡；暂停菜单 `spr_pause_menu @1.5` + 退出/重开二次确认 + 设置直达 ConfigMenu；两阶段结算（21 帧 `spr_win/lose @1.8` 停帧 20，胜利第二阶段左栏统计/右栏奖励）见 `RenderBattle`（`:3894`）。
- **ArkTS 全屏**：`Index.ets:31-78` 监听 `'toggle_fullscreen'`，`handleToggleFullscreen()` 经 `window.getLastWindow(ctx)` 在 `try/catch` 内读取 `getWindowStatus()`，`FULL_SCREEN/MAXIMIZE` 调 `recover()`，否则 `maximize(window.MaximizePresentation.ENTER_IMMERSIVE)`，失败回退 `setWindowLayoutFullScreen(true)`。
- **回归**：第 18 套件 `Stage6UpstreamUiAndMenusParity`（`tests/headless/test_battle_core.cpp:3519`）覆盖上述 7 组断言；在 Stage 7E 全量基线中与其余 18 套件共 19 套件 / 3810 断言全绿。

#### 2.6.8 Stage 7A–7E（上游 v3.2.0、第 9 章雷雪探险、4399 场景融合、120Hz 亚帧插值）

| 上游 v3.2.0 规格 | C++17 落点 | 说明/锚点 |
| :--- | :--- | :--- |
| `scripts/card_unlock_table/card_unlock_table.gml` 63 映射 + `"商店购买"` | `ProgressionSystem::GetCardUnlockLocation`（`ProgressionSystem.h:322`）；`TownPanelsUI` Package 右页签 0 | 展示目录全部 86 卡；未拥有置灰 `dimmed=true`，悬停浮签与点击 toast `"解锁方式：..."` |
| `info_island_level_reward.gml` + `info_rows=35` | `ProgressionSystem::GetInfoIslandRewardLevelId/GetInfoIslandLevelRewardLines`（`ProgressionSystem.h:323-324`）；`TownPanelsUI::RenderInfoIsland` | 3 处火山遗迹合并映射；首通奖励 7 行；4 列×35 行=140 槽；关卡页缓存与切页滚动归零 |
| `gem_stat_info.gml` 全 18 宝石 | `ProgressionSystem::GetGemStatLines`（`ProgressionSystem.h:327`）；Package 当前槽宝石数值面板；Craft 宝石页 | 数组按星级索引夹取、标量原样；`atk_ratio`×100%；`attack_gem/gale_gem/power_gem` 联动当前槽武器 `atk_impact`/`cycle_impact` |
| `task_tip.gml` / `task_cat_notice.gml` | `ProgressionSystem::ComputeTaskTipMode/ComputeTaskCategoryRedDots`（`ProgressionSystem.h:428-429`）；`FvmGameApp::DrawTownBottomDock` 气泡 `spr_task_tip@1.6`；任务板双层红点 | `task_viewed:<id>` 持久化；红点外圈 rgb(104,10,10) r=10、内圆 rgb(232,42,34) r=7.5；气泡在初始化/进房间/关弹窗/存档变更时刷新 |
| `task_cat_notice` 五类 `island_notice` + `camp_port_tip` | `FvmGameApp::TryShowIslandNotice/TickIslandNotice/RenderIslandNotice`（`FvmGameApp.cpp:395/438/472`） | 仅 `RoomId::Map`；`pcMeta["island_notices"]` 记录；`spr_battle_escape_menu@1.5 + spr_common_button@0.75`；`pcMeta["camp_port_tip_done"]="1"` 永久隐藏港口引导 |
| `obj_camp_port_menu` 雪山航线 + 2 帧防穿透 | `FvmGameApp::TickCampPortModal`（`FvmGameApp.cpp:1672`）、`StartCampPortRoute`（`:388`） | `spr_camp_port_snowymountain_btn@(720,250)@1.8` 解锁 `thunder_snowy`（Lv.20/沙盒），`campPortCloseCountdown_=2` 两帧后 `SelectMap+EnterMap`；`thundercity/wonderland` 保持 99 级锁定 |
| 第 9 章雪地 2 卡 + 8 敌 + 3 BOSS | `game/cards/snow/SnowCards.{h,cpp}`（`RegisterSnowCardsAndBullets` `:450`）、`game/enemies/snow/SnowEnemies.{h,cpp}`（`RegisterSnowEnemies` `:2591`） | `sea_salt` 解冻解石化/海盐护盾；`ice_cream_pult` 首发大雪糕 2× 直击+溅射+冻结；`snow_normal/football_fan/balloon/skiing/ice_cart/snowball/snow_giant/seal`；`olaf_mouse/ice_giant_mouse/elsa_mouse`（Elsa 全程 Air）；双 CMake 接入 |
| 雪地空波次与暴风雪 | `FvmGameApp::InjectSnowyPioneerWaves`（`FvmGameApp.cpp:896`）、`StartBattle`（`:1326`）、`PrefetchActiveLevelAssets` | 不改 rawfile，内存注入 5 波（8 新鼠 + 5 波 BOSS 按关卡路由）；`olaf_ice_daytime` 5.0s，其余 12.0s；预热 `pack_snow_mountain` 6 页 |
| `obj_craft_bg` 4399 强化台 | `ProgressionSystem::Compute4399CraftSuccessRate/Get4399CraftInsuranceFee/Attempt4399CardStarCraft`（`ProgressionSystem.h:349-352`）；`TownPanelsUI::TickCraft/RenderCraft` | 四叶草 0~4 阶倍率 `1.0/1.2/1.4/1.8/2.0`；6 星+ 掉星风险；保级保险 `spr_option_setting_toggle`；移除蓝转职/技能胶囊；4 参 `UpgradeCardStar` 保持必成 |
| 4399 主城 6 建筑热区 | `FvmGameApp.cpp:202` 热区表、`TickMenu` `:1839`、`RenderMenu` `:3598` | 魔塔 `{816,385,310,175}` / 合成屋 `{545,220,200,275}` / 商城 `{486,505,195,190}` / 灯塔 `{1566,445,215,330}` / 背包 `{1286,140,250,275}` / 任务 `{1231,418,290,257}`；仅悬停绘制暖金呼吸高光与金色木牌 `"★ 名称 · 点击进入"` |
| 120Hz 亚帧插值 | `FvmGameApp::SetRenderAlpha/LerpSnapAxis/SnapshotBattleInterpolation`（`FvmGameApp.h:60-62`；`.cpp:327/331/353`）；`OhosAppHost.cpp:600` | 敌/弹/守卫/火苗/选卡滚动条线性插值，`>160px` snap 防 BOSS 瞬移拉丝；飞火苗/飞卡/飘字连续 `age+(alpha-1)`；`ConfigMenu` `(1160,550)` `"120Hz 平滑插帧"` 独立回调；`ConfigChangedFn` 未改 |
| HMS `GameServiceKit` 场景感知 | `OhosGamePerformance.h:21-23`（`UpdatePackageInfo/UpdateConfigInfo/UpdateSceneInfo`）；`OhosAppHost.cpp:464/478/607` | 所有新符号 `dlsym` 可选解析、缺失优雅 no-op/日志；战斗 `sceneID=7, SIL_LEVEL5`；城镇 `sceneID=4, SIL_LEVEL3`；初始化/开关/房间切换调用 |
| 难度缩放与战斗细节 | `FvmGameApp::StartBattle`（`:1326`）、`TickBattle`（`:2695`）、`RenderBattle`（`:4409`） | 难度 HP ×0.8/1.0/1.2 仅作用于关卡副本；`mouseY+35` 落格；已选卡槽取消前置；占格主角提示 `snd_button`；`isMedusaStatue` 替换绘 `spr_medusa_statue@1.8`；`isFrozen` 叠绘 `spr_mouse_frozen@(x,y+95)`；`tower_cake_35_3` 显示 `"35-3"` |
| 第 19 套件 | `Stage7Snowy4399And120HzParity`（`tests/headless/test_battle_core.cpp:4031`，注册 `:4695`） | 覆盖雪地 2 卡/3 BOSS/暴风雪、港口 2 帧/先锋波次、4399 倍率保险、HandleBack 分层、6 建筑、120Hz 中点/snap、难度缩放；同时 `Phase4FullContentParity` 移除 `kPendingStage7BC` 白名单，86/172/43 全量强制注册 |

#### 2.6.9 Stage 8–10（应用元数据、全局排版精修、同根 Fork 与双路径管线）

- **元数据与多语言（Stage 8）**：`AppScope/app.json5` 对齐上游 `v3.2.0` / `3.2.0.0`；`AppScope/resources/{base,zh_CN,en_US}/element/string.json` 与 `entry/src/main/resources/{base,zh_CN,en_US}/element/string.json` 键集合一致；分层图标 `background.png`（1024×1024 全不透明暖金放射渐变）+ `foreground.png`（上游 `spr_game_logo` 主标题，760×272 居中，安全边距 ≥132px）同步写入 `AppScope`/`entry` 双路，`startIcon.png` 256×256 圆角合成；启动背景色 `#14100C`。
- **全局文字排版精修（Stage 9）**：`engine/TextAtlasCache.h` 新增 `TextStyleSpec::CleanInk` 与 `DrawTextAligned(originX/originY)`，`InkOnLight` 去除黑描边；`FvmGameApp.cpp` / `TownPanelsUI.cpp` 完成任务气泡、4399 主城热区与铭牌、ConfigMenu 动画胶囊、背包/合成屋/商城金币右对齐、卡砖去转职胶囊、魔塔层数限宽、背包宝石数值卡 `y<=928`、合成屋顶部对比条/四叶草布局/实时成功率、商城确认框与商品格、实验室 `(1040,182,1.32)` 详情入框、EditMenu 输入胶囊对齐、备战室衬底与 `thunder_snowy` 真名铭牌、战斗 `F3` 单行徽标/波次名上移/BOSS 血条高对比等 12 项精修。
- **同根 Fork 与管线（Stage 10）**：`tools/port_pipeline/{extract_tables,pack_atlases,convert_audio,verify_assets}.py` 与 `tests/headless/CMakeLists.txt` 探测 `<repo>/third_party/FVM-Reborn/FVM-reborn.yyp`，不存在则回退仓库根；`scripts/rebuild_assets.sh` 提供全量 / `--verify-only` / `--data-only`；`scripts/sync_upstream.sh [branch]` 执行 `git fetch upstream` → `git merge` → 重建资产 → Headless 回归；`scripts/build_and_deploy.sh` 使用 `build-profile.local.json5` 临时交换并以 `trap` 自动恢复公开脱敏 `build-profile.json5`。

---

## 3. 全量实体与系统文件级对照索引

### 3.1 如何定位上游定义

| 实体类别 | 上游注册/数据入口 | 上游对象/资源定位 | C++ 运行时入口 |
| :--- | :--- | :--- | :--- |
| 卡牌 | `scripts/cards_init/cards_init.gml`（`register_plant_lite(id, shapes)`，含 `hp/cost/atk/range/cooldown/cycle`）；`scripts/slots_init/slots_init.gml`（`register_card(id, obj, [{shape,sprite,cost,cooldown,plant_type,feature_type,target_card}])`） | `objects/obj_<card_id>/`（86 张卡全部存在同名对象目录）；精灵 `sprites/spr_<card_id>*` | `DataCatalog::LoadCards`（JSON `cards.json`）→ `BehaviorRegistry::CreateCard(id)`；精灵解析 `FvmGameApp::CardSpriteName`（`FvmGameApp.cpp:416-444`）+ `kCardShapeSpriteOverrides` 74 条覆盖表（`:82-157`） |
| 子弹 | 各卡对象 `Step_0.gml`/`Create_0.gml` 中 `instance_create_depth(..., obj_<x>_bullet)` | `objects/obj_<bullet_name>/`（如 `obj_xiaolongbao_bullet`、`obj_icelongbao_bullet`、`obj_coffeecup_bullet`、`obj_coffeepot_bullet`、`obj_sausage_bullet`、`obj_king_long_bao` 技能弹等；共 636 对象中大量为弹体/特效） | `BehaviorRegistry::CreateBullet(<bulletId>)`；C++ 内部 ID 见 3.2.2（与前缀分类），由卡牌 `OnAttack` 调用 `BattleWorld::SpawnBullet` |
| 敌人/BOSS | `scripts/enemy_init/enemy_init.gml`（172 条 `register_enemy`，每条含 `_obj`）；`scripts/boss_init/boss_init.gml`（43 条 `register_boss`） | `objects/obj_<enemy_id>/`；BOSS 还包含多部件对象（如 `obj_mouse_train_2_head/body/bullet`、`obj_pharaoh_coffin/scarab/hole`、`obj_pink_paul_tentacle`、`obj_war_god_duck/gear/wood/soldier`、`obj_thor_head/body`） | `DataCatalog::LoadEnemies/LoadBosses` → `BehaviorRegistry::CreateEnemy(id)`；`SpawnEnemy` 在 `BattleWorld.cpp:289-321` |
| 地图机关 | `scripts/map_object_init/map_object_init.gml` 仅注册 4 种（`obstacle`/`wind_tunnel`/`lava`/`seawater`）；其余由 `objects/obj_event_manager/Step_0.gml`（1,258 行）按章节/关卡名动态生成 | `obj_lava`、`obj_obstacle`、`obj_wind_tunnel`、`obj_mouse_hole`、`obj_platform`、`obj_fog`、`obj_seawater`、`obj_desert_sandstorm(_controller)`、`obj_desert_tornado`、`obj_ladder`、`obj_face_cookie` | `RegisterAllMapObjects()` + `MapHazardSystem::ResetForLevel/Step/Render` |
| 养成/图鉴/商店/任务/食神谱 | `weapons_init/weapons_init.gml`、`attire_init/attire_init.gml`、`cookbook_init/cookbook_init.gml`、`craft_rule_init/craft_rule_init.gml`、`shop_init/shop_init.gml`、`task_init/task_init.gml`、`info_island_init/info_island_init.gml`、`enemy_info_island_init/enemy_info_island_init.gml`、`levels_init/levels_init.gml` | 对应 `.yy` 表与 `objects/obj_package_bg`、`obj_shop_bg`、`obj_craft_bg`、`obj_cookbook_bg`、`obj_task_bg`、`obj_info_island_bg`、`obj_laboratory_*` 等界面对象 | `ProgressionSystem::LoadAll` + `TownPanelsUI` 8 类面板 + `FvmGameApp` 底部 Dock/模态 |

### 3.2 卡牌与注册子弹完整清单

#### 3.2.1 卡牌（86 张）

**`game/cards/delicious/DeliciousCards.cpp`（21 张；`RegisterDeliciousCardsAndBullets` 中 `reg.RegisterCard`，`:528-567`）**：

`small_fire`, `goblet_lamp`, `xiao_long_bao`, `double_long_bao`, `ice_long_bao`, `triple_wine_rack`, `coffee_cup`, `water_tea_cup`, `coffee_pot`, `salad_pult`, `stinky_tofu_pult`, `toast_bread`, `chocolate_bread`, `wooden_plate`, `brazier`, `mouse_clip`, `flour_sack`, `coke_bomb`, `ice_bucket_bomb`, `kettle_bomb`, `fishbone`

**`game/cards/volcanic/Phase4CardsA.cpp`（32 张；`FVM_REGISTER_CARD` `:2809-2840` + `RegisterPhase4CardsA()` `:2842-2876`）**：

`cat_box`, `large_fire`, `iron_fishbone`, `gatlin_long_bao`, `rotating_coffee_pot`, `takoyaki`, `wine_bottle_bomb`, `egg_boiler_pult`, `double_water_pipe`, `melon_shield`, `ice_egg_boiler_pult`, `coffee_grounds`, `hamburger`, `steel_wool`, `wooden_cork`, `sausage`, `oil_lamp`, `ventilation_fan`, `chocolate_pult`, `chocolate_cannon`, `firework_dragon`, `cherry_pudding`, `double_ice_long_bao`, `cat_chest`, `skewer_bomb`, `gatlin_ice_long_bao`, `aquarius_elve`, `tar_sprayer`, `hotdog_cannon`, `triple_long_bao`, `triple_ice_long_bao`, `whisky_bomb`

**`game/cards/undersea/Phase4CardsB.cpp`（31 张；`FVM_REGISTER_CARD` `:3115-3145` + `RegisterPhase4CardsB()` `:3180-3210`）**：

`oden_pot`, `cotton_candy`, `dragon_fruit`, `durian`, `pineapple_explosive_bread`, `ice_cream`, `lightning_baguette`, `bull_firework`, `magic_chicken`, `xinjiang_fried_noodles`, `king_long_bao`, `king_triple_long_bao`, `chili_powder`, `tang_hu_lu`, `beef_hotpot`, `spicy_pot`, `pan_fried_bun`, `coal_starfish`, `curry_lobster_cannon`, `soda_bubble`, `horseshoe_crab_bread`, `sugar_ball_pult`, `pizza_oven`, `fruit_tart`, `rabbit_lantern`, `delicacy_firework`, `sugar_roxburghii`, `nut_frier`, `roast_lizard_pult`, `cactus_sashimi`, `parsnip_salad`

**`game/cards/snow/SnowCards.cpp`（2 张；`FVM_REGISTER_CARD` `:446-447` + `RegisterSnowCardsAndBullets()` `:449-457`）**：

`sea_salt`, `ice_cream_pult`

合计：21 + 32 + 31 + 2 = **86 张**。与 `rawfile/data/cards.json` 的 86 卡（219 形态）严格一一对应；`DataCatalog` 加载后全部 86 卡注册于 `BehaviorRegistry`（`Phase4FullContentParity` / `Stage7Snowy4399And120HzParity` 逐一断言，无白名单）。

#### 3.2.2 注册子弹（56 类卡牌弹体）

**`DeliciousCards.cpp`（6 个；`reg.RegisterBullet` `:509-526`）**：

`xiaolongbao`, `icelongbao`, `coffeecup`, `saladpult`, `stinky_tofu`, `coffeepot`

**`Phase4CardsA.cpp`（26 个；`FVM_REGISTER_BULLET` `:2781-2806`）**：

`p4a_bullet_xiaolongbao`, `p4a_bullet_icelongbao`, `p4a_bullet_waterpipe_right`, `p4a_bullet_waterpipe_left`, `p4a_bullet_xlb_up`, `p4a_bullet_xlb_down`, `p4a_bullet_ice_up`, `p4a_bullet_ice_down`, `p4a_bullet_takoyaki`, `p4a_bullet_takoyaki_delayed`, `p4a_bullet_egg_s0`, `p4a_bullet_egg_s2`, `p4a_bullet_ice_egg_s0`, `p4a_bullet_ice_egg_s2`, `p4a_bullet_sausage_ground`, `p4a_bullet_sausage_air`, `p4a_bullet_choco_s0`, `p4a_bullet_choco_s1`, `p4a_bullet_choco_large_s0`, `p4a_bullet_choco_large_s1`, `p4a_bullet_chococannon`, `p4a_bullet_tar_s0`, `p4a_bullet_tar_s1`, `p4a_bullet_tar_s2`, `p4a_bullet_hotdog_ground`, `p4a_bullet_hotdog_air`

**`Phase4CardsB.cpp`（23 个；`FVM_REGISTER_BULLET` `:3091-3113` 附近，`RegisterPhase4CardsB()` `:3154-3176`）**：

`p4b_bullet_oden_horiz`, `p4b_bullet_oden_vert`, `p4b_bullet_oden_cross`, `p4b_bullet_dragon_burn`, `p4b_bullet_lantern_burn`, `p4b_bullet_durian_spike`, `p4b_bullet_bull_charge`, `p4b_bullet_king_bun`, `p4b_bullet_king_ice_bun`, `p4b_bullet_king_bun_vert`, `p4b_bullet_king_ice_bun_vert`, `p4b_bullet_tanghulu`, `p4b_bullet_beef_hotpot`, `p4b_bullet_spicy_pot`, `p4b_bullet_pan_bun`, `p4b_bullet_pan_sizzle`, `p4b_bullet_starfish`, `p4b_bullet_curry_shell`, `p4b_bullet_sugar_ball`, `p4b_bullet_pizza`, `p4b_bullet_nut`, `p4b_bullet_lizard`, `p4b_bullet_cactus`

**`SnowCards.cpp`（1 类，双键别名；`FVM_REGISTER_BULLET` `:444-445` + `RegisterSnowCardsAndBullets()` `:451-454`）**：

`obj_icecreampult_bullet`（同时注册别名 `icecreampult_bullet`；另 `SnowEnemies.cpp:2589` 注册敌方弹体 `ice_cart_mouse_bullet`）

合计：6 + 26 + 23 + 1 = **56 类注册卡牌子弹**（含别名与敌方弹体共 58 个 `BehaviorRegistry` 子弹键）。上游不存在与这些内部 ID 完全同名的一一映射；对应关系按“卡牌 → 上游 `objects/obj_<card>/` 内生成的 `obj_<x>_bullet`”查找，C++ 侧以 `p4a_bullet_*` / `p4b_bullet_*` 命名空间隔离。

### 3.3 敌人与 BOSS 完整清单（172 种 = 129 常规/精英 + 43 BOSS）

#### 3.3.1 `DeliciousEnemies.cpp`（10 种 = 7 特征鼠 + 3 专属 BOSS，另注册 4 个 BOSS 子实体）

注册函数 `RegisterDeliciousEnemies()` `:1878`：
- 常规（7）：`skateboard_mouse`, `frog_prince_mouse`, `kangaroo`, `zombie_with_flower_pot`, `machine_mouse`, `ninja_mouse`, `diver_mouse`（均具备独立特征状态机：滑板撞面包/翻普通卡、蛙入水 60 帧、袋鼠跳卡、花盆破盾后攻速 18、机器鼠 60 帧引信可打断/爆炸、忍者冲刺+召唤、潜水鼠潜泳免直射吃抛投）
- BOSS（3，继承 `DeliciousTempleBossBase` 专属多阶段状态机）：`mario_mouse`（洞/传送门/管道）、`arno`（激光/冲锋）、`temple_pharaoh`（法老棺/绷带）
- BOSS 子实体（4，不在 `enemies.json`）：`mario_pipeline`（600HP 阻断并恢复地形）、`pharaoh_coffin`（600HP 孵化 `mummy_mouse`）、`mummy_mouse`（200HP）、`pharaoh_bandage`（100HP 临时 30s Blocked 并恢复地形）

#### 3.3.2 `Phase4EnemiesA.cpp` + `Phase4BossesA2.cpp`（Stage 4：58 常规/精英 + 18 BOSS + 17 子实体）

`Phase4EnemiesA.cpp`（5,604 行）注册：`FVM_REGISTER_ENEMY` 静态注册 `:5442-5512`（常规 `:5442-5499`，精修 BOSS #1–#9 `:5502-5510`）+ `RegisterPhase4EnemiesA()`（`:5514`，注册 58 常规 + 7 子实体 + 9 精修 BOSS，并在末尾调用 `RegisterPhase4BossesA2()`）。`Phase4BossesA2.cpp`（4,933 行，双 CMake 已纳入）静态注册 `:4883-4901` + `RegisterPhase4BossesA2()`（`:4903`，9 BOSS #10–#18 + 10 子实体）。

- **常规/精英（58）**：`normal_mouse`, `football_fan_mouse`, `iron_pan_mouse`, `landlady_mouse`, `minion_mouse`, `repairman_mouse`, `paper_boat_mouse`, `duck_mouse`, `tropical_fish_mouse`, `lambo_mouse`, `butterfly_mouse`, `taro_toho_mouse`, `water_taro_toho_mouse`, `assault_mouse`, `roller_skating_mouse`, `giant_mouse`, `engineering_vehicle_mouse`, `garbage_track_mouse`, `mole`, `glider_mouse`, `bat_mouse`, `cucumber_paper_boat_mouse`, `apple_duck_mouse`, `egg_tropical_fish_mouse`, `orange_prince_mouse`, `submarine_mouse`, `rowboat_mouse`, `water_penguin_mouse`, `cucumber_normal_mouse`, `apple_football_fan_mouse`, `egg_iron_pan_mouse`, `tangerine_skateboard_mouse`, `shy_landlady_mouse`, `zombie_with_wallnut`, `caribbean_mouse`, `penguin_mouse`, `arson_mouse`, `non_mainstream_mouse`, `flute_mouse`, `panda_mouse`, `can_mouse`, `dragon_boat_mouse`, `flagship_mouse`, `thug_submarine_mouse`, `kof_submarine_mouse`, `soar_mouse`, `jet_mouse`, `dentist_mouse`, `sawblade_mouse`, `warrior_mouse`, `naruto_mouse`, `hazelnut_cannon_mouse`, `landmine_vehicle_mouse`, `waste_flying_mouse`, `airbrone_explosive_mouse`, `priest_mouse`, `pope_mouse`, `wrestler_mouse`
- **精修 BOSS #1–#9（`Phase4EnemiesA.cpp`，`RefinedBossBase` `:2968`）**：`ice_residue`（12,000）, `rumble`（20,000）, `abyss_pharaoh`（35,000）, `pink_paul`（25,000）, `blonde_mary`（30,000）, `pete`（40,000）, `hells_messenger`（30,000）, `needle_baron`（30,000）, `fog_julie`（50,000）；子实体 7：`ice_residue_ball`, `pharaoh_scarab`, `pete_claw`, `pete_spike`, `messenger_mace`, `messenger_poop`, `baron_bats`。
- **全量合流 BOSS #10–#18（`Phase4BossesA2.cpp`，`BossA2Base` `:311`）**：`lieutenant_buzz`（50,000）, `irritable_jack`（60,000）, `hot_vajra`（80,000）, `huang_xiaoming`（60,000）, `angelababy`（60,000）, `mouse_train_1`（200,000）, `captain_america_mouse`（100,000）, `iron_man_mouse`（90,000）, `mouse_train_2`（200,000）；子实体 10：`irritable_jack_fire_mouse`, `irritable_jack_rock`, `hot_vajra_spike`, `xiaoming_text`, `angelababy_diamond`, `mouse_train_1_body`, `captain_rainbow`, `iron_man`, `mouse_train_2_body`, `machine_iron_pan_mouse_rev`。
- **核对**：18 BOSS + 17 子实体（7 + 10）均注册可实例化，详见 `Stage4All18BossesAndCardsParity`（`tests/headless/test_battle_core.cpp:3036`）。

#### 3.3.3 `Phase4EnemiesB.cpp`（75 种 = 56 常规/精英 + 19 BOSS 注册段）

注册：`FVM_REGISTER_ENEMY` 静态注册 `:5388-5464`（常规 `:5388-5443`，BOSS 段 `:5446-5464`）+ `RegisterPhase4EnemiesB()` 幂等块 `:5468-5546`。

- **常规/精英（56）**：`special_armour_mouse`, `magician_mouse`, `ghost_mouse`, `flight_barrier_mouse`, `paratrooper_mouse`, `machine_normal_mouse`, `machine_football_fan_mouse`, `machine_iron_pan_mouse`, `machine_skateboard_mouse`, `machine_flag_mouse`, `mirror_mouse`, `trumpeter_mouse`, `soldier_mouse`, `machine_bomb_mouse`, `aircraft_carrier`, `kamikaze_glider_mouse`, `charge_spring_mouse`, `snail_mouse`, `machine_beehive_mouse`, `machine_bee`, `undersea_diver_mouse`, `iron_diver_mouse`, `clownfish_mouse`, `sardine_mouse`, `undersea_repairman_mouse`, `undersea_captain_mouse`, `undersea_panda_mouse`, `windmill_fish_mouse`, `conch_mouse`, `eel_mouse`, `oyster_mouse`, `undersea_penguin_mouse`, `undersea_can_mouse`, `undersea_submarine_1`, `undersea_submarine_2`, `swordfish_mouse`, `seahorse_mouse`, **`machine_shark_2`**（非 BOSS 普通精英，但继承 `MachineSharkBossBase`，`Phase4EnemiesB.cpp:3654`）, `explore_mouse`, `tire_mouse`, `suv_mouse`, `carpet_mouse`, `barrel_mouse`, `tribe_normal_mouse`, `skeleton_normal_mouse`, `totem_shield_mouse`, `sandboarding_mouse`, `desert_mole`, `tribal_shaman_mouse`, `trojan_horse`, `primordial_giant_mouse`, `little_monster_mouse`, `cactus_mouse`, `desert_witch_mouse`, `hot_ballon_mouse`, `javelin_giant_mouse`
- **BOSS 注册段（19，`bosses.json` 全部登记）**：`spider_man_mouse`, `hulk_mouse`, `mouse_train_3`, `mermaid_mary`, **`machine_shark_1`**（BOSS；与 `machine_shark_2` 共同继承 `MachineSharkBossBase`，`:3649`）, `lobster_knight`, `electric_jellyfish`, `war_god`, `hercules`, `thor`, `travel_record`, `beverage_machine`, `witch_shaman_mouse`, `hermit_crab_mouse`, `medusa`, `awaken_medusa`, `tribal_chief_mouse`, `ufo_mouse`, `anubis_mouse`

#### 3.3.4 `SnowEnemies.cpp`（11 种 = 8 常规 + 3 BOSS，另注册 9 个子实体与 1 个敌方弹体）

注册：`FVM_REGISTER_ENEMY` `:2569-2588` + `RegisterSnowEnemies()` `:2591`：
- **常规（8）**：`snow_normal_mouse`, `snow_football_fan_mouse`, `snow_balloon_mouse`, `skiing_mouse`, `ice_cart_mouse`, `snowball_mouse`, `snow_giant_mouse`, `seal_mouse`
- **BOSS（3）**：`olaf_mouse`（50,000）, `ice_giant_mouse`（80,000）, `elsa_mouse`（100,000，全程 `TargetFeature::Air`）
- **子实体（9，不在 `enemies.json`）**：`snow_balloon_mouse_bullet`, `snowball_mouse_ball`, `snow_giant_mouse_grave`, `ice_giant_mouse_ice_spike`, `ice_giant_mouse_ice_barrier`, `ice_giant_mouse_snow_devil`, `elsa_mouse_skill_1_bullet`, `elsa_mouse_skill_2_bullet`, `elsa_mouse_skill_3_bullet`（另注册 `ice_cart_mouse_bullet` 子弹）

核对：常规/精英 = 7 + 58 + 56 + 8 = **129**；BOSS = 3 + 18 + 19 + 3 = **43**；`enemies.json` 总计 **172**（各章节另注册 4 + 17 + 9 = 30 个 BOSS/敌人子实体，不计入 172）。其中 `Phase4EnemiesB` 的头文件注释写“56 常规 + 19 BOSS”，其 19 个 BOSS 均来自 `bosses.json`；`machine_shark_2` 属于 56 常规之一，只在类继承上共享 `MachineSharkBossBase`。上游定义位于 `scripts/enemy_init/enemy_init.gml`（172 条）与 `scripts/boss_init/boss_init.gml`（43 条），对象目录 `objects/obj_<id>/`。

### 3.4 9 章地图机关与环境事件

**C++ 12 类 `MapObjectBase`（`MapHazardSystem.cpp:270-646`，`FVM_REGISTER_MAP_OBJECT` `:648-659`）**：

| ID | C++ 类 | 上游对应对象/机制 |
| :--- | :--- | :--- |
| `lava` | `LavaMapObject`（`:270`） | `obj_lava`；`map_object_init.gml:17` 注册；`obj_event_manager` 多处熔岩矩阵与 `obj_vajra_lava` 等 |
| `obstacle` | `ObstacleMapObject`（`:306`） | `obj_obstacle`；`map_object_init.gml:15` 注册；事件管理器按关卡放置 |
| `wind_tunnel` | `WindTunnelMapObject`（`:366`） | `obj_wind_tunnel`；`map_object_init.gml:16` 注册 |
| `mouse_hole` | `MouseHoleMapObject`（`:398`） | `obj_mouse_hole`；`obj_event_manager/Step_0.gml:17,27,398,408` 定时生成 |
| `abyss` | `AbyssMapObject`（`:456`） | 浮空岛/深渊地形与坠落规则（无单一同名 `obj_abyss` 对象；由关卡地形与事件规则协作） |
| `ice_block` | `IceBlockMapObject`（`:495`） | 冰冻/冰块地形逻辑（上游无独立 `obj_ice_block` 注册对象） |
| `seawater` | `SeawaterMapObject`（`:568`） | `obj_seawater`；`map_object_init.gml:18` 注册 |
| `platform` | `PlatformMapObject`（`:612`） | `obj_platform`；`obj_event_manager/Step_0.gml:634+` 浮空岛多组移动平台 |
| `fog` | `FogMapObject`（`:622`） | `obj_fog`；`obj_event_manager/Step_0.gml:39,440` 生成，配合 `obj_oil_lamp` 开图 |
| `sandstorm` | `SandstormMapObject`（`:630`） | `obj_desert_sandstorm_controller` / `obj_desert_sandstorm`；`objects/obj_event_manager/Step_0.gml:495` |
| `tornado` | `TornadoMapObject`（`:635`） | `obj_desert_tornado`；`objects/obj_event_manager/Step_0.gml:481` |
| `snowstorm` | `SnowstormMapObject`（`:640`） | `scripts/snowstorm/snowstorm.gml` 与 `obj_event_manager` 5×5 暴风雪冻结 60s / 减速 120s |

**章节天气/机关编排（`MapHazardSystem::ResetForLevel` `:688-1080`）**：`delicious_island`（基础水陆/机关来自关卡 JSON 的 `object` 字段，全量关卡实际只出现 `obstacle` 115 次、`lava` 28 次、`wind_tunnel` 10 次）、`tower_cake`（按 `tower_cake_7_*`…`tower_cake_35_*` 映射 1–35 层机关与天气）、`volcanic_island`（障碍/触手/岩浆喷发/夜间雾）、`floating_island`（移动平台 + 云层/天空空洞 + 气流）、`undersea_vortex`（`underseaPressureActive_`、气泡/水流/深海压力）、`volcanic_ruins`（鼠洞/岩浆喷发/雾）、`explore_camp`（营地伏击、人面曲奇、夜间雾）、`desert_trip`（沙尘暴、龙卷风）、`thunder_snowy`（`EnableSnowstorm` 周期 5×5 暴风雪冻结/减速）。

### 3.5 养成、图鉴、商店、任务、食神谱映射

| 领域 | 上游脚本/对象 | C++ 实现 | 当前落地程度 |
| :--- | :--- | :--- | :--- |
| 武器与宝石 | `scripts/weapons_init/weapons_init.gml`（18 武器 + 18 宝石，`:1-341`）；武器对象 `obj_long_bao_gun` 等 18 个、宝石对象 `obj_attack_gem` 等 | `ProgressionSystem::LoadWeaponsAndGems`、`UnlockWeapon/EquipWeapon/EquipWeaponGem/EquipWeaponGemAtSlot/UnlockGem/CraftGem/UpgradeGem`；`BattlePlayerSystem`（`BattlePlayerSystem.cpp:764/914/961/1441/1644/1068`） | ✅ 已闭环验证：18 武器实体弹道/主动宝石 6 颗/3 宝石槽交互与 Package/Craft/Shop/Ready 预览全部接入；`BattlePlayerSystem` 套件覆盖 |
| 时装 | `scripts/attire_init/attire_init.gml`（26 条 `register_attire`；12 卡 + 14 玩家） | `ProgressionSystem::LoadAttires/UnlockAttire/EquipCardAttire/EquipPlayerAttire`；`GetCardEquippedSlotIconSprite`/`GetCardEquippedAttireSprite`；`FvmGameApp::RenderBattle`/`RenderReady` | ✅ 已闭环验证：26 时装 Package 全量 3×9 网格可点选；玩家时装用于主角外观，卡片皮肤用于战斗渲染与 UI 图标 |
| 食神谱 | `scripts/cookbook_init/cookbook_init.gml`（30 条 `register_cookbook`，`:38+`） | `ProgressionSystem::LoadCookbooks/EquipCookbook/ComputeCookbookBonuses/ApplyBonusesToBattleWorld`；`TownPanelsUI::Cookbook` | **数值加成实际生效**（`ApplyBonusesToBattleWorld`，`ProgressionSystem.cpp:1777-1837`） |
| 合成规则 | `scripts/craft_rule_init/craft_rule_init.gml`（`register_card_craft_rule` / `register_gem_craft_rule`，`:22+`） | `ProgressionSystem::InitStaticMaterialsAndCraftRules`（`:261-326`）→ `CardCraftRule`/`GemCraftRule`；`TownPanelsUI::Craft` | 卡升星 0–16、转职 0–2、宝石/材料 3 合 1 与升级 0–15 已打通 |
| 商店/营地商店 | `scripts/shop_init/shop_init.gml`（77 条 `register_goods`）；`MapDownloadManager` 同属实验室生态 | `ProgressionSystem::LoadShopGoods/BuyShopItem/IsShopItemSoldOut`；`TownPanelsUI::Shop` / `CampShop`；`FvmGameApp::TickMap` 营地港口入口 | 77 商品、金币与营地货币结算已打通 |
| 任务 | `scripts/task_init/task_init.gml`（93 条 `register_task`） | `ProgressionSystem::LoadTasks/GetTaskRequirementProgress/EvaluateAndClaimTask/RecordBattleChallengeStats`；`TownPanelsUI::Task`；`FvmGameApp.cpp:2207` | ✅ 已闭环验证：93 任务 3 页签 + 真实 `catLoss/cardLoss/usedWeaponsOrGems` 结算记录；`card_progress_limit` 同步检查 `skill > cardSkillLimit` |
| 图鉴 | `scripts/info_island_init/info_island_init.gml`（卡 86）、`levels_init/levels_init.gml`（关 69）、`enemy_info_island_init/enemy_info_island_init.gml`（敌 125） | `ProgressionSystem::LoadInfoIsland`；`TownPanelsUI::InfoIsland` | 86 卡 / 172 敌（含 43 BOSS）/ 69 关展示；描述 86/125/69 条；4×35=140 槽；关卡 `"首通奖励"` 7 行（3 处火山遗迹合并映射） |
| 实验室工坊 | `scripts/LaboratoryManager`、`LaboratoryTypedef`、`MapDownloadManager`（`https://fvm-reb.top`，`:2`；`unzip_to_title` → `native_unzip_map_file` `:420-424`）；`FvmNativeSupport` 7-Zip | `ProgressionSystem::LoadCustomLevelFromJson`（`:2437`）；`TownPanelsUI::RebuildLabStages/WriteAndLoadSandboxCustomStage/TickLaboratory`（`:2084-2249`） | 仅 3 个内置 JSON 模版 + 沙箱读写；无在线下载/7z（差距 #9） |

---

## 4. 上游已知数据异构与移植避坑指南

### 4.1 星级数组长度 18（只取前 17 项）

- `rawfile/data/cards.json` 中：
  - `double_water_pipe`（形态 2「合金水管」）的 `cost` 长度 **18**
  - `ventilation_fan`（形态 2「SSR草扇」）的 `cost` 长度 **18**
- 这是上游 `cards_init.gml` 原生数据（超过 17 星），管线**忠实保留**，`verify_assets.py` 报 WARN 而不修改。
- C++ 侧 `FillStarArray`（`DataCatalog.cpp:12-26`）取 `min(size, kMaxCardStars=17)`，只读 `[0..16]`，缺项则用最后一项补齐（不会越界读取第 18 项）。**移植新逻辑时严禁直接把 `cost[17]` 当作存在**。

### 4.2 尾随逗号、末尾 `\x00` 与宽松 JSON 解析

- `level_data/tower/tower-19-2.json` 在子波 `enemy_list` 结束处含非法尾随逗号 `,],`（约第 59,204 字节；`GameMaker json_decode` 容忍）。该文件本身以空格 `0x20` 结尾、不含 `\x00`。
- 上游 310 个关卡中（含 v3.2.0 `snow/*.json` 10 关）多数以 `\x00` 结尾；逐字节复制保证哈希/字节一致，因此解析器必须同时处理：
  - 剥离 UTF-8 BOM；
  - 剥离末尾连续 NUL；
  - 容忍数组/对象尾随逗号。
- `JsonLite` 已实现：BOM/NUL 处理（`JsonLite.cpp:15-25`）、数组尾随逗号（`:240`）、对象尾随逗号（`:274`）；`DataCatalog::LoadLevel`、`SaveManager::Deserialize`、`ProgressionSystem::LoadCustomLevelFromJson` 均走 `ParseJsonLenient`。不要换回严格 JSON 解析器。

### 4.3 `.fvmpak` 图集裁剪页与 UV / 对齐公式

- 实测 15 个 `tg_*.fvmpak` 共 **308 页**，其中 **108 页非 `2048×2048`**（紧致裁剪页）；`audio.fvmpak` 81 条目 / 49,784,011 字节；16 包合计 389,219,870 字节。不要用旧蓝图固定 2048 方页假设。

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

> 说明：各 `tg_*.fvmpak` 容器内含 `1` 个 `meta.json` + `页数` 个 WebP 页条目；15 包索引精灵总数 **2,040**（`manifest.json` `sprite_to_group` 2,040 映射）。另 `audio.fvmpak` = 81 条目（1 个 `audio_manifest.json` + 80 个 OGG）/ 49,784,011 字节；16 包总字节 **389,219,870**。

- **UV 读取规范**：`SpriteAtlasManager::EnsureGroupMounted` 从 `meta.json` 读取 `pages[].w/h` 存入 `AtlasPageMeta`（`SpriteAtlasManager.cpp:78-79`）；`DrawSprite` 用 `u0=x/pw, v0=y/ph, u1=(x+w)/pw, v1=(y+h)/ph`（`:293-298`），`pw/ph` 来自实际解码页尺寸（`LoadedPage.width/height`，`:285-289`）。
- **裁剪精灵对齐公式**（`SpriteAtlasManager.cpp:291-302`）：
  - 元数据 `SpriteMeta.originX/Y` 为原画布 pivot（GameMaker `sequence.xorigin/yorigin`）；帧 `trimOffsetX/Y`（`meta.frames[].ox/oy`）为裁剪后左上角相对画布左上角偏移；`fm.w/h` 为裁剪后帧尺寸。
  - 对齐后四边形尺寸：`quadW = fm.w * abs(scaleX)`，`quadH = fm.h * abs(scaleY)`；
  - 四边形内归一化 pivot：`pivotX = (originX - trimOffsetX) / fm.w`，`pivotY = (originY - trimOffsetY) / fm.h`；
  - 负缩放翻转时交换 `u0/u1`（或 `v0/v1`）并令 `pivotX = 1 - pivotX`（`pivotY = 1 - pivotY`）；
  - `DrawSpriteStretched` 则直接按 `(x + trimOffsetX*scaleX, y + trimOffsetY*scaleY)` 定位裁剪帧左上角、pivot `(0,0)`（`:365-380`）。
- 若新增/重打包纹理组，必须同时更新 `tools/port_pipeline/pack_atlases.py` 产物与 `manifest.json` 的 `sprite_to_group`，并保持 `verify_assets.py` 57 项通过。

### 4.4 `verify_assets.py` 的 3 类上游原生遗留警告

本次实测（`57 checks, 0 errors, 3 warnings`，退出码 0）：
1. **星级数组超 17**：`double_water_pipe/shape2/cost(len=18)`、`ventilation_fan/shape2/cost(len=18)` ⇒ 运行时只取前 17 项。
2. **关卡引用 `.yyp` 中不存在的资产**：`spr_new_level`（138 个关卡 `map_sprite` 使用它）、`spr_pepper_floating_isle_daytime_hard` ⇒ 加载显示时需用 `maps.json` 的 `node.levelSprite` 覆盖（见 4.5），否则 `SpriteAtlasManager::FindSprite` 找不到并回退/空白。
3. **任务引用地图中不存在的关卡**：`main_level_44:sugar_space_station`、`flame_save_9:hamburger_king_star`、`perfect_challenge_9:hamburger_king_star`、`hardcore_challenge_9:hamburger_king_star` ⇒ 上游未开放内容，保留原样；任务进度无法完成属上游既定行为，不要私自删表。

> 另有一个不会触发 WARN 但需注意的计数口径：时装 `attires.json` 为 **26**（12 卡 + 14 玩家），不是旧蓝图所写 28。

### 4.5 关卡 JSON 编辑器残留背景贴图

- 310 个关卡 JSON 中 `spr_new_level`/`spr_salad_island_land` 等为上游关卡编辑器残留，**不能直接当作战斗背景**；须用 `maps.json` 节点 `level_sprite` 覆盖（`FvmGameApp.cpp:1152` 起塔预览与 `:1218` 起 EnterReadyRoom）。
- 权威覆盖规则：以 `maps.json` 节点 `level_sprite` 为准：
  - 魔塔预览：`FvmGameApp.cpp:642-647`（`RefreshTowerSelectionPreview`）若节点 `levelSprite` 非空且在精灵表中存在则覆盖 `towerPreviewCfg_.mapSprite`，否则回退 `spr_temple`。
  - 正式进关：`FvmGameApp.cpp:715-721`（`EnterReadyRoom`）用 `node.levelSprite` 覆盖 `activeLevelCfg_.mapSprite`，兜底 `spr_cookie_island`。
- 新增自定义/实验室关卡可自行提供有效 `map_sprite`；`LoadCustomLevelFromJson` 默认回退 `spr_cookie_island`（`ProgressionSystem.cpp:2475-2478`）。

---

## 5. 标准移植开发范式（Playbook）

### 5.1 扩展实体：`CardBase` / `EnemyBase` / `BulletBase` / `MapObjectBase` + `BehaviorRegistry`

**核心原则**：不修改 `game/core/` 冻结 ABI 与共享 switch；在章节 `.cpp` 内定义类并通过宏注册；保留显式链接器锚点（因 `fvm_engine_core` 为静态库，未引用的翻译单元可能被 `--gc-sections`/链接器整体丢弃，导致静态初始化器不执行）。

**可用宏**（`game/core/BehaviorRegistry.h:86-100`）：
- `FVM_REGISTER_CARD("card_id", ClassName)`
- `FVM_REGISTER_ENEMY("enemy_id", ClassName)`
- `FVM_REGISTER_BULLET("bullet_id", ClassName)`
- `FVM_REGISTER_MAP_OBJECT("object_id", ClassName)`

**卡牌最小模板**（`-fno-exceptions`，只用返回码/状态）：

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
        // 注意：此处不要按 level_.timeFeature 初始化 Sleep；挂起由 SpawnCardDirect/上层统一处理（见差距 #4）
    }

    void OnAttack(BattleWorld& world) override {
        const float dmg = (atk > 0.0f) ? atk : 20.0f;
        EnemyBase* target = world.FindNearestEnemyInRow(gridRow, x, 900.0f, /*includeAir=*/false);
        if (target != nullptr) {
            world.SpawnBullet("p4x_bullet_my_new_card", x + 32.0f, y - 14.0f,
                              gridRow, dmg, DamageType::Normal);
            BattleEventBus::Instance().EmitSfx("snd_shot", 0.65f);
        }
    }
};

FVM_REGISTER_CARD("my_new_card", MyNewCard);

} // namespace

// 显式锚点：在 FvmGameApp::Initialize() / 章节 RegisterXxx() 中调用，
// 防止静态库链接裁剪掉本翻译单元（可加 static bool registered 幂等保护）。
void RegisterMyNewCardAnchor() {
    auto& reg = BehaviorRegistry::Instance();
    if (!reg.HasCard("my_new_card")) {
        reg.RegisterCard("my_new_card", []() { return std::make_unique<MyNewCard>(); });
    }
}

} // namespace fvm
```

**链接器锚点实操参考**：
- 卡/弹：`FvmGameApp::Initialize()` 在 `FvmGameApp.cpp:203-212` 依次调用 `RegisterDeliciousCardsAndBullets()`、`RegisterPhase4CardsA()`、`RegisterPhase4CardsB()`、`RegisterDeliciousEnemies()`、`RegisterPhase4EnemiesA()`、`RegisterPhase4EnemiesB()`、`RegisterAllMapObjects()`；其中 `RegisterPhase4EnemiesA()` 末尾调用 `RegisterPhase4BossesA2()`（`Phase4BossesA2.cpp:4903`）。
- `RegisterPhase4EnemiesA()`（`Phase4EnemiesA.cpp:5514`）显式注册 58 常规 + 7 子实体 + 9 精修 BOSS + 转调 9 合流 BOSS 与 10 子实体；`RegisterPhase4EnemiesB()`（`Phase4EnemiesB.cpp:5468-5546`）在 `!HasEnemy("special_armour_mouse")` 时批量补注册 75 项；`RegisterPhase4CardsB()`（`Phase4CardsB.cpp:3138-3199`）对子弹与卡牌做同类幂等补注。
- 新章节建议直接提供完整 `RegisterXxx()` 幂等函数（循环或逐项 `if !HasXxx` 注册），避免静态初始化被裁剪导致 Headless 与真机行为不一致。
- 注意 `BehaviorRegistry::Register*` 对同一 ID 会覆盖前一个工厂；新增实体 ID 必须与上游/JSON 唯一一致（`verify_assets.py` 与 `Phase4FullContentParity`/`Stage7Snowy4399And120HzParity` 会校验 **86 卡 / 172 敌 / 43 BOSS** 全部 `HasCard/HasEnemy`，无白名单豁免）。

**步骤清单**：
1. 查上游 `cards_init`/`enemy_init`/`boss_init`/`slots_init`/对象目录，确认精确 `id`、形态、数值、技能、贴图命名。
2. 若新增静态数据，需同步扩展离线抽取/校验管线与 `rawfile/data/*.json`（属于只读上游与生成产物，按任务权限单独确认；不可手改生成文件而不更新管线）。
3. 在章节 `.cpp` 实现类，复用基类字段：
   - `CardBase`：`OnCreate` 读 `shape/star/skill/atk/hp/cycle/cooldown`，`OnAttack` 生成子弹/治疗/产火，`OnStep` 记得先调 `CardBase::OnStep(world)`（或自行完整复刻计时/状态逻辑），`OnDamaged` 可覆写减伤/反伤。
   - `EnemyBase`：`OnCreate/OnStep/OnTakeDamage/OnDie`；盾/盔通过 `shieldHp/helmetHp`，`ashProof`，`feature`（Land/Water/Air/Underground/Underwater）；伤害入口统一调用 `OnTakeDamage(world, amount, DamageType)`。
   - `BulletBase`：`OnCreate` 设 `spriteName/vx/vy/damage/damageType/targetType/collides*`，`OnHitEnemy` 处理命中（默认销毁），`OnUpdateMovement` 可做弧线/追踪。
   - `MapObjectBase`：`OnCreate/OnStep/OnDraw`；复杂章节状态机可放同文件类，由 `BattleWorld::SpawnMapObject(id,col,row)` 按关卡 `object` 字段创建。
4. 通过 `BattleEventBus` 派发音效/特效，**不要**在 `game/` 里直接调用平台 API。
5. 在 `tests/headless/test_battle_core.cpp` 加确定性回归断言，并跑 `cmake --build tests/build -j 4 && tests/build/fvm_headless_tests`。

### 5.2 通过 `BattleEventBus` 派发音效/特效

```cpp
// game/ 任意行为内部（无平台依赖）：
BattleEventBus::Instance().EmitSfx("snd_hit1", 0.65f);
BattleEventBus::Instance().EmitVfx("spr_coke_bomb_explode", x, y, 1.8f, 24);

// FvmGameApp::TickBattle (FvmGameApp.cpp:2235-2255) 每帧消费：
std::vector<SfxEvent> sfxBatch;
std::vector<VfxEvent> vfxBatch;
BattleEventBus::Instance().Drain(sfxBatch, vfxBatch);
```

- 队列每类上限 64（`BattleEventBus.h:32, 38`），超限丢弃，避免高密度波次爆内存。
- `FvmGameApp` 收到 SFX 调 `audio_->PlaySfx(s.soundName, s.volume, 40)`（40ms 限流）；VFX 进入 `activeVfx_`，按 `durationFrames` 老化并在 `RenderBattle` 中绘制。
- 新关卡开始前 `StartBattle` 调 `BattleEventBus::Instance().Clear()`（`FvmGameApp.cpp:884`）；Headless 测试可直接 `Drain` 断言事件名/数量，或忽略。

### 5.3 Headless 确定性回归断言最小模板（`-fno-exceptions` 兼容）

在 `tests/headless/test_battle_core.cpp` 已有 `CHECK / CHECK_EQ / CHECK_NEAR` 宏（`:51-80`）与 `HostRawFileSystem`、`MakeLevel`、`AddPlaceholderWave` 辅助函数基础上补充：

```cpp
static void TestMyNewCardParity() {
    RegisterDeliciousCardsAndBullets();
    RegisterPhase4CardsA();
    RegisterPhase4CardsB();
    RegisterDeliciousEnemies();
    RegisterPhase4EnemiesA();
    RegisterPhase4EnemiesB();
    RegisterAllMapObjects();
    RegisterMyNewCardAnchor();  // 若为独立 TU，需显式锚点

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
    world.InitializeLevel(lv, {}, /*rngSeed=*/20261215u);

    // 所有行为都必须走确定性 RNG / 固定 60Hz 步进，禁止真实时间或随机种子
    const EntityId cid = world.SpawnCardDirect("small_fire", 2, 3, /*shape=*/0, /*star=*/5);
    CHECK(cid != kInvalidEntityId);
    const EntityId eid = world.SpawnEnemy("normal_mouse", 3, -1.0f, 1.0f);
    CHECK(eid != kInvalidEntityId);

    for (int i = 0; i < 120; ++i) {
        world.Step();
        if (world.GetOutcome() != BattleOutcome::InProgress) break;
    }
    // 断言结果请使用 CHECK/CHECK_EQ/CHECK_NEAR，绝不使用 throw/try/catch
    CHECK(world.GetBattleTick() > 0);
}

// 在 main() 中注册：
// RunTest("MyNewCardParity", TestMyNewCardParity);
```

**验收顺序**：
1. 宿主机单测构建并全部通过（当前基线 **19 套件 / 3810 断言 / 0 失败**，加入新套件后应只增不减）；
2. `python3 -B tools/port_pipeline/verify_assets.py` 保持 57 检查 / 0 错误 / 3 警告（v3.2.0 基线）；
3. 若改动涉及 `game/core/` 或 `AssetPack.h`/`RenderBackend.h`，必须先获得用户 ABI 批准并同步更新本参考与测试。
