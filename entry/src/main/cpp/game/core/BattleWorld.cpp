#include "game/core/BattleWorld.h"

#include "game/core/BattleEventBus.h"
#include "game/core/BehaviorRegistry.h"

#include <algorithm>
#include <cmath>
#include <cstring>

// Phase 2 frozen battle simulation. Runs identically on HarmonyOS and the macOS
// headless test host. Built with -fno-exceptions (exception-free).
// Grid constants and coordinate math are 1:1 with FVM-Reborn obj_battle.

namespace fvm {

// Defined in EntityBase.cpp so builds without SnowCards.cpp link cleanly.
void ClearAllSeaSaltShields();

namespace {

constexpr int kSkyFlameInterval = 12 * 60; // natural daytime flame every 12s
constexpr float kSkyFlameFallSpeed = 2.0f;
constexpr float kDefeatBoundary = kGridOffsetX - 150.0f; // 545.0f
constexpr float kRowGuardTriggerRange = 120.0f;

// Exact obj_cat/Create_0.gml ignore_list (57 entries).
const char* const kRowGuardIgnoreList[] = {
    "mario_mouse", "mario_pipeline", "arno", "pharaoh_coffin", "temple_pharaoh", "ice_residue", "rumble", "abyss_pharaoh",
    "pink_paul", "paul_tentacle", "blonde_mary", "pete", "pete_claw", "pete_spike", "barrier", "hells_messenger", "messenger_mace", "messenger_poop",
    "needle_baron", "fog_julie", "lieutenant_buzz", "irritable_jack", "hot_vajra", "hot_vajra_spike", "huang_xiaoming",
    "angelababy", "angelababy_diamond", "mouse_train_1", "captain_america_mouse", "captain_rainbow", "iron_man_mouse", "mouse_train_2",
    "iron_man", "spider_man_mouse", "hulk_mouse", "mouse_train_3", "mermaid_mary", "mermaid_wave", "machine_shark_1",
    "lobster_knight", "electric_jellyfish", "jellyfish_bullet", "war_god", "war_god_duck", "war_god_wood", "hercules",
    "thor", "travel_record", "beverage_machine", "face_cookie", "witch_shaman_mouse", "hermit_crab_mouse", "medusa",
    "tribal_chief_mouse", "awaken_medusa", "ufo_mouse", "anubis_mouse",
    "olaf_mouse", "ice_giant_mouse", "elsa_mouse", "ice_giant_mouse_ice_spike"
};

// Exact obj_cat/Create_0.gml target_ignore (10 entries).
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

bool BypassesRowGuardDefeat(const std::string& id) {
    return id == "hercules" || id == "thor" || id == "war_god";
}

int ClampInt(int v, int lo, int hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

} // namespace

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
    ClearAllSeaSaltShields();
    nextEntityId_ = 1;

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
            return false;
        }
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
    if (def == nullptr || !CanPlaceCard(cardId, col, row, shape)) {
        return kInvalidEntityId;
    }
    const CardShapeStats& st = def->GetShape(shape);
    GridCell* cell = GetCellMutable(col, row);

