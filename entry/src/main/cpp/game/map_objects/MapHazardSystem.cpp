#include "game/map_objects/MapHazardSystem.h"

#include "game/core/BattleEventBus.h"
#include "game/core/BehaviorRegistry.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace fvm {

namespace {

// Cells requested through world.SpawnMapObject("fog", col, row), consumed by StepFog.
std::vector<std::pair<int, int>> g_pendingDynamicFog;

// Cells requested through world.SpawnMapObject("snowstorm", col, row), consumed by StepSnow.
std::vector<std::pair<int, int>> g_pendingDynamicSnowstorms;

// Accumulated siphoned flame per FaceCookieTotem ((col << 8) | row), breeds at >= 500.
std::unordered_map<int, int> g_faceCookieSiphonedFlame;

// Active snail_mouse_mucus ground decals rendered at 1.8x scale by MapHazardSystem::Render
// (cleaned automatically via ~SnailMucusMapObject RAII destructor and ResetForLevel).
struct ActiveMucusVisual {
    uint64_t token = 0;
    const BattleWorld* world = nullptr;
    int col = 0;
    int row = 0;
    float x = 0.0f;
    float y = 0.0f;
    int frame = 0;
    float alpha = 1.0f;
    bool boostActive = true;
};
uint64_t g_nextMucusVisualToken = 1;
std::vector<ActiveMucusVisual> g_activeMucusVisuals;

struct ActiveLavaObjectEntry {
    uint64_t token = 0;
    const BattleWorld* world = nullptr;
    int col = 0;
    int row = 0;
};
uint64_t g_nextLavaObjToken = 1;
std::vector<ActiveLavaObjectEntry> g_activeLavaObjects;

// Per-world surface 2x moveSpeedModify tracker (obj_enemy_parent/Step_2.gml:43-60:
// enemies on obj_lava or obj_mucus receive 2x moveSpeedModify and revert cleanly on exit,
// composing multiplicatively without clobbering Witch Shaman 2.2x / Awaken Medusa 1.5x buffs).
struct WorldSurfaceSpeedState {
    uint64_t lastTick = UINT64_MAX;
    std::unordered_set<EntityId> boostedIds;
    std::vector<std::pair<int, int>> lavaCells;
    std::vector<std::pair<int, int>> mucusCells;
};
std::unordered_map<const BattleWorld*, WorldSurfaceSpeedState> g_surfaceSpeedStates;

bool ContainsCellCoord(const std::vector<std::pair<int, int>>& cells, int col, int row) {
    for (const auto& kv : cells) {
        if (kv.first == col && kv.second == row) {
            return true;
        }
    }
    return false;
}

WorldSurfaceSpeedState& PrepareSurfaceSpeedTick(const BattleWorld& world) {
    WorldSurfaceSpeedState& st = g_surfaceSpeedStates[&world];
    const uint64_t now = world.GetBattleTick();
    if (st.lastTick != UINT64_MAX && now < st.lastTick) {
        st.boostedIds.clear();
        st.lavaCells.clear();
        st.mucusCells.clear();
    }
    if (st.lastTick != now) {
        st.lavaCells.clear();
        st.mucusCells.clear();
        st.lastTick = now;
    }
    return st;
}

void RecordActiveLavaBoostCell(const BattleWorld& world, int col, int row) {
    WorldSurfaceSpeedState& st = PrepareSurfaceSpeedTick(world);
    if (!ContainsCellCoord(st.lavaCells, col, row)) {
        st.lavaCells.emplace_back(col, row);
    }
}

void RecordActiveMucusBoostCell(const BattleWorld& world, int col, int row) {
    WorldSurfaceSpeedState& st = PrepareSurfaceSpeedTick(world);
    if (!ContainsCellCoord(st.mucusCells, col, row)) {
        st.mucusCells.emplace_back(col, row);
    }
}

void SyncWorldSurfaceSpeedBoosts(BattleWorld& world) {
    WorldSurfaceSpeedState& st = PrepareSurfaceSpeedTick(world);
    std::unordered_set<EntityId> seenAlive;
    seenAlive.reserve(world.GetEnemies().size());

    for (const auto& up : world.GetEnemies()) {
        EnemyBase* e = up.get();
        if (e == nullptr || !e->alive || e->hp <= 0.0f) {
            continue;
        }
        seenAlive.insert(e->id);

        const int er = (e->gridRow >= 0 && e->gridRow < world.GetRows())
                           ? e->gridRow
                           : world.WorldToGrid(e->x, e->y).row;
        const float rowCenterY = (er >= 0 && er < world.GetRows())
                                     ? world.GridToWorld(0, er).y
                                     : e->y;
        const GridCoord xgc = world.WorldToGrid(e->x, rowCenterY);
        const int ec = xgc.valid ? xgc.col : e->gridCol;

        bool onLava = false;
        bool onMucus = false;
        if (world.IsInsideGrid(ec, er)) {
            const GridCell* cell = world.GetCell(ec, er);
            onLava = (cell != nullptr && cell->terrain == TerrainType::Lava) ||
                     ContainsCellCoord(st.lavaCells, ec, er);
            if (!onLava) {
                for (const auto& lv : g_activeLavaObjects) {
                    if (lv.world == &world && lv.col == ec && lv.row == er) {
                        onLava = true;
                        break;
                    }
                }
            }
            onMucus = ContainsCellCoord(st.mucusCells, ec, er);
            if (!onMucus) {
                for (const auto& mv : g_activeMucusVisuals) {
                    if (mv.world == &world && mv.boostActive && mv.col == ec && mv.row == er) {
                        onMucus = true;
                        break;
                    }
                }
            }
        }

        // Upstream obj_enemy_parent/Step_2.gml:43-60:
        // - obj_lava boosts non-underground enemies by 2x
        // - obj_mucus boosts ground (non-Air, non-Underground) enemies by 2x
        const bool lavaEligible = onLava && (e->feature != TargetFeature::Underground);
        const bool mucusEligible = onMucus &&
                                   (e->feature != TargetFeature::Air) &&
                                   (e->feature != TargetFeature::Underground);
        const bool wantBoost = lavaEligible || mucusEligible;
        const bool hasBoost = (st.boostedIds.find(e->id) != st.boostedIds.end());

        if (wantBoost && !hasBoost) {
            e->moveSpeedModify *= 2.0f;
            st.boostedIds.insert(e->id);
        } else if (!wantBoost && hasBoost) {
            if (e->moveSpeedModify >= 1.95f) {
                e->moveSpeedModify *= 0.5f;
            }
            if (std::fabs(e->moveSpeedModify - 1.0f) < 0.02f) {
                e->moveSpeedModify = 1.0f;
            }
            st.boostedIds.erase(e->id);
        }
    }

    for (auto it = st.boostedIds.begin(); it != st.boostedIds.end();) {
        if (seenAlive.find(*it) == seenAlive.end()) {
            it = st.boostedIds.erase(it);
        } else {
            ++it;
        }
    }
}

constexpr int kSnowstormSpriteFrames = 30;
constexpr int kSnowstormAnimDelay = 5;

WorldPos CellCenterWorld(int col, int row) {
    WorldPos p;
    p.x = kGridOffsetX + static_cast<float>(col) * kGridCellSizeX + kGridCellSizeX * 0.5f;
    p.y = kGridOffsetY + static_cast<float>(row) * kGridCellSizeY + kGridCellSizeY * 0.5f;
    return p;
}

bool IsLavaImmuneCardId(const std::string& id) {
    return id == "cotton_candy" || id == "wooden_plate" || id == "lily_pad" ||
           id == "lotus_plate" || id == "brazier" || id == "brazier_taurus" ||
           id == "soda_bubble" || id == "wooden_cork" || id == "ventilation_fan" ||
           id == "small_fire" || id == "large_fire" || id == "pizza_oven" ||
           id == "mini_pizza_oven";
}

bool CellHasLavaProtector(const BattleWorld& world, int col, int row) {
    for (const auto& c : world.GetCards()) {
        if (!c || !c->alive || c->hp <= 0.0f) continue;
        if (c->gridCol != col || c->gridRow != row) continue;
        if (c->cardId == "cotton_candy" || c->layer == CardLayer::Base ||
            c->cardId == "wooden_plate" || c->cardId == "lily_pad" || c->cardId == "lotus_plate") {
            return true;
        }
    }
    return false;
}

bool IsUnderseaNativeCard(const BattleWorld& world, const CardBase& card) {
    if (card.invincible || card.layer == CardLayer::Floating) return true;
    const std::string& id = card.cardId;
    if (id == "soda_bubble" || id == "coal_starfish" || id == "curry_lobster_cannon" ||
        id == "takoyaki" || id == "horseshoe_crab_bread" || id == "water_tea_cup" ||
        id == "seagrass" || id == "kelp" || id == "aquarius_elve" ||
        id == "double_water_pipe" || id == "iron_fishbone" || id == "fishbone" ||
        id == "wooden_plate" || id == "lily_pad" || id == "lotus_plate" ||
        id == "wooden_cork" || id == "ventilation_fan") {
        return true;
    }
    const CardDef* def = world.FindCardDef(id);
    return def != nullptr && def->featureType == "water";
}

bool CellHasSodaBubbleProtection(const BattleWorld& world, int col, int row) {
    for (const auto& c : world.GetCards()) {
        if (!c || !c->alive || c->hp <= 0.0f) continue;
        if (c->cardId != "soda_bubble") continue;
        // Same-cell protection + 3x3 oxygen aura so Main-layer soda_bubble shields neighbors.
        if (std::abs(c->gridCol - col) <= 1 && std::abs(c->gridRow - row) <= 1) {
            return true;
        }
    }
    return false;
}

bool IsHeavyOrBossEnemy(const EnemyBase& e) {
    if (e.isBoss || e.giantType) return true;
    const std::string& id = e.enemyId;
    return id == "bat_mouse" || id == "baron_bats" || id == "face_cookie" ||
           id == "aircraft_carrier" || id == "machine_bomb_mouse" ||
           id == "undersea_submarine_1" || id == "undersea_submarine_2" ||
           id == "suv_mouse" || id == "trojan_horse" || id == "olaf_mouse" ||
           id == "ice_giant_mouse" || id == "elsa_mouse" ||
           id == "ice_giant_mouse_ice_spike";
}

void StepLavaCellLogic(BattleWorld& world, int col, int row, int tickTimer, bool& outHasBurnTarget) {
    outHasBurnTarget = false;
    RecordActiveLavaBoostCell(world, col, row);
    const bool cellProtected = CellHasLavaProtector(world, col, row);

    EntityId scorchTargetId = kInvalidEntityId;
    int bestPriority = 99;
    for (const auto& up : world.GetCards()) {
        const CardBase* c = up.get();
        if (!c || !c->alive || c->hp <= 0.0f) continue;
        if (c->gridCol != col || c->gridRow != row) continue;
        outHasBurnTarget = true;
        if (cellProtected || c->invincible || c->layer == CardLayer::Floating ||
            IsLavaImmuneCardId(c->cardId)) {
            continue;
        }
        if (c->cardId == "player" && c->hp <= 10.0f) {
            continue;
        }
        const int prio = (c->layer == CardLayer::Base) ? 0
                       : (c->layer == CardLayer::Overlay) ? 1
                       : (c->layer == CardLayer::Main) ? 2 : 3;
        if (prio < bestPriority) {
            bestPriority = prio;
            scorchTargetId = c->id;
        }
    }

    std::vector<EntityId> fireHitEnemies;
    for (const auto& up : world.GetEnemies()) {
        EnemyBase* e = up.get();
        if (!e || !e->alive || e->hp <= 0.0f) continue;
        if (e->gridRow != row || e->gridCol != col) continue;
        if (e->feature == TargetFeature::Air || e->feature == TargetFeature::Underground) continue;
        outHasBurnTarget = true;
        e->iceTimer = 0;
        e->frozenTimer = 0;
        e->isSlowdown = false;
        e->isFrozen = false;
        if (tickTimer > 0 && (tickTimer % 60) == 0) {
            fireHitEnemies.push_back(e->id);
        }
    }
    for (EntityId eid : fireHitEnemies) {
        if (EnemyBase* e = world.FindEnemy(eid)) {
            e->OnTakeDamage(world, 10.0f, DamageType::Fire);
        }
    }

    if (scorchTargetId != kInvalidEntityId && tickTimer > 0 && (tickTimer % 60) == 0) {
        if (CardBase* scorchTarget = world.FindCard(scorchTargetId)) {
            scorchTarget->OnDamaged(world, 10.0f);
            const WorldPos wp = world.GridToWorld(col, row);
            BattleEventBus::Instance().EmitVfx("spr_lava_burn_effect", wp.x, wp.y + 15.0f, 1.8f, 40);
        }
    }
}

void StepWindTunnelLogic(
    BattleWorld& world,
    int row,
    float tunnelX,
    int& timer,
    int& state,
    std::vector<EntityId>& gustedEnemies,
    std::vector<int>& gustFramesLeft
) {
    ++timer;
    if (state == 0) {
        if (timer >= 8 * 60) {
            timer = 0;
            state = 1;
            gustedEnemies.clear();
            gustFramesLeft.clear();
        }
    } else {
        // Active slipstream gust (50 frames)
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f) continue;
            if (e->gridRow != row || IsHeavyOrBossEnemy(*e)) continue;
            if (e->feature == TargetFeature::Air || e->feature == TargetFeature::Underground) continue;
            if (e->x < tunnelX - 60.0f || e->x > tunnelX + 165.0f) continue;
            if (std::find(gustedEnemies.begin(), gustedEnemies.end(), e->id) != gustedEnemies.end()) {
                continue;
            }
            const int pushFrames = (e->x > tunnelX + 20.0f) ? 38 : 30;
            gustedEnemies.push_back(e->id);
            gustFramesLeft.push_back(pushFrames);
            e->stunTimer = std::max(e->stunTimer, pushFrames);
        }
        if (timer >= 50) {
            timer = 0;
            state = 0;
        }
    }

    for (size_t i = gustedEnemies.size(); i-- > 0;) {
        EnemyBase* e = world.FindEnemy(gustedEnemies[i]);
        if (e == nullptr || !e->alive || e->hp <= 0.0f || gustFramesLeft[i] <= 0) {
            gustedEnemies.erase(gustedEnemies.begin() + static_cast<long>(i));
            gustFramesLeft.erase(gustFramesLeft.begin() + static_cast<long>(i));
            continue;
        }
        const float boost = std::max(0.0f, 8.0f - e->moveSpeed);
        e->x -= boost;
        --gustFramesLeft[i];
    }
}

std::string PickAvailableSurpriseMouse(const BattleWorld& world, int variant) {
    static const char* kCandidates[3] = {"normal_mouse", "football_fan_mouse", "iron_pan_mouse"};
    const char* pick = kCandidates[std::clamp(variant, 0, 2)];
    if (world.FindEnemyDef(pick) != nullptr || BehaviorRegistry::Instance().HasEnemy(pick)) {
        return pick;
    }
    if (world.FindEnemyDef("normal_mouse") != nullptr ||
        BehaviorRegistry::Instance().HasEnemy("normal_mouse")) {
        return "normal_mouse";
    }
    return pick;
}

std::string NormalizeLevelStem(const std::string& raw) {
    if (raw.empty()) return "";
    std::string s = raw;
    const size_t slash = s.find_last_of("/\\");
    if (slash != std::string::npos) {
        s = s.substr(slash + 1);
    }
    if (s.size() > 5 && s.substr(s.size() - 5) == ".json") {
        s.resize(s.size() - 5);
    }
    for (char& ch : s) {
        if (ch >= 'A' && ch <= 'Z') {
            ch = static_cast<char>(ch - 'A' + 'a');
        } else if (ch == '-') {
            ch = '_';
        }
    }
    if (s.rfind("tower_", 0) == 0 && s.rfind("tower_cake_", 0) != 0) {
        s = "tower_cake_" + s.substr(6);
    }
    if (s.size() > 5 && s.substr(s.size() - 5) == "_hard") {
        s.resize(s.size() - 5);
    }
    return s;
}

void RemoveCardImmediately(BattleWorld& world, CardBase* card) {
    if (!card || !card->alive) return;
    const int col = card->gridCol;
    const int row = card->gridRow;
    if (card->canShovelRemove && world.IsInsideGrid(col, row)) {
        const GridCell* cell = world.GetCell(col, row);
        if (cell != nullptr) {
            bool isTopmost = true;
            const int myLayer = static_cast<int>(card->layer);
            for (int l = 3; l > myLayer; --l) {
                if (cell->cardLayers[static_cast<size_t>(l)] != kInvalidEntityId) {
                    isTopmost = false;
                    break;
                }
            }
            if (isTopmost && world.ShovelCell(col, row)) {
                return;
            }
        }
    }
    card->hp = 0.0f;
    card->alive = false;
    if (world.IsInsideGrid(col, row)) {
        GridCell* mcell = world.GetCellMutable(col, row);
        if (mcell != nullptr) {
            for (int l = 0; l < 4; ++l) {
                if (mcell->cardLayers[static_cast<size_t>(l)] == card->id) {
                    mcell->cardLayers[static_cast<size_t>(l)] = kInvalidEntityId;
                }
            }
        }
    }
}

// ============================================================================
// Concrete MapObjectBase behaviors registered into BehaviorRegistry
// ============================================================================

class LavaMapObject : public MapObjectBase {
public:
    ~LavaMapObject() override {
        if (lavaToken_ != 0) {
            g_activeLavaObjects.erase(
                std::remove_if(g_activeLavaObjects.begin(), g_activeLavaObjects.end(),
                               [tok = lavaToken_](const ActiveLavaObjectEntry& e) {
                                   return e.token == tok;
                               }),
                g_activeLavaObjects.end());
            lavaToken_ = 0;
        }
    }

    void OnCreate(BattleWorld& world) override {
        depth = 232.0f - static_cast<float>(gridRow) * 20.0f;
        if (GridCell* cell = world.GetCellMutable(gridCol, gridRow)) {
            if (cell->terrain == TerrainType::Normal) {
                cell->terrain = TerrainType::Lava;
            }
        }
        lavaToken_ = g_nextLavaObjToken++;
        g_activeLavaObjects.push_back({lavaToken_, &world, gridCol, gridRow});
        RecordActiveLavaBoostCell(world, gridCol, gridRow);
        SyncWorldSurfaceSpeedBoosts(world);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) return;
        ++timer_;
        StepLavaCellLogic(world, gridCol, gridRow, timer_, burning_);
        SyncWorldSurfaceSpeedBoosts(world);
    }

    void OnDraw(IRenderBackend& renderer) const override {
        SpriteDrawCmd cmd{};
        cmd.x = x;
        cmd.y = y;
        cmd.w = kGridCellSizeX - 8.0f;
        cmd.h = kGridCellSizeY - 8.0f;
        cmd.originX = 0.5f;
        cmd.originY = 0.5f;
        cmd.depth = depth;
        cmd.color = burning_ ? ColorRGBA{1.0f, 0.42f, 0.08f, 0.72f}
                             : ColorRGBA{0.92f, 0.30f, 0.05f, 0.48f};
        renderer.Submit(cmd);
    }

private:
    uint64_t lavaToken_ = 0;
    int timer_ = 0;
    bool burning_ = false;
};

