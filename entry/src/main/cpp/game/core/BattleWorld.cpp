#include "game/core/BattleWorld.h"

#include "game/core/BattleEventBus.h"
#include "game/core/BehaviorRegistry.h"
#include "game/systems/SpriteAnimSystem.h"

#include <algorithm>
#include <cmath>
#include <cstring>

// Phase 2 frozen battle simulation. Runs identically on HarmonyOS and the macOS
// headless test host. Built with -fno-exceptions (exception-free).
// Grid constants and coordinate math are 1:1 with FVM-Reborn obj_battle.

namespace fvm {

// Defined in EntityBase.cpp so builds without SnowCards.cpp link cleanly.
void ClearAllSeaSaltShields();
void SyncEnemyUnfreezeAfterStep(EnemyBase& e, bool wasFrozenBefore);
// Defined in SpriteAnimSystem.cpp for authentic single-frame rotating RowGuard knockback.
void SpawnRowGuardKnockbackVisual(const std::string& spriteName, int frame,
                                  float x, float y, int gridRow, float vx, float vy);

namespace {

const std::vector<std::unique_ptr<MapObjectBase>>* g_activeStepMapObjects = nullptr;

constexpr int kSkyFlameInterval = 12 * 60; // natural daytime flame every 12s
constexpr float kSkyFlameFallSpeed = 3.0f; // upstream obj_flame/Create_0.gml:51 velocity_y = 3
constexpr int kFlameFadeDuration = 30;     // upstream obj_flame/Create_0.gml:8 fade_duration = 30
constexpr float kDefeatBoundary = kGridOffsetX - 150.0f; // 545.0f
constexpr float kRowGuardTriggerRange = 120.0f;
constexpr float kObstacleHitRadius = 46.0f;

struct BattleSessionRules {
    bool eliteUnlocked = true;
    int difficulty = 1;
    bool isTowerCake = false;
    bool wasConfigured = false;
    bool hasExplicitHpRatio = false;
    bool bossWaveLooping = false;
    bool finalBossDefeated = false;
    int levelTotalWaves = 1;
    int levelEliteWave = 0;
    int levelWaveCount = 0;
    // Authentic upstream obj_battle + obj_level_progress_bar wave/subwave timeline state:
    bool firstSubwaveSpawned = false;
    bool uiInEliteStage = false;
    int uiCompletedWaves = 0;
    int uiSubwaveInWave = 0;
    int uiCurrentWaveSubwaves = 1;
    WaveBannerEvent pendingBanner{};
    std::string prevPlacedCardId;
    int prevPlacedShape = 0;
    int prevPlacedStar = 0;
    int prevPlacedSkill = 0;
    int prevPlacedCooldown = 0;
    std::unordered_map<int, std::string> consumedMimicUpgradeBase;
};

struct MimicResolvedInfo {
    std::string cardId;
    int shape = 0;
    int star = 0;
    int skill = 0;
    int maxCooldown = 0;
};

int g_shovelExactLayerOverride = -1;
bool g_inPlaceCardFromSlot = false;
bool g_inDirectMagicChickenSpawn = false;

struct FlamePhysicsRuntime {
    bool isSkyFlame = false;
    bool isLanded = false;
    float vx = 0.0f;
    float vy = 0.0f;
    float gravity = 0.0f;
    int fadeTimer = kFlameFadeDuration;
};

std::unordered_map<const BattleWorld*, BattleSessionRules> g_sessionRules;
std::unordered_map<EntityId, FlamePhysicsRuntime> g_flamePhysics;

// Upstream BOSS sub-entities that explicitly set `inst.hp_modified = true` upon creation
// so they do not receive difficulty 0.8x / 1.2x scaling.
const char* const kDifficultyHpExemptList[] = {
    "electric_jellyfish_bullet", "jellyfish_bullet",
    "hot_vajra_spike", "vajra_spike", "pharaoh_bandage",
    "messenger_mace", "messenger_poop",
    "pete_spike", "pete_claw",
    "mouse_train_1", "mouse_train_2", "mouse_train_3", "mouse_train_3_explode",
    "iron_man", "irritable_jack_rock"
};

// Upstream `target_type == "obstacle"` stationary entities excluded from wave-clear HP checks.
const char* const kObstacleTargetEnemyList[] = {
    "obstacle", "barrier", "cactus_mouse_bullet", "angelababy_diamond",
    "ice_giant_mouse_ice_spike", "ice_giant_mouse_ice_barrier",
    "snow_giant_mouse_grave", "pharaoh_coffin", "mario_pipeline",
    "beverage_skill_1_bullet"
};

// Exact obj_cat/Create_0.gml v3.2.0 ignore_list (all 61 upstream entries)
// plus C++ sub-entity / phase-2 BOSS enemyId aliases that map to those upstream mouse_ids.
const char* const kRowGuardIgnoreList[] = {
    "mario_mouse", "mario_pipeline", "arno", "pharaoh_coffin", "temple_pharaoh", "ice_residue", "rumble", "abyss_pharaoh",
    "pink_paul", "paul_tentacle", "blonde_mary", "pete", "pete_claw", "pete_spike", "barrier", "hells_messenger", "messenger_mace", "messenger_poop",
    "needle_baron", "fog_julie", "lieutenant_buzz", "irritable_jack", "hot_vajra", "hot_vajra_spike", "huang_xiaoming",
    "angelababy", "angelababy_diamond", "mouse_train_1", "captain_america_mouse", "captain_rainbow", "iron_man_mouse", "mouse_train_2",
    "iron_man", "spider_man_mouse", "hulk_mouse", "mouse_train_3", "mermaid_mary", "mermaid_wave", "machine_shark_1",
    "lobster_knight", "electric_jellyfish", "jellyfish_bullet", "war_god", "war_god_duck", "war_god_wood", "hercules",
    "thor", "travel_record", "beverage_machine", "face_cookie", "witch_shaman_mouse", "hermit_crab_mouse", "medusa",
    "tribal_chief_mouse", "awaken_medusa", "ufo_mouse", "anubis_mouse",
    "olaf_mouse", "ice_giant_mouse", "elsa_mouse", "ice_giant_mouse_ice_spike",
    // C++ SpawnEnemy ID aliases whose upstream objects set mouse_id to one of the 61 above:
    "machine_shark_2", "thor_body", "pink_paul_tentacle", "mermaid_mary_wave",
    "electric_jellyfish_bullet", "vajra_spike", "beverage_skill_1_bullet"
};

// Exact obj_cat/Create_0.gml v3.2.0 target_ignore (all 10 upstream entries).
const char* const kRowGuardTargetIgnoreList[] = {
    "mole", "bat_mouse", "sawblade_mouse", "dentist_mouse", "baron_bats", "paratrooper_mouse_shield", "kamikaze_glider_mouse",
    "sardine_mouse", "desert_mole", "seal_mouse"
};

bool EnemyInStringList(const std::string& id, const char* const* list, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        if (std::strcmp(id.c_str(), list[i]) == 0) {
            return true;
        }
    }
    return false;
}

bool IsRowGuardIgnored(const std::string& id) {
    return EnemyInStringList(id, kRowGuardIgnoreList,
                             sizeof(kRowGuardIgnoreList) / sizeof(kRowGuardIgnoreList[0]));
}

bool IsRowGuardTargetIgnored(const std::string& id) {
    return EnemyInStringList(id, kRowGuardTargetIgnoreList,
                             sizeof(kRowGuardTargetIgnoreList) / sizeof(kRowGuardTargetIgnoreList[0]));
}

bool IsDifficultyHpExemptSubEntity(const std::string& id) {
    return EnemyInStringList(id, kDifficultyHpExemptList,
                             sizeof(kDifficultyHpExemptList) / sizeof(kDifficultyHpExemptList[0]));
}

bool IsObstacleTargetEnemy(const std::string& id) {
    return EnemyInStringList(id, kObstacleTargetEnemyList,
                             sizeof(kObstacleTargetEnemyList) / sizeof(kObstacleTargetEnemyList[0]));
}

// Most C++ helmet enemies split total HP into (helmetHp + body hp), whereas
// snow_football_fan_mouse and snow_balloon_mouse keep full total HP in `hp` and use
// `helmetHp` purely as an unreduced drop threshold (`hp <= maxHp - helmetHp`).
bool UsesSplitHelmetHpPool(const EnemyBase& e) {
    return e.enemyId != "snow_football_fan_mouse" &&
           e.enemyId != "snow_balloon_mouse";
}

size_t ComputeEffectiveWaveLimit(const LevelConfig& lv, bool eliteUnlocked) {
    const size_t total = lv.waves.size();
    if (!eliteUnlocked && lv.eliteWave > 0 && static_cast<size_t>(lv.eliteWave) < total) {
        return static_cast<size_t>(lv.eliteWave);
    }
    return total;
}

int CellKey(int col, int row) {
    return row * 64 + col;
}

MimicResolvedInfo ResolveMagicChickenMimic(const BattleWorld& world) {
    MimicResolvedInfo info{};
    auto it = g_sessionRules.find(&world);
    if (it == g_sessionRules.end() || it->second.prevPlacedCardId.empty()) {
        return info;
    }
    const BattleSessionRules& rules = it->second;
    info.cardId = rules.prevPlacedCardId;
    info.shape = rules.prevPlacedShape;
    info.star = rules.prevPlacedStar;
    info.skill = rules.prevPlacedSkill;
    info.maxCooldown = rules.prevPlacedCooldown;

    for (const auto& s : world.GetSlots()) {
        if (s.cardId == info.cardId) {
            info.shape = s.shape;
            info.star = s.star;
            info.skill = s.skill;
            if (s.maxCooldown > 0) {
                info.maxCooldown = s.maxCooldown;
            }
            break;
        }
    }
    if (info.maxCooldown <= 0) {
        if (const CardDef* def = world.FindCardDef(info.cardId)) {
            const CardShapeStats& st = def->GetShape(info.shape);
            const int starIdx = std::clamp(info.star, 0, kMaxCardStars - 1);
            int cd = st.cooldown[starIdx];
            if (def->skillField == "cooldown" && info.skill > 0) {
                cd = std::max(30, static_cast<int>(
                    std::lround(static_cast<float>(cd) * def->ComputeSkillRatio(info.skill))));
            }
            info.maxCooldown = cd;
        }
    }
    return info;
}

bool BypassesRowGuardDefeat(const std::string& id) {
    return id == "hercules" || id == "thor" || id == "war_god";
}

int ClampInt(int v, int lo, int hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

} // namespace

bool HasLiveMapObjectAtCell(int col, int row) {
    if (g_activeStepMapObjects == nullptr) {
        return false;
    }
    for (const auto& up : *g_activeStepMapObjects) {
        const MapObjectBase* m = up.get();
        if (m != nullptr && m->alive && m->gridCol == col && m->gridRow == row) {
            return true;
        }
    }
    return false;
}

BattleWorld::BattleWorld() : rng_(20261215u) {}

void BattleWorld::RegisterCardDef(CardDef def) {
    cardDefs_[def.id] = std::move(def);
}
void BattleWorld::RegisterEnemyDef(EnemyDef def) {
    enemyDefs_[def.id] = std::move(def);
}
void BattleWorld::RegisterBossDef(BossDef def) {
    bossDefs_[def.id] = std::move(def);
}

const CardDef* BattleWorld::FindCardDef(const std::string& id) const {
    auto it = cardDefs_.find(id);
    return it != cardDefs_.end() ? &it->second : nullptr;
}
const EnemyDef* BattleWorld::FindEnemyDef(const std::string& id) const {
    auto it = enemyDefs_.find(id);
    return it != enemyDefs_.end() ? &it->second : nullptr;
}
const BossDef* BattleWorld::FindBossDef(const std::string& id) const {
    auto it = bossDefs_.find(id);
    return it != bossDefs_.end() ? &it->second : nullptr;
}

void BattleWorld::InitializeLevel(const LevelConfig& level,
                                  const std::vector<CardSlotSelection>& deck,
                                  uint32_t rngSeed) {
    level_ = level;
    slots_ = deck;
    // Normalize cooldown once at battle initialization (cookbook/gem bonuses are
    // already baked into def.shapes[].cooldown; apply card skill ratio exactly once).
    for (auto& slot : slots_) {
        const CardDef* def = FindCardDef(slot.cardId);
        if (def == nullptr) continue;
        const CardShapeStats& st = def->GetShape(slot.shape);
        const int s = ClampInt(slot.star, 0, kMaxCardStars - 1);
        if (slot.maxCooldown <= 0) {
            slot.maxCooldown = st.cooldown[s];
        }
        if (def->skillField == "cooldown" && slot.skill > 0) {
            const float ratio = def->ComputeSkillRatio(slot.skill);
            slot.maxCooldown = std::max(30, static_cast<int>(
                std::lround(static_cast<float>(slot.maxCooldown) * ratio)));
        }
    }
    rng_.seed(rngSeed);

    cards_.clear();
    enemies_.clear();
    bullets_.clear();
    mapObjects_.clear();
    flames_.clear();
    g_flamePhysics.clear();
    ClearAllSeaSaltShields();
    SpriteAnimSystem::ResetBattleState();
    nextEntityId_ = 1;

    if (g_sessionRules.size() > 64) {
        g_sessionRules.clear();
    }
    BattleSessionRules& rules = g_sessionRules[this];
    rules = BattleSessionRules{};
    rules.eliteUnlocked = true;
    rules.difficulty = 1;
    rules.isTowerCake = false;
    rules.levelTotalWaves = !level.waves.empty()
                                ? static_cast<int>(level.waves.size())
                                : std::max(1, level.totalWaves);
    rules.levelEliteWave = level.eliteWave;
    rules.levelWaveCount = static_cast<int>(level.waves.size());
    rules.uiInEliteStage = (level.eliteWave <= 0);
    rules.uiCurrentWaveSubwaves =
        (!level.waves.empty() && !level.waves[0].subwaves.empty())
            ? static_cast<int>(level.waves[0].subwaves.size())
            : 1;

    paused_ = false;
    flame_ = level.startingFlame;
    battleTick_ = 0;
    skyFlameTimer_ = 0;
    currentWave_ = 0;
    currentWaveIdx_ = 0;
    currentSubWaveIdx_ = 0;
    allWavesSpawned_ = level.waves.empty();
    outcome_ = BattleOutcome::InProgress;
    waveCountdown_ = static_cast<int>(level.firstWaveDelaySec * kLogicHz);
    currentSubwaveTotalHp_ = 0.0f;
    currentWaveMinFrames_ = level.minWaveFrames;
    currentWaveMaxFrames_ = level.maxWaveFrames;
    currentWaveIsBoss_ = false;
    hpRatio_ = level.hpRatio > 0.0f ? level.hpRatio : 0.2f;
    timeLimitFrames_ = level.timeLimitSec > 0.0f
                           ? static_cast<int>(std::lround(level.timeLimitSec * static_cast<float>(kLogicHz)))
                           : 0;
    rowGuardsEnabled_ = false;
    rowGuards_.clear();
    initialGuardCount_ = 0;
    cardLossCount_ = 0;

    // Build the terrain grid ([row][col]) from the level layout.
    grid_.assign(level.mapRows, std::vector<GridCell>(level.mapCols));
    for (int r = 0; r < level.mapRows; ++r) {
        for (int c = 0; c < level.mapCols; ++c) {
            if (r < static_cast<int>(level.grid.size()) &&
                c < static_cast<int>(level.grid[r].size())) {
                grid_[r][c].terrain = level.grid[r][c].terrain;
            }
        }
    }

    // Pre-placed cards & map objects authored by the level.
    for (int r = 0; r < level.mapRows; ++r) {
        for (int c = 0; c < level.mapCols; ++c) {
            if (r >= static_cast<int>(level.grid.size()) ||
                c >= static_cast<int>(level.grid[r].size())) {
                continue;
            }
            const CellInitConfig& ci = level.grid[r][c];
            for (const auto& cardId : ci.initialPlants) {
                SpawnCardDirect(cardId, c, r);
            }
            for (const auto& objId : ci.initialObjects) {
                SpawnMapObject(objId, c, r);
            }
        }
    }
}

// --- Coordinate helpers ----------------------------------------------------

GridCoord BattleWorld::WorldToGrid(float wx, float wy) const {
    const int col = static_cast<int>(std::floor((wx - kGridOffsetX) / kGridCellSizeX));
    const int row = static_cast<int>(std::floor((wy - kGridOffsetY) / kGridCellSizeY));
    GridCoord gc;
    gc.col = col;
    gc.row = row;
    gc.valid = IsInsideGrid(col, row);
    return gc;
}

WorldPos BattleWorld::GridToWorld(int col, int row) const {
    WorldPos p;
    p.x = kGridOffsetX + col * kGridCellSizeX + kGridCellSizeX * 0.5f;
    p.y = kGridOffsetY + row * kGridCellSizeY + kGridCellSizeY * 0.5f;
    return p;
}

bool BattleWorld::IsInsideGrid(int col, int row) const {
    return col >= 0 && col < level_.mapCols && row >= 0 && row < level_.mapRows;
}

const GridCell* BattleWorld::GetCell(int col, int row) const {
    if (!IsInsideGrid(col, row)) {
        return nullptr;
    }
    return &grid_[row][col];
}

GridCell* BattleWorld::GetCellMutable(int col, int row) {
    if (!IsInsideGrid(col, row)) {
        return nullptr;
    }
    return &grid_[row][col];
}

// --- Placement -------------------------------------------------------------

bool BattleWorld::CanPlaceCard(const std::string& cardId, int col, int row, int shape) const {
    const CardDef* def = FindCardDef(cardId);
    if (def == nullptr || !IsInsideGrid(col, row)) {
        return false;
    }
    const GridCell* cell = GetCell(col, row);
    const TerrainType terrain = cell->terrain;
    if (terrain == TerrainType::Void) {
        return false;
    }
    const auto slot = [&](CardLayer l) { return cell->cardLayers[static_cast<int>(l)]; };
    const auto findCardConst = [&](EntityId id) -> const CardBase* {
        for (const auto& c : cards_) {
            if (c->id == id) {
                return c.get();
            }
        }
        return nullptr;
    };

    // [A3] Upstream obj_card_slot & obj_magic_chicken:
    // magic_chicken resides on the Floating ("coffee") layer while transforming, and its slot
    // placement legality delegates to global.prev_place_id (forbidden when prev_place_id == "",
    // while direct SpawnCardDirect("magic_chicken", ...) remains allowed for standalone tests).
    if (cardId == "magic_chicken") {
        if (slot(CardLayer::Floating) != kInvalidEntityId) {
            return false;
        }
        const MimicResolvedInfo mimic = ResolveMagicChickenMimic(*this);
        if (mimic.cardId.empty()) {
            return g_inDirectMagicChickenSpawn;
        }
        return CanPlaceCard(mimic.cardId, col, row, mimic.shape);
    }

    // Floating (coffee) layer has no terrain restriction, even on Blocked cells.
    if (def->layer == CardLayer::Floating) {
        return slot(CardLayer::Floating) == kInvalidEntityId;
    }
    if (terrain == TerrainType::Blocked) {
        return false;
    }
    // Occupied-cell entities block non-floating card placement.
    for (const auto& up : enemies_) {
        const EnemyBase* e = up.get();
        if (e == nullptr || !e->alive || e->hp <= 0.0f) {
            continue;
        }
        if (e->gridCol != col || e->gridRow != row) {
            continue;
        }
        const std::string& id = e->enemyId;
        if (id == "snow_giant_mouse_grave" || id == "ice_giant_mouse_ice_spike" ||
            id == "ice_giant_mouse_ice_barrier") {
            return false;
        }
        if ((id == "angelababy_diamond" || id == "pharaoh_coffin" ||
             id == "beverage_skill_1_bullet") &&
            e->state != EnemyState::Appear) {
            return false;
        }
    }
    // Never place a non-floating card on top of the player character.
    if (const CardBase* mainCard = findCardConst(slot(CardLayer::Main))) {
        if (mainCard->cardId == "player") {
            return false;
        }
    }

    const CardShapeStats& st = def->GetShape(shape);
    bool upgradeReplace = false;
    if (st.targetCard != "none") {
        const CardBase* target = nullptr;
        int targetLayer = -1;
        for (int l = 0; l < 4; ++l) {
            const EntityId cid = cell->cardLayers[l];
            if (cid == kInvalidEntityId) {
                continue;
            }
            const CardBase* c = findCardConst(cid);
            if (c != nullptr && c->alive && c->hp > 0.0f && c->cardId == st.targetCard) {
                target = c;
                targetLayer = l;
                break;
            }
        }
        if (target == nullptr) {
            bool satisfiedByConsumedMimicBase = false;
            if (st.featureType == "upgrade" && !g_inPlaceCardFromSlot) {
                auto rit = g_sessionRules.find(this);
                if (rit != g_sessionRules.end()) {
                    auto cit = rit->second.consumedMimicUpgradeBase.find(CellKey(col, row));
                    if (cit != rit->second.consumedMimicUpgradeBase.end() &&
                        cit->second == st.targetCard &&
                        slot(def->layer) == kInvalidEntityId) {
                        satisfiedByConsumedMimicBase = true;
                    }
                }
            }
            if (!satisfiedByConsumedMimicBase) {
                return false;
            }
        } else {
            const int ownLayer = static_cast<int>(def->layer);
            if (st.featureType == "upgrade") {
                if (slot(def->layer) != kInvalidEntityId) {
                    if (targetLayer == ownLayer && slot(def->layer) == target->id) {
                        upgradeReplace = true;
                    } else {
                        return false;
                    }
                }
            } else if (slot(def->layer) != kInvalidEntityId) {
                return false;
            }
        }
    }

    const bool isWater = (terrain == TerrainType::Water);
    switch (def->layer) {
        case CardLayer::Base:
            // Water carrier / lilypad: only on water, one per cell.
            return isWater && slot(CardLayer::Base) == kInvalidEntityId;
        case CardLayer::Main: {
            if (!upgradeReplace && slot(CardLayer::Main) != kInvalidEntityId) {
                return false;
            }
            const bool isWaterOnly = (st.featureType == "water" ||
                                      (st.featureType == "normal" && def->featureType == "water"));
            const bool isAmphi = (st.featureType == "amphi");
            const bool isDwarf = (st.featureType == "dwarf");
            if (isWater) {
                return isWaterOnly || isAmphi || (!isDwarf && slot(CardLayer::Base) != kInvalidEntityId);
            }
            return !isWaterOnly; // water-only cards cannot go on land
        }
        case CardLayer::Overlay:
            if (slot(CardLayer::Overlay) != kInvalidEntityId) {
                return false;
            }
            if (isWater) {
                return slot(CardLayer::Base) != kInvalidEntityId;
            }
            return true; // may stack over a main card or on empty land
        case CardLayer::Floating:
            return slot(CardLayer::Floating) == kInvalidEntityId;
    }
    return false;
}

EntityId BattleWorld::SpawnCardDirect(const std::string& cardId, int col, int row,
                                      int shape, int star, int skill) {
    const CardDef* def = FindCardDef(cardId);
    if (def == nullptr) {
        return kInvalidEntityId;
    }
    const bool allowDirectChicken = (cardId == "magic_chicken" && !g_inPlaceCardFromSlot);
    if (allowDirectChicken) {
        g_inDirectMagicChickenSpawn = true;
    }
    const bool canPlace = CanPlaceCard(cardId, col, row, shape);
    if (allowDirectChicken) {
        g_inDirectMagicChickenSpawn = false;
    }
    if (!canPlace) {
        return kInvalidEntityId;
    }
    const CardShapeStats& st = def->GetShape(shape);
    GridCell* cell = GetCellMutable(col, row);

    // Upgrade cards replace the matching target card on the same layer.
    // Per obj_card_parent/Destroy_0.gml:2-4, if the replaced base card had taken damage,
    // destroying it increments card_loss (undamaged upgrades add 0 loss).
    if (st.featureType == "upgrade" && st.targetCard != "none") {
        auto rit = g_sessionRules.find(this);
        if (rit != g_sessionRules.end()) {
            rit->second.consumedMimicUpgradeBase.erase(CellKey(col, row));
        }
        for (int l = 0; l < 4; ++l) {
            const EntityId oldId = cell->cardLayers[l];
            if (oldId == kInvalidEntityId) {
                continue;
            }
            CardBase* old = FindCard(oldId);
            if (old == nullptr || !old->alive || old->hp <= 0.0f || old->cardId != st.targetCard) {
                continue;
            }
            if (old->hp < old->maxHp && !old->invincible) {
                ++cardLossCount_;
            }
            old->alive = false;
            old->OnDestroy(*this);
            cell->cardLayers[l] = kInvalidEntityId;
            for (size_t i = 0; i < cards_.size(); ++i) {
                if (cards_[i]->id == oldId) {
                    cards_.erase(cards_.begin() + static_cast<long>(i));
                    break;
                }
            }
            break;
        }
    }

    std::unique_ptr<CardBase> card = BehaviorRegistry::Instance().CreateCard(cardId);
    card->id = AllocId();
    card->cardId = cardId;
    card->shape = shape;
    card->star = star;
    card->gridCol = col;
    card->gridRow = row;
    // Upstream obj_magic_chicken/Create_0.gml:17: plant_type = "coffee" (CardLayer::Floating).
    card->layer = (cardId == "magic_chicken") ? CardLayer::Floating : def->layer;

    const int s = ClampInt(star, 0, kMaxCardStars - 1);
    card->name = st.name.empty() ? def->id : st.name;
    card->hp = st.hp[s];
    card->maxHp = st.hp[s];
    card->atk = st.atk[s];
    card->range = st.range[s];
    card->cost = st.cost[s];
    card->cooldown = st.cooldown[s];
    card->cycle = st.cycle[s];
    card->originCycle = st.cycle[s];
    card->attackType = def->attackType;
    card->spriteName = def->cardSlotSprite;
    card->shapeFeature = st.featureType;
    card->skill = ClampInt(skill, 0, 8);

    if (def->skillField == "flame_produce") {
        card->flameProduce = static_cast<int>(
            std::lround(def->skillValues[static_cast<size_t>(card->skill)]));
    } else if (card->skill > 0) {
        const float ratio = def->ComputeSkillRatio(card->skill);
        if (def->skillField == "cycle") {
            card->cycle = std::max(6, static_cast<int>(std::lround(static_cast<float>(card->cycle) * ratio)));
            card->originCycle = std::max(6, static_cast<int>(std::lround(static_cast<float>(card->originCycle) * ratio)));
        } else if (def->skillField == "cooldown") {
            card->cooldown = std::max(30, static_cast<int>(std::lround(static_cast<float>(card->cooldown) * ratio)));
        } else if (def->skillField == "atk") {
            card->atk = std::max(0.0f, card->atk * ratio);
        } else if (def->skillField == "hp") {
            card->hp = std::max(1.0f, card->hp * ratio);
            card->maxHp = std::max(1.0f, card->maxHp * ratio);
        }
    }

    const WorldPos p = GridToWorld(col, row);
    card->x = p.x;
    card->y = p.y;
    card->depth = -(row * 45.0f) - static_cast<float>(card->layer) * 2.0f;

    cell->cardLayers[static_cast<int>(card->layer)] = card->id;

    CardBase* raw = card.get();
    cards_.push_back(std::move(card));
    raw->OnCreate(*this);
    if (level_.timeFeature == LevelTimeFeature::Daytime && shape < def->nocturnalWakeShape &&
        raw->awakeBuffTimer <= 0) {
        raw->state = CardState::Sleep;
    }
    return raw->id;
}

EntityId BattleWorld::PlaceCardFromSlot(size_t slotIndex, int col, int row) {
    if (slotIndex >= slots_.size()) {
        return kInvalidEntityId;
    }
    CardSlotSelection& slot = slots_[slotIndex];
    if (slot.cooldownRemaining > 0) {
        return kInvalidEntityId;
    }
    const CardDef* def = FindCardDef(slot.cardId);
    if (def == nullptr) {
        return kInvalidEntityId;
    }
    const CardShapeStats& st = def->GetShape(slot.shape);
    const int s = ClampInt(slot.star, 0, kMaxCardStars - 1);
    const int cost = GetEffectiveSlotCost(slotIndex);
    if (flame_ < cost) {
        return kInvalidEntityId;
    }

    BattleSessionRules& rules = g_sessionRules[this];

    // [A3] magic_chicken slot placement rules (obj_card_slot/Create_0, Step_0, Step_2):
    if (slot.cardId == "magic_chicken") {
        const MimicResolvedInfo mimic = ResolveMagicChickenMimic(*this);
        if (mimic.cardId.empty() || !CanPlaceCard("magic_chicken", col, row, slot.shape)) {
            return kInvalidEntityId;
        }
        // If mimicking an upgrade card onto its base targetCard, consume the base card
        // immediately on placement (obj_card_slot/Step_0.gml:217-228).
        if (const CardDef* prevDef = FindCardDef(mimic.cardId)) {
            const CardShapeStats& prevSt = prevDef->GetShape(mimic.shape);
            if (prevSt.featureType == "upgrade" && prevSt.targetCard != "none") {
                if (GridCell* cell = GetCellMutable(col, row)) {
                    for (int l = 0; l < 4; ++l) {
                        const EntityId oldId = cell->cardLayers[l];
                        if (oldId == kInvalidEntityId) {
                            continue;
                        }
                        CardBase* old = FindCard(oldId);
                        if (old == nullptr || !old->alive || old->hp <= 0.0f ||
                            old->cardId != prevSt.targetCard) {
                            continue;
                        }
                        if (old->hp < old->maxHp && !old->invincible) {
                            ++cardLossCount_;
                        }
                        cell->cardLayers[l] = kInvalidEntityId;
                        old->alive = false;
                        old->OnDestroy(*this);
                        for (size_t i = 0; i < cards_.size(); ++i) {
                            if (cards_[i]->id == oldId) {
                                cards_.erase(cards_.begin() + static_cast<long>(i));
                                break;
                            }
                        }
                        rules.consumedMimicUpgradeBase[CellKey(col, row)] = prevSt.targetCard;
                        break;
                    }
                }
            }
        }
        const EntityId id = SpawnCardDirect(slot.cardId, col, row, slot.shape, slot.star, slot.skill);
        if (id == kInvalidEntityId) {
            return kInvalidEntityId;
        }
        flame_ -= cost;
        const int chickenCd = std::max(810, mimic.maxCooldown); // minimum 13.5s (810 frames)
        slot.maxCooldown = chickenCd;
        slot.cooldownRemaining = chickenCd;
        return id;
    }

    // Placement is allowed even while paused (FVM-Reborn v3.1.0).
    g_inPlaceCardFromSlot = true;
    const EntityId id = SpawnCardDirect(slot.cardId, col, row, slot.shape, slot.star, slot.skill);
    g_inPlaceCardFromSlot = false;
    if (id == kInvalidEntityId) {
        return kInvalidEntityId;
    }
    flame_ -= cost;
    const int usedCooldown = (slot.maxCooldown > 0) ? slot.maxCooldown : st.cooldown[s];
    slot.cooldownRemaining = usedCooldown;

    // Upstream cooldown_ignore_list = ["ice_cream", "magic_chicken"]:
    // record global.prev_place_id for all other slot-placed cards.
    if (slot.cardId != "ice_cream" && slot.cardId != "magic_chicken") {
        rules.prevPlacedCardId = slot.cardId;
        rules.prevPlacedShape = slot.shape;
        rules.prevPlacedStar = slot.star;
        rules.prevPlacedSkill = slot.skill;
        rules.prevPlacedCooldown = usedCooldown;
        for (auto& otherSlot : slots_) {
            if (otherSlot.cardId == "magic_chicken" && otherSlot.cooldownRemaining <= 0) {
                otherSlot.maxCooldown = std::max(810, usedCooldown);
            }
        }
    }
    return id;
}

int BattleWorld::GetEffectiveSlotCost(size_t slotIndex) const {
    if (slotIndex >= slots_.size()) {
        return 0;
    }
    const CardSlotSelection& slot = slots_[slotIndex];
    const CardDef* def = FindCardDef(slot.cardId);
    if (def == nullptr) {
        return 0;
    }
    if (slot.cardId == "magic_chicken") {
        const MimicResolvedInfo mimic = ResolveMagicChickenMimic(*this);
        if (!mimic.cardId.empty()) {
            if (const CardDef* prevDef = FindCardDef(mimic.cardId)) {
                const CardShapeStats& prevSt = prevDef->GetShape(mimic.shape);
                const int ps = ClampInt(mimic.star, 0, kMaxCardStars - 1);
                int mimicCost = prevSt.cost[ps];
                if (prevDef->plusShapeThreshold > 0) {
                    int lowShapeCount = 0;
                    for (const auto& c : cards_) {
                        if (c->alive && c->hp > 0.0f && c->cardId == mimic.cardId &&
                            c->shape < prevDef->plusShapeThreshold) {
                            ++lowShapeCount;
                        }
                    }
                    mimicCost += 50 * lowShapeCount;
                }
                return mimicCost;
            }
        }
    }
    const CardShapeStats& st = def->GetShape(slot.shape);
    const int s = ClampInt(slot.star, 0, kMaxCardStars - 1);
    int cost = st.cost[s];
    if (def->plusShapeThreshold > 0) {
        int lowShapeCount = 0;
        for (const auto& c : cards_) {
            if (c->alive && c->hp > 0.0f && c->cardId == slot.cardId &&
                c->shape < def->plusShapeThreshold) {
                ++lowShapeCount;
            }
        }
        cost += 50 * lowShapeCount;
    }
    return cost;
}

bool BattleWorld::ShovelCell(int col, int row) {
    if (!IsInsideGrid(col, row)) {
        return false;
    }
    GridCell* cell = GetCellMutable(col, row);
    auto removeAtLayer = [&](int layerIdx, bool disallowPlayer) -> bool {
        const EntityId id = cell->cardLayers[layerIdx];
        if (id == kInvalidEntityId) {
            return false;
        }
        CardBase* card = FindCard(id);
        if (card == nullptr) {
            cell->cardLayers[layerIdx] = kInvalidEntityId;
            return false;
        }
        if (!card->alive || !card->canShovelRemove) {
            return false;
        }
        if (disallowPlayer && card->cardId == "player") {
            return false;
        }
        // [A4] Upstream obj_card_parent/Destroy_0.gml:2-4:
        // shoveling or replace-removing a damaged non-invincible card counts as card_loss.
        if (card->hp < card->maxHp && !card->invincible) {
            ++cardLossCount_;
        }
        cell->cardLayers[layerIdx] = kInvalidEntityId;
        card->alive = false;
        card->OnDestroy(*this);
        for (size_t i = 0; i < cards_.size(); ++i) {
            if (cards_[i]->id == id) {
                cards_.erase(cards_.begin() + static_cast<long>(i));
                break;
            }
        }
        return true;
    };

    if (g_shovelExactLayerOverride >= 0 && g_shovelExactLayerOverride < 4) {
        return removeAtLayer(g_shovelExactLayerOverride, true);
    }

    // [A1] Upstream global.shovel_order = ["normal", "shield", "shield_outer", "lilypad", "coffee"]:
    // Main(1) -> Overlay(2) -> Base(0) -> Floating(3).
    static constexpr int kShovelLayerOrder[4] = {
        static_cast<int>(CardLayer::Main),
        static_cast<int>(CardLayer::Overlay),
        static_cast<int>(CardLayer::Base),
        static_cast<int>(CardLayer::Floating),
    };
    for (int layerIdx : kShovelLayerOrder) {
        if (removeAtLayer(layerIdx, false)) {
            return true;
        }
    }
    return false;
}

// --- Row guards / battle-rule helpers --------------------------------------

void BattleWorld::EnableRowGuards(bool enabled, bool forceCrabAllRows) {
    rowGuardsEnabled_ = enabled;
    rowGuards_.clear();
    initialGuardCount_ = 0;
    if (!enabled) {
        return;
    }
    rowGuards_.reserve(static_cast<size_t>(std::max(0, level_.mapRows)));
    for (int r = 0; r < level_.mapRows; ++r) {
        RowGuard g;
        g.row = r;
        g.x = 631.5f;
        const WorldPos p = GridToWorld(0, r);
        g.y = p.y + 10.0f;
        const bool waterRow = (level_.mapCols > 0 && r < static_cast<int>(grid_.size()) &&
                               !grid_[r].empty() && grid_[r][0].terrain == TerrainType::Water);
        g.isCrab = forceCrabAllRows || waterRow;
        g.spriteName = g.isCrab ? "spr_crab" : "spr_cat";
        g.state = RowGuardState::Idle;
        g.timer = 0;
        g.attackTimer = 0;
        g.canLoss = true;
        g.alive = true;
        g.moveSpeed = 4.0f;
        g.dirX = 1.0f;
        rowGuards_.push_back(g);
    }
    initialGuardCount_ = static_cast<int>(rowGuards_.size());
}

void BattleWorld::SpawnExtraRowGuard(int row, float startX, float moveSpeedSigned,
                                     const std::string& spriteOverride) {
    RowGuard g;
    g.row = row;
    g.x = startX;
    const WorldPos p = GridToWorld(0, row);
    g.y = p.y + 10.0f;
    g.isCrab = (spriteOverride == "spr_crab");
    g.state = RowGuardState::Attack;
    g.timer = 0;
    g.attackTimer = 0;
    g.canLoss = false;
    g.alive = true;
    g.moveSpeed = std::fabs(moveSpeedSigned);
    g.dirX = moveSpeedSigned >= 0.0f ? 1.0f : -1.0f;
    g.spriteName = spriteOverride.empty() ? "spr_cat" : spriteOverride;
    rowGuards_.push_back(g);
}

int BattleWorld::GetCatLossCount() const {
    int aliveLossable = 0;
    for (const auto& g : rowGuards_) {
        if (g.alive && g.canLoss) {
            ++aliveLossable;
        }
    }
    const int lost = initialGuardCount_ - aliveLossable;
    return lost > 0 ? lost : 0;
}

void BattleWorld::AddCardLoss(int delta) {
    cardLossCount_ += delta;
    if (cardLossCount_ < 0) {
        cardLossCount_ = 0;
    }
}

int BattleWorld::DestroyCardsInCellByEnemy(int col, int row, bool excludePlayer) {
    if (!IsInsideGrid(col, row)) {
        return 0;
    }
    GridCell* cell = GetCellMutable(col, row);
    int destroyed = 0;
    for (int l = 0; l < 4; ++l) {
        if (l == static_cast<int>(CardLayer::Floating)) {
            continue;
        }
        const EntityId id = cell->cardLayers[l];
        if (id == kInvalidEntityId) {
            continue;
        }
        CardBase* c = FindCard(id);
        if (c == nullptr) {
            cell->cardLayers[l] = kInvalidEntityId;
            continue;
        }
        if (!c->alive || c->hp <= 0.0f) {
            continue;
        }
        if (c->layer == CardLayer::Floating || c->invincible) {
            continue;
        }
        if (excludePlayer && c->cardId == "player") {
            continue;
        }
        c->hp = 0.0f;
        c->alive = false;
        c->OnDestroy(*this);
        cell->cardLayers[l] = kInvalidEntityId;
        for (size_t i = 0; i < cards_.size(); ++i) {
            if (cards_[i]->id == id) {
                cards_.erase(cards_.begin() + static_cast<long>(i));
                break;
            }
        }
        ++destroyed;
        ++cardLossCount_;
    }
    return destroyed;
}

void BattleWorld::ForceDefeat() {
    outcome_ = BattleOutcome::Defeat;
}

int BattleWorld::GetRemainingTimeFrames() const {
    if (timeLimitFrames_ <= 0) {
        return -1;
    }
    const int remaining = timeLimitFrames_ - static_cast<int>(battleTick_);
    return remaining > 0 ? remaining : 0;
}

void BattleWorld::SetDifficultyHpRatio(float ratio) {
    hpRatio_ = ratio;
    BattleSessionRules& rules = g_sessionRules[this];
    rules.hasExplicitHpRatio = true;
}

bool BattleWorld::SetCellTerrain(int col, int row, TerrainType terrain) {
    if (!IsInsideGrid(col, row)) {
        return false;
    }
    grid_[row][col].terrain = terrain;
    return true;
}

// --- Spawning --------------------------------------------------------------

EntityId BattleWorld::SpawnEnemy(const std::string& enemyId, int row, float xOverride,
                                 float hpMultiplier) {
    const EnemyDef* def = FindEnemyDef(enemyId);
    const BossDef* bdef = (def == nullptr) ? FindBossDef(enemyId) : nullptr;
    std::unique_ptr<EnemyBase> enemy = BehaviorRegistry::Instance().CreateEnemy(enemyId);
    enemy->id = AllocId();
    enemy->enemyId = enemyId;
    enemy->gridRow = row;
    if (def != nullptr) {
        enemy->name = def->name;
        enemy->hp = def->hp;
        enemy->maxHp = def->hp;
        enemy->shieldHp = def->shield;
        enemy->shieldMaxHp = def->shield;
        enemy->moveSpeed = def->speed;
        enemy->atk = def->atk;
        enemy->atkCycle = def->cycle;
        enemy->attackRange = def->range;
        enemy->ashProof = def->ashProof;
        enemy->feature = def->feature;
        enemy->spriteName = def->spriteName;
    } else if (bdef != nullptr) {
        enemy->name = bdef->name;
        enemy->isBoss = true;
        enemy->hp = bdef->hp;
        enemy->maxHp = bdef->hp;
    }
    const float spawnX = xOverride >= 0.0f ? xOverride : GridToWorld(GetCols(), row).x + 30.0f;
    enemy->x = spawnX;
    enemy->y = GridToWorld(0, row).y;
    enemy->gridCol = WorldToGrid(spawnX, enemy->y).col;
    enemy->depth = -10.0f - row * 45.0f;
    enemy->state = EnemyState::Normal;

    EnemyBase* raw = enemy.get();
    enemies_.push_back(std::move(enemy));
    raw->OnCreate(*this);

    // Single-pass post-OnCreate HP scaling matching upstream obj_enemy_parent/Step_2.gml:4-40:
    // applies level/wave hpMultiplier AND 4-tier difficulty (0 -> 0.8x, 1/2 -> 1.0x, 3 -> 1.2x)
    // across hp, maxHp, helmetHp, helmetMaxHp, shieldHp, and shieldMaxHp exactly once.
    float diffMul = 1.0f;
    auto rit = g_sessionRules.find(this);
    if (rit != g_sessionRules.end() && !IsDifficultyHpExemptSubEntity(raw->enemyId)) {
        if (rit->second.difficulty <= 0) {
            diffMul = 0.8f;
        } else if (rit->second.difficulty >= 3) {
            diffMul = 1.2f;
        }
    }
    const float safeHpMul = (hpMultiplier > 0.0f) ? hpMultiplier : 1.0f;
    const float totalScale = safeHpMul * diffMul;
    if (std::fabs(totalScale - 1.0f) > 0.0001f) {
        raw->hp *= totalScale;
        raw->maxHp *= totalScale;
        raw->helmetHp *= totalScale;
        raw->helmetMaxHp *= totalScale;
        raw->shieldHp *= totalScale;
        raw->shieldMaxHp *= totalScale;
    }
    return raw->id;
}

EntityId BattleWorld::SpawnBullet(const std::string& bulletId, float x, float y, int row,
                                  float damage, DamageType type) {
    std::unique_ptr<BulletBase> bullet = BehaviorRegistry::Instance().CreateBullet(bulletId);
    bullet->id = AllocId();
    bullet->bulletId = bulletId;
    bullet->x = x;
    bullet->y = y;
    bullet->row = row;
    bullet->damage = damage;
    bullet->damageType = type;
    bullet->vx = bullet->moveSpeed;
    bullet->vy = 0.0f;

    BulletBase* raw = bullet.get();
    bullets_.push_back(std::move(bullet));
    raw->OnCreate(*this);
    return raw->id;
}

EntityId BattleWorld::SpawnMapObject(const std::string& objectId, int col, int row) {
    std::unique_ptr<MapObjectBase> obj = BehaviorRegistry::Instance().CreateMapObject(objectId);
    obj->id = AllocId();
    obj->objectId = objectId;
    obj->gridCol = col;
    obj->gridRow = row;
    const WorldPos p = GridToWorld(col, row);
    obj->x = p.x;
    obj->y = p.y;
    MapObjectBase* raw = obj.get();
    mapObjects_.push_back(std::move(obj));
    raw->OnCreate(*this);
    return raw->id;
}

EntityId BattleWorld::SpawnFlame(float x, float y, float targetY, int value) {
    DroppedFlame f;
    f.id = AllocId();
    f.x = x;
    f.y = y;
    f.value = value;
    f.lifeTimer = 600;
    f.collected = false;

    FlamePhysicsRuntime phys{};
    phys.fadeTimer = kFlameFadeDuration;
    if (y < 0.0f) {
        // Natural daytime sky flame (obj_flame mode == 0): constant 3.0 px/frame descent.
        f.targetY = (targetY > y) ? targetY : 475.0f;
        phys.isSkyFlame = true;
        phys.isLanded = false;
        phys.vx = 0.0f;
        phys.vy = kSkyFlameFallSpeed;
        phys.gravity = 0.0f;
    } else {
        // Plant-produced flame (obj_flame mode == 1): upward parabolic pop then land at y + 45.
        f.targetY = (targetY > y + 5.0f) ? targetY : (y + 45.0f);
        const float rx = static_cast<float>(NextRandomU32() % 10001u) / 10000.0f;
        const float ry = static_cast<float>(NextRandomU32() % 10001u) / 10000.0f;
        phys.isSkyFlame = false;
        phys.isLanded = false;
        phys.vx = -2.0f + rx * 4.0f;
        phys.vy = -9.5f + ry * 2.5f;
        phys.gravity = 0.45f;
    }
    g_flamePhysics[f.id] = phys;
    flames_.push_back(f);
    return f.id;
}

int BattleWorld::CollectFlamesNear(float x, float y, float radius) {
    int total = 0;
    for (auto& f : flames_) {
        if (f.collected) {
            continue;
        }
        const float dx = f.x - x;
        const float dy = f.y - y;
        if (std::sqrt(dx * dx + dy * dy) <= radius) {
            f.collected = true;
            total += f.value;
            g_flamePhysics.erase(f.id);
        }
    }
    if (total > 0) {
        flame_ += total;
        flames_.erase(std::remove_if(flames_.begin(), flames_.end(),
                                     [](const DroppedFlame& f) { return f.collected; }),
                      flames_.end());
    }
    return total;
}

int BattleWorld::CollectAllFlames() {
    int total = 0;
    for (auto& f : flames_) {
        if (!f.collected) {
            f.collected = true;
            total += f.value;
            g_flamePhysics.erase(f.id);
        }
    }
    if (total > 0) {
        flame_ += total;
        flames_.erase(std::remove_if(flames_.begin(), flames_.end(),
                                     [](const DroppedFlame& f) { return f.collected; }),
                      flames_.end());
    }
    return total;
}

// --- Queries ---------------------------------------------------------------

CardBase* BattleWorld::FindCard(EntityId id) {
    for (auto& c : cards_) {
        if (c->id == id) {
            return c.get();
        }
    }
    return nullptr;
}

EnemyBase* BattleWorld::FindEnemy(EntityId id) {
    for (auto& e : enemies_) {
        if (e->id == id) {
            return e.get();
        }
    }
    return nullptr;
}

CardBase* BattleWorld::FindFrontmostCardInCell(int col, int row) {
    const GridCell* cell = GetCell(col, row);
    if (cell == nullptr) {
        return nullptr;
    }
    // global.eat_order = ["shield", "shield_outer", "normal", "lilypad"]:
    // Overlay(2) -> Main(1) -> Base(0); Floating ("coffee") layer is never eaten.
    for (int layer = static_cast<int>(CardLayer::Overlay); layer >= 0; --layer) {
        const EntityId id = cell->cardLayers[layer];
        if (id == kInvalidEntityId) {
            continue;
        }
        CardBase* c = FindCard(id);
        if (c == nullptr || !c->alive || c->hp <= 0.0f || c->layer == CardLayer::Floating) {
            continue;
        }
        if ((c->cardId == "soda_bubble" || c->cardId == "cotton_candy") &&
            cell->terrain != TerrainType::Lava) {
            continue;
        }
        return c;
    }
    return nullptr;
}

EnemyBase* BattleWorld::FindNearestEnemyInRow(int row, float fromX, float maxRange,
                                              bool includeAir) {
    EnemyBase* best = nullptr;
    for (auto& e : enemies_) {
        if (!e->alive || e->hp <= 0.0f || e->gridRow != row) {
            continue;
        }
        if (e->enemyId == "ghost_mouse" && e->feature == TargetFeature::Air) {
            continue;
        }
        if (!includeAir && e->feature == TargetFeature::Air) {
            continue;
        }
        if (e->feature == TargetFeature::Underground) {
            continue;
        }
        const float dx = e->x - fromX;
        if (dx >= -10.0f && dx <= maxRange) {
            if (best == nullptr || e->x < best->x) {
                best = e.get();
            }
        }
    }
    return best;
}

std::vector<EnemyBase*> BattleWorld::FindEnemiesInRadius(float cx, float cy, float radius) {
    std::vector<EnemyBase*> out;
    for (auto& e : enemies_) {
        if (!e->alive || e->hp <= 0.0f) {
            continue;
        }
        const float dx = e->x - cx;
        const float dy = e->y - cy;
        if (std::sqrt(dx * dx + dy * dy) <= radius) {
            out.push_back(e.get());
        }
    }
    return out;
}

uint32_t BattleWorld::NextRandomU32() {
    return rng_();
}

int BattleWorld::NextRandomInt(int minInclusive, int maxInclusive) {
    if (maxInclusive <= minInclusive) {
        return minInclusive;
    }
    std::uniform_int_distribution<int> dist(minInclusive, maxInclusive);
    return dist(rng_);
}

// --- Simulation ------------------------------------------------------------

void BattleWorld::Step() {
    if (paused_ || outcome_ != BattleOutcome::InProgress) {
        return;
    }
    ++battleTick_;

    // Upstream obj_<boss>/Step_0.gml:15-19: once the final wave's primary BOSS(es) reach
    // hp <= 0 (entering BOSS_STATE.DEATH animation), timer_pause = true freezes time_limit
    // so the multi-second boss death animation can never trigger a timeout Defeat.
    if (timeLimitFrames_ > 0) {
        BattleSessionRules& rules = g_sessionRules[this];
        const size_t effLimit = ComputeEffectiveWaveLimit(level_, rules.eliteUnlocked);
        bool pauseCountdown = rules.finalBossDefeated;
        if (!pauseCountdown && currentWaveIsBoss_ && currentWaveIdx_ + 1 >= effLimit) {
            auto isSubBossPart = [](const std::string& eid) {
                return eid == "mouse_train_1_body" || eid == "mouse_train_2_body" ||
                       eid == "mouse_train_3_body" || eid == "thor_body" || eid == "iron_man";
            };
            bool sawPrimaryBoss = false;
            bool allPrimaryDying = true;
            for (const auto& e : enemies_) {
                if (!e || !e->alive || !e->isBoss || isSubBossPart(e->enemyId)) {
                    continue;
                }
                sawPrimaryBoss = true;
                if (e->hp > 0.0f && e->bossState != BossState::Death) {
                    allPrimaryDying = false;
                    break;
                }
            }
            if (sawPrimaryBoss && allPrimaryDying) {
                pauseCountdown = true;
            }
        }
        if (pauseCountdown) {
            ++timeLimitFrames_;
        }
    }

    StepSkyFlames();
    StepWaveSpawner();
    StepEntities();
    StepRowGuards();
    SpriteAnimSystem::StepBattleAnimations(*this);
    CleanupDeadEntities();
    CheckWinLose();

    for (auto& slot : slots_) {
        if (slot.cooldownRemaining > 0) {
            --slot.cooldownRemaining;
        }
    }
}

void BattleWorld::StepSkyFlames() {
    if (level_.timeFeature == LevelTimeFeature::Daytime) {
        ++skyFlameTimer_;
        if (skyFlameTimer_ >= kSkyFlameInterval) {
            skyFlameTimer_ = 0;
            // Upstream obj_flame/Create_0.gml:38-45: x in [750, 1600], ground_level in [250, 700].
            const float tx = static_cast<float>(NextRandomU32() % 10001u) / 10000.0f;
            const float ty = static_cast<float>(NextRandomU32() % 10001u) / 10000.0f;
            const float fx = 750.0f + tx * (1600.0f - 750.0f);
            const float fyTarget = 250.0f + ty * (700.0f - 250.0f);
            SpawnFlame(fx, -40.0f, fyTarget, 25);
        }
    }
    for (auto& f : flames_) {
        if (f.collected) {
            continue;
        }
        auto pit = g_flamePhysics.find(f.id);
        if (pit == g_flamePhysics.end()) {
            FlamePhysicsRuntime fallback{};
            fallback.isSkyFlame = (f.y < 0.0f);
            fallback.isLanded = (f.y >= f.targetY);
            fallback.vy = fallback.isSkyFlame ? kSkyFlameFallSpeed : 0.0f;
            fallback.fadeTimer = kFlameFadeDuration;
            pit = g_flamePhysics.emplace(f.id, fallback).first;
        }
        FlamePhysicsRuntime& phys = pit->second;
        if (!phys.isLanded) {
            f.x = std::clamp(f.x + phys.vx, 380.0f, 1860.0f);
            f.y += phys.vy;
            phys.vy += phys.gravity;
            if ((phys.isSkyFlame && f.y >= f.targetY) ||
                (!phys.isSkyFlame && phys.vy >= 0.0f && f.y >= f.targetY)) {
                f.y = f.targetY;
                phys.vx = 0.0f;
                phys.vy = 0.0f;
                phys.gravity = 0.0f;
                phys.isLanded = true;
            }
        } else {
            // Upstream obj_flame/Step_0.gml:10-18: lifespan (600f) + fade (30f) count ONLY after landing!
            if (f.lifeTimer > 0) {
                --f.lifeTimer;
            } else if (phys.fadeTimer > 0) {
                --phys.fadeTimer;
            }
        }
    }
    flames_.erase(std::remove_if(flames_.begin(), flames_.end(),
                                 [](const DroppedFlame& f) {
                                     if (f.collected) {
                                         g_flamePhysics.erase(f.id);
                                         return true;
                                     }
                                     auto pit = g_flamePhysics.find(f.id);
                                     const bool expired = (f.lifeTimer <= 0) &&
                                                          (pit == g_flamePhysics.end() ||
                                                           pit->second.fadeTimer <= 0);
                                     if (expired && pit != g_flamePhysics.end()) {
                                         g_flamePhysics.erase(pit);
                                     }
                                     return expired;
                                 }),
                  flames_.end());
}

void BattleWorld::StepWaveSpawner() {
    if (allWavesSpawned_) {
        return;
    }
    BattleSessionRules& rules = g_sessionRules[this];
    const size_t effectiveWaveLimit = ComputeEffectiveWaveLimit(level_, rules.eliteUnlocked);
    if (effectiveWaveLimit == 0 || level_.waves.empty()) {
        allWavesSpawned_ = true;
        return;
    }

    // Check BOSS wave exit condition (upstream obj_<boss>/Destroy_0.gml:7-18):
    // once all active BOSSes in the current boss_wave are defeated, final boss wave wins
    // immediately while mid-level boss waves (e.g. temple.json) resume normal wave progression.
    if (currentWaveIsBoss_) {
        bool hasAliveBoss = false;
        for (const auto& e : enemies_) {
            if (e && e->alive && e->hp > 0.0f && e->isBoss) {
                hasAliveBoss = true;
                break;
            }
        }
        if (!hasAliveBoss) {
            currentWaveIsBoss_ = false;
            rules.bossWaveLooping = false;
            if (currentWaveIdx_ + 1 >= effectiveWaveLimit) {
                allWavesSpawned_ = true;
                rules.finalBossDefeated = true;
                waveCountdown_ = 0;
                return;
            }
            ++currentWaveIdx_;
            currentSubWaveIdx_ = 0;
            // Upstream obj_<boss>/Destroy_0.gml:14-17: mid-level boss defeat advances
            // current_wave += 1 and resets current_subwave = 0.
            rules.uiCompletedWaves = static_cast<int>(currentWaveIdx_);
            rules.uiSubwaveInWave = 0;
            if (currentWaveIdx_ < level_.waves.size()) {
                rules.uiCurrentWaveSubwaves =
                    std::max(1, static_cast<int>(level_.waves[currentWaveIdx_].subwaves.size()));
            }
            if (rules.eliteUnlocked && level_.eliteWave > 0 &&
                rules.uiCompletedWaves >= level_.eliteWave) {
                rules.uiInEliteStage = true;
            }
            if (waveCountdown_ > 60) {
                waveCountdown_ = 60;
            }
        }
    }

    if (currentWaveIdx_ >= effectiveWaveLimit) {
        allWavesSpawned_ = true;
        return;
    }

    // hp_ratio early wave trigger (obj_battle/Step_2.gml:45-50):
    // difficulty 0/1 -> 0.2f, difficulty 2/3 -> 0.5f.
    const float effHpRatio = rules.hasExplicitHpRatio
                                 ? hpRatio_
                                 : (rules.wasConfigured
                                        ? ((rules.difficulty >= 2) ? 0.5f : 0.2f)
                                        : hpRatio_);
    if (!currentWaveIsBoss_ && currentSubwaveTotalHp_ > 0.0f) {
        float livingHp = 0.0f;
        for (const auto& e : enemies_) {
            if (!e->alive || e->hp <= 0.0f || e->isBoss || IsObstacleTargetEnemy(e->enemyId)) {
                continue;
            }
            livingHp += e->hp + (UsesSplitHelmetHpPool(*e) ? std::max(0.0f, e->helmetHp) : 0.0f);
        }
        if (livingHp <= effHpRatio * currentSubwaveTotalHp_ &&
            currentWaveMaxFrames_ > currentWaveMinFrames_ &&
            waveCountdown_ < (currentWaveMaxFrames_ - currentWaveMinFrames_) &&
            waveCountdown_ > 30) {
            waveCountdown_ = 30;
        }
    }

    if (waveCountdown_ > 0) {
        --waveCountdown_;
        // Upstream obj_level_progress_bar/Step_2.gml:6:
        // once current_wave >= elite_wave and wave_timer <= 1, switch progress bar to "elite" segment.
        if (rules.eliteUnlocked && level_.eliteWave > 0 &&
            level_.eliteWave < static_cast<int>(effectiveWaveLimit) &&
            rules.uiCompletedWaves >= level_.eliteWave && waveCountdown_ <= 1) {
            rules.uiInEliteStage = true;
        }
        return;
    }

    if (rules.eliteUnlocked && level_.eliteWave > 0 &&
        level_.eliteWave < static_cast<int>(effectiveWaveLimit) &&
        rules.uiCompletedWaves >= level_.eliteWave) {
        rules.uiInEliteStage = true;
    }

    if (currentWaveIdx_ >= effectiveWaveLimit) {
        allWavesSpawned_ = true;
        return;
    }

    const WaveConfig& wave = level_.waves[currentWaveIdx_];
    currentWave_ = static_cast<int>(currentWaveIdx_) + 1;

    // Authoritative BOSS wave summon at col 10, x - 80 (obj_battle/Step_0.gml:142-160).
    // Note: in upstream GML, BOSS waves enter level_stage == "boss" without firing obj_huge_wave_text.
    if (wave.isBoss && rules.eliteUnlocked && !currentWaveIsBoss_) {
        currentWaveIsBoss_ = true;
        rules.bossWaveLooping = true;
        const int maxRowIdx = std::max(0, GetRows() - 1);
        if (!wave.bossId.empty()) {
            const int bRow1 = NextRandomInt(0, maxRowIdx);
            const float bX1 = GridToWorld(10, bRow1).x - 80.0f;
            const float bMul1 = (wave.boss1HpModify > 0.0f) ? wave.boss1HpModify : 1.0f;
            SpawnEnemy(wave.bossId, bRow1, bX1, bMul1);
        }
        if (!wave.boss2Id.empty()) {
            const int bRow2 = NextRandomInt(0, maxRowIdx);
            const float bX2 = GridToWorld(10, bRow2).x - 80.0f;
            const float bMul2 = (wave.boss2HpModify > 0.0f) ? wave.boss2HpModify : 1.0f;
            SpawnEnemy(wave.boss2Id, bRow2, bX2, bMul2);
        }
    }

    // Upstream obj_battle/Step_0.gml:121-128 & 169-181:
    // - First subwave after first_wave_delay plays snd_mouse_wave_attack (no banner) and advances
    //   current_subwave += 1 while current_wave stays 0.
    // - Subsequent non-boss trickle subwaves (current_subwave < total_subwaves - 1) advance
    //   current_subwave += 1 silently.
    // - The climax / last subwave of each non-boss wave (current_subwave == total_subwaves - 1)
    //   increments current_wave += 1, resets current_subwave = 0, plays snd_mouse_wave_attack,
    //   and spawns obj_huge_wave_text (frame 1 "最后一波啦" when current_wave == elite_wave,
    //   or on the final wave when elite_wave <= 0).
    if (!currentWaveIsBoss_ && !rules.bossWaveLooping) {
        const size_t totalSubs = std::max<size_t>(1, wave.subwaves.size());
        rules.uiCurrentWaveSubwaves = static_cast<int>(totalSubs);
        const bool isVeryFirstSpawn = !rules.firstSubwaveSpawned;
        rules.firstSubwaveSpawned = true;
        const bool isWaveClimaxSubwave =
            (currentSubWaveIdx_ + 1 >= totalSubs) && !(isVeryFirstSpawn && totalSubs == 1);
        if (isVeryFirstSpawn && !isWaveClimaxSubwave) {
            BattleEventBus::Instance().EmitSfx("snd_mouse_wave_attack", 0.85f);
        }
        if (!isWaveClimaxSubwave) {
            rules.uiCompletedWaves = static_cast<int>(currentWaveIdx_);
            rules.uiSubwaveInWave = static_cast<int>(currentSubWaveIdx_) + 1;
        } else {
            rules.uiCompletedWaves = static_cast<int>(currentWaveIdx_) + 1;
            rules.uiSubwaveInWave = 0;
            if (currentWaveIdx_ + 1 < effectiveWaveLimit) {
                rules.uiCurrentWaveSubwaves = std::max(
                    1, static_cast<int>(level_.waves[currentWaveIdx_ + 1].subwaves.size()));
            }
            BattleEventBus::Instance().EmitSfx("snd_mouse_wave_attack", 0.85f);
            const bool isFinalWaveBanner =
                (level_.eliteWave > 0)
                    ? (rules.uiCompletedWaves == level_.eliteWave)
                    : (rules.uiCompletedWaves == static_cast<int>(effectiveWaveLimit));
            rules.pendingBanner.triggered = true;
            rules.pendingBanner.isEliteWave = isFinalWaveBanner;
            rules.pendingBanner.waveNumber = rules.uiCompletedWaves;
        }
    }

    const int baseLevelMax = (level_.maxWaveFrames > 0) ? level_.maxWaveFrames : 1500;
    const int baseLevelMin = (level_.minWaveFrames > 0) ? level_.minWaveFrames : 240;
    int summonedSubMax = baseLevelMax;
    int summonedSubMin = baseLevelMin;

    if (currentSubWaveIdx_ < wave.subwaves.size()) {
        const SubWaveConfig& sub = wave.subwaves[currentSubWaveIdx_];
        summonedSubMin = (sub.minWaveFrames > 0) ? sub.minWaveFrames : baseLevelMin;
        summonedSubMax = (sub.maxWaveFrames > 0) ? sub.maxWaveFrames : baseLevelMax;
        if (currentWaveIsBoss_) {
            if (sub.maxWaveFrames > 0 && sub.maxWaveFrames != baseLevelMax) {
                summonedSubMax = sub.maxWaveFrames;
            } else {
                summonedSubMax = 10 * kLogicHz; // 600 frames boss subwave cycle
            }
        } else if (rules.difficulty >= 3 && !rules.isTowerCake) {
            summonedSubMax = std::max(
                1, static_cast<int>(std::lround(static_cast<float>(summonedSubMax) * 0.5f)));
        }
        currentWaveMinFrames_ = summonedSubMin;
        currentWaveMaxFrames_ = summonedSubMax;

        if (!sub.spawns.empty()) {
            currentSubwaveTotalHp_ = 0.0f;
            const int rows = std::max(1, GetRows());
            std::vector<int> rowEnemyCount(static_cast<size_t>(rows), 0);
            std::vector<bool> rowsUsed(static_cast<size_t>(rows), false);

            auto isRowWater = [&](int r) -> bool {
                return r >= 0 && r < static_cast<int>(grid_.size()) &&
                       !grid_[static_cast<size_t>(r)].empty() &&
                       grid_[static_cast<size_t>(r)][0].terrain == TerrainType::Water;
            };
            auto enemyWantsWater = [&](const std::string& eid) -> bool {
                if (const EnemyDef* ed = FindEnemyDef(eid)) {
                    return ed->feature == TargetFeature::Water ||
                           ed->feature == TargetFeature::Underwater;
                }
                return false;
            };

            for (const auto& sp : sub.spawns) {
                if (sp.enemyId.empty()) {
                    continue;
                }
                // Deduplicate against wave.bossId / wave.boss2Id so BOSSes never double-spawn.
                if (wave.isBoss && !wave.bossId.empty() &&
                    (sp.isBoss || currentSubWaveIdx_ == 0) &&
                    (sp.enemyId == wave.bossId ||
                     (!wave.boss2Id.empty() && sp.enemyId == wave.boss2Id))) {
                    continue;
                }
                if (sp.isBoss) {
                    if (!rules.eliteUnlocked && level_.eliteWave > 0 &&
                        level_.eliteWave < static_cast<int>(level_.waves.size())) {
                        continue;
                    }
                    const int bRow = (sp.row >= 0 && sp.row < rows)
                                         ? sp.row
                                         : NextRandomInt(0, rows - 1);
                    const float bX = GridToWorld(10, bRow).x - 80.0f;
                    SpawnEnemy(sp.enemyId, bRow, bX, sp.hpMultiplier);
                    continue;
                }

                // Water/land row compatibility & unused-row priority + 107px X-stagger queueing
                // (obj_battle/Create_0.gml:268-367).
                const bool wantsWater = enemyWantsWater(sp.enemyId);
                int chosenRow = (sp.row >= 0 && sp.row < rows) ? sp.row : -1;
                if (chosenRow >= 0 && isRowWater(chosenRow) != wantsWater) {
                    chosenRow = -1;
                }
                if (chosenRow < 0) {
                    std::vector<int> unusedMatching;
                    std::vector<int> allMatching;
                    for (int r = 0; r < rows; ++r) {
                        if (isRowWater(r) == wantsWater) {
                            allMatching.push_back(r);
                            if (!rowsUsed[static_cast<size_t>(r)]) {
                                unusedMatching.push_back(r);
                            }
                        }
                    }
                    if (!unusedMatching.empty()) {
                        chosenRow = unusedMatching[static_cast<size_t>(
                            NextRandomInt(0, static_cast<int>(unusedMatching.size()) - 1))];
                    } else if (!allMatching.empty()) {
                        chosenRow = allMatching[static_cast<size_t>(
                            NextRandomInt(0, static_cast<int>(allMatching.size()) - 1))];
                    } else {
                        std::vector<int> unusedAny;
                        for (int r = 0; r < rows; ++r) {
                            if (!rowsUsed[static_cast<size_t>(r)]) {
                                unusedAny.push_back(r);
                            }
                        }
                        if (!unusedAny.empty()) {
                            chosenRow = unusedAny[static_cast<size_t>(
                                NextRandomInt(0, static_cast<int>(unusedAny.size()) - 1))];
                        } else {
                            chosenRow = NextRandomInt(0, rows - 1);
                        }
                    }
                }

                const int xOffset = rowEnemyCount[static_cast<size_t>(chosenRow)];
                rowsUsed[static_cast<size_t>(chosenRow)] = true;
                rowEnemyCount[static_cast<size_t>(chosenRow)]++;

                const int spawnCol = std::max(9, GetCols()) + xOffset;
                const float spawnX = GridToWorld(spawnCol, chosenRow).x + 30.0f;
                const EntityId eid = SpawnEnemy(sp.enemyId, chosenRow, spawnX, sp.hpMultiplier);
                if (!IsObstacleTargetEnemy(sp.enemyId)) {
                    if (const EnemyBase* e = FindEnemy(eid)) {
                        currentSubwaveTotalHp_ +=
                            e->maxHp + (UsesSplitHelmetHpPool(*e) ? std::max(0.0f, e->helmetMaxHp) : 0.0f);
                    }
                }
            }
        }
    }

    if (currentWaveIsBoss_) {
        ++currentSubWaveIdx_;
        if (currentSubWaveIdx_ >= wave.subwaves.size()) {
            currentSubWaveIdx_ = 0;
        }
        waveCountdown_ = summonedSubMax;
    } else {
        ++currentSubWaveIdx_;
        if (currentSubWaveIdx_ < wave.subwaves.size()) {
            waveCountdown_ = summonedSubMax;
        } else {
            ++currentWaveIdx_;
            currentSubWaveIdx_ = 0;
            rules.bossWaveLooping = false;
            if (currentWaveIdx_ < effectiveWaveLimit) {
                waveCountdown_ = summonedSubMax;
            } else {
                allWavesSpawned_ = true;
                waveCountdown_ = 0;
            }
        }
    }
}

void BattleWorld::StepEntities() {
    SpriteAnimSystem::ClearTransientProjectiles();

    // Capture sizes so entities spawned during a step start next frame (except
    // bullets fired this frame, which are stepped after cards/enemies below).
    for (size_t i = 0, n = cards_.size(); i < n; ++i) {
        if (cards_[i]->alive) {
            cards_[i]->OnStep(*this);
        }
    }
    for (size_t i = 0, n = enemies_.size(); i < n; ++i) {
        EnemyBase* e = enemies_[i].get();
        if (e != nullptr && e->alive) {
            const bool wasFrozenBefore = (e->isFrozen || e->frozenTimer > 0);
            e->OnStep(*this);
            SyncEnemyUnfreezeAfterStep(*e, wasFrozenBefore);
        }
    }

    g_activeStepMapObjects = &mapObjects_;
    for (size_t i = 0, n = bullets_.size(); i < n; ++i) {
        if (bullets_[i]->alive) {
            bullets_[i]->OnStep(*this);
        }
    }
    for (size_t i = 0, n = mapObjects_.size(); i < n; ++i) {
        if (mapObjects_[i]->alive) {
            mapObjects_[i]->OnStep(*this);
        }
    }
    g_activeStepMapObjects = nullptr;

    // Ensure any collidesObstacle Land bullet overlapping a raw Blocked cell (or a non-consuming
    // map object on a Blocked cell) is still terminated on this tick.
    for (const auto& up : bullets_) {
        BulletBase* b = up.get();
        if (b == nullptr || !b->alive || !b->collidesObstacle || b->targetType != TargetFeature::Land) {
            continue;
        }
        if (b->row < 0 || b->row >= GetRows()) {
            continue;
        }
        const GridCoord gc = WorldToGrid(b->x, GridToWorld(0, b->row).y);
        if (!gc.valid) {
            continue;
        }
        const GridCell* cell = GetCell(gc.col, b->row);
        if (cell != nullptr && cell->terrain == TerrainType::Blocked &&
            std::fabs(b->x - GridToWorld(gc.col, b->row).x) <= kObstacleHitRadius) {
            bool occupiedByShootableSubEntity = false;
            for (const auto& eu : enemies_) {
                const EnemyBase* e = eu.get();
                if (e != nullptr && e->alive && e->hp > 0.0f &&
                    e->gridCol == gc.col && e->gridRow == b->row) {
                    const std::string& id = e->enemyId;
                    if (id == "pharaoh_coffin" || id == "mario_pipeline" || id == "pharaoh_bandage" ||
                        id == "angelababy_diamond" || id == "beverage_skill_1_bullet" ||
                        id == "ice_giant_mouse_ice_spike" || id == "ice_giant_mouse_ice_barrier" ||
                        id == "snow_giant_mouse_grave") {
                        occupiedByShootableSubEntity = true;
                        break;
                    }
                }
            }
            if (!occupiedByShootableSubEntity) {
                b->alive = false;
            }
        }
    }
}

void BattleWorld::StepRowGuards() {
    if (rowGuards_.empty()) {
        return;
    }
    for (auto& g : rowGuards_) {
        if (!g.alive) {
            continue;
        }
        ++g.timer;

        if (g.state == RowGuardState::Idle) {
            for (const auto& e : enemies_) {
                if (!e->alive || e->hp <= 0.0f || e->gridRow != g.row) {
                    continue;
                }
                if (std::fabs(e->x - g.x) > kRowGuardTriggerRange) {
                    continue;
                }
                if (e->isBoss || IsRowGuardIgnored(e->enemyId) || IsRowGuardTargetIgnored(e->enemyId)) {
                    continue;
                }
                g.state = RowGuardState::Awake;
                g.timer = 0;
                g.attackTimer = 0;
                break;
            }
        }

        // Awake or Attack guards knock back and instantly defeat nearby enemies
        // that are not in ignore_list.
        if (g.state != RowGuardState::Idle) {
            for (const auto& e : enemies_) {
                if (!e->alive || e->hp <= 0.0f || e->gridRow != g.row) {
                    continue;
                }
                if (std::fabs(e->x - g.x) > kRowGuardTriggerRange) {
                    continue;
                }
                if (e->isBoss || IsRowGuardIgnored(e->enemyId)) {
                    continue;
                }
                const std::string fxSprite = e->spriteName.empty() ? "spr_normal_mouse" : e->spriteName;
                const int fxFrame = std::max(0, static_cast<int>(e->animIndex));
                const float fxX = e->x;
                const float fxY = e->y;
                const int fxRow = e->gridRow;
                const float kbVx = static_cast<float>(NextRandomInt(22, 25));
                const float kbVy = -static_cast<float>(NextRandomInt(22, 25));
                e->hp = 0.0f;
                e->alive = false;
                SpawnRowGuardKnockbackVisual(fxSprite, fxFrame, fxX, fxY + 34.0f, fxRow, kbVx, kbVy);
                BattleEventBus::Instance().EmitSfx("snd_hit3", 0.7f);
            }
        }

        if (g.state == RowGuardState::Awake) {
            ++g.attackTimer;
            if (g.attackTimer > 6 * (g.isCrab ? 6 : 4)) {
                g.state = RowGuardState::Attack;
                g.timer = 0;
            }
        }
        if (g.state == RowGuardState::Attack) {
            g.x += g.moveSpeed * g.dirX;
            if (g.x > 2200.0f || g.x < -200.0f) {
                g.alive = false;
            }
        }
    }
    rowGuards_.erase(std::remove_if(rowGuards_.begin(), rowGuards_.end(),
                                    [](const RowGuard& g) { return !g.alive; }),
                     rowGuards_.end());
}

void BattleWorld::CleanupDeadEntities() {
    for (size_t i = cards_.size(); i-- > 0;) {
        CardBase* c = cards_[i].get();
        if (!c->alive || c->hp <= 0.0f) {
            // Only real combat deaths count; self-destruct/shovel (alive=false,
            // hp>0) and invincible cards are excluded.
            if (c->hp <= 0.0f && !c->invincible) {
                ++cardLossCount_;
            }
            c->OnDestroy(*this);
            if (IsInsideGrid(c->gridCol, c->gridRow)) {
                GridCell* cell = GetCellMutable(c->gridCol, c->gridRow);
                for (int l = 0; l < 4; ++l) {
                    if (cell->cardLayers[l] == c->id) {
                        cell->cardLayers[l] = kInvalidEntityId;
                    }
                }
            }
            cards_.erase(cards_.begin() + static_cast<long>(i));
        }
    }
    for (size_t i = enemies_.size(); i-- > 0;) {
        EnemyBase* e = enemies_[i].get();
        if (!e->alive || e->hp <= 0.0f) {
            if (e->alive) {
                e->alive = false;
                e->OnDie(*this);
            }
            enemies_.erase(enemies_.begin() + static_cast<long>(i));
        }
    }
    bullets_.erase(std::remove_if(bullets_.begin(), bullets_.end(),
                                  [](const std::unique_ptr<BulletBase>& b) { return !b->alive; }),
                   bullets_.end());
    mapObjects_.erase(std::remove_if(mapObjects_.begin(), mapObjects_.end(),
                                     [](const std::unique_ptr<MapObjectBase>& m) {
                                         return !m->alive;
                                     }),
                      mapObjects_.end());
}

void BattleWorld::CheckWinLose() {
    if (outcome_ != BattleOutcome::InProgress) {
        return;
    }
    if (timeLimitFrames_ > 0 && static_cast<int>(battleTick_) >= timeLimitFrames_) {
        outcome_ = BattleOutcome::Defeat;
        return;
    }
    for (const auto& e : enemies_) {
        if (!e->alive || e->hp <= 0.0f || e->x >= kDefeatBoundary) {
            continue;
        }
        if (e->enemyId == "mouse_train_1") {
            continue;
        }
        bool guarded = false;
        if (!BypassesRowGuardDefeat(e->enemyId)) {
            for (const auto& g : rowGuards_) {
                if (g.alive && g.row == e->gridRow &&
                    std::fabs(e->x - g.x) <= kRowGuardTriggerRange) {
                    guarded = true;
                    break;
                }
            }
        }
        if (!guarded) {
            outcome_ = BattleOutcome::Defeat;
            return;
        }
    }
    if (allWavesSpawned_) {
        auto rit = g_sessionRules.find(this);
        if (rit != g_sessionRules.end() && rit->second.finalBossDefeated) {
            outcome_ = BattleOutcome::Victory;
            return;
        }
        bool hasLivingNonObstacle = false;
        for (const auto& e : enemies_) {
            if (e && e->alive && e->hp > 0.0f && !IsObstacleTargetEnemy(e->enemyId)) {
                hasLivingNonObstacle = true;
                break;
            }
        }
        if (!hasLivingNonObstacle) {
            outcome_ = BattleOutcome::Victory;
        }
    }
}

namespace SpriteAnimSystem {

void ConfigureBattleSessionRules(const BattleWorld& world, bool eliteUnlocked,
                                 int difficulty, bool isTowerCake) {
    BattleSessionRules& rules = g_sessionRules[&world];
    rules.eliteUnlocked = eliteUnlocked;
    rules.difficulty = ClampInt(difficulty, 0, 3);
    rules.isTowerCake = isTowerCake;
    rules.wasConfigured = true;
    rules.hasExplicitHpRatio = false;
    if (rules.levelTotalWaves <= 0) {
        rules.levelTotalWaves = std::max(1, world.GetTotalWaves());
    }
}

int GetEffectiveBattleTotalWaves(const BattleWorld& world) {
    auto it = g_sessionRules.find(&world);
    if (it == g_sessionRules.end()) {
        return std::max(1, world.GetTotalWaves());
    }
    const BattleSessionRules& rules = it->second;
    const int total = (rules.levelWaveCount > 0)
                          ? rules.levelWaveCount
                          : std::max(1, world.GetTotalWaves());
    if (!rules.eliteUnlocked && rules.levelEliteWave > 0 && rules.levelEliteWave < total) {
        return rules.levelEliteWave;
    }
    return std::max(1, total);
}

BattleWaveProgressInfo QueryBattleWaveProgress(const BattleWorld& world) {
    BattleWaveProgressInfo info{};
    const int effTotal = std::max(1, GetEffectiveBattleTotalWaves(world));
    auto it = g_sessionRules.find(&world);
    if (it == g_sessionRules.end()) {
        const int cur = std::clamp(world.GetCurrentWave(), 0, effTotal);
        info.displayWaveNumber = cur;
        info.completedWavesInSegment = cur;
        info.segmentTotalWaves = effTotal;
        info.segmentProgress =
            std::clamp(static_cast<float>(cur) / static_cast<float>(effTotal), 0.0f, 1.0f);
        return info;
    }

    const BattleSessionRules& rules = it->second;
    info.inBossStage = rules.bossWaveLooping;
    const bool hasTwoSegments =
        rules.eliteUnlocked && rules.levelEliteWave > 0 && rules.levelEliteWave < effTotal;
    const int eliteBoundary = hasTwoSegments ? rules.levelEliteWave : effTotal;
    info.inEliteStage = hasTwoSegments && rules.uiInEliteStage;

    const int totalSubs = std::max(1, rules.uiCurrentWaveSubwaves);
    int dispWave = std::clamp(rules.uiCompletedWaves, 0, effTotal);
    if (rules.uiCompletedWaves == effTotal - 1 && rules.uiSubwaveInWave >= totalSubs) {
        dispWave = effTotal;
    }
    info.displayWaveNumber = dispWave;

    if (!info.inEliteStage) {
        const int segWaves = std::max(1, eliteBoundary);
        const int doneInSeg = std::clamp(rules.uiCompletedWaves, 0, segWaves);
        const float subFrac =
            (doneInSeg < segWaves)
                ? (static_cast<float>(std::clamp(rules.uiSubwaveInWave, 0, totalSubs)) /
                   static_cast<float>(totalSubs))
                : 0.0f;
        info.segmentTotalWaves = segWaves;
        info.completedWavesInSegment = doneInSeg;
        info.segmentProgress =
            std::clamp((static_cast<float>(doneInSeg) + subFrac) / static_cast<float>(segWaves),
                       0.0f, 1.0f);
    } else {
        const int segWaves = std::max(1, effTotal - eliteBoundary);
        const int doneInSeg = std::clamp(rules.uiCompletedWaves - eliteBoundary, 0, segWaves);
        const float subFrac =
            (doneInSeg < segWaves)
                ? (static_cast<float>(std::clamp(rules.uiSubwaveInWave, 0, totalSubs)) /
                   static_cast<float>(totalSubs))
                : 0.0f;
        info.segmentTotalWaves = segWaves;
        info.completedWavesInSegment = doneInSeg;
        info.segmentProgress =
            std::clamp((static_cast<float>(doneInSeg) + subFrac) / static_cast<float>(segWaves),
                       0.0f, 1.0f);
    }
    return info;
}

bool DrainWaveBannerEvent(const BattleWorld& world, WaveBannerEvent& outEvent) {
    auto it = g_sessionRules.find(&world);
    if (it == g_sessionRules.end() || !it->second.pendingBanner.triggered) {
        outEvent = WaveBannerEvent{};
        return false;
    }
    outEvent = it->second.pendingBanner;
    it->second.pendingBanner = WaveBannerEvent{};
    return true;
}

bool IsFlameLanded(EntityId flameId) {
    auto it = g_flamePhysics.find(flameId);
    return it != g_flamePhysics.end() && it->second.isLanded;
}

float GetFlameAlpha(EntityId flameId) {
    auto it = g_flamePhysics.find(flameId);
    if (it == g_flamePhysics.end()) {
        return 1.0f;
    }
    return std::clamp(
        static_cast<float>(it->second.fadeTimer) / static_cast<float>(kFlameFadeDuration),
        0.0f, 1.0f);
}

bool ReplaceCardAtLayer(BattleWorld& world, int col, int row, CardLayer layer) {
    if (layer == CardLayer::Floating || !world.IsInsideGrid(col, row)) {
        return false;
    }
    g_shovelExactLayerOverride = static_cast<int>(layer);
    const bool removed = world.ShovelCell(col, row);
    g_shovelExactLayerOverride = -1;
    return removed;
}

std::string GetBattlePrevPlacedCardId(const BattleWorld& world) {
    auto it = g_sessionRules.find(&world);
    if (it == g_sessionRules.end()) {
        return {};
    }
    return it->second.prevPlacedCardId;
}

} // namespace SpriteAnimSystem

// --- Rendering -------------------------------------------------------------

void BattleWorld::Draw(IRenderBackend& renderer) const {
    renderer.BeginFrame(0.09f, 0.11f, 0.14f, 1.0f);

    // Board cells.
    for (int r = 0; r < level_.mapRows; ++r) {
        for (int c = 0; c < level_.mapCols; ++c) {
            const GridCell& cell = grid_[r][c];
            const WorldPos p = GridToWorld(c, r);
            SpriteDrawCmd cmd;
            cmd.x = p.x;
            cmd.y = p.y;
            cmd.w = kGridCellSizeX;
            cmd.h = kGridCellSizeY;
            cmd.originX = 0.5f;
            cmd.originY = 0.5f;
            cmd.depth = 100.0f;
            cmd.color = (cell.terrain == TerrainType::Water)
                            ? ColorRGBA::FromU32(0x3A6FB0FFu)
                            : ColorRGBA::FromU32(0x4C7A3FFFu);
            renderer.Submit(cmd);
        }
    }

    for (const auto& m : mapObjects_) {
        if (m->alive) {
            m->OnDraw(renderer);
        }
    }
    for (const auto& c : cards_) {
        if (c->alive) {
            c->OnDraw(renderer);
        }
    }
    for (const auto& e : enemies_) {
        if (e->alive) {
            e->OnDraw(renderer);
        }
    }
    for (const auto& b : bullets_) {
        if (b->alive) {
            b->OnDraw(renderer);
        }
    }
    for (const auto& f : flames_) {
        if (f.collected) {
            continue;
        }
        SpriteDrawCmd cmd;
        cmd.x = f.x;
        cmd.y = f.y;
        cmd.w = 40.0f;
        cmd.h = 40.0f;
        cmd.originX = 0.5f;
        cmd.originY = 0.5f;
        cmd.depth = -1300.0f;
        cmd.color = ColorRGBA::FromU32(0xFFB13DFFu);
        renderer.Submit(cmd);
    }

    renderer.EndFrame();
}

} // namespace fvm