#include "game/enemies/undersea/Phase4EnemiesB.h"

#include "game/core/BattleEventBus.h"
#include "game/core/BattleWorld.h"
#include "game/core/BehaviorRegistry.h"
#include "game/systems/SpriteAnimSystem.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

// Phase 4B enemy & BOSS implementations ported from FVM-Reborn upstream GML:
// 56 regular/elite enemies + 19 BOSSes across Floating Island, Undersea Vortex,
// Volcanic Ruins, Explore Camp, and Desert Trip chapters.
// C++17 / -fno-exceptions compliant: exception-free, zero warnings.

namespace fvm {

namespace {

int ClampInt(int v, int lo, int hi) {
    if (hi < lo) return lo;
    return v < lo ? lo : (v > hi ? hi : v);
}

int ClampRow(const BattleWorld& world, int r) {
    return ClampInt(r, 0, std::max(0, world.GetRows() - 1));
}

int ClampCol(const BattleWorld& world, int c) {
    return ClampInt(c, 0, std::max(0, world.GetCols() - 1));
}

// Keep hovering/dashing bosses and rear-surfacing tunnelers safely to the right
// of BattleWorld's defeat boundary (kGridOffsetX - 60.0f) so lane maneuvers
// never cause false-defeat triggers.
float SafeBoardX(float rawX) {
    return std::max(kGridOffsetX + 14.0f, rawX);
}

bool IsWaterTile(const BattleWorld& world, int col, int row) {
    const GridCell* cell = world.GetCell(col, row);
    return cell != nullptr && cell->terrain == TerrainType::Water;
}

void TickActionControlTimers(const BattleWorld& world, EnemyBase& self) {
    const GridCoord gc = world.WorldToGrid(self.x, self.y);
    self.gridCol = gc.col;
    self.gridRow = ClampRow(world, gc.row);
    if (self.iceTimer > 0) { --self.iceTimer; self.isSlowdown = true; } else { self.isSlowdown = false; }
    if (self.frozenTimer > 0) { --self.frozenTimer; self.isFrozen = true; } else { self.isFrozen = false; }
    if (self.stunTimer > 0) { --self.stunTimer; self.isStun = true; } else { self.isStun = false; }
    if (self.scareTimer > 0) { --self.scareTimer; self.isScare = true; } else { self.isScare = false; }
    if (self.flashValue > 0.0f) self.flashValue = std::max(0.0f, self.flashValue - 10.0f);
}

bool IsTallVaultBlocker(const std::string& cardId, bool includeHorseshoeCrab) {
    if (cardId == "chocolate_bread" || cardId == "pineapple_explosive_bread") {
        return true;
    }
    if (includeHorseshoeCrab && cardId == "horseshoe_crab_bread") {
        return true;
    }
    return false;
}

// Mirrors upstream `cell_has_block_card`: inspects every live card layer in the
// target cell so an overlay (e.g. melon_shield) cannot hide a tall blocking card.
bool CellHasBlockCard(BattleWorld& world, int col, int row, bool includeHorseshoeCrab) {
    const GridCell* cell = world.GetCell(col, row);
    if (cell == nullptr) {
        return false;
    }
    for (int layerIdx = 0; layerIdx < 4; ++layerIdx) {
        const EntityId cid = cell->cardLayers[static_cast<size_t>(layerIdx)];
        if (cid == kInvalidEntityId) {
            continue;
        }
        const CardBase* c = world.FindCard(cid);
        if (c != nullptr && c->alive && c->hp > 0.0f &&
            IsTallVaultBlocker(c->cardId, includeHorseshoeCrab)) {
            return true;
        }
    }
    return false;
}

bool IsDefenseWallCard(const CardBase& c) {
    if (c.attackType == AttackType::Defense || c.layer == CardLayer::Overlay) {
        return true;
    }
    return c.cardId == "toast_bread" || c.cardId == "chocolate_bread" ||
           c.cardId == "melon_shield" || c.cardId == "pineapple_explosive_bread" ||
           c.cardId == "horseshoe_crab_bread" || c.cardId == "durian";
}

bool IsProtectedFromInstantKill(const CardBase& c, bool keepBaseAndBubble) {
    if (!c.alive || c.hp <= 0.0f || c.invincible) {
        return true;
    }
    if (c.cardId == "player" || c.layer == CardLayer::Floating || c.cardId == "cotton_candy") {
        return true;
    }
    if (keepBaseAndBubble && (c.cardId == "soda_bubble" || c.layer == CardLayer::Base)) {
        return true;
    }
    return false;
}

int DestroyCellCards(BattleWorld& world, int col, int row, bool keepBaseAndBubble = true) {
    int destroyed = 0;
    for (const auto& up : world.GetCards()) {
        CardBase* c = up.get();
        if (c == nullptr || c->gridCol != col || c->gridRow != row) {
            continue;
        }
        if (IsProtectedFromInstantKill(*c, keepBaseAndBubble)) {
            continue;
        }
        c->OnDamaged(world, c->hp + 9999.0f);
        if (c->hp <= 0.0f) {
            c->alive = false;
        }
        ++destroyed;
    }
    return destroyed;
}

int DamageCellCards(BattleWorld& world, int col, int row, float damage, bool keepBase = true) {
    int hit = 0;
    for (const auto& up : world.GetCards()) {
        CardBase* c = up.get();
        if (c == nullptr || !c->alive || c->hp <= 0.0f || c->invincible) {
            continue;
        }
        if (c->gridCol != col || c->gridRow != row) {
            continue;
        }
        if (c->layer == CardLayer::Floating || (keepBase && c->layer == CardLayer::Base)) {
            continue;
        }
        c->OnDamaged(world, damage);
        ++hit;
    }
    return hit;
}

int DestroyArea3x3(BattleWorld& world, int centerCol, int centerRow,
                   const char* vfxSprite = "spr_coke_bomb_explode",
                   bool keepBaseAndBubble = true) {
    int count = 0;
    for (int dr = -1; dr <= 1; ++dr) {
        for (int dc = -1; dc <= 1; ++dc) {
            const int c = centerCol + dc;
            const int r = centerRow + dr;
            if (!world.IsInsideGrid(c, r)) {
                continue;
            }
            count += DestroyCellCards(world, c, r, keepBaseAndBubble);
        }
    }
    if (world.IsInsideGrid(centerCol, centerRow) && vfxSprite != nullptr && vfxSprite[0] != '\0') {
        const WorldPos wp = world.GridToWorld(centerCol, centerRow);
        const int vfxDur = (std::string(vfxSprite) == "spr_hermit_crab_mouse_bullet") ? 45 : 35;
        BattleEventBus::Instance().EmitVfx(vfxSprite, wp.x, wp.y, 1.6f, vfxDur);
    }
    BattleEventBus::Instance().EmitSfx("snd_coke_bomb_explode", 0.85f);
    return count;
}

void FreezeCard(CardBase& c, int freezeFrames, bool petrifyStatue) {
    if (!c.alive || c.hp <= 0.0f || c.invincible) {
        return;
    }
    if (c.cardId == "player" || c.layer == CardLayer::Floating ||
        c.layer == CardLayer::Base || c.cardId == "cotton_candy") {
        return;
    }
    if (c.frozenTimer < freezeFrames) {
        c.frozenTimer = freezeFrames;
    }
    c.isFrozen = true;
    if (c.iceTimer < freezeFrames) {
        c.iceTimer = freezeFrames;
    }
    c.isSlowdown = true;
    if (petrifyStatue) {
        c.isMedusaStatue = true;
        if (c.medusaStatueTimer < freezeFrames) {
            c.medusaStatueTimer = freezeFrames;
        }
    }
}

CardBase* FindLeftmostCardInRow(BattleWorld& world, int row, int maxColExclusive) {
    CardBase* best = nullptr;
    for (const auto& up : world.GetCards()) {
        CardBase* c = up.get();
        if (c == nullptr || !c->alive || c->hp <= 0.0f || c->gridRow != row) {
            continue;
        }
        if (c->gridCol >= maxColExclusive || c->layer == CardLayer::Base ||
            c->layer == CardLayer::Floating) {
            continue;
        }
        if (best == nullptr || c->gridCol < best->gridCol ||
            (c->gridCol == best->gridCol && c->layer > best->layer)) {
            best = c;
        }
    }
    return best;
}

CardBase* FindRightmostCardAheadInRow(BattleWorld& world, int row, float maxX) {
    CardBase* best = nullptr;
    for (const auto& up : world.GetCards()) {
        CardBase* c = up.get();
        if (c == nullptr || !c->alive || c->hp <= 0.0f || c->gridRow != row) {
            continue;
        }
        if (c->x > maxX || c->layer == CardLayer::Base ||
            c->layer == CardLayer::Floating || c->cardId == "soda_bubble") {
            continue;
        }
        if (best == nullptr || c->x > best->x ||
            (c->x == best->x && c->layer > best->layer)) {
            best = c;
        }
    }
    return best;
}

// Authentic upstream `global.enemy_damage_reduction` forcefield state for `obj_ufo_mouse` Skill 3:
// grants 90% damage reduction to all non-BOSS enemies while UFO Mouse is actively channeling Skill 3,
// automatically expiring after 480 frames or immediately if UFO Mouse dies or a new battle begins.
struct UfoForcefieldState {
    const BattleWorld* world = nullptr;
    EntityId ownerId = kInvalidEntityId;
    uint64_t startTick = 0;
    uint64_t expiryTick = 0;
    float reduction = 0.0f;
};
UfoForcefieldState g_ufoForcefield{};

void ActivateUfoForcefield(const BattleWorld& world, EntityId ownerId, uint64_t durationTicks) {
    const uint64_t now = world.GetBattleTick();
    g_ufoForcefield.world = &world;
    g_ufoForcefield.ownerId = ownerId;
    g_ufoForcefield.startTick = now;
    g_ufoForcefield.expiryTick = now + durationTicks;
    g_ufoForcefield.reduction = 0.90f;
}

void ClearUfoForcefield(EntityId ownerId) {
    if (ownerId == kInvalidEntityId || g_ufoForcefield.ownerId == ownerId) {
        g_ufoForcefield = UfoForcefieldState{};
    }
}

float GetActiveUfoDamageReduction(BattleWorld& world) {
    if (g_ufoForcefield.reduction <= 0.0f || g_ufoForcefield.world != &world) {
        return 0.0f;
    }
    const uint64_t now = world.GetBattleTick();
    if (now < g_ufoForcefield.startTick || now > g_ufoForcefield.expiryTick) {
        g_ufoForcefield = UfoForcefieldState{};
        return 0.0f;
    }
    const EnemyBase* owner = world.FindEnemy(g_ufoForcefield.ownerId);
    if (owner == nullptr || !owner->alive || owner->hp <= 0.0f ||
        owner->enemyId != "ufo_mouse" || owner->bossState != BossState::Skill3) {
        g_ufoForcefield = UfoForcefieldState{};
        return 0.0f;
    }
    return g_ufoForcefield.reduction;
}

class Phase4RegularEnemyBase : public EnemyBase {};

// Pick up to `wantCount` unique valid grid coordinates within [minCol..maxCol] x [minRow..maxRow].
std::vector<std::pair<int, int>> PickDistinctCells(BattleWorld& world, int wantCount,
                                                   int minCol, int maxCol,
                                                   int minRow, int maxRow) {
    const int loC = ClampCol(world, minCol);
    const int hiC = ClampCol(world, maxCol);
    const int loR = ClampRow(world, minRow);
    const int hiR = ClampRow(world, maxRow);

    std::vector<std::pair<int, int>> pool;
    for (int r = loR; r <= hiR; ++r) {
        for (int c = loC; c <= hiC; ++c) {
            pool.emplace_back(c, r);
        }
    }
    // Fisher-Yates shuffle via BattleWorld RNG
    for (int i = static_cast<int>(pool.size()) - 1; i > 0; --i) {
        const int j = world.NextRandomInt(0, i);
        std::swap(pool[static_cast<size_t>(i)], pool[static_cast<size_t>(j)]);
    }
    if (static_cast<int>(pool.size()) > wantCount) {
        pool.resize(static_cast<size_t>(std::max(0, wantCount)));
    }
    return pool;
}

// ============================================================================
// 1. Standard, Diver & Helmet/Shield Infantry Archetypes
// ============================================================================

class BasicLandMouseBase : public Phase4RegularEnemyBase {
public:
    BasicLandMouseBase(float defaultHp, float defaultSpd, bool defaultAsh, const char* defaultSpr)
        : defaultHp_(defaultHp), defaultSpd_(defaultSpd), defaultAsh_(defaultAsh), defaultSpr_(defaultSpr) {}

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = defaultHp_;
            maxHp = defaultHp_;
            moveSpeed = defaultSpd_;
            ashProof = defaultAsh_;
            spriteName = defaultSpr_;
        }
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        EnemyBase::OnStep(world);
    }

private:
    float defaultHp_ = 270.0f;
    float defaultSpd_ = 0.30f;
    bool defaultAsh_ = false;
    const char* defaultSpr_ = "";
};

class MachineNormalMouseEnemy final : public BasicLandMouseBase {
public:
    MachineNormalMouseEnemy() : BasicLandMouseBase(270.0f, 0.30f, false, "spr_machine_normal_mouse") {}
};

class TribeNormalMouseEnemy final : public BasicLandMouseBase {
public:
    TribeNormalMouseEnemy() : BasicLandMouseBase(350.0f, 0.30f, false, "spr_tribe_normal_mouse") {}
};

// Undersea diver mouse: ashProof undersea infantry; also evades straight shots when submerged in water tiles.
class UnderseaDiverMouseEnemy final : public BasicLandMouseBase {
public:
    UnderseaDiverMouseEnemy() : BasicLandMouseBase(270.0f, 0.30f, true, "spr_undersea_diver_mouse") {}

    float OnTakeDamage(BattleWorld& world, float amount, DamageType type) override {
        const GridCell* cell = world.GetCell(gridCol, gridRow);
        const bool inWater = (cell != nullptr && cell->terrain == TerrainType::Water);
        if (inWater && state != EnemyState::Attack && !isFrozen && !isStun &&
            (type == DamageType::Normal || type == DamageType::Ice)) {
            return 0.0f;
        }
        return BasicLandMouseBase::OnTakeDamage(world, amount, type);
    }
};

// Undersea wave captain: ashProof flag bearer that rallies an undersea_diver_mouse escort at mid-board.
class UnderseaCaptainMouseEnemy final : public BasicLandMouseBase {
public:
    UnderseaCaptainMouseEnemy() : BasicLandMouseBase(1200.0f, 0.45f, true, "spr_undersea_captain_mouse") {}

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        if (!rallied_ && !isFrozen && !isStun && hp > 0.0f && gridCol <= 7) {
            rallied_ = true;
            world.SpawnEnemy("undersea_diver_mouse", gridRow, x + 36.0f, 1.0f);
            BattleEventBus::Instance().EmitSfx("snd_mouse_wave_attack", 0.7f);
        }
        BasicLandMouseBase::OnStep(world);
    }

private:
    bool rallied_ = false;
};

// Splits total EnemyDef HP into helmetHp + body hp so total toughness matches upstream GML 1:1
// and swaps from *_helmet sprite to unarmored sprite upon helmet break.
class HelmetInfantryBase : public Phase4RegularEnemyBase {
public:
    HelmetInfantryBase(float totalHp, float helmetPart, bool defaultAsh,
                       const char* helmetSpr, const char* bareSpr,
                       const char* dropVfxSpr = "")
        : totalHp_(totalHp), helmetPart_(helmetPart), defaultAsh_(defaultAsh),
          helmetSpr_(helmetSpr), bareSpr_(bareSpr), dropVfxSpr_(dropVfxSpr) {}

    void OnCreate(BattleWorld& world) override {
        Phase4RegularEnemyBase::OnCreate(world);
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = totalHp_;
            maxHp = totalHp_;
            moveSpeed = 0.30f;
            ashProof = defaultAsh_;
        }
        const float ratio = std::clamp(helmetPart_ / std::max(1.0f, totalHp_), 0.0f, 0.92f);
        const float total = hp;
        helmetHp = total * ratio;
        helmetMaxHp = helmetHp;
        hp = std::max(1.0f, total - helmetHp);
        maxHp = hp;
        spriteName = helmetSpr_;
        helmetDropped_ = false;
    }

    float OnTakeDamage(BattleWorld& world, float amount, DamageType type) override {
        const float dealt = Phase4RegularEnemyBase::OnTakeDamage(world, amount, type);
        if (!helmetDropped_ && helmetHp <= 0.0f) {
            DropHelmet(world);
        }
        return dealt;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        if (!helmetDropped_ && helmetHp <= 0.0f) {
            DropHelmet(world);
        }
        Phase4RegularEnemyBase::OnStep(world);
    }

private:
    void DropHelmet(const BattleWorld& world) {
        helmetDropped_ = true;
        spriteName = bareSpr_;
        if (dropVfxSpr_ != nullptr && dropVfxSpr_[0] != '\0') {
            SpriteAnimSystem::SpawnArmorDropVisual(
                dropVfxSpr_, 0, x - 30.0f, y - 135.0f, y - 8.0f,
                gridRow, false, IsWaterTile(world, gridCol, gridRow),
                3.8f, -6.5f, 0.8f);
        }
        BattleEventBus::Instance().EmitSfx("snd_hit3", 0.6f);
    }

    float totalHp_ = 560.0f;
    float helmetPart_ = 290.0f;
    bool defaultAsh_ = false;
    const char* helmetSpr_ = "";
    const char* bareSpr_ = "";
    const char* dropVfxSpr_ = "";
    bool helmetDropped_ = false;
};

class MachineFootballFanMouseEnemy final : public HelmetInfantryBase {
public:
    MachineFootballFanMouseEnemy()
        : HelmetInfantryBase(560.0f, 290.0f, false,
                             "spr_machine_football_fan_mouse_helmet",
                             "spr_machine_football_fan_mouse",
                             "spr_football_helmet") {}
};

class MachineIronPanMouseEnemy final : public HelmetInfantryBase {
public:
    MachineIronPanMouseEnemy()
        : HelmetInfantryBase(1320.0f, 1050.0f, false,
                             "spr_machine_iron_pan_mouse_helmet",
                             "spr_machine_iron_pan_mouse",
                             "spr_pan_helmet") {}
};

class IronDiverMouseEnemy final : public HelmetInfantryBase {
public:
    IronDiverMouseEnemy()
        : HelmetInfantryBase(1320.0f, 1050.0f, true,
                             "spr_iron_diver_mouse_helmet",
                             "spr_iron_diver_mouse",
                             "spr_iron_diver_helmet") {}
};

class ExploreMouseEnemy final : public HelmetInfantryBase {
public:
    ExploreMouseEnemy()
        : HelmetInfantryBase(240.0f, 140.0f, false,
                             "spr_explore_mouse_helmet",
                             "spr_explore_mouse",
                             "spr_explore_mouse_armor") {}
};

class SkeletonNormalMouseEnemy final : public HelmetInfantryBase {
public:
    SkeletonNormalMouseEnemy()
        : HelmetInfantryBase(1000.0f, 650.0f, false,
                             "spr_skeleton_normal_mouse_helmet",
                             "spr_skeleton_normal_mouse",
                             "spr_skeleton_helmet") {}
};

// Totem Shield Mouse: 1500 front shield blocking straight Normal & Ice shots (obj_totem_shield_mouse).
class TotemShieldMouseEnemy final : public Phase4RegularEnemyBase {
public:
    void OnCreate(BattleWorld& world) override {
        Phase4RegularEnemyBase::OnCreate(world);
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = 1000.0f;
            maxHp = 1000.0f;
            shieldHp = 1500.0f;
            shieldMaxHp = 1500.0f;
            moveSpeed = 0.30f;
        }
        spriteName = (shieldHp > 0.0f) ? "spr_totem_shield_mouse_shield" : "spr_totem_shield_mouse";
        shieldDropped_ = (shieldHp <= 0.0f);
    }

    float OnTakeDamage(BattleWorld& world, float amount, DamageType type) override {
        if (type == DamageType::Normal && shieldHp > 0.0f) {
            BattleEventBus::Instance().EmitSfx("snd_hit2", 0.55f);
        }
        const float dealt = Phase4RegularEnemyBase::OnTakeDamage(world, amount, type);
        if (!shieldDropped_ && shieldHp <= 0.0f) {
            DropShield(world);
        }
        return dealt;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        if (!shieldDropped_ && shieldHp <= 0.0f) {
            DropShield(world);
        }
        Phase4RegularEnemyBase::OnStep(world);
    }

private:
    void DropShield(const BattleWorld& world) {
        shieldDropped_ = true;
        spriteName = "spr_totem_shield_mouse";
        SpriteAnimSystem::SpawnArmorDropVisual(
            "spr_totem_shield", 0, x - 38.0f, y - 41.0f, y + 4.0f,
            gridRow, true, IsWaterTile(world, gridCol, gridRow),
            -4.0f, -2.0f, 0.8f);
    }

    bool shieldDropped_ = false;
};

// ============================================================================
// 2. Stealth, Evasion, Shell & Reactive Armor Mice
// ============================================================================

// Ghost Mouse (obj_ghost_mouse): phases straight past cards without biting;
// remains untargetable by ground straight bullets unless illuminated by oil_lamp or brazier!
class GhostMouseEnemy final : public Phase4RegularEnemyBase {
public:
    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = 280.0f;
            maxHp = 280.0f;
            moveSpeed = 0.60f;
        }
        spriteName = "spr_ghost_mouse";
        state = EnemyState::Acting;
        feature = TargetFeature::Air;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;

        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = gc.row;

        if (iceTimer > 0) { --iceTimer; isSlowdown = true; } else { isSlowdown = false; }
        if (frozenTimer > 0) { --frozenTimer; isFrozen = true; } else { isFrozen = false; }
        if (scareTimer > 0) { --scareTimer; isScare = true; } else { isScare = false; }
        if (stunTimer > 0) { --stunTimer; isStun = true; } else { isStun = false; }
        if (flashValue > 0.0f) flashValue = std::max(0.0f, flashValue - 10.0f);

        if (hp <= 0.0f) {
            state = EnemyState::Dead;
            return;
        }

        // Check illumination from oil_lamp (shape >= 1 reveals entire board; shape 0 reveals dist <= 2)
        // or brazier (same cell dist == 0).
        int minDis = 10;
        for (const auto& up : world.GetCards()) {
            const CardBase* c = up.get();
            if (c == nullptr || !c->alive || c->hp <= 0.0f) continue;
            const int dis = std::abs(c->gridRow - gridRow) + std::abs(c->gridCol - gridCol);
            if (c->cardId == "oil_lamp") {
                minDis = std::min(minDis, (c->shape >= 1) ? 0 : dis);
            } else if (c->cardId == "brazier") {
                if (dis == 0) {
                    minDis = std::min(minDis, 1);
                } else if (dis == 1) {
                    minDis = std::min(minDis, 4);
                }
            }
        }
        illuminated_ = (minDis <= 2);
        // When unlit, TargetFeature::Air causes straight ground bullets & ground shooters to phase right past!
        feature = illuminated_ ? TargetFeature::Land : TargetFeature::Air;

        if (isFrozen || isStun || isScare) return;

        ++timer;
        const float spd = isSlowdown ? (moveSpeed * 0.5f) : moveSpeed;
        x -= spd * moveSpeedModify;
    }

private:
    bool illuminated_ = false;
};

// Little Monster Mouse (obj_little_monster_mouse): dodges straight bullets by breakdancing!
class LittleMonsterMouseEnemy final : public Phase4RegularEnemyBase {
public:
    void OnCreate(BattleWorld& world) override {
        Phase4RegularEnemyBase::OnCreate(world);
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = 1000.0f;
            maxHp = 1000.0f;
            moveSpeed = 0.60f;
        }
        spriteName = "spr_little_monster_mouse";
    }

    float OnTakeDamage(BattleWorld& world, float amount, DamageType type) override {
        const bool straightShot = (type == DamageType::Normal || type == DamageType::Ice);
        if (straightShot && state != EnemyState::Attack && hp > 0.0f &&
            !isFrozen && !isStun && !isScare) {
            if (state == EnemyState::Acting) {
                // Currently dancing (and not frozen/stunned/scared): evades straight shots!
                return 0.0f;
            }
            if (danceCooldown_ <= 0) {
                state = EnemyState::Acting;
                danceTimer_ = 0;
                static const char* const kDanceSprites[3] = {
                    "spr_little_monster_mouse_dance_1",
                    "spr_little_monster_mouse_dance_2",
                    "spr_little_monster_mouse_dance_3",
                };
                spriteName = kDanceSprites[world.NextRandomInt(0, 2)];
                return 0.0f;
            }
        }
        return Phase4RegularEnemyBase::OnTakeDamage(world, amount, type);
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        if (!isFrozen && !isStun && !isScare && danceCooldown_ > 0) {
            --danceCooldown_;
        }
        if (state == EnemyState::Acting) {
            const GridCoord gc = world.WorldToGrid(x, y);
            gridCol = gc.col;
            gridRow = gc.row;
            if (iceTimer > 0) { --iceTimer; isSlowdown = true; } else { isSlowdown = false; }
            if (frozenTimer > 0) { --frozenTimer; isFrozen = true; } else { isFrozen = false; }
            if (stunTimer > 0) { --stunTimer; isStun = true; } else { isStun = false; }
            if (scareTimer > 0) { --scareTimer; isScare = true; } else { isScare = false; }
            if (flashValue > 0.0f) flashValue = std::max(0.0f, flashValue - 10.0f);
            if (hp <= 0.0f) {
                state = EnemyState::Dead;
                spriteName = "spr_little_monster_mouse";
                return;
            }
            if (!isFrozen && !isStun && !isScare) {
                ++danceTimer_;
                const int dur = isSlowdown ? 138 : 84;
                if (danceTimer_ >= dur) {
                    danceTimer_ = 0;
                    state = EnemyState::Normal;
                    spriteName = "spr_little_monster_mouse";
                    danceCooldown_ = isSlowdown ? 240 : 120;
                }
            }
            return;
        }
        Phase4RegularEnemyBase::OnStep(world);
    }

private:
    int danceTimer_ = 0;
    int danceCooldown_ = 0;
};

// Oyster Mouse (obj_oyster_mouse): hard shell reduces all non-Lobbed damage by 90%!
class OysterMouseEnemy final : public Phase4RegularEnemyBase {
public:
    void OnCreate(BattleWorld& world) override {
        Phase4RegularEnemyBase::OnCreate(world);
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = 680.0f;
            maxHp = 680.0f;
            moveSpeed = 0.60f;
        }
        spriteName = "spr_oyster_mouse";
    }

    float OnTakeDamage(BattleWorld& world, float amount, DamageType type) override {
        const float effective = (type == DamageType::Lobbed || type == DamageType::TrueDamage)
                                    ? amount
                                    : (amount * 0.10f);
        return Phase4RegularEnemyBase::OnTakeDamage(world, effective, type);
    }
};

// Barrel Mouse (obj_barrel_mouse): ashProof; curls inside armored barrel (90% DR) when blasted or pressured!
class BarrelMouseEnemy final : public Phase4RegularEnemyBase {
public:
    void OnCreate(BattleWorld& world) override {
        Phase4RegularEnemyBase::OnCreate(world);
        ashProof = true;
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = 2700.0f;
            maxHp = 2700.0f;
            moveSpeed = 0.45f;
        }
        spriteName = "spr_barrel_mouse";
    }

    float OnTakeDamage(BattleWorld& world, float amount, DamageType type) override {
        if (type == DamageType::Ash) {
            TriggerBarrelHide();
            return 0.0f;
        }
        if ((type == DamageType::Fire || type == DamageType::Lobbed || amount >= 80.0f) &&
            state != EnemyState::Acting && state != EnemyState::Dig && actCooldown_ <= 0) {
            TriggerBarrelHide();
        }
        const float effective = (state == EnemyState::Acting && type != DamageType::TrueDamage)
                                    ? (amount * 0.10f)
                                    : amount;
        return Phase4RegularEnemyBase::OnTakeDamage(world, effective, type);
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        if (actCooldown_ > 0 && !isFrozen && !isStun) {
            --actCooldown_;
        }
        if (state == EnemyState::Acting || state == EnemyState::Dig) {
            const GridCoord gc = world.WorldToGrid(x, y);
            gridCol = gc.col;
            gridRow = gc.row;
            if (iceTimer > 0) { --iceTimer; isSlowdown = true; } else { isSlowdown = false; }
            if (frozenTimer > 0) { --frozenTimer; isFrozen = true; } else { isFrozen = false; }
            if (stunTimer > 0) { --stunTimer; isStun = true; } else { isStun = false; }
            if (flashValue > 0.0f) flashValue = std::max(0.0f, flashValue - 10.0f);
            if (hp <= 0.0f) {
                state = EnemyState::Dead;
                spriteName = "spr_barrel_mouse";
                return;
            }
            if (!isFrozen && !isStun) {
                ++actTimer_;
                if (state == EnemyState::Acting && actTimer_ >= (isSlowdown ? 700 : 350)) {
                    actTimer_ = 0;
                    state = EnemyState::Dig;
                    spriteName = "spr_barrel_mouse_return";
                } else if (state == EnemyState::Dig && actTimer_ >= (isSlowdown ? 100 : 50)) {
                    actTimer_ = 0;
                    state = EnemyState::Normal;
                    spriteName = "spr_barrel_mouse";
                    actCooldown_ = 300;
                }
            }
            return;
        }
        EnemyBase::OnStep(world);
    }

private:
    void TriggerBarrelHide() {
        if (state != EnemyState::Acting && state != EnemyState::Dig && actCooldown_ <= 0 && hp > 0.0f) {
            state = EnemyState::Acting;
            spriteName = "spr_barrel_mouse_act";
            actTimer_ = 0;
        }
    }

    int actTimer_ = 0;
    int actCooldown_ = 0;
};

// Undersea Can Mouse (obj_undersea_can_mouse): ashProof; parabolic leap in Appear + landing in Acting!
class UnderseaCanMouseEnemy final : public Phase4RegularEnemyBase {
public:
    void OnCreate(BattleWorld& world) override {
        Phase4RegularEnemyBase::OnCreate(world);
        ashProof = true;
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = 800.0f;
            maxHp = 800.0f;
            moveSpeed = 0.30f;
        }
        spriteName = "spr_undersea_can_mouse_with_can";
        baseY_ = y;
        cvspeed_ = 0.0f;
        leapPhase_ = 0;
        landTicks_ = 0;
        canDropped_ = false;
    }

    float OnTakeDamage(BattleWorld& world, float amount, DamageType type) override {
        if (!canDropped_ && (type == DamageType::Ash || type == DamageType::Fire ||
                             (type == DamageType::Lobbed && amount >= 60.0f))) {
            StartCanLeap(world);
            if (type == DamageType::Ash) {
                return 0.0f;
            }
        }
        const float dealt = Phase4RegularEnemyBase::OnTakeDamage(world, amount, type);
        if (!canDropped_ && hp <= maxHp * 0.5f && hp > 0.0f) {
            // Can knocked off at half HP if not already launched
            canDropped_ = true;
            spriteName = "spr_undersea_can_mouse";
            SpriteAnimSystem::SpawnArmorDropVisual(
                "spr_undersea_can", 0, x, y - 91.0f, y - 16.0f,
                gridRow, false, true, 6.5f, -6.5f, 0.8f);
            BattleEventBus::Instance().EmitSfx("snd_hit3", 0.6f);
        }
        return dealt;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        if (leapPhase_ == 1) {
            TickActionControlTimers(world, *this);
            if (hp <= 0.0f) {
                leapPhase_ = 0;
                y = baseY_;
                feature = TargetFeature::Land;
                state = EnemyState::Dead;
                spriteName = "spr_undersea_can_mouse";
                return;
            }
            if (!isFrozen && !isStun && !isScare) {
                state = EnemyState::Appear;
                feature = TargetFeature::Air;
                spriteName = "spr_undersea_can_mouse_drop";
                const float scale = isSlowdown ? 0.5f : 1.0f;
                x = SafeBoardX(x - 4.0f * scale);
                y -= cvspeed_ * scale;
                cvspeed_ -= 0.2f * scale;
                if (cvspeed_ < 0.0f && y >= baseY_) {
                    y = baseY_;
                    leapPhase_ = 2;
                    landTicks_ = 0;
                    feature = TargetFeature::Land;
                    state = EnemyState::Acting;
                }
                const GridCoord gc = world.WorldToGrid(x, baseY_);
                gridCol = gc.col;
            }
            return;
        }
        if (leapPhase_ == 2) {
            TickActionControlTimers(world, *this);
            if (hp <= 0.0f) {
                leapPhase_ = 0;
                y = baseY_;
                feature = TargetFeature::Land;
                state = EnemyState::Dead;
                spriteName = "spr_undersea_can_mouse";
                return;
            }
            if (!isFrozen && !isStun && !isScare) {
                state = EnemyState::Acting;
                feature = TargetFeature::Land;
                spriteName = "spr_undersea_can_mouse_drop";
                ++landTicks_;
                if (landTicks_ >= 10 * (isSlowdown ? 12 : 6)) {
                    leapPhase_ = 0;
                    landTicks_ = 0;
                    state = EnemyState::Normal;
                    spriteName = "spr_undersea_can_mouse";
                    feature = TargetFeature::Land;
                    targetCardId = kInvalidEntityId;
                }
            }
            return;
        }
        baseY_ = y;
        if (!canDropped_ && state == EnemyState::Attack && !isFrozen && !isStun && !isScare && hp > 0.0f) {
            StartCanLeap(world);
            return;
        }
        Phase4RegularEnemyBase::OnStep(world);
    }