class ObstacleMapObject : public MapObjectBase {
public:
    void OnCreate(BattleWorld& world) override {
        depth = 198.0f - static_cast<float>(gridRow) * 20.0f;
        if (GridCell* cell = world.GetCellMutable(gridCol, gridRow)) {
            savedTerrain_ = cell->terrain;
            claimed_ = true;
            cell->terrain = TerrainType::Blocked;
        }
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused() || !alive) return;
        // Bullets explicitly marked collidesObstacle can chip destructible camp crates.
        for (const auto& up : world.GetBullets()) {
            BulletBase* b = up.get();
            if (!b || !b->alive || !b->collidesObstacle) continue;
            if (b->row == gridRow && std::fabs(b->x - x) <= 46.0f) {
                hp_ -= b->damage;
                b->alive = false;
                if (hp_ <= 0.0f) {
                    ReleaseCell(world);
                    alive = false;
                    BattleEventBus::Instance().EmitVfx("spr_place_effect", x, y, 1.8f, 20);
                    return;
                }
            }
        }
    }

    void OnDraw(IRenderBackend& renderer) const override {
        SpriteDrawCmd cmd{};
        cmd.x = x;
        cmd.y = y;
        cmd.w = kGridCellSizeX * 0.76f;
        cmd.h = kGridCellSizeY * 0.72f;
        cmd.originX = 0.5f;
        cmd.originY = 0.5f;
        cmd.depth = depth;
        cmd.color = ColorRGBA{0.46f, 0.34f, 0.22f, 0.85f};
        renderer.Submit(cmd);
    }

private:
    void ReleaseCell(BattleWorld& world) {
        if (claimed_) {
            if (GridCell* cell = world.GetCellMutable(gridCol, gridRow)) {
                if (cell->terrain == TerrainType::Blocked) {
                    cell->terrain = savedTerrain_;
                }
            }
            claimed_ = false;
        }
    }

    float hp_ = 450.0f;
    TerrainType savedTerrain_ = TerrainType::Normal;
    bool claimed_ = false;
};

class WindTunnelMapObject : public MapObjectBase {
public:
    void OnCreate(BattleWorld& /*world*/) override {
        depth = 225.0f - static_cast<float>(gridRow) * 20.0f;
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) return;
        StepWindTunnelLogic(world, gridRow, x, timer_, state_, gusted_, leftFrames_);
    }

    void OnDraw(IRenderBackend& renderer) const override {
        SpriteDrawCmd cmd{};
        cmd.x = x;
        cmd.y = y;
        cmd.w = kGridCellSizeX * 0.82f;
        cmd.h = kGridCellSizeY * 0.70f;
        cmd.originX = 0.5f;
        cmd.originY = 0.5f;
        cmd.depth = depth;
        cmd.color = (state_ == 1) ? ColorRGBA{0.62f, 0.94f, 1.0f, 0.72f}
                                  : ColorRGBA{0.52f, 0.78f, 0.90f, 0.38f};
        renderer.Submit(cmd);
    }

private:
    int timer_ = 0;
    int state_ = 0;
    std::vector<EntityId> gusted_;
    std::vector<int> leftFrames_;
};

class MouseHoleMapObject : public MapObjectBase {
public:
    void OnCreate(BattleWorld& world) override {
        depth = 226.0f - static_cast<float>(gridRow) * 20.0f;
        if (GridCell* cell = world.GetCellMutable(gridCol, gridRow)) {
            cell->hasHole = true;
        }
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused() || !alive) return;
        ++timer_;

        // Plugged by wooden_cork!
        EntityId corkId = kInvalidEntityId;
        for (const auto& up : world.GetCards()) {
            const CardBase* c = up.get();
            if (!c || !c->alive || c->hp <= 0.0f) continue;
            if (c->gridCol == gridCol && c->gridRow == gridRow && c->cardId == "wooden_cork") {
                corkId = c->id;
                break;
            }
        }
        if (corkId != kInvalidEntityId) {
            if (GridCell* cell = world.GetCellMutable(gridCol, gridRow)) {
                cell->hasHole = false;
            }
            BattleEventBus::Instance().EmitSfx("snd_wooden_cork", 0.85f);
            BattleEventBus::Instance().EmitVfx("spr_place_effect", x, y, 1.7f, 20);
            RemoveCardImmediately(world, world.FindCard(corkId));
            alive = false;
            return;
        }

        if (timer_ == 300 || (timer_ > 300 && ((timer_ - 300) % 900) == 0)) {
            const int variant = world.NextRandomInt(0, 2);
            const std::string mouseId = PickAvailableSurpriseMouse(world, variant);
            world.SpawnEnemy(mouseId, gridRow, x);
        }
    }

    void OnDraw(IRenderBackend& renderer) const override {
        SpriteDrawCmd cmd{};
        cmd.x = x;
        cmd.y = y + 10.0f;
        cmd.w = 66.0f;
        cmd.h = 52.0f;
        cmd.originX = 0.5f;
        cmd.originY = 0.5f;
        cmd.depth = depth;
        cmd.color = ColorRGBA{0.20f, 0.13f, 0.08f, 0.88f};
        renderer.Submit(cmd);
    }

private:
    int timer_ = 0;
};

class AbyssMapObject : public MapObjectBase {
public:
    void OnCreate(BattleWorld& world) override {
        depth = 234.0f - static_cast<float>(gridRow) * 20.0f;
        if (GridCell* cell = world.GetCellMutable(gridCol, gridRow)) {
            cell->terrain = TerrainType::Void;
        }
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) return;
        std::vector<EntityId> dropIds;
        for (const auto& up : world.GetCards()) {
            const CardBase* c = up.get();
            if (!c || !c->alive || c->hp <= 0.0f) continue;
            if (c->gridCol == gridCol && c->gridRow == gridRow &&
                c->cardId != "cotton_candy" && c->layer != CardLayer::Floating && !c->invincible) {
                dropIds.push_back(c->id);
            }
        }
        for (EntityId cid : dropIds) {
            RemoveCardImmediately(world, world.FindCard(cid));
        }
    }

    void OnDraw(IRenderBackend& renderer) const override {
        SpriteDrawCmd cmd{};
        cmd.x = x;
        cmd.y = y;
        cmd.w = kGridCellSizeX - 6.0f;
        cmd.h = kGridCellSizeY - 6.0f;
        cmd.originX = 0.5f;
        cmd.originY = 0.5f;
        cmd.depth = depth;
        cmd.color = ColorRGBA{0.05f, 0.06f, 0.12f, 0.78f};
        renderer.Submit(cmd);
    }
};

class IceBlockMapObject : public MapObjectBase {
public:
    void OnCreate(BattleWorld& world) override {
        depth = 193.0f - static_cast<float>(gridRow) * 20.0f;
        if (GridCell* cell = world.GetCellMutable(gridCol, gridRow)) {
            savedTerrain_ = cell->terrain;
            if (cell->cardLayers[static_cast<int>(CardLayer::Main)] == kInvalidEntityId) {
                cell->terrain = TerrainType::Ice;
            }
        }
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused() || !alive) return;
        ++timer_;

        // Thawed by adjacent/same-cell fire producers or fire bullets!
        for (const auto& up : world.GetCards()) {
            CardBase* c = up.get();
            if (!c || !c->alive || c->hp <= 0.0f) continue;
            if (std::abs(c->gridCol - gridCol) <= 1 && std::abs(c->gridRow - gridRow) <= 1) {
                if (c->cardId == "brazier" || c->cardId == "brazier_taurus" ||
                    c->cardId == "small_fire" || c->cardId == "large_fire" ||
                    c->cardId == "oil_lamp" || c->cardId == "pizza_oven") {
                    hp_ -= 4.0f;
                }
            }
            if (c->gridCol == gridCol && c->gridRow == gridRow && !c->invincible) {
                c->iceTimer = std::max(c->iceTimer, 90);
                c->isSlowdown = true;
            }
        }

        for (const auto& up : world.GetBullets()) {
            BulletBase* b = up.get();
            if (!b || !b->alive) continue;
            if (b->row == gridRow && std::fabs(b->x - x) <= 46.0f &&
                (b->damageType == DamageType::Fire || b->collidesObstacle)) {
                hp_ -= (b->damageType == DamageType::Fire) ? (b->damage * 2.0f) : b->damage;
                b->alive = false;
            }
        }

        if (hp_ <= 0.0f) {
            if (GridCell* cell = world.GetCellMutable(gridCol, gridRow)) {
                if (cell->terrain == TerrainType::Ice || cell->terrain == TerrainType::Blocked) {
                    cell->terrain = savedTerrain_;
                }
            }
            BattleEventBus::Instance().EmitSfx("snd_mouse_unfreeze", 0.75f);
            alive = false;
        }
    }

    void OnDraw(IRenderBackend& renderer) const override {
        SpriteDrawCmd cmd{};
        cmd.x = x;
        cmd.y = y;
        cmd.w = kGridCellSizeX * 0.80f;
        cmd.h = kGridCellSizeY * 0.80f;
        cmd.originX = 0.5f;
        cmd.originY = 0.5f;
        cmd.depth = depth;
        cmd.color = ColorRGBA{0.58f, 0.88f, 1.0f, 0.56f};
        renderer.Submit(cmd);
    }

private:
    float hp_ = 300.0f;
    int timer_ = 0;
    TerrainType savedTerrain_ = TerrainType::Normal;
};

class SeawaterMapObject : public MapObjectBase {
public:
    void OnCreate(BattleWorld& /*world*/) override {
        depth = 233.0f - static_cast<float>(gridRow) * 20.0f;
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) return;
        ++timer_;
        if ((timer_ % 60) != 0) return;
        if (CellHasSodaBubbleProtection(world, gridCol, gridRow)) return;

        std::vector<EntityId> decayIds;
        for (const auto& up : world.GetCards()) {
            const CardBase* c = up.get();
            if (!c || !c->alive || c->hp <= 0.0f) continue;
            if (c->gridCol != gridCol || c->gridRow != gridRow) continue;
            if (IsUnderseaNativeCard(world, *c)) continue;
            if (c->cardId == "player" && c->hp <= std::max(2.0f, 0.05f * c->maxHp)) continue;
            decayIds.push_back(c->id);
        }
        for (EntityId cid : decayIds) {
            if (CardBase* c = world.FindCard(cid)) {
                c->OnDamaged(world, std::max(2.0f, 0.05f * c->maxHp));
            }
        }
    }

    void OnDraw(IRenderBackend& renderer) const override {
        SpriteDrawCmd cmd{};
        cmd.x = x;
        cmd.y = y;
        cmd.w = kGridCellSizeX;
        cmd.h = kGridCellSizeY;
        cmd.originX = 0.5f;
        cmd.originY = 0.5f;
        cmd.depth = depth;
        cmd.color = ColorRGBA{0.12f, 0.45f, 0.78f, 0.14f};
        renderer.Submit(cmd);
    }

private:
    int timer_ = 0;
};

class PlatformMapObject : public MapObjectBase {
public:
    void OnCreate(BattleWorld& world) override {
        depth = 240.0f;
        if (GridCell* cell = world.GetCellMutable(gridCol, gridRow)) {
            cell->terrain = TerrainType::Normal;
        }
    }
};

class FogMapObject : public MapObjectBase {
public:
    void OnCreate(BattleWorld& /*world*/) override {
        depth = -38.0f;
        g_pendingDynamicFog.emplace_back(gridCol, gridRow);
    }
};

class SandstormMapObject : public MapObjectBase {
public:
    void OnCreate(BattleWorld& /*world*/) override { depth = -36.0f; }
};

class TornadoMapObject : public MapObjectBase {
public:
    void OnCreate(BattleWorld& /*world*/) override { depth = -34.0f; }
};

class SnowstormMapObject : public MapObjectBase {
public:
    void OnCreate(BattleWorld& /*world*/) override {
        depth = -36.0f;
        g_pendingDynamicSnowstorms.emplace_back(gridCol, gridRow);
    }
};

// Authentic upstream obj_snail_mouse_mucus + obj_mucus:
// - Placed at (targetCol, targetRow) with y = cellY + 10, scale = 1.8x
// - "start" state lasts 30 * 60 = 1800 frames: frames 0..5 over first 30 ticks, then holds frame 5;
//   grants 2x moveSpeedModify to ground enemies on (gridCol, gridRow)
// - "drop" state destroys the 2x speed zone and fades alpha -= 0.1 per tick until 0.
class SnailMucusMapObject : public MapObjectBase {
public:
    ~SnailMucusMapObject() override {
        UnregisterVisual();
    }

    void OnCreate(BattleWorld& world) override {
        const WorldPos wp = world.GridToWorld(gridCol, gridRow);
        x = wp.x;
        y = wp.y + 10.0f;
        depth = 226.0f - static_cast<float>(gridRow) * 20.0f;
        timer_ = 0;
        frame_ = 0;
        alpha_ = 1.0f;
        dropPhase_ = false;
        visualToken_ = g_nextMucusVisualToken++;
        g_activeMucusVisuals.push_back(
            {visualToken_, &world, gridCol, gridRow, x, y, frame_, alpha_, true});
        RecordActiveMucusBoostCell(world, gridCol, gridRow);
        SyncWorldSurfaceSpeedBoosts(world);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused() || !alive) return;
        ++timer_;
        if (!dropPhase_) {
            frame_ = (timer_ <= 29) ? ((timer_ / 5) % 6) : 5;
            alpha_ = 1.0f;
            if (timer_ >= 30 * 60) {
                timer_ = 0;
                dropPhase_ = true;
            } else {
                RecordActiveMucusBoostCell(world, gridCol, gridRow);
            }
        } else {
            frame_ = 5;
            alpha_ -= 0.1f;
            if (alpha_ <= 0.0f) {
                alpha_ = 0.0f;
                alive = false;
                UnregisterVisual();
                SyncWorldSurfaceSpeedBoosts(world);
                return;
            }
        }
        SyncVisual();
        SyncWorldSurfaceSpeedBoosts(world);
    }

    void OnDraw(IRenderBackend& renderer) const override {
        if (alpha_ <= 0.01f) return;
        SpriteDrawCmd cmd{};
        cmd.x = x;
        cmd.y = y;
        cmd.w = kGridCellSizeX * 0.86f;
        cmd.h = kGridCellSizeY * 0.56f;
        cmd.originX = 0.5f;
        cmd.originY = 0.5f;
        cmd.depth = depth;
        cmd.color = ColorRGBA{0.76f, 0.90f, 0.42f, 0.52f * alpha_};
        renderer.Submit(cmd);
    }

private:
    void SyncVisual() const {
        for (auto& v : g_activeMucusVisuals) {
            if (v.token == visualToken_) {
                v.frame = frame_;
                v.alpha = alpha_;
                v.boostActive = !dropPhase_;
                return;
            }
        }
    }

    void UnregisterVisual() {
        if (visualToken_ == 0) return;
        g_activeMucusVisuals.erase(
            std::remove_if(g_activeMucusVisuals.begin(), g_activeMucusVisuals.end(),
                           [tok = visualToken_](const ActiveMucusVisual& v) {
                               return v.token == tok;
                           }),
            g_activeMucusVisuals.end());
        visualToken_ = 0;
    }

    uint64_t visualToken_ = 0;
    int timer_ = 0;
    int frame_ = 0;
    float alpha_ = 1.0f;
    bool dropPhase_ = false;
};

FVM_REGISTER_MAP_OBJECT("lava", LavaMapObject);
FVM_REGISTER_MAP_OBJECT("obstacle", ObstacleMapObject);
FVM_REGISTER_MAP_OBJECT("wind_tunnel", WindTunnelMapObject);
FVM_REGISTER_MAP_OBJECT("mouse_hole", MouseHoleMapObject);
FVM_REGISTER_MAP_OBJECT("abyss", AbyssMapObject);
FVM_REGISTER_MAP_OBJECT("ice_block", IceBlockMapObject);
FVM_REGISTER_MAP_OBJECT("seawater", SeawaterMapObject);
FVM_REGISTER_MAP_OBJECT("platform", PlatformMapObject);
FVM_REGISTER_MAP_OBJECT("fog", FogMapObject);
FVM_REGISTER_MAP_OBJECT("sandstorm", SandstormMapObject);
FVM_REGISTER_MAP_OBJECT("tornado", TornadoMapObject);
FVM_REGISTER_MAP_OBJECT("snowstorm", SnowstormMapObject);
FVM_REGISTER_MAP_OBJECT("snail_mouse_mucus", SnailMucusMapObject);

} // namespace

void RegisterAllMapObjects() {
    auto& reg = BehaviorRegistry::Instance();
    reg.RegisterMapObject("lava", []() { return std::make_unique<LavaMapObject>(); });
    reg.RegisterMapObject("obstacle", []() { return std::make_unique<ObstacleMapObject>(); });
    reg.RegisterMapObject("wind_tunnel", []() { return std::make_unique<WindTunnelMapObject>(); });
    reg.RegisterMapObject("mouse_hole", []() { return std::make_unique<MouseHoleMapObject>(); });
    reg.RegisterMapObject("abyss", []() { return std::make_unique<AbyssMapObject>(); });
    reg.RegisterMapObject("ice_block", []() { return std::make_unique<IceBlockMapObject>(); });
    reg.RegisterMapObject("seawater", []() { return std::make_unique<SeawaterMapObject>(); });
    reg.RegisterMapObject("platform", []() { return std::make_unique<PlatformMapObject>(); });
    reg.RegisterMapObject("fog", []() { return std::make_unique<FogMapObject>(); });
    reg.RegisterMapObject("sandstorm", []() { return std::make_unique<SandstormMapObject>(); });
    reg.RegisterMapObject("tornado", []() { return std::make_unique<TornadoMapObject>(); });
    reg.RegisterMapObject("snowstorm", []() { return std::make_unique<SnowstormMapObject>(); });
    reg.RegisterMapObject("snail_mouse_mucus", []() { return std::make_unique<SnailMucusMapObject>(); });
}

// ============================================================================
// MapHazardSystem
// ============================================================================

int MapHazardSystem::RandRange(int lo, int hi) {
    if (hi <= lo) return lo;
    std::uniform_int_distribution<int> dist(lo, hi);
    return dist(rng_);
}