    // Upgrade cards replace the matching target card on the same layer silently
    // (no card-loss increment; other layers such as Base/Overlay remain intact).
    if (st.featureType == "upgrade" && st.targetCard != "none") {
        for (int l = 0; l < 4; ++l) {
            const EntityId oldId = cell->cardLayers[l];
            if (oldId == kInvalidEntityId) {
                continue;
            }
            CardBase* old = FindCard(oldId);
            if (old == nullptr || !old->alive || old->hp <= 0.0f || old->cardId != st.targetCard) {
                continue;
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
    card->layer = def->layer;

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
    // Placement is allowed even while paused (FVM-Reborn v3.1.0).
    const EntityId id = SpawnCardDirect(slot.cardId, col, row, slot.shape, slot.star, slot.skill);
    if (id == kInvalidEntityId) {
        return kInvalidEntityId;
    }
    flame_ -= cost;
    slot.cooldownRemaining = (slot.maxCooldown > 0) ? slot.maxCooldown : st.cooldown[s];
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
    // Peel from the topmost layer down; remove the first shovelable card.
    for (int layer = 3; layer >= 0; --layer) {
        const EntityId id = cell->cardLayers[layer];
        if (id == kInvalidEntityId) {
            continue;
        }
        CardBase* card = FindCard(id);
        if (card == nullptr || !card->canShovelRemove) {
            continue;
        }
        card->alive = false;
        card->OnDestroy(*this);
        cell->cardLayers[layer] = kInvalidEntityId;
        for (size_t i = 0; i < cards_.size(); ++i) {
            if (cards_[i]->id == id) {
                cards_.erase(cards_.begin() + static_cast<long>(i));
                break;
            }
        }
        return true;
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
    std::unique_ptr<EnemyBase> enemy = BehaviorRegistry::Instance().CreateEnemy(enemyId);
    enemy->id = AllocId();
    enemy->enemyId = enemyId;
    enemy->gridRow = row;
    if (def != nullptr) {
        enemy->name = def->name;
        enemy->hp = def->hp * hpMultiplier;
        enemy->maxHp = def->hp * hpMultiplier;
        enemy->shieldHp = def->shield;
        enemy->shieldMaxHp = def->shield;
        enemy->moveSpeed = def->speed;
        enemy->atk = def->atk;
        enemy->atkCycle = def->cycle;
        enemy->attackRange = def->range;
        enemy->ashProof = def->ashProof;
        enemy->feature = def->feature;
        enemy->spriteName = def->spriteName;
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
    f.targetY = targetY;
    f.value = value;
    f.lifeTimer = 600;
    f.collected = false;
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
    // Overlay(2) -> Main(1) -> Base(0); Floating (coffee) layer is never eaten.
    for (int layer = static_cast<int>(CardLayer::Overlay); layer >= 0; --layer) {
        const EntityId id = cell->cardLayers[layer];
        if (id == kInvalidEntityId) {
            continue;
        }
        CardBase* c = FindCard(id);
        if (c != nullptr && c->alive && c->hp > 0.0f && c->layer != CardLayer::Floating) {
            return c;
        }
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
        if (!includeAir && e->feature == TargetFeature::Air) {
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

    StepSkyFlames();
    StepWaveSpawner();
    StepEntities();
    StepRowGuards();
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
            const float minX = kGridOffsetX;
            const float maxX = kGridOffsetX + GetCols() * kGridCellSizeX;
            const float t = static_cast<float>(NextRandomU32() % 10000u) / 10000.0f;
            const float fx = minX + t * (maxX - minX);
            const int row = NextRandomInt(0, GetRows() - 1);
            SpawnFlame(fx, -40.0f, GridToWorld(0, row).y, 25);
        }
    }
    for (auto& f : flames_) {
        if (f.collected) {
            continue;
        }
        if (f.y < f.targetY) {
            f.y = std::min(f.y + kSkyFlameFallSpeed, f.targetY);
        }
        --f.lifeTimer;
    }
    flames_.erase(std::remove_if(flames_.begin(), flames_.end(),
                                 [](const DroppedFlame& f) {
                                     return f.collected || f.lifeTimer <= 0;
                                 }),
                  flames_.end());
}

void BattleWorld::StepWaveSpawner() {
    if (allWavesSpawned_) {
        return;
    }
    if (level_.waves.empty()) {
        allWavesSpawned_ = true;
        return;
    }

    // hp_ratio early wave trigger: once the living non-boss enemies of the
    // current subwave fall to hpRatio_ of its total HP, shorten the wave timer.
    if (!currentWaveIsBoss_ && currentSubwaveTotalHp_ > 0.0f) {
        float livingHp = 0.0f;
        for (const auto& e : enemies_) {
            if (!e->alive || e->hp <= 0.0f || e->isBoss || e->enemyId == "obstacle") {
                continue;
            }
            livingHp += e->hp;
        }
        if (livingHp <= hpRatio_ * currentSubwaveTotalHp_ &&
            currentWaveMaxFrames_ > currentWaveMinFrames_ &&
            waveCountdown_ < (currentWaveMaxFrames_ - currentWaveMinFrames_) &&
            waveCountdown_ > 30) {
            waveCountdown_ = 30;
        }
    }

    if (waveCountdown_ > 0) {
        --waveCountdown_;
        return;
    }

    const WaveConfig& wave = level_.waves[currentWaveIdx_];
    currentWave_ = static_cast<int>(currentWaveIdx_) + 1;

    if (currentSubWaveIdx_ < wave.subwaves.size()) {
        const SubWaveConfig& sub = wave.subwaves[currentSubWaveIdx_];
        if (!sub.spawns.empty()) {
            currentSubwaveTotalHp_ = 0.0f;
            for (const auto& sp : sub.spawns) {
                int row = sp.row;
                if (row < 0 || row >= GetRows()) {
                    row = NextRandomInt(0, GetRows() - 1);
                }
                const EntityId eid = SpawnEnemy(sp.enemyId, row, -1.0f, sp.hpMultiplier);
                if (sp.enemyId != "obstacle") {
                    if (const EnemyBase* e = FindEnemy(eid)) {
                        currentSubwaveTotalHp_ += e->maxHp;
                    }
                }
            }
            currentWaveMinFrames_ = sub.minWaveFrames;
            currentWaveMaxFrames_ = sub.maxWaveFrames;
            currentWaveIsBoss_ = wave.isBoss;
        }
        ++currentSubWaveIdx_;
    }

    if (currentSubWaveIdx_ < wave.subwaves.size()) {
        waveCountdown_ = wave.subwaves[currentSubWaveIdx_].delayFrames;
    } else {
        ++currentWaveIdx_;
        currentSubWaveIdx_ = 0;
        if (currentWaveIdx_ < level_.waves.size()) {
            const WaveConfig& next = level_.waves[currentWaveIdx_];
            waveCountdown_ = next.subwaves.empty() ? kLogicHz : next.subwaves[0].delayFrames;
        } else {
            allWavesSpawned_ = true;
        }
    }
}

void BattleWorld::StepEntities() {
    // Capture sizes so entities spawned during a step start next frame (except
    // bullets fired this frame, which are stepped after cards/enemies below).
    for (size_t i = 0, n = cards_.size(); i < n; ++i) {
        if (cards_[i]->alive) {
            cards_[i]->OnStep(*this);
        }
    }
    for (size_t i = 0, n = enemies_.size(); i < n; ++i) {
        if (enemies_[i]->alive) {
            enemies_[i]->OnStep(*this);
        }
    }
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
                if (IsRowGuardIgnored(e->enemyId) || IsRowGuardTargetIgnored(e->enemyId)) {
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
                if (IsRowGuardIgnored(e->enemyId)) {
                    continue;
                }
                const std::string fxSprite = e->spriteName.empty() ? "spr_normal_mouse" : e->spriteName;
                const float fxX = e->x;
                const float fxY = e->y;
                e->hp = 0.0f;
                e->alive = false;
                BattleEventBus::Instance().EmitVfx(fxSprite, fxX, fxY, 1.6f, 18);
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
    if (allWavesSpawned_ && enemies_.empty()) {
        outcome_ = BattleOutcome::Victory;
    }
}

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