private:
    void StartCanLeap(const BattleWorld& world) {
        (void)world;
        if (canDropped_ || leapPhase_ != 0 || hp <= 0.0f) return;
        canDropped_ = true;
        leapPhase_ = 1;
        landTicks_ = 0;
        baseY_ = y;
        cvspeed_ = 7.0f;
        state = EnemyState::Appear;
        feature = TargetFeature::Air;
        spriteName = "spr_undersea_can_mouse_drop";
        SpriteAnimSystem::SpawnArmorDropVisual(
            "spr_undersea_can", 0, x, y - 91.0f, y - 16.0f,
            gridRow, false, true, 6.5f, -6.5f, 0.8f);
        BattleEventBus::Instance().EmitSfx("snd_card_lift", 0.7f);
    }

    float baseY_ = 0.0f;
    float cvspeed_ = 0.0f;
    int leapPhase_ = 0;
    int landTicks_ = 0;
    bool canDropped_ = false;
};

// ============================================================================
// 3. Vaulters, Spring/Ladder Breachers & Swordfish Dasher
// ============================================================================

class SingleVaultEnemyBase : public Phase4RegularEnemyBase {
public:
    SingleVaultEnemyBase(float defaultHp, bool defaultAsh, bool blockedByHorseshoe,
                         int attackAnim, const char* skateSpr, const char* walkSpr)
        : defaultHp_(defaultHp), defaultAsh_(defaultAsh), blockedByHorseshoe_(blockedByHorseshoe),
          attackAnim_(attackAnim), skateSpr_(skateSpr), walkSpr_(walkSpr) {}

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = defaultHp_;
            maxHp = defaultHp_;
            ashProof = defaultAsh_;
        }
        moveSpeed = 0.90f;
        spriteName = skateSpr_;
        skipped_ = false;
        jumpActive_ = false;
        jumpTimer_ = 0;
        state = EnemyState::Normal;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        if (skipped_ || hp <= 0.0f) {
            spriteName = walkSpr_;
            moveSpeed = 0.30f;
        }
        EnemyBase::OnStep(world);
        if (!alive || hp <= 0.0f || isFrozen || isStun || isScare) return;

        if (!skipped_ && state == EnemyState::Attack) {
            CardBase* target = world.FindCard(targetCardId);
            bool blocked = true;
            if (target != nullptr) {
                blocked = IsTallVaultBlocker(target->cardId, blockedByHorseshoe_) ||
                          CellHasBlockCard(world, target->gridCol, target->gridRow, blockedByHorseshoe_);
            }
            if (!blocked) {
                state = EnemyState::Acting;
                jumpActive_ = true;
                jumpTimer_ = 0;
                timer = 0;
                attackTimer = 0;
                targetCardId = kInvalidEntityId;
                BattleEventBus::Instance().EmitSfx("snd_card_lift", 0.65f);
            }
        }

        if (jumpActive_) {
            if (state != EnemyState::Acting) {
                jumpActive_ = false;
            } else {
                ++jumpTimer_;
                const float step = 1.8f * (isSlowdown ? 0.5f : 1.0f);
                x = std::max(kGridOffsetX - 45.0f, x - step);
                if (jumpTimer_ >= attackAnim_ * (isSlowdown ? 12 : 6)) {
                    skipped_ = true;
                    jumpActive_ = false;
                    jumpTimer_ = 0;
                    moveSpeed = 0.30f;
                    attackTimer = 0;
                    timer = 0;
                    state = EnemyState::Normal;
                    spriteName = walkSpr_;
                }
                const GridCoord gc = world.WorldToGrid(x, y);
                if (gc.valid) {
                    gridCol = gc.col;
                    gridRow = gc.row;
                }
            }
        }
    }

private:
    float defaultHp_ = 450.0f;
    bool defaultAsh_ = false;
    bool blockedByHorseshoe_ = true;
    int attackAnim_ = 12;
    const char* skateSpr_ = "";
    const char* walkSpr_ = "";
    bool skipped_ = false;
    bool jumpActive_ = false;
    int jumpTimer_ = 0;
};

class MachineSkateboardMouseEnemy final : public SingleVaultEnemyBase {
public:
    MachineSkateboardMouseEnemy()
        : SingleVaultEnemyBase(450.0f, false, false, 14,
                               "spr_machine_skateboard_mouse_skate",
                               "spr_machine_skateboard_mouse") {}
};

class ClownfishMouseEnemy final : public SingleVaultEnemyBase {
public:
    ClownfishMouseEnemy()
        : SingleVaultEnemyBase(450.0f, true, true, 12,
                               "spr_clownfish_mouse_skate",
                               "spr_clownfish_mouse") {}
};

class SandboardingMouseEnemy final : public SingleVaultEnemyBase {
public:
    SandboardingMouseEnemy()
        : SingleVaultEnemyBase(550.0f, false, true, 12,
                               "spr_sandboarding_mouse_skate",
                               "spr_sandboarding_mouse") {}
};

// Seahorse Mouse (obj_seahorse_mouse): 3600 HP continuous jumper blocked only by tall wall cards!
class SeahorseMouseEnemy final : public Phase4RegularEnemyBase {
public:
    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = 3600.0f;
            maxHp = 3600.0f;
            moveSpeed = 0.60f;
        }
        spriteName = "spr_seahorse_mouse";
        jumpTimer_ = 0;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        if (state == EnemyState::Acting) {
            TickActionControlTimers(world, *this);
            if (hp <= 0.0f) {
                state = EnemyState::Dead;
                spriteName = "spr_seahorse_mouse";
                return;
            }
            if (!isFrozen && !isStun && !isScare) {
                ++jumpTimer_;
                const int fs = isSlowdown ? 12 : 6;
                if (jumpTimer_ >= 22 * fs && jumpTimer_ < 28 * fs) {
                    x = SafeBoardX(x - (isSlowdown ? 1.8f : 3.6f));
                }
                const GridCoord gc = world.WorldToGrid(x, y);
                gridCol = gc.col;
                if (jumpTimer_ >= 28 * fs) {
                    jumpTimer_ = 0;
                    state = EnemyState::Normal;
                    spriteName = "spr_seahorse_mouse";
                    targetCardId = kInvalidEntityId;
                }
            }
            return;
        }

        Phase4RegularEnemyBase::OnStep(world);
        if (state == EnemyState::Attack && !isFrozen && !isStun && !isScare && hp > 0.0f) {
            CardBase* target = world.FindCard(targetCardId);
            if (target != nullptr &&
                !IsTallVaultBlocker(target->cardId, true) &&
                !CellHasBlockCard(world, target->gridCol, target->gridRow, true)) {
                state = EnemyState::Acting;
                jumpTimer_ = 0;
                spriteName = "spr_seahorse_mouse_jump";
                BattleEventBus::Instance().EmitSfx("snd_card_lift", 0.6f);
            }
        }
    }

private:
    int jumpTimer_ = 0;
};

// Shared base for ChargeSpringMouse & UnderseaRepairmanMouse: carries a front shield and places
// a spring/ladder (`GridCell::hasLadder = true`) on defensive cards so itself and allies climb over!
class LadderPlacerEnemyBase : public Phase4RegularEnemyBase {
public:
    LadderPlacerEnemyBase(float defaultHp, float defaultShield,
                          const char* shieldSpr, const char* placeSpr, const char* bareSpr,
                          const char* dropVfxSpr = "")
        : defaultHp_(defaultHp), defaultShield_(defaultShield),
          shieldSpr_(shieldSpr), placeSpr_(placeSpr), bareSpr_(bareSpr),
          dropVfxSpr_(dropVfxSpr) {}

    void OnCreate(BattleWorld& world) override {
        Phase4RegularEnemyBase::OnCreate(world);
        ashProof = true;
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = defaultHp_;
            maxHp = defaultHp_;
            shieldHp = defaultShield_;
            shieldMaxHp = defaultShield_;
            moveSpeed = 0.60f;
        }
        armorDropped_ = (shieldHp <= 0.0f);
        spriteName = (shieldHp > 0.0f) ? shieldSpr_ : bareSpr_;
    }

    float OnTakeDamage(BattleWorld& world, float amount, DamageType type) override {
        if (type == DamageType::Normal && shieldHp > 0.0f) {
            BattleEventBus::Instance().EmitSfx("snd_hit2", 0.55f);
        }
        const float dealt = Phase4RegularEnemyBase::OnTakeDamage(world, amount, type);
        if (shieldHp <= 0.0f && state != EnemyState::Acting) {
            EmitLadderDrop(world);
            spriteName = bareSpr_;
            moveSpeed = 0.30f;
        }
        return dealt;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        if (!placed_ && shieldHp <= 0.0f) {
            EmitLadderDrop(world);
            spriteName = bareSpr_;
            moveSpeed = 0.30f;
        }
        if (state == EnemyState::Acting) {
            TickActionControlTimers(world, *this);
            if (hp <= 0.0f) {
                state = EnemyState::Dead;
                spriteName = bareSpr_;
                return;
            }
            if (shieldHp <= 0.0f) {
                EmitLadderDrop(world);
                state = EnemyState::Normal;
                spriteName = bareSpr_;
                moveSpeed = 0.30f;
                return;
            }
            if (!isFrozen && !isStun && !isScare) {
                ++placeTimer_;
                if (placeTimer_ >= (isSlowdown ? 72 : 36)) {
                    CardBase* target = world.FindCard(targetCardId);
                    if (target != nullptr && target->alive) {
                        GridCell* cell = world.GetCellMutable(target->gridCol, target->gridRow);
                        if (cell != nullptr) {
                            cell->hasLadder = true;
                        }
                    }
                    placed_ = true;
                    shieldHp = 0.0f;
                    moveSpeed = 0.30f;
                    spriteName = bareSpr_;
                    state = EnemyState::Normal;
                    targetCardId = kInvalidEntityId;
                    BattleEventBus::Instance().EmitSfx("snd_place1", 0.7f);
                }
            }
            return;
        }

        EnemyBase::OnStep(world);
        if (!placed_ && shieldHp > 0.0f && state == EnemyState::Attack && !isFrozen && !isStun) {
            CardBase* target = world.FindCard(targetCardId);
            if (target != nullptr && target->alive && IsDefenseWallCard(*target)) {
                const GridCell* cell = world.GetCell(target->gridCol, target->gridRow);
                if (cell != nullptr && !cell->hasLadder) {
                    state = EnemyState::Acting;
                    placeTimer_ = 0;
                    spriteName = placeSpr_;
                }
            }
        }
    }

private:
    void EmitLadderDrop(const BattleWorld& world) {
        if (!placed_ && !armorDropped_) {
            armorDropped_ = true;
            if (dropVfxSpr_ != nullptr && dropVfxSpr_[0] != '\0') {
                const bool isSpring = (enemyId == "charge_spring_mouse");
                SpriteAnimSystem::SpawnArmorDropVisual(
                    dropVfxSpr_, 0,
                    isSpring ? (x - 35.0f) : (x - 38.0f),
                    isSpring ? (y - 26.0f) : (y - 41.0f),
                    y + 4.0f, gridRow, true,
                    IsWaterTile(world, gridCol, gridRow) || enemyId == "undersea_repairman_mouse",
                    isSpring ? -0.6f : -4.0f, -2.0f, 0.8f);
            }
        }
    }

    float defaultHp_ = 2340.0f;
    float defaultShield_ = 1170.0f;
    const char* shieldSpr_ = "";
    const char* placeSpr_ = "";
    const char* bareSpr_ = "";
    const char* dropVfxSpr_ = "";
    int placeTimer_ = 0;
    bool placed_ = false;
    bool armorDropped_ = false;
};

class ChargeSpringMouseEnemy final : public LadderPlacerEnemyBase {
public:
    ChargeSpringMouseEnemy()
        : LadderPlacerEnemyBase(2340.0f, 1170.0f,
                                "spr_charge_spring_mouse_shield",
                                "spr_charge_spring_mouse_place",
                                "spr_charge_spring_mouse",
                                "spr_mouse_spring_2") {}
};

class UnderseaRepairmanMouseEnemy final : public LadderPlacerEnemyBase {
public:
    UnderseaRepairmanMouseEnemy()
        : LadderPlacerEnemyBase(1620.0f, 240.0f,
                                "spr_undersea_repairman_mouse_shield",
                                "spr_undersea_repairman_mouse_place",
                                "spr_undersea_repairman_mouse",
                                "spr_undersea_repairman_ladder_1") {}
};

// Swordfish Mouse (obj_swordfish_mouse): charges up upon entering board, dashes at 1.8 px/frame
// destroying non-base cards in its path until stopped & stunned by horseshoe_crab_bread!
class SwordfishMouseEnemy final : public Phase4RegularEnemyBase {
public:
    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = 1000.0f;
            maxHp = 1000.0f;
            moveSpeed = 0.60f;
        }
        spriteName = "spr_swordfish_mouse";
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;

        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = gc.row;

        if (!dashStarted_ && gridCol <= 8 && hp > 0.0f && !isFrozen && !isStun && !isScare) {
            dashStarted_ = true;
            state = EnemyState::Appear;
            phaseTimer_ = 0;
            spriteName = "spr_swordfish_mouse_ready";
        }

        if (state == EnemyState::Appear || state == EnemyState::Acting || state == EnemyState::Dig) {
            if (iceTimer > 0) { --iceTimer; isSlowdown = true; } else { isSlowdown = false; }
            if (frozenTimer > 0) { --frozenTimer; isFrozen = true; } else { isFrozen = false; }
            if (scareTimer > 0) { --scareTimer; isScare = true; } else { isScare = false; }
            if (stunTimer > 0) { --stunTimer; isStun = true; } else { isStun = false; }
            if (flashValue > 0.0f) flashValue = std::max(0.0f, flashValue - 10.0f);
            if (hp <= 0.0f) {
                state = EnemyState::Dead;
                spriteName = "spr_swordfish_mouse";
                return;
            }
            if (isFrozen || isStun || isScare) return;

            ++phaseTimer_;
            const int fs5 = isSlowdown ? 10 : 5;
            if (state == EnemyState::Appear) {
                if (phaseTimer_ >= 29 * fs5) {
                    phaseTimer_ = 0;
                    state = EnemyState::Acting;
                    spriteName = "spr_swordfish_mouse_dash";
                    BattleEventBus::Instance().EmitSfx("snd_mouse_wave_attack", 0.75f);
                }
            } else if (state == EnemyState::Acting) {
                x -= (isSlowdown ? 0.90f : 1.80f) * moveSpeedModify;
                const GridCoord cur = world.WorldToGrid(x, y);
                gridCol = cur.col;
                if (cur.valid) {
                    bool blockedByCrab = false;
                    for (const auto& up : world.GetCards()) {
                        CardBase* c = up.get();
                        if (c == nullptr || !c->alive || c->gridCol != cur.col || c->gridRow != gridRow) {
                            continue;
                        }
                        if (IsProtectedFromInstantKill(*c, true)) {
                            continue;
                        }
                        if (c->cardId == "horseshoe_crab_bread") {
                            c->OnDamaged(world, 300.0f);
                            blockedByCrab = true;
                            break;
                        }
                        c->OnDamaged(world, c->hp + 9999.0f);
                        if (c->hp <= 0.0f) c->alive = false;
                    }
                    if (blockedByCrab) {
                        phaseTimer_ = 0;
                        state = EnemyState::Dig;
                        spriteName = "spr_swordfish_mouse_stun";
                        BattleEventBus::Instance().EmitSfx("snd_hit3", 0.8f);
                        return;
                    }
                }
                if (x <= kGridOffsetX + 24.0f) {
                    state = EnemyState::Normal;
                    spriteName = "spr_swordfish_mouse";
                    phaseTimer_ = 0;
                }
            } else if (state == EnemyState::Dig) {
                if (phaseTimer_ >= 30 * fs5) {
                    phaseTimer_ = 0;
                    state = EnemyState::Normal;
                    spriteName = "spr_swordfish_mouse";
                }
            }
            return;
        }

        EnemyBase::OnStep(world);
    }

private:
    int phaseTimer_ = 0;
    bool dashStarted_ = false;
};

// ============================================================================
// 4. Subterranean Tunnelers (Sardine Mouse & Desert Mole)
// ============================================================================

class RearTunnelerBase : public Phase4RegularEnemyBase {
public:
    RearTunnelerBase(bool defaultAsh, const char* digSpr, const char* appearSpr,
                     const char* stunSpr, const char* walkSpr)
        : defaultAsh_(defaultAsh), digSpr_(digSpr), appearSpr_(appearSpr),
          stunSpr_(stunSpr), walkSpr_(walkSpr) {}

    void OnCreate(BattleWorld& world) override {
        Phase4RegularEnemyBase::OnCreate(world);
        ashProof = defaultAsh_;
        canUseLadder = false;
        drawScaleX = 1.0f;
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = 500.0f;
            maxHp = 500.0f;
        }
        moveSpeed = 0.90f;
        feature = TargetFeature::Underground;
        state = EnemyState::Dig;
        spriteName = digSpr_;
        phaseTimer_ = 0;
        reverseWalking_ = false;
    }

    float OnTakeDamage(BattleWorld& world, float amount, DamageType type) override {
        // While underground in Dig state, straight bullets pass harmlessly overhead!
        if (state == EnemyState::Dig && (type == DamageType::Normal || type == DamageType::Ice)) {
            return 0.0f;
        }
        return Phase4RegularEnemyBase::OnTakeDamage(world, amount, type);
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;

        if (!reverseWalking_) {
            const GridCoord gc = world.WorldToGrid(x, y);
            gridCol = gc.col;
            gridRow = gc.row;

            if (iceTimer > 0) { --iceTimer; isSlowdown = true; } else { isSlowdown = false; }
            if (frozenTimer > 0) { --frozenTimer; isFrozen = true; } else { isFrozen = false; }
            if (scareTimer > 0) { --scareTimer; isScare = true; } else { isScare = false; }
            if (stunTimer > 0) { --stunTimer; isStun = true; } else { isStun = false; }
            if (flashValue > 0.0f) flashValue = std::max(0.0f, flashValue - 10.0f);

            if (hp <= 0.0f) {
                state = EnemyState::Dead;
                spriteName = walkSpr_;
                return;
            }
            if (isFrozen || isStun || isScare) return;

            ++phaseTimer_;
            if (state == EnemyState::Dig) {
                const float spd = isSlowdown ? 0.45f : 0.90f;
                x -= spd * moveSpeedModify;
                if (x <= kGridOffsetX + 12.0f) {
                    x = kGridOffsetX + 12.0f;
                    state = EnemyState::Appear;
                    feature = TargetFeature::Land;
                    spriteName = appearSpr_;
                    phaseTimer_ = 0;
                }
            } else if (state == EnemyState::Appear) {
                if (phaseTimer_ >= (isSlowdown ? 144 : 72)) {
                    state = EnemyState::Acting;
                    spriteName = stunSpr_;
                    phaseTimer_ = 0;
                }
            } else {
                if (phaseTimer_ >= (isSlowdown ? 240 : 120)) {
                    reverseWalking_ = true;
                    drawScaleX = -1.0f;
                    state = EnemyState::Normal;
                    spriteName = walkSpr_;
                    moveSpeed = 0.15f;
                    phaseTimer_ = 0;
                }
            }
            return;
        }

        // Surfaced behind col 0: walks RIGHTWARD eating cards from the rear!
        drawScaleX = -1.0f;
        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = gc.row;
        if (iceTimer > 0) { --iceTimer; isSlowdown = true; } else { isSlowdown = false; }
        if (frozenTimer > 0) { --frozenTimer; isFrozen = true; } else { isFrozen = false; }
        if (scareTimer > 0) { --scareTimer; isScare = true; } else { isScare = false; }
        if (stunTimer > 0) { --stunTimer; isStun = true; } else { isStun = false; }
        if (flashValue > 0.0f) flashValue = std::max(0.0f, flashValue - 10.0f);
        if (hp <= 0.0f) {
            state = EnemyState::Dead;
            return;
        }
        if (isFrozen || isStun || isScare) return;

        CardBase* rearTarget = nullptr;
        for (const auto& up : world.GetCards()) {
            CardBase* c = up.get();
            if (c == nullptr || !c->alive || c->hp <= 0.0f || c->gridRow != gridRow) continue;
            if (c->layer == CardLayer::Floating) continue;
            const float dx = c->x - x;
            if (dx >= -15.0f && dx <= 85.0f) {
                if (rearTarget == nullptr || c->x < rearTarget->x ||
                    (c->x == rearTarget->x && c->layer > rearTarget->layer)) {
                    rearTarget = c;
                }
            }
        }

        if (rearTarget != nullptr) {
            state = EnemyState::Attack;
            ++attackTimer;
            const int cyc = isSlowdown ? (atkCycle * 2) : atkCycle;
            if (attackTimer >= cyc) {
                attackTimer = 0;
                if (!rearTarget->invincible) {
                    rearTarget->OnDamaged(world, atk);
                    BattleEventBus::Instance().EmitSfx("snd_chomp1", 0.6f);
                }
            }
        } else {
            state = EnemyState::Normal;
            const float spd = isSlowdown ? (moveSpeed * 0.5f) : moveSpeed;
            x += spd * moveSpeedModify;
            const float rightEdge = world.GridToWorld(world.GetCols() - 1, gridRow).x + 40.0f;
            if (x >= rightEdge) {
                // Reached right border after clearing lane from behind -> despawn cleanly as exited
                hp = 0.0f;
                alive = false;
            }
        }
    }

private:
    bool defaultAsh_ = false;
    const char* digSpr_ = "";
    const char* appearSpr_ = "";
    const char* stunSpr_ = "";
    const char* walkSpr_ = "";
    int phaseTimer_ = 0;
    bool reverseWalking_ = false;
};

class SardineMouseEnemy final : public RearTunnelerBase {
public:
    SardineMouseEnemy()
        : RearTunnelerBase(true, "spr_sardine_mouse_dig", "spr_sardine_mouse_appear",
                           "spr_sardine_mouse_stun", "spr_sardine_mouse") {}
};

class DesertMoleEnemy final : public RearTunnelerBase {
public:
    DesertMoleEnemy()
        : RearTunnelerBase(false, "spr_desert_mole_dig", "spr_desert_mole_appear",
                           "spr_desert_mole_stun", "spr_desert_mole") {}
};

// ============================================================================
// 5. Airborne Gliders, Paratroopers, Bombers & Barrier Droppers
// ============================================================================

// Machine Flag Mouse: flies with 1200 air-helmet HP, drops to land when helmet breaks or near col 1.
class MachineFlagMouseEnemy final : public Phase4RegularEnemyBase {
public:
    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        ashProof = true;
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = 1600.0f;
            maxHp = 1600.0f;
            moveSpeed = 0.72f;
        }
        // Convert airborne shield into helmetHp so anti-air Ice can chill while airborne
        shieldHp = 0.0f;
        shieldMaxHp = 0.0f;
        const float total = hp;
        helmetHp = total * 0.75f;
        helmetMaxHp = helmetHp;
        hp = std::max(1.0f, total - helmetHp);
        maxHp = hp;
        feature = TargetFeature::Air;
        state = EnemyState::Appear;
        spriteName = "spr_machine_flag_mouse_air";
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        if (state == EnemyState::Appear || state == EnemyState::Acting) {
            const GridCoord gc = world.WorldToGrid(x, y);
            gridCol = gc.col;
            gridRow = gc.row;
            if (iceTimer > 0) { --iceTimer; isSlowdown = true; } else { isSlowdown = false; }
            if (frozenTimer > 0) { --frozenTimer; isFrozen = true; } else { isFrozen = false; }
            if (stunTimer > 0) { --stunTimer; isStun = true; } else { isStun = false; }
            if (flashValue > 0.0f) flashValue = std::max(0.0f, flashValue - 10.0f);
            if (hp <= 0.0f) {
                state = EnemyState::Dead;
                spriteName = "spr_machine_flag_mouse_land";
                return;
            }
            if (isFrozen || isStun) return;

            if (state == EnemyState::Appear) {
                const float spd = isSlowdown ? (moveSpeed * 0.5f) : moveSpeed;
                x -= spd * moveSpeedModify;
                if (helmetHp <= 0.0f || x <= kGridOffsetX + 150.0f) {
                    state = EnemyState::Acting;
                    dropTicks_ = 0;
                    spriteName = "spr_machine_flag_mouse_drop";
                }
            } else {
                feature = TargetFeature::Land;
                ++dropTicks_;
                if (dropTicks_ >= (isSlowdown ? 80 : 40)) {
                    helmetHp = 0.0f;
                    moveSpeed = 0.36f;
                    spriteName = "spr_machine_flag_mouse_land";
                    state = EnemyState::Normal;
                }
            }
            return;
        }
        EnemyBase::OnStep(world);
    }

private:
    int dropTicks_ = 0;
};

// Flight Barrier Mouse & Windmill Fish Mouse: fly to col 4..6, drop obstacle/urchin, then land!
class AerialBarrierDropperBase : public Phase4RegularEnemyBase {
public:
    AerialBarrierDropperBase(float defaultHp, const char* airSpr, const char* dropSpr,
                             const char* landSpr, const char* barrierSpr)
        : defaultHp_(defaultHp), airSpr_(airSpr), dropSpr_(dropSpr),
          landSpr_(landSpr), barrierSpr_(barrierSpr) {}

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        ashProof = true;
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = defaultHp_;
            maxHp = defaultHp_;
        }
        moveSpeed = 0.72f;
        feature = TargetFeature::Air;
        state = EnemyState::Appear;
        spriteName = airSpr_;
        targetCol_ = world.NextRandomInt(4, std::max(4, std::min(6, world.GetCols() - 1)));
        baseY_ = y;
        y -= 28.0f;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        if (state == EnemyState::Appear || state == EnemyState::Acting) {
            if (iceTimer > 0) { --iceTimer; isSlowdown = true; } else { isSlowdown = false; }
            if (frozenTimer > 0) { --frozenTimer; isFrozen = true; } else { isFrozen = false; }
            if (stunTimer > 0) { --stunTimer; isStun = true; } else { isStun = false; }
            if (flashValue > 0.0f) flashValue = std::max(0.0f, flashValue - 10.0f);
            if (hp <= 0.0f) {
                y = baseY_;
                state = EnemyState::Dead;
                spriteName = landSpr_;
                return;
            }
            if (isFrozen || isStun) return;

            const WorldPos targetWp = world.GridToWorld(targetCol_, gridRow);
            if (state == EnemyState::Appear) {
                const float spd = isSlowdown ? (moveSpeed * 0.5f) : moveSpeed;
                x -= spd * moveSpeedModify;
                if (hp <= maxHp * 0.05f || x <= targetWp.x + 65.0f) {
                    state = EnemyState::Acting;
                    dropTicks_ = 0;
                    spriteName = dropSpr_;
                }
            } else {
                feature = TargetFeature::Land;
                ++dropTicks_;
                y = std::min(baseY_, y + (isSlowdown ? 0.5f : 1.0f));
                if (dropTicks_ == 1 && hp > maxHp * 0.05f) {
                    DamageCellCards(world, targetCol_, gridRow, 180.0f, true);
                    BattleEventBus::Instance().EmitVfx(barrierSpr_, targetWp.x, targetWp.y, 1.5f, 60);
                    BattleEventBus::Instance().EmitSfx("snd_place2", 0.7f);
                }
                if (dropTicks_ >= (isSlowdown ? 72 : 36)) {
                    y = baseY_;
                    moveSpeed = 0.36f;
                    spriteName = landSpr_;
                    state = EnemyState::Normal;
                }
            }
            const GridCoord gc = world.WorldToGrid(x, baseY_);
            gridCol = gc.col;
            return;
        }
        EnemyBase::OnStep(world);
    }

private:
    float defaultHp_ = 660.0f;
    const char* airSpr_ = "";
    const char* dropSpr_ = "";
    const char* landSpr_ = "";
    const char* barrierSpr_ = "";
    int targetCol_ = 5;
    int dropTicks_ = 0;
    float baseY_ = 0.0f;
};

class FlightBarrierMouseEnemy final : public AerialBarrierDropperBase {
public:
    FlightBarrierMouseEnemy()
        : AerialBarrierDropperBase(660.0f, "spr_flight_barrier_mouse_air",
                                   "spr_flight_barrier_mouse_drop",
                                   "spr_flight_barrier_mouse_land",
                                   "spr_flight_barrier_mouse_pig") {}
};

class WindmillFishMouseEnemy final : public AerialBarrierDropperBase {
public:
    WindmillFishMouseEnemy()
        : AerialBarrierDropperBase(1000.0f, "spr_windmill_fish_mouse_air",
                                   "spr_windmill_fish_mouse_drop",
                                   "spr_windmill_fish_mouse_land",
                                   "spr_windmill_fish_mouse_urchin") {}
};

// Paratrooper Mouse & Carpet Mouse: drop vertically from sky onto a mid-board cell,
// covering/suppressing the card there with melon-rind / carpet shield before marching!
class SkyDropCoverEnemyBase : public Phase4RegularEnemyBase {
public:
    SkyDropCoverEnemyBase(float defaultHp, int minCol, int maxCol, bool landRowOnly,
                          const char* airSpr, const char* dropSpr,
                          const char* walkSpr, const char* coverSpr)
        : defaultHp_(defaultHp), minCol_(minCol), maxCol_(maxCol), landRowOnly_(landRowOnly),
          airSpr_(airSpr), dropSpr_(dropSpr), walkSpr_(walkSpr), coverSpr_(coverSpr) {}

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = defaultHp_;
            maxHp = defaultHp_;
            moveSpeed = 0.30f;
        }
        int chosenRow = ClampRow(world, gridRow);
        if (landRowOnly_) {
            for (int tries = 0; tries < 16; ++tries) {
                const int r = world.NextRandomInt(0, std::max(0, world.GetRows() - 1));
                const GridCell* cell = world.GetCell(0, r);
                if (cell == nullptr || cell->terrain != TerrainType::Water) {
                    chosenRow = r;
                    break;
                }
            }
        }
        gridRow = chosenRow;
        targetCol_ = world.NextRandomInt(ClampCol(world, minCol_), ClampCol(world, maxCol_));
        const WorldPos wp = world.GridToWorld(targetCol_, gridRow);
        x = wp.x + 8.0f;
        targetY_ = wp.y;
        y = std::max(10.0f, targetY_ - 260.0f);
        gridCol = targetCol_;
        feature = TargetFeature::Air;
        state = EnemyState::Appear;
        spriteName = airSpr_;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        if (state == EnemyState::Appear || state == EnemyState::Acting) {
            if (iceTimer > 0) { --iceTimer; isSlowdown = true; } else { isSlowdown = false; }
            if (frozenTimer > 0) { --frozenTimer; isFrozen = true; } else { isFrozen = false; }
            if (stunTimer > 0) { --stunTimer; isStun = true; } else { isStun = false; }
            if (flashValue > 0.0f) flashValue = std::max(0.0f, flashValue - 10.0f);
            if (hp <= 0.0f) {
                y = targetY_;
                state = EnemyState::Dead;
                spriteName = walkSpr_;
                return;
            }
            if (isFrozen || isStun) return;

            if (state == EnemyState::Appear) {
                y += isSlowdown ? 2.5f : 5.0f;
                if (y >= targetY_) {
                    y = targetY_;
                    feature = TargetFeature::Land;
                    state = EnemyState::Acting;
                    actTicks_ = 0;
                    spriteName = dropSpr_;
                    // Suppress / freeze & damage card under cover shield!
                    for (const auto& up : world.GetCards()) {
                        CardBase* c = up.get();
                        if (c != nullptr && c->alive && c->gridCol == targetCol_ &&
                            c->gridRow == gridRow && c->layer != CardLayer::Base) {
                            c->OnDamaged(world, 220.0f);
                            FreezeCard(*c, 240, false);
                        }
                    }
                    const int coverDur = (std::string(coverSpr_) == "spr_carpet_mouse_shield") ? 30 : 40;
                    BattleEventBus::Instance().EmitVfx(coverSpr_, x - 10.0f, y, 1.5f, coverDur);
                    BattleEventBus::Instance().EmitSfx("snd_place2", 0.7f);
                }
            } else {
                ++actTicks_;
                const int foldTicks = (std::string(dropSpr_) == "spr_carpet_mouse_drop")
                                          ? (isSlowdown ? 70 : 35)
                                          : (isSlowdown ? 72 : 36);
                if (actTicks_ >= foldTicks) {
                    state = EnemyState::Normal;
                    spriteName = walkSpr_;
                }
            }
            return;
        }
        EnemyBase::OnStep(world);
    }

private:
    float defaultHp_ = 280.0f;
    int minCol_ = 2;
    int maxCol_ = 6;
    bool landRowOnly_ = false;
    const char* airSpr_ = "";
    const char* dropSpr_ = "";
    const char* walkSpr_ = "";
    const char* coverSpr_ = "";
    int targetCol_ = 4;
    int actTicks_ = 0;
    float targetY_ = 0.0f;
};

class ParatrooperMouseEnemy final : public SkyDropCoverEnemyBase {
public:
    ParatrooperMouseEnemy()
        : SkyDropCoverEnemyBase(280.0f, 2, 6, false,
                                "spr_paratrooper_mouse_air",
                                "spr_paratrooper_mouse_air",
                                "spr_paratrooper_mouse",
                                "spr_paratrooper_mouse_shield") {}
};

class CarpetMouseEnemy final : public SkyDropCoverEnemyBase {
public:
    CarpetMouseEnemy()
        : SkyDropCoverEnemyBase(1800.0f, 4, 6, true,
                                "spr_carpet_mouse_air",
                                "spr_carpet_mouse_drop",
                                "spr_carpet_mouse",
                                "spr_carpet_mouse_shield") {}
};

// Machine Bomb Mouse & Hot Balloon Mouse: fly overhead bombing cols 6, 4, 2, then land at col 1!
class AerialCarpetBomberBase : public Phase4RegularEnemyBase {
public:
    AerialCarpetBomberBase(float defaultHp, float defaultSpd, float airArmorRatio,
                           const char* airSpr, const char* noBombAirSpr, const char* actSpr,
                           const char* dropSpr, const char* landSpr, const char* bombVfx)
        : defaultHp_(defaultHp), defaultSpd_(defaultSpd), airArmorRatio_(airArmorRatio),
          airSpr_(airSpr), noBombAirSpr_(noBombAirSpr), actSpr_(actSpr), dropSpr_(dropSpr),
          landSpr_(landSpr), bombVfx_(bombVfx) {}

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        ashProof = true;
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = defaultHp_;
            maxHp = defaultHp_;
            moveSpeed = defaultSpd_;
        }
        shieldHp = 0.0f;
        shieldMaxHp = 0.0f;
        const float total = hp;
        helmetHp = total * airArmorRatio_;
        helmetMaxHp = helmetHp;
        hp = std::max(1.0f, total - helmetHp);
        maxHp = hp;
        feature = TargetFeature::Air;
        state = EnemyState::Appear;
        spriteName = airSpr_;
        bombedCols_.fill(true);
        // Bomb columns 2, 4, 6 matching upstream `bomb_col = [1,1,0,1,0,1,0,1,1]`
        bombedCols_[2] = false;
        bombedCols_[4] = false;
        bombedCols_[6] = false;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        if (state == EnemyState::Appear || state == EnemyState::Dig || state == EnemyState::Acting) {
            const GridCoord gc = world.WorldToGrid(x, y);
            gridCol = gc.col;
            gridRow = gc.row;
            if (iceTimer > 0) { --iceTimer; isSlowdown = true; } else { isSlowdown = false; }
            if (frozenTimer > 0) { --frozenTimer; isFrozen = true; } else { isFrozen = false; }
            if (stunTimer > 0) { --stunTimer; isStun = true; } else { isStun = false; }
            if (flashValue > 0.0f) flashValue = std::max(0.0f, flashValue - 10.0f);
            if (hp <= 0.0f) {
                state = EnemyState::Dead;
                spriteName = landSpr_;
                return;
            }
            if (isFrozen || isStun) return;

            if (state == EnemyState::Appear) {
                const bool allBombsSpent = bombedCols_[2] && bombedCols_[4] && bombedCols_[6];
                spriteName = allBombsSpent ? noBombAirSpr_ : airSpr_;
                const float spd = isSlowdown ? (moveSpeed * 0.5f) : moveSpeed;
                x -= spd * moveSpeedModify;
                const int c = ClampInt(gridCol, 0, 8);
                if (gc.valid && !bombedCols_[static_cast<size_t>(c)]) {
                    bombedCols_[static_cast<size_t>(c)] = true;
                    state = EnemyState::Dig;
                    phaseTicks_ = 0;
                    bombTargetCol_ = c;
                    spriteName = actSpr_;
                    return;
                }
                if (helmetHp <= 0.0f || x <= kGridOffsetX + 150.0f) {
                    state = EnemyState::Acting;
                    phaseTicks_ = 0;
                    spriteName = dropSpr_;
                }
            } else if (state == EnemyState::Dig) {
                ++phaseTicks_;
                const int bombTick = isSlowdown ? 36 : 18;
                const int endTick = isSlowdown ? 60 : 30;
                if (phaseTicks_ < bombTick) {
                    const WorldPos wp = world.GridToWorld(bombTargetCol_, gridRow);
                    const float u = static_cast<float>(phaseTicks_) /
                                    static_cast<float>(std::max(1, bombTick));
                    const float startY = (y + 34.0f) - 75.0f;
                    const float landY = wp.y + 22.0f;
                    TransientProjectileVisual vis{};
                    vis.trackKey = (static_cast<uint32_t>(id) << 4u) |
                                   static_cast<uint32_t>(bombTargetCol_ & 0xFu);
                    vis.spriteName = (enemyId == "machine_bomb_mouse")
                                         ? "spr_machine_bomb_mouse_bomb"
                                         : "spr_hot_ballon_mouse_bullet";
                    vis.frame = 0;
                    vis.x = x + (wp.x - x) * u;
                    vis.y = startY + (landY - startY) * u;
                    vis.gridRow = gridRow;
                    SpriteAnimSystem::SubmitTransientProjectile(vis);
                }
                if (phaseTicks_ == bombTick) {
                    DestroyCellCards(world, bombTargetCol_, gridRow, true);
                    const WorldPos wp = world.GridToWorld(bombTargetCol_, gridRow);
                    const int bombVfxDur =
                        (std::string(bombVfx_) == "spr_machine_bomb_mouse_bomb_effect") ? 75 : 30;
                    BattleEventBus::Instance().EmitVfx(bombVfx_, wp.x, wp.y, 1.5f, bombVfxDur);
                    BattleEventBus::Instance().EmitSfx("snd_coke_bomb_explode", 0.8f);
                }
                if (phaseTicks_ >= endTick) {
                    state = EnemyState::Appear;
                    const bool allBombsSpent = bombedCols_[2] && bombedCols_[4] && bombedCols_[6];
                    spriteName = allBombsSpent ? noBombAirSpr_ : airSpr_;
                    phaseTicks_ = 0;
                }
            } else if (state == EnemyState::Acting) {
                feature = TargetFeature::Land;
                ++phaseTicks_;
                if (phaseTicks_ >= (isSlowdown ? 80 : 40)) {
                    helmetHp = 0.0f;
                    moveSpeed = 0.30f;
                    spriteName = landSpr_;
                    state = EnemyState::Normal;
                }
            }
            return;
        }
        EnemyBase::OnStep(world);
    }

private:
    float defaultHp_ = 2340.0f;
    float defaultSpd_ = 0.30f;
    float airArmorRatio_ = 0.40f;
    const char* airSpr_ = "";
    const char* noBombAirSpr_ = "";
    const char* actSpr_ = "";
    const char* dropSpr_ = "";
    const char* landSpr_ = "";
    const char* bombVfx_ = "";
    std::array<bool, 9> bombedCols_{};
    int bombTargetCol_ = 4;
    int phaseTicks_ = 0;
};

class MachineBombMouseEnemy final : public AerialCarpetBomberBase {
public:
    MachineBombMouseEnemy()
        : AerialCarpetBomberBase(2340.0f, 0.30f, 940.0f / 2340.0f,
                                 "spr_machine_bomb_mouse_air",
                                 "spr_machine_bomb_mouse_air_nobomb",
                                 "spr_machine_bomb_mouse_air",
                                 "spr_machine_bomb_mouse_drop",
                                 "spr_machine_bomb_mouse_land",
                                 "spr_machine_bomb_mouse_bomb_effect") {}
};

class HotBallonMouseEnemy final : public AerialCarpetBomberBase {
public:
    HotBallonMouseEnemy()
        : AerialCarpetBomberBase(2000.0f, 0.60f, 1990.0f / 2000.0f,
                                 "spr_hot_ballon_mouse_air",
                                 "spr_hot_ballon_mouse_air",
                                 "spr_hot_ballon_mouse_act",
                                 "spr_hot_ballon_mouse_drop",
                                 "spr_hot_ballon_mouse_land",
                                 "spr_hot_ballon_mouse_bullet_effect") {}
};

// Kamikaze Glider Mouse (obj_kamikaze_glider_mouse): upon taking ANY hit or reaching mid-board,
// dives at double speed and detonates on its grid cell!
class KamikazeGliderMouseEnemy final : public Phase4RegularEnemyBase {
public:
    void OnCreate(BattleWorld& world) override {
        Phase4RegularEnemyBase::OnCreate(world);
        ashProof = true;
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = 2340.0f;
            maxHp = 2340.0f;
            moveSpeed = 0.60f;
        }
        shieldHp = 0.0f;
        shieldMaxHp = 0.0f;
        feature = TargetFeature::Air;
        state = EnemyState::Appear;
        spriteName = "spr_kamikaze_glider_mouse_air";
    }

    float OnTakeDamage(BattleWorld& world, float amount, DamageType type) override {
        const float dealt = Phase4RegularEnemyBase::OnTakeDamage(world, amount, type);
        if (dealt > 0.0f && state == EnemyState::Appear && hp > 0.0f) {
            BeginDive();
        }
        return dealt;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = gc.row;
        if (iceTimer > 0) { --iceTimer; isSlowdown = true; } else { isSlowdown = false; }
        if (frozenTimer > 0) { --frozenTimer; isFrozen = true; } else { isFrozen = false; }
        if (stunTimer > 0) { --stunTimer; isStun = true; } else { isStun = false; }
        if (flashValue > 0.0f) flashValue = std::max(0.0f, flashValue - 10.0f);
        if (hp <= 0.0f) {
            state = EnemyState::Dead;
            return;
        }
        if (isFrozen || isStun) return;

        const float spd = (isSlowdown ? (moveSpeed * 0.5f) : moveSpeed) * moveSpeedModify;
        x -= spd;

        if (state == EnemyState::Appear) {
            if (x <= kGridOffsetX + 350.0f) {
                BeginDive();
            }
        } else if (state == EnemyState::Acting) {
            ++diveTicks_;
            if (diveTicks_ >= (isSlowdown ? 80 : 40)) {
                state = EnemyState::Dig;
                feature = TargetFeature::Land;
                diveTicks_ = 0;
                spriteName = "spr_kamikaze_glider_mouse_land";
            }
        } else if (state == EnemyState::Dig) {
            ++diveTicks_;
            const bool hitCard = gc.valid && (world.FindFrontmostCardInCell(gc.col, gridRow) != nullptr);
            if (diveTicks_ >= (isSlowdown ? 396 : 198) ||
                (diveTicks_ >= (isSlowdown ? 72 : 36) && hitCard) ||
                x <= kGridOffsetX + 30.0f) {
                if (gc.valid) {
                    DestroyCellCards(world, gc.col, gridRow, true);
                    const WorldPos wp = world.GridToWorld(gc.col, gridRow);
                    BattleEventBus::Instance().EmitVfx("spr_kamikaze_glider_mouse_effect", wp.x, wp.y, 1.6f, 45);
                }
                BattleEventBus::Instance().EmitSfx("snd_mouse_explode", 0.9f);
                hp = 0.0f;
                alive = false;
            }
        }
    }

    void OnDie(BattleWorld& /*world*/) override {
        BattleEventBus::Instance().EmitVfx("spr_arson_mouse_bullet_effect", x, y - 20.0f, 1.1f, 35);
    }

private:
    void BeginDive() {
        state = EnemyState::Acting;
        spriteName = "spr_kamikaze_glider_mouse_drop";
        moveSpeed = 1.20f;
        diveTicks_ = 0;
    }

    int diveTicks_ = 0;
};

// Machine Bee (obj_machine_bee): fast flying aerial striker summoned by MachineBeehiveMouse!
class MachineBeeEnemy final : public Phase4RegularEnemyBase {
public:
    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        ashProof = true;
        feature = TargetFeature::Air;
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = 1170.0f;
            maxHp = 1170.0f;
            moveSpeed = 0.90f;
            atk = 20.0f;
            atkCycle = 36;
        }
        spriteName = "spr_machine_bee";
    }
};

// ============================================================================
// 6. Carriers, Submarines, Beehive & Magician Summoners
// ============================================================================

// Shared carrier deployment cycle for AircraftCarrier, UnderseaSubmarine1, UnderseaSubmarine2:
// immune to ice/freeze/scare (Step_2.gml), advances to col 7, deploys 3 elite units across
// rows [gridRow - 1, gridRow, gridRow + 1], then retreats off the right edge!
class CarrierDeployerBase : public Phase4RegularEnemyBase {
public:
    CarrierDeployerBase(float defaultHp, int deployTick, int releaseTotalTicks,
                        const char* moveSpr, const char* releaseMidSpr,
                        const char* releaseTopSpr, const char* releaseBotSpr,
                        const char* payloadEnemyId)
        : defaultHp_(defaultHp), deployTick_(deployTick), releaseTotalTicks_(releaseTotalTicks),
          moveSpr_(moveSpr), releaseMidSpr_(releaseMidSpr),
          releaseTopSpr_(releaseTopSpr), releaseBotSpr_(releaseBotSpr),
          payloadEnemyId_(payloadEnemyId) {}

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        ashProof = true;
        feature = TargetFeature::Air;
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = defaultHp_;
            maxHp = defaultHp_;
            moveSpeed = 0.60f;
        }
        state = EnemyState::Appear;
        spriteName = moveSpr_;
        actTicks_ = 0;
        deployed_ = false;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        // Upstream Step_2.gml clears chill/freeze/scare on carriers every frame
        iceTimer = 0;
        isSlowdown = false;
        frozenTimer = 0;
        isFrozen = false;
        scareTimer = 0;
        isScare = false;
        if (flashValue > 0.0f) flashValue = std::max(0.0f, flashValue - 10.0f);
        if (hp <= 0.0f) {
            state = EnemyState::Dead;
            spriteName = moveSpr_;
            return;
        }

        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = ClampRow(world, gridRow);

        const float col9X = world.GridToWorld(world.GetCols(), gridRow).x;
        const float spd = ((x > col9X) ? 1.20f : 0.60f) * moveSpeedModify;

        if (state == EnemyState::Appear) {
            x -= spd;
            const float deployX = world.GridToWorld(std::min(7, world.GetCols() - 1), gridRow).x;
            if (x <= deployX) {
                state = EnemyState::Acting;
                actTicks_ = 0;
                if (gridRow == 0) {
                    spriteName = releaseTopSpr_;
                } else if (gridRow >= world.GetRows() - 1) {
                    spriteName = releaseBotSpr_;
                } else {
                    spriteName = releaseMidSpr_;
                }
            }
        } else if (state == EnemyState::Acting) {
            ++actTicks_;
            if (actTicks_ == deployTick_ && !deployed_) {
                deployed_ = true;
                world.SpawnEnemy(payloadEnemyId_, gridRow, x + 24.0f, 1.0f);
                if (gridRow > 0) {
                    world.SpawnEnemy(payloadEnemyId_, gridRow - 1, x + 24.0f, 1.0f);
                }
                if (gridRow + 1 < world.GetRows()) {
                    world.SpawnEnemy(payloadEnemyId_, gridRow + 1, x + 24.0f, 1.0f);
                }
                BattleEventBus::Instance().EmitSfx("snd_mouse_wave_attack", 0.85f);
            }
            if (actTicks_ >= releaseTotalTicks_) {
                state = EnemyState::Dig;
                actTicks_ = 0;
                spriteName = moveSpr_;
            }
        } else if (state == EnemyState::Dig) {
            x += spd;
            if (x >= kLogicalWidth + 40.0f) {
                hp = 0.0f;
                alive = false;
            }
        }
    }

private:
    float defaultHp_ = 3510.0f;
    int deployTick_ = 194;
    int releaseTotalTicks_ = 265;
    const char* moveSpr_ = "";
    const char* releaseMidSpr_ = "";
    const char* releaseTopSpr_ = "";
    const char* releaseBotSpr_ = "";
    const char* payloadEnemyId_ = "";
    int actTicks_ = 0;
    bool deployed_ = false;
};

class AircraftCarrierEnemy final : public CarrierDeployerBase {
public:
    AircraftCarrierEnemy()
        : CarrierDeployerBase(3510.0f, 194, 265, "spr_aircraft_carrier",
                              "spr_aircraft_carrier_release_1",
                              "spr_aircraft_carrier_release_2",
                              "spr_aircraft_carrier_release_3",
                              "machine_bomb_mouse") {}
};

class UnderseaSubmarine1Enemy final : public CarrierDeployerBase {
public:
    UnderseaSubmarine1Enemy()
        : CarrierDeployerBase(3600.0f, 169, 180, "spr_undersea_submarine",
                              "spr_undersea_submarine_release_1",
                              "spr_undersea_submarine_release_1",
                              "spr_undersea_submarine_release_1",
                              "undersea_panda_mouse") {}
};

class UnderseaSubmarine2Enemy final : public CarrierDeployerBase {
public:
    UnderseaSubmarine2Enemy()
        : CarrierDeployerBase(3600.0f, 169, 180, "spr_undersea_submarine",
                              "spr_undersea_submarine_release_2",
                              "spr_undersea_submarine_release_2",
                              "spr_undersea_submarine_release_2",
                              "windmill_fish_mouse") {}
};

// Machine Beehive Mouse (obj_machine_beehive_mouse): releases up to 3 machine_bee across 3 rows!
class MachineBeehiveMouseEnemy final : public Phase4RegularEnemyBase {
public:
    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        ashProof = true;
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = 2340.0f;
            maxHp = 2340.0f;
            moveSpeed = 0.60f;
            atkCycle = 18;
        }
        spriteName = "spr_machine_beehive_mouse";
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = ClampRow(world, gridRow);

        if (!beeReleased_ && hp > 0.0f && !isFrozen && !isStun && !isScare &&
            (gridCol <= 7 || state == EnemyState::Attack)) {
            beeReleased_ = true;
            state = EnemyState::Acting;
            releaseTicks_ = 0;
            if (gridRow == 0) {
                spriteName = "spr_machine_beehive_release_2";
            } else if (gridRow >= world.GetRows() - 1) {
                spriteName = "spr_machine_beehive_release_3";
            } else {
                spriteName = "spr_machine_beehive_release_1";
            }
        }

        if (state == EnemyState::Acting) {
            if (iceTimer > 0) { --iceTimer; isSlowdown = true; } else { isSlowdown = false; }
            if (frozenTimer > 0) { --frozenTimer; isFrozen = true; } else { isFrozen = false; }
            if (stunTimer > 0) { --stunTimer; isStun = true; } else { isStun = false; }
            if (flashValue > 0.0f) flashValue = std::max(0.0f, flashValue - 10.0f);
            if (hp <= 0.0f) {
                state = EnemyState::Dead;
                spriteName = "spr_machine_beehive_mouse";
                return;
            }
            if (isFrozen || isStun || isScare) return;

            ++releaseTicks_;
            const int fs5 = isSlowdown ? 10 : 5;
            if (releaseTicks_ == 32 * fs5 - 1 && !beesSpawned_) {
                beesSpawned_ = true;
                world.SpawnEnemy("machine_bee", gridRow, x + 15.0f, 1.0f);
                if (gridRow > 0) {
                    world.SpawnEnemy("machine_bee", gridRow - 1, x + 15.0f, 1.0f);
                }
                if (gridRow + 1 < world.GetRows()) {
                    world.SpawnEnemy("machine_bee", gridRow + 1, x + 15.0f, 1.0f);
                }
                BattleEventBus::Instance().EmitSfx("snd_mouse_wave_attack", 0.75f);
            }
            if (releaseTicks_ >= 46 * fs5) {
                state = EnemyState::Normal;
                spriteName = "spr_machine_beehive_mouse";
            }
            return;
        }

        EnemyBase::OnStep(world);
    }

private:
    int releaseTicks_ = 0;
    bool beeReleased_ = false;
    bool beesSpawned_ = false;
};

// Parabolic thrown imp sub-entities for Magician, SpecialArmour, and UnderseaPanda:
// flies along an exact upward-then-downward parabola in Appear (Air), lands in Acting (Land)
// playing landing frames for 3*fs ticks, then walks leftward on walkSpr_!
struct PendingThrownImpB {
    bool active = false;
    float spawnY = 0.0f;
    float targetX = 0.0f;
    float targetY = 0.0f;
};
PendingThrownImpB g_pendingThrownImpB{};

class ThrownImpMouseB : public Phase4RegularEnemyBase {
public:
    ThrownImpMouseB(const char* throwSpr, const char* walkSpr, float baseHp, bool defaultAsh,
                    int landFrames = 3)
        : throwSpr_(throwSpr), walkSpr_(walkSpr), baseHp_(baseHp), defaultAsh_(defaultAsh),
          landFrames_(landFrames) {}

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        hp = baseHp_;
        maxHp = baseHp_;
        moveSpeed = 0.30f;
        atk = 10.0f;
        atkCycle = 36;
        ashProof = defaultAsh_;
        if (g_pendingThrownImpB.active) {
            y = g_pendingThrownImpB.spawnY;
            targetX_ = SafeBoardX(g_pendingThrownImpB.targetX);
            targetY_ = g_pendingThrownImpB.targetY;
            const float distX = targetX_ - x;
            const float flightF =
                std::clamp(75.0f + (std::fabs(distX) / 1000.0f) * 45.0f, 75.0f, 120.0f);
            flightTotalTicks_ = std::max(30, static_cast<int>(std::lround(flightF)));
            const float tF = static_cast<float>(flightTotalTicks_);
            gravity_ = 0.22f;
            vx_ = distX / tF;
            vy_ = (targetY_ - y - 0.5f * gravity_ * tF * tF) / tF;
            phase_ = 0;
            flightTick_ = 0;
            landTicks_ = 0;
            feature = TargetFeature::Air;
            state = EnemyState::Appear;
            spriteName = throwSpr_;
        } else {
            phase_ = 2;
            feature = TargetFeature::Land;
            state = EnemyState::Normal;
            spriteName = walkSpr_;
        }
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        if (phase_ == 0) {
            TickActionControlTimers(world, *this);
            if (hp <= 0.0f) {
                y = targetY_;
                feature = TargetFeature::Land;
                spriteName = walkSpr_;
                state = EnemyState::Dead;
                return;
            }
            feature = TargetFeature::Air;
            state = EnemyState::Appear;
            spriteName = throwSpr_;
            ++flightTick_;
            x = SafeBoardX(x + vx_);
            y += vy_ + 0.5f * gravity_;
            vy_ += gravity_;
            const GridCoord gc = world.WorldToGrid(x, targetY_);
            gridCol = gc.col;
            if (flightTick_ >= flightTotalTicks_ || (vy_ > 0.0f && y >= targetY_)) {
                x = SafeBoardX(targetX_);
                y = targetY_;
                phase_ = 1;
                landTicks_ = 0;
                feature = TargetFeature::Land;
                state = EnemyState::Acting;
                spriteName = throwSpr_;
                timer = 0;
            }
            return;
        }
        if (phase_ == 1) {
            if (hp <= 0.0f) {
                phase_ = 2;
                spriteName = walkSpr_;
                EnemyBase::OnStep(world);
                return;
            }
            state = EnemyState::Acting;
            spriteName = throwSpr_;
            EnemyBase::OnStep(world);
            if (!alive || hp <= 0.0f || isFrozen || isStun || isScare) return;
            ++landTicks_;
            if (landTicks_ >= landFrames_ * (isSlowdown ? 12 : 6)) {
                phase_ = 2;
                landTicks_ = 0;
                state = EnemyState::Normal;
                spriteName = walkSpr_;
                moveSpeed = 0.30f;
                timer = 0;
            }
            return;
        }
        spriteName = walkSpr_;
        EnemyBase::OnStep(world);
    }

private:
    const char* throwSpr_ = "";
    const char* walkSpr_ = "";
    float baseHp_ = 100.0f;
    bool defaultAsh_ = false;
    int landFrames_ = 3;
    float targetX_ = 0.0f;
    float targetY_ = 0.0f;
    float vx_ = 0.0f;
    float vy_ = 0.0f;
    float gravity_ = 0.22f;
    int flightTotalTicks_ = 75;
    int flightTick_ = 0;
    int landTicks_ = 0;
    int phase_ = 0;
};

class LittleArmourMouseEnemy final : public ThrownImpMouseB {
public:
    LittleArmourMouseEnemy()
        : ThrownImpMouseB("spr_little_armour_mouse_throw", "spr_little_armour_mouse", 400.0f, false) {}
};

class LittleUnderseaPandaMouseEnemy final : public ThrownImpMouseB {
public:
    LittleUnderseaPandaMouseEnemy()
        : ThrownImpMouseB("spr_little_undersea_panda_mouse_throw", "spr_little_undersea_panda_mouse", 100.0f, true, 4) {}
};

class LittleMagicianMouseEnemy final : public ThrownImpMouseB {
public:
    LittleMagicianMouseEnemy()
        : ThrownImpMouseB("spr_little_magician_throw", "spr_little_magician", 100.0f, false) {}
};

// Magician Mouse (obj_magician_mouse): parks on right column in Idle, enters 23-frame Acting cast
// animation every 480 ticks, launching parabolic little_magician_mouse to col 4..6!
class MagicianMouseEnemy final : public Phase4RegularEnemyBase {
public:
    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = 420.0f;
            maxHp = 420.0f;
            moveSpeed = 0.60f;
        }
        spriteName = "spr_magician_mouse";
        state = EnemyState::Appear;
        parked_ = false;
        castTimer_ = 0;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = ClampRow(world, gridRow);

        if (iceTimer > 0) { --iceTimer; isSlowdown = true; } else { isSlowdown = false; }
        if (frozenTimer > 0) { --frozenTimer; isFrozen = true; } else { isFrozen = false; }
        if (stunTimer > 0) { --stunTimer; isStun = true; } else { isStun = false; }
        if (scareTimer > 0) { --scareTimer; isScare = true; } else { isScare = false; }
        if (flashValue > 0.0f) flashValue = std::max(0.0f, flashValue - 10.0f);
        if (hp <= 0.0f) {
            state = EnemyState::Dead;
            return;
        }
        if (isFrozen || isStun || isScare) return;

        const float standX = world.GridToWorld(world.GetCols() - 1, gridRow).x + 25.0f;
        if (!parked_) {
            state = EnemyState::Appear;
            x -= (isSlowdown ? moveSpeed * 0.5f : moveSpeed) * moveSpeedModify;
            if (x <= standX) {
                parked_ = true;
                state = EnemyState::Idle;
                castTimer_ = 280;
            }
            return;
        }

        ++castTimer_;
        const int fs = isSlowdown ? 12 : 6;
        const int period = isSlowdown ? 960 : 480;
        if (castTimer_ < period - 23 * fs) {
            state = EnemyState::Idle;
        } else {
            state = EnemyState::Acting;
        }
        if (castTimer_ == period - 17 * fs) {
            const int targetCol = world.NextRandomInt(4, std::max(4, std::min(6, world.GetCols() - 1)));
            const WorldPos wp = world.GridToWorld(targetCol, gridRow);
            g_pendingThrownImpB = PendingThrownImpB{true, y - 115.0f, wp.x, y};
            world.SpawnEnemy("little_magician_mouse", gridRow, x + 15.0f, 1.0f);
            g_pendingThrownImpB = PendingThrownImpB{};
            BattleEventBus::Instance().EmitSfx("snd_throw", 0.7f);
        }
        if (castTimer_ >= period) {
            castTimer_ = 0;
            state = EnemyState::Idle;
        }
    }

private:
    bool parked_ = false;
    int castTimer_ = 0;
};

// ============================================================================
// 7. Giants, Javelin Throwers & Heavy Vehicles
// ============================================================================

class GiantSmasherBase : public Phase4RegularEnemyBase {
public:
    GiantSmasherBase(float defaultHp, const char* baseSpr, const char* throwSpr,
                     const char* thrownSpawnId, bool throwsJavelin)
        : defaultHp_(defaultHp), baseSpr_(baseSpr), throwSpr_(throwSpr),
          thrownSpawnId_(thrownSpawnId), throwsJavelin_(throwsJavelin) {}

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        giantType = true;
        ashProof = true;
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = defaultHp_;
            maxHp = defaultHp_;
            atk = 900.0f;
            atkCycle = throwsJavelin_ ? 96 : 108;
            attackRange = 120.0f;
            moveSpeed = 0.27f;
        }
        spriteName = baseSpr_;
        actionTicks_ = 0;
        thrown_ = false;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = ClampRow(world, gridRow);

        if (!thrown_ && hp > 0.0f && !isFrozen && !isStun && !isScare &&
            state != EnemyState::Appear && state != EnemyState::Dig) {
            if (throwsJavelin_ && gridCol <= 6) {
                thrown_ = true;
                state = EnemyState::Dig;
                actionTicks_ = 0;
                spriteName = throwSpr_;
            } else if (!throwsJavelin_ && thrownSpawnId_[0] != '\0' &&
                       hp <= maxHp * hurtRate && gridCol > 3) {
                thrown_ = true;
                state = EnemyState::Appear;
                actionTicks_ = 0;
                spriteName = throwSpr_;
            }
        }

        if (state == EnemyState::Appear || state == EnemyState::Dig) {
            TickActionControlTimers(world, *this);
            if (hp <= 0.0f) {
                state = EnemyState::Dead;
                spriteName = baseSpr_;
                return;
            }
            if (isFrozen || isStun || isScare) return;

            ++actionTicks_;
            const int fs = isSlowdown ? 12 : 6;
            if (state == EnemyState::Appear) {
                const int throwTick = 7 * fs;
                const int endTick = 14 * fs;
                if (actionTicks_ == throwTick) {
                    const int tCol = world.NextRandomInt(2, std::min(3, std::max(2, world.GetCols() - 1)));
                    const WorldPos wp = world.GridToWorld(tCol, gridRow);
                    g_pendingThrownImpB = PendingThrownImpB{true, y - 125.0f, wp.x, y};
                    world.SpawnEnemy(thrownSpawnId_, gridRow, x + 35.0f, 1.0f);
                    g_pendingThrownImpB = PendingThrownImpB{};
                    BattleEventBus::Instance().EmitSfx("snd_throw", 0.8f);
                }
                if (actionTicks_ >= endTick) {
                    state = EnemyState::Normal;
                    spriteName = (enemyId == "special_armour_mouse")
                                     ? "spr_special_armour_mouse"
                                     : (enemyId == "undersea_panda_mouse"
                                            ? "spr_undersea_panda_mouse"
                                            : baseSpr_);
                }
            } else if (state == EnemyState::Dig) {
                const int javelinTick = 13 * fs + 2;
                const int endTick = 18 * fs;
                if (actionTicks_ == javelinTick) {
                    const int tCol = world.NextRandomInt(2, std::min(4, std::max(2, world.GetCols() - 1)));
                    DestroyCellCards(world, tCol, gridRow, true);
                    const WorldPos wp = world.GridToWorld(tCol, gridRow);
                    BattleEventBus::Instance().EmitVfx("spr_javelin_giant_mouse_bullet", wp.x, wp.y, 1.6f, 80);
                    BattleEventBus::Instance().EmitSfx("snd_throw", 0.85f);
                }
                if (actionTicks_ >= endTick) {
                    state = EnemyState::Normal;
                    spriteName = baseSpr_;
                }
            }
            return;
        }

        EnemyBase::OnStep(world);
    }

private:
    float defaultHp_ = 2340.0f;
    const char* baseSpr_ = "";
    const char* throwSpr_ = "";
    const char* thrownSpawnId_ = "";
    bool throwsJavelin_ = false;
    int actionTicks_ = 0;
    bool thrown_ = false;
};

class SpecialArmourMouseEnemy final : public GiantSmasherBase {
public:
    SpecialArmourMouseEnemy()
        : GiantSmasherBase(10800.0f, "spr_special_armour_mouse_has_small",
                           "spr_special_armour_mouse_throw", "little_armour_mouse", false) {}
};

class UnderseaPandaMouseEnemy final : public GiantSmasherBase {
public:
    UnderseaPandaMouseEnemy()
        : GiantSmasherBase(2700.0f, "spr_undersea_panda_mouse_has_small",
                           "spr_undersea_panda_mouse_throw", "little_undersea_panda_mouse", false) {}
};

class SoldierMouseEnemy final : public GiantSmasherBase {
public:
    SoldierMouseEnemy()
        : GiantSmasherBase(2340.0f, "spr_soldier_mouse", "spr_soldier_mouse", "", false) {}
};

class PrimordialGiantMouseEnemy final : public GiantSmasherBase {
public:
    PrimordialGiantMouseEnemy()
        : GiantSmasherBase(3000.0f, "spr_primordial_giant_mouse", "spr_primordial_giant_mouse", "", false) {}
};

class JavelinGiantMouseEnemy final : public GiantSmasherBase {
public:
    JavelinGiantMouseEnemy()
        : GiantSmasherBase(1800.0f, "spr_javelin_giant_mouse",
                           "spr_javelin_giant_mouse_act", "", true) {}
};

// Snail Mouse (obj_snail_mouse): chill/freeze-immune heavy crusher leaving 30s 2x-speed mucus behind on each column!
class SnailMouseEnemy final : public Phase4RegularEnemyBase {
public:
    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        ashProof = true;
        specialAsh = true;
        canUseLadder = false;
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = 3510.0f;
            maxHp = 3510.0f;
            moveSpeed = 0.50f;
        }
        atk = 2000.0f;
        atkCycle = 1;
        spriteName = "spr_snail_mouse";
        const size_t colCount = static_cast<size_t>(std::max(9, world.GetCols()));
        mucusCols_.assign(colCount, false);
        mucusCols_[colCount - 1] = true;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        iceTimer = 0;
        isSlowdown = false;
        frozenTimer = 0;
        isFrozen = false;
        EnemyBase::OnStep(world);

        if (hp > 0.0f && !mucusCols_.empty()) {
            const int maxIdx = static_cast<int>(mucusCols_.size()) - 1;
            const int clampedCol = ClampInt(gridCol, 0, maxIdx);
            if (!mucusCols_[static_cast<size_t>(clampedCol)]) {
                mucusCols_[static_cast<size_t>(clampedCol)] = true;
                const int trailCol = clampedCol + 1;
                if (world.IsInsideGrid(trailCol, gridRow) &&
                    BehaviorRegistry::Instance().HasMapObject("snail_mouse_mucus")) {
                    world.SpawnMapObject("snail_mouse_mucus", trailCol, gridRow);
                }
            }
        }
    }

private:
    std::vector<bool> mucusCols_;
};

// Rolling tire projectile bowled by TireMouseEnemy (obj_tire_mouse_tire):
// rolls down-lane at 8 px/tick on spr_tire_mouse_tire, crushes the first non-protected
// card it strikes (stopped harmlessly by sugar_roxburghii), then fades out!
class TireMouseTireEnemy final : public Phase4RegularEnemyBase {
public:
    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        enemyId = "tire_mouse_tire";
        hp = 1.0f;
        maxHp = 1.0f;
        moveSpeed = 8.0f;
        atk = 0.0f;
        ashProof = true;
        specialAsh = true;
        canUseLadder = false;
        feature = TargetFeature::Air;
        state = EnemyState::Appear;
        spriteName = "spr_tire_mouse_tire";
        drawAlpha = 1.0f;
        spent_ = false;
    }

    float OnTakeDamage(BattleWorld& /*world*/, float /*amount*/, DamageType /*type*/) override {
        return 0.0f;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        frozenTimer = 0;
        isFrozen = false;
        stunTimer = 0;
        isStun = false;
        scareTimer = 0;
        isScare = false;
        iceTimer = 0;
        isSlowdown = false;

        x = std::max(kGridOffsetX + 8.0f, x - 8.0f);
        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = ClampRow(world, gridRow);

        if (!spent_) {
            CardBase* victim = nullptr;
            for (const auto& up : world.GetCards()) {
                CardBase* c = up.get();
                if (c == nullptr || !c->alive || c->hp <= 0.0f || c->gridRow != gridRow) continue;
                if (IsProtectedFromInstantKill(*c, true)) continue;
                if (std::fabs(c->x - x) <= 36.0f) {
                    if (victim == nullptr || c->x > victim->x ||
                        (c->x == victim->x && c->layer > victim->layer)) {
                        victim = c;
                    }
                }
            }
            if (victim != nullptr) {
                if (victim->cardId != "sugar_roxburghii") {
                    victim->OnDamaged(world, victim->hp + 9999.0f);
                    if (victim->hp <= 0.0f) victim->alive = false;
                }
                BattleEventBus::Instance().EmitSfx("snd_hit3", 0.8f);
                spent_ = true;
            } else if (x <= kGridOffsetX + 12.0f) {
                spent_ = true;
            }
        } else {
            drawAlpha = std::max(0.0f, drawAlpha - 0.12f);
            if (drawAlpha <= 0.0f) {
                hp = 0.0f;
                alive = false;
            }
        }
    }

private:
    bool spent_ = false;
};

// Tire Mouse (obj_tire_mouse): crushes cards until col 5, bowls tire_mouse_tire down-lane (or plays
// 16-frame spr_tire_mouse_drop puncture in EnemyState::Dig when spiked by sugar_roxburghii), then walks!
class TireMouseEnemy final : public Phase4RegularEnemyBase {
public:
    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = 1200.0f;
            maxHp = 1200.0f;
            moveSpeed = 0.90f;
            atk = 2000.0f;
            atkCycle = 1;
        }
        spriteName = "spr_tire_mouse";
        actTicks_ = 0;
        dropTicks_ = 0;
        hasTire_ = true;
        droppingTire_ = false;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = ClampRow(world, gridRow);

        if (state == EnemyState::Dig) {
            if (!hasTire_ && !droppingTire_) {
                // Already dismounted earlier; ignore repeat puncture triggers from sugar_roxburghii!
                state = EnemyState::Normal;
            } else {
                hasTire_ = false;
                droppingTire_ = true;
                spriteName = "spr_tire_mouse_drop";
                TickActionControlTimers(world, *this);
                if (hp <= 0.0f) {
                    droppingTire_ = false;
                    state = EnemyState::Dead;
                    spriteName = "spr_tire_mouse_land";
                    return;
                }
                ++dropTicks_;
                if (dropTicks_ >= 16 * (isSlowdown ? 10 : 5)) {
                    droppingTire_ = false;
                    dropTicks_ = 0;
                    state = EnemyState::Normal;
                    spriteName = "spr_tire_mouse_land";
                    moveSpeed = 0.30f;
                    atk = 10.0f;
                    atkCycle = 36;
                }
                return;
            }
        }

        if (hasTire_ && gridCol <= 5 && hp > 0.0f && !isFrozen && !isStun && !isScare) {
            hasTire_ = false;
            state = EnemyState::Acting;
            actTicks_ = 0;
            spriteName = "spr_tire_mouse_act";
        }

        if (state == EnemyState::Acting) {
            TickActionControlTimers(world, *this);
            if (hp <= 0.0f) {
                state = EnemyState::Dead;
                spriteName = "spr_tire_mouse_land";
                return;
            }
            if (isFrozen || isStun || isScare) return;

            ++actTicks_;
            const int fs5 = isSlowdown ? 10 : 5;
            if (actTicks_ == 4 * fs5 - 1) {
                world.SpawnEnemy("tire_mouse_tire", gridRow, SafeBoardX(x - 20.0f), 1.0f);
                BattleEventBus::Instance().EmitSfx("snd_throw", 0.8f);
            }
            if (actTicks_ >= 10 * fs5) {
                state = EnemyState::Normal;
                spriteName = "spr_tire_mouse_land";
                moveSpeed = 0.30f;
                atk = 10.0f;
                atkCycle = 36;
            }
            return;
        }

        EnemyBase::OnStep(world);
    }

private:
    int actTicks_ = 0;
    int dropTicks_ = 0;
    bool hasTire_ = true;
    bool droppingTire_ = false;
};

// SUV Mouse (obj_suv_mouse): chill/freeze-immune off-road crusher that performs a 28-frame airborne ramp leap!
class SuvMouseEnemy final : public Phase4RegularEnemyBase {
public:
    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        ashProof = true;
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = 3600.0f;
            maxHp = 3600.0f;
            moveSpeed = 0.50f;
            atk = 2000.0f;
            atkCycle = 1;
        }
        spriteName = "spr_suv_mouse";
        jumpTicks_ = 0;
        jumped_ = false;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        iceTimer = 0;
        isSlowdown = false;
        frozenTimer = 0;
        isFrozen = false;

        if (!jumped_ && hp > 0.0f && gridCol <= 6 && state == EnemyState::Attack) {
            CardBase* target = world.FindCard(targetCardId);
            if (target != nullptr && IsDefenseWallCard(*target)) {
                jumped_ = true;
                state = EnemyState::Acting;
                jumpTicks_ = 0;
                spriteName = "spr_suv_mouse_act";
                feature = TargetFeature::Air;
            }
        }

        if (state == EnemyState::Acting) {
            if (flashValue > 0.0f) flashValue = std::max(0.0f, flashValue - 10.0f);
            if (hp <= 0.0f) {
                feature = TargetFeature::Land;
                state = EnemyState::Dead;
                spriteName = "spr_suv_mouse";
                return;
            }
            ++jumpTicks_;
            if (jumpTicks_ >= 72 && jumpTicks_ <= 132) {
                x = SafeBoardX(x - 6.0f);
            }
            if (jumpTicks_ >= 140) {
                feature = TargetFeature::Land;
                spriteName = "spr_suv_mouse";
                state = EnemyState::Normal;
                targetCardId = kInvalidEntityId;
            }
            const GridCoord gc = world.WorldToGrid(x, y);
            gridCol = gc.col;
            return;
        }

        EnemyBase::OnStep(world);
    }

private:
    int jumpTicks_ = 0;
    bool jumped_ = false;
};

// Trojan Horse (obj_trojan_horse): 5000 HP chill/freeze-immune siege engine; deploys raiders on death!
class TrojanHorseEnemy final : public Phase4RegularEnemyBase {
public:
    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        ashProof = true;
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = 5000.0f;
            maxHp = 5000.0f;
            moveSpeed = 0.50f;
            atk = 2000.0f;
            atkCycle = 1;
        }
        spriteName = "spr_trojan_horse";
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        iceTimer = 0;
        isSlowdown = false;
        frozenTimer = 0;
        isFrozen = false;
        EnemyBase::OnStep(world);
    }

    void OnDie(BattleWorld& world) override {
        const float dropX = SafeBoardX(x + 20.0f);
        world.SpawnEnemy("skeleton_normal_mouse", ClampRow(world, gridRow), dropX, 1.0f);
        if (gridRow + 1 < world.GetRows()) {
            world.SpawnEnemy("tribe_normal_mouse", gridRow + 1, dropX + 18.0f, 1.0f);
        }
        BattleEventBus::Instance().EmitSfx("snd_wooden_cork", 0.8f);
    }
};

// ============================================================================
// 8. Ranged Casters, Controllers & Support Mice
// ============================================================================

// Mirror Mouse (obj_mirror_mouse): periodically siphons uncollected dropped flames into its mirror
// and drops the entire stolen flame pool back onto the board when defeated!
class MirrorMouseEnemy final : public Phase4RegularEnemyBase {
public:
    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = 1890.0f;
            maxHp = 1890.0f;
            moveSpeed = 0.30f;
        }
        spriteName = "spr_mirror_mouse";
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        if (state == EnemyState::Acting) {
            TickActionControlTimers(world, *this);
            if (hp <= 0.0f) {
                state = EnemyState::Dead;
                spriteName = "spr_mirror_mouse";
                return;
            }
            if (isFrozen || isStun || isScare) return;
            ++channelTicks_;
            const int startSiphon = isSlowdown ? 48 : 24;
            const int endSiphon = isSlowdown ? 220 : 110;
            const int endChannel = isSlowdown ? 264 : 132;
            if (channelTicks_ >= startSiphon && channelTicks_ <= endSiphon && !world.GetFlames().empty()) {
                const int grabbed = world.CollectAllFlames();
                if (grabbed > 0) {
                    world.AddFlame(-grabbed);
                    stolenFlame_ += grabbed;
                    BattleEventBus::Instance().EmitSfx("snd_flame_collect", 0.55f);
                }
            }
            if (channelTicks_ >= endChannel) {
                channelTicks_ = 0;
                state = EnemyState::Normal;
                spriteName = "spr_mirror_mouse";
            }
            return;
        }
        if (!isFrozen && !isStun && !isScare && hp > 0.0f) {
            ++performTimer_;
            if (performTimer_ >= (isSlowdown ? 960 : 480)) {
                performTimer_ = 0;
                state = EnemyState::Acting;
                channelTicks_ = 0;
                spriteName = "spr_mirror_mouse_acting";
                return;
            }
        }
        EnemyBase::OnStep(world);
    }

    void OnDie(BattleWorld& world) override {
        if (stolenFlame_ > 0) {
            world.SpawnFlame(x, std::max(40.0f, y - 60.0f), y, stolenFlame_);
            stolenFlame_ = 0;
        }
    }

private:
    int performTimer_ = 260;
    int channelTicks_ = 0;
    int stolenFlame_ = 0;
};

// Trumpeter Mouse (obj_trumpeter_mouse): rallies adjacent-row mice within 250px into its own lane!
class TrumpeterMouseEnemy final : public Phase4RegularEnemyBase {
public:
    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = 560.0f;
            maxHp = 560.0f;
            moveSpeed = 0.30f;
        }
        spriteName = "spr_trumpeter_mouse";
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        if (state == EnemyState::Acting) {
            TickActionControlTimers(world, *this);
            if (hp <= 0.0f) {
                state = EnemyState::Dead;
                spriteName = "spr_trumpeter_mouse";
                return;
            }
            if (isFrozen || isStun || isScare) return;
            ++actTicks_;
            if (actTicks_ >= (isSlowdown ? 192 : 96)) {
                const GridCell* myCell = world.GetCell(0, ClampRow(world, gridRow));
                for (const auto& up : world.GetEnemies()) {
                    EnemyBase* other = up.get();
                    if (other == nullptr || other == this || !other->alive ||
                        other->hp <= 0.0f || other->isBoss) {
                        continue;
                    }
                    if (std::abs(other->gridRow - gridRow) != 1) continue;
                    const float dx = other->x - x;
                    const float dy = other->y - y;
                    if (dx * dx + dy * dy > 250.0f * 250.0f) continue;
                    const GridCell* otherCell = world.GetCell(0, ClampRow(world, other->gridRow));
                    if (myCell != nullptr && otherCell != nullptr &&
                        myCell->terrain != otherCell->terrain) {
                        continue;
                    }
                    other->gridRow = gridRow;
                    other->y = y;
                    other->targetCardId = kInvalidEntityId;
                    if (other->state == EnemyState::Attack) {
                        other->state = EnemyState::Normal;
                    }
                }
                BattleEventBus::Instance().EmitSfx("snd_mouse_wave_attack", 0.7f);
                actTicks_ = 0;
                state = EnemyState::Normal;
                spriteName = "spr_trumpeter_mouse";
            }
            return;
        }
        if (!isFrozen && !isStun && !isScare && hp > 0.0f) {
            ++performTimer_;
            if (performTimer_ >= (isSlowdown ? 1080 : 540)) {
                performTimer_ = 0;
                state = EnemyState::Acting;
                actTicks_ = 0;
                spriteName = "spr_trumpeter_mouse_perform";
                return;
            }
        }
        EnemyBase::OnStep(world);
    }

private:
    int performTimer_ = 280;
    int actTicks_ = 0;
};

// Conch Mouse (obj_conch_mouse): periodically blows conch bubble striking frontmost card in row!
class ConchMouseEnemy final : public Phase4RegularEnemyBase {
public:
    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        ashProof = true;
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = 800.0f;
            maxHp = 800.0f;
            moveSpeed = 0.30f;
        }
        spriteName = "spr_conch_mouse";
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        if (state == EnemyState::Appear || state == EnemyState::Acting) {
            TickActionControlTimers(world, *this);
            if (hp <= 0.0f) {
                state = EnemyState::Dead;
                spriteName = "spr_conch_mouse";
                return;
            }
            if (isFrozen || isStun || isScare) return;
            ++actTicks_;
            if (state == EnemyState::Appear) {
                if (actTicks_ >= (isSlowdown ? 120 : 60)) {
                    actTicks_ = 0;
                    state = EnemyState::Acting;
                    spriteName = "spr_conch_mouse_act";
                }
            } else {
                const int fireTick = isSlowdown ? 70 : 35;
                const int endTick = isSlowdown ? 140 : 70;
                if (actTicks_ == fireTick) {
                    CardBase* target = FindRightmostCardAheadInRow(world, gridRow, x);
                    if (target != nullptr) {
                        target->OnDamaged(world, 160.0f);
                        BattleEventBus::Instance().EmitVfx("spr_conch_mouse_bullet_effect",
                                                           target->x, target->y, 1.4f, 15);
                    } else {
                        BattleEventBus::Instance().EmitVfx("spr_conch_mouse_bullet",
                                                           x - 90.0f, y - 20.0f, 1.4f, 60);
                    }
                    BattleEventBus::Instance().EmitSfx("snd_egg_bullet", 0.65f);
                }
                if (actTicks_ >= endTick) {
                    actTicks_ = 0;
                    blowTimer_ = 540;
                    state = EnemyState::Normal;
                    spriteName = "spr_conch_mouse";
                }
            }
            return;
        }
        if (!isFrozen && !isStun && !isScare && hp > 0.0f) {
            if (state == EnemyState::Normal || state == EnemyState::Attack) {
                --blowTimer_;
                if (blowTimer_ <= 0) {
                    state = EnemyState::Appear;
                    actTicks_ = 0;
                    spriteName = "spr_conch_mouse_ready";
                    return;
                }
            }
        }
        EnemyBase::OnStep(world);
    }

private:
    int blowTimer_ = 280;
    int actTicks_ = 0;
};

// Eel Mouse (obj_eel_mouse): upon first biting contact, hurls a 400-dmg shock orb at the leftmost card!
class EelMouseEnemy final : public Phase4RegularEnemyBase {
public:
    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        ashProof = true;
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = 800.0f;
            maxHp = 800.0f;
            moveSpeed = 0.60f;
        }
        spriteName = "spr_eel_mouse_bomb";
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        EnemyBase::OnStep(world);
        if (!bombThrown_ && state == EnemyState::Attack && gridCol <= 8 && hp > 0.0f) {
            bombThrown_ = true;
            spriteName = "spr_eel_mouse";
            CardBase* backCard = FindLeftmostCardInRow(world, gridRow, std::max(1, gridCol));
            if (backCard != nullptr) {
                backCard->OnDamaged(world, 400.0f);
                BattleEventBus::Instance().EmitVfx("spr_eel_mouse_bullet",
                                                   backCard->x, backCard->y, 1.5f, 50);
                BattleEventBus::Instance().EmitSfx("snd_bullet_explode", 0.8f);
            }
        }
    }

private:
    bool bombThrown_ = false;
};

// Undersea Penguin Mouse (obj_undersea_penguin_mouse): walks carrying bomb, readies, and lobs ice bomb!
class UnderseaPenguinMouseEnemy final : public Phase4RegularEnemyBase {
public:
    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = 170.0f;
            maxHp = 170.0f;
            moveSpeed = 0.60f;
        }
        spriteName = "spr_undersea_penguin_mouse_bomb";
        throwTimer_ = 420;
        actTicks_ = 0;
        thrown_ = false;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        if (state == EnemyState::Appear) {
            TickActionControlTimers(world, *this);
            if (hp <= 0.0f) {
                state = EnemyState::Dead;
                spriteName = "spr_undersea_penguin_mouse";
                return;
            }
            if (isFrozen || isStun || isScare) return;
            ++actTicks_;
            const int fs5 = isSlowdown ? 10 : 5;
            const int throwAnimTick = 10 * fs5;
            const int fireTick = 16 * fs5;
            const int endTick = 19 * fs5;
            if (actTicks_ == throwAnimTick) {
                spriteName = "spr_undersea_penguin_mouse_throw";
            }
            if (actTicks_ == fireTick) {
                CardBase* backCard = FindLeftmostCardInRow(world, gridRow, std::max(1, gridCol));
                if (backCard != nullptr) {
                    backCard->OnDamaged(world, 40.0f);
                    FreezeCard(*backCard, 480, false);
                    BattleEventBus::Instance().EmitVfx("spr_undersea_penguin_mouse_bomb",
                                                       backCard->x, backCard->y, 1.4f, 150);
                    BattleEventBus::Instance().EmitSfx("snd_mouse_frozen", 0.75f);
                }
            }
            if (actTicks_ >= endTick) {
                state = EnemyState::Normal;
                spriteName = "spr_undersea_penguin_mouse";
                moveSpeed = 0.60f;
            }
            return;
        }
        if (!isFrozen && !isStun && !isScare && hp > 0.0f && !thrown_) {
            --throwTimer_;
            if ((throwTimer_ <= 0 || state == EnemyState::Attack) && gridCol <= 8) {
                thrown_ = true;
                state = EnemyState::Appear;
                actTicks_ = 0;
                spriteName = "spr_undersea_penguin_mouse_ready";
                return;
            }
        }
        EnemyBase::OnStep(world);
    }

private:
    int throwTimer_ = 420;
    int actTicks_ = 0;
    bool thrown_ = false;
};

// Tribal Shaman Mouse (obj_tribal_shaman_mouse): chants every 10s, healing all enemies by +200 HP!
class TribalShamanMouseEnemy final : public Phase4RegularEnemyBase {
public:
    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = 1000.0f;
            maxHp = 1000.0f;
            moveSpeed = 0.30f;
        }
        spriteName = "spr_tribal_shaman_mouse";
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        if (state == EnemyState::Acting) {
            TickActionControlTimers(world, *this);
            if (hp <= 0.0f) {
                state = EnemyState::Dead;
                spriteName = "spr_tribal_shaman_mouse";
                return;
            }
            if (isFrozen || isStun || isScare) return;
            ++actTicks_;
            if (actTicks_ >= (isSlowdown ? 240 : 120)) {
                for (const auto& up : world.GetEnemies()) {
                    EnemyBase* e = up.get();
                    if (e != nullptr && e->alive && e->hp > 0.0f) {
                        e->maxHp = std::max(e->maxHp, 200.0f);
                        e->hp = std::min(e->maxHp, e->hp + 200.0f);
                    }
                }
                BattleEventBus::Instance().EmitVfx("spr_mouse_heal_effect", x, y - 35.0f, 1.5f, 75);
                BattleEventBus::Instance().EmitSfx("snd_goblet_lamp_grow", 0.7f);
                actTicks_ = 0;
                state = EnemyState::Normal;
                spriteName = "spr_tribal_shaman_mouse";
            }
            return;
        }
        if (!isFrozen && !isStun && !isScare && hp > 0.0f) {
            ++performTimer_;
            if (performTimer_ >= (isSlowdown ? 1080 : 540)) {
                performTimer_ = 0;
                state = EnemyState::Acting;
                actTicks_ = 0;
                spriteName = "spr_tribal_shaman_mouse_perform";
                return;
            }
        }
        EnemyBase::OnStep(world);
    }

private:
    int performTimer_ = 280;
    int actTicks_ = 0;
};

// Cactus Mouse (obj_cactus_mouse): hurls a spiky cactus ball hazard forward, then slows to 0.30!
class CactusMouseEnemy final : public Phase4RegularEnemyBase {
public:
    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = 1200.0f;
            maxHp = 1200.0f;
            moveSpeed = 0.60f;
        }
        spriteName = "spr_cactus_mouse";
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        if (state == EnemyState::Appear) {
            TickActionControlTimers(world, *this);
            if (hp <= 0.0f) {
                state = EnemyState::Dead;
                spriteName = "spr_cactus_mouse_drop";
                return;
            }
            if (isFrozen || isStun || isScare) return;
            ++actTicks_;
            const int actAnimTick = isSlowdown ? 100 : 50;
            const int fireTick = isSlowdown ? 152 : 76;
            const int endTick = isSlowdown ? 204 : 102;
            if (actTicks_ == actAnimTick) {
                spriteName = "spr_cactus_mouse_act";
            }
            if (actTicks_ == fireTick) {
                const int tCol = ClampCol(world, gridCol - 1);
                DamageCellCards(world, tCol, gridRow, 320.0f, true);
                const WorldPos wp = world.GridToWorld(tCol, gridRow);
                BattleEventBus::Instance().EmitVfx("spr_cactus_mouse_bullet", wp.x, wp.y, 1.5f, 60);
                BattleEventBus::Instance().EmitSfx("snd_throw", 0.75f);
            }
            if (actTicks_ >= endTick) {
                state = EnemyState::Normal;
                spriteName = "spr_cactus_mouse_drop";
                moveSpeed = 0.30f;
            }
            return;
        }
        if (!isFrozen && !isStun && !isScare && hp > 0.0f && !thrown_) {
            --throwTimer_;
            if ((throwTimer_ <= 0 || state == EnemyState::Attack) && gridCol <= 8) {
                thrown_ = true;
                state = EnemyState::Appear;
                actTicks_ = 0;
                spriteName = "spr_cactus_mouse_ready";
                return;
            }
        }
        EnemyBase::OnStep(world);
    }

private:
    int throwTimer_ = 420;
    int actTicks_ = 0;
    bool thrown_ = false;
};

// Desert Witch Mouse (obj_desert_witch_mouse): freezes nearby cards in (gridCol - 1 .. gridCol + 1)!
class DesertWitchMouseEnemy final : public Phase4RegularEnemyBase {
public:
    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = 1000.0f;
            maxHp = 1000.0f;
            moveSpeed = 0.60f;
        }
        spriteName = "spr_desert_witch_mouse";
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        if (state == EnemyState::Acting) {
            TickActionControlTimers(world, *this);
            if (hp <= 0.0f) {
                state = EnemyState::Dead;
                spriteName = "spr_desert_witch_mouse";
                return;
            }
            if (isFrozen || isStun || isScare) return;
            ++actTicks_;
            if (actTicks_ >= (isSlowdown ? 220 : 110)) {
                for (const auto& up : world.GetCards()) {
                    CardBase* c = up.get();
                    if (c != nullptr && c->alive && c->gridRow == gridRow &&
                        std::abs(c->gridCol - gridCol) <= 1) {
                        FreezeCard(*c, 600, false);
                    }
                }
                BattleEventBus::Instance().EmitSfx("snd_mouse_frozen", 0.8f);
                actTicks_ = 0;
                state = EnemyState::Normal;
                spriteName = "spr_desert_witch_mouse";
            }
            return;
        }
        if (!isFrozen && !isStun && !isScare && hp > 0.0f) {
            ++performTimer_;
            if (performTimer_ >= (isSlowdown ? 1080 : 540)) {
                performTimer_ = 0;
                state = EnemyState::Acting;
                actTicks_ = 0;
                spriteName = "spr_desert_witch_mouse_perform";
                return;
            }
        }
        EnemyBase::OnStep(world);
    }

private:
    int performTimer_ = 280;
    int actTicks_ = 0;
};

// ============================================================================
// 9. Phase 4B Multi-Skill BOSS State Machines (19 BOSSes + Machine Shark II)
// ============================================================================

class Phase4BossBase : public EnemyBase {
public:
    Phase4BossBase(float defaultHp, const char* idleSpr, bool hoverProtected = true,
                   const char* deathSpr = "")
        : defaultHp_(defaultHp), idleSpr_(idleSpr), deathSpr_(deathSpr),
          hoverProtected_(hoverProtected) {
        isBoss = true;
        ashProof = true;
        moveSpeed = 0.0f;
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        isBoss = true;
        ashProof = true;
        if (world.FindEnemyDef(enemyId) == nullptr || maxHp < 1000.0f) {
            hp = defaultHp_;
            maxHp = defaultHp_;
        }
        spriteName = idleSpr_;
        bossState = BossState::Appear;
        timer = 0;
        if (hoverProtected_) {
            moveSpeed = 0.0f;
            const int midRow = ClampRow(world, gridRow >= 0 ? gridRow : (world.GetRows() / 2));
            gridRow = midRow;
            const WorldPos wp = world.GridToWorld(world.GetCols() - 1, midRow);
            x = wp.x + 28.0f;
            y = wp.y;
            gridCol = world.GetCols() - 1;
        }
    }

    void OnDie(BattleWorld& /*world*/) override {
        const char* dSpr = GetDeathSprite();
        if (dSpr != nullptr && dSpr[0] != '\0') {
            spriteName = dSpr;
        }
        bossState = BossState::Death;
        BattleEventBus::Instance().EmitSfx("snd_coke_bomb_explode", 0.95f);
        BattleEventBus::Instance().EmitVfx("spr_coke_bomb_explode", x, y, 2.4f, 35);
    }

protected:
    virtual const char* GetDeathSprite() const {
        return (deathSpr_ != nullptr && deathSpr_[0] != '\0') ? deathSpr_ : idleSpr_;
    }

    // Shared per-frame BOSS preamble matching upstream Step_2.gml (immune to freeze/stun/scare).
    // Returns false if paused or dead.
    bool BeginBossStep(BattleWorld& world) {
        if (!alive || world.IsPaused()) {
            return false;
        }
        frozenTimer = 0;
        isFrozen = false;
        stunTimer = 0;
        isStun = false;
        scareTimer = 0;
        isScare = false;
        if (iceTimer > 0) {
            --iceTimer;
            isSlowdown = true;
        } else {
            isSlowdown = false;
        }
        if (flashValue > 0.0f) {
            flashValue = std::max(0.0f, flashValue - 10.0f);
        }
        if (hp <= 0.0f) {
            const char* dSpr = GetDeathSprite();
            if (dSpr != nullptr && dSpr[0] != '\0') {
                spriteName = dSpr;
            }
            bossState = BossState::Death;
            state = EnemyState::Dead;
            return false;
        }
        return true;
    }

    void SyncBossGrid(const BattleWorld& world) {
        if (hoverProtected_) {
            x = SafeBoardX(x);
        }
        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = ClampCol(world, gc.col);
        gridRow = ClampRow(world, gc.row);
    }

    void TeleportToGrid(const BattleWorld& world, int col, int row, float xOffset = 18.0f) {
        const int c = ClampCol(world, col);
        const int r = ClampRow(world, row);
        const WorldPos wp = world.GridToWorld(c, r);
        x = hoverProtected_ ? SafeBoardX(wp.x + xOffset) : (wp.x + xOffset);
        y = wp.y;
        gridCol = c;
        gridRow = r;
        smoothMoving_ = false;
    }

    void BeginSmoothMoveToGrid(const BattleWorld& world, int col, int row,
                               float xOffset, float arcHeight) {
        const int c = ClampCol(world, col);
        const int r = ClampRow(world, row);
        const WorldPos wp = world.GridToWorld(c, r);
        moveStartX_ = x;
        moveStartY_ = y;
        moveTargetX_ = hoverProtected_ ? SafeBoardX(wp.x + xOffset) : (wp.x + xOffset);
        moveTargetY_ = wp.y;
        moveTargetCol_ = c;
        moveTargetRow_ = r;
        moveArcHeight_ = arcHeight;
        smoothMoving_ = true;
    }

    void StepSmoothMove(float t01) {
        if (!smoothMoving_) return;
        const float t = std::clamp(t01, 0.0f, 1.0f);
        const float smoothT = t * t * (3.0f - 2.0f * t);
        x = moveStartX_ + (moveTargetX_ - moveStartX_) * smoothT;
        y = moveStartY_ + (moveTargetY_ - moveStartY_) * smoothT -
            std::sin(t * 3.14159265f) * moveArcHeight_;
        if (t >= 1.0f) {
            x = moveTargetX_;
            y = moveTargetY_;
            gridCol = moveTargetCol_;
            gridRow = moveTargetRow_;
            smoothMoving_ = false;
        }
    }

    float defaultHp_ = 50000.0f;
    const char* idleSpr_ = "";
    const char* deathSpr_ = "";
    bool hoverProtected_ = true;
    bool smoothMoving_ = false;
    float moveStartX_ = 0.0f;
    float moveStartY_ = 0.0f;
    float moveTargetX_ = 0.0f;
    float moveTargetY_ = 0.0f;
    float moveArcHeight_ = 0.0f;
    int moveTargetCol_ = 0;
    int moveTargetRow_ = 0;
};

// 1) Spider-Man Mouse (obj_spider_man_mouse, HP 120000, airborne Floating Island BOSS)
//    Skill 1: Web-summons mirror_mouse into mid-board rows
//    Skill 2: Swoops down along web arcs to abduct/steal cards from 3 distinct mid-board cells
//    Skill 3: Fires twin web missiles wrapping top & bottom defense lines
class SpiderManMouseBoss final : public Phase4BossBase {
public:
    SpiderManMouseBoss()
        : Phase4BossBase(120000.0f, "spr_spider_man_mouse_idle", true,
                         "spr_spider_man_mouse_death") {
        feature = TargetFeature::Air;
    }

    void OnCreate(BattleWorld& world) override {
        Phase4BossBase::OnCreate(world);
        feature = TargetFeature::Air;
    }

    void OnStep(BattleWorld& world) override {
        if (!BeginBossStep(world)) return;
        ++timer;

        switch (bossState) {
            case BossState::Appear:
                spriteName = "spr_spider_man_mouse_idle";
                if (timer >= 45) {
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;

            case BossState::Idle:
                spriteName = "spr_spider_man_mouse_idle";
                if (timer >= (isSlowdown ? 240 : 180)) {
                    timer = 0;
                    const int s = skillIndex_;
                    skillIndex_ = (skillIndex_ + 1) % 3;
                    if (s == 0) {
                        BeginSmoothMoveToGrid(world, 5, world.GetRows() / 2, 18.0f, 55.0f);
                        bossState = BossState::Skill1;
                    } else if (s == 1) {
                        swoopTargets_ = PickDistinctCells(world, 3, 3, 5, 1, std::max(1, world.GetRows() - 2));
                        swoopIdx_ = 0;
                        if (!swoopTargets_.empty()) {
                            BeginSmoothMoveToGrid(world, swoopTargets_[0].first,
                                                  swoopTargets_[0].second, 0.0f, 65.0f);
                        }
                        bossState = BossState::Skill2;
                    } else {
                        BeginSmoothMoveToGrid(world, world.GetCols() - 1, world.GetRows() / 2, 24.0f, 35.0f);
                        bossState = BossState::Skill3;
                    }
                }
                break;

            case BossState::Skill1:
                spriteName = "spr_spider_man_mouse_skill_1";
                if (timer <= 30) {
                    StepSmoothMove(static_cast<float>(timer) / 30.0f);
                }
                if (timer == 55 || timer == 145) {
                    const int sRow = world.NextRandomInt(world.GetRows() / 2, std::max(0, world.GetRows() - 1));
                    const int sCol = world.NextRandomInt(2, std::min(5, world.GetCols() - 1));
                    const WorldPos wp = world.GridToWorld(sCol, sRow);
                    world.SpawnEnemy("mirror_mouse", sRow, SafeBoardX(wp.x + 12.0f), 1.0f);
                    BattleEventBus::Instance().EmitVfx("spr_spider_man_mouse_effect", wp.x, wp.y, 1.5f, 40);
                    BattleEventBus::Instance().EmitSfx("snd_mouse_wave_attack", 0.8f);
                }
                if (timer >= 180) {
                    timer = 0;
                    BeginSmoothMoveToGrid(world, world.GetCols() - 1, world.GetRows() / 2, 24.0f, 55.0f);
                    bossState = BossState::Disappear;
                }
                break;

            case BossState::Skill2: {
                const int legTick = timer % 55;
                spriteName = (legTick < 25) ? "spr_spider_man_mouse_skill_2_ready"
                                            : "spr_spider_man_mouse_skill_2";
                if (swoopIdx_ < static_cast<int>(swoopTargets_.size()) && legTick <= 48) {
                    StepSmoothMove(static_cast<float>(legTick) / 48.0f);
                }
                if (legTick == 50 && swoopIdx_ < static_cast<int>(swoopTargets_.size())) {
                    const auto [tc, tr] = swoopTargets_[static_cast<size_t>(swoopIdx_++)];
                    TeleportToGrid(world, tc, tr, 0.0f);
                    DestroyCellCards(world, tc, tr, true);
                    BattleEventBus::Instance().EmitVfx("spr_spider_man_mouse_effect", x, y, 1.5f, 40);
                    BattleEventBus::Instance().EmitSfx("snd_card_lift", 0.8f);
                    if (swoopIdx_ < static_cast<int>(swoopTargets_.size())) {
                        BeginSmoothMoveToGrid(world, swoopTargets_[static_cast<size_t>(swoopIdx_)].first,
                                              swoopTargets_[static_cast<size_t>(swoopIdx_)].second,
                                              0.0f, 65.0f);
                    }
                }
                if (timer >= 170) {
                    timer = 0;
                    BeginSmoothMoveToGrid(world, world.GetCols() - 1, world.GetRows() / 2, 24.0f, 55.0f);
                    bossState = BossState::Disappear;
                }
                break;
            }

            case BossState::Skill3:
                spriteName = "spr_spider_man_mouse_skill_3";
                if (timer <= 25) {
                    StepSmoothMove(static_cast<float>(timer) / 25.0f);
                }
                if (timer == 60 || timer == 120) {
                    const bool topHalf = (timer == 60);
                    const int targetRow = topHalf ? ClampRow(world, 1) : ClampRow(world, world.GetRows() - 1);
                    int bestCol = 2;
                    for (const auto& up : world.GetCards()) {
                        const CardBase* c = up.get();
                        if (c != nullptr && c->alive && c->gridCol <= 6 &&
                            std::abs(c->gridRow - targetRow) <= 1) {
                            bestCol = std::max(bestCol, c->gridCol);
                        }
                    }
                    for (int dr = -1; dr <= 0; ++dr) {
                        const int r = ClampRow(world, targetRow + dr);
                        for (int dc = -1; dc <= 0; ++dc) {
                            const int col = ClampCol(world, bestCol + dc);
                            for (const auto& up : world.GetCards()) {
                                CardBase* c = up.get();
                                if (c != nullptr && c->alive && c->gridCol == col && c->gridRow == r) {
                                    c->OnDamaged(world, 180.0f);
                                    FreezeCard(*c, 360, false);
                                }
                            }
                        }
                    }
                    const WorldPos wp = world.GridToWorld(bestCol, targetRow);
                    BattleEventBus::Instance().EmitVfx("spr_spider_man_mouse_web_effect", wp.x, wp.y, 1.6f, 85);
                    BattleEventBus::Instance().EmitSfx("snd_throw", 0.8f);
                }
                if (timer >= 160) {
                    timer = 0;
                    BeginSmoothMoveToGrid(world, world.GetCols() - 1, world.GetRows() / 2, 24.0f, 55.0f);
                    bossState = BossState::Disappear;
                }
                break;

            default:
                spriteName = "spr_spider_man_mouse_skill_2";
                StepSmoothMove(static_cast<float>(timer) / 40.0f);
                if (timer >= 40) {
                    TeleportToGrid(world, world.GetCols() - 1, world.GetRows() / 2, 24.0f);
                    timer = 0;
                    bossState = BossState::Appear;
                }
                break;
        }
        SyncBossGrid(world);
    }

private:
    int skillIndex_ = 0;
    int swoopIdx_ = 0;
    std::vector<std::pair<int, int>> swoopTargets_;
};

// 2) Hulk Mouse (obj_hulk_mouse, HP 120000, Floating Island BOSS)
//    Tracks damage taken during Idle: >=10% maxHp weakens the upcoming skill!
//    Skill 1: Twin-lane leap charge smashing 2x2 cells
//    Skill 2: Center cross ground-slam at (3,3),(4,3),(2,3),(3,2),(3,4)
//    Skill 3: Dual row shockwave smash down top & bottom lanes
class HulkMouseBoss final : public Phase4BossBase {
public:
    HulkMouseBoss()
        : Phase4BossBase(120000.0f, "spr_hulk_mouse_idle", true,
                         "spr_hulk_mouse_death") {}

    void OnStep(BattleWorld& world) override {
        if (!BeginBossStep(world)) return;
        ++timer;

        switch (bossState) {
            case BossState::Appear:
                spriteName = "spr_hulk_mouse_appear";
                if (timer >= 75) {
                    timer = 0;
                    idleStartHp_ = hp;
                    skillWeakened_ = false;
                    bossState = BossState::Idle;
                }
                break;

            case BossState::Idle:
                spriteName = "spr_hulk_mouse_idle";
                if (timer >= (isSlowdown ? 320 : 240)) {
                    skillWeakened_ = ((idleStartHp_ - hp) >= maxHp * 0.10f);
                    timer = 0;
                    const int s = skillIndex_;
                    skillIndex_ = (skillIndex_ + 1) % 3;
                    if (s == 0) {
                        chargeRowA_ = ClampRow(world, world.NextRandomInt(1, 2));
                        chargeRowB_ = ClampRow(world, world.NextRandomInt(4, std::max(4, world.GetRows() - 1)));
                        BeginSmoothMoveToGrid(world, 7, chargeRowA_, 0.0f, 50.0f);
                        bossState = BossState::Skill1;
                    } else if (s == 1) {
                        BeginSmoothMoveToGrid(world, 7, world.GetRows() / 2, 0.0f, 45.0f);
                        bossState = BossState::Skill2;
                    } else {
                        BeginSmoothMoveToGrid(world, world.GetCols() - 1, ClampRow(world, 2), 20.0f, 55.0f);
                        bossState = BossState::Skill3;
                    }
                }
                break;

            case BossState::Skill1:
                if (timer < 30) {
                    spriteName = "spr_hulk_mouse_skill_1_ready";
                    StepSmoothMove(static_cast<float>(timer) / 29.0f);
                } else if (timer < 90) {
                    spriteName = "spr_hulk_mouse_skill_1";
                    x = SafeBoardX(x - 7.5f);
                    CrushHulkFootprint(world);
                } else if (timer == 90) {
                    spriteName = "spr_hulk_mouse_move_fast";
                    BeginSmoothMoveToGrid(world, 7, chargeRowB_, 0.0f, 75.0f);
                } else if (timer > 90 && timer < 115) {
                    spriteName = "spr_hulk_mouse_move_fast";
                    StepSmoothMove(static_cast<float>(timer - 90) / 24.0f);
                } else if (timer >= 115 && timer < 175) {
                    spriteName = "spr_hulk_mouse_skill_1";
                    x = SafeBoardX(x - 7.5f);
                    CrushHulkFootprint(world);
                } else if (timer >= 185) {
                    timer = 0;
                    BeginSmoothMoveToGrid(world, 7, world.GetRows() / 2, 18.0f, 65.0f);
                    bossState = BossState::Disappear;
                }
                break;

            case BossState::Skill2:
                spriteName = "spr_hulk_mouse_skill_2";
                if (timer <= 25) {
                    StepSmoothMove(static_cast<float>(timer) / 25.0f);
                }
                if (timer == 47) {
                    static constexpr int kCross[5][2] = {{3, 3}, {4, 3}, {2, 3}, {3, 2}, {3, 4}};
                    const int limit = skillWeakened_ ? 2 : 5;
                    for (int i = 0; i < limit; ++i) {
                        const int c = ClampCol(world, kCross[i][0]);
                        const int r = ClampRow(world, kCross[i][1]);
                        DestroyCellCards(world, c, r, true);
                        const WorldPos wp = world.GridToWorld(c, r);
                        BattleEventBus::Instance().EmitVfx("spr_hulk_mouse_skill_effect_2", wp.x, wp.y, 1.5f, 70);
                    }
                    BattleEventBus::Instance().EmitSfx("snd_coke_bomb_explode", 0.9f);
                }
                if (timer >= 115) {
                    timer = 0;
                    BeginSmoothMoveToGrid(world, 7, world.GetRows() / 2, 18.0f, 65.0f);
                    bossState = BossState::Disappear;
                }
                break;

            case BossState::Skill3:
                spriteName = "spr_hulk_mouse_skill_3";
                if (timer <= 30) {
                    StepSmoothMove(static_cast<float>(timer) / 30.0f);
                }
                if (timer == 66) {
                    BeginSmoothMoveToGrid(world, world.GetCols() - 1,
                                          ClampRow(world, world.GetRows() - 2), 20.0f, 55.0f);
                }
                if (timer > 66 && timer < 115) {
                    StepSmoothMove(static_cast<float>(timer - 66) / 48.0f);
                }
                if (timer == 65 || timer == 145) {
                    const int minCol = skillWeakened_ ? 5 : 2;
                    for (int c = minCol; c <= std::min(6, world.GetCols() - 1); ++c) {
                        DestroyCellCards(world, c, gridRow, true);
                    }
                    const WorldPos wp = world.GridToWorld(std::min(5, world.GetCols() - 1), gridRow);
                    BattleEventBus::Instance().EmitVfx("spr_hulk_mouse_skill_effect_3", wp.x, wp.y, 1.7f, 110);
                    BattleEventBus::Instance().EmitSfx("snd_coke_bomb_explode", 0.85f);
                }
                if (timer >= 190) {
                    timer = 0;
                    BeginSmoothMoveToGrid(world, 7, world.GetRows() / 2, 18.0f, 65.0f);
                    bossState = BossState::Disappear;
                }
                break;

            default:
                spriteName = "spr_hulk_mouse_move_slow";
                StepSmoothMove(static_cast<float>(timer) / 45.0f);
                if (timer >= 45) {
                    TeleportToGrid(world, 7, world.GetRows() / 2, 18.0f);
                    timer = 0;
                    idleStartHp_ = hp;
                    skillWeakened_ = false;
                    bossState = BossState::Idle;
                }
                break;
        }
        SyncBossGrid(world);
    }

private:
    void CrushHulkFootprint(BattleWorld& world) {
        const GridCoord gc = world.WorldToGrid(x, y);
        if (!gc.valid) return;
        if (gc.col <= 5 && (!skillWeakened_ || gc.col >= 5)) {
            DestroyCellCards(world, gc.col, gc.row, true);
            if (gc.col > 0 && !skillWeakened_) {
                DestroyCellCards(world, gc.col - 1, gc.row, true);
            }
        }
    }

    int skillIndex_ = 0;
    int chargeRowA_ = 1;
    int chargeRowB_ = 4;
    float idleStartHp_ = 120000.0f;
    bool skillWeakened_ = false;
};

// 3) Mouse Train III (obj_mouse_train_3_head, HP 200000, Spices Central Isle 4-skill final train BOSS)
//    Skill 4 -> Skill 3 -> Skill 1 -> Skill 2 cycle matching upstream `skill_group_list = [[3,2,0,1]]`!
class MouseTrain3Boss final : public Phase4BossBase {
public:
    MouseTrain3Boss()
        : Phase4BossBase(200000.0f, "spr_mouse_train_2_head_idle", true,
                         "spr_mouse_train_2_head_death") {}

    void OnStep(BattleWorld& world) override {
        if (!BeginBossStep(world)) return;
        ++timer;

        switch (bossState) {
            case BossState::Appear:
                spriteName = "spr_mouse_train_2_head_appear1";
                if (timer >= 45) {
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;

            case BossState::Idle:
                spriteName = "spr_mouse_train_2_head_idle";
                if (timer >= (isSlowdown ? 180 : 120)) {
                    timer = 0;
                    static constexpr BossState kOrder[4] = {
                        BossState::Skill4, BossState::Skill3, BossState::Skill1, BossState::Skill2
                    };
                    bossState = kOrder[skillStep_ % 4];
                    ++skillStep_;
                    sweepPass_ = 0;
                    if (bossState == BossState::Skill4 || bossState == BossState::Skill3) {
                        TeleportToGrid(world, world.GetCols() - 1, 0, 28.0f);
                    } else {
                        TeleportToGrid(world, world.GetCols() - 1, ClampRow(world, 1), 24.0f);
                    }
                }
                break;

            case BossState::Skill1:
                // Deploys armored machine_iron_pan_mouse squad in checkerboard formation!
                spriteName = "spr_mouse_train_2_head_idle";
                if (timer == 60) {
                    for (int r = 0; r < world.GetRows(); r += 2) {
                        for (int c = 5; c <= std::min(8, world.GetCols() - 1); c += 2) {
                            const WorldPos wp = world.GridToWorld(c, r);
                            world.SpawnEnemy("machine_iron_pan_mouse", r, SafeBoardX(wp.x), 1.0f);
                        }
                    }
                    BattleEventBus::Instance().EmitSfx("snd_mouse_wave_attack", 0.9f);
                }
                if (timer >= 120) {
                    timer = 0;
                    bossState = BossState::Disappear;
                }
                break;

            case BossState::Skill2:
                // Plants 4 train demolition charges at (2,1), (6,1), (2,5), (6,5)!
                spriteName = "spr_mouse_train_2_head_idle";
                if (timer == 40) {
                    static constexpr int kBombCoords[4][2] = {{2, 1}, {6, 1}, {2, 5}, {6, 5}};
                    for (const auto& pt : kBombCoords) {
                        const int c = ClampCol(world, pt[0]);
                        const int r = ClampRow(world, pt[1]);
                        DamageCellCards(world, c, r, 420.0f, true);
                        const WorldPos wp = world.GridToWorld(c, r);
                        BattleEventBus::Instance().EmitVfx("spr_coke_bomb_explode", wp.x, wp.y, 1.5f, 35);
                    }
                    BattleEventBus::Instance().EmitSfx("snd_coke_bomb_explode", 0.9f);
                }
                if (timer >= 90) {
                    timer = 0;
                    bossState = BossState::Disappear;
                }
                break;

            case BossState::Skill3:
                // Butter-coating sweep across rows, chilling all cards in swept lanes!
                spriteName = "spr_mouse_train_2_head_idle";
                x = SafeBoardX(x - 6.0f);
                for (const auto& up : world.GetCards()) {
                    CardBase* c = up.get();
                    if (c != nullptr && c->alive && c->gridRow == gridRow && c->gridCol == gridCol) {
                        c->iceTimer = std::max(c->iceTimer, 480);
                        c->isSlowdown = true;
                    }
                }
                if (x <= kGridOffsetX + 22.0f) {
                    ++sweepPass_;
                    if (sweepPass_ < 3) {
                        TeleportToGrid(world, world.GetCols() - 1, ClampRow(world, sweepPass_ * 2), 28.0f);
                    } else {
                        timer = 0;
                        bossState = BossState::Disappear;
                    }
                }
                break;

            case BossState::Skill4:
                // High-speed locomotive ramming sweep across alternating lanes!
                spriteName = "spr_mouse_train_3_head_skill_1";
                x = SafeBoardX(x - 9.0f);
                if (gridCol >= 1) {
                    DestroyCellCards(world, gridCol, gridRow, true);
                }
                if (x <= kGridOffsetX + 22.0f) {
                    ++sweepPass_;
                    if (sweepPass_ < 3) {
                        const int parity = skillStep_ % 2;
                        const int nextRow = ClampRow(world, sweepPass_ * 2 + parity);
                        TeleportToGrid(world, world.GetCols() - 1, nextRow, 28.0f);
                        BattleEventBus::Instance().EmitSfx("snd_mouse_wave_attack", 0.8f);
                    } else {
                        timer = 0;
                        bossState = BossState::Disappear;
                    }
                }
                break;

            default:
                spriteName = "spr_mouse_train_2_head_disappear1";
                if (timer >= 60) {
                    TeleportToGrid(world, world.GetCols() - 1, world.GetRows() / 2, 28.0f);
                    timer = 0;
                    bossState = BossState::Appear;
                }
                break;
        }
        SyncBossGrid(world);
    }

private:
    int skillStep_ = 0;
    int sweepPass_ = 0;
};

// 4) Mermaid Mary (obj_mermaid_mary, HP 50000, Undersea Vortex BOSS)
//    Skill 1: Summons tidal waves across every row damaging frontmost cards
//    Skill 2: Siren lullaby sleeping cards in 3 adjacent rows (woken cleanly after 360f or on death)
//    Skill 3: Piercing siren water-missile obliterating a mid-board target cell
class MermaidMaryBoss final : public Phase4BossBase {
public:
    MermaidMaryBoss()
        : Phase4BossBase(50000.0f, "spr_mermaid_mary_idle", true,
                         "spr_mermaid_mary_death") {}

    void OnStep(BattleWorld& world) override {
        if (!BeginBossStep(world)) return;
        ++timer;

        if (sleepCountdown_ > 0) {
            --sleepCountdown_;
            if (sleepCountdown_ == 0) {
                WakeSleptCards(world);
            }
        }

        switch (bossState) {
            case BossState::Appear:
                spriteName = "spr_mermaid_mary_idle";
                if (timer >= 55) {
                    timer = 0;
                    const int s = skillCount_;
                    skillCount_ = (skillCount_ + 1) % 3;
                    bossState = (s == 0) ? BossState::Skill1
                              : (s == 1) ? BossState::Skill2 : BossState::Skill3;
                }
                break;

            case BossState::Idle:
                spriteName = "spr_mermaid_mary_idle";
                if (timer >= (isSlowdown ? 240 : 180)) {
                    timer = 0;
                    bossState = BossState::Disappear;
                }
                break;

            case BossState::Skill1:
                spriteName = "spr_mermaid_mary_skill_1";
                if (timer == 75) {
                    for (int r = 0; r < world.GetRows(); ++r) {
                        CardBase* front = FindRightmostCardAheadInRow(world, r, 2200.0f);
                        if (front != nullptr) {
                            front->OnDamaged(world, 150.0f);
                            BattleEventBus::Instance().EmitVfx("spr_mermaid_mary_wave",
                                                               front->x, front->y, 1.5f, 95);
                        }
                    }
                    BattleEventBus::Instance().EmitSfx("snd_enter_water", 0.85f);
                }
                if (timer >= 140) {
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;

            case BossState::Skill2:
                spriteName = "spr_mermaid_mary_skill_2";
                if (timer == 60) {
                    WakeSleptCards(world);
                    for (const auto& up : world.GetCards()) {
                        CardBase* c = up.get();
                        if (c != nullptr && c->alive && c->state != CardState::Sleep &&
                            std::abs(c->gridRow - gridRow) <= 1) {
                            c->state = CardState::Sleep;
                            sleptCards_.push_back(c->id);
                        }
                    }
                    sleepCountdown_ = 360;
                    BattleEventBus::Instance().EmitVfx("spr_mermaid_mary_music", x - 60.0f, y, 1.5f, 105);
                    BattleEventBus::Instance().EmitSfx("snd_goblet_lamp_grow", 0.75f);
                }
                if (timer >= 140) {
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;

            case BossState::Skill3:
                spriteName = "spr_mermaid_mary_skill_3";
                if (timer == 80) {
                    const int tc = world.NextRandomInt(1, std::max(1, std::min(7, world.GetCols() - 2)));
                    const int tr = world.NextRandomInt(0, std::max(0, world.GetRows() - 1));
                    DestroyCellCards(world, tc, tr, true);
                    const WorldPos wp = world.GridToWorld(tc, tr);
                    BattleEventBus::Instance().EmitVfx("spr_mermaid_mary_bullet_effect", wp.x, wp.y, 1.6f, 55);
                    BattleEventBus::Instance().EmitSfx("snd_bullet_explode", 0.85f);
                }
                if (timer >= 140) {
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;

            default:
                spriteName = "spr_mermaid_mary_dash";
                if (timer >= 60) {
                    const int nextRow = world.NextRandomInt(0, std::max(0, world.GetRows() - 1));
                    TeleportToGrid(world, world.GetCols() - 1, nextRow, 24.0f);
                    timer = 0;
                    bossState = BossState::Appear;
                }
                break;
        }
        SyncBossGrid(world);
    }

    void OnDie(BattleWorld& world) override {
        WakeSleptCards(world);
        Phase4BossBase::OnDie(world);
    }

private:
    void WakeSleptCards(BattleWorld& world) {
        for (EntityId cid : sleptCards_) {
            CardBase* c = world.FindCard(cid);
            if (c != nullptr && c->alive && c->state == CardState::Sleep) {
                c->awakeBuffTimer = std::max(c->awakeBuffTimer, 5);
                c->state = CardState::Idle;
            }
        }
        sleptCards_.clear();
        sleepCountdown_ = 0;
    }

    int skillCount_ = 0;
    int sleepCountdown_ = 0;
    std::vector<EntityId> sleptCards_;
};

// 5) Mechanical Shark I & II (obj_machine_shark_1 HP 80000 & obj_machine_shark_2 HP 120000)
//    Phase 1 (`tierTwo == false`):
//      Skill 1: Summons conch_mouse across every row
//      Skill 2: Fires 2 torpedo missiles onto 2 distinct mid-board cells
//      Skill 3: 2-lane high-speed shark bite sweep (bottom row -> top row)
//    Phase 2 (`tierTwo == true`, Tempura Vortex BOSS):
//      Skill 1: Summons heavy undersea_panda_mouse across every row
//      Skill 2: Launches twin vortex whirlwinds crushing top & bottom mid-columns
//      Skill 3: 3-lane high-speed shark bite sweep (bottom -> middle -> top)
class MachineSharkBossBase : public Phase4BossBase {
public:
    explicit MachineSharkBossBase(bool tierTwo)
        : Phase4BossBase(tierTwo ? 120000.0f : 80000.0f, "spr_machine_shark_1_idle", true,
                         "spr_machine_shark_1_death"),
          tierTwo_(tierTwo) {}

    void OnStep(BattleWorld& world) override {
        if (!BeginBossStep(world)) return;
        ++timer;

        switch (bossState) {
            case BossState::Appear:
                spriteName = "spr_machine_shark_1_appear";
                if (timer >= 30) {
                    timer = 0;
                    const int s = skillCount_;
                    skillCount_ = (skillCount_ + 1) % 3;
                    if (s == 0) {
                        dashPass_ = 0;
                        TeleportToGrid(world, world.GetCols() - 1, world.GetRows() - 1, 24.0f);
                        bossState = BossState::Skill3;
                    } else if (s == 1) {
                        TeleportToGrid(world, world.GetCols() - 1, world.GetRows() / 2, 24.0f);
                        bossState = BossState::Skill2;
                    } else {
                        TeleportToGrid(world, world.GetCols() - 1, world.GetRows() / 2, 24.0f);
                        bossState = BossState::Skill1;
                    }
                }
                break;

            case BossState::Idle:
                spriteName = "spr_machine_shark_1_idle";
                if (timer >= (isSlowdown ? 260 : 200)) {
                    timer = 0;
                    bossState = BossState::Disappear;
                }
                break;

            case BossState::Skill1:
                spriteName = tierTwo_ ? "spr_machine_shark_2_skill_1" : "spr_machine_shark_1_skill_1";
                if (timer == 95) {
                    const char* summonId = tierTwo_ ? "undersea_panda_mouse" : "conch_mouse";
                    for (int r = 0; r < world.GetRows(); ++r) {
                        const WorldPos wp = world.GridToWorld(world.GetCols() - 1, r);
                        world.SpawnEnemy(summonId, r, wp.x + 20.0f, 1.0f);
                    }
                    BattleEventBus::Instance().EmitSfx("snd_mouse_wave_attack", 0.9f);
                }
                if (timer >= 145) {
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;

            case BossState::Skill2:
                spriteName = tierTwo_ ? "spr_machine_shark_2_skill_2" : "spr_machine_shark_1_skill_2";
                if (timer == 80) {
                    if (tierTwo_) {
                        const int c = ClampCol(world, 4);
                        const int topR = 0;
                        const int botR = std::max(0, world.GetRows() - 1);
                        DestroyCellCards(world, c, topR, true);
                        DestroyCellCards(world, c, botR, true);
                        const WorldPos wp1 = world.GridToWorld(c, topR);
                        const WorldPos wp2 = world.GridToWorld(c, botR);
                        BattleEventBus::Instance().EmitVfx("spr_machine_shark_2_wind", wp1.x, wp1.y, 1.6f, 85);
                        BattleEventBus::Instance().EmitVfx("spr_machine_shark_2_wind", wp2.x, wp2.y, 1.6f, 85);
                    } else {
                        const auto cells = PickDistinctCells(world, 2, 1, 7, 1, std::max(1, world.GetRows() - 2));
                        for (const auto& [tc, tr] : cells) {
                            DestroyCellCards(world, tc, tr, true);
                            const WorldPos wp = world.GridToWorld(tc, tr);
                            BattleEventBus::Instance().EmitVfx("spr_machine_shark_1_bullet_effect",
                                                               wp.x, wp.y, 1.5f, 45);
                        }
                    }
                    BattleEventBus::Instance().EmitSfx("snd_coke_bomb_explode", 0.85f);
                }
                if (timer >= 145) {
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;

            case BossState::Skill3:
                if (timer < 45) {
                    spriteName = "spr_machine_shark_1_skill_3_ready";
                } else {
                    spriteName = "spr_machine_shark_1_skill_3";
                    x = SafeBoardX(x - 12.0f);
                    DestroyCellCards(world, gridCol, gridRow, true);
                    if (x <= kGridOffsetX + 24.0f) {
                        ++dashPass_;
                        const int totalPasses = tierTwo_ ? 3 : 2;
                        if (dashPass_ < totalPasses) {
                            const int nextRow = (tierTwo_ && dashPass_ == 1) ? (world.GetRows() / 2) : 0;
                            TeleportToGrid(world, world.GetCols() - 1, nextRow, 24.0f);
                            BattleEventBus::Instance().EmitSfx("snd_enter_water", 0.85f);
                        } else {
                            spriteName = "spr_machine_shark_1_skill_3_return";
                            TeleportToGrid(world, world.GetCols() - 1, world.GetRows() / 2, 24.0f);
                            timer = 0;
                            bossState = BossState::Idle;
                        }
                    }
                }
                break;

            default:
                spriteName = "spr_machine_shark_1_disappear";
                if (timer >= 55) {
                    timer = 0;
                    bossState = BossState::Appear;
                }
                break;
        }
        SyncBossGrid(world);
    }

private:
    bool tierTwo_ = false;
    int skillCount_ = 0;
    int dashPass_ = 0;
};

class MachineShark1Boss final : public MachineSharkBossBase {
public:
    MachineShark1Boss() : MachineSharkBossBase(false) {}
};

class MachineShark2Enemy final : public MachineSharkBossBase {
public:
    MachineShark2Enemy() : MachineSharkBossBase(true) {}
};

// 6) Lobster Knight (obj_lobster_knight, HP 90000, Undersea Vortex BOSS)
//    Skill 1: Drops colossal lobster-spear onto col 4 of a target row
//    Skill 2: Pops up to 5 soda_bubble oxygen shields across the board
//    Skill 3: Diagonal lance charge from (8, mid) -> (2, corner) -> (8, mid) crushing path cards!
class LobsterKnightBoss final : public Phase4BossBase {
public:
    LobsterKnightBoss()
        : Phase4BossBase(90000.0f, "spr_lobster_knight_idle", true,
                         "spr_lobster_knight_death") {}

    void OnStep(BattleWorld& world) override {
        if (!BeginBossStep(world)) return;
        ++timer;

        switch (bossState) {
            case BossState::Appear:
                spriteName = "spr_lobster_knight_idle";
                if (timer >= 48) {
                    timer = 0;
                    const int s = skillCount_;
                    skillCount_ = (skillCount_ + 1) % 3;
                    if (s == 0) {
                        bossState = BossState::Skill2;
                    } else if (s == 1) {
                        bossState = BossState::Skill1;
                    } else {
                        const int cornerRow = (world.NextRandomInt(0, 1) == 0)
                                                  ? 0
                                                  : std::max(0, world.GetRows() - 1);
                        const WorldPos dest = world.GridToWorld(2, cornerRow);
                        dashVx_ = (SafeBoardX(dest.x) - x) / 60.0f;
                        dashVy_ = (dest.y - y) / 60.0f;
                        bossState = BossState::Skill3;
                    }
                }
                break;

            case BossState::Idle:
                spriteName = "spr_lobster_knight_idle";
                if (timer >= (isSlowdown ? 240 : 180)) {
                    timer = 0;
                    bossState = BossState::Disappear;
                }
                break;

            case BossState::Skill1:
                spriteName = "spr_lobster_knight_skill_1";
                if (timer == 95) {
                    const int tRow = world.NextRandomInt(0, std::max(0, world.GetRows() - 1));
                    const int tCol = ClampCol(world, 4);
                    DestroyCellCards(world, tCol, tRow, true);
                    if (tCol + 1 < world.GetCols()) {
                        DamageCellCards(world, tCol + 1, tRow, 300.0f, true);
                    }
                    const WorldPos wp = world.GridToWorld(tCol, tRow);
                    BattleEventBus::Instance().EmitVfx("spr_lobster_knight_bullet_effect", wp.x, wp.y, 1.7f, 55);
                    BattleEventBus::Instance().EmitSfx("snd_lobster_cannon", 0.9f);
                }
                if (timer >= 150) {
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;

            case BossState::Skill2:
                spriteName = "spr_lobster_knight_skill_2";
                if (timer == 50 || timer == 75 || timer == 100 || timer == 125 || timer == 150) {
                    CardBase* victim = nullptr;
                    for (const auto& up : world.GetCards()) {
                        CardBase* c = up.get();
                        if (c != nullptr && c->alive && !c->invincible && c->cardId == "soda_bubble") {
                            victim = c;
                            break;
                        }
                    }
                    if (victim != nullptr) {
                        BattleEventBus::Instance().EmitVfx("spr_lobster_knight_bubble_destroy",
                                                           victim->x, victim->y, 1.5f, 40);
                        victim->OnDamaged(world, victim->hp + 9999.0f);
                        if (victim->hp <= 0.0f) victim->alive = false;
                        BattleEventBus::Instance().EmitSfx("snd_bottle_explode", 0.75f);
                    } else if (timer == 100) {
                        // Fallback poke on frontmost card if player has no soda_bubble
                        CardBase* front = FindRightmostCardAheadInRow(world, gridRow, x);
                        if (front != nullptr) {
                            front->OnDamaged(world, 220.0f);
                        }
                    }
                }
                if (timer >= 175) {
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;

            case BossState::Skill3:
                spriteName = "spr_lobster_knight_skill_3";
                if (timer >= 30 && timer < 90) {
                    x = SafeBoardX(x + dashVx_);
                    y += dashVy_;
                    DestroyCellCards(world, gridCol, gridRow, true);
                } else if (timer == 90) {
                    const WorldPos home = world.GridToWorld(world.GetCols() - 1, world.GetRows() / 2);
                    dashVx_ = (home.x + 20.0f - x) / 60.0f;
                    dashVy_ = (home.y - y) / 60.0f;
                } else if (timer > 90 && timer <= 150) {
                    x = SafeBoardX(x + dashVx_);
                    y += dashVy_;
                    DestroyCellCards(world, gridCol, gridRow, true);
                } else if (timer >= 170) {
                    TeleportToGrid(world, world.GetCols() - 1, world.GetRows() / 2, 20.0f);
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;

            default:
                spriteName = "spr_lobster_knight_move";
                if (timer >= 55) {
                    timer = 0;
                    bossState = BossState::Appear;
                }
                break;
        }
        SyncBossGrid(world);
    }

private:
    int skillCount_ = 0;
    float dashVx_ = 0.0f;
    float dashVy_ = 0.0f;
};

// 7) Electric Jellyfish (obj_electric_jellyfish, HP 90000, Undersea Vortex BOSS)
//    Skill 1: Sequential chain-lightning zaps down 2 lanes (gridCol - 2 .. gridCol - 5)
//    Skill 2: Launches 3 ball-lightning orbs onto 3 distinct mid-board cells
//    Skill 3: Vertical 3-row electric column discharge at current position!
class ElectricJellyfishBoss final : public Phase4BossBase {
public:
    ElectricJellyfishBoss()
        : Phase4BossBase(90000.0f, "spr_electric_jellyfish_idle", true,
                         "spr_electric_jellyfish_death") {}

    void OnStep(BattleWorld& world) override {
        if (!BeginBossStep(world)) return;
        ++timer;

        switch (bossState) {
            case BossState::Appear:
                spriteName = "spr_electric_jellyfish_idle";
                if (timer >= 48) {
                    timer = 0;
                    const int s = skillCount_;
                    skillCount_ = (skillCount_ + 1) % 3;
                    if (s == 0) {
                        const int c = world.NextRandomInt(2, std::min(6, world.GetCols() - 1));
                        const int r = world.NextRandomInt(0, std::max(0, world.GetRows() - 3));
                        TeleportToGrid(world, c, r, 0.0f);
                        bossState = BossState::Skill3;
                    } else if (s == 1) {
                        TeleportToGrid(world, world.GetCols() - 1,
                                       world.NextRandomInt(0, std::max(0, world.GetRows() - 1)), 20.0f);
                        bossState = BossState::Skill1;
                    } else {
                        TeleportToGrid(world, world.GetCols() - 1, world.GetRows() / 2, 20.0f);
                        bossState = BossState::Skill2;
                    }
                }
                break;

            case BossState::Idle:
                spriteName = "spr_electric_jellyfish_idle";
                if (timer >= (isSlowdown ? 240 : 180)) {
                    timer = 0;
                    bossState = BossState::Disappear;
                }
                break;

            case BossState::Skill1:
                spriteName = (timer >= 100 && timer < 130) ? "spr_electric_jellyfish_move_fast"
                                                           : "spr_electric_jellyfish_skill_1";
                if (timer == 40 || timer == 55 || timer == 70 || timer == 85) {
                    const int offset = 2 + (timer - 40) / 15;
                    const int tc = gridCol - offset;
                    if (world.IsInsideGrid(tc, gridRow)) {
                        DestroyCellCards(world, tc, gridRow, true);
                    }
                }
                if (timer == 105) {
                    const int newRow = (gridRow + 2) % std::max(1, world.GetRows());
                    TeleportToGrid(world, world.GetCols() - 1, newRow, 20.0f);
                }
                if (timer == 145 || timer == 160 || timer == 175 || timer == 190) {
                    const int offset = 2 + (timer - 145) / 15;
                    const int tc = gridCol - offset;
                    if (world.IsInsideGrid(tc, gridRow)) {
                        DestroyCellCards(world, tc, gridRow, true);
                    }
                }
                if (timer >= 210) {
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;

            case BossState::Skill2:
                spriteName = "spr_electric_jellyfish_skill_2";
                if (timer == 80) {
                    const auto cells = PickDistinctCells(world, 3, 1, 7, 1, std::max(1, world.GetRows() - 2));
                    for (const auto& [tc, tr] : cells) {
                        DamageCellCards(world, tc, tr, 450.0f, true);
                        const WorldPos wp = world.GridToWorld(tc, tr);
                        BattleEventBus::Instance().EmitVfx("spr_electric_jellyfish_bullet",
                                                           wp.x, wp.y, 1.5f, 50);
                    }
                    BattleEventBus::Instance().EmitSfx("snd_bullet_explode", 0.85f);
                }
                if (timer >= 150) {
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;

            case BossState::Skill3:
                spriteName = "spr_electric_jellyfish_skill_3";
                if (timer == 75) {
                    for (int dr = 0; dr <= 2; ++dr) {
                        const int r = gridRow + dr;
                        if (world.IsInsideGrid(gridCol, r)) {
                            DestroyCellCards(world, gridCol, r, true);
                        }
                    }
                    BattleEventBus::Instance().EmitSfx("snd_coke_bomb_explode", 0.85f);
                }
                if (timer >= 135) {
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;

            default:
                spriteName = "spr_electric_jellyfish_move";
                if (timer >= 55) {
                    timer = 0;
                    bossState = BossState::Appear;
                }
                break;
        }
        SyncBossGrid(world);
    }

private:
    int skillCount_ = 0;
};

// 8) War God (obj_war_god, HP 250000, Waterfall Ruins marching colossus BOSS, speed 0.072)
//    Slowly marches leftward crushing cards underfoot; alternates:
//    Skill 1: Summons 3 elite soldier_mouse vanguard around itself
//    Skill 2: Drops rolling war-log crushing down current row + summons 3 soldier_mouse!
class WarGodBoss final : public Phase4BossBase {
public:
    WarGodBoss()
        : Phase4BossBase(250000.0f, "spr_war_god_idle", false,
                         "spr_war_god_death") {
        moveSpeed = 0.072f;
    }

    void OnCreate(BattleWorld& world) override {
        Phase4BossBase::OnCreate(world);
        moveSpeed = 0.072f;
        gridRow = ClampRow(world, world.GetRows() / 2);
        const WorldPos wp = world.GridToWorld(world.GetCols() - 1, gridRow);
        x = wp.x + 36.0f;
        y = wp.y;
        bossState = BossState::Idle;
    }

    void OnStep(BattleWorld& world) override {
        if (!BeginBossStep(world)) return;
        ++timer;

        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = ClampRow(world, gc.row);

        if (bossState == BossState::Idle) {
            spriteName = "spr_war_god_idle";
            x -= isSlowdown ? (moveSpeed * 0.5f) : moveSpeed;
            if (gc.valid) {
                DestroyCellCards(world, gc.col, gridRow, true);
            }
            if (timer >= 420) {
                timer = 0;
                bossState = (skillToggle_ == 0) ? BossState::Skill1 : BossState::Skill2;
                skillToggle_ = 1 - skillToggle_;
            }
        } else {
            spriteName = "spr_war_god_skill_1";
            if (timer == 35) {
                const float sx = SafeBoardX(x - 36.0f);
                world.SpawnEnemy("soldier_mouse", gridRow, sx, 1.0f);
                if (gridRow > 0) {
                    world.SpawnEnemy("soldier_mouse", gridRow - 1, SafeBoardX(x), 1.0f);
                }
                if (gridRow + 1 < world.GetRows()) {
                    world.SpawnEnemy("soldier_mouse", gridRow + 1, SafeBoardX(x), 1.0f);
                }
                if (bossState == BossState::Skill2) {
                    // Rolling war-log damages frontmost cards down current lane
                    for (int c = ClampCol(world, gridCol - 1); c >= std::max(0, gridCol - 3); --c) {
                        DamageCellCards(world, c, gridRow, 500.0f, true);
                    }
                    BattleEventBus::Instance().EmitVfx("spr_war_god_wood", SafeBoardX(x - 60.0f), y, 1.6f, 110);
                }
                BattleEventBus::Instance().EmitSfx("snd_mouse_wave_attack", 0.9f);
            }
            if (timer >= 95) {
                timer = 0;
                bossState = BossState::Idle;
            }
        }
    }

private:
    int skillToggle_ = 0;
};

// 9) Hercules (obj_hercules, HP 400000, Jungle Ruins marching colossus BOSS, speed 0.072)
//    Marches leftward crushing cards underfoot; cycles:
//    Skill 1: 9-missile carpet bombardment across 9 distinct random grid cells
//    Skill 2: Horizontal dual laser sweep across current row
//    Skill 3: Vertical dual laser sweep across adjacent column!
class HerculesBoss final : public Phase4BossBase {
public:
    HerculesBoss()
        : Phase4BossBase(400000.0f, "spr_hercules_idle", false,
                         "spr_hercules_death") {
        moveSpeed = 0.072f;
    }

    void OnCreate(BattleWorld& world) override {
        Phase4BossBase::OnCreate(world);
        moveSpeed = 0.072f;
        gridRow = ClampRow(world, world.GetRows() / 2);
        const WorldPos wp = world.GridToWorld(world.GetCols() - 1, gridRow);
        x = wp.x + 36.0f;
        y = wp.y;
        bossState = BossState::Idle;
    }

    void OnStep(BattleWorld& world) override {
        if (!BeginBossStep(world)) return;
        ++timer;

        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = ClampRow(world, gc.row);

        switch (bossState) {
            case BossState::Idle:
                spriteName = "spr_hercules_idle";
                x -= isSlowdown ? (moveSpeed * 0.5f) : moveSpeed;
                if (gc.valid) {
                    DestroyCellCards(world, gc.col, gridRow, true);
                }
                if (timer >= 420) {
                    timer = 0;
                    const int s = skillCount_;
                    skillCount_ = (skillCount_ + 1) % 3;
                    bossState = (s == 0) ? BossState::Skill1
                              : (s == 1) ? BossState::Skill2 : BossState::Skill3;
                }
                break;

            case BossState::Skill1:
                spriteName = "spr_hercules_skill_1";
                if (timer == 45) {
                    const auto targets = PickDistinctCells(world, 6, 0, world.GetCols() - 1,
                                                           0, world.GetRows() - 1);
                    for (const auto& [tc, tr] : targets) {
                        DamageCellCards(world, tc, tr, 480.0f, true);
                        const WorldPos wp = world.GridToWorld(tc, tr);
                        BattleEventBus::Instance().EmitVfx("spr_hercules_missle", wp.x, wp.y, 1.4f, 40);
                    }
                    BattleEventBus::Instance().EmitSfx("snd_coke_bomb_explode", 0.9f);
                }
                if (timer >= 100) {
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;

            case BossState::Skill2:
                spriteName = "spr_hercules_skill_2";
                if (timer == 70) {
                    for (int c = 0; c < world.GetCols(); ++c) {
                        DamageCellCards(world, c, gridRow, 650.0f, true);
                    }
                    BattleEventBus::Instance().EmitVfx("spr_hercules_laser_left",
                                                       SafeBoardX(x - 120.0f), y, 1.6f, 75);
                    BattleEventBus::Instance().EmitSfx("snd_bullet_explode", 0.9f);
                }
                if (timer >= 100) {
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;

            default:
                spriteName = "spr_hercules_skill_3";
                if (timer == 70) {
                    const int laserCol = ClampCol(world, gridCol);
                    for (int r = 0; r < world.GetRows(); ++r) {
                        DamageCellCards(world, laserCol, r, 650.0f, true);
                    }
                    const WorldPos wp = world.GridToWorld(laserCol, gridRow);
                    BattleEventBus::Instance().EmitVfx("spr_hercules_laser_up", wp.x, wp.y, 1.6f, 75);
                    BattleEventBus::Instance().EmitSfx("snd_bullet_explode", 0.9f);
                }
                if (timer >= 100) {
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;
        }
    }

private:
    int skillCount_ = 0;
};

// Sub-entity: thor_body (obj_thor_body, HP 400000, Thor's 5-stage winding body segment escort)
class ThorBodyEnemy final : public Phase4BossBase {
public:
    ThorBodyEnemy()
        : Phase4BossBase(400000.0f, "spr_thor_body_idle", false,
                         "spr_thor_body_death") {
        moveSpeed = 0.30f;
    }

    void OnCreate(BattleWorld& world) override {
        Phase4BossBase::OnCreate(world);
        enemyId = "thor_body";
        hp = 400000.0f;
        maxHp = 400000.0f;
        moveSpeed = 0.30f;
        moveStage_ = 0;
        skillCount_ = 0;
        bossState = BossState::Idle;
        spriteName = "spr_thor_body_idle";
    }

    void OnStep(BattleWorld& world) override {
        if (!BeginBossStep(world)) return;
        ++timer;

        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = ClampRow(world, gc.row);

        if (moveStage_ == 0 && x <= world.GridToWorld(ClampCol(world, 5), 1).x) {
            moveStage_ = 1;
        } else if (moveStage_ == 1 && y >= world.GridToWorld(5, ClampRow(world, 3)).y) {
            moveStage_ = 2;
        } else if (moveStage_ == 2 && x <= world.GridToWorld(ClampCol(world, 2), 3).x) {
            moveStage_ = 3;
        } else if (moveStage_ == 3 && y >= world.GridToWorld(2, world.GetRows() - 1).y) {
            moveStage_ = 4;
        }

        switch (bossState) {
            case BossState::Idle: {
                spriteName = "spr_thor_body_idle";
                const float spd = isSlowdown ? (moveSpeed * 0.5f) : moveSpeed;
                if (moveStage_ == 0 || moveStage_ == 2 || moveStage_ == 4) {
                    x -= spd;
                } else {
                    y += spd;
                }
                if (gc.valid) {
                    DestroyCellCards(world, gc.col, gridRow, false);
                }
                if (timer >= 1080) {
                    timer = 0;
                    const int s = skillCount_;
                    skillCount_ = (skillCount_ + 1) % 3;
                    bossState = (s == 0) ? BossState::Skill1
                              : (s == 1) ? BossState::Skill2 : BossState::Skill3;
                }
                break;
            }
            case BossState::Skill1:
                spriteName = "spr_thor_body_skill_1";
                if (timer == 37) {
                    const int spawnCol = ClampCol(world, gridCol);
                    const WorldPos wp = world.GridToWorld(spawnCol, gridRow);
                    world.SpawnEnemy("wrestler_mouse", gridRow, SafeBoardX(wp.x + 10.0f), 1.0f);
                }
                if (timer >= 69) {
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;
            case BossState::Skill2:
                spriteName = "spr_thor_body_skill_2";
                if (timer == 97) {
                    const int targetRow = gridRow - 1;
                    const int maxCol = std::min(world.GetCols() - 1, gridCol);
                    if (targetRow >= 0 && targetRow < world.GetRows() && maxCol >= 0) {
                        for (int c = 0; c <= maxCol; ++c) {
                            DestroyCellCards(world, c, targetRow, false);
                        }
                    }
                    BattleEventBus::Instance().EmitVfx("spr_thor_laser_left",
                                                       SafeBoardX(x - 45.0f), y - 60.0f, 1.6f, 45);
                }
                if (timer >= 149) {
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;
            default:
                spriteName = "spr_thor_body_skill_3";
                if (timer == 87) {
                    if (gridCol >= 0 && gridCol < world.GetCols()) {
                        for (int r = 0; r < world.GetRows(); ++r) {
                            DestroyCellCards(world, gridCol, r, false);
                        }
                    }
                    BattleEventBus::Instance().EmitVfx("spr_thor_laser_up", x + 5.0f, y - 60.0f, 1.6f, 40);
                    BattleEventBus::Instance().EmitVfx("spr_thor_laser_down", x + 5.0f, y + 10.0f, 1.6f, 45);
                }
                if (timer >= 114) {
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;
        }
    }

private:
    int moveStage_ = 0;
    int skillCount_ = 0;
};

// 10) Thor (obj_thor_head, HP 800000, Base Ruins 5-stage winding path final Ruins BOSS, speed 0.30)
//     Follows exact upstream winding path:
//       Stage 0: row 1 left to col 5 -> Stage 1: col 5 down to row 3 ->
//       Stage 2: row 3 left to col 2 -> Stage 3: col 2 down to bottom row -> Stage 4: left!
//     Spawns up to 3 thor_body escorts + cycles Skill1 (wrestler_mouse summon),
//     Skill2 (leftward row thunder laser — strictly c <= gridCol, never right!),
//     Skill3 (column thunder laser)!
class ThorBoss final : public Phase4BossBase {
public:
    ThorBoss()
        : Phase4BossBase(800000.0f, "spr_thor_head_idle", false,
                         "spr_thor_head_death") {
        moveSpeed = 0.30f;
    }

    void OnCreate(BattleWorld& world) override {
        Phase4BossBase::OnCreate(world);
        moveSpeed = 0.30f;
        gridRow = ClampRow(world, 1);
        const WorldPos wp = world.GridToWorld(world.GetCols() - 1, gridRow);
        x = wp.x + 36.0f;
        y = wp.y;
        moveStage_ = 0;
        bodyCount_ = 0;
        summonTimer_ = 0;
        bodyIds_.clear();
        bossState = BossState::Idle;
    }

    void OnStep(BattleWorld& world) override {
        if (!BeginBossStep(world)) return;
        ++timer;
        ++summonTimer_;

        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = ClampRow(world, gc.row);

        // Winding 5-stage path transitions matching obj_thor_head/Step_0.gml
        if (moveStage_ == 0 && x <= world.GridToWorld(ClampCol(world, 5), 1).x) {
            moveStage_ = 1;
        } else if (moveStage_ == 1 && y >= world.GridToWorld(5, ClampRow(world, 3)).y) {
            moveStage_ = 2;
        } else if (moveStage_ == 2 && x <= world.GridToWorld(ClampCol(world, 2), 3).x) {
            moveStage_ = 3;
        } else if (moveStage_ == 3 && y >= world.GridToWorld(2, world.GetRows() - 1).y) {
            moveStage_ = 4;
        }

        if (summonTimer_ % 720 == 719 && bodyCount_ < 3) {
            ++bodyCount_;
            const EntityId bid = world.SpawnEnemy("thor_body", gridRow, x, 1.0f);
            if (EnemyBase* body = world.FindEnemy(bid)) {
                body->y = y;
                bodyIds_.push_back(bid);
            }
        }

        switch (bossState) {
            case BossState::Idle: {
                spriteName = "spr_thor_head_idle";
                const float spd = isSlowdown ? (moveSpeed * 0.5f) : moveSpeed;
                if (moveStage_ == 0 || moveStage_ == 2 || moveStage_ == 4) {
                    x -= spd;
                } else {
                    y += spd;
                }
                if (gc.valid) {
                    DestroyCellCards(world, gc.col, gridRow, false);
                }
                if (timer >= 420) {
                    timer = 0;
                    const int s = skillCount_;
                    skillCount_ = (skillCount_ + 1) % 3;
                    bossState = (s == 0) ? BossState::Skill1
                              : (s == 1) ? BossState::Skill2 : BossState::Skill3;
                }
                break;
            }

            case BossState::Skill1:
                spriteName = "spr_thor_head_skill_1";
                if (timer == 37) {
                    const int spawnCol = ClampCol(world, gridCol);
                    const WorldPos wp = world.GridToWorld(spawnCol, gridRow);
                    world.SpawnEnemy("wrestler_mouse", gridRow, SafeBoardX(wp.x + 10.0f), 1.0f);
                    BattleEventBus::Instance().EmitSfx("snd_mouse_wave_attack", 0.9f);
                }
                if (timer >= 70) {
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;

            case BossState::Skill2:
                spriteName = (timer < 65) ? "spr_thor_head_skill_2" : "spr_thor_head_idle";
                if (timer == 62) {
                    // Upstream v2.4.1 fix: horizontal laser hits ONLY row (gridRow - 1) and
                    // columns c <= gridCol — NEVER destroying cards to the right of Thor!
                    const int targetRow = gridRow - 1;
                    const int maxCol = std::min(world.GetCols() - 1, gridCol);
                    if (targetRow >= 0 && targetRow < world.GetRows() && maxCol >= 0) {
                        for (int c = 0; c <= maxCol; ++c) {
                            DestroyCellCards(world, c, targetRow, false);
                        }
                    }
                    BattleEventBus::Instance().EmitVfx("spr_thor_laser_left",
                                                       SafeBoardX(x - 60.0f), y - 50.0f, 1.6f, 45);
                    BattleEventBus::Instance().EmitSfx("snd_coke_bomb_explode", 0.9f);
                }
                if (timer >= 149) {
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;

            default:
                spriteName = "spr_thor_head_skill_3";
                if (timer == 82) {
                    if (gridCol >= 0 && gridCol < world.GetCols()) {
                        for (int r = 0; r < world.GetRows(); ++r) {
                            DestroyCellCards(world, gridCol, r, false);
                        }
                    }
                    BattleEventBus::Instance().EmitVfx("spr_thor_laser_up", x, y - 60.0f, 1.6f, 40);
                    BattleEventBus::Instance().EmitVfx("spr_thor_laser_down", x, y + 20.0f, 1.6f, 45);
                    BattleEventBus::Instance().EmitSfx("snd_coke_bomb_explode", 0.9f);
                }
                if (timer >= 110) {
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;
        }
    }

    void OnDie(BattleWorld& world) override {
        for (EntityId bid : bodyIds_) {
            if (EnemyBase* body = world.FindEnemy(bid)) {
                if (body->alive) {
                    body->hp = 0.0f;
                    body->state = EnemyState::Dead;
                }
            }
        }
        bodyIds_.clear();
        Phase4BossBase::OnDie(world);
    }

private:
    int moveStage_ = 0;
    int bodyCount_ = 0;
    int summonTimer_ = 0;
    int skillCount_ = 0;
    std::vector<EntityId> bodyIds_;
};

// 11) Travel Record (obj_travel_record, HP 50000, Explore Camp Phonograph BOSS)
//     Alternates Launch -> Move (airborne) -> Drop -> Skill 1 / Skill 3 / Skill 2:
//     Skill 1: Global lullaby putting all awake cards to sleep during song (restored on end/death)
//     Skill 3: Fires crescent moon projectile sweeping current lane
//     Skill 2: Diagonal vinyl laser sweep across (col,row): (6,2),(5,3),(4,4),(3,3),(2,4),(1,5)!
class TravelRecordBoss final : public Phase4BossBase {
public:
    TravelRecordBoss()
        : Phase4BossBase(50000.0f, "spr_travel_record_idle_1", true,
                         "spr_travel_record_death_2") {}

protected:
    const char* GetDeathSprite() const override {
        return (feature == TargetFeature::Air) ? "spr_travel_record_death_1"
                                               : "spr_travel_record_death_2";
    }

public:

    void OnStep(BattleWorld& world) override {
        if (!BeginBossStep(world)) return;
        ++timer;

        switch (bossState) {
            case BossState::Appear:
                feature = TargetFeature::Land;
                spriteName = "spr_travel_record_appear";
                if (timer >= 70) {
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;

            case BossState::Idle:
                spriteName = (feature == TargetFeature::Air) ? "spr_travel_record_idle_2"
                                                             : "spr_travel_record_idle_1";
                if (timer >= (isSlowdown ? 240 : 180)) {
                    timer = 0;
                    bossState = BossState::Launch;
                }
                break;

            case BossState::Launch:
                feature = TargetFeature::Air;
                spriteName = "spr_travel_record_launch";
                if (timer >= 40) {
                    timer = 0;
                    bossState = BossState::Move;
                    const int s = skillIndex_ % 3;
                    if (s == 0) {
                        BeginSmoothMoveToGrid(world, 1,
                                              world.NextRandomInt(1, std::max(1, world.GetRows() - 1)),
                                              0.0f, 65.0f);
                    } else if (s == 1) {
                        BeginSmoothMoveToGrid(world, 7, world.GetRows() / 2, 10.0f, 55.0f);
                    } else {
                        BeginSmoothMoveToGrid(world, 7, ClampRow(world, 2), 10.0f, 55.0f);
                    }
                }
                break;

            case BossState::Move:
                feature = TargetFeature::Air;
                spriteName = "spr_travel_record_move";
                StepSmoothMove(static_cast<float>(timer) / 45.0f);
                if (timer >= 45) {
                    timer = 0;
                    bossState = BossState::Drop;
                }
                break;

            case BossState::Drop:
                feature = TargetFeature::Land;
                spriteName = "spr_travel_record_drop";
                if (timer >= 35) {
                    timer = 0;
                    const int s = skillIndex_ % 3;
                    ++skillIndex_;
                    bossState = (s == 0) ? BossState::Skill1
                              : (s == 1) ? BossState::Skill3 : BossState::Skill2;
                }
                break;

            case BossState::Skill1:
                spriteName = "spr_travel_record_skill_1";
                if (timer == 5) {
                    RestoreSleptCards(world);
                    for (const auto& up : world.GetCards()) {
                        CardBase* c = up.get();
                        if (c != nullptr && c->alive && c->state != CardState::Sleep) {
                            c->state = CardState::Sleep;
                            sleptCards_.push_back(c->id);
                        }
                    }
                    BattleEventBus::Instance().EmitSfx("snd_goblet_lamp_grow", 0.8f);
                }
                if (timer >= 180) {
                    RestoreSleptCards(world);
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;

            case BossState::Skill2:
                spriteName = "spr_travel_record_skill_2";
                if (timer == 60 || timer == 110 || timer == 150) {
                    // Upstream skill_2_pos = [[row,col]]: [2,6],[3,5],[4,4],[3,3],[4,2],[5,1]
                    static constexpr int kSlash[6][2] = {{6, 2}, {5, 3}, {4, 4}, {3, 3}, {2, 4}, {1, 5}};
                    const int start = (timer == 60) ? 0 : ((timer == 110) ? 2 : 4);
                    for (int i = start; i < start + 2; ++i) {
                        const int c = ClampCol(world, kSlash[i][0]);
                        const int r = ClampRow(world, kSlash[i][1]);
                        DestroyCellCards(world, c, r, true);
                    }
                    BattleEventBus::Instance().EmitSfx("snd_bullet_explode", 0.8f);
                }
                if (timer >= 180) {
                    TeleportToGrid(world, world.GetCols() - 1, world.GetRows() / 2, 18.0f);
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;

            case BossState::Skill3:
                spriteName = "spr_travel_record_skill_3";
                if (timer == 85) {
                    for (int c = ClampCol(world, gridCol - 1); c >= 0; --c) {
                        DamageCellCards(world, c, gridRow, 280.0f, true);
                    }
                    BattleEventBus::Instance().EmitVfx("spr_travel_record_moon_explode",
                                                       SafeBoardX(x - 180.0f), y, 1.6f, 120);
                    BattleEventBus::Instance().EmitSfx("snd_coke_bomb_explode", 0.85f);
                }
                if (timer >= 140) {
                    feature = TargetFeature::Air;
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;

            default:
                timer = 0;
                bossState = BossState::Idle;
                break;
        }
        SyncBossGrid(world);
    }

    void OnDie(BattleWorld& world) override {
        RestoreSleptCards(world);
        Phase4BossBase::OnDie(world);
    }

private:
    void RestoreSleptCards(BattleWorld& world) {
        for (EntityId cid : sleptCards_) {
            CardBase* c = world.FindCard(cid);
            if (c != nullptr && c->alive && c->state == CardState::Sleep) {
                c->awakeBuffTimer = std::max(c->awakeBuffTimer, 5);
                c->state = CardState::Idle;
            }
        }
        sleptCards_.clear();
    }

    int skillIndex_ = 0;
    std::vector<EntityId> sleptCards_;
};

// Sub-entity: beverage_skill_1_bullet (obj_beverage_skill_1_bullet)
// Occupies its landing cell while alive (2500 HP, 20s lifetime, crushes cards in-cell).
class BeverageSkill1BulletEnemy final : public Phase4RegularEnemyBase {
public:
    BeverageSkill1BulletEnemy() {
        enemyId = "beverage_skill_1_bullet";
        hp = 2500.0f;
        maxHp = 2500.0f;
        moveSpeed = 0.0f;
        atk = 0.0f;
        attackRange = 0.0f;
        ashProof = false;
        specialAsh = true;
        feature = TargetFeature::Land;
        spriteName = "spr_beverage_machine_skill_1_bullet";
        state = EnemyState::Idle;
    }

    void OnCreate(BattleWorld& world) override {
        Phase4RegularEnemyBase::OnCreate(world);
        enemyId = "beverage_skill_1_bullet";
        hp = 2500.0f;
        maxHp = 2500.0f;
        shieldHp = 0.0f;
        shieldMaxHp = 0.0f;
        helmetHp = 0.0f;
        helmetMaxHp = 0.0f;
        moveSpeed = 0.0f;
        atk = 0.0f;
        attackRange = 0.0f;
        ashProof = false;
        specialAsh = true;
        feature = TargetFeature::Land;
        canUseLadder = false;
        spriteName = "spr_beverage_machine_skill_1_bullet";
        state = EnemyState::Idle;
        const WorldPos wp = world.GridToWorld(gridCol, gridRow);
        x = wp.x + 10.0f;
        y = wp.y + 12.0f;
        timer = 0;
        deathTimer_ = 0;
        crushedCards_ = false;
        terrainClaimed_ = false;
        restored_ = false;
        claimedCol_ = -1;
        claimedRow_ = -1;
        originalTerrain_ = TerrainType::Normal;
        ClaimCellTerrain(world);
    }

    void RestoreTerrain(BattleWorld& world) {
        if (terrainClaimed_ && !restored_) {
            restored_ = true;
            if (GridCell* cell = world.GetCellMutable(claimedCol_, claimedRow_)) {
                if (cell->terrain == TerrainType::Blocked) {
                    cell->terrain = originalTerrain_;
                }
            }
        }
    }

    float OnTakeDamage(BattleWorld& world, float amount, DamageType type) override {
        const float dealt = Phase4RegularEnemyBase::OnTakeDamage(world, amount, type);
        if (hp <= 0.0f) {
            RestoreTerrain(world);
        }
        return dealt;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) {
            return;
        }
        frozenTimer = 0;
        isFrozen = false;
        stunTimer = 0;
        isStun = false;
        scareTimer = 0;
        isScare = false;
        if (!terrainClaimed_ && state != EnemyState::Appear) {
            ClaimCellTerrain(world);
        }
        if (flashValue > 0.0f) {
            flashValue = std::max(0.0f, flashValue - 10.0f);
        }
        if (hp <= 0.0f) {
            RestoreTerrain(world);
            return;
        }
        ++timer;
        ++deathTimer_;
        if (deathTimer_ >= 20 * 60) {
            RestoreTerrain(world);
            hp = 0.0f;
            return;
        }
        if (!crushedCards_ && timer >= 22) {
            crushedCards_ = true;
            DestroyCellCards(world, gridCol, gridRow, false);
        }
        const GridCoord gc = world.WorldToGrid(x, y);
        if (gc.valid) {
            gridCol = gc.col;
            gridRow = gc.row;
        }
    }

    void OnDie(BattleWorld& world) override {
        RestoreTerrain(world);
    }

private:
    void ClaimCellTerrain(BattleWorld& world) {
        const GridCoord gc = world.WorldToGrid(x, y);
        const int col = gc.valid ? gc.col : gridCol;
        const int row = gc.valid ? gc.row : gridRow;
        if (!terrainClaimed_ && state != EnemyState::Appear && world.IsInsideGrid(col, row)) {
            if (GridCell* cell = world.GetCellMutable(col, row)) {
                if (cell->terrain != TerrainType::Blocked) {
                    originalTerrain_ = cell->terrain;
                    cell->terrain = TerrainType::Blocked;
                    claimedCol_ = col;
                    claimedRow_ = row;
                    terrainClaimed_ = true;
                }
            }
            gridCol = col;
            gridRow = row;
        }
    }

    int deathTimer_ = 0;
    bool crushedCards_ = false;
    int claimedCol_ = -1;
    int claimedRow_ = -1;
    TerrainType originalTerrain_ = TerrainType::Normal;
    bool terrainClaimed_ = false;
    bool restored_ = false;
};

// 12) Beverage Machine (obj_beverage_machine, HP 80000, Explore Camp Vending Machine BOSS)
//     Skill 1: Launches 4 fizzy soda cans onto 4 distinct cells (col 2..6)
//     Skill 2: Launches 2 ice-syrup bombs freezing 3x3 cells around each impact
//     Skill 3: Fires 4 pressurized bottle rockets along center row!
class BeverageMachineBoss final : public Phase4BossBase {
public:
    BeverageMachineBoss()
        : Phase4BossBase(80000.0f, "spr_beverage_machine_idle", true,
                         "spr_beverage_machine_death") {}

    void OnStep(BattleWorld& world) override {
        if (!BeginBossStep(world)) return;
        ++timer;

        switch (bossState) {
            case BossState::Appear:
                spriteName = "spr_beverage_machine_appear";
                if (timer >= 70) {
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;

            case BossState::Idle:
                spriteName = "spr_beverage_machine_idle";
                if (timer >= (isSlowdown ? 260 : 200)) {
                    timer = 0;
                    const int s = skillCount_;
                    skillCount_ = (skillCount_ + 1) % 3;
                    bossState = (s == 0) ? BossState::Skill1
                              : (s == 1) ? BossState::Skill2 : BossState::Skill3;
                }
                break;

            case BossState::Skill1:
                spriteName = "spr_beverage_machine_skill_1";
                if (timer == 95) {
                    const auto cells = PickDistinctCells(world, 4, 2, 6, 0, world.GetRows() - 1);
                    for (const auto& [tc, tr] : cells) {
                        const WorldPos wp = world.GridToWorld(tc, tr);
                        world.SpawnEnemy("beverage_skill_1_bullet", tr, wp.x + 10.0f);
                    }
                    BattleEventBus::Instance().EmitSfx("snd_bottle_explode", 0.85f);
                }
                if (timer >= 145) {
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;

            case BossState::Skill2:
                spriteName = "spr_beverage_machine_skill_2";
                if (timer == 95) {
                    const auto cells = PickDistinctCells(world, 2, 2, 6, 1, std::max(1, world.GetRows() - 2));
                    for (const auto& [tc, tr] : cells) {
                        for (const auto& up : world.GetCards()) {
                            CardBase* c = up.get();
                            if (c == nullptr || !c->alive || c->cardId == "soda_bubble") continue;
                            if (std::abs(c->gridCol - tc) <= 1 && std::abs(c->gridRow - tr) <= 1) {
                                FreezeCard(*c, 240, false);
                                c->iceTimer = std::max(c->iceTimer, 600);
                                c->isSlowdown = true;
                            }
                        }
                        const WorldPos wp = world.GridToWorld(tc, tr);
                        BattleEventBus::Instance().EmitVfx("spr_beverage_machine_skill_2_bullet",
                                                           wp.x, wp.y, 1.5f, 60);
                    }
                    BattleEventBus::Instance().EmitSfx("snd_mouse_frozen", 0.85f);
                }
                if (timer >= 145) {
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;

            case BossState::Skill3:
                spriteName = "spr_beverage_machine_skill_3";
                if (timer == 110) {
                    const int midRow = ClampRow(world, world.GetRows() / 2);
                    const auto cells = PickDistinctCells(world, 4, 1, 7, midRow, midRow);
                    for (const auto& [tc, tr] : cells) {
                        DestroyCellCards(world, tc, tr, true);
                        const WorldPos wp = world.GridToWorld(tc, tr);
                        BattleEventBus::Instance().EmitVfx("spr_beverage_machine_skill_3_bullet_explode",
                                                           wp.x, wp.y, 1.5f, 70);
                    }
                    BattleEventBus::Instance().EmitSfx("snd_coke_bomb_explode", 0.9f);
                }
                if (timer >= 165) {
                    timer = 0;
                    bossState = BossState::Disappear;
                }
                break;

            default:
                spriteName = "spr_beverage_machine_appear";
                if (timer >= 60) {
                    const int nextRow = world.NextRandomInt(0, std::max(0, world.GetRows() - 1));
                    TeleportToGrid(world, world.GetCols() - 1, nextRow, 20.0f);
                    timer = 0;
                    bossState = BossState::Appear;
                }
                break;
        }
        SyncBossGrid(world);
    }

private:
    int skillCount_ = 0;
};

// 13) Witch Shaman Mouse (obj_witch_shaman_mouse, HP 30000, Desert Trip BOSS)
//     Skill 1: Hexed stampede wave across current lane + summons tribe_normal_mouse
//     Skill 2: Cross-shaped blood-hex (Manhattan dist <= 1) destroying up to 5 cards
//     Skill 3: Heals all living enemies +600 HP and grants temporary speed frenzy (restored on end/death)!
class WitchShamanMouseBoss final : public Phase4BossBase {
public:
    WitchShamanMouseBoss()
        : Phase4BossBase(30000.0f, "spr_witch_shaman_mouse_idle", true,
                         "spr_witch_shaman_mouse_death") {}

    void OnStep(BattleWorld& world) override {
        if (!BeginBossStep(world)) return;
        ++timer;

        switch (bossState) {
            case BossState::Appear:
                spriteName = "spr_witch_shaman_mouse_appear1";
                if (timer >= 30) {
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;

            case BossState::Idle:
                spriteName = "spr_witch_shaman_mouse_idle";
                if (timer >= (isSlowdown ? 240 : 180)) {
                    timer = 0;
                    const int s = skillCount_;
                    skillCount_ = (skillCount_ + 1) % 3;
                    bossState = (s == 0) ? BossState::Skill1
                              : (s == 1) ? BossState::Skill2 : BossState::Skill3;
                }
                break;

            case BossState::Skill1:
                spriteName = "spr_witch_shaman_mouse_skill_1";
                if (timer == 70) {
                    for (int c = 0; c < world.GetCols(); ++c) {
                        DamageCellCards(world, c, gridRow, 240.0f, true);
                    }
                    const WorldPos sheepWp = world.GridToWorld(ClampCol(world, 3), gridRow);
                    BattleEventBus::Instance().EmitVfx("spr_witch_shaman_sheep",
                                                       sheepWp.x, sheepWp.y, 1.6f, 40);
                    world.SpawnEnemy("tribe_normal_mouse", gridRow, SafeBoardX(x - 20.0f), 1.0f);
                    BattleEventBus::Instance().EmitSfx("snd_mouse_wave_attack", 0.85f);
                }
                if (timer >= 110) {
                    timer = 0;
                    bossState = BossState::Disappear;
                }
                break;

            case BossState::Skill2:
                spriteName = "spr_witch_shaman_mouse_skill_2";
                if (timer == 80) {
                    const int tCol = world.NextRandomInt(3, std::min(6, world.GetCols() - 1));
                    const int tRow = world.NextRandomInt(1, std::max(1, world.GetRows() - 2));
                    for (const auto& up : world.GetCards()) {
                        CardBase* c = up.get();
                        if (c == nullptr || c->layer == CardLayer::Base ||
                            IsProtectedFromInstantKill(*c, false)) {
                            continue;
                        }
                        if (std::abs(c->gridCol - tCol) + std::abs(c->gridRow - tRow) <= 1) {
                            BattleEventBus::Instance().EmitVfx("spr_witch_shaman_blood_effect",
                                                               c->x, c->y + 15.0f, 1.5f, 75);
                            c->OnDamaged(world, c->hp + 9999.0f);
                            if (c->hp <= 0.0f) c->alive = false;
                        }
                    }
                    const WorldPos wp = world.GridToWorld(tCol, tRow);
                    BattleEventBus::Instance().EmitVfx("spr_witch_shaman_blood_effect", wp.x, wp.y, 1.5f, 75);
                    BattleEventBus::Instance().EmitSfx("snd_coke_bomb_explode", 0.85f);
                }
                if (timer >= 120) {
                    timer = 0;
                    bossState = BossState::Disappear;
                }
                break;

            case BossState::Skill3:
                spriteName = "spr_witch_shaman_mouse_skill_3";
                if (timer == 45) {
                    ReleaseFrenzy(world);
                    for (const auto& up : world.GetEnemies()) {
                        EnemyBase* e = up.get();
                        if (e != nullptr && e->alive && e->hp > 0.0f) {
                            e->maxHp = std::max(e->maxHp, 600.0f);
                            e->hp = std::min(e->maxHp, e->hp + 600.0f);
                            if (!e->isBoss && e->moveSpeed > 0.0f) {
                                e->moveSpeedModify *= 2.2f;
                                frenziedIds_.push_back(e->id);
                            }
                        }
                    }
                    BattleEventBus::Instance().EmitVfx("spr_mouse_heal_effect", x, y - 35.0f, 1.6f, 75);
                    BattleEventBus::Instance().EmitSfx("snd_goblet_lamp_grow", 0.85f);
                }
                if (timer >= 220) {
                    ReleaseFrenzy(world);
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;

            default:
                spriteName = "spr_witch_shaman_mouse_disappear";
                if (timer >= 55) {
                    const int nextRow = world.NextRandomInt(0, std::max(0, world.GetRows() - 1));
                    const int nextCol = (skillCount_ == 1) ? 1 : (world.GetCols() - 1);
                    TeleportToGrid(world, nextCol, nextRow, (nextCol == 1) ? 0.0f : 22.0f);
                    timer = 0;
                    bossState = BossState::Appear;
                }
                break;
        }
        SyncBossGrid(world);
    }

    void OnDie(BattleWorld& world) override {
        ReleaseFrenzy(world);
        Phase4BossBase::OnDie(world);
    }

private:
    void ReleaseFrenzy(BattleWorld& world) {
        for (EntityId eid : frenziedIds_) {
            EnemyBase* e = world.FindEnemy(eid);
            if (e != nullptr && e->alive) {
                if (e->moveSpeedModify >= 2.15f) {
                    e->moveSpeedModify /= 2.2f;
                } else {
                    e->moveSpeedModify = 1.0f;
                }
                if (std::fabs(e->moveSpeedModify - 1.0f) < 0.02f) {
                    e->moveSpeedModify = 1.0f;
                }
            }
        }
        frenziedIds_.clear();
    }

    int skillCount_ = 0;
    std::vector<EntityId> frenziedIds_;
};

// 14) Hermit Crab Mouse (obj_hermit_crab_mouse, HP 50000, Desert Trip BOSS)
//     Skill 1: Hurls 3 shell boulders onto 3 distinct random cells in cols 1..5
//     Skill 2: Burrows to board center (col 4, row 3) and crushes a 3x3 area!
class HermitCrabMouseBoss final : public Phase4BossBase {
public:
    HermitCrabMouseBoss()
        : Phase4BossBase(50000.0f, "spr_hermit_crab_mouse_idle", true,
                         "spr_hermit_crab_mouse_death") {}

    void OnStep(BattleWorld& world) override {
        if (!BeginBossStep(world)) return;
        ++timer;

        switch (bossState) {
            case BossState::Appear:
                spriteName = "spr_hermit_crab_mouse_appear";
                if (timer >= 60) {
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;

            case BossState::Idle:
                spriteName = "spr_hermit_crab_mouse_idle";
                if (timer >= (isSlowdown ? 240 : 180)) {
                    timer = 0;
                    const int s = skillCount_;
                    skillCount_ = (skillCount_ + 1) % 3;
                    bossState = (s == 1) ? BossState::Skill2 : BossState::Skill1;
                }
                break;

            case BossState::Skill1:
                spriteName = "spr_hermit_crab_mouse_skill_1";
                if (timer == 85) {
                    const auto cells = PickDistinctCells(world, 3, 1, 5, 0, world.GetRows() - 1);
                    for (const auto& [tc, tr] : cells) {
                        DestroyCellCards(world, tc, tr, true);
                        const WorldPos wp = world.GridToWorld(tc, tr);
                        BattleEventBus::Instance().EmitVfx("spr_hermit_crab_mouse_bullet",
                                                           wp.x, wp.y, 1.5f, 45);
                    }
                    BattleEventBus::Instance().EmitSfx("snd_coke_bomb_explode", 0.85f);
                }
                if (timer >= 135) {
                    timer = 0;
                    bossState = BossState::Disappear;
                }
                break;

            case BossState::Skill2:
                spriteName = "spr_hermit_crab_mouse_skill_2";
                if (timer == 95) {
                    DestroyArea3x3(world, gridCol, gridRow, "spr_hermit_crab_mouse_bullet", true);
                }
                if (timer >= 140) {
                    timer = 0;
                    bossState = BossState::Disappear;
                }
                break;

            default:
                spriteName = (timer < 30) ? "spr_hermit_crab_mouse_disappear"
                                          : "spr_hermit_crab_mouse_move";
                if (timer == 30) {
                    if (skillCount_ == 1) {
                        BeginSmoothMoveToGrid(world, 4, world.GetRows() / 2, 0.0f, 0.0f);
                    } else {
                        const int nextCol = (skillCount_ == 2) ? 1 : (world.GetCols() - 1);
                        const int nextRow = world.NextRandomInt(0, std::max(0, world.GetRows() - 1));
                        BeginSmoothMoveToGrid(world, nextCol, nextRow,
                                              (nextCol == 1) ? 0.0f : 22.0f, 0.0f);
                    }
                }
                if (timer > 30 && timer <= 70) {
                    StepSmoothMove(static_cast<float>(timer - 30) / 40.0f);
                }
                if (timer >= 70) {
                    timer = 0;
                    bossState = BossState::Appear;
                }
                break;
        }
        SyncBossGrid(world);
    }

private:
    int skillCount_ = 0;
};

// 15) Medusa (obj_medusa, HP 50000, Hippophae Oasis BOSS)
//     Skill 1: Heals all living enemies +600 HP and permanently boosts non-boss march speed
//     Skill 2: Moves to left flank and petrifies 4 cols x 3 rows into stone statues (isMedusaStatue = true)!
//     Skill 3: Hypnotic dance putting all awake cards to sleep during dance (restored on end/death)!
class MedusaBoss final : public Phase4BossBase {
public:
    MedusaBoss()
        : Phase4BossBase(50000.0f, "spr_medusa_idle", true,
                         "spr_medusa_death") {}

    void OnStep(BattleWorld& world) override {
        if (!BeginBossStep(world)) return;
        ++timer;

        switch (bossState) {
            case BossState::Appear:
                spriteName = "spr_medusa_idle";
                if (timer >= 50) {
                    timer = 0;
                    const int s = skillCount_;
                    skillCount_ = (skillCount_ + 1) % 3;
                    bossState = (s == 0) ? BossState::Skill1
                              : (s == 1) ? BossState::Skill2 : BossState::Skill3;
                }
                break;

            case BossState::Idle:
                spriteName = "spr_medusa_idle";
                if (timer >= (isSlowdown ? 240 : 180)) {
                    timer = 0;
                    bossState = BossState::Disappear;
                }
                break;

            case BossState::Skill1:
                spriteName = "spr_medusa_skill_1";
                if (timer == 45) {
                    for (const auto& up : world.GetEnemies()) {
                        EnemyBase* e = up.get();
                        if (e != nullptr && e->alive && e->hp > 0.0f) {
                            e->hp = std::min(e->maxHp, e->hp + 600.0f);
                            if (!e->isBoss && e->moveSpeed > 0.0f && e->moveSpeed < 1.8f) {
                                e->moveSpeed = std::min(1.8f, e->moveSpeed + 0.25f);
                            }
                        }
                    }
                    BattleEventBus::Instance().EmitVfx("spr_mouse_heal_effect", x, y - 35.0f, 1.6f, 75);
                    BattleEventBus::Instance().EmitSfx("snd_goblet_lamp_grow", 0.85f);
                }
                if (timer >= 90) {
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;

            case BossState::Skill2:
                spriteName = "spr_medusa_skill_2";
                if (timer == 50) {
                    for (const auto& up : world.GetCards()) {
                        CardBase* c = up.get();
                        if (c == nullptr || !c->alive) continue;
                        if (std::abs(c->gridRow - gridRow) <= 1 &&
                            c->gridCol >= gridCol && c->gridCol < gridCol + 4) {
                            FreezeCard(*c, 1800, true);
                        }
                    }
                    BattleEventBus::Instance().EmitSfx("snd_mouse_frozen", 0.9f);
                }
                if (timer >= 100) {
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;

            case BossState::Skill3:
                spriteName = "spr_medusa_skill_3";
                if (timer == 40) {
                    ReleaseHypno(world);
                    for (const auto& up : world.GetCards()) {
                        CardBase* c = up.get();
                        if (c != nullptr && c->alive && c->state != CardState::Sleep) {
                            hypnoList_.emplace_back(c->id, c->state);
                            c->state = CardState::Sleep;
                        }
                    }
                    BattleEventBus::Instance().EmitSfx("snd_goblet_lamp_grow", 0.8f);
                }
                if (timer >= 200) {
                    ReleaseHypno(world);
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;

            default:
                spriteName = "spr_medusa_move";
                if (timer >= 65) {
                    if (skillCount_ == 1) {
                        const int flankRow = (world.NextRandomInt(0, 1) == 0)
                                                 ? ClampRow(world, 1)
                                                 : ClampRow(world, world.GetRows() - 2);
                        TeleportToGrid(world, 0, flankRow, 0.0f);
                    } else {
                        const int r = world.NextRandomInt(0, std::max(0, world.GetRows() - 1));
                        TeleportToGrid(world, world.GetCols() - 1, r, 22.0f);
                    }
                    timer = 0;
                    bossState = BossState::Appear;
                }
                break;
        }
        SyncBossGrid(world);
    }

    void OnDie(BattleWorld& world) override {
        ReleaseHypno(world);
        Phase4BossBase::OnDie(world);
    }

private:
    void ReleaseHypno(BattleWorld& world) {
        for (const auto& [cid, prevState] : hypnoList_) {
            CardBase* c = world.FindCard(cid);
            if (c != nullptr && c->alive && c->state == CardState::Sleep) {
                c->state = prevState;
            }
        }
        hypnoList_.clear();
    }

    int skillCount_ = 0;
    std::vector<std::pair<EntityId, CardState>> hypnoList_;
};

// 16) Awaken Medusa (obj_awaken_medusa, HP 150000, Lizard Gobi BOSS)
//     Skill 1: 3-row piercing serpent volley across [gridRow - 1 .. gridRow + 1]
//     Skill 2: Board-wide petrification across columns 0..5 (isMedusaStatue = true, 600f)!
//     Skill 3: Ready -> Cast (heals all enemies +600 HP & hastes non-boss mice) -> Return!
class AwakenMedusaBoss final : public Phase4BossBase {
public:
    AwakenMedusaBoss()
        : Phase4BossBase(150000.0f, "spr_awaken_medusa_idle", true,
                         "spr_awaken_medusa_death") {}

    void OnStep(BattleWorld& world) override {
        if (!BeginBossStep(world)) return;
        ++timer;

        switch (bossState) {
            case BossState::Appear:
                spriteName = "spr_awaken_medusa_idle";
                if (timer >= 55) {
                    timer = 0;
                    const int s = skillCount_;
                    skillCount_ = (skillCount_ + 1) % 3;
                    bossState = (s == 0) ? BossState::Skill1
                              : (s == 1) ? BossState::Skill2 : BossState::Skill3;
                }
                break;

            case BossState::Idle:
                spriteName = "spr_awaken_medusa_idle";
                if (timer >= (isSlowdown ? 260 : 200)) {
                    timer = 0;
                    bossState = BossState::Disappear;
                }
                break;

            case BossState::Skill1:
                spriteName = "spr_awaken_medusa_skill_1";
                if (timer == 45) {
                    for (int dr = -1; dr <= 1; ++dr) {
                        const int r = gridRow + dr;
                        if (r < 0 || r >= world.GetRows()) continue;
                        for (const auto& up : world.GetCards()) {
                            CardBase* c = up.get();
                            if (c == nullptr || !c->alive || c->invincible || c->gridRow != r) {
                                continue;
                            }
                            if (c->cardId == "player" || c->layer == CardLayer::Floating ||
                                c->layer == CardLayer::Base || c->cardId == "cotton_candy") {
                                continue;
                            }
                            c->OnDamaged(world, 50.0f);
                        }
                        const WorldPos wp = world.GridToWorld(ClampCol(world, 4), r);
                        BattleEventBus::Instance().EmitVfx("spr_awaken_medusa_bullet", wp.x, wp.y, 1.5f, 20);
                    }
                    BattleEventBus::Instance().EmitSfx("snd_shot", 0.85f);
                }
                if (timer >= 90) {
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;

            case BossState::Skill2:
                spriteName = "spr_awaken_medusa_skill_2";
                if (timer == 50) {
                    for (const auto& up : world.GetCards()) {
                        CardBase* c = up.get();
                        if (c != nullptr && c->alive && c->gridCol >= 0 && c->gridCol <= 5 &&
                            c->layer != CardLayer::Base) {
                            FreezeCard(*c, 600, true);
                        }
                    }
                    BattleEventBus::Instance().EmitSfx("snd_mouse_frozen", 0.95f);
                }
                if (timer >= 90) {
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;

            case BossState::Skill3:
                if (timer < 40) {
                    spriteName = "spr_awaken_medusa_skill_3_ready";
                } else if (timer < 180) {
                    spriteName = "spr_awaken_medusa_skill_3";
                    if (timer == 40) {
                        ReleaseSpeedup(world);
                        for (const auto& up : world.GetEnemies()) {
                            EnemyBase* e = up.get();
                            if (e != nullptr && e->alive && e->hp > 0.0f) {
                                e->hp = std::min(e->maxHp, e->hp + 600.0f);
                                if (!e->isBoss && e->moveSpeed > 0.0f) {
                                    e->moveSpeedModify *= 1.5f;
                                    hastedIds_.push_back(e->id);
                                }
                            }
                        }
                        BattleEventBus::Instance().EmitVfx("spr_mouse_heal_effect", x, y - 35.0f, 1.6f, 75);
                        BattleEventBus::Instance().EmitSfx("snd_goblet_lamp_grow", 0.85f);
                    }
                } else {
                    spriteName = "spr_awaken_medusa_skill_3_return";
                }
                if (timer >= 205) {
                    ReleaseSpeedup(world);
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;

            default:
                spriteName = "spr_awaken_medusa_move";
                if (timer >= 65) {
                    if (skillCount_ == 1) {
                        const int r = world.NextRandomInt(0, std::max(0, world.GetRows() - 1));
                        TeleportToGrid(world, 0, r, 0.0f);
                    } else {
                        const int r = world.NextRandomInt(1, std::max(1, world.GetRows() - 2));
                        TeleportToGrid(world, world.GetCols() - 1, r, 22.0f);
                    }
                    timer = 0;
                    bossState = BossState::Appear;
                }
                break;
        }
        SyncBossGrid(world);
    }

    void OnDie(BattleWorld& world) override {
        ReleaseSpeedup(world);
        Phase4BossBase::OnDie(world);
    }

private:
    void ReleaseSpeedup(BattleWorld& world) {
        for (EntityId eid : hastedIds_) {
            EnemyBase* e = world.FindEnemy(eid);
            if (e != nullptr && e->alive) {
                if (e->moveSpeedModify >= 1.45f) {
                    e->moveSpeedModify /= 1.5f;
                } else {
                    e->moveSpeedModify = 1.0f;
                }
                if (std::fabs(e->moveSpeedModify - 1.0f) < 0.02f) {
                    e->moveSpeedModify = 1.0f;
                }
            }
        }
        hastedIds_.clear();
    }

    int skillCount_ = 0;
    std::vector<EntityId> hastedIds_;
};

// 17) Tribal Chief Mouse (obj_tribal_chief_mouse, HP 90000, Desert Trip BOSS)
//     Skill 1: Full-row left charge -> lane switch -> full-row right return charge (takes 0.5% maxHp recoil per card crushed!)
//     Skill 2: Totem smash obliterating 3x3 block around (col 3, row 1 or row 5)
//     Skill 3: Frost totem freezing 3x3 block ahead for 600 frames!
class TribalChiefMouseBoss final : public Phase4BossBase {
public:
    TribalChiefMouseBoss()
        : Phase4BossBase(90000.0f, "spr_tribal_chief_mouse_idle", true,
                         "spr_tribal_chief_mouse_death") {}

    void OnStep(BattleWorld& world) override {
        if (!BeginBossStep(world)) return;
        ++timer;

        switch (bossState) {
            case BossState::Appear:
                spriteName = "spr_tribal_chief_mouse_idle";
                if (timer >= 48) {
                    timer = 0;
                    const int s = skillCount_;
                    skillCount_ = (skillCount_ + 1) % 3;
                    if (s == 0) {
                        dashPhase_ = 0;
                        bossState = BossState::Skill1;
                    } else if (s == 1) {
                        bossState = BossState::Skill2;
                    } else {
                        bossState = BossState::Skill3;
                    }
                }
                break;

            case BossState::Idle:
                spriteName = "spr_tribal_chief_mouse_idle";
                if (timer >= (isSlowdown ? 280 : 210)) {
                    timer = 0;
                    bossState = BossState::Disappear;
                }
                break;

            case BossState::Skill1:
                if (dashPhase_ == 0) {
                    spriteName = "spr_tribal_chief_mouse_skill_1_ready";
                    if (timer >= 45) {
                        timer = 0;
                        dashPhase_ = 1;
                    }
                } else if (dashPhase_ == 1) {
                    spriteName = "spr_tribal_chief_mouse_skill_1";
                    x = SafeBoardX(x - 12.0f);
                    const int crushed = DestroyCellCards(world, gridCol, gridRow, true);
                    if (crushed > 0) {
                        hp = std::max(1.0f, hp - maxHp * 0.005f * static_cast<float>(crushed));
                    }
                    if (x <= kGridOffsetX + 20.0f) {
                        timer = 0;
                        dashPhase_ = 2;
                    }
                } else if (dashPhase_ == 2) {
                    spriteName = "spr_tribal_chief_mouse_move";
                    if (timer == 1) {
                        const int nextRow = world.NextRandomInt(0, std::max(0, world.GetRows() - 1));
                        BeginSmoothMoveToGrid(world, 0, nextRow, 0.0f, 55.0f);
                    }
                    StepSmoothMove(static_cast<float>(timer) / 40.0f);
                    if (timer >= 40) {
                        timer = 0;
                        dashPhase_ = 3;
                    }
                } else if (dashPhase_ == 3) {
                    spriteName = "spr_tribal_chief_mouse_skill_1";
                    x += 12.0f;
                    const int crushed = DestroyCellCards(world, gridCol, gridRow, true);
                    if (crushed > 0) {
                        hp = std::max(1.0f, hp - maxHp * 0.005f * static_cast<float>(crushed));
                    }
                    const float homeX = world.GridToWorld(world.GetCols() - 1, gridRow).x + 22.0f;
                    if (x >= homeX) {
                        x = homeX;
                        timer = 0;
                        dashPhase_ = 4;
                    }
                } else {
                    spriteName = "spr_tribal_chief_mouse_skill_1_return";
                    if (timer >= 40) {
                        timer = 0;
                        bossState = BossState::Idle;
                    }
                }
                break;

            case BossState::Skill2: {
                const bool aimUp = (gridRow <= 2);
                spriteName = aimUp ? "spr_tribal_chief_mouse_skill_2_up"
                                   : "spr_tribal_chief_mouse_skill_2_down";
                if (timer == 65) {
                    const int targetRow = aimUp ? ClampRow(world, 1) : ClampRow(world, world.GetRows() - 2);
                    const int targetCol = ClampCol(world, 3);
                    DestroyArea3x3(world, targetCol, targetRow, "spr_coke_bomb_explode", true);
                }
                if (timer >= 130) {
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;
            }

            case BossState::Skill3:
                spriteName = "spr_tribal_chief_mouse_skill_3";
                if (timer == 42) {
                    for (const auto& up : world.GetCards()) {
                        CardBase* c = up.get();
                        if (c != nullptr && c->alive && std::abs(c->gridRow - gridRow) <= 1 &&
                            c->gridCol < gridCol && c->gridCol >= gridCol - 3) {
                            FreezeCard(*c, 600, false);
                        }
                    }
                    BattleEventBus::Instance().EmitSfx("snd_mouse_frozen", 0.85f);
                }
                if (timer >= 95) {
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;

            default:
                spriteName = "spr_tribal_chief_mouse_move";
                if (timer == 1) {
                    const int nextRow = (skillCount_ == 1)
                                            ? ((world.NextRandomInt(0, 1) == 0) ? 2 : ClampRow(world, 4))
                                            : world.NextRandomInt(0, std::max(0, world.GetRows() - 1));
                    BeginSmoothMoveToGrid(world, world.GetCols() - 1, nextRow, 22.0f, 65.0f);
                }
                StepSmoothMove(static_cast<float>(timer) / 55.0f);
                if (timer >= 55) {
                    timer = 0;
                    bossState = BossState::Appear;
                }
                break;
        }
        SyncBossGrid(world);
    }

private:
    int skillCount_ = 0;
    int dashPhase_ = 0;
};

// 18) UFO Mouse (obj_ufo_mouse, HP 120000, airborne Desert Trip BOSS)
//     Hovering aerial BOSS (`TargetFeature::Air`):
//     Skill 1: Flies to 2 distinct grid centers sequentially, tractor-beam abducting 3x3 cards at each!
//     Skill 2: Sweeps twin orbital flame columns top-to-bottom across two columns in 2..6!
//     Skill 3: Activates protective forcefield fortifying non-boss mice on the battlefield!
class UfoMouseBoss final : public Phase4BossBase {
public:
    UfoMouseBoss()
        : Phase4BossBase(120000.0f, "spr_ufo_mouse_idle", true,
                         "spr_ufo_mouse_death") {
        feature = TargetFeature::Air;
    }

    void OnCreate(BattleWorld& world) override {
        Phase4BossBase::OnCreate(world);
        feature = TargetFeature::Air;
        spriteName = "spr_ufo_mouse_appear";
        ClearUfoForcefield(id);
    }

    void OnDie(BattleWorld& world) override {
        ClearUfoForcefield(id);
        Phase4BossBase::OnDie(world);
    }

    void OnStep(BattleWorld& world) override {
        if (!BeginBossStep(world)) return;
        ++timer;

        switch (bossState) {
            case BossState::Appear:
                spriteName = firstAppear_ ? "spr_ufo_mouse_appear" : "spr_ufo_mouse_idle";
                if (timer >= 25) {
                    firstAppear_ = false;
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;

            case BossState::Idle:
                spriteName = "spr_ufo_mouse_idle";
                if (timer >= (isSlowdown ? 240 : 180)) {
                    timer = 0;
                    const int s = skillCount_;
                    skillCount_ = (skillCount_ + 1) % 3;
                    if (s == 0) {
                        abductStops_ = PickDistinctCells(world, 2, 1, std::max(1, world.GetCols() - 2),
                                                         1, std::max(1, world.GetRows() - 2));
                        if (!abductStops_.empty()) {
                            BeginSmoothMoveToGrid(world, abductStops_[0].first,
                                                  abductStops_[0].second, 0.0f, 25.0f);
                        }
                        bossState = BossState::Skill1;
                    } else if (s == 1) {
                        const auto cols = PickDistinctCells(world, 2, 2, 6, 0, 0);
                        flameColA_ = !cols.empty() ? cols[0].first : 3;
                        flameColB_ = (cols.size() > 1) ? cols[1].first : 5;
                        BeginSmoothMoveToGrid(world, std::max(0, flameColA_ - 2),
                                              world.GetRows() / 2, 0.0f, 25.0f);
                        bossState = BossState::Skill2;
                    } else {
                        BeginSmoothMoveToGrid(world, 4, world.GetRows() / 2, 0.0f, 25.0f);
                        bossState = BossState::Skill3;
                    }
                }
                break;

            case BossState::Skill1:
                spriteName = "spr_ufo_mouse_skill_1";
                if (timer <= 35) {
                    StepSmoothMove(static_cast<float>(timer) / 35.0f);
                }
                if (timer == 65 && !abductStops_.empty()) {
                    DestroyArea3x3(world, abductStops_[0].first, abductStops_[0].second,
                                   "spr_coke_bomb_explode", true);
                }
                if (timer == 66 && abductStops_.size() > 1) {
                    BeginSmoothMoveToGrid(world, abductStops_[1].first,
                                          abductStops_[1].second, 0.0f, 25.0f);
                }
                if (timer > 66 && timer <= 95 && abductStops_.size() > 1) {
                    StepSmoothMove(static_cast<float>(timer - 66) / 29.0f);
                }
                if (timer == 155 && abductStops_.size() > 1) {
                    DestroyArea3x3(world, abductStops_[1].first, abductStops_[1].second,
                                   "spr_coke_bomb_explode", true);
                }
                if (timer == 156) {
                    BeginSmoothMoveToGrid(world, world.GetCols() - 1, world.GetRows() / 2, 22.0f, 25.0f);
                }
                if (timer > 156 && timer <= 180) {
                    StepSmoothMove(static_cast<float>(timer - 156) / 24.0f);
                }
                if (timer >= 180) {
                    TeleportToGrid(world, world.GetCols() - 1, world.GetRows() / 2, 22.0f);
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;

            case BossState::Skill2:
                spriteName = "spr_ufo_mouse_skill_2";
                if (timer <= 30) {
                    StepSmoothMove(static_cast<float>(timer) / 30.0f);
                }
                if (timer >= 40 && timer < 40 + world.GetRows() * 6 && ((timer - 40) % 6 == 0)) {
                    const int r = (timer - 40) / 6;
                    DamageCellCards(world, flameColA_, r, 320.0f, true);
                    const WorldPos wp = world.GridToWorld(flameColA_, r);
                    BattleEventBus::Instance().EmitVfx("spr_ufo_mouse_burn_effect", wp.x, wp.y, 1.5f, 35);
                }
                if (timer == 82) {
                    BeginSmoothMoveToGrid(world, std::max(0, flameColB_ - 2),
                                          world.GetRows() / 2, 0.0f, 20.0f);
                    BattleEventBus::Instance().EmitSfx("snd_fire_hit", 0.85f);
                }
                if (timer > 82 && timer <= 105) {
                    StepSmoothMove(static_cast<float>(timer - 82) / 23.0f);
                }
                if (timer >= 110 && timer < 110 + world.GetRows() * 6 && ((timer - 110) % 6 == 0)) {
                    const int r = (timer - 110) / 6;
                    DamageCellCards(world, flameColB_, r, 320.0f, true);
                    const WorldPos wp = world.GridToWorld(flameColB_, r);
                    BattleEventBus::Instance().EmitVfx("spr_ufo_mouse_burn_effect", wp.x, wp.y, 1.5f, 35);
                }
                if (timer == 152) {
                    BeginSmoothMoveToGrid(world, world.GetCols() - 1, world.GetRows() / 2, 22.0f, 20.0f);
                }
                if (timer > 152 && timer <= 175) {
                    StepSmoothMove(static_cast<float>(timer - 152) / 23.0f);
                }
                if (timer >= 175) {
                    TeleportToGrid(world, world.GetCols() - 1, world.GetRows() / 2, 22.0f);
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;

            case BossState::Skill3:
                spriteName = "spr_ufo_mouse_skill_3";
                if (timer < 10) {
                    StepSmoothMove(static_cast<float>(timer) / 9.0f);
                }
                if (timer == 10) {
                    // Authentic upstream `global.enemy_damage_reduction = 0.9` for 480 frames (8s),
                    // cleared cleanly on skill completion or UFO Mouse death without mutating helmetHp!
                    ActivateUfoForcefield(world, id, 480);
                    BattleEventBus::Instance().EmitSfx("snd_goblet_lamp_grow", 0.85f);
                }
                if (timer == 465) {
                    BeginSmoothMoveToGrid(world, world.GetCols() - 1, world.GetRows() / 2, 22.0f, 20.0f);
                }
                if (timer > 465 && timer <= 490) {
                    StepSmoothMove(static_cast<float>(timer - 465) / 25.0f);
                }
                if (timer >= 490) {
                    ClearUfoForcefield(id);
                    TeleportToGrid(world, world.GetCols() - 1, world.GetRows() / 2, 22.0f);
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;

            default:
                timer = 0;
                bossState = BossState::Idle;
                break;
        }
        SyncBossGrid(world);
    }

private:
    bool firstAppear_ = true;
    int skillCount_ = 0;
    int flameColA_ = 3;
    int flameColB_ = 5;
    std::vector<std::pair<int, int>> abductStops_;
};

// 19) Anubis Mouse (obj_anubis_mouse, HP 200000, Kukul Pyramid final Desert Trip BOSS)
//     Skill 1: Creates three 3x3 Sleep Domains centered at (3,3), (7,1), (7,5) sleeping cards!
//     Skill 2: Judgment of Anubis — strikes 6 distinct random cells across the board!
//     Skill 3: Summons a full phalanx column of primordial_giant_mouse at col 5 across EVERY row!
class AnubisMouseBoss final : public Phase4BossBase {
public:
    AnubisMouseBoss()
        : Phase4BossBase(200000.0f, "spr_anubis_mouse_idle", true,
                         "spr_anubis_mouse_death") {}

    void OnStep(BattleWorld& world) override {
        if (!BeginBossStep(world)) return;
        ++timer;

        if (sleepDomainTicks_ > 0) {
            --sleepDomainTicks_;
            if (sleepDomainTicks_ == 0) {
                WakeDomainCards(world);
            }
        }

        switch (bossState) {
            case BossState::Appear:
                spriteName = "spr_anubis_mouse_idle";
                if (timer >= 50) {
                    timer = 0;
                    const int s = skillCount_;
                    skillCount_ = (skillCount_ + 1) % 3;
                    bossState = (s == 0) ? BossState::Skill1
                              : (s == 1) ? BossState::Skill2 : BossState::Skill3;
                }
                break;

            case BossState::Idle:
                spriteName = "spr_anubis_mouse_idle";
                if (timer >= (isSlowdown ? 260 : 200)) {
                    timer = 0;
                    bossState = BossState::Disappear;
                }
                break;

            case BossState::Skill1:
                spriteName = "spr_anubis_mouse_skill_1";
                if (timer == 90) {
                    WakeDomainCards(world);
                    // Upstream centers (row, col) = [3,3], [1,7], [5,7] -> (col, row) = (3,3), (7,1), (7,5)
                    static constexpr int kDomains[3][2] = {{3, 3}, {7, 1}, {7, 5}};
                    for (const auto& dm : kDomains) {
                        const int dc = ClampCol(world, dm[0]);
                        const int dr = ClampRow(world, dm[1]);
                        const WorldPos wp = world.GridToWorld(dc, dr);
                        BattleEventBus::Instance().EmitVfx("spr_anubis_mouse_skill_1_effect",
                                                           wp.x, wp.y, 1.6f, 110);
                        for (const auto& up : world.GetCards()) {
                            CardBase* c = up.get();
                            if (c != nullptr && c->alive && c->state != CardState::Sleep &&
                                std::abs(c->gridCol - dc) <= 1 && std::abs(c->gridRow - dr) <= 1) {
                                c->state = CardState::Sleep;
                                sleptDomainCards_.push_back(c->id);
                            }
                        }
                    }
                    sleepDomainTicks_ = 360;
                    BattleEventBus::Instance().EmitSfx("snd_goblet_lamp_grow", 0.85f);
                }
                if (timer >= 150) {
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;

            case BossState::Skill2:
                spriteName = "spr_anubis_mouse_skill_2";
                if (timer == 60) {
                    const auto victims = PickDistinctCells(world, 6, 0, world.GetCols() - 1,
                                                           0, world.GetRows() - 1);
                    for (const auto& [vc, vr] : victims) {
                        DestroyCellCards(world, vc, vr, true);
                        const WorldPos wp = world.GridToWorld(vc, vr);
                        BattleEventBus::Instance().EmitVfx("spr_anubis_mouse_skill_2_effect",
                                                           wp.x, wp.y, 1.6f, 55);
                    }
                    BattleEventBus::Instance().EmitSfx("snd_coke_bomb_explode", 0.9f);
                }
                if (timer >= 145) {
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;

            case BossState::Skill3:
                spriteName = "spr_anubis_mouse_skill_3";
                if (timer == 95) {
                    const int summonCol = ClampCol(world, 5);
                    for (int r = 0; r < world.GetRows(); ++r) {
                        const WorldPos wp = world.GridToWorld(summonCol, r);
                        world.SpawnEnemy("primordial_giant_mouse", r, SafeBoardX(wp.x + 22.0f), 1.0f);
                    }
                    BattleEventBus::Instance().EmitSfx("snd_mouse_wave_attack", 0.95f);
                }
                if (timer >= 135) {
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;

            default:
                spriteName = "spr_anubis_mouse_move";
                if (timer >= 70) {
                    if (skillCount_ == 2) {
                        TeleportToGrid(world, 0, world.GetRows() / 2, 0.0f);
                    } else if (skillCount_ == 1) {
                        const int r = world.NextRandomInt(0, std::max(0, world.GetRows() - 1));
                        TeleportToGrid(world, ClampCol(world, 6), r, 10.0f);
                    } else {
                        const int r = world.NextRandomInt(0, std::max(0, world.GetRows() - 1));
                        TeleportToGrid(world, world.GetCols() - 1, r, 22.0f);
                    }
                    timer = 0;
                    bossState = BossState::Appear;
                }
                break;
        }
        SyncBossGrid(world);
    }

    void OnDie(BattleWorld& world) override {
        WakeDomainCards(world);
        Phase4BossBase::OnDie(world);
    }

private:
    void WakeDomainCards(BattleWorld& world) {
        for (EntityId cid : sleptDomainCards_) {
            CardBase* c = world.FindCard(cid);
            if (c != nullptr && c->alive && c->state == CardState::Sleep) {
                c->awakeBuffTimer = std::max(c->awakeBuffTimer, 5);
                c->state = CardState::Idle;
            }
        }
        sleptDomainCards_.clear();
        sleepDomainTicks_ = 0;
    }

    int skillCount_ = 0;
    int sleepDomainTicks_ = 0;
    std::vector<EntityId> sleptDomainCards_;
};

// ============================================================================
// Static Registration via FVM_REGISTER_ENEMY (56 Regular/Elite + 19 BOSSes = 75)
// ============================================================================

// --- 56 Regular / Elite Enemies ---
FVM_REGISTER_ENEMY("special_armour_mouse", SpecialArmourMouseEnemy);
FVM_REGISTER_ENEMY("magician_mouse", MagicianMouseEnemy);
FVM_REGISTER_ENEMY("ghost_mouse", GhostMouseEnemy);
FVM_REGISTER_ENEMY("flight_barrier_mouse", FlightBarrierMouseEnemy);
FVM_REGISTER_ENEMY("paratrooper_mouse", ParatrooperMouseEnemy);
FVM_REGISTER_ENEMY("machine_normal_mouse", MachineNormalMouseEnemy);
FVM_REGISTER_ENEMY("machine_football_fan_mouse", MachineFootballFanMouseEnemy);
FVM_REGISTER_ENEMY("machine_iron_pan_mouse", MachineIronPanMouseEnemy);
FVM_REGISTER_ENEMY("machine_skateboard_mouse", MachineSkateboardMouseEnemy);
FVM_REGISTER_ENEMY("machine_flag_mouse", MachineFlagMouseEnemy);
FVM_REGISTER_ENEMY("mirror_mouse", MirrorMouseEnemy);
FVM_REGISTER_ENEMY("trumpeter_mouse", TrumpeterMouseEnemy);
FVM_REGISTER_ENEMY("soldier_mouse", SoldierMouseEnemy);
FVM_REGISTER_ENEMY("machine_bomb_mouse", MachineBombMouseEnemy);
FVM_REGISTER_ENEMY("aircraft_carrier", AircraftCarrierEnemy);
FVM_REGISTER_ENEMY("kamikaze_glider_mouse", KamikazeGliderMouseEnemy);
FVM_REGISTER_ENEMY("charge_spring_mouse", ChargeSpringMouseEnemy);
FVM_REGISTER_ENEMY("snail_mouse", SnailMouseEnemy);
FVM_REGISTER_ENEMY("machine_beehive_mouse", MachineBeehiveMouseEnemy);
FVM_REGISTER_ENEMY("machine_bee", MachineBeeEnemy);
FVM_REGISTER_ENEMY("undersea_diver_mouse", UnderseaDiverMouseEnemy);
FVM_REGISTER_ENEMY("iron_diver_mouse", IronDiverMouseEnemy);
FVM_REGISTER_ENEMY("clownfish_mouse", ClownfishMouseEnemy);
FVM_REGISTER_ENEMY("sardine_mouse", SardineMouseEnemy);
FVM_REGISTER_ENEMY("undersea_repairman_mouse", UnderseaRepairmanMouseEnemy);
FVM_REGISTER_ENEMY("undersea_captain_mouse", UnderseaCaptainMouseEnemy);
FVM_REGISTER_ENEMY("undersea_panda_mouse", UnderseaPandaMouseEnemy);
FVM_REGISTER_ENEMY("windmill_fish_mouse", WindmillFishMouseEnemy);
FVM_REGISTER_ENEMY("conch_mouse", ConchMouseEnemy);
FVM_REGISTER_ENEMY("eel_mouse", EelMouseEnemy);
FVM_REGISTER_ENEMY("oyster_mouse", OysterMouseEnemy);
FVM_REGISTER_ENEMY("undersea_penguin_mouse", UnderseaPenguinMouseEnemy);
FVM_REGISTER_ENEMY("undersea_can_mouse", UnderseaCanMouseEnemy);
FVM_REGISTER_ENEMY("undersea_submarine_1", UnderseaSubmarine1Enemy);
FVM_REGISTER_ENEMY("undersea_submarine_2", UnderseaSubmarine2Enemy);
FVM_REGISTER_ENEMY("swordfish_mouse", SwordfishMouseEnemy);
FVM_REGISTER_ENEMY("seahorse_mouse", SeahorseMouseEnemy);
FVM_REGISTER_ENEMY("machine_shark_2", MachineShark2Enemy);
FVM_REGISTER_ENEMY("explore_mouse", ExploreMouseEnemy);
FVM_REGISTER_ENEMY("tire_mouse", TireMouseEnemy);
FVM_REGISTER_ENEMY("suv_mouse", SuvMouseEnemy);
FVM_REGISTER_ENEMY("carpet_mouse", CarpetMouseEnemy);
FVM_REGISTER_ENEMY("barrel_mouse", BarrelMouseEnemy);
FVM_REGISTER_ENEMY("tribe_normal_mouse", TribeNormalMouseEnemy);
FVM_REGISTER_ENEMY("skeleton_normal_mouse", SkeletonNormalMouseEnemy);
FVM_REGISTER_ENEMY("totem_shield_mouse", TotemShieldMouseEnemy);
FVM_REGISTER_ENEMY("sandboarding_mouse", SandboardingMouseEnemy);
FVM_REGISTER_ENEMY("desert_mole", DesertMoleEnemy);
FVM_REGISTER_ENEMY("tribal_shaman_mouse", TribalShamanMouseEnemy);
FVM_REGISTER_ENEMY("trojan_horse", TrojanHorseEnemy);
FVM_REGISTER_ENEMY("primordial_giant_mouse", PrimordialGiantMouseEnemy);
FVM_REGISTER_ENEMY("little_monster_mouse", LittleMonsterMouseEnemy);
FVM_REGISTER_ENEMY("cactus_mouse", CactusMouseEnemy);
FVM_REGISTER_ENEMY("desert_witch_mouse", DesertWitchMouseEnemy);
FVM_REGISTER_ENEMY("hot_ballon_mouse", HotBallonMouseEnemy);
FVM_REGISTER_ENEMY("javelin_giant_mouse", JavelinGiantMouseEnemy);
FVM_REGISTER_ENEMY("tire_mouse_tire", TireMouseTireEnemy);
FVM_REGISTER_ENEMY("little_armour_mouse", LittleArmourMouseEnemy);
FVM_REGISTER_ENEMY("little_undersea_panda_mouse", LittleUnderseaPandaMouseEnemy);
FVM_REGISTER_ENEMY("little_magician_mouse", LittleMagicianMouseEnemy);

// --- 19 BOSSes ---
FVM_REGISTER_ENEMY("spider_man_mouse", SpiderManMouseBoss);
FVM_REGISTER_ENEMY("hulk_mouse", HulkMouseBoss);
FVM_REGISTER_ENEMY("mouse_train_3", MouseTrain3Boss);
FVM_REGISTER_ENEMY("mermaid_mary", MermaidMaryBoss);
FVM_REGISTER_ENEMY("machine_shark_1", MachineShark1Boss);
FVM_REGISTER_ENEMY("lobster_knight", LobsterKnightBoss);
FVM_REGISTER_ENEMY("electric_jellyfish", ElectricJellyfishBoss);
FVM_REGISTER_ENEMY("war_god", WarGodBoss);
FVM_REGISTER_ENEMY("hercules", HerculesBoss);
FVM_REGISTER_ENEMY("thor", ThorBoss);
FVM_REGISTER_ENEMY("thor_body", ThorBodyEnemy);
FVM_REGISTER_ENEMY("travel_record", TravelRecordBoss);
FVM_REGISTER_ENEMY("beverage_machine", BeverageMachineBoss);
FVM_REGISTER_ENEMY("beverage_skill_1_bullet", BeverageSkill1BulletEnemy);
FVM_REGISTER_ENEMY("witch_shaman_mouse", WitchShamanMouseBoss);
FVM_REGISTER_ENEMY("hermit_crab_mouse", HermitCrabMouseBoss);
FVM_REGISTER_ENEMY("medusa", MedusaBoss);
FVM_REGISTER_ENEMY("awaken_medusa", AwakenMedusaBoss);
FVM_REGISTER_ENEMY("tribal_chief_mouse", TribalChiefMouseBoss);
FVM_REGISTER_ENEMY("ufo_mouse", UfoMouseBoss);
FVM_REGISTER_ENEMY("anubis_mouse", AnubisMouseBoss);

} // namespace

float QueryActiveUfoDamageReduction(BattleWorld& world);
float QueryActiveUfoDamageReduction(BattleWorld& world) {
    return GetActiveUfoDamageReduction(world);
}

void RegisterPhase4EnemiesB() {
    auto& reg = BehaviorRegistry::Instance();
    reg.RegisterEnemy("special_armour_mouse", []() { return std::make_unique<SpecialArmourMouseEnemy>(); });
    reg.RegisterEnemy("magician_mouse", []() { return std::make_unique<MagicianMouseEnemy>(); });
    reg.RegisterEnemy("ghost_mouse", []() { return std::make_unique<GhostMouseEnemy>(); });
    reg.RegisterEnemy("flight_barrier_mouse", []() { return std::make_unique<FlightBarrierMouseEnemy>(); });
    reg.RegisterEnemy("paratrooper_mouse", []() { return std::make_unique<ParatrooperMouseEnemy>(); });
    reg.RegisterEnemy("machine_normal_mouse", []() { return std::make_unique<MachineNormalMouseEnemy>(); });
    reg.RegisterEnemy("machine_football_fan_mouse", []() { return std::make_unique<MachineFootballFanMouseEnemy>(); });
    reg.RegisterEnemy("machine_iron_pan_mouse", []() { return std::make_unique<MachineIronPanMouseEnemy>(); });
    reg.RegisterEnemy("machine_skateboard_mouse", []() { return std::make_unique<MachineSkateboardMouseEnemy>(); });
    reg.RegisterEnemy("machine_flag_mouse", []() { return std::make_unique<MachineFlagMouseEnemy>(); });
    reg.RegisterEnemy("mirror_mouse", []() { return std::make_unique<MirrorMouseEnemy>(); });
    reg.RegisterEnemy("trumpeter_mouse", []() { return std::make_unique<TrumpeterMouseEnemy>(); });
    reg.RegisterEnemy("soldier_mouse", []() { return std::make_unique<SoldierMouseEnemy>(); });
    reg.RegisterEnemy("machine_bomb_mouse", []() { return std::make_unique<MachineBombMouseEnemy>(); });
    reg.RegisterEnemy("aircraft_carrier", []() { return std::make_unique<AircraftCarrierEnemy>(); });
    reg.RegisterEnemy("kamikaze_glider_mouse", []() { return std::make_unique<KamikazeGliderMouseEnemy>(); });
    reg.RegisterEnemy("charge_spring_mouse", []() { return std::make_unique<ChargeSpringMouseEnemy>(); });
    reg.RegisterEnemy("snail_mouse", []() { return std::make_unique<SnailMouseEnemy>(); });
    reg.RegisterEnemy("machine_beehive_mouse", []() { return std::make_unique<MachineBeehiveMouseEnemy>(); });
    reg.RegisterEnemy("machine_bee", []() { return std::make_unique<MachineBeeEnemy>(); });
    reg.RegisterEnemy("undersea_diver_mouse", []() { return std::make_unique<UnderseaDiverMouseEnemy>(); });
    reg.RegisterEnemy("iron_diver_mouse", []() { return std::make_unique<IronDiverMouseEnemy>(); });
    reg.RegisterEnemy("clownfish_mouse", []() { return std::make_unique<ClownfishMouseEnemy>(); });
    reg.RegisterEnemy("sardine_mouse", []() { return std::make_unique<SardineMouseEnemy>(); });
    reg.RegisterEnemy("undersea_repairman_mouse", []() { return std::make_unique<UnderseaRepairmanMouseEnemy>(); });
    reg.RegisterEnemy("undersea_captain_mouse", []() { return std::make_unique<UnderseaCaptainMouseEnemy>(); });
    reg.RegisterEnemy("undersea_panda_mouse", []() { return std::make_unique<UnderseaPandaMouseEnemy>(); });
    reg.RegisterEnemy("windmill_fish_mouse", []() { return std::make_unique<WindmillFishMouseEnemy>(); });
    reg.RegisterEnemy("conch_mouse", []() { return std::make_unique<ConchMouseEnemy>(); });
    reg.RegisterEnemy("eel_mouse", []() { return std::make_unique<EelMouseEnemy>(); });
    reg.RegisterEnemy("oyster_mouse", []() { return std::make_unique<OysterMouseEnemy>(); });
    reg.RegisterEnemy("undersea_penguin_mouse", []() { return std::make_unique<UnderseaPenguinMouseEnemy>(); });
    reg.RegisterEnemy("undersea_can_mouse", []() { return std::make_unique<UnderseaCanMouseEnemy>(); });
    reg.RegisterEnemy("undersea_submarine_1", []() { return std::make_unique<UnderseaSubmarine1Enemy>(); });
    reg.RegisterEnemy("undersea_submarine_2", []() { return std::make_unique<UnderseaSubmarine2Enemy>(); });
    reg.RegisterEnemy("swordfish_mouse", []() { return std::make_unique<SwordfishMouseEnemy>(); });
    reg.RegisterEnemy("seahorse_mouse", []() { return std::make_unique<SeahorseMouseEnemy>(); });
    reg.RegisterEnemy("machine_shark_2", []() { return std::make_unique<MachineShark2Enemy>(); });
    reg.RegisterEnemy("explore_mouse", []() { return std::make_unique<ExploreMouseEnemy>(); });
    reg.RegisterEnemy("tire_mouse", []() { return std::make_unique<TireMouseEnemy>(); });
    reg.RegisterEnemy("suv_mouse", []() { return std::make_unique<SuvMouseEnemy>(); });
    reg.RegisterEnemy("carpet_mouse", []() { return std::make_unique<CarpetMouseEnemy>(); });
    reg.RegisterEnemy("barrel_mouse", []() { return std::make_unique<BarrelMouseEnemy>(); });
    reg.RegisterEnemy("tribe_normal_mouse", []() { return std::make_unique<TribeNormalMouseEnemy>(); });
    reg.RegisterEnemy("skeleton_normal_mouse", []() { return std::make_unique<SkeletonNormalMouseEnemy>(); });
    reg.RegisterEnemy("totem_shield_mouse", []() { return std::make_unique<TotemShieldMouseEnemy>(); });
    reg.RegisterEnemy("sandboarding_mouse", []() { return std::make_unique<SandboardingMouseEnemy>(); });
    reg.RegisterEnemy("desert_mole", []() { return std::make_unique<DesertMoleEnemy>(); });
    reg.RegisterEnemy("tribal_shaman_mouse", []() { return std::make_unique<TribalShamanMouseEnemy>(); });
    reg.RegisterEnemy("trojan_horse", []() { return std::make_unique<TrojanHorseEnemy>(); });
    reg.RegisterEnemy("primordial_giant_mouse", []() { return std::make_unique<PrimordialGiantMouseEnemy>(); });
    reg.RegisterEnemy("little_monster_mouse", []() { return std::make_unique<LittleMonsterMouseEnemy>(); });
    reg.RegisterEnemy("cactus_mouse", []() { return std::make_unique<CactusMouseEnemy>(); });
    reg.RegisterEnemy("desert_witch_mouse", []() { return std::make_unique<DesertWitchMouseEnemy>(); });
    reg.RegisterEnemy("hot_ballon_mouse", []() { return std::make_unique<HotBallonMouseEnemy>(); });
    reg.RegisterEnemy("javelin_giant_mouse", []() { return std::make_unique<JavelinGiantMouseEnemy>(); });
    reg.RegisterEnemy("tire_mouse_tire", []() { return std::make_unique<TireMouseTireEnemy>(); });
    reg.RegisterEnemy("little_armour_mouse", []() { return std::make_unique<LittleArmourMouseEnemy>(); });
    reg.RegisterEnemy("little_undersea_panda_mouse", []() { return std::make_unique<LittleUnderseaPandaMouseEnemy>(); });
    reg.RegisterEnemy("little_magician_mouse", []() { return std::make_unique<LittleMagicianMouseEnemy>(); });

    reg.RegisterEnemy("spider_man_mouse", []() { return std::make_unique<SpiderManMouseBoss>(); });
    reg.RegisterEnemy("hulk_mouse", []() { return std::make_unique<HulkMouseBoss>(); });
    reg.RegisterEnemy("mouse_train_3", []() { return std::make_unique<MouseTrain3Boss>(); });
    reg.RegisterEnemy("mermaid_mary", []() { return std::make_unique<MermaidMaryBoss>(); });
    reg.RegisterEnemy("machine_shark_1", []() { return std::make_unique<MachineShark1Boss>(); });
    reg.RegisterEnemy("lobster_knight", []() { return std::make_unique<LobsterKnightBoss>(); });
    reg.RegisterEnemy("electric_jellyfish", []() { return std::make_unique<ElectricJellyfishBoss>(); });
    reg.RegisterEnemy("war_god", []() { return std::make_unique<WarGodBoss>(); });
    reg.RegisterEnemy("hercules", []() { return std::make_unique<HerculesBoss>(); });
    reg.RegisterEnemy("thor", []() { return std::make_unique<ThorBoss>(); });
    reg.RegisterEnemy("thor_body", []() { return std::make_unique<ThorBodyEnemy>(); });
    reg.RegisterEnemy("travel_record", []() { return std::make_unique<TravelRecordBoss>(); });
    reg.RegisterEnemy("beverage_machine", []() { return std::make_unique<BeverageMachineBoss>(); });
    reg.RegisterEnemy("beverage_skill_1_bullet", []() { return std::make_unique<BeverageSkill1BulletEnemy>(); });
    reg.RegisterEnemy("witch_shaman_mouse", []() { return std::make_unique<WitchShamanMouseBoss>(); });
    reg.RegisterEnemy("hermit_crab_mouse", []() { return std::make_unique<HermitCrabMouseBoss>(); });
    reg.RegisterEnemy("medusa", []() { return std::make_unique<MedusaBoss>(); });
    reg.RegisterEnemy("awaken_medusa", []() { return std::make_unique<AwakenMedusaBoss>(); });
    reg.RegisterEnemy("tribal_chief_mouse", []() { return std::make_unique<TribalChiefMouseBoss>(); });
    reg.RegisterEnemy("ufo_mouse", []() { return std::make_unique<UfoMouseBoss>(); });
    reg.RegisterEnemy("anubis_mouse", []() { return std::make_unique<AnubisMouseBoss>(); });
}

} // namespace fvm