void MapHazardSystem::ResetForLevel(
    const std::string& mapId,
    const std::string& levelId,
    const LevelConfig& cfg,
    uint32_t seed
) {
    mapId_ = mapId;
    levelId_ = levelId;
    normalizedKey_ = NormalizeLevelStem(!levelId.empty() ? levelId : cfg.levelName);
    const std::string normCfgName = NormalizeLevelStem(cfg.levelName);
    if (normalizedKey_.empty() || normalizedKey_ == "tower_cake") {
        if (!normCfgName.empty()) {
            normalizedKey_ = normCfgName;
        }
    }

    mapCols_ = std::max(1, cfg.mapCols);
    mapRows_ = std::max(1, cfg.mapRows);
    timeFeature_ = cfg.timeFeature;
    hazardTick_ = 0;
    rng_.seed(seed ^ 0x9E3779B9u);

    tiles_.clear();
    rawVoidMask_.assign(static_cast<size_t>(mapRows_), std::vector<bool>(static_cast<size_t>(mapCols_), false));

    fogPatches_.clear();
    g_pendingDynamicFog.clear();
    fogBlownAway_ = false;
    fogBlowTimer_ = 0;
    mouseHoleSpawnIntervalTicks_ = 0;
    mouseHoleSpawnAmount_ = 1;
    volcanicEruptionIntervalTicks_ = 0;
    fireballs_.clear();
    tideTargetWave_ = 0;
    tideTriggered_ = false;
    tentacleIntervalTicks_ = 0;
    tentacles_.clear();

    platforms_.clear();
    clouds_.clear();
    cloudRowMask_ = 0;
    cloudIsNight_ = false;
    cloudHoleIntervalTicks_ = 0;
    cloudHolePending_ = false;
    cloudSpawnCounter_ = 0;
    airCurrentIntervalTicks_ = 0;
    airCurrentActiveTicks_ = 0;
    airCurrentRow_ = 0;

    underseaPressureActive_ = false;
    drowningCellFlags_.assign(static_cast<size_t>(mapRows_ * mapCols_), 0u);
    underseaVortexIntervalTicks_ = 0;
    vortexPulses_.clear();

    faceCookieStartTicks_ = 0;
    faceCookieIntervalTicks_ = 0;
    faceCookieAmount_ = 1;
    faceCookieNight_ = false;
    if (lastWorld_ != nullptr) {
        for (const auto& fc : faceCookies_) {
            if (!fc.terrainClaimed) continue;
            if (GridCell* cell = lastWorld_->GetCellMutable(fc.claimedCol, fc.claimedRow)) {
                if (cell->terrain == TerrainType::Blocked) {
                    cell->terrain = fc.savedTerrain;
                }
            }
        }
    }
    faceCookies_.clear();
    g_faceCookieSiphonedFlame.clear();
    campAmbushIntervalTicks_ = 0;

    tornadoRules_.clear();
    tornadoes_.clear();
    sandstormState_ = SandstormCtrlState::Disabled;
    sandstormInitDelayTicks_ = 0;
    sandstormInitCols_ = 3;
    sandstormAdvanceIntervalTicks_ = 720;
    sandstormRespawnDelayTicks_ = 1800;
    sandstormTimer_ = 0;
    sandstormLeftCol_ = mapCols_;
    sandstormCells_.clear();
    snowstorms_.clear();
    snowstormIntervalTicks_ = 0;
    snowstormTimer_ = 0;
    g_pendingDynamicSnowstorms.clear();
    g_surfaceSpeedStates.clear();
    enemySpawnRules_.clear();

    // 1. Mirror authored grid initialObjects & terrain hazards from LevelConfig
    bool hasSeawaterInitObj = false;
    for (int r = 0; r < mapRows_ && r < static_cast<int>(cfg.grid.size()); ++r) {
        const auto& rowVec = cfg.grid[static_cast<size_t>(r)];
        for (int c = 0; c < mapCols_ && c < static_cast<int>(rowVec.size()); ++c) {
            const CellInitConfig& cell = rowVec[static_cast<size_t>(c)];
            if (cell.terrain == TerrainType::Void || cell.terrain == TerrainType::Blocked) {
                rawVoidMask_[static_cast<size_t>(r)][static_cast<size_t>(c)] = true;
            }
            if (cell.terrain == TerrainType::Lava) {
                bool hasLavaObj = false;
                for (const auto& o : cell.initialObjects) {
                    if (o == "lava") hasLavaObj = true;
                }
                if (!hasLavaObj) {
                    SpawnLavaTile(c, r, false);
                }
            }
            if (cell.terrain == TerrainType::Ice) {
                bool hasIceObj = false;
                for (const auto& o : cell.initialObjects) {
                    if (o == "ice_block") hasIceObj = true;
                }
                if (!hasIceObj) {
                    SpawnIceBlock(c, r, false);
                }
            }
            for (const auto& objId : cell.initialObjects) {
                if (objId == "lava") {
                    SpawnLavaTile(c, r, true);
                } else if (objId == "obstacle") {
                    SpawnObstacle(c, r, 450.0f, true);
                } else if (objId == "wind_tunnel") {
                    SpawnWindTunnel(c, r, true);
                } else if (objId == "mouse_hole") {
                    SpawnMouseHole(c, r, true);
                } else if (objId == "abyss") {
                    SpawnAbyssTile(c, r, true);
                } else if (objId == "ice_block") {
                    SpawnIceBlock(c, r, true);
                } else if (objId == "seawater") {
                    hasSeawaterInitObj = true;
                }
            }
        }
    }
    if (hasSeawaterInitObj) {
        underseaPressureActive_ = true;
    }

    // 2. TimeFeature-driven weather overlays (active immediately on ResetForLevel!)
    if (cfg.timeFeature == LevelTimeFeature::Fog) {
        EnableFog(4, 0x7Fu);
    } else if (cfg.timeFeature == LevelTimeFeature::Sandstorm) {
        EnableSandstorm(0.0f, 3, 12.0f, 30.0f);
    }

    // 3. Exact 300-level compiled event & chapter environmental rules
    ConfigureChapterAndLevelRules(cfg);
}

void MapHazardSystem::SpawnLavaTile(int col, int row, bool fromInitialObject) {
    if (col < 0 || col >= mapCols_ || row < 0 || row >= mapRows_) return;
    for (const auto& t : tiles_) {
        if (t.alive && t.kind == GridTileKind::Lava && t.col == col && t.row == row) return;
    }
    TrackedGridTile tile{};
    tile.kind = GridTileKind::Lava;
    tile.col = col;
    tile.row = row;
    const WorldPos wp = CellCenterWorld(col, row);
    tile.x = wp.x;
    tile.y = wp.y;
    tile.fromInitialObject = fromInitialObject;
    tile.alive = true;
    tiles_.push_back(std::move(tile));
}

void MapHazardSystem::SpawnObstacle(int col, int row, float hp, bool fromInitialObject) {
    if (col < 0 || col >= mapCols_ || row < 0 || row >= mapRows_) return;
    for (const auto& t : tiles_) {
        if (t.alive && t.kind == GridTileKind::Obstacle && t.col == col && t.row == row) return;
    }
    TrackedGridTile tile{};
    tile.kind = GridTileKind::Obstacle;
    tile.col = col;
    tile.row = row;
    const WorldPos wp = CellCenterWorld(col, row);
    tile.x = wp.x;
    tile.y = wp.y;
    tile.hp = hp;
    tile.maxHp = hp;
    tile.fromInitialObject = fromInitialObject;
    tile.alive = true;
    tiles_.push_back(std::move(tile));
}

void MapHazardSystem::SpawnWindTunnel(int col, int row, bool fromInitialObject) {
    if (col < 0 || col >= mapCols_ || row < 0 || row >= mapRows_) return;
    for (const auto& t : tiles_) {
        if (t.alive && t.kind == GridTileKind::WindTunnel && t.col == col && t.row == row) return;
    }
    TrackedGridTile tile{};
    tile.kind = GridTileKind::WindTunnel;
    tile.col = col;
    tile.row = row;
    const WorldPos wp = CellCenterWorld(col, row);
    tile.x = wp.x + 5.0f;
    tile.y = wp.y;
    tile.fromInitialObject = fromInitialObject;
    tile.alive = true;
    tiles_.push_back(std::move(tile));
}

void MapHazardSystem::SpawnMouseHole(int col, int row, bool fromInitialObject) {
    if (col < 0 || col >= mapCols_ || row < 0 || row >= mapRows_) return;
    for (const auto& t : tiles_) {
        if (t.alive && t.kind == GridTileKind::MouseHole && t.col == col && t.row == row) return;
    }
    TrackedGridTile tile{};
    tile.kind = GridTileKind::MouseHole;
    tile.col = col;
    tile.row = row;
    const WorldPos wp = CellCenterWorld(col, row);
    tile.x = wp.x;
    tile.y = wp.y;
    tile.fromInitialObject = fromInitialObject;
    tile.alive = true;
    tiles_.push_back(std::move(tile));
}

void MapHazardSystem::SpawnAbyssTile(int col, int row, bool fromInitialObject) {
    if (col < 0 || col >= mapCols_ || row < 0 || row >= mapRows_) return;
    for (const auto& t : tiles_) {
        if (t.alive && t.kind == GridTileKind::Abyss && t.col == col && t.row == row) return;
    }
    TrackedGridTile tile{};
    tile.kind = GridTileKind::Abyss;
    tile.col = col;
    tile.row = row;
    const WorldPos wp = CellCenterWorld(col, row);
    tile.x = wp.x;
    tile.y = wp.y;
    tile.fromInitialObject = fromInitialObject;
    tile.alive = true;
    tiles_.push_back(std::move(tile));
}

void MapHazardSystem::SpawnIceBlock(int col, int row, bool fromInitialObject) {
    if (col < 0 || col >= mapCols_ || row < 0 || row >= mapRows_) return;
    for (const auto& t : tiles_) {
        if (t.alive && t.kind == GridTileKind::IceBlock && t.col == col && t.row == row) return;
    }
    TrackedGridTile tile{};
    tile.kind = GridTileKind::IceBlock;
    tile.col = col;
    tile.row = row;
    const WorldPos wp = CellCenterWorld(col, row);
    tile.x = wp.x;
    tile.y = wp.y;
    tile.hp = 300.0f;
    tile.maxHp = 300.0f;
    tile.fromInitialObject = fromInitialObject;
    tile.alive = true;
    tiles_.push_back(std::move(tile));
}

void MapHazardSystem::SpawnTornado(int startCol, int startRow, float xSpeedPx, float ySpeedPx) {
    TornadoHazard th{};
    th.gridColF = static_cast<float>(std::clamp(startCol, 0, std::max(0, mapCols_ - 1)));
    th.gridRowF = static_cast<float>(std::clamp(startRow, 0, std::max(0, mapRows_ - 1)));
    th.xSpeedPx = xSpeedPx;
    th.ySpeedPx = ySpeedPx;
    th.x = kGridOffsetX + (th.gridColF + 0.5f) * kGridCellSizeX;
    th.y = kGridOffsetY + (th.gridRowF + 0.9f) * kGridCellSizeY;
    th.alpha = 0.04f;
    th.state = TornadoState::Appear;
    th.alive = true;
    tornadoes_.push_back(std::move(th));
}

void MapHazardSystem::SpawnVolcanicFireball(int targetCol, int targetRow) {
    VolcanicFireball fb{};
    fb.targetCol = std::clamp(targetCol, 0, std::max(0, mapCols_ - 1));
    fb.targetRow = std::clamp(targetRow, 0, std::max(0, mapRows_ - 1));
    const WorldPos wp = CellCenterWorld(fb.targetCol, fb.targetRow);
    fb.x = wp.x;
    fb.y = -140.0f;
    fb.targetY = wp.y;
    fb.state = 1; // drop from volcanic sky onto tile
    fb.timer = 0;
    fb.alive = true;
    fireballs_.push_back(std::move(fb));
}

void MapHazardSystem::EnableFog(int fogCols, uint32_t rowMask) {
    fogPatches_.clear();
    fogBlownAway_ = false;
    fogBlowTimer_ = 0;
    const int startCol = std::clamp(mapCols_ - std::max(1, fogCols), 0, std::max(0, mapCols_ - 1));
    for (int r = 0; r < mapRows_; ++r) {
        if ((rowMask & (1u << static_cast<unsigned>(r))) == 0u) continue;
        for (int c = startCol; c < mapCols_ + 2; ++c) {
            const WorldPos wp = CellCenterWorld(c, r);
            FogPatch fp{};
            fp.col = c;
            fp.row = r;
            fp.homeX = wp.x + 10.0f;
            fp.x = fp.homeX;
            fp.y = wp.y - 12.0f;
            fp.alpha = 0.92f;
            fp.lightLevel = 0;
            fogPatches_.push_back(fp);
        }
    }
}

void MapHazardSystem::SpawnSandstormColumn(int col) {
    for (int r = 0; r < mapRows_; ++r) {
        bool exists = false;
        for (const auto& sc : sandstormCells_) {
            if (sc.alive && sc.state != 2 && sc.col == col && sc.row == r) {
                exists = true;
                break;
            }
        }
        if (exists) continue;
        const WorldPos wp = CellCenterWorld(col, r);
        SandstormCell sc{};
        sc.col = col;
        sc.row = r;
        sc.x = wp.x + 5.0f;
        sc.y = wp.y - 8.0f;
        sc.state = 0;
        sc.animFrame = 0;
        sc.animTimer = 0;
        sc.alive = true;
        sandstormCells_.push_back(sc);
    }
}

void MapHazardSystem::SpawnInitialSandstormColumns(int count) {
    sandstormLeftCol_ = mapCols_;
    for (int c = mapCols_; c < mapCols_ + 2; ++c) {
        SpawnSandstormColumn(c);
    }
    const int n = std::clamp(count, 1, std::max(1, mapCols_));
    for (int i = 0; i < n; ++i) {
        if (sandstormLeftCol_ > 0) {
            --sandstormLeftCol_;
            SpawnSandstormColumn(sandstormLeftCol_);
        }
    }
}

void MapHazardSystem::EnableSnowstorm(float intervalSec) {
    if (intervalSec <= 0.0f) {
        snowstormIntervalTicks_ = 0;
        snowstormTimer_ = 0;
        return;
    }
    snowstormIntervalTicks_ =
        std::max(1, static_cast<int>(std::lround(intervalSec * 60.0f)));
    snowstormTimer_ = 0;
}

void MapHazardSystem::SpawnSnowstorm(int col, int row) {
    if (mapCols_ <= 0 || mapRows_ <= 0) {
        return;
    }
    SnowstormHazard s{};
    s.col = std::clamp(col, 0, mapCols_ - 1);
    s.row = std::clamp(row, 0, mapRows_ - 1);
    const WorldPos wp = CellCenterWorld(s.col, s.row);
    s.x = wp.x;
    s.y = wp.y;
    s.timer = 0;
    s.alive = true;
    snowstorms_.push_back(s);
}

void MapHazardSystem::EnableSandstorm(
    float initDelaySec,
    int initCols,
    float advanceIntervalSec,
    float respawnDelaySec
) {
    sandstormInitDelayTicks_ = std::max(0, static_cast<int>(std::round(initDelaySec * 60.0f)));
    sandstormInitCols_ = std::clamp(initCols, 1, std::max(1, mapCols_ - 1));
    sandstormAdvanceIntervalTicks_ = std::max(60, static_cast<int>(std::round(advanceIntervalSec * 60.0f)));
    sandstormRespawnDelayTicks_ = std::max(120, static_cast<int>(std::round(respawnDelaySec * 60.0f)));
    sandstormTimer_ = 0;
    sandstormCells_.clear();

    if (sandstormInitDelayTicks_ == 0) {
        sandstormState_ = SandstormCtrlState::Active;
        SpawnInitialSandstormColumns(sandstormInitCols_);
    } else {
        sandstormState_ = SandstormCtrlState::Waiting;
        sandstormLeftCol_ = mapCols_;
    }
}

void MapHazardSystem::InitCloudRows(uint32_t rowMask, bool isNight, bool withStatic, int holeIntervalSec) {
    cloudRowMask_ = rowMask;
    cloudIsNight_ = isNight;
    cloudHoleIntervalTicks_ = std::max(300, holeIntervalSec * 60);
    cloudHolePending_ = false;
    cloudSpawnCounter_ = 0;

    if (withStatic) {
        for (int c = 0; c < std::min(2, mapCols_); ++c) {
            for (int r = 0; r < mapRows_; ++r) {
                if ((rowMask & (1u << static_cast<unsigned>(r))) == 0u) continue;
                const WorldPos wp = CellCenterWorld(c, r);
                DriftingCloud dc{};
                dc.x = wp.x;
                dc.y = wp.y - 22.0f;
                dc.row = r;
                dc.variant = c % 2;
                dc.alpha = 0.90f;
                dc.isNight = isNight;
                dc.isStatic = true;
                dc.alive = true;
                clouds_.push_back(dc);
            }
        }
    }

    for (int c = 2; c < mapCols_; ++c) {
        for (int r = 0; r < mapRows_; ++r) {
            if ((rowMask & (1u << static_cast<unsigned>(r))) == 0u) continue;
            const WorldPos wp = CellCenterWorld(c, r);
            DriftingCloud dc{};
            dc.x = wp.x;
            dc.y = wp.y - 22.0f;
            dc.row = r;
            dc.variant = cloudSpawnCounter_ % 2;
            dc.alpha = 0.90f;
            dc.isNight = isNight;
            dc.isStatic = false;
            dc.alive = true;
            clouds_.push_back(dc);
        }
        ++cloudSpawnCounter_;
    }
}

void MapHazardSystem::InitMovingPlatformsPreset(int platType, bool isNight) {
    auto addPlat = [&](const std::string& sprDay, const std::string& sprNight, bool axisX,
                       int sc, int sr, int w, int len, int dist, int dir, int idleTicks,
                       int initOffset, float dx, float dy) {
        MovingPlatform p{};
        p.spriteName = (isNight && !sprNight.empty()) ? sprNight : sprDay;
        p.axisX = axisX;
        p.startCol = sc;
        p.startRow = sr;
        p.widthCols = w;
        p.lengthRows = len;
        p.moveDistance = dist;
        p.currentOffset = initOffset;
        p.moveDirection = dir;
        if (p.currentOffset >= p.moveDistance && p.moveDirection > 0) {
            p.moveDirection = -1;
        } else if (p.currentOffset <= -p.moveDistance && p.moveDirection < 0) {
            p.moveDirection = 1;
        }
        p.boundaryIdleTicks = idleTicks;
        p.moveSpeed = 0.005f;
        const int effCol = sc + (axisX ? initOffset : 0);
        const int effRow = sr + (axisX ? 0 : initOffset);
        const WorldPos wp = CellCenterWorld(effCol, effRow);
        p.x = wp.x - kGridCellSizeX * 0.5f;
        p.y = wp.y - kGridCellSizeY * 0.5f;
        p.drawOffsetX = dx;
        p.drawOffsetY = dy;
        platforms_.push_back(std::move(p));
    };

    switch (platType) {
        case 0: // Fennel Raft
            addPlat("spr_fennel_raft_platform_daytime", "spr_fennel_raft_platform_night",
                    false, 1, 0, 4, 5, 2, 1, 480, 0, 0.0f, -35.0f);
            addPlat("spr_fennel_raft_platform_daytime", "spr_fennel_raft_platform_night",
                    false, 5, 2, 4, 5, 2, -1, 480, 0, 0.0f, -35.0f);
            break;
        case 1: // Cumin Bridge
            addPlat("spr_cumin_bridge_platform_daytime", "spr_cumin_bridge_platform_night",
                    true, 3, 1, 4, 1, 2, -1, 480, 2, 0.0f, -35.0f);
            addPlat("spr_cumin_bridge_platform_daytime", "spr_cumin_bridge_platform_night",
                    true, 2, 2, 4, 1, 3, 1, 480, 0, 0.0f, -35.0f);
            addPlat("spr_cumin_bridge_platform_daytime", "spr_cumin_bridge_platform_night",
                    true, 3, 3, 4, 1, 2, -1, 480, 2, 0.0f, -35.0f);
            addPlat("spr_cumin_bridge_platform_daytime", "spr_cumin_bridge_platform_night",
                    true, 2, 4, 4, 1, 3, 1, 480, 0, 0.0f, -35.0f);
            addPlat("spr_cumin_bridge_platform_daytime", "spr_cumin_bridge_platform_night",
                    true, 3, 5, 4, 1, 2, -1, 480, 2, 0.0f, -35.0f);
            break;
        case 2: // Marinade Garden
            addPlat("spr_marinade_garden_platform", "", true, 0, 0, 6, 7, 3, 1, 480, 0, 0.0f, -35.0f);
            break;
        case 3: // Laurel Sky
            addPlat("spr_laurel_sky_platform_daytime", "spr_laurel_sky_platform_night",
                    true, 0, 0, 5, 2, 4, 1, 480, 0, 0.0f, -40.0f);
            addPlat("spr_laurel_sky_platform_daytime", "spr_laurel_sky_platform_night",
                    true, 4, 5, 5, 2, 4, -1, 480, 0, 0.0f, -40.0f);
            break;
        case 4: // Bayleaf Airport
            addPlat("spr_bayleaf_airport_platform_daytime", "spr_bayleaf_airport_platform_night",
                    true, 0, 1, 4, 1, 5, 1, 480, 0, 0.0f, -30.0f);
            addPlat("spr_bayleaf_airport_platform_daytime", "spr_bayleaf_airport_platform_night",
                    true, 0, 3, 4, 1, 5, 1, 480, 2, 0.0f, -30.0f);
            addPlat("spr_bayleaf_airport_platform_daytime", "spr_bayleaf_airport_platform_night",
                    true, 5, 5, 4, 1, 5, -1, 480, 0, 0.0f, -30.0f);
            break;
        case 5: // Spice Airship
            addPlat("spr_spice_airship_platform", "", true, 0, 2, 6, 3, 3, 1, 480, 0, 0.0f, -30.0f);
            break;
        case 6: // Pepper Floating Isle
            addPlat("spr_pepper_floating_isle_platform_daytime_1", "spr_pepper_floating_isle_platform_night_1",
                    true, 3, 0, 3, 2, 3, 1, 510, 0, 3.0f, -38.0f);
            addPlat("spr_pepper_floating_isle_platform_daytime_3", "spr_pepper_floating_isle_platform_night_3",
                    true, 3, 5, 3, 2, 3, -1, 510, 0, 3.0f, -38.0f);
            addPlat("spr_pepper_floating_isle_platform_daytime_2", "spr_pepper_floating_isle_platform_night_2",
                    false, 1, 2, 2, 3, 2, -1, 710, 0, 7.0f, -35.0f);
            addPlat("spr_pepper_floating_isle_platform_daytime_4", "spr_pepper_floating_isle_platform_night_4",
                    false, 6, 2, 2, 3, 2, 1, 710, 0, 5.0f, -35.0f);
            break;
        case 7: // Lilac Rainbow
            for (int r = 0; r < 7; ++r) {
                static const int kInitOffsets[7] = {0, 1, 2, 3, 4, 3, 2};
                const std::string idx = std::to_string(r + 1);
                addPlat("spr_lilac_rainbow_platform_daytime_" + idx,
                        "spr_lilac_rainbow_platform_night_" + idx,
                        true, 0, r, 5, 1, 4, 1, 840, kInitOffsets[r], 0.0f, -35.0f);
            }
            break;
        case 8: // Spices Central Isle
            addPlat("spr_spices_central_isle_platform_1", "", false, 2, 1, 3, 1, 1, -1, 700, 0, 0.0f, -35.0f);
            addPlat("spr_spices_central_isle_platform_1", "", false, 4, 5, 3, 1, 1, 1, 700, 0, 0.0f, -35.0f);
            addPlat("spr_spices_central_isle_platform_2", "", false, 5, 1, 1, 3, 1, -1, 700, 0, 0.0f, -35.0f);
            addPlat("spr_spices_central_isle_platform_2", "", false, 3, 3, 1, 3, 1, 1, 700, 0, 0.0f, -35.0f);
            addPlat("spr_spices_central_isle_platform_3", "", true, 2, 3, 1, 3, 2, -1, 500, 0, 0.0f, -35.0f);
            addPlat("spr_spices_central_isle_platform_3", "", true, 6, 1, 1, 3, 2, 1, 500, 0, 0.0f, -35.0f);
            addPlat("spr_spices_central_isle_platform_4", "", true, 2, 2, 3, 1, 2, -1, 500, 0, 0.0f, -35.0f);
            addPlat("spr_spices_central_isle_platform_4", "", true, 4, 4, 3, 1, 2, 1, 500, 0, 0.0f, -35.0f);
            break;
        default:
            break;
    }
}

void MapHazardSystem::ConfigureChapterAndLevelRules(const LevelConfig& cfg) {
    const std::string& k = normalizedKey_;
    const bool isNight = (cfg.timeFeature == LevelTimeFeature::Night);
    bool matchedSpecificLevel = false;

    auto addLavaMatrix = [&](const int mat[7][9]) {
        for (int r = 0; r < std::min(7, mapRows_); ++r) {
            for (int c = 0; c < std::min(9, mapCols_); ++c) {
                if (mat[r][c] == 1) {
                    SpawnLavaTile(c, r, false);
                }
            }
        }
    };

    // --- 1. Delicious Island & Legacy Hardcoded Events (obj_event_manager) ---
    if (k == "pudding_island_daytime" || k == "pudding_island_night") {
        mouseHoleSpawnIntervalTicks_ = 1200;
        mouseHoleSpawnAmount_ = 1;
        matchedSpecificLevel = true;
    } else if (k == "curry_island_daytime" || k == "curry_island_night") {
        EnableFog(3, 0x7Fu);
        matchedSpecificLevel = true;
    } else if (k == "abyss" || k == "cocoa_island_night") {
        enemySpawnRules_.push_back({"bat_mouse", 1800, 1, false});
        matchedSpecificLevel = true;
    } else if (k == "abyss_warrior") {
        enemySpawnRules_.push_back({"bat_mouse", 1200, 1, false});
        enemySpawnRules_.push_back({"assault_mouse", 1800, 1, true});
        matchedSpecificLevel = true;
    }

    // --- 2. Volcanic Island & Early Tower Cake 7..20 ---
    if (k == "mustard_cottage_daytime" || k == "tower_cake_7_1" || k == "tower_cake_7_2" ||
        k == "tower_cake_8_1" || k == "tower_cake_8_2") {
        SpawnObstacle(6, 5);
        tentacleIntervalTicks_ = 1800;
        matchedSpecificLevel = true;
    } else if (k == "mustard_cottage_night") {
        SpawnObstacle(6, 1);
        tentacleIntervalTicks_ = 1800;
        matchedSpecificLevel = true;
    } else if (k == "tower_cake_9_1" || k == "tower_cake_9_2") {
        SpawnObstacle(6, 2);
        matchedSpecificLevel = true;
    } else if (k == "cheese_castle" || k == "tower_cake_10_1" || k == "tower_cake_10_2") {
        SpawnObstacle(6, 1);
        SpawnObstacle(6, 5);
        tideTargetWave_ = (k == "cheese_castle") ? 5 : 2;
        tentacleIntervalTicks_ = 1800;
        matchedSpecificLevel = true;
    } else if (k == "cheese_castle_warrior") {
        tideTargetWave_ = 3;
        enemySpawnRules_.push_back({"assault_mouse", 1800, 3, true});
        matchedSpecificLevel = true;
    } else if (k == "mint_beach_daytime") {
        SpawnObstacle(5, 0);
        SpawnObstacle(7, 3);
        SpawnObstacle(3, 5);
        matchedSpecificLevel = true;
    } else if (k == "mint_beach_night") {
        SpawnObstacle(2, 0);
        SpawnObstacle(1, 3);
        SpawnObstacle(8, 3);
        SpawnObstacle(5, 6);
        matchedSpecificLevel = true;
    } else if (k == "charcoal_jungle_daytime") {
        SpawnObstacle(7, 0);
        SpawnObstacle(3, 1);
        SpawnObstacle(5, 5);
        SpawnObstacle(6, 6);
        matchedSpecificLevel = true;
    } else if (k == "charcoal_jungle_night") {
        SpawnObstacle(6, 0);
        SpawnObstacle(6, 1);
        SpawnObstacle(4, 4);
        SpawnObstacle(4, 5);
        SpawnObstacle(1, 6);
        matchedSpecificLevel = true;
    } else if (k == "macchiato_port" || k == "tower_cake_15_1" || k == "tower_cake_15_2") {
        SpawnWindTunnel(8, 1);
        SpawnWindTunnel(8, 3);
        SpawnWindTunnel(8, 5);
        SpawnWindTunnel(6, 2);
        SpawnWindTunnel(6, 4);
        matchedSpecificLevel = true;
    } else if (k == "cotton_candy_sky_daytime" || k == "mianhuatang daytime" ||
               k == "tower_cake_16_1" || k == "tower_cake_16_2") {
        InitCloudRows(0x7Fu, false, false, 30);
        matchedSpecificLevel = true;
    } else if (k == "cotton_candy_sky_night" || k == "mianhuatang night" ||
               k == "tower_cake_17_1" || k == "tower_cake_17_2") {
        InitCloudRows(0x7Fu, true, false, 30);
        matchedSpecificLevel = true;
    } else if (k == "jam_tribe_daytime" || k == "tower_cake_19_1" || k == "tower_cake_19_2") {
        static const int kLavaJamDay[7][9] = {
            {0, 0, 0, 0, 1, 1, 1, 0, 0},
            {0, 0, 0, 0, 1, 0, 1, 0, 0},
            {0, 0, 0, 0, 1, 1, 1, 0, 0},
            {0, 0, 0, 1, 1, 1, 0, 0, 0},
            {0, 0, 0, 1, 1, 1, 0, 0, 0},
            {0, 0, 0, 1, 0, 1, 0, 0, 0},
            {0, 0, 0, 1, 1, 1, 0, 0, 0},
        };
        addLavaMatrix(kLavaJamDay);
        volcanicEruptionIntervalTicks_ = 900;
        matchedSpecificLevel = true;
    } else if (k == "jam_tribe_night" || k == "tower_cake_18_1" || k == "tower_cake_18_2") {
        static const int kLavaJamNight[7][9] = {
            {0, 0, 0, 0, 0, 1, 1, 0, 0},
            {0, 0, 0, 0, 0, 0, 1, 0, 0},
            {0, 0, 0, 0, 0, 1, 1, 0, 0},
            {0, 0, 0, 0, 1, 1, 0, 0, 0},
            {0, 0, 0, 0, 1, 1, 0, 0, 0},
            {0, 0, 0, 0, 0, 1, 0, 0, 0},
            {0, 0, 0, 0, 1, 1, 0, 0, 0},
        };
        addLavaMatrix(kLavaJamNight);
        volcanicEruptionIntervalTicks_ = 900;
        matchedSpecificLevel = true;
    } else if (k == "snowcap_volcano" || k == "snowcap_volcano_warrior" ||
               k == "tower_cake_20_1" || k == "tower_cake_20_2") {
        if (k != "snowcap_volcano_warrior") {
            static const int kLavaSnowcap[7][9] = {
                {0, 0, 0, 0, 1, 1, 0, 0, 1},
                {0, 0, 0, 0, 0, 0, 0, 0, 1},
                {0, 0, 1, 1, 0, 0, 0, 1, 1},
                {0, 0, 0, 0, 0, 0, 0, 0, 0},
                {0, 0, 1, 1, 0, 0, 0, 0, 0},
                {0, 0, 0, 1, 0, 1, 0, 0, 1},
                {0, 0, 0, 0, 0, 0, 0, 0, 1},
            };
            addLavaMatrix(kLavaSnowcap);
        }
        volcanicEruptionIntervalTicks_ = 720;
        enemySpawnRules_.push_back({"bat_mouse", 1800, 1, false});
        matchedSpecificLevel = true;
    }

    // --- 3. Floating Island & Tower Cake 21..35 Moving Platforms + Clouds ---
    auto matchTowerFloor = [&](int floorNum) -> bool {
        const std::string pfx = "tower_cake_" + std::to_string(floorNum) + "_";
        return k.rfind(pfx, 0) == 0;
    };

    if (k == "fennel_raft_daytime" || k == "fennel_raft_night" ||
        matchTowerFloor(21) || matchTowerFloor(22)) {
        InitMovingPlatformsPreset(0, isNight);
        airCurrentIntervalTicks_ = 600;
        matchedSpecificLevel = true;
    } else if (k == "cumin_bridge_daytime" || k == "cumin_bridge_night" ||
               matchTowerFloor(23) || matchTowerFloor(24)) {
        InitMovingPlatformsPreset(1, isNight);
        airCurrentIntervalTicks_ = 600;
        matchedSpecificLevel = true;
    } else if (k == "marinade_garden" || matchTowerFloor(25)) {
        InitMovingPlatformsPreset(2, false);
        airCurrentIntervalTicks_ = 600;
        matchedSpecificLevel = true;
    } else if (k == "laurel_sky_daytime" || k == "laurel_sky_night" ||
               matchTowerFloor(26) || matchTowerFloor(27)) {
        InitMovingPlatformsPreset(3, isNight);
        // cloud_rows [3, 4, 5] (1-based) -> 0-based bits 2, 3, 4 -> 0x1Cu
        InitCloudRows(0x1Cu, isNight, true, 30);
        airCurrentIntervalTicks_ = 540;
        matchedSpecificLevel = true;
    } else if (k == "bayleaf_airport_daytime" || k == "bayleaf_airport_night" ||
               matchTowerFloor(28) || matchTowerFloor(29)) {
        InitMovingPlatformsPreset(4, isNight);
        // cloud_rows [1, 3, 5, 7] (1-based) -> 0-based bits 0, 2, 4, 6 -> 0x55u
        InitCloudRows(0x55u, isNight, true, 30);
        airCurrentIntervalTicks_ = 540;
        if (isNight) {
            enemySpawnRules_.push_back({"bat_mouse", 1200, 1, false});
        }
        matchedSpecificLevel = true;
    } else if (k == "spice_airship" || matchTowerFloor(30)) {
        InitMovingPlatformsPreset(5, true);
        // cloud_rows [1, 2, 6, 7] (1-based) -> 0-based bits 0, 1, 5, 6 -> 0x63u
        InitCloudRows(0x63u, true, true, 30);
        airCurrentIntervalTicks_ = 540;
        enemySpawnRules_.push_back({"bat_mouse", 1800, 2, false});
        matchedSpecificLevel = true;
    } else if (k == "pepper_floating_isle_daytime" || k == "pepper_floating_isle_night" ||
               matchTowerFloor(31) || matchTowerFloor(32)) {
        InitMovingPlatformsPreset(6, isNight);
        airCurrentIntervalTicks_ = 540;
        if (isNight) {
            enemySpawnRules_.push_back({"bat_mouse", 900, 1, false});
        }
        matchedSpecificLevel = true;
    } else if (k == "lilac_rainbow_daytime" || k == "lilac_rainbow_night" ||
               matchTowerFloor(33) || matchTowerFloor(34)) {
        InitMovingPlatformsPreset(7, isNight);
        airCurrentIntervalTicks_ = 540;
        if (isNight) {
            enemySpawnRules_.push_back({"bat_mouse", 1800, 3, false});
        }
        matchedSpecificLevel = true;
    } else if (k == "spices_central_isle" || matchTowerFloor(35)) {
        InitMovingPlatformsPreset(8, false);
        airCurrentIntervalTicks_ = 480;
        enemySpawnRules_.push_back({"bat_mouse", 1200, 1, false});
        matchedSpecificLevel = true;
    }

    // --- 4. Undersea Vortex (full_seawater + periodic vortex currents) ---
    if (k == "tuna_current" || k == "coral_current_daytime" || k == "coral_current_night" ||
        k == "arctic_bay_turbulence" || k == "arctic_bay_turbulence_warrior" ||
        k == "sea_anemone_current_daytime" || k == "sea_anemone_current_night" ||
        k == "tempura_vortex" || k == "tempura_vortex_warrior" ||
        mapId_ == "undersea_vortex" || mapId_ == "undersea") {
        underseaPressureActive_ = true;
        underseaVortexIntervalTicks_ = 360;
        matchedSpecificLevel = true;
    }

    // --- 5. Volcanic Ruins ---
    if (k == "kernel_waterfall") {
        enemySpawnRules_.push_back({"assault_mouse", 1800, 3, true});
        volcanicEruptionIntervalTicks_ = 840;
        matchedSpecificLevel = true;
    } else if (k == "hazelnut_waterfall") {
        enemySpawnRules_.push_back({"assault_mouse", 900, 3, true});
        volcanicEruptionIntervalTicks_ = 840;
        matchedSpecificLevel = true;
    } else if (k == "grape_jungle" || k == "blueberry_jungle") {
        mouseHoleSpawnIntervalTicks_ = 960;
        volcanicEruptionIntervalTicks_ = 780;
        matchedSpecificLevel = true;
    } else if (k == "milkshake_base" || k == "sundae_base") {
        if (fogPatches_.empty()) {
            EnableFog(4, 0x7Fu);
        }
        mouseHoleSpawnIntervalTicks_ = 900;
        volcanicEruptionIntervalTicks_ = 720;
        matchedSpecificLevel = true;
    }

    // --- 6. Explore Camp ---
    if (k == "ice_beer_bar_night") {
        EnableFog(6, 0x7Fu);
        campAmbushIntervalTicks_ = 1200;
        matchedSpecificLevel = true;
    } else if (k == "nut_platform_daytime" || k == "nut_platform_night" ||
               k == "camp_shop" || k == "camp_port") {
        faceCookieStartTicks_ = 3600;
        faceCookieIntervalTicks_ = 1800;
        faceCookieAmount_ = 1;
        faceCookieNight_ = isNight;
        campAmbushIntervalTicks_ = 1200;
        matchedSpecificLevel = true;
    } else if (k == "chiffon_camp_daytime" || k == "chiffon_camp_night" ||
               k == "ice_beer_bar_daytime") {
        campAmbushIntervalTicks_ = 1350;
        matchedSpecificLevel = true;
    }

    // --- 7. Desert Trip ---
    if (k == "aloe_dune_night") {
        tornadoRules_.push_back({8, 1, -1.0f, 0.0f, 50 * 60});
        tornadoRules_.push_back({8, 6, -1.0f, 0.0f, 50 * 60});
        matchedSpecificLevel = true;
    } else if (k == "cactus_basin_daytime") {
        EnableSandstorm(20.0f, 2, 15.0f, 30.0f);
        matchedSpecificLevel = true;
    } else if (k == "cactus_basin_night") {
        tornadoRules_.push_back({6, 3, -2.0f, -2.0f, 45 * 60});
        tornadoRules_.push_back({6, 3, -2.0f, 2.0f, 45 * 60});
        matchedSpecificLevel = true;
    } else if (k == "hippophae_oasis") {
        EnableSandstorm(60.0f, 2, 15.0f, 30.0f);
        tornadoRules_.push_back({8, 2, -1.0f, 0.0f, 50 * 60});
        tornadoRules_.push_back({8, 5, -1.0f, 0.0f, 50 * 60});
        matchedSpecificLevel = true;
    } else if (k == "lizard_gobi") {
        EnableSandstorm(20.0f, 3, 15.0f, 30.0f);
        tornadoRules_.push_back({4, 3, -2.0f, -2.0f, 40 * 60});
        tornadoRules_.push_back({4, 3, -2.0f, 2.0f, 40 * 60});
        tornadoRules_.push_back({4, 3, 2.0f, -2.0f, 40 * 60});
        tornadoRules_.push_back({4, 3, 2.0f, 2.0f, 40 * 60});
        matchedSpecificLevel = true;
    } else if (k == "fishbone_desert_daytime") {
        EnableSandstorm(20.0f, 4, 7.0f, 30.0f);
        matchedSpecificLevel = true;
    } else if (k == "fishbone_desert_night") {
        tornadoRules_.push_back({8, 1, -1.0f, 0.0f, 40 * 60});
        tornadoRules_.push_back({8, 3, -1.0f, 0.0f, 40 * 60});
        tornadoRules_.push_back({8, 5, -1.0f, 0.0f, 40 * 60});
        matchedSpecificLevel = true;
    } else if (k == "cucur_pyramid") {
        EnableSandstorm(20.0f, 4, 7.0f, 30.0f);
        tornadoRules_.push_back({4, 3, -2.0f, 0.0f, 35 * 60});
        tornadoRules_.push_back({4, 3, 2.0f, 0.0f, 35 * 60});
        tornadoRules_.push_back({4, 3, -2.0f, -2.0f, 35 * 60});
        tornadoRules_.push_back({4, 3, -2.0f, 2.0f, 35 * 60});
        tornadoRules_.push_back({4, 3, 2.0f, -2.0f, 35 * 60});
        tornadoRules_.push_back({4, 3, 2.0f, 2.0f, 35 * 60});
        matchedSpecificLevel = true;
    } else if (k == "aloe_dune_daytime") {
        tornadoRules_.push_back({8, 3, -1.2f, 0.0f, 45 * 60});
        matchedSpecificLevel = true;
    }

    // --- 7b. Snow Mountain (thunder_snowy) snowstorm events ---
    if (mapId_ == "thunder_snowy" && k == "olaf_ice_daytime") {
        EnableSnowstorm(5.0f);
        matchedSpecificLevel = true;
    }

    // --- 8. Chapter-level fallbacks for synthetic tests & custom Laboratory stages ---
    if (!matchedSpecificLevel) {
        if (mapId_ == "volcanic_island" || mapId_ == "volcanic" || mapId_ == "volcanic_ruins") {
            volcanicEruptionIntervalTicks_ = 600;
            mouseHoleSpawnIntervalTicks_ = 600;
            if (isNight && fogPatches_.empty()) {
                EnableFog(4, 0x7Fu);
            }
        } else if (mapId_ == "floating_island" || mapId_ == "floating") {
            airCurrentIntervalTicks_ = 360;
            if (ActiveWindTunnelCount() == 0 && mapCols_ >= 7 && mapRows_ >= 3) {
                SpawnWindTunnel(mapCols_ - 1, mapRows_ / 2, false);
            }
        } else if (mapId_ == "explore_camp" || mapId_ == "camp") {
            campAmbushIntervalTicks_ = 900;
            if (ActiveObstacleCount() == 0 && mapCols_ >= 6 && mapRows_ >= 3) {
                SpawnObstacle(mapCols_ - 3, mapRows_ / 2, 450.0f, false);
            }
        } else if (mapId_ == "desert_trip" || mapId_ == "desert") {
            if (sandstormState_ == SandstormCtrlState::Disabled) {
                EnableSandstorm(0.0f, 3, 12.0f, 30.0f);
            }
            tornadoRules_.push_back({std::max(0, mapCols_ - 1), mapRows_ / 2, -1.5f, 0.0f, 600});
            SpawnTornado(std::max(0, mapCols_ - 1), mapRows_ / 2, -1.5f, 0.0f);
        }
    }
}

// ============================================================================
// Simulation Step (60Hz)
// ============================================================================

void MapHazardSystem::Step(BattleWorld& world) {
    if (world.IsPaused() || world.GetOutcome() != BattleOutcome::InProgress) {
        return;
    }
    ++hazardTick_;

    StepGridTiles(world);
    StepVolcanicEvents(world);
    StepFog(world);
    StepFloatingIsland(world);
    StepUndersea(world);
    StepExploreCamp(world);
    StepDesert(world);
    StepSnow(world);
    StepPeriodicSpawners(world);
}

void MapHazardSystem::StepGridTiles(BattleWorld& world) {
    for (auto& t : tiles_) {
        if (!t.alive) continue;
        ++t.timer;

        switch (t.kind) {
            case GridTileKind::Lava: {
                RecordActiveLavaBoostCell(world, t.col, t.row);
                if (t.fromInitialObject) {
                    // Damage already executed by LavaMapObject::OnStep; update burn visual flag only.
                    t.activeVisual = false;
                    for (const auto& c : world.GetCards()) {
                        if (c && c->alive && c->gridCol == t.col && c->gridRow == t.row) {
                            t.activeVisual = true;
                            break;
                        }
                    }
                    if (!t.activeVisual) {
                        for (const auto& e : world.GetEnemies()) {
                            if (e && e->alive && e->gridCol == t.col && e->gridRow == t.row &&
                                e->feature != TargetFeature::Air) {
                                t.activeVisual = true;
                                break;
                            }
                        }
                    }
                } else {
                    if (GridCell* cell = world.GetCellMutable(t.col, t.row)) {
                        if (cell->terrain == TerrainType::Normal) {
                            cell->terrain = TerrainType::Lava;
                        }
                    }
                    StepLavaCellLogic(world, t.col, t.row, t.timer, t.activeVisual);
                }
                break;
            }

            case GridTileKind::Obstacle: {
                if (t.fromInitialObject) {
                    // Terrain is owned by ObstacleMapObject inside BattleWorld; sync alive flag.
                    if (const GridCell* cell = world.GetCell(t.col, t.row)) {
                        if (cell->terrain != TerrainType::Blocked) {
                            t.alive = false;
                        }
                    }
                } else {
                    if (!t.terrainClaimed) {
                        if (GridCell* cell = world.GetCellMutable(t.col, t.row)) {
                            t.savedTerrain = cell->terrain;
                            cell->terrain = TerrainType::Blocked;
                            t.terrainClaimed = true;
                        }
                    }
                    for (const auto& up : world.GetBullets()) {
                        BulletBase* b = up.get();
                        if (!b || !b->alive || !b->collidesObstacle) continue;
                        if (b->row == t.row && std::fabs(b->x - t.x) <= 46.0f) {
                            t.hp -= b->damage;
                            b->alive = false;
                            if (t.hp <= 0.0f) {
                                if (GridCell* cell = world.GetCellMutable(t.col, t.row)) {
                                    if (cell->terrain == TerrainType::Blocked) {
                                        cell->terrain = t.savedTerrain;
                                    }
                                }
                                BattleEventBus::Instance().EmitVfx("spr_place_effect", t.x, t.y, 1.8f, 20);
                                t.alive = false;
                                break;
                            }
                        }
                    }
                }
                break;
            }

            case GridTileKind::WindTunnel: {
                if (t.fromInitialObject) {
                    // Advance mirror animation state matching WindTunnelMapObject (480 idle / 50 act)
                    const int cyclePos = t.timer % 530;
                    t.state = (cyclePos >= 480) ? 1 : 0;
                } else {
                    StepWindTunnelLogic(world, t.row, t.x, t.timer, t.state,
                                        t.gustedEnemies, t.gustFramesLeft);
                }
                break;
            }

            case GridTileKind::MouseHole: {
                if (t.fromInitialObject) {
                    if (const GridCell* cell = world.GetCell(t.col, t.row)) {
                        if (!cell->hasHole) {
                            t.alive = false;
                            break;
                        }
                    }
                } else if (GridCell* cell = world.GetCellMutable(t.col, t.row)) {
                    cell->hasHole = true;
                }
                // Check if plugged by wooden_cork!
                EntityId corkId = kInvalidEntityId;
                for (const auto& up : world.GetCards()) {
                    const CardBase* c = up.get();
                    if (!c || !c->alive || c->hp <= 0.0f) continue;
                    if (c->gridCol == t.col && c->gridRow == t.row && c->cardId == "wooden_cork") {
                        corkId = c->id;
                        break;
                    }
                }
                if (corkId != kInvalidEntityId) {
                    if (GridCell* cell = world.GetCellMutable(t.col, t.row)) {
                        cell->hasHole = false;
                    }
                    BattleEventBus::Instance().EmitSfx("snd_wooden_cork", 0.85f);
                    BattleEventBus::Instance().EmitVfx("spr_place_effect", t.x, t.y, 1.7f, 20);
                    RemoveCardImmediately(world, world.FindCard(corkId));
                    t.alive = false;
                }
                if (!t.alive || t.fromInitialObject) break;
                if (t.timer == 300 || (t.timer > 300 && ((t.timer - 300) % 900) == 0)) {
                    const int variant = RandRange(0, 2);
                    const std::string mouseId = PickAvailableSurpriseMouse(world, variant);
                    world.SpawnEnemy(mouseId, t.row, t.x);
                }
                break;
            }

            case GridTileKind::Abyss: {
                if (GridCell* cell = world.GetCellMutable(t.col, t.row)) {
                    cell->terrain = TerrainType::Void;
                }
                if (!t.fromInitialObject) {
                    std::vector<EntityId> dropIds;
                    for (const auto& up : world.GetCards()) {
                        const CardBase* c = up.get();
                        if (!c || !c->alive || c->hp <= 0.0f) continue;
                        if (c->gridCol == t.col && c->gridRow == t.row &&
                            c->cardId != "player" && c->cardId != "cotton_candy" &&
                            c->layer != CardLayer::Floating && !c->invincible) {
                            dropIds.push_back(c->id);
                        }
                    }
                    for (EntityId cid : dropIds) {
                        RemoveCardImmediately(world, world.FindCard(cid));
                    }
                }
                break;
            }

            case GridTileKind::IceBlock: {
                if (!t.fromInitialObject) {
                    for (const auto& up : world.GetCards()) {
                        CardBase* c = up.get();
                        if (!c || !c->alive || c->hp <= 0.0f) continue;
                        if (std::abs(c->gridCol - t.col) <= 1 && std::abs(c->gridRow - t.row) <= 1) {
                            if (c->cardId == "brazier" || c->cardId == "brazier_taurus" ||
                                c->cardId == "small_fire" || c->cardId == "large_fire" ||
                                c->cardId == "oil_lamp" || c->cardId == "pizza_oven") {
                                t.hp -= 4.0f;
                            }
                        }
                        if (c->gridCol == t.col && c->gridRow == t.row && !c->invincible) {
                            c->iceTimer = std::max(c->iceTimer, 90);
                            c->isSlowdown = true;
                        }
                    }
                    if (t.hp <= 0.0f) {
                        BattleEventBus::Instance().EmitSfx("snd_mouse_unfreeze", 0.75f);
                        t.alive = false;
                    }
                }
                break;
            }
        }
    }

    tiles_.erase(std::remove_if(tiles_.begin(), tiles_.end(),
                                [](const TrackedGridTile& t) { return !t.alive; }),
                 tiles_.end());
    SyncWorldSurfaceSpeedBoosts(world);
}

void MapHazardSystem::StepVolcanicEvents(BattleWorld& world) {
    // 1. Periodic Mouse Hole emergence (Pudding Island / Volcanic Ruins)
    if (mouseHoleSpawnIntervalTicks_ > 0) {
        const int period = mouseHoleSpawnIntervalTicks_;
        if (hazardTick_ == 5u || (hazardTick_ > 5u && (hazardTick_ % static_cast<uint64_t>(period)) == 5u)) {
            const int minCol = std::min(4, std::max(0, world.GetCols() - 1));
            const int maxCol = std::max(minCol, world.GetCols() - 1);
            for (int n = 0; n < mouseHoleSpawnAmount_; ++n) {
                for (int attempt = 0; attempt < 40; ++attempt) {
                    const int c = RandRange(minCol, maxCol);
                    const int r = RandRange(0, std::max(0, world.GetRows() - 1));
                    const GridCell* cell = world.GetCell(c, r);
                    if (!cell || cell->terrain == TerrainType::Water ||
                        cell->terrain == TerrainType::Blocked ||
                        cell->terrain == TerrainType::Void || cell->hasHole) {
                        continue;
                    }
                    if (world.FindFrontmostCardInCell(c, r) != nullptr) {
                        continue;
                    }
                    SpawnMouseHole(c, r, false);
                    const WorldPos hp = CellCenterWorld(c, r);
                    BattleEventBus::Instance().EmitSfx("snd_place1", 0.65f);
                    BattleEventBus::Instance().EmitVfx("spr_place_effect", hp.x, hp.y + 12.0f, 1.6f, 20);
                    break;
                }
            }
        }
    }

    // 2. Volcanic fireball / eruption events
    if (volcanicEruptionIntervalTicks_ > 0 &&
        (hazardTick_ % static_cast<uint64_t>(volcanicEruptionIntervalTicks_)) == 0u) {
        const int targetCol = RandRange(std::min(2, std::max(0, world.GetCols() - 1)),
                                        std::max(0, world.GetCols() - 1));
        const int targetRow = RandRange(0, std::max(0, world.GetRows() - 1));
        SpawnVolcanicFireball(targetCol, targetRow);
    }

    for (auto& fb : fireballs_) {
        if (!fb.alive) continue;
        ++fb.timer;
        if (fb.state == 0) {
            fb.y -= 16.0f;
            if (fb.y <= -160.0f) {
                fb.state = 1;
            }
        } else if (fb.state == 1) {
            fb.y += 16.0f;
            if (fb.y >= fb.targetY) {
                fb.y = fb.targetY;
                fb.state = 2;
                fb.timer = 0;
                BattleEventBus::Instance().EmitSfx("snd_fire_hit", 0.72f);
                BattleEventBus::Instance().EmitVfx("spr_vajra_lava_effect", fb.x, fb.y - 24.0f, 1.8f, 30);

                if (!CellHasLavaProtector(world, fb.targetCol, fb.targetRow)) {
                    if (CardBase* hit = world.FindFrontmostCardInCell(fb.targetCol, fb.targetRow)) {
                        if (!hit->invincible && !IsLavaImmuneCardId(hit->cardId)) {
                            hit->OnDamaged(world, 45.0f);
                        }
                    }
                }
            }
        } else {
            if (fb.timer >= 24) {
                fb.alive = false;
            }
        }
    }
    fireballs_.erase(std::remove_if(fireballs_.begin(), fireballs_.end(),
                                    [](const VolcanicFireball& f) { return !f.alive; }),
                     fireballs_.end());

    // 3. Cheese Castle low-tide terrain transformation
    if (tideTargetWave_ > 0 && !tideTriggered_ && world.GetCurrentWave() >= tideTargetWave_) {
        tideTriggered_ = true;
        for (int r = 0; r < world.GetRows(); ++r) {
            for (int c = 0; c < world.GetCols(); ++c) {
                if (GridCell* cell = world.GetCellMutable(c, r)) {
                    if (cell->terrain == TerrainType::Water) {
                        cell->terrain = TerrainType::Normal;
                    }
                }
            }
        }
        std::vector<EntityId> plateIds;
        for (const auto& up : world.GetCards()) {
            const CardBase* c = up.get();
            if (c && c->alive && c->cardId == "wooden_plate") {
                plateIds.push_back(c->id);
            }
        }
        for (EntityId pid : plateIds) {
            RemoveCardImmediately(world, world.FindCard(pid));
        }
    }

    // 4. Mustard Cottage / Cheese Castle tentacle ambushes
    if (tentacleIntervalTicks_ > 0 && world.GetCurrentWave() >= 2 &&
        (hazardTick_ % static_cast<uint64_t>(tentacleIntervalTicks_)) == 5u) {
        TentacleHazard th{};
        th.col = RandRange(0, std::max(0, world.GetCols() - 1));
        th.row = RandRange(0, std::max(0, world.GetRows() - 1));
        const WorldPos wp = world.GridToWorld(th.col, th.row);
        th.x = wp.x;
        th.y = wp.y + 24.0f;
        th.state = 0;
        th.timer = 0;
        th.alive = true;
        tentacles_.push_back(th);
    }

    for (auto& th : tentacles_) {
        if (!th.alive) continue;
        ++th.timer;
        // Destroyed early if bullets in that row hit the emerging tentacle
        for (const auto& up : world.GetBullets()) {
            BulletBase* b = up.get();
            if (!b || !b->alive) continue;
            if (b->row == th.row && std::fabs(b->x - th.x) <= 44.0f && th.state < 3) {
                b->alive = false;
                th.state = 3;
                th.timer = 0;
                break;
            }
        }
        if (th.state == 0 && th.timer >= 25) {
            th.state = 1;
            th.timer = 0;
        } else if (th.state == 1 && th.timer >= 240) {
            th.state = 2;
            th.timer = 0;
        } else if (th.state == 2 && th.timer >= 55) {
            if (CardBase* c = world.FindFrontmostCardInCell(th.col, th.row)) {
                if (!c->invincible && c->layer != CardLayer::Base && c->cardId != "wooden_plate") {
                    c->OnDamaged(world, 120.0f);
                }
            }
            th.state = 3;
            th.timer = 0;
        } else if (th.state == 3 && th.timer >= 30) {
            th.alive = false;
        }
    }
    tentacles_.erase(std::remove_if(tentacles_.begin(), tentacles_.end(),
                                    [](const TentacleHazard& t) { return !t.alive; }),
                     tentacles_.end());
}

void MapHazardSystem::StepFog(BattleWorld& world) {
    // 0. Consume dynamically spawned fog map objects before the empty check so
    //    world.SpawnMapObject("fog", col, row) renders and reacts immediately.
    if (!g_pendingDynamicFog.empty()) {
        bool addedAny = false;
        for (const auto& cell : g_pendingDynamicFog) {
            const int col = cell.first;
            const int row = cell.second;
            if (!world.IsInsideGrid(col, row)) continue;
            bool exists = false;
            for (const auto& fp : fogPatches_) {
                if (fp.col == col && fp.row == row) {
                    exists = true;
                    break;
                }
            }
            if (exists) continue;
            const WorldPos wp = CellCenterWorld(col, row);
            FogPatch fp{};
            fp.col = col;
            fp.row = row;
            fp.homeX = wp.x + 10.0f;
            fp.x = fp.homeX;
            fp.y = wp.y - 12.0f;
            fp.alpha = 0.92f;
            fp.lightLevel = 0;
            fogPatches_.push_back(fp);
            addedAny = true;
        }
        g_pendingDynamicFog.clear();
        if (addedAny) {
            fogBlownAway_ = false;
        }
    }
    if (fogPatches_.empty()) return;

    // 1. Check active ventilation_fan blowing away fog
    int fanClearDuration = 0;
    for (const auto& up : world.GetCards()) {
        const CardBase* c = up.get();
        if (!c || !c->alive || c->hp <= 0.0f) continue;
        if (c->cardId == "ventilation_fan") {
            fanClearDuration = std::max(fanClearDuration, c->cycle > 0 ? c->cycle : 900);
        }
    }
    if (fanClearDuration > 0) {
        fogBlownAway_ = true;
        fogBlowTimer_ = std::max(fogBlowTimer_, std::max(600, fanClearDuration));
    } else if (fogBlownAway_) {
        --fogBlowTimer_;
        if (fogBlowTimer_ <= 0) {
            fogBlownAway_ = false;
            fogBlowTimer_ = 0;
        }
    }

    // 2. Collect active light sources (oil_lamp + warm fire/lantern cards)
    struct LampSource {
        int col = 0;
        int row = 0;
        int shape = 0;
        bool isOilLamp = true;
    };
    std::vector<LampSource> lamps;
    for (const auto& up : world.GetCards()) {
        const CardBase* c = up.get();
        if (!c || !c->alive || c->hp <= 0.0f) continue;
        if (c->cardId == "oil_lamp") {
            lamps.push_back({c->gridCol, c->gridRow, c->shape, true});
        } else if (c->cardId == "brazier" || c->cardId == "brazier_taurus" ||
                   c->cardId == "goblet_lamp" || c->cardId == "rabbit_lantern") {
            lamps.push_back({c->gridCol, c->gridRow, c->shape, false});
        }
    }

    // 3. Update fog patch reveal cutouts & horizontal wind drift
    for (auto& fp : fogPatches_) {
        int minDis = 10;
        for (const auto& l : lamps) {
            const int dis = std::abs(l.row - fp.row) + std::abs(l.col - fp.col);
            if (l.isOilLamp) {
                const int eff = (l.shape >= 1) ? 0 : dis;
                minDis = std::min(minDis, eff);
            } else {
                if (dis == 0) minDis = std::min(minDis, 3);
                else if (dis == 1) minDis = std::min(minDis, 4);
            }
        }

        if (minDis <= 3) {
            fp.lightLevel = 2;
        } else if (minDis == 4) {
            fp.lightLevel = 1;
        } else {
            fp.lightLevel = 0;
        }

        const float targetAlpha = (fp.lightLevel == 2) ? 0.0f
                                : (fp.lightLevel == 1) ? 0.75f
                                                       : 0.92f;
        if (fp.alpha > targetAlpha) {
            fp.alpha = std::max(targetAlpha, fp.alpha - 0.05f);
        } else if (fp.alpha < targetAlpha) {
            fp.alpha = std::min(targetAlpha, fp.alpha + 0.05f);
        }

        if (fogBlownAway_) {
            if (fp.x < fp.homeX + kLogicalWidth) {
                fp.x += 50.0f;
            }
        } else if (fp.x > fp.homeX) {
            fp.x = std::max(fp.homeX, fp.x - 3.0f);
        }
    }
}

void MapHazardSystem::StepFloatingIsland(BattleWorld& world) {
    // 1. Moving sky platforms carrying cards across floating chasms
    if (!platforms_.empty()) {
        auto syncPlatformTerrain = [&]() {
            std::vector<std::vector<bool>> covered(
                static_cast<size_t>(world.GetRows()),
                std::vector<bool>(static_cast<size_t>(world.GetCols()), false));
            for (const auto& p : platforms_) {
                const int sc = p.startCol + (p.axisX ? p.currentOffset : 0);
                const int sr = p.startRow + (p.axisX ? 0 : p.currentOffset);
                for (int c = sc; c < sc + p.widthCols; ++c) {
                    for (int r = sr; r < sr + p.lengthRows; ++r) {
                        if (world.IsInsideGrid(c, r)) {
                            covered[static_cast<size_t>(r)][static_cast<size_t>(c)] = true;
                        }
                    }
                }
            }
            for (int r = 0; r < world.GetRows(); ++r) {
                for (int c = 0; c < world.GetCols(); ++c) {
                    GridCell* cell = world.GetCellMutable(c, r);
                    if (!cell) continue;
                    if (covered[static_cast<size_t>(r)][static_cast<size_t>(c)]) {
                        if (cell->terrain == TerrainType::Void || cell->terrain == TerrainType::Blocked) {
                            cell->terrain = TerrainType::Normal;
                        }
                    } else if (r < static_cast<int>(rawVoidMask_.size()) &&
                               c < static_cast<int>(rawVoidMask_[static_cast<size_t>(r)].size()) &&
                               rawVoidMask_[static_cast<size_t>(r)][static_cast<size_t>(c)]) {
                        bool hasCard = false;
                        for (EntityId id : cell->cardLayers) {
                            if (id != kInvalidEntityId) {
                                hasCard = true;
                                break;
                            }
                        }
                        if (!hasCard && cell->terrain == TerrainType::Normal) {
                            cell->terrain = TerrainType::Void;
                        }
                    }
                }
            }
        };

        for (auto& p : platforms_) {
            if (!p.initializedOnWorld) {
                p.initializedOnWorld = true;
                p.prevX = p.x;
                p.prevY = p.y;
            }
            p.prevX = p.x;
            p.prevY = p.y;
            if (!p.moving) {
                ++p.idleTimer;
                if (p.idleTimer >= p.boundaryIdleTicks) {
                    p.idleTimer = 0;
                    p.moving = true;
                    p.moveProgress = 0.0f;
                }
            } else {
                float delta = p.moveSpeed;
                p.moveProgress += delta;
                bool finishedStep = false;
                if (p.moveProgress >= 1.0f) {
                    delta -= (p.moveProgress - 1.0f);
                    p.moveProgress = 1.0f;
                    finishedStep = true;
                }
                const float dx = p.axisX ? (delta * static_cast<float>(p.moveDirection) * kGridCellSizeX) : 0.0f;
                const float dy = p.axisX ? 0.0f : (delta * static_cast<float>(p.moveDirection) * kGridCellSizeY);
                const float oldLeft = p.x;
                const float oldTop = p.y;
                const float platW = static_cast<float>(p.widthCols) * kGridCellSizeX;
                const float platH = static_cast<float>(p.lengthRows) * kGridCellSizeY;
                p.x += dx;
                p.y += dy;

                // Carry cards & player character riding inside the platform bounds atomically
                struct MovedPlatformCard {
                    CardBase* card = nullptr;
                    int prevCol = 0;
                    int prevRow = 0;
                    int newCol = 0;
                    int newRow = 0;
                    int layerIdx = 0;
                };
                std::vector<MovedPlatformCard> movedCards;
                for (const auto& up : world.GetCards()) {
                    CardBase* c = up.get();
                    if (!c || !c->alive || c->hp <= 0.0f) continue;
                    if (c->x >= oldLeft - 4.0f && c->x <= oldLeft + platW + 4.0f &&
                        c->y >= oldTop - 4.0f && c->y <= oldTop + platH + 4.0f) {
                        const int prevCol = c->gridCol;
                        const int prevRow = c->gridRow;
                        c->x += dx;
                        c->y += dy;
                        const GridCoord ngc = world.WorldToGrid(c->x, c->y);
                        if (ngc.valid && (ngc.col != prevCol || ngc.row != prevRow)) {
                            movedCards.push_back({c, prevCol, prevRow, ngc.col, ngc.row,
                                                  static_cast<int>(c->layer)});
                        }
                    }
                }
                for (const auto& mc : movedCards) {
                    if (GridCell* oldCell = world.GetCellMutable(mc.prevCol, mc.prevRow)) {
                        if (oldCell->cardLayers[static_cast<size_t>(mc.layerIdx)] == mc.card->id) {
                            oldCell->cardLayers[static_cast<size_t>(mc.layerIdx)] = kInvalidEntityId;
                        }
                    }
                }
                for (const auto& mc : movedCards) {
                    if (GridCell* newCell = world.GetCellMutable(mc.newCol, mc.newRow)) {
                        newCell->cardLayers[static_cast<size_t>(mc.layerIdx)] = mc.card->id;
                    }
                    mc.card->gridCol = mc.newCol;
                    mc.card->gridRow = mc.newRow;
                    if (mc.newRow != mc.prevRow) {
                        mc.card->depth = -(static_cast<float>(mc.newRow) * 45.0f) -
                                         static_cast<float>(mc.layerIdx) * 2.0f;
                    }
                }

                if (finishedStep) {
                    p.currentOffset += p.moveDirection;
                    p.moveProgress = 0.0f;
                    if (std::abs(p.currentOffset) >= p.moveDistance || p.currentOffset == 0) {
                        p.moving = false;
                        p.moveDirection *= -1;
                    }
                }
            }
        }
        syncPlatformTerrain();
    }

    // 2. Drifting clouds & periodic sky-hole hazards
    if (cloudRowMask_ != 0u) {
        if (cloudHoleIntervalTicks_ > 0 &&
            (hazardTick_ % static_cast<uint64_t>(cloudHoleIntervalTicks_)) == 0u) {
            cloudHolePending_ = true;
        }
        if ((hazardTick_ % 480u) == 1u) {
            std::vector<int> activeRows;
            for (int r = 0; r < world.GetRows(); ++r) {
                if ((cloudRowMask_ & (1u << static_cast<unsigned>(r))) != 0u) {
                    activeRows.push_back(r);
                }
            }
            int holeRow = -1;
            if (cloudHolePending_ && !activeRows.empty()) {
                holeRow = activeRows[static_cast<size_t>(RandRange(0, static_cast<int>(activeRows.size()) - 1))];
                cloudHolePending_ = false;
            }
            for (int r : activeRows) {
                const WorldPos wp = world.GridToWorld(world.GetCols(), r);
                DriftingCloud dc{};
                dc.x = wp.x;
                dc.y = wp.y - 22.0f;
                dc.row = r;
                dc.variant = cloudSpawnCounter_ % 2;
                dc.alpha = 0.1f;
                dc.isNight = cloudIsNight_;
                dc.isHole = (r == holeRow);
                dc.isStatic = false;
                dc.alive = true;
                clouds_.push_back(dc);
            }
            ++cloudSpawnCounter_;
        }

        const float fadeOutX = world.GridToWorld(1, 0).x;
        for (auto& dc : clouds_) {
            if (!dc.alive || dc.isStatic) continue;
            dc.x -= 0.25f;
            if (dc.x > fadeOutX) {
                if (!dc.isHole && dc.alpha < 0.90f) {
                    dc.alpha = std::min(0.90f, dc.alpha + 0.05f);
                }
            } else {
                dc.alpha -= 0.06f;
                if (dc.alpha <= 0.0f) {
                    dc.alive = false;
                    continue;
                }
            }

            if (dc.isHole) {
                const GridCoord gc = world.WorldToGrid(dc.x, dc.y + 22.0f);
                if (gc.valid && gc.col > 1 && !CellHasLavaProtector(world, gc.col, gc.row)) {
                    std::vector<EntityId> dropIds;
                    for (const auto& up : world.GetCards()) {
                        const CardBase* c = up.get();
                        if (!c || !c->alive || c->hp <= 0.0f) continue;
                        if (c->gridCol == gc.col && c->gridRow == gc.row &&
                            !c->invincible && c->cardId != "player" &&
                            c->cardId != "cotton_candy" &&
                            c->layer != CardLayer::Floating) {
                            dropIds.push_back(c->id);
                        }
                    }
                    for (EntityId cid : dropIds) {
                        RemoveCardImmediately(world, world.FindCard(cid));
                    }
                    for (const auto& up : world.GetEnemies()) {
                        EnemyBase* e = up.get();
                        if (!e || !e->alive || e->hp <= 0.0f) continue;
                        if (e->gridCol == gc.col && e->gridRow == gc.row &&
                            !IsHeavyOrBossEnemy(*e) && e->feature != TargetFeature::Air) {
                            e->hp = 0.0f;
                            e->alive = false;
                        }
                    }
                }
            }
        }
        clouds_.erase(std::remove_if(clouds_.begin(), clouds_.end(),
                                     [](const DriftingCloud& c) { return !c.alive; }),
                      clouds_.end());
    }

    // 3. Periodic Floating Island air currents accelerating / shifting light airborne & lane mice
    if (airCurrentIntervalTicks_ > 0) {
        if ((hazardTick_ % static_cast<uint64_t>(airCurrentIntervalTicks_)) == 0u) {
            airCurrentActiveTicks_ = 75;
            airCurrentRow_ = RandRange(0, std::max(0, world.GetRows() - 1));
        }
        if (airCurrentActiveTicks_ > 0) {
            --airCurrentActiveTicks_;
            for (const auto& up : world.GetEnemies()) {
                EnemyBase* e = up.get();
                if (!e || !e->alive || e->hp <= 0.0f || IsHeavyOrBossEnemy(*e)) continue;
                if (e->feature == TargetFeature::Air || e->gridRow == airCurrentRow_) {
                    e->x -= 0.25f;
                    // Crosswind lane shift once near right side of board if adjacent lane is Normal
                    if (airCurrentActiveTicks_ == 36 && e->gridRow == airCurrentRow_ &&
                        e->x > kGridOffsetX + 5.0f * kGridCellSizeX) {
                        const int altRow = (airCurrentRow_ + 1 < world.GetRows())
                                               ? (airCurrentRow_ + 1)
                                               : std::max(0, airCurrentRow_ - 1);
                        const GridCell* dest = world.GetCell(std::clamp(e->gridCol, 0, world.GetCols() - 1), altRow);
                        if (dest && dest->terrain == TerrainType::Normal) {
                            e->gridRow = altRow;
                            e->y = world.GridToWorld(0, altRow).y;
                        }
                    }
                }
            }
        }
    }
}

void MapHazardSystem::StepUndersea(BattleWorld& world) {
    if (!underseaPressureActive_) return;

    const size_t expectedSize = static_cast<size_t>(world.GetRows() * world.GetCols());
    if (drowningCellFlags_.size() != expectedSize) {
        drowningCellFlags_.assign(expectedSize, 0u);
    } else {
        std::fill(drowningCellFlags_.begin(), drowningCellFlags_.end(), 0u);
    }

    // 1. Undersea oxygen / pressure decay on non-aquatic cards unless protected by soda_bubble
    const bool applyDecayTick = ((hazardTick_ % 60u) == 0u);
    std::vector<EntityId> decayIds;
    for (const auto& up : world.GetCards()) {
        const CardBase* c = up.get();
        if (!c || !c->alive || c->hp <= 0.0f) continue;
        if (!world.IsInsideGrid(c->gridCol, c->gridRow)) continue;
        if (IsUnderseaNativeCard(world, *c)) continue;
        if (CellHasSodaBubbleProtection(world, c->gridCol, c->gridRow)) continue;
        if (c->cardId == "player" && c->hp <= std::max(2.0f, 0.05f * c->maxHp)) continue;

        const size_t idx = static_cast<size_t>(c->gridRow * world.GetCols() + c->gridCol);
        if (idx < drowningCellFlags_.size()) {
            drowningCellFlags_[idx] = 1u;
        }
        if (applyDecayTick) {
            decayIds.push_back(c->id);
        }
    }
    for (EntityId cid : decayIds) {
        if (CardBase* c = world.FindCard(cid)) {
            c->OnDamaged(world, std::max(2.0f, 0.05f * c->maxHp));
        }
    }

    // 2. Periodic Undersea Vortex currents pushing enemies & bubbling bonus flames
    const int vortexPeriod = (underseaVortexIntervalTicks_ > 0) ? underseaVortexIntervalTicks_ : 360;
    if ((hazardTick_ % static_cast<uint64_t>(vortexPeriod)) == 0u) {
        const int row = RandRange(0, std::max(0, world.GetRows() - 1));
        const int col = RandRange(std::min(3, std::max(0, world.GetCols() - 1)),
                                  std::max(0, world.GetCols() - 1));
        const WorldPos wp = world.GridToWorld(col, row);
        UnderseaVortexPulse vp{};
        vp.row = row;
        vp.x = wp.x;
        vp.y = wp.y;
        vp.timer = 0;
        vp.duration = 90;
        vp.alive = true;
        vortexPulses_.push_back(vp);

        // Rising oxygen-flame bubble carried by the undersea current
        world.SpawnFlame(wp.x, std::min(kLogicalHeight - 60.0f, wp.y + 40.0f),
                         std::max(220.0f, wp.y - 36.0f), 25);
    }

    for (auto& vp : vortexPulses_) {
        if (!vp.alive) continue;
        ++vp.timer;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f || IsHeavyOrBossEnemy(*e)) continue;
            if (std::abs(e->gridRow - vp.row) <= 1 && std::fabs(e->x - vp.x) <= 220.0f) {
                // Swirling vortex current surges undersea enemies along the stream
                e->x -= 0.30f;
            }
        }
        if (vp.timer >= vp.duration) {
            vp.alive = false;
        }
    }
    vortexPulses_.erase(std::remove_if(vortexPulses_.begin(), vortexPulses_.end(),
                                       [](const UnderseaVortexPulse& v) { return !v.alive; }),
                        vortexPulses_.end());
}

void MapHazardSystem::StepExploreCamp(BattleWorld& world) {
    lastWorld_ = &world;
    auto spawnFaceCookieInAllowedCols = [&](bool isNightMode) -> bool {
        // Upstream v3.0.1 fix: face_cookie only spawns/breeds in cols 3 .. mapCols - 2
        // (never in the 9th column / 0-indexed col 8!).
        if (world.GetCols() < 2) return false;
        const int maxC = std::max(0, world.GetCols() - 2);
        const int minC = std::min(3, maxC);
        for (int tries = 0; tries < 30; ++tries) {
            const int c = RandRange(minC, maxC);
            const int r = RandRange(0, std::max(0, world.GetRows() - 1));
            const GridCell* cell = world.GetCell(c, r);
            if (!cell || cell->terrain == TerrainType::Blocked ||
                cell->terrain == TerrainType::Void ||
                world.FindFrontmostCardInCell(c, r) != nullptr) {
                continue;
            }
            bool occupied = false;
            for (const auto& existing : faceCookies_) {
                if (existing.alive && existing.col == c && existing.row == r) {
                    occupied = true;
                    break;
                }
            }
            if (occupied) continue;

            const WorldPos wp = world.GridToWorld(c, r);
            FaceCookieTotem fc{};
            fc.col = c;
            fc.row = r;
            fc.x = wp.x;
            fc.y = wp.y + 15.0f;
            fc.hp = 5000.0f;
            fc.maxHp = 5000.0f;
            fc.isNight = isNightMode;
            fc.alive = true;
            if (GridCell* mcell = world.GetCellMutable(c, r)) {
                if (mcell->terrain != TerrainType::Blocked) {
                    fc.savedTerrain = mcell->terrain;
                    mcell->terrain = TerrainType::Blocked;
                    fc.terrainClaimed = true;
                    fc.claimedCol = c;
                    fc.claimedRow = r;
                }
            }
            g_faceCookieSiphonedFlame[(c << 8) | r] = 0;
            faceCookies_.push_back(fc);
            return true;
        }
        return false;
    };

    // 1. Face Cookie totem spawning & flame-siphon mechanic (nut_platform_*)
    if (faceCookieIntervalTicks_ > 0 && hazardTick_ > static_cast<uint64_t>(faceCookieStartTicks_)) {
        const uint64_t elapsed = hazardTick_ - static_cast<uint64_t>(faceCookieStartTicks_);
        if ((elapsed % static_cast<uint64_t>(faceCookieIntervalTicks_)) == 5u) {
            for (int n = 0; n < faceCookieAmount_; ++n) {
                spawnFaceCookieInAllowedCols(faceCookieNight_);
            }
        }
    }

    int pendingBreedCount = 0;
    for (auto& fc : faceCookies_) {
        if (!fc.alive) continue;
        ++fc.timer;

        // Player bullets in the same row damage the Face Cookie totem
        for (const auto& up : world.GetBullets()) {
            BulletBase* b = up.get();
            if (!b || !b->alive || fc.state == 3) continue;
            if (b->row == fc.row && std::fabs(b->x - fc.x) <= 50.0f) {
                fc.hp -= b->damage;
                b->alive = false;
                if (fc.hp <= 0.0f) {
                    fc.hp = 0.0f;
                    fc.state = 3;
                    fc.timer = 0;
                    break;
                }
            }
        }

        if (fc.state == 0 && fc.timer >= 50) {
            fc.state = 1;
            fc.timer = 0;
        } else if (fc.state == 1 && fc.timer >= 480) {
            fc.state = 2;
            fc.timer = 0;
        } else if (fc.state == 2) {
            // Siphon nearby uncollected flames during active chant; breed at 500 collected flame!
            if ((fc.timer % 30) == 0) {
                const int siphoned = world.CollectFlamesNear(fc.x, fc.y, 220.0f);
                if (siphoned > 0) {
                    world.AddFlame(-siphoned);
                    const int key = (fc.col << 8) | fc.row;
                    int& pool = g_faceCookieSiphonedFlame[key];
                    pool += siphoned;
                    while (pool >= 500) {
                        pool -= 500;
                        ++pendingBreedCount;
                    }
                }
            }
            if (fc.timer >= 300) {
                fc.state = 1;
                fc.timer = 0;
            }
        } else if (fc.state == 3 && fc.timer >= 75) {
            if (fc.terrainClaimed) {
                if (GridCell* cell = world.GetCellMutable(fc.claimedCol, fc.claimedRow)) {
                    if (cell->terrain == TerrainType::Blocked) {
                        cell->terrain = fc.savedTerrain;
                    }
                }
                fc.terrainClaimed = false;
            }
            g_faceCookieSiphonedFlame.erase((fc.col << 8) | fc.row);
            fc.alive = false;
        }
    }
    for (int b = 0; b < pendingBreedCount; ++b) {
        spawnFaceCookieInAllowedCols(faceCookieNight_);
    }
    faceCookies_.erase(std::remove_if(faceCookies_.begin(), faceCookies_.end(),
                                      [](const FaceCookieTotem& f) { return !f.alive; }),
                       faceCookies_.end());

    // 2. Camp bush ambush events
    if (campAmbushIntervalTicks_ > 0 &&
        (hazardTick_ % static_cast<uint64_t>(campAmbushIntervalTicks_)) == 0u) {
        const int r = RandRange(0, std::max(0, world.GetRows() - 1));
        const GridCell* rowStart = world.GetCell(0, r);
        const bool waterRow = (rowStart != nullptr && rowStart->terrain == TerrainType::Water);
        std::string ambushId = waterRow ? "assault_mouse" : "explore_mouse";
        if (world.FindEnemyDef(ambushId) == nullptr &&
            !BehaviorRegistry::Instance().HasEnemy(ambushId)) {
            ambushId = PickAvailableSurpriseMouse(world, 0);
        }
        const int spawnCol = std::clamp(world.GetCols() - 2, 0, std::max(0, world.GetCols() - 1));
        const WorldPos wp = world.GridToWorld(spawnCol, r);
        world.SpawnEnemy(ambushId, r, wp.x);
    }
}

void MapHazardSystem::StepDesert(BattleWorld& world) {
    // 1. Periodic Desert Tornado spawners
    for (const auto& rule : tornadoRules_) {
        if (rule.intervalTicks <= 0) continue;
        const uint64_t period = static_cast<uint64_t>(rule.intervalTicks);
        if ((hazardTick_ % period) == (period - 5u)) {
            SpawnTornado(rule.startCol, rule.startRow, rule.xSpeedPx, rule.ySpeedPx);
        }
    }

    // Collect live parsnip_salad positions (5x5 protection + row/column tornado interception!)
    struct ParsnipGuard {
        int col = 0;
        int row = 0;
    };
    std::vector<ParsnipGuard> parsnips;
    for (const auto& up : world.GetCards()) {
        const CardBase* c = up.get();
        if (!c || !c->alive || c->hp <= 0.0f) continue;
        if (c->cardId == "parsnip_salad") {
            parsnips.push_back({c->gridCol, c->gridRow});
        }
    }

    auto isCardProtectedByParsnip = [&](int col, int row) -> bool {
        for (const auto& pg : parsnips) {
            if (pg.row == row || pg.col == col ||
                (std::abs(pg.row - row) <= 2 && std::abs(pg.col - col) <= 2)) {
                return true;
            }
        }
        return false;
    };

    auto isTornadoInterceptedByParsnip = [&](int tCol, int tRow) -> bool {
        for (const auto& pg : parsnips) {
            if (pg.row == tRow || pg.col == tCol ||
                (std::abs(pg.row - tRow) <= 2 && std::abs(pg.col - tCol) <= 2)) {
                return true;
            }
        }
        return false;
    };

    for (auto& th : tornadoes_) {
        if (!th.alive) continue;
        ++th.animTimer;
        if (th.animTimer >= 5) {
            th.animTimer = 0;
            th.animFrame = (th.animFrame + 1) % 12;
        }

        const int curCol = static_cast<int>(std::floor(th.gridColF));
        const int curRow = static_cast<int>(std::floor(th.gridRowF));

        if (th.state != TornadoState::Vanish && isTornadoInterceptedByParsnip(curCol, curRow)) {
            th.state = TornadoState::Vanish;
            th.neutralized = true;
            BattleEventBus::Instance().EmitVfx("spr_place_effect", th.x, th.y - 36.0f, 1.8f, 20);
        }

        if (th.state == TornadoState::Appear) {
            th.alpha = std::min(1.0f, th.alpha + 0.04f);
            if (th.alpha >= 1.0f) {
                th.state = TornadoState::Move;
            }
        } else if (th.state == TornadoState::Vanish) {
            th.alpha -= th.neutralized ? 0.10f : 0.04f;
            if (th.alpha <= 0.0f) {
                th.alpha = 0.0f;
                th.alive = false;
                continue;
            }
        } else {
            th.gridColF += th.xSpeedPx / kGridCellSizeX;
            th.gridRowF += th.ySpeedPx / kGridCellSizeY;
            const int mCol = static_cast<int>(std::floor(th.gridColF));
            const int mRow = static_cast<int>(std::floor(th.gridRowF));

            if (isTornadoInterceptedByParsnip(mCol, mRow)) {
                th.state = TornadoState::Vanish;
                th.neutralized = true;
                BattleEventBus::Instance().EmitVfx("spr_place_effect", th.x, th.y - 36.0f, 1.8f, 20);
            } else if (mCol < 0 || mCol >= world.GetCols() || mRow < 0 || mRow >= world.GetRows()) {
                th.state = TornadoState::Vanish;
            } else {
                // Sweep unprotected cards in (mCol, mRow) and (mCol, mRow - 1) after 3 contact frames
                std::vector<EntityId> touchedThisTick;
                std::vector<EntityId> toUprootIds;
                for (int dr = 0; dr < 2; ++dr) {
                    const int tr = mRow - dr;
                    if (tr < 0 || tr >= world.GetRows()) continue;
                    if (isCardProtectedByParsnip(mCol, tr)) continue;
                    for (const auto& up : world.GetCards()) {
                        const CardBase* c = up.get();
                        if (!c || !c->alive || c->hp <= 0.0f) continue;
                        if (c->gridCol != mCol || c->gridRow != tr) continue;
                        if (c->invincible || c->cardId == "player" ||
                            c->layer == CardLayer::Floating ||
                            c->cardId == "cotton_candy" ||
                            c->cardId == "parsnip_salad" || c->cardId == "wooden_cork" ||
                            c->cardId == "ventilation_fan") {
                            continue;
                        }
                        touchedThisTick.push_back(c->id);
                        const int frames = ++th.contactFrames[c->id];
                        if (frames >= 3) {
                            toUprootIds.push_back(c->id);
                        }
                    }
                }
                for (EntityId victimId : toUprootIds) {
                    th.contactFrames.erase(victimId);
                    if (CardBase* victim = world.FindCard(victimId)) {
                        BattleEventBus::Instance().EmitVfx("spr_place_effect", victim->x, victim->y, 1.7f, 20);
                        RemoveCardImmediately(world, victim);
                    }
                }
                for (auto it = th.contactFrames.begin(); it != th.contactFrames.end();) {
                    if (std::find(touchedThisTick.begin(), touchedThisTick.end(), it->first) ==
                        touchedThisTick.end()) {
                        it = th.contactFrames.erase(it);
                    } else {
                        ++it;
                    }
                }
            }
        }

        th.x = kGridOffsetX + (th.gridColF + 0.5f) * kGridCellSizeX;
        th.y = kGridOffsetY + (th.gridRowF + 0.9f) * kGridCellSizeY;
    }
    tornadoes_.erase(std::remove_if(tornadoes_.begin(), tornadoes_.end(),
                                    [](const TornadoHazard& t) { return !t.alive; }),
                     tornadoes_.end());

    // 2. Desert Sandstorm controller & ventilation_fan clear
    if (sandstormState_ != SandstormCtrlState::Disabled) {
        bool fanActive = false;
        for (const auto& up : world.GetCards()) {
            const CardBase* c = up.get();
            if (c && c->alive && c->hp > 0.0f && c->cardId == "ventilation_fan") {
                fanActive = true;
                break;
            }
        }

        if (fanActive && sandstormState_ != SandstormCtrlState::Blown) {
            sandstormState_ = SandstormCtrlState::Blown;
            sandstormTimer_ = sandstormRespawnDelayTicks_;
            for (auto& sc : sandstormCells_) {
                if (sc.alive && sc.state != 2) {
                    sc.state = 2;
                    sc.animFrame = 22;
                    sc.animTimer = 0;
                }
            }
        }

        if (sandstormState_ == SandstormCtrlState::Waiting) {
            ++sandstormTimer_;
            if (sandstormTimer_ >= sandstormInitDelayTicks_) {
                sandstormTimer_ = 0;
                sandstormState_ = SandstormCtrlState::Active;
                SpawnInitialSandstormColumns(sandstormInitCols_);
            }
        } else if (sandstormState_ == SandstormCtrlState::Active) {
            ++sandstormTimer_;
            if (sandstormTimer_ >= sandstormAdvanceIntervalTicks_) {
                sandstormTimer_ = 0;
                if (sandstormLeftCol_ > 0) {
                    --sandstormLeftCol_;
                    SpawnSandstormColumn(sandstormLeftCol_);
                }
            }

            // Apply sandstorm blind/slow grit to non-protected cards in active sandstorm columns
            for (const auto& up : world.GetCards()) {
                CardBase* c = up.get();
                if (!c || !c->alive || c->hp <= 0.0f || c->invincible) continue;
                if (c->gridCol >= sandstormLeftCol_ && c->cardId != "parsnip_salad" &&
                    c->cardId != "ventilation_fan" && !isCardProtectedByParsnip(c->gridCol, c->gridRow)) {
                    c->iceTimer = std::max(c->iceTimer, 12);
                    c->isSlowdown = true;
                }
            }
            for (const auto& up : world.GetEnemies()) {
                EnemyBase* e = up.get();
                if (!e || !e->alive || e->hp <= 0.0f || e->isFrozen || e->isStun) continue;
                if (e->gridCol >= sandstormLeftCol_) {
                    e->x -= 0.06f;
                }
            }
        } else if (sandstormState_ == SandstormCtrlState::Blown) {
            if (!fanActive) {
                --sandstormTimer_;
                if (sandstormTimer_ <= 0) {
                    sandstormTimer_ = 0;
                    sandstormState_ = SandstormCtrlState::Active;
                    SpawnInitialSandstormColumns(sandstormInitCols_);
                }
            }
        }

        // Advance 30-frame sandstorm cell sprites (0..6 appear, 7..21 loop, 22..29 vanish)
        for (auto& sc : sandstormCells_) {
            if (!sc.alive) continue;
            ++sc.animTimer;
            if (sc.animTimer >= 5) {
                sc.animTimer = 0;
                ++sc.animFrame;
                if (sc.state == 0 && sc.animFrame > 6) {
                    sc.state = 1;
                    sc.animFrame = 7;
                } else if (sc.state == 1 && sc.animFrame > 21) {
                    sc.animFrame = 7;
                } else if (sc.state == 2 && sc.animFrame > 29) {
                    sc.alive = false;
                }
            }
        }
        sandstormCells_.erase(std::remove_if(sandstormCells_.begin(), sandstormCells_.end(),
                                             [](const SandstormCell& s) { return !s.alive; }),
                              sandstormCells_.end());
    }
}

void MapHazardSystem::StepSnow(BattleWorld& world) {
    // 0. Consume dynamic "snowstorm" map object requests.
    if (!g_pendingDynamicSnowstorms.empty()) {
        for (const auto& cell : g_pendingDynamicSnowstorms) {
            if (!world.IsInsideGrid(cell.first, cell.second)) continue;
            SpawnSnowstorm(cell.first, cell.second);
        }
        g_pendingDynamicSnowstorms.clear();
    }

    // 1. Periodic snowstorm event (thunder_snowy / olaf_ice_daytime default 5s).
    if (snowstormIntervalTicks_ > 0) {
        ++snowstormTimer_;
        const int period = snowstormIntervalTicks_;
        if ((snowstormTimer_ % period) == (period - 1)) {
            const int colMin = 2;
            const int colMax = world.GetCols() - 3;
            const int rowMin = 2;
            const int rowMax = world.GetRows() - 3;
            if (colMax >= colMin && rowMax >= rowMin) {
                const int col = RandRange(colMin, colMax);
                const int row = RandRange(rowMin, rowMax);
                SpawnSnowstorm(col, row);
            }
        }
    }

    // 2. Advance active snowstorms; freeze/slow 5x5 cards after the animation ends.
    for (auto& s : snowstorms_) {
        if (!s.alive) continue;
        ++s.timer;
        if (s.timer >= kSnowstormSpriteFrames * kSnowstormAnimDelay + 1) {
            for (const auto& up : world.GetCards()) {
                CardBase* c = up.get();
                if (!c || !c->alive || c->hp <= 0.0f) continue;
                if (c->cardId == "player" || c->layer == CardLayer::Floating || c->invincible) {
                    continue;
                }
                if (std::abs(c->gridCol - s.col) <= 2 && std::abs(c->gridRow - s.row) <= 2) {
                    c->frozenTimer = std::max(c->frozenTimer, 60 * 60);
                    c->iceTimer = std::max(c->iceTimer, 120 * 60);
                }
            }
            s.alive = false;
        }
    }
    snowstorms_.erase(std::remove_if(snowstorms_.begin(), snowstorms_.end(),
                                     [](const SnowstormHazard& s) { return !s.alive; }),
                      snowstorms_.end());
}

void MapHazardSystem::StepPeriodicSpawners(BattleWorld& world) {
    for (const auto& rule : enemySpawnRules_) {
        if (rule.intervalTicks <= 0) continue;
        const uint64_t period = static_cast<uint64_t>(rule.intervalTicks);
        if ((hazardTick_ % period) != (period - 1u)) continue;

        for (int n = 0; n < rule.amount; ++n) {
            if (rule.requireWater) {
                for (int tries = 0; tries < 30; ++tries) {
                    const int c = RandRange(std::min(4, std::max(0, world.GetCols() - 1)),
                                            std::max(0, world.GetCols() - 1));
                    const int r = RandRange(0, std::max(0, world.GetRows() - 1));
                    const GridCell* cell = world.GetCell(c, r);
                    if (cell && cell->terrain == TerrainType::Water) {
                        const WorldPos wp = world.GridToWorld(c, r);
                        world.SpawnEnemy(rule.enemyId, r, wp.x + 10.0f);
                        break;
                    }
                }
            } else {
                const int r = RandRange(0, std::max(0, world.GetRows() - 1));
                const int c = RandRange(std::min(3, std::max(0, world.GetCols() - 1)),
                                        std::max(0, world.GetCols() - 1));
                const WorldPos wp = world.GridToWorld(c, r);
                std::string spawnId = rule.enemyId;
                if (world.FindEnemyDef(spawnId) == nullptr &&
                    !BehaviorRegistry::Instance().HasEnemy(spawnId)) {
                    spawnId = PickAvailableSurpriseMouse(world, 0);
                }
                world.SpawnEnemy(spawnId, r, wp.x + 10.0f);
            }
        }
    }
}

// ============================================================================
// Rendering
// ============================================================================

void MapHazardSystem::Render(IRenderBackend* renderer, SpriteAtlasManager* sprites, uint64_t tick,
                             float renderAlpha) const {
    if (renderer == nullptr) return;
    const float safeAlpha = std::clamp(renderAlpha, 0.0f, 1.0f);
    auto fadeColor = [safeAlpha](ColorRGBA c) {
        c.a = std::clamp(c.a * safeAlpha, 0.0f, 1.0f);
        return c;
    };

    auto submitQuad = [&](float cx, float cy, float w, float h, ColorRGBA col, float depth,
                          float radius = 0.0f) {
        col = fadeColor(col);
        SpriteDrawCmd cmd{};
        cmd.x = cx - w * 0.5f;
        cmd.y = cy - h * 0.5f;
        cmd.w = w;
        cmd.h = h;
        cmd.originX = 0.0f;
        cmd.originY = 0.0f;
        cmd.color = col;
        cmd.depth = depth;
        if (radius > 0.5f) {
            cmd.shader = ShaderMode::ClipRRect;
            cmd.param0 = cmd.x;
            cmd.param1 = cmd.y;
            cmd.param2 = w;
            cmd.param3 = h;
            cmd.param4 = radius;
        }
        renderer->Submit(cmd);
    };

    // 1. Floating Island moving platforms (below cards, above sky background, sub-tick interpolated)
    for (const auto& p : platforms_) {
        const float interpX = p.initializedOnWorld ? (p.prevX + (p.x - p.prevX) * safeAlpha) : p.x;
        const float interpY = p.initializedOnWorld ? (p.prevY + (p.y - p.prevY) * safeAlpha) : p.y;
        const float px = interpX + p.drawOffsetX;
        const float py = interpY + p.drawOffsetY;
        const bool drew = (sprites != nullptr && !p.spriteName.empty() &&
                           sprites->DrawSprite(p.spriteName, 0, px, py, 1.0f, 1.0f, 0.0f,
                                               fadeColor(ColorRGBA::White()), 242.0f));
        if (!drew) {
            const float pw = static_cast<float>(p.widthCols) * kGridCellSizeX;
            const float ph = static_cast<float>(p.lengthRows) * kGridCellSizeY;
            submitQuad(interpX + pw * 0.5f, interpY + ph * 0.5f, pw - 4.0f, ph - 4.0f,
                       ColorRGBA{0.58f, 0.44f, 0.28f, 0.90f}, 242.0f, 10.0f);
        }
    }

    // 2. Drifting & static Floating Island clouds
    for (const auto& dc : clouds_) {
        if (!dc.alive || dc.alpha <= 0.01f) continue;
        const std::string spr = dc.isNight ? "spr_cloud_night" : "spr_cloud_daytime";
        const ColorRGBA tint = dc.isHole
                                   ? ColorRGBA{0.32f, 0.28f, 0.42f, std::min(0.85f, dc.alpha + 0.35f)}
                                   : ColorRGBA{1.0f, 1.0f, 1.0f, dc.alpha};
        const float depth = 236.0f + static_cast<float>(dc.variant);
        if (sprites == nullptr ||
            !sprites->DrawSprite(spr, dc.variant % 2, dc.x, dc.y, 1.8f, 1.8f, 0.0f, tint, depth)) {
            submitQuad(dc.x, dc.y, 110.0f, 78.0f, tint, depth, 24.0f);
        }
    }

    // 2b. Snail Mouse 30-second ground mucus pools (spr_snail_mouse_mucus, 1.8x, frames 0..5 then hold 5 + fade)
    for (const auto& mv : g_activeMucusVisuals) {
        if (mv.alpha <= 0.01f) continue;
        const float mucusDepth = 200.0f - static_cast<float>(mv.row) * 20.0f + 26.0f;
        const ColorRGBA mucusTint = fadeColor(ColorRGBA{1.0f, 1.0f, 1.0f, mv.alpha});
        if (sprites == nullptr ||
            !sprites->DrawSprite("spr_snail_mouse_mucus", std::clamp(mv.frame, 0, 5),
                                 mv.x, mv.y, 1.8f, 1.8f, 0.0f, mucusTint, mucusDepth)) {
            submitQuad(mv.x, mv.y, kGridCellSizeX * 0.86f, kGridCellSizeY * 0.56f,
                       ColorRGBA{0.76f, 0.90f, 0.42f, 0.52f * mv.alpha}, mucusDepth, 16.0f);
        }
    }

    // 3. Grid map objects (lava, obstacles, wind tunnels, mouse holes, abyss, ice blocks)
    for (const auto& t : tiles_) {
        if (!t.alive) continue;
        const float rowBaseDepth = 200.0f - static_cast<float>(t.row) * 20.0f;

        switch (t.kind) {
            case GridTileKind::Lava: {
                const float pulse = 0.5f + 0.5f * std::sin(static_cast<float>(tick + t.col * 19 + t.row * 31) * 0.09f);
                submitQuad(t.x, t.y, kGridCellSizeX - 10.0f, kGridCellSizeY - 10.0f,
                           ColorRGBA{0.98f, 0.32f + 0.14f * pulse, 0.06f, 0.40f + 0.14f * pulse},
                           rowBaseDepth + 28.0f, 14.0f);
                if (t.activeVisual) {
                    const int f = static_cast<int>((tick / 5u) % 8u);
                    if (sprites == nullptr ||
                        !sprites->DrawSprite("spr_lava_burn_effect", f, t.x, t.y + 15.0f,
                                             1.8f, 1.8f, 0.0f, ColorRGBA::White(), rowBaseDepth - 6.0f)) {
                        submitQuad(t.x, t.y + 10.0f, 68.0f, 32.0f,
                                   ColorRGBA{1.0f, 0.58f, 0.12f, 0.85f}, rowBaseDepth - 6.0f, 8.0f);
                    }
                }
                break;
            }

            case GridTileKind::Obstacle: {
                const float crateDepth = rowBaseDepth - 2.0f;
                submitQuad(t.x, t.y + 4.0f, kGridCellSizeX * 0.74f, kGridCellSizeY * 0.68f,
                           ColorRGBA{0.38f, 0.27f, 0.16f, 0.82f}, crateDepth, 12.0f);
                submitQuad(t.x, t.y + 2.0f, kGridCellSizeX * 0.64f, kGridCellSizeY * 0.56f,
                           ColorRGBA{0.55f, 0.40f, 0.24f, 0.86f}, crateDepth - 0.5f, 9.0f);
                if (t.hp < t.maxHp && t.maxHp > 1.0f) {
                    const float ratio = std::clamp(t.hp / t.maxHp, 0.0f, 1.0f);
                    submitQuad(t.x, t.y - 36.0f, 54.0f, 6.0f,
                               ColorRGBA{0.08f, 0.08f, 0.08f, 0.75f}, crateDepth - 1.5f, 3.0f);
                    submitQuad(t.x - (1.0f - ratio) * 25.0f, t.y - 36.0f, 50.0f * ratio, 4.0f,
                               ColorRGBA{0.95f, 0.68f, 0.22f, 0.92f}, crateDepth - 2.0f, 2.0f);
                }
                break;
            }

            case GridTileKind::WindTunnel: {
                const int frame = (t.state == 1)
                                      ? (9 + static_cast<int>((tick / 4u) % 10u))
                                      : static_cast<int>((tick / 5u) % 9u);
                const float wtDepth = rowBaseDepth + 24.0f;
                if (sprites == nullptr ||
                    !sprites->DrawSprite("spr_wind_tunnel", frame, t.x, t.y - 12.0f,
                                         1.8f, 1.8f, 0.0f, ColorRGBA::White(), wtDepth)) {
                    submitQuad(t.x, t.y, 82.0f, 76.0f,
                               (t.state == 1) ? ColorRGBA{0.62f, 0.95f, 1.0f, 0.72f}
                                              : ColorRGBA{0.52f, 0.78f, 0.90f, 0.42f},
                               wtDepth, 18.0f);
                }
                break;
            }

            case GridTileKind::MouseHole: {
                const int frame = (t.timer < 45) ? std::min(8, t.timer / 5) : 8;
                const float emergeProgress = (t.timer < 45)
                                                 ? std::clamp(static_cast<float>(t.timer) / 45.0f, 0.35f, 1.0f)
                                                 : 1.0f;
                const float mhScale = 1.8f * (0.85f + 0.15f * emergeProgress);
                const ColorRGBA mhTint = fadeColor(ColorRGBA{1.0f, 1.0f, 1.0f, emergeProgress});
                const float mhDepth = rowBaseDepth + 25.0f;
                if (sprites == nullptr ||
                    !sprites->DrawSprite("spr_mouse_hole", frame, t.x, t.y + 18.0f,
                                         mhScale, mhScale, 0.0f, mhTint, mhDepth)) {
                    submitQuad(t.x, t.y + 12.0f, 64.0f, 48.0f,
                               ColorRGBA{0.18f, 0.12f, 0.08f, 0.88f * emergeProgress}, mhDepth, 20.0f);
                }
                break;
            }

            case GridTileKind::Abyss: {
                submitQuad(t.x, t.y, kGridCellSizeX - 8.0f, kGridCellSizeY - 8.0f,
                           ColorRGBA{0.05f, 0.06f, 0.13f, 0.76f}, rowBaseDepth + 30.0f, 14.0f);
                break;
            }

            case GridTileKind::IceBlock: {
                submitQuad(t.x, t.y, kGridCellSizeX * 0.80f, kGridCellSizeY * 0.80f,
                           ColorRGBA{0.62f, 0.90f, 1.0f, 0.54f}, rowBaseDepth - 7.0f, 12.0f);
                break;
            }
        }
    }

    // 4. Explore Camp Face Cookie totems & Volcanic tentacles
    for (const auto& fc : faceCookies_) {
        if (!fc.alive) continue;
        const std::string spr = fc.isNight ? "spr_face_cookie_night" : "spr_face_cookie_daytime";
        const bool hurt = (fc.maxHp > 0.0f && fc.hp <= fc.maxHp * 0.5f);
        int frame = (hurt ? 31 : 10) + ((fc.timer / 5) % 10);
        float fcAlpha = 1.0f;
        if (fc.state == 0) {
            frame = std::min(9, fc.timer / 5);
        } else if (fc.state == 2) {
            frame = (hurt ? 41 : 20) + ((fc.timer / 5) % 11);
        } else if (fc.state == 3) {
            frame = 52 + std::min(14, fc.timer / 5);
            if (fc.timer > 55) {
                fcAlpha = std::clamp(1.0f - static_cast<float>(fc.timer - 55) / 20.0f, 0.0f, 1.0f);
            }
        }
        const float depth = 196.0f - static_cast<float>(fc.row) * 20.0f;
        const ColorRGBA fcTint = fadeColor(ColorRGBA{1.0f, 1.0f, 1.0f, fcAlpha});
        if (sprites == nullptr ||
            !sprites->DrawSprite(spr, frame, fc.x, fc.y, 1.25f, 1.25f, 0.0f, fcTint, depth)) {
            submitQuad(fc.x, fc.y, 84.0f, 88.0f, ColorRGBA{0.82f, 0.62f, 0.34f, 0.90f * fcAlpha}, depth, 18.0f);
        }
    }

    for (const auto& th : tentacles_) {
        if (!th.alive) continue;
        const float depth = 192.0f - static_cast<float>(th.row) * 20.0f;
        if (th.state == 3) {
            const int f = std::min(5, th.timer / 5);
            if (sprites == nullptr ||
                !sprites->DrawSprite("spr_pink_paul_tentacle_drop", f, th.x, th.y, 1.6f, 1.6f, 0.0f,
                                     fadeColor(ColorRGBA::White()), depth)) {
                submitQuad(th.x, th.y, 56.0f, 70.0f, ColorRGBA{0.88f, 0.42f, 0.68f, 0.55f}, depth, 14.0f);
            }
        } else {
            int f = 5 + ((th.timer / 5) % 12);
            if (th.state == 0) f = std::min(4, th.timer / 5);
            else if (th.state == 2) f = 24 + std::min(11, th.timer / 5);
            if (sprites == nullptr ||
                !sprites->DrawSprite("spr_pink_paul_tentacle", f, th.x, th.y, 1.6f, 1.6f, 0.0f,
                                     fadeColor(ColorRGBA::White()), depth)) {
                submitQuad(th.x, th.y, 56.0f, 84.0f, ColorRGBA{0.92f, 0.45f, 0.72f, 0.85f}, depth, 14.0f);
            }
        }
    }

    // 5. Volcanic fireballs & impact craters
    for (const auto& fb : fireballs_) {
        if (!fb.alive) continue;
        if (fb.state < 2) {
            const int frame = (fb.state == 0) ? 0 : 1;
            if (sprites == nullptr ||
                !sprites->DrawSprite("spr_vajra_lava", frame, fb.x, fb.y, 1.8f, 1.8f, 0.0f,
                                     ColorRGBA::White(), -25.0f)) {
                submitQuad(fb.x, fb.y, 64.0f, 76.0f, ColorRGBA{1.0f, 0.45f, 0.08f, 0.92f}, -25.0f, 22.0f);
            }
        } else {
            const float alpha = std::clamp(1.0f - static_cast<float>(fb.timer) / 24.0f, 0.0f, 1.0f);
            const float depth = 188.0f - static_cast<float>(fb.targetRow) * 20.0f;
            if (sprites == nullptr ||
                !sprites->DrawSprite("spr_vajra_lava_effect", 0, fb.x, fb.y - 20.0f, 1.8f, 1.8f, 0.0f,
                                     ColorRGBA{1.0f, 1.0f, 1.0f, alpha}, depth)) {
                submitQuad(fb.x, fb.y, 88.0f, 62.0f, ColorRGBA{1.0f, 0.36f, 0.06f, alpha}, depth, 20.0f);
            }
        }
    }

    // 6. Undersea Vortex atmospheric tint, drowning bubbles, & swirling currents
    if (underseaPressureActive_) {
        // Subtle undersea water-column veil (below flames & HUD)
        submitQuad(kGridOffsetX + static_cast<float>(mapCols_) * kGridCellSizeX * 0.5f,
                   kGridOffsetY + static_cast<float>(mapRows_) * kGridCellSizeY * 0.5f,
                   static_cast<float>(mapCols_) * kGridCellSizeX + 80.0f,
                   static_cast<float>(mapRows_) * kGridCellSizeY + 40.0f,
                   ColorRGBA{0.08f, 0.42f, 0.72f, 0.10f}, -28.0f, 16.0f);

        // Ambient rising undersea bubbles
        for (int i = 0; i < 10; ++i) {
            const float bx = kGridOffsetX + 60.0f + static_cast<float>((i * 103) % 920) +
                             std::sin(static_cast<float>(tick + i * 37) * 0.05f) * 14.0f;
            const float phase = std::fmod(static_cast<float>(tick * 1.3 + i * 97), 780.0f);
            const float by = kGridOffsetY + 760.0f - phase;
            const float sz = 12.0f + static_cast<float>((i % 3) * 5);
            submitQuad(bx, by, sz, sz, ColorRGBA{0.68f, 0.94f, 1.0f, 0.32f}, -29.0f, sz * 0.5f);
        }

        // Drowning bubble effect on unprotected non-aquatic cards
        const int drownFrame = static_cast<int>((tick / 5u) % 12u);
        for (int r = 0; r < mapRows_; ++r) {
            for (int c = 0; c < mapCols_; ++c) {
                const size_t idx = static_cast<size_t>(r * mapCols_ + c);
                if (idx >= drowningCellFlags_.size() || drowningCellFlags_[idx] == 0u) continue;
                const WorldPos wp = CellCenterWorld(c, r);
                const float depth = 189.0f - static_cast<float>(r) * 20.0f;
                if (sprites == nullptr ||
                    !sprites->DrawSprite("spr_drown_effect", drownFrame, wp.x + 15.0f, wp.y + 22.0f,
                                         1.8f, 1.8f, 0.0f, ColorRGBA::White(), depth)) {
                    submitQuad(wp.x + 14.0f, wp.y - 10.0f, 26.0f, 26.0f,
                               ColorRGBA{0.55f, 0.88f, 1.0f, 0.72f}, depth, 13.0f);
                }
            }
        }

        for (const auto& vp : vortexPulses_) {
            if (!vp.alive) continue;
            const float progress = static_cast<float>(vp.timer) / static_cast<float>(std::max(1, vp.duration));
            const float alpha = 0.42f * (1.0f - progress);
            submitQuad(vp.x - progress * 90.0f, vp.y, 180.0f, 74.0f,
                       ColorRGBA{0.35f, 0.86f, 1.0f, alpha}, 218.0f - static_cast<float>(vp.row) * 20.0f, 36.0f);
        }
    }

    // 7. Floating Island active crosswind streak
    if (airCurrentActiveTicks_ > 0) {
        const WorldPos wp = CellCenterWorld(mapCols_ / 2, airCurrentRow_);
        const float alpha = std::min(0.28f, static_cast<float>(airCurrentActiveTicks_) * 0.005f);
        submitQuad(wp.x, wp.y, static_cast<float>(mapCols_) * kGridCellSizeX, 46.0f,
                   ColorRGBA{0.82f, 0.96f, 1.0f, alpha}, -26.0f, 22.0f);
    }

    // 8. Desert Tornadoes (sub-tick interpolated position + smooth fade)
    for (const auto& th : tornadoes_) {
        if (!th.alive || th.alpha <= 0.01f) continue;
        const float subX = (th.state == TornadoState::Move) ? (th.x + th.xSpeedPx * (safeAlpha - 1.0f)) : th.x;
        const float subY = (th.state == TornadoState::Move) ? (th.y + th.ySpeedPx * (safeAlpha - 1.0f)) : th.y;
        const ColorRGBA tint = fadeColor(th.neutralized
                                             ? ColorRGBA{0.78f, 0.98f, 0.78f, th.alpha}
                                             : ColorRGBA{1.0f, 1.0f, 1.0f, th.alpha});
        if (sprites == nullptr ||
            !sprites->DrawSprite("spr_desert_tornado", th.animFrame % 12, subX, subY,
                                 1.8f, 1.8f, 0.0f, tint, -34.0f)) {
            submitQuad(subX, subY - 70.0f, 96.0f, 156.0f,
                       ColorRGBA{0.84f, 0.70f, 0.46f, th.alpha * 0.85f}, -34.0f, 34.0f);
        }
    }

    // 9. Desert Sandstorm veil (smooth appear/vanish alpha envelope)
    if (!sandstormCells_.empty()) {
        for (const auto& sc : sandstormCells_) {
            if (!sc.alive) continue;
            float cellAlpha = 0.90f;
            if (sc.state == 0) {
                cellAlpha = 0.30f + 0.60f * std::clamp(static_cast<float>(sc.animFrame + 1) / 7.0f, 0.0f, 1.0f);
            } else if (sc.state == 2) {
                cellAlpha = 0.90f * std::clamp(1.0f - static_cast<float>(sc.animFrame - 22) / 8.0f, 0.0f, 1.0f);
            }
            const ColorRGBA sandTint = fadeColor(ColorRGBA{1.0f, 0.96f, 0.86f, cellAlpha});
            if (sprites == nullptr ||
                !sprites->DrawSprite("spr_desert_sandstorm", sc.animFrame % 30, sc.x, sc.y,
                                     1.8f, 1.8f, 0.0f, sandTint, -36.0f)) {
                submitQuad(sc.x, sc.y, kGridCellSizeX + 12.0f, kGridCellSizeY + 12.0f,
                           ColorRGBA{0.83f, 0.67f, 0.40f, cellAlpha * 0.80f}, -36.0f, 18.0f);
            }
        }
    }

    // 10. Fog overlay patches with smooth oil_lamp reveal cutouts & blow-away easing!
    if (!fogPatches_.empty()) {
        for (const auto& fp : fogPatches_) {
            if (fp.x > kLogicalWidth + 160.0f) continue;
            const float blowFade = std::clamp(
                1.0f - std::max(0.0f, fp.x - fp.homeX) / static_cast<float>(kLogicalWidth),
                0.0f, 1.0f);
            const float effAlpha = fp.alpha * blowFade;
            if (effAlpha <= 0.02f) {
                // Warm golden lantern glow over revealed cutout cells
                if (fp.lightLevel == 2 && fp.col < mapCols_ && blowFade > 0.5f) {
                    submitQuad(fp.homeX - 10.0f, fp.y + 12.0f, kGridCellSizeX, kGridCellSizeY,
                               ColorRGBA{1.0f, 0.88f, 0.48f, 0.07f}, -37.0f, 24.0f);
                }
                continue;
            }
            const float wobble = std::sin(static_cast<float>(tick + fp.row * 29 + fp.col * 17) * 0.03f) * 4.0f;
            const ColorRGBA fogTint{0.76f, 0.78f, 0.82f, effAlpha};
            if (sprites == nullptr ||
                !sprites->DrawSprite("spr_fog", 1, fp.x + wobble, fp.y, 1.85f, 1.85f, 0.0f,
                                     fadeColor(fogTint), -38.0f)) {
                submitQuad(fp.x + wobble, fp.y + 10.0f, kGridCellSizeX + 26.0f, kGridCellSizeY + 26.0f,
                           ColorRGBA{0.62f, 0.65f, 0.70f, effAlpha * 0.86f}, -38.0f, 28.0f);
            }
        }
    }

    // 11. Snow Mountain snowstorms: bottom warning frame + top blizzard animation.
    for (const auto& s : snowstorms_) {
        if (!s.alive) continue;
        const int frame = std::clamp(s.timer / kSnowstormAnimDelay, 0,
                                     kSnowstormSpriteFrames - 1);
        const int totalTicks = kSnowstormSpriteFrames * kSnowstormAnimDelay;
        float stormAlpha = 1.0f;
        if (s.timer < 20) {
            stormAlpha = std::clamp(static_cast<float>(s.timer) / 20.0f, 0.15f, 1.0f);
        } else if (s.timer > totalTicks - 20) {
            stormAlpha = std::clamp(static_cast<float>(totalTicks - s.timer) / 20.0f, 0.0f, 1.0f);
        }
        const float warnPulse = 0.72f + 0.28f * std::sin(static_cast<float>(s.timer) * 0.20f);
        const float warnX = s.x + 2.0f;
        const float warnY = s.y - 33.0f;
        const bool drewWarn = sprites != nullptr &&
            sprites->DrawSprite("spr_snowstorm_warn", 0, warnX, warnY, 1.8f, 1.8f, 0.0f,
                                fadeColor(ColorRGBA{1.0f, 1.0f, 1.0f, stormAlpha * warnPulse}), -1.0f);
        if (!drewWarn) {
            submitQuad(s.x, s.y, kGridCellSizeX * 5.0f, kGridCellSizeY * 5.0f,
                       ColorRGBA{0.78f, 0.90f, 1.0f, 0.22f * stormAlpha * warnPulse}, -1.0f, 24.0f);
        }
        const float topX = s.x - 120.0f;
        const float topY = s.y - 120.0f;
        const bool drewTop = sprites != nullptr &&
            sprites->DrawSprite("spr_snowstorm", frame, topX, topY, 1.8f, 1.8f, 0.0f,
                                fadeColor(ColorRGBA{1.0f, 1.0f, 1.0f, stormAlpha}), -800.0f);
        if (!drewTop) {
            submitQuad(s.x, s.y, kGridCellSizeX * 5.0f, kGridCellSizeY * 5.0f,
                       ColorRGBA{0.88f, 0.95f, 1.0f, 0.40f * stormAlpha}, -800.0f, 30.0f);
        }
    }
}

// ============================================================================
// Queries
// ============================================================================

bool MapHazardSystem::IsFogActive() const {
    if (fogBlownAway_ || fogPatches_.empty()) return false;
    for (const auto& fp : fogPatches_) {
        if (fp.alpha > 0.15f && fp.x < kLogicalWidth + 80.0f) {
            return true;
        }
    }
    return false;
}

bool MapHazardSystem::IsSandstormActive() const {
    if (sandstormState_ != SandstormCtrlState::Active) return false;
    for (const auto& sc : sandstormCells_) {
        if (sc.alive && sc.state != 2) {
            return true;
        }
    }
    return false;
}

int MapHazardSystem::ActiveSnowstormCount() const {
    int count = 0;
    for (const auto& s : snowstorms_) {
        if (s.alive) ++count;
    }
    return count;
}

int MapHazardSystem::ActiveLavaCount() const {
    int count = 0;
    for (const auto& t : tiles_) {
        if (t.alive && t.kind == GridTileKind::Lava) ++count;
    }
    return count;
}

int MapHazardSystem::ActiveObstacleCount() const {
    int count = 0;
    for (const auto& t : tiles_) {
        if (t.alive && t.kind == GridTileKind::Obstacle) ++count;
    }
    return count;
}

int MapHazardSystem::ActiveWindTunnelCount() const {
    int count = 0;
    for (const auto& t : tiles_) {
        if (t.alive && t.kind == GridTileKind::WindTunnel) ++count;
    }
    return count;
}

int MapHazardSystem::ActiveMouseHoleCount() const {
    int count = 0;
    for (const auto& t : tiles_) {
        if (t.alive && t.kind == GridTileKind::MouseHole) ++count;
    }
    return count;
}

int MapHazardSystem::ActiveTornadoCount() const {
    int count = 0;
    for (const auto& th : tornadoes_) {
        if (th.alive && !th.neutralized) ++count;
    }
    return count;
}

int MapHazardSystem::ActivePlatformCount() const {
    return static_cast<int>(platforms_.size());
}

float MapHazardSystem::GetFogAlphaAt(int col, int row) const {
    if (fogBlownAway_) return 0.0f;
    for (const auto& fp : fogPatches_) {
        if (fp.col == col && fp.row == row) {
            return fp.alpha;
        }
    }
    return 0.0f;
}

int MapHazardSystem::ActiveHazardCount() const {
    int total = 0;
    for (const auto& t : tiles_) {
        if (t.alive) ++total;
    }
    for (const auto& th : tornadoes_) {
        if (th.alive && !th.neutralized) ++total;
    }
    for (const auto& fb : fireballs_) {
        if (fb.alive) ++total;
    }
    for (const auto& fc : faceCookies_) {
        if (fc.alive) ++total;
    }
    for (const auto& ten : tentacles_) {
        if (ten.alive) ++total;
    }
    for (const auto& vp : vortexPulses_) {
        if (vp.alive) ++total;
    }
    total += static_cast<int>(platforms_.size());
    if (!clouds_.empty()) ++total;
    if (IsFogActive()) ++total;
    if (IsSandstormActive()) ++total;
    total += ActiveSnowstormCount();
    if (underseaPressureActive_) ++total;
    return total;
}

} // namespace fvm